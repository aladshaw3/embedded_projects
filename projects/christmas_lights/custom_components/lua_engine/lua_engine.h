#pragma once
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/light/addressable_light.h"
#include "esphome/components/light/color_mode.h"
#include <cstddef>
#include <cstdint>
#include <esp_heap_caps.h>
#include <string>
#include <vector>

extern "C" {
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
}

namespace esphome {
namespace lua_engine {

struct VramPixel {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint8_t w;

  bool operator==(const VramPixel &other) const {
    return r == other.r && g == other.g && b == other.b && w == other.w;
  }

};

struct LightChannel {
  std::string name;
  light::LightState *state{nullptr};
  VramPixel *vram{nullptr};
  size_t num_leds{0};
  bool has_white{false};
  std::vector<VramPixel> last_vram;
};

class LuaEngineComponent : public Component {
 public:
  ~LuaEngineComponent() {
    this->close_vm();
    this->free_pending();
    this->free_vram();
  }

  void setup() override;
  void loop() override;
  float get_setup_priority() const override { return setup_priority::AFTER_CONNECTION; }

  void set_script(const std::string &script) { this->script_ = script; }
  void set_max_instructions(int max_instructions) { this->max_instructions_ = max_instructions; }
  void add_light(const std::string &name, light::LightState *state) {
    LightChannel ch;
    ch.name = name;
    ch.state = state;
    if (state != nullptr) {
      auto *strip = static_cast<light::AddressableLight *>(state->get_output());
      if (strip != nullptr) {
        auto traits = strip->get_traits();
        ch.has_white = light::has_capability(traits.get_supported_color_modes(), light::ColorCapability::WHITE);
      }
    }
    this->lights_.push_back(std::move(ch));
  }

  void queue_script(const std::string &script);
  void queue_psram_script(char *psram_ptr, size_t len);
  std::string get_logs_json() const;
  void clear_logs() { this->log_ring_.clear(); }
  uint8_t *build_vram_snapshot(size_t *out_len) const;
  bool write_vram_bytes(const std::string &strip_id, size_t offset, const uint8_t *data, size_t byte_len,
                        bool has_white, bool show);

 protected:
  void init_vram();
  void free_vram();
  void execute_now(const char *code, size_t len);
  void call_on_loop();
  void close_vm();
  void free_pending();
  void register_bindings();
  void register_light_bindings();

  LightChannel *resolve_channel(lua_State *L, int arg_idx);
  static VramPixel hsv_to_rgbw(float h, uint8_t s, uint8_t v);

  lua_State *L_{nullptr};
  std::string script_;
  std::vector<LightChannel> lights_;
  char *active_psram_script_{nullptr};
  char *pending_psram_script_{nullptr};
  size_t pending_len_{0};
  bool has_pending_{false};
  bool has_on_loop_{false};
  int max_instructions_{100000};
  void append_log(const char *level, const std::string &msg);
  std::vector<std::string> log_ring_;
  uint32_t log_seq_{0};

  static void *psram_lua_alloc(void *ud, void *ptr, size_t osize, size_t nsize);
  static void watchdog_hook(lua_State *L, lua_Debug *ar);

  static int l_esphome_log(lua_State *L);
  static int l_esp_time_us(lua_State *L);
  static int l_esp_epoch_us(lua_State *L);
  static int l_light_strip(lua_State *L);
  static int l_light_count(lua_State *L);
  static int l_set_led(lua_State *L);
  static int l_get_led(lua_State *L);
  static int l_fill_led(lua_State *L);
  static int l_fill_hsv(lua_State *L);
  static int l_fade_led(lua_State *L);
  static int l_shift_led(lua_State *L);
  static int l_clear_led(lua_State *L);
  static int l_set_buffer(lua_State *L);
  static int l_light_show(lua_State *L);
};

}  // namespace lua_engine
}  // namespace esphome
