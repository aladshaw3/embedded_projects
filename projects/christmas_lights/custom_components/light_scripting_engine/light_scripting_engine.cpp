#include "light_scripting_engine.h"
#include "../light_controller/light_controller.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <sys/time.h>

namespace esphome {
namespace light_scripting_engine {

static const char *const TAG = "light_scripting_engine";

namespace {

inline light_controller::LightControllerComponent *ctrl_from_upvalue(lua_State *L) {
  return static_cast<light_controller::LightControllerComponent *>(
      lua_touserdata(L, lua_upvalueindex(1)));
}

template <auto Fn>
void push_ctrl_method(lua_State *L, const char *method_name,
                      light_controller::LightControllerComponent *ctrl) {
  lua_pushlightuserdata(L, ctrl);
  lua_pushcclosure(
      L,
      +[](lua_State *state) -> int {
        auto *c = ctrl_from_upvalue(state);
        return Fn(state, c);
      },
      1);
  lua_setfield(L, -2, method_name);
}

template <auto MemberFn>
light_controller::LightChannel *resolve_channel(lua_State *L,
                                                light_controller::LightControllerComponent *ctrl) {
  const char *name = luaL_checkstring(L, 1);
  (void) MemberFn;
  if (ctrl == nullptr) {
    return nullptr;
  }
  return ctrl->GetChannel(name);
}

uint8_t clamp_u8_from_lua(lua_State *L, int idx, uint8_t fallback = 0) {
  if (lua_isnoneornil(L, idx)) {
    return fallback;
  }
  lua_Integer v = luaL_checkinteger(L, idx);
  if (v <= 0) return 0;
  if (v >= 255) return 255;
  return static_cast<uint8_t>(v);
}

light_controller::LightPixel parse_pixel_table(lua_State *L, int table_idx) {
  luaL_checktype(L, table_idx, LUA_TTABLE);
  lua_rawgeti(L, table_idx, 1);
  uint8_t r = clamp_u8_from_lua(L, -1, 0);
  lua_pop(L, 1);

  lua_rawgeti(L, table_idx, 2);
  uint8_t g = clamp_u8_from_lua(L, -1, 0);
  lua_pop(L, 1);

  lua_rawgeti(L, table_idx, 3);
  uint8_t b = clamp_u8_from_lua(L, -1, 0);
  lua_pop(L, 1);

  lua_rawgeti(L, table_idx, 4);
  uint8_t w = clamp_u8_from_lua(L, -1, 0);
  lua_pop(L, 1);

  return light_controller::LightPixel{r, g, b, w};
}

light_controller::BlendMode parse_blend_mode(lua_State *L, int idx) {
  if (lua_isnoneornil(L, idx)) {
    return light_controller::BlendMode::REPLACE;
  }
  if (lua_isinteger(L, idx)) {
    lua_Integer m = lua_tointeger(L, idx);
    if (m == 1) return light_controller::BlendMode::ADD;
    if (m == 2) return light_controller::BlendMode::MAX_LIGHTEN;
    return light_controller::BlendMode::REPLACE;
  }
  const char *s = luaL_optstring(L, idx, "replace");
  if (std::strcmp(s, "add") == 0) {
    return light_controller::BlendMode::ADD;
  }
  if (std::strcmp(s, "max") == 0 || std::strcmp(s, "max_lighten") == 0) {
    return light_controller::BlendMode::MAX_LIGHTEN;
  }
  return light_controller::BlendMode::REPLACE;
}

}  // namespace

LightScriptingEngineComponent::LightScriptingEngineComponent() {
  constexpr uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

  this->ActiveScript = static_cast<char *>(heap_caps_malloc(kMaxScriptSize + 1, caps));
  if (this->ActiveScript == nullptr) {
    ESP_LOGE(TAG, "Failed to allocate ActiveScript (%u bytes) in PSRAM (free=%zu, largest=%zu)",
             static_cast<unsigned>(kMaxScriptSize + 1), heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
  } else {
    this->ActiveScript[0] = '\0';
  }

  this->PendingScript = static_cast<char *>(heap_caps_malloc(kMaxScriptSize + 1, caps));
  if (this->PendingScript == nullptr) {
    ESP_LOGE(TAG, "Failed to allocate PendingScript (%u bytes) in PSRAM (free=%zu, largest=%zu)",
             static_cast<unsigned>(kMaxScriptSize + 1), heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
  } else {
    this->PendingScript[0] = '\0';
  }

  this->log_buffer_ = static_cast<char *>(heap_caps_malloc(kMaxLogLines * kMaxLogLineLen, caps));
  if (this->log_buffer_ == nullptr) {
    ESP_LOGE(TAG, "Failed to allocate log_buffer_ (%u bytes) in PSRAM (free=%zu, largest=%zu)",
             static_cast<unsigned>(kMaxLogLines * kMaxLogLineLen),
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
  } else {
    std::memset(this->log_buffer_, 0, kMaxLogLines * kMaxLogLineLen);
  }

  this->lua_arena_ = static_cast<uint8_t *>(heap_caps_malloc(kLuaArenaSize, caps));
  if (this->lua_arena_ == nullptr) {
    ESP_LOGE(TAG, "Failed to allocate lua_arena_ (%u bytes) in PSRAM (free=%zu, largest=%zu)",
             static_cast<unsigned>(kLuaArenaSize), heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
  }
}

LightScriptingEngineComponent::~LightScriptingEngineComponent() {
  this->StopVM();

  if (this->lua_arena_ != nullptr) {
    heap_caps_free(this->lua_arena_);
    this->lua_arena_ = nullptr;
  }
  if (this->log_buffer_ != nullptr) {
    heap_caps_free(this->log_buffer_);
    this->log_buffer_ = nullptr;
  }
  if (this->PendingScript != nullptr) {
    heap_caps_free(this->PendingScript);
    this->PendingScript = nullptr;
  }
  if (this->ActiveScript != nullptr) {
    heap_caps_free(this->ActiveScript);
    this->ActiveScript = nullptr;
  }
}

void *LightScriptingEngineComponent::arena_alloc(size_t size) {
  if (this->lua_arena_ == nullptr || size == 0) {
    return nullptr;
  }
  size_t aligned = (size + 7U) & ~7U;
  if (this->arena_offset_ + aligned > kLuaArenaSize) {
    ESP_LOGE(TAG, "Lua PSRAM arena exhausted: req=%zu used=%zu cap=%u",
             aligned, this->arena_offset_, static_cast<unsigned>(kLuaArenaSize));
    return nullptr;
  }
  void *ptr = this->lua_arena_ + this->arena_offset_;
  this->arena_offset_ += aligned;
  return ptr;
}

void LightScriptingEngineComponent::arena_reset() { this->arena_offset_ = 0; }

void *LightScriptingEngineComponent::psram_lua_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
  auto *self = static_cast<LightScriptingEngineComponent *>(ud);
  if (nsize == 0 || self == nullptr) {
    return nullptr;
  }

  void *next = self->arena_alloc(nsize);
  if (next == nullptr) {
    return nullptr;
  }

  if (ptr != nullptr && osize > 0) {
    std::memcpy(next, ptr, std::min(osize, nsize));
  }
  return next;
}

void LightScriptingEngineComponent::watchdog_hook(lua_State *L, lua_Debug *ar) {
  (void) ar;
  luaL_error(L, "Watchdog tripped: script exceeded maximum instruction limit!");
}

void LightScriptingEngineComponent::ClearLogs() {
  this->log_head_ = 0;
  this->log_count_ = 0;
  this->log_seq_ = 0;
  if (this->log_buffer_ != nullptr) {
    std::memset(this->log_buffer_, 0, kMaxLogLines * kMaxLogLineLen);
  }
}

void LightScriptingEngineComponent::append_log(const char *level, const char *msg) {
  if (this->log_buffer_ == nullptr || msg == nullptr) {
    return;
  }

  this->log_seq_++;
  size_t slot = (this->log_head_ + this->log_count_) % kMaxLogLines;
  if (this->log_count_ == kMaxLogLines) {
    slot = this->log_head_;
    this->log_head_ = (this->log_head_ + 1) % kMaxLogLines;
  } else {
    this->log_count_++;
  }

  char *dst = this->log_buffer_ + (slot * kMaxLogLineLen);
  size_t pos = 0;
  int written = std::snprintf(dst + pos, kMaxLogLineLen - pos, "[%lu][%s] ",
                              static_cast<unsigned long>(this->log_seq_), level);
  if (written > 0) {
    pos += std::min<size_t>(static_cast<size_t>(written), kMaxLogLineLen - pos - 1);
  }

  for (const char *p = msg; *p != '\0' && pos + 3 < kMaxLogLineLen; ++p) {
    char c = *p;
    if (c == '"' || c == '\\') {
      dst[pos++] = '\\';
      dst[pos++] = c;
    } else if (c == '\n') {
      dst[pos++] = '\\';
      dst[pos++] = 'n';
    } else if (c != '\r') {
      dst[pos++] = c;
    }
  }
  dst[pos] = '\0';
}

std::string LightScriptingEngineComponent::GetJsonLogs() const {
  std::string json = "{\"seq\":" + std::to_string(this->log_seq_) + ",\"lines\":[";
  if (this->log_buffer_ != nullptr) {
    for (size_t i = 0; i < this->log_count_; i++) {
      size_t idx = (this->log_head_ + i) % kMaxLogLines;
      const char *line = this->log_buffer_ + (idx * kMaxLogLineLen);
      if (i > 0) {
        json += ",";
      }
      json += "\"";
      json += line;
      json += "\"";
    }
  }
  json += "]}";
  return json;
}

int LightScriptingEngineComponent::l_esphome_log(lua_State *L) {
  auto *self = static_cast<LightScriptingEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
  const char *msg = luaL_checkstring(L, 1);
  ESP_LOGI(TAG, "[Lua] %s", msg);
  if (self != nullptr) {
    self->append_log("INFO", msg);
  }
  return 0;
}

int LightScriptingEngineComponent::l_esp_time_us(lua_State *L) {
  lua_pushnumber(L, static_cast<lua_Number>(esp_timer_get_time()));
  return 1;
}

int LightScriptingEngineComponent::l_esp_epoch_us(lua_State *L) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  double epoch_us = (static_cast<double>(tv.tv_sec) * 1000000.0) + static_cast<double>(tv.tv_usec);
  lua_pushnumber(L, static_cast<lua_Number>(epoch_us));
  return 1;
}

void LightScriptingEngineComponent::register_light_controller_bindings() {
  if (this->L_ == nullptr) {
    ESP_LOGE(TAG, "register_light_controller_bindings skipped: Lua VM is null");
    return;
  }
  if (this->light_controller_ == nullptr) {
    ESP_LOGW(TAG, "register_light_controller_bindings skipped: light_controller_ is null");
    return;
  }

  auto *ctrl = this->light_controller_;
  lua_newtable(this->L_);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::SetLed>(L, c);
    if (ch != nullptr) {
      ch->SetLed(static_cast<ptrdiff_t>(luaL_checkinteger(L, 2)),
                 light_controller::LightPixel{
                     static_cast<uint8_t>(luaL_optinteger(L, 3, 0)),
                     static_cast<uint8_t>(luaL_optinteger(L, 4, 0)),
                     static_cast<uint8_t>(luaL_optinteger(L, 5, 0)),
                     static_cast<uint8_t>(luaL_optinteger(L, 6, 0)),
                 });
    }
    return 0;
  })>(this->L_, "set_led", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::GetLed>(L, c);
    light_controller::LightPixel px{0, 0, 0, 0};
    if (ch == nullptr || !ch->GetLed(static_cast<ptrdiff_t>(luaL_checkinteger(L, 2)), px)) {
      return 0;
    }
    lua_pushinteger(L, px.r);
    lua_pushinteger(L, px.g);
    lua_pushinteger(L, px.b);
    lua_pushinteger(L, px.w);
    return 4;
  })>(this->L_, "get_led", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::FillLed>(L, c);
    if (ch != nullptr) {
      ch->FillLed(static_cast<ptrdiff_t>(luaL_checkinteger(L, 2)),
                  static_cast<ptrdiff_t>(luaL_checkinteger(L, 3)),
                  light_controller::LightPixel{
                      static_cast<uint8_t>(luaL_optinteger(L, 4, 0)),
                      static_cast<uint8_t>(luaL_optinteger(L, 5, 0)),
                      static_cast<uint8_t>(luaL_optinteger(L, 6, 0)),
                      static_cast<uint8_t>(luaL_optinteger(L, 7, 0)),
                  });
    }
    return 0;
  })>(this->L_, "fill_led", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::FillHSV>(L, c);
    if (ch != nullptr) {
      ch->FillHSV(static_cast<ptrdiff_t>(luaL_checkinteger(L, 2)),
                  static_cast<ptrdiff_t>(luaL_checkinteger(L, 3)),
                  static_cast<float>(luaL_checknumber(L, 4)),
                  static_cast<float>(luaL_checknumber(L, 5)),
                  static_cast<uint8_t>(luaL_optinteger(L, 6, 255)),
                  static_cast<uint8_t>(luaL_optinteger(L, 7, 255)));
    }
    return 0;
  })>(this->L_, "fill_hsv", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::FadeLed>(L, c);
    if (ch != nullptr) {
      ch->FadeLed(static_cast<ptrdiff_t>(luaL_checkinteger(L, 2)),
                  static_cast<ptrdiff_t>(luaL_checkinteger(L, 3)),
                  static_cast<uint8_t>(luaL_checkinteger(L, 4)));
    }
    return 0;
  })>(this->L_, "fade_led", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::ShiftLed>(L, c);
    if (ch != nullptr) {
      ch->ShiftLed(static_cast<ptrdiff_t>(luaL_checkinteger(L, 2)), lua_toboolean(L, 3) != 0);
    }
    return 0;
  })>(this->L_, "shift_led", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::ClearLeds>(L, c);
    if (ch != nullptr) {
      ch->ClearLeds();
    }
    return 0;
  })>(this->L_, "clear_leds", ctrl);

  // [A] light_ctrl.fill_pattern(ch_name, colors_array, repeat, phase, blend_over)
  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::FillPattern>(L, c);
    luaL_checktype(L, 2, LUA_TTABLE);
    const size_t repeat = static_cast<size_t>(std::max<lua_Integer>(1, luaL_optinteger(L, 3, 1)));
    const ptrdiff_t phase = static_cast<ptrdiff_t>(luaL_optinteger(L, 4, 0));
    const bool blend_over = lua_toboolean(L, 5) != 0;

    if (ch != nullptr) {
      const size_t len = static_cast<size_t>(luaL_len(L, 2));
      if (len > 0) {
        std::vector<light_controller::LightPixel> pattern;
        pattern.reserve(len);
        for (size_t i = 1; i <= len; ++i) {
          lua_rawgeti(L, 2, static_cast<lua_Integer>(i));
          if (lua_istable(L, -1)) {
            pattern.push_back(parse_pixel_table(L, lua_gettop(L)));
          }
          lua_pop(L, 1);
        }
        if (!pattern.empty()) {
          ch->FillPattern(pattern.data(), pattern.size(), repeat, phase, blend_over);
        }
      }
    }
    return 0;
  })>(this->L_, "fill_pattern", ctrl);

  // [B] light_ctrl.copy_span(ch_name, src_start, dst_start, len, mirror)
  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::CopySpan>(L, c);
    const size_t src_start = static_cast<size_t>(std::max<lua_Integer>(0, luaL_checkinteger(L, 2)));
    const size_t dst_start = static_cast<size_t>(std::max<lua_Integer>(0, luaL_checkinteger(L, 3)));
    const size_t len = static_cast<size_t>(std::max<lua_Integer>(0, luaL_checkinteger(L, 4)));
    const bool mirror = lua_toboolean(L, 5) != 0;
    if (ch != nullptr) {
      ch->CopySpan(src_start, dst_start, len, mirror);
    }
    return 0;
  })>(this->L_, "copy_span", ctrl);

  // [C] light_ctrl.overlay_buffer(ch_name, data_str, start_idx, has_white, mode)
  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::OverlayBuffer>(L, c);
    size_t byte_len = 0;
    const char *raw = luaL_checklstring(L, 2, &byte_len);
    const size_t start_idx = static_cast<size_t>(std::max<lua_Integer>(0, luaL_optinteger(L, 3, 0)));
    const bool has_white = lua_toboolean(L, 4) != 0;
    const auto mode = parse_blend_mode(L, 5);
    if (ch != nullptr && raw != nullptr && byte_len > 0) {
      ch->OverlayBuffer(reinterpret_cast<const uint8_t *>(raw), byte_len, start_idx, has_white,
                        mode);
    }
    return 0;
  })>(this->L_, "overlay_buffer", ctrl);

  // [D] light_ctrl.fill_wave(ch_name, c1_table, c2_table, cycles, phase, triangle)
  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::FillWave>(L, c);
    const auto c1 = parse_pixel_table(L, 2);
    const auto c2 = parse_pixel_table(L, 3);
    const float cycles = static_cast<float>(luaL_optnumber(L, 4, 1.0));
    const float phase = static_cast<float>(luaL_optnumber(L, 5, 0.0));
    const bool triangle = lua_toboolean(L, 6) != 0;
    if (ch != nullptr) {
      ch->FillWave(c1, c2, cycles, phase, triangle);
    }
    return 0;
  })>(this->L_, "fill_wave", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::NumberOfLeds>(L, c);
    lua_pushinteger(L, ch != nullptr ? static_cast<lua_Integer>(ch->NumberOfLeds()) : 0);
    return 1;
  })>(this->L_, "num_leds", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::HasWhite>(L, c);
    lua_pushboolean(L, ch != nullptr && ch->HasWhite());
    return 1;
  })>(this->L_, "has_white", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::Valid>(L, c);
    lua_pushboolean(L, ch != nullptr && ch->Valid());
    return 1;
  })>(this->L_, "valid", ctrl);

