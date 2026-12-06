#pragma once

#include "esphome/core/component.h"
#include "esphome/core/log.h"
#include "../light_scripting_engine/light_scripting_engine.h"
#include "light_show_storage.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace light_controller {
class LightControllerComponent;
}  // namespace light_controller
namespace light_show {



class LightShowManager : public Component {
 public:
  explicit LightShowManager(size_t max_script_size = 1048576, size_t max_vram_snap_size = 262144);
  ~LightShowManager();

  void setup() override;
  void loop() override;
  float get_setup_priority() const override;

  void set_scripting_engine(light_scripting_engine::LightScriptingEngineComponent *engine);
  void set_storage(LightShowStorage *storage);

  bool select_and_run_script(const std::string &filename);
  bool upload_and_run_script(const std::string &raw_filename, const uint8_t *data, size_t len,
                             std::string &status_out);
  bool delete_script(const std::string &raw_filename, std::string &status_out);
  bool read_script(const std::string &raw_filename, std::string &content_out, int &http_code);
  std::string list_scripts_json() const;
  void list_scripts(std::vector<std::string> &out_files) const;
  std::string get_logs_json() const;

  bool write_vram(const std::string &strip_id, size_t offset, const uint8_t *data, size_t len, bool has_white,
                  bool show);
  const uint8_t *prepare_vram_snapshot(size_t &out_len);

  char *staging_buffer();
  size_t staging_capacity() const;
  void reset_staging();
  bool append_staging(const uint8_t *data, size_t len, size_t expected_total = 0);
  size_t staging_len() const;
  bool staging_overflow() const;
  void set_controller(light_controller::LightControllerComponent *controller);
  const std::string &active_script() const;
  uint32_t script_generation() const;
  light_scripting_engine::LightScriptingEngineComponent *engine() const;
  bool clear_script(std::string &status_out);
 protected:
  light_controller::LightControllerComponent *controller_{nullptr};
  std::string sanitize_filename(const std::string &raw) const;

  light_scripting_engine::LightScriptingEngineComponent *engine_{nullptr};
  LightShowStorage *storage_{nullptr};

  size_t max_script_size_{1048576};
  size_t staging_cap_{0};
  size_t staging_len_{0};
  bool staging_overflow_{false};
  char *staging_buf_{nullptr};

  size_t script_load_cap_{0};
  char *script_load_buf_{nullptr};

  size_t snap_cap_{0};
  uint8_t *snap_buf_{nullptr};

  std::string active_script_{"main.lua"};
  uint32_t script_generation_{0};
};

}  // namespace light_show
}  // namespace esphome