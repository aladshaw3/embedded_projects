#pragma once
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include <cstddef>
#include <cstdint>
#include <esp_heap_caps.h>
#include <string>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace esphome {
namespace light_controller {
class LightControllerComponent;
}  // namespace light_controller

namespace light_scripting_engine {

//constexpr size_t kMaxScriptSize = 1024 * 512;
constexpr size_t kMaxScriptSize = 1024 * 100;
constexpr size_t kMaxLogLines = 50;
constexpr size_t kMaxLogLineLen = 256;
constexpr size_t kLuaArenaSize = 1024 * 1000;  // 1 MB pre-allocated PSRAM arena for Lua VM

class LightScriptingEngineComponent : public Component {
 public:
  LightScriptingEngineComponent();
  ~LightScriptingEngineComponent();

  std::string GetJsonLogs() const;
  void ClearLogs();
  void QueueScript(const std::string &script);
  void QueueScript(char *psram_ptr, size_t len);

  // ESP HOME SECTION
  void setup() override;
  void loop() override;
  float get_setup_priority() const override;
  void set_max_instructions(int max_instructions) { this->max_instructions_ = max_instructions; }
  void set_light_controller(light_controller::LightControllerComponent *controller) {
    this->light_controller_ = controller;
  }
  // Used to set the inital script from yaml
  void set_script(const std::string &script);

 protected:
  void StopVM();
  void ExecuteCode(const char *code, size_t len);

  char *ActiveScript{nullptr};
  char *PendingScript{nullptr};

 private:
  static void *psram_lua_alloc(void *ud, void *ptr, size_t osize, size_t nsize);
  static void watchdog_hook(lua_State *L, lua_Debug *ar);
  static int l_esphome_log(lua_State *L);
  static int l_esp_time_us(lua_State *L);
  static int l_esp_epoch_us(lua_State *L);

  void append_log(const char *level, const char *msg);
  void register_bindings();
  void register_light_controller_bindings();
  void call_on_loop();
  void *arena_alloc(size_t size);
  void arena_reset();

  // Allocated in constructor, freed in destructor
  char *log_buffer_{nullptr};
  uint8_t *lua_arena_{nullptr};

  size_t active_script_len_{0};
  size_t pending_script_len_{0};
  size_t arena_offset_{0};
  size_t log_head_{0};
  size_t log_count_{0};
  uint32_t log_seq_{0};
  int max_instructions_{100000};
  bool has_pending_{false};
  bool has_on_loop_{false};

  lua_State *L_{nullptr};
  light_controller::LightControllerComponent *light_controller_{nullptr};
  std::string initial_script_;
};

}  // namespace light_scripting_engine
}  // namespace esphome