// [A2] light_ctrl.stamp_pattern(ch_name, start_pixel, colors_array, repeat, pattern_repeats)
  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    auto *ch = resolve_channel<&light_controller::LightChannel::StampPattern>(L, c);
    const ptrdiff_t start_pixel = static_cast<ptrdiff_t>(luaL_checkinteger(L, 2));
    luaL_checktype(L, 3, LUA_TTABLE);
    const size_t repeat = static_cast<size_t>(std::max<lua_Integer>(1, luaL_optinteger(L, 4, 1)));
    const size_t pattern_repeats =
        static_cast<size_t>(std::max<lua_Integer>(1, luaL_optinteger(L, 5, 1)));

    if (ch != nullptr) {
      const size_t len = static_cast<size_t>(luaL_len(L, 3));
      if (len > 0) {
        std::vector<light_controller::LightPixel> pattern;
        pattern.reserve(len);
        for (size_t i = 1; i <= len; ++i) {
          lua_rawgeti(L, 3, static_cast<lua_Integer>(i));
          if (lua_istable(L, -1)) {
            pattern.push_back(parse_pixel_table(L, lua_gettop(L)));
          }
          lua_pop(L, 1);
        }
        if (!pattern.empty()) {
          ch->StampPattern(start_pixel, pattern.data(), pattern.size(), repeat, pattern_repeats);
        }
      }
    }
    return 0;
  })>(this->L_, "stamp_pattern", ctrl);

  push_ctrl_method<(+[](lua_State *L, light_controller::LightControllerComponent *c) -> int {
    if (c == nullptr) {
      return 0;
    }
    if (lua_isstring(L, 1)) {
      auto *ch = c->GetChannel(lua_tostring(L, 1));
      if (ch != nullptr) {
        ch->Render();
      }
    } else {
      c->RenderAll();
    }
    return 0;
  })>(this->L_, "render", ctrl);

  lua_setglobal(this->L_, "light_ctrl");
}

