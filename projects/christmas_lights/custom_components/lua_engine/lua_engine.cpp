#include "lua_engine.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <esp_timer.h>
#include <sys/time.h>

namespace esphome {
namespace lua_engine {

static const char *const TAG = "lua_engine";

void *LuaEngineComponent::psram_lua_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
  (void) ud;
  (void) osize;
  if (nsize == 0) {
    heap_caps_free(ptr);
    return nullptr;
  }
  return heap_caps_realloc(ptr, nsize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void LuaEngineComponent::watchdog_hook(lua_State *L, lua_Debug *ar) {
  (void) ar;
  luaL_error(L, "Watchdog tripped: script exceeded maximum instruction limit!");
}

void LuaEngineComponent::append_log(const char *level, const std::string &msg) {
  this->log_seq_++;
  char prefix[32];
  std::snprintf(prefix, sizeof(prefix), "[%lu][%s] ", static_cast<unsigned long>(this->log_seq_), level);
  std::string line = std::string(prefix) + msg;

  std::string escaped;
  escaped.reserve(line.size() + 8);
  for (char c : line) {
    if (c == '"' || c == '\\') {
      escaped.push_back('\\');
      escaped.push_back(c);
    } else if (c == '\n') {
      escaped += "\\n";
    } else if (c != '\r') {
      escaped.push_back(c);
    }
  }

  if (this->log_ring_.size() >= 50) {
    this->log_ring_.erase(this->log_ring_.begin());
  }
  this->log_ring_.push_back(std::move(escaped));
}

std::string LuaEngineComponent::get_logs_json() const {
  std::string json = "{\"seq\":" + std::to_string(this->log_seq_) + ",\"lines\":[";
  for (size_t i = 0; i < this->log_ring_.size(); i++) {
    if (i > 0) {
      json += ",";
    }
    json += "\"" + this->log_ring_[i] + "\"";
  }
  json += "]}";
  return json;
}

int LuaEngineComponent::l_esphome_log(lua_State *L) {
  auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
  const char *msg = luaL_checkstring(L, 1);
  ESP_LOGI(TAG, "[Lua] %s", msg);
  if (self != nullptr) {
    self->append_log("INFO", msg);
  }
  return 0;
}

int LuaEngineComponent::l_esp_time_us(lua_State *L) {
  lua_pushnumber(L, static_cast<lua_Number>(esp_timer_get_time()));
  return 1;
}

int LuaEngineComponent::l_esp_epoch_us(lua_State *L) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  double epoch_us = (static_cast<double>(tv.tv_sec) * 1000000.0) + static_cast<double>(tv.tv_usec);
  lua_pushnumber(L, static_cast<lua_Number>(epoch_us));
  return 1;
}

void LuaEngineComponent::register_bindings() {
  lua_pushlightuserdata(this->L_, this);
  lua_pushcclosure(this->L_, l_esphome_log, 1);
  lua_setglobal(this->L_, "esphome_log");

  lua_register(this->L_, "esp_time_us", l_esp_time_us);
  lua_register(this->L_, "esp_epoch_us", l_esp_epoch_us);
  this->register_light_bindings();
}

void LuaEngineComponent::close_vm() {
  this->has_on_loop_ = false;
  if (this->L_ != nullptr) {
    lua_close(this->L_);
    this->L_ = nullptr;
  }
  if (this->active_psram_script_ != nullptr) {
    heap_caps_free(this->active_psram_script_);
    this->active_psram_script_ = nullptr;
  }
}

void LuaEngineComponent::free_pending() {
  if (this->pending_psram_script_ != nullptr) {
    heap_caps_free(this->pending_psram_script_);
    this->pending_psram_script_ = nullptr;
    this->pending_len_ = 0;
  }
}

void LuaEngineComponent::queue_script(const std::string &script) {
  char *buf = static_cast<char *>(heap_caps_malloc(script.size() + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (buf == nullptr) {
    ESP_LOGE(TAG, "PSRAM allocation failed in queue_script");
    return;
  }
  std::memcpy(buf, script.data(), script.size());
  buf[script.size()] = '\0';
  this->queue_psram_script(buf, script.size());
}

void LuaEngineComponent::queue_psram_script(char *psram_ptr, size_t len) {
  this->free_pending();
  this->pending_psram_script_ = psram_ptr;
  this->pending_len_ = len;
  this->has_pending_ = true;
}

void LuaEngineComponent::execute_now(const char *code, size_t len) {
  this->close_vm();

  this->L_ = lua_newstate(psram_lua_alloc, nullptr, luaL_makeseed(nullptr));
  if (this->L_ == nullptr) {
    ESP_LOGE(TAG, "Failed to initialize Lua 5.5 VM in PSRAM!");
    return;
  }

  luaL_openselectedlibs(
      this->L_,
      LUA_GLIBK | LUA_COLIBK | LUA_TABLIBK | LUA_STRLIBK | LUA_UTF8LIBK | LUA_MATHLIBK,
      0);

  this->register_bindings();

  if (code != nullptr && len > 0) {
    if (this->max_instructions_ > 0) {
      lua_sethook(this->L_, watchdog_hook, LUA_MASKCOUNT, this->max_instructions_);
    }

    if (luaL_loadbuffer(this->L_, code, len, "lua_script") != LUA_OK ||
        lua_pcall(this->L_, 0, LUA_MULTRET, 0) != LUA_OK) {
      const char *err = lua_tostring(this->L_, -1);
      ESP_LOGE(TAG, "Lua load/init error: %s", err ? err : "unknown error");
      this->append_log("ERR", err ? err : "unknown error");
      lua_pop(this->L_, 1);
      lua_sethook(this->L_, nullptr, 0, 0);
      return;
    }

    lua_sethook(this->L_, nullptr, 0, 0);

    lua_getglobal(this->L_, "on_loop");
    if (lua_isfunction(this->L_, -1)) {
      this->has_on_loop_ = true;
      ESP_LOGI(TAG, "Registered periodic Lua on_loop() callback");
    }
    lua_pop(this->L_, 1);
  }
}

void LuaEngineComponent::call_on_loop() {
  if (!this->has_on_loop_ || this->L_ == nullptr) {
    return;
  }

  lua_getglobal(this->L_, "on_loop");
  if (!lua_isfunction(this->L_, -1)) {
    lua_pop(this->L_, 1);
    this->has_on_loop_ = false;
    return;
  }

  lua_pushnumber(this->L_, static_cast<lua_Number>(esphome::millis()));

  if (this->max_instructions_ > 0) {
    lua_sethook(this->L_, watchdog_hook, LUA_MASKCOUNT, this->max_instructions_);
  }

  if (lua_pcall(this->L_, 1, 0, 0) != LUA_OK) {
    const char *err = lua_tostring(this->L_, -1);
    ESP_LOGE(TAG, "Lua on_loop() error (disabling loop): %s", err ? err : "unknown error");
    this->append_log("ERR", err ? err : "unknown error");
    lua_pop(this->L_, 1);
    this->has_on_loop_ = false;
  }

  lua_sethook(this->L_, nullptr, 0, 0);
}

void LuaEngineComponent::setup() {
  this->init_vram();
  for (auto &ch : this->lights_) {
    if (ch.state != nullptr) {
      auto *strip = static_cast<light::AddressableLight *>(ch.state->get_output());
      if (strip != nullptr) {
        auto traits = strip->get_traits();
        ch.has_white = light::has_capability(traits.get_supported_color_modes(), light::ColorCapability::WHITE);
      }
    }
  }
  if (!this->script_.empty()) {
    this->execute_now(this->script_.c_str(), this->script_.size());
  }
}

void LuaEngineComponent::loop() {
  if (this->has_pending_) {
    this->has_pending_ = false;
    char *code = this->pending_psram_script_;
    size_t len = this->pending_len_;
    this->pending_psram_script_ = nullptr;
    this->pending_len_ = 0;

    this->execute_now(code, len);
    this->active_psram_script_ = code;
    return;
  }

  if (this->has_on_loop_) {
    this->call_on_loop();
  }
}

uint8_t *LuaEngineComponent::build_vram_snapshot(size_t *out_len) const {
  if (out_len == nullptr) return nullptr;
  *out_len = 0;

  // Packet format:
  // [strip_count: u8]
  // Per strip:
  //   [name_len: u8][name: bytes][led_count: u16 LE][flags: u8 (bit0 = has_white)]
  //   [pixels: led_count * (has_white ? 4 : 3) bytes]
  size_t total_size = 1;
  size_t valid_strips = 0;

  for (const auto &ch : this->lights_) {
    if (ch.vram == nullptr || ch.num_leds == 0 || valid_strips >= 255) continue;
    size_t nlen = std::min<size_t>(ch.name.size(), 255);
    size_t count = std::min<size_t>(ch.num_leds, 65535);
    size_t bpp = ch.has_white ? 4 : 3;
    total_size += 1 + nlen + 2 + 1 + (count * bpp);
    valid_strips++;
  }

  uint8_t *buf = static_cast<uint8_t *>(heap_caps_malloc(total_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (buf == nullptr) {
    return nullptr;
  }

  size_t pos = 0;
  buf[pos++] = static_cast<uint8_t>(valid_strips);

  size_t emitted = 0;
  for (const auto &ch : this->lights_) {
    if (ch.vram == nullptr || ch.num_leds == 0 || emitted >= 255) continue;

    uint8_t nlen = static_cast<uint8_t>(std::min<size_t>(ch.name.size(), 255));
    buf[pos++] = nlen;
    std::memcpy(buf + pos, ch.name.data(), nlen);
    pos += nlen;

    uint16_t count = static_cast<uint16_t>(std::min<size_t>(ch.num_leds, 65535));
    buf[pos++] = count & 0xFF;
    buf[pos++] = (count >> 8) & 0xFF;

    uint8_t flags = ch.has_white ? 0x01 : 0x00;
    buf[pos++] = flags;

    for (size_t i = 0; i < count; i++) {
      const VramPixel &px = ch.vram[i];
      buf[pos++] = px.r;
      buf[pos++] = px.g;
      buf[pos++] = px.b;
      if (ch.has_white) {
        buf[pos++] = px.w;
      }
    }
    emitted++;
  }

  *out_len = pos;
  return buf;
}

bool LuaEngineComponent::write_vram_bytes(const std::string &strip_id, size_t offset, const uint8_t *data,
                                          size_t byte_len, bool has_white, bool show) {
  if (this->lights_.empty() || data == nullptr || byte_len == 0) {
    return false;
  }

  LightChannel *target = nullptr;
  if (strip_id.empty()) {
    target = &this->lights_[0];
  } else {
    char *endptr = nullptr;
    long idx = std::strtol(strip_id.c_str(), &endptr, 10);
    if (endptr != strip_id.c_str() && *endptr == '\0' && idx >= 1 &&
        static_cast<size_t>(idx) <= this->lights_.size()) {
      target = &this->lights_[idx - 1];
    } else {
      for (auto &ch : this->lights_) {
        if (ch.name == strip_id) {
          target = &ch;
          break;
        }
      }
    }
  }

  if (target == nullptr || target->vram == nullptr || target->num_leds == 0 || offset >= target->num_leds) {
    return false;
  }

  size_t stride = has_white ? 4 : 3;
  size_t pixel_count = byte_len / stride;
  size_t limit = std::min(pixel_count, target->num_leds - offset);

  for (size_t i = 0; i < limit; i++) {
    size_t off = i * stride;
    uint8_t w_val = (has_white && target->has_white) ? data[off + 3] : static_cast<uint8_t>(0);
    target->vram[offset + i] = VramPixel{
        data[off],
        data[off + 1],
        data[off + 2],
        w_val,
    };
  }

  if (show && target->state != nullptr) {
    auto *strip = static_cast<light::AddressableLight *>(target->state->get_output());
    if (strip != nullptr) {
      size_t count = std::min(target->num_leds, static_cast<size_t>(strip->size()));
      for (size_t i = 0; i < count; i++) {
        const VramPixel &px = target->vram[i];
        (*strip)[i] = target->has_white ? Color(px.r, px.g, px.b, px.w) : Color(px.r, px.g, px.b, 0);
      }
      strip->schedule_show();
    }
  }

  return true;
}

}  // namespace lua_engine
}  // namespace esphome
