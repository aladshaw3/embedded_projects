#pragma once

#include "light_show_storage.h"
#include "esphome/core/component.h"
#include <cstddef>
#include <string>
#include <vector>

namespace esphome {
namespace light_show {

class LightShowSdcardStorage : public Component, public LightShowStorage {
 public:
  explicit LightShowSdcardStorage(size_t max_script_size = 1048576);
  ~LightShowSdcardStorage() override;

  void setup() override;
  float get_setup_priority() const override;

  void set_mount_path(const std::string &path);

  bool is_mounted() const override;
  bool save_script(const std::string &filename, const char *data, size_t len) override;
  bool load_script_into(const std::string &filename, char *dst, size_t dst_cap, size_t &out_len) override;
  bool read_script_text(const std::string &filename, size_t max_len, std::string &out_text, int &out_code) override;
  bool delete_script(const std::string &filename) override;
  void list_lua_files(std::vector<std::string> &out_files) const override;

  void save_active_script(const std::string &filename) override;
  bool load_active_script(char *buf, size_t buf_cap) override;

 protected:
  bool mount_sdcard();

  std::string mount_path_{""};
  size_t max_script_size_{1048576};
  char *read_scratch_buf_{nullptr};
  bool mounted_{false};
};

}  // namespace light_show
}  // namespace esphome