void LightScriptingEngineComponent::register_bindings() {
  if (this->L_ == nullptr) {
    ESP_LOGE(TAG, "register_bindings skipped: Lua VM is null");
    return;
  }
  lua_pushlightuserdata(this->L_, this);
  lua_pushcclosure(this->L_, l_esphome_log, 1);
  lua_setglobal(this->L_, "esphome_log");

  lua_register(this->L_, "esp_time_us", l_esp_time_us);
  lua_register(this->L_, "esp_epoch_us", l_esp_epoch_us);

  this->register_light_controller_bindings();
}

void LightScriptingEngineComponent::StopVM() {
  this->has_on_loop_ = false;
  if (this->L_ != nullptr) {
    lua_close(this->L_);
    this->L_ = nullptr;
  }
  this->arena_reset();
  this->active_script_len_ = 0;
  if (this->ActiveScript != nullptr) {
    this->ActiveScript[0] = '\0';
  }
}

void LightScriptingEngineComponent::QueueScript(const std::string &script) {
  if (this->PendingScript == nullptr) {
    ESP_LOGE(TAG, "PendingScript buffer not allocated");
    this->append_log("ERR", "PendingScript buffer not allocated");
    return;
  }
  size_t copy_len = std::min(script.size(), kMaxScriptSize);
  if (script.size() > kMaxScriptSize) {
    ESP_LOGW(TAG, "Script truncated from %u to %u bytes", static_cast<unsigned>(script.size()),
             static_cast<unsigned>(kMaxScriptSize));
    this->append_log("WARN", "Script truncated to kMaxScriptSize");
  }
  std::memcpy(this->PendingScript, script.data(), copy_len);
  this->PendingScript[copy_len] = '\0';
  this->pending_script_len_ = copy_len;
  this->has_pending_ = true;

  ESP_LOGI(TAG, "QueueScript(string) len=%zu copy_len=%zu has_pending=1", script.size(), copy_len);
  this->append_log("INFO", ("Queued script (" + std::to_string(copy_len) + " bytes)").c_str());
}

