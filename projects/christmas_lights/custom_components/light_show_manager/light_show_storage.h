#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace esphome {
namespace light_show {

class LightShowStorage {
 public:
  virtual ~LightShowStorage() = default;
  virtual bool is_mounted() const = 0;
  virtual bool save_script(const std::string &filename, const char *data, size_t len) = 0;
  virtual bool load_script_into(const std::string &filename, char *dst, size_t dst_cap, size_t &out_len) = 0;
  virtual bool read_script_text(const std::string &filename, size_t max_len, std::string &out_text, int &out_code) = 0;
  virtual bool delete_script(const std::string &filename) = 0;
  virtual void list_lua_files(std::vector<std::string> &out_files) const = 0;
  virtual void save_active_script(const std::string &filename) = 0;
  virtual bool load_active_script(char *buf, size_t buf_cap) = 0;
};

}  // namespace light_show
}  // namespace esphome