#include "light_controller.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace esphome {
namespace light_controller {

namespace {
/// @todo move to psram pointer
std::vector<uint8_t> g_snapshot_buf;
}  // namespace

bool LightPixel::operator==(const LightPixel &other) const {
  return r == other.r && g == other.g && b == other.b && w == other.w;
}

LightChannel::LightChannel(std::string name, size_t num_leds, bool has_white)
    : name(std::move(name)), num_leds(num_leds), has_white(has_white) {}

light::AddressableLight *LightChannel::Output() const {
  if (this->state == nullptr) {
    return nullptr;
  }
  return static_cast<light::AddressableLight *>(this->state->get_output());
}

size_t LightChannel::ActiveCount(const light::AddressableLight *out) const {
  if (out == nullptr || this->num_leds == 0) {
    return 0;
  }
  return std::min(this->num_leds, static_cast<size_t>(out->size()));
}

const std::string &LightChannel::Name() const { return name; }

size_t LightChannel::NumberOfLeds() const { return num_leds; }

bool LightChannel::Valid() const {
  auto *out = Output();
  return out != nullptr && ActiveCount(out) > 0;
}

bool LightChannel::HasWhite() const { return has_white; }

void LightChannel::SetLed(ptrdiff_t idx, LightPixel px) {
  auto *out = Output();
  const size_t count = ActiveCount(out);
  if (count == 0 || idx < 0 || static_cast<size_t>(idx) >= count) {
    return;
  }
  (*out)[static_cast<size_t>(idx)] = Color(px.r, px.g, px.b, px.w);
}

bool LightChannel::GetLed(ptrdiff_t idx, LightPixel &out_px) const {
  auto *out = Output();
  const size_t count = ActiveCount(out);
  if (count == 0 || idx < 0 || static_cast<size_t>(idx) >= count) {
    return false;
  }
  const Color c = (*out)[static_cast<size_t>(idx)].get();
  out_px = LightPixel{c.r, c.g, c.b, c.w};
  return true;
}

void LightChannel::FillLed(ptrdiff_t start, ptrdiff_t stop, LightPixel color) {
  auto *out = Output();
  size_t s_idx = 0, e_idx = 0;
  if (!ClampRange(start, stop, s_idx, e_idx)) {
    return;
  }

  const Color col(color.r, color.g, color.b, color.w);
  for (size_t i = s_idx; i <= e_idx; ++i) {
    (*out)[i] = col;
  }
}

void LightChannel::FillHSV(ptrdiff_t start, ptrdiff_t stop, float h_start, float h_end,
                           uint8_t sat, uint8_t val) {
  auto *out = Output();
  const size_t count = ActiveCount(out);
  if (count == 0) {
    return;
  }
  if (start > stop) {
    std::swap(start, stop);
    std::swap(h_start, h_end);
  }
  if (stop < 0 || static_cast<size_t>(start) >= count) {
    return;
  }

  const size_t s_idx = start < 0 ? 0 : static_cast<size_t>(start);
  const size_t e_idx = std::min(static_cast<size_t>(stop), count - 1);
  const float span = static_cast<float>(e_idx - s_idx);
  const float s_norm = static_cast<float>(sat) / 255.0f;
  const float v_norm = static_cast<float>(val) / 255.0f;

  for (size_t i = s_idx; i <= e_idx; ++i) {
    const float t = (span > 0.0f) ? (static_cast<float>(i - s_idx) / span) : 0.0f;
    const int hue = static_cast<int>(h_start + (h_end - h_start) * t);

    float r = 0.0f, g = 0.0f, b = 0.0f;
    esphome::hsv_to_rgb(hue, s_norm, v_norm, r, g, b);

    const Color prev = (*out)[i].get();
    (*out)[i] = Color(static_cast<uint8_t>(r * 255.0f),
                      static_cast<uint8_t>(g * 255.0f),
                      static_cast<uint8_t>(b * 255.0f),
                      prev.w);
  }
}

void LightChannel::FadeLed(ptrdiff_t start, ptrdiff_t stop, uint8_t amount) {
  auto *out = Output();
  size_t s_idx = 0, e_idx = 0;
  if (!ClampRange(start, stop, s_idx, e_idx)) {
    return;
  }

  const uint16_t scale = static_cast<uint16_t>(255 - amount);
  for (size_t i = s_idx; i <= e_idx; ++i) {
    const Color c = (*out)[i].get();
    (*out)[i] = Color(static_cast<uint8_t>((c.r * scale) >> 8),
                      static_cast<uint8_t>((c.g * scale) >> 8),
                      static_cast<uint8_t>((c.b * scale) >> 8),
                      static_cast<uint8_t>((c.w * scale) >> 8));
  }
}

void LightChannel::ShiftLed(ptrdiff_t step, bool wrap) {
  auto *out = Output();
  const size_t n = ActiveCount(out);
  if (n <= 1 || step == 0) {
    return;
  }

  std::vector<Color> buf(n);
  for (size_t i = 0; i < n; ++i) {
    buf[i] = (*out)[i].get();
  }

  if (step > 0) {
    const size_t s = static_cast<size_t>(step) % n;
    if (s == 0) {
      return;
    }
    if (wrap) {
      std::rotate(buf.begin(), buf.begin() + (n - s), buf.end());
    } else {
      std::memmove(&buf[s], &buf[0], (n - s) * sizeof(Color));
      std::fill(buf.begin(), buf.begin() + s, Color(0, 0, 0, 0));
    }
  } else {
    const size_t s = static_cast<size_t>(-step) % n;
    if (s == 0) {
      return;
    }
    if (wrap) {
      std::rotate(buf.begin(), buf.begin() + s, buf.end());
    } else {
      std::memmove(&buf[0], &buf[s], (n - s) * sizeof(Color));
      std::fill(buf.begin() + (n - s), buf.end(), Color(0, 0, 0, 0));
    }
  }

  for (size_t i = 0; i < n; ++i) {
    (*out)[i] = buf[i];
  }
}

void LightChannel::ClearLeds() {
  auto *out = Output();
  const size_t count = ActiveCount(out);
  if (count == 0) {
    return;
  }
  const Color black(0, 0, 0, 0);
  for (size_t i = 0; i < count; ++i) {
    (*out)[i] = black;
  }
}

void LightChannel::SetBuffer(const uint8_t *data, size_t byte_len, size_t start_idx,
                             bool has_white) {
  auto *out = Output();
  const size_t count = ActiveCount(out);
  if (count == 0 || data == nullptr) {
    return;
  }

  const size_t stride = has_white ? 4 : 3;
  const size_t pixel_count = byte_len / stride;
  for (size_t i = 0; i < pixel_count && (start_idx + i) < count; ++i) {
    const size_t off = i * stride;
    (*out)[start_idx + i] = Color(
        data[off],
        data[off + 1],
        data[off + 2],
        has_white ? data[off + 3] : static_cast<uint8_t>(0));
  }
}

void LightChannel::Render() {
  auto *out = Output();
  if (out == nullptr) {
    return;
  }
  out->schedule_show();
}

void LightChannel::SetState(light::LightState *s) {
    this->state = s;
}

light::LightState *LightChannel::GetState() const {
    return this->state;
}

void LightChannel::SetNumLeds(size_t count) {
    this->num_leds = count;
}

bool LightChannel::ClampRange(ptrdiff_t &start, ptrdiff_t &stop, size_t &s_idx,
                              size_t &e_idx) const {
  auto *out = Output();
  const size_t count = ActiveCount(out);
  if (count == 0) {
    return false;
  }
  if (start > stop) {
    std::swap(start, stop);
  }
  if (stop < 0 || static_cast<size_t>(start) >= count) {
    return false;
  }

  s_idx = start < 0 ? 0 : static_cast<size_t>(start);
  e_idx = std::min(static_cast<size_t>(stop), count - 1);
  return s_idx <= e_idx;
}

void LightControllerComponent::AddLight(const std::string &name,
                                        light::LightState *output) {
  if (output == nullptr) {
    return;
  }
  auto *addressable_output =
      static_cast<light::AddressableLight *>(output->get_output());
  if (addressable_output == nullptr) {
    return;
  }
  const size_t count = static_cast<size_t>(addressable_output->size());
  if (count == 0) {
    return;
  }
  auto traits = output->get_traits();
  const bool has_white = light::has_capability(
      traits.get_supported_color_modes(), light::ColorCapability::WHITE);
  ESP_LOGI("light_ctrl", "AddLight '%s': addr=%p size=%zu has_white=%d",
         name.c_str(), addressable_output, count, has_white);
  LightChannel ch(name, count, has_white);
  ch.SetState(output);
  this->lights.push_back(std::move(ch));
}

uint8_t *LightControllerComponent::BuildVramSnapshot(size_t *out_len) {
  if (out_len == nullptr) {
    return nullptr;
  }
  *out_len = 0;

  size_t total_size = 1;
  size_t valid_strips = 0;

  for (const auto &ch : this->lights) {
    if (!ch.Valid() || valid_strips >= 255) {
      continue;
    }
    const size_t nlen = std::min<size_t>(ch.Name().size(), 255);
    const size_t count = std::min<size_t>(ch.NumberOfLeds(), 65535);
    const size_t bpp = ch.HasWhite() ? 4 : 3;
    total_size += 1 + nlen + 2 + 1 + (count * bpp);
    valid_strips++;
  }

  if (total_size > kMaxVramSize) {
    return nullptr;
  }

  g_snapshot_buf.resize(total_size);
  size_t pos = 0;
  g_snapshot_buf[pos++] = static_cast<uint8_t>(valid_strips);

  size_t emitted = 0;
  for (const auto &ch : this->lights) {
    if (!ch.Valid() || emitted >= 255) {
      continue;
    }
    auto *out = static_cast<light::AddressableLight *>(ch.GetState()->get_output());
    const size_t avail = std::min<size_t>(ch.NumberOfLeds(), static_cast<size_t>(out->size()));
    const uint16_t count = static_cast<uint16_t>(std::min<size_t>(avail, 65535));

    const auto &ch_name = ch.Name();
    const uint8_t nlen = static_cast<uint8_t>(std::min<size_t>(ch_name.size(), 255));
    g_snapshot_buf[pos++] = nlen;
    std::memcpy(g_snapshot_buf.data() + pos, ch_name.data(), nlen);
    pos += nlen;

    g_snapshot_buf[pos++] = static_cast<uint8_t>(count & 0xFF);
    g_snapshot_buf[pos++] = static_cast<uint8_t>((count >> 8) & 0xFF);

    const bool has_w = ch.HasWhite();
    g_snapshot_buf[pos++] = has_w ? 0x01 : 0x00;

    for (size_t i = 0; i < count; ++i) {
      const Color c = (*out)[i].get();
      g_snapshot_buf[pos++] = c.r;
      g_snapshot_buf[pos++] = c.g;
      g_snapshot_buf[pos++] = c.b;
      if (has_w) {
        g_snapshot_buf[pos++] = c.w;
      }
    }
    emitted++;
  }

  *out_len = pos;
  return g_snapshot_buf.data();
}

bool LightControllerComponent::WriteVramBytes(const std::string &strip_id, size_t offset,
                                                const uint8_t *data, size_t byte_len,
                                                bool has_white, bool show) {
  if (this->lights.empty() || data == nullptr || byte_len == 0) {
    return false;
  }

  LightChannel *target = nullptr;
  if (strip_id.empty()) {
    target = &this->lights[0];
  } else {
    char *endptr = nullptr;
    long idx = std::strtol(strip_id.c_str(), &endptr, 10);
    if (endptr != strip_id.c_str() && *endptr == '\0' && idx >= 1 &&
        static_cast<size_t>(idx) <= this->lights.size()) {
      target = &this->lights[static_cast<size_t>(idx) - 1];
    } else {
      for (auto &ch : this->lights) {
        if (ch.Name() == strip_id) {
          target = &ch;
          break;
        }
      }
    }
  }

  if (target == nullptr || !target->Valid() || offset >= target->NumberOfLeds()) {
    return false;
  }

  const size_t stride = has_white ? 4 : 3;
  const size_t pixel_count = byte_len / stride;
  if (pixel_count == 0) {
    return false;
  }

  const size_t limit = std::min(pixel_count, target->NumberOfLeds() - offset);
  const bool target_has_white = target->HasWhite();

  for (size_t i = 0; i < limit; ++i) {
    const size_t off = i * stride;
    const uint8_t w_val =
        (has_white && target_has_white) ? data[off + 3] : static_cast<uint8_t>(0);
    target->SetLed(static_cast<ptrdiff_t>(offset + i),
                   LightPixel{
                       data[off],
                       data[off + 1],
                       data[off + 2],
                       w_val,
                   });
  }

  if (show) {
    target->Render();
  }

  return true;
}

void LightControllerComponent::FinishedAdding() {
  ESP_LOGI("light_ctrl", "FinishedAdding Called");
  for (auto &ch : this->lights) {
    if (ch.NumberOfLeds() == 0 && ch.GetState() != nullptr) {
      auto *addr =
          static_cast<light::AddressableLight *>(ch.GetState()->get_output());
      if (addr != nullptr && addr->size() > 0) {
        ch.SetNumLeds(static_cast<size_t>(addr->size()));
      }
    }
  }
}

LightChannel *LightControllerComponent::GetChannel(const std::string &name) {
  for (auto &ch : this->lights) {
    if (ch.Name() == name) {
      return &ch;
    }
  }
  return nullptr;
}

void LightControllerComponent::RenderAll() {
  for (auto &ch : this->lights) {
    ch.Render();
  }
}

void LightControllerComponent::setup() {}

void LightControllerComponent::loop() { this->on_loop_callbacks_.call(); }

float LightControllerComponent::get_setup_priority() const {
  return setup_priority::AFTER_CONNECTION;
}

}  // namespace light_controller
}  // namespace esphome