void LightScriptingEngineComponent::QueueScript(char *psram_ptr, size_t len) {
  if (this->PendingScript == nullptr) {
    ESP_LOGE(TAG, "PendingScript buffer not allocated");
    this->append_log("ERR", "PendingScript buffer not allocated");
    return;
  }
  if (psram_ptr == nullptr || len == 0) {
    ESP_LOGW(TAG, "QueueScript(psram) ignored: ptr=%p len=%zu", psram_ptr, len);
    this->append_log("WARN", "QueueScript(psram) ignored due to null ptr or 0 length");
    return;
  }

  size_t copy_len = std::min(len, kMaxScriptSize);
  if (len > kMaxScriptSize) {
    ESP_LOGW(TAG, "Script truncated from %u to %u bytes", static_cast<unsigned>(len),
             static_cast<unsigned>(kMaxScriptSize));
    this->append_log("WARN", "Script truncated to kMaxScriptSize");
  }
  std::memcpy(this->PendingScript, psram_ptr, copy_len);
  this->PendingScript[copy_len] = '\0';
  this->pending_script_len_ = copy_len;
  this->has_pending_ = true;

  ESP_LOGI(TAG, "QueueScript(psram) len=%zu copy_len=%zu has_pending=1", len, copy_len);
  this->append_log("INFO", ("Queued script (" + std::to_string(copy_len) + " bytes)").c_str());
}

void LightScriptingEngineComponent::ExecuteCode(const char *code, size_t len) {
  this->StopVM();
  ESP_LOGI(TAG, "ExecuteCode start code=%p len=%zu arena_used=%zu/%u",
           code, len, this->arena_offset_, static_cast<unsigned>(kLuaArenaSize));

  if (this->lua_arena_ == nullptr) {
    ESP_LOGE(TAG, "Lua PSRAM arena is not allocated");
    this->append_log("ERR", "Lua PSRAM arena is not allocated");
    return;
  }

  this->L_ = lua_newstate(psram_lua_alloc, this, luaL_makeseed(nullptr));
  if (this->L_ == nullptr) {
    ESP_LOGE(TAG, "Failed to initialize Lua VM");
    this->append_log("ERR", "Failed to initialize Lua VM");
    return;
  }

  luaL_openselectedlibs(this->L_,
                        LUA_GLIBK | LUA_COLIBK | LUA_TABLIBK | LUA_STRLIBK | LUA_UTF8LIBK | LUA_MATHLIBK, 0);
  this->register_bindings();

  if (code == nullptr || len == 0) {
    ESP_LOGW(TAG, "ExecuteCode called with empty code (code=%p, len=%zu)", code, len);
    this->append_log("WARN", "ExecuteCode called with empty script");
    return;
  }

  size_t exec_len = std::min(len, kMaxScriptSize);
  if (len > kMaxScriptSize) {
    ESP_LOGW(TAG, "ExecuteCode input truncated from %zu to %u bytes",
             len, static_cast<unsigned>(kMaxScriptSize));
    this->append_log("WARN", "ExecuteCode input truncated to kMaxScriptSize");
  }

  if (this->ActiveScript == nullptr) {
    ESP_LOGE(TAG, "ExecuteCode failed: ActiveScript buffer is null");
    this->append_log("ERR", "ActiveScript buffer is null");
    return;
  }

  std::memcpy(this->ActiveScript, code, exec_len);
  this->ActiveScript[exec_len] = '\0';
  this->active_script_len_ = exec_len;

  if (this->max_instructions_ > 0) {
    lua_sethook(this->L_, watchdog_hook, LUA_MASKCOUNT, this->max_instructions_);
  }

  if (luaL_loadbuffer(this->L_, this->ActiveScript, this->active_script_len_, "lua_script") != LUA_OK ||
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

  ESP_LOGI(TAG, "ExecuteCode chunk succeeded; has_on_loop=%d arena_used=%zu/%u",
           this->has_on_loop_ ? 1 : 0, this->arena_offset_, static_cast<unsigned>(kLuaArenaSize));
  this->append_log("INFO", this->has_on_loop_ ? "Script loaded (on_loop active)" : "Script loaded (no on_loop)");
}

void LightScriptingEngineComponent::call_on_loop() {
  if (!this->has_on_loop_ || this->L_ == nullptr) {
    return;
  }

  lua_getglobal(this->L_, "on_loop");
  if (!lua_isfunction(this->L_, -1)) {
    lua_pop(this->L_, 1);
    this->has_on_loop_ = false;
    ESP_LOGW(TAG, "on_loop is no longer a function; disabling periodic callback");
    this->append_log("WARN", "on_loop missing; disabling callback");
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

void LightScriptingEngineComponent::set_script(const std::string &script) { this->initial_script_ = script; }

float LightScriptingEngineComponent::get_setup_priority() const { return setup_priority::DATA; }

void LightScriptingEngineComponent::setup() {
  if (!this->initial_script_.empty()) {
    this->ExecuteCode(this->initial_script_.c_str(), this->initial_script_.size());
  }
}

void LightScriptingEngineComponent::loop() {
  if (this->has_pending_) {
    size_t len = this->pending_script_len_;
    ESP_LOGI(TAG, "loop() executing pending script (%zu bytes)", len);
    this->has_pending_ = false;
    this->ExecuteCode(this->PendingScript, len);
    return;
  }

  if (this->has_on_loop_) {
    this->call_on_loop();
  }
}

}  // namespace light_scripting_engine
}  // namespace esphome