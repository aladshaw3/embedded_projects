#include "light_controller.h"
#include <esp_heap_caps.h>

namespace esphome {
namespace light_controller {

bool LightPixel::operator==(const LightPixel &other) const {
    return r == other.r && g == other.g &&
           b == other.b && w == other.w;
}

LightChannel::LightChannel(std::string name, size_t num_leds, bool has_white)
    : name(std::move(name)),
      num_leds(num_leds),
      has_white(has_white) {}

LightChannel::~LightChannel() {
    if (vram != nullptr && deleter) {
    deleter(vram);
  }
  vram = nullptr;
  num_leds = 0;
}

const std::string &LightChannel::Name() const {
    return name;
}

size_t LightChannel::NumberOfLeds() const {
    return num_leds;
}

const LightPixel *LightChannel::Pixels() const {
    return vram;
}

bool LightChannel::Valid() const {
    return vram != nullptr && num_leds > 0;
}

const bool LightChannel::HasWhite() const {
    return has_white;
}

void LightChannel::SetLed(ptrdiff_t idx, LightPixel px) {
    if (!Valid()) return;   
    if (idx >= 0 && static_cast<size_t>(idx) < num_leds) {
        vram[static_cast<size_t>(idx)] = px;
    }
}

bool LightChannel::GetLed(ptrdiff_t idx, LightPixel &out) const {
    if (!Valid() || idx < 0 || static_cast<size_t>(idx) >= num_leds) {
        return false;
    }
    out = vram[static_cast<size_t>(idx)];
    return true;
}

void LightChannel::FillLed(ptrdiff_t start, ptrdiff_t stop, LightPixel color) {
    size_t s_idx = 0, e_idx = 0;
    if (!ClampRange(start, stop, s_idx, e_idx)) return;

    for (size_t i = s_idx; i <= e_idx; ++i) {
        vram[i] = color;
    }
}

void LightChannel::FillHSV(ptrdiff_t start, ptrdiff_t stop, float h_start, float h_end,
                           uint8_t sat, uint8_t val) {
    if (!Valid()) return;
    if (start > stop) {
      std::swap(start, stop);
      std::swap(h_start, h_end);
    }
    if (stop < 0 || static_cast<size_t>(start) >= num_leds) return;

    size_t s_idx = start < 0 ? 0 : static_cast<size_t>(start);
    size_t e_idx = std::min(static_cast<size_t>(stop), num_leds - 1);
    float span = static_cast<float>(e_idx - s_idx);

    float s_norm = static_cast<float>(sat) / 255.0f;
    float v_norm = static_cast<float>(val) / 255.0f;

    for (size_t i = s_idx; i <= e_idx; ++i) {
        float t = (span > 0.0f) ? (static_cast<float>(i - s_idx) / span) : 0.0f;
        int hue = static_cast<int>(h_start + (h_end - h_start) * t);

        float r = 0.0f, g = 0.0f, b = 0.0f;
        esphome::hsv_to_rgb(hue, s_norm, v_norm, r, g, b);

        vram[i].r = static_cast<uint8_t>(r * 255.0f);
        vram[i].g = static_cast<uint8_t>(g * 255.0f);
        vram[i].b = static_cast<uint8_t>(b * 255.0f);
    }
}

void LightChannel::FadeLed(ptrdiff_t start, ptrdiff_t stop, uint8_t amount) {
    size_t s_idx = 0, e_idx = 0;
    if (!ClampRange(start, stop, s_idx, e_idx)) return;

    const uint16_t scale = static_cast<uint16_t>(255 - amount);
    for (size_t i = s_idx; i <= e_idx; ++i) {
        LightPixel &px = vram[i];
        px.r = static_cast<uint8_t>((px.r * scale) >> 8);
        px.g = static_cast<uint8_t>((px.g * scale) >> 8);
        px.b = static_cast<uint8_t>((px.b * scale) >> 8);
        px.w = static_cast<uint8_t>((px.w * scale) >> 8);
    }
}

void LightChannel::ShiftLed(ptrdiff_t step, bool wrap) {
    if (!Valid() || num_leds <= 1 || step == 0) return;

    const size_t n = num_leds;
    if (step > 0) {
        const size_t s = static_cast<size_t>(step) % n;
        if (s == 0) return;
        if (wrap) {
            std::rotate(vram, vram + (n - s), vram + n);
        } else {
            std::memmove(vram + s, vram, (n - s) * sizeof(LightPixel));
            std::memset(vram, 0, s * sizeof(LightPixel));
        }
    } else {
        const size_t s = static_cast<size_t>(-step) % n;
        if (s == 0) return;
        if (wrap) {
            std::rotate(vram, vram + s, vram + n);
        } else {
            std::memmove(vram, vram + s, (n - s) * sizeof(LightPixel));
            std::memset(vram + (n - s), 0, s * sizeof(LightPixel));
        }
    }
}

void LightChannel::ClearLeds() {
    if (Valid()) {
        std::memset(vram, 0, num_leds * sizeof(LightPixel));
    }
}

void LightChannel::SetBuffer(const uint8_t *data, size_t byte_len, size_t start_idx,
                             bool has_white) {
  if (!Valid() || data == nullptr) return;

  const size_t stride = has_white ? 4 : 3;
  const size_t pixel_count = byte_len / stride;
  for (size_t i = 0; i < pixel_count && (start_idx + i) < num_leds; ++i) {
    const size_t off = i * stride;
    vram[start_idx + i] = LightPixel{
        data[off],
        data[off + 1],
        data[off + 2],
        has_white ? data[off + 3] : static_cast<uint8_t>(0),
    };
  }
}

void LightChannel::Render() {
    auto *output = static_cast<light::AddressableLight *>(state->get_output());
    if (output == nullptr) {
        return;
    }
    size_t count = std::min(num_leds, static_cast<size_t>(output->size()));
    for (size_t i = 0; i < count; i++) {
        const LightPixel &px = vram[i];
        (*output)[i] = Color(px.r, px.g, px.b, px.w);
    }
    output->schedule_show();
}

void LightChannel::InitVram(LightPixel *vram, BufferDeleter&& deleter) {
    this->vram = vram;
    this->deleter = std::move(deleter);
}

bool LightChannel::ClampRange(ptrdiff_t &start, ptrdiff_t &stop, size_t &s_idx,
                              size_t &e_idx) const {
  if (!Valid()) return false;
  if (start > stop) std::swap(start, stop);
  if (stop < 0 || static_cast<size_t>(start) >= num_leds) return false;

  s_idx = start < 0 ? 0 : static_cast<size_t>(start);
  e_idx = std::min(static_cast<size_t>(stop), num_leds - 1);
  return s_idx <= e_idx;
}
LightControllerComponent::~LightControllerComponent() {
    if(vram_output_buffer != nullptr) {
        heap_caps_free(vram_output_buffer);
    }
}

void LightControllerComponent::AddLight(const std::string &name,
                                        light::LightState *output) {
  if (output == nullptr) {
    return;
  }
  auto *addressable_output = static_cast<light::AddressableLight *>(output->get_output());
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

  LightChannel ch(name, count, has_white);
  ch.SetState(output);
  this->lights.push_back(std::move(ch));
}

uint8_t *LightControllerComponent::BuildVramSnapshot(size_t *out_len) {
  if (out_len == nullptr) {
    return nullptr;
  }
  *out_len = 0;

  // Packet format:
  // [strip_count: u8]
  // Per strip:
  //   [name_len: u8][name: bytes][led_count: u16 LE][flags: u8 (bit0 = has_white)]
  //   [pixels: led_count * (has_white ? 4 : 3) bytes]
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

  if (this->vram_output_buffer == nullptr || 
    this->vram_output_capacity < total_size) {
      return nullptr;
  }

  size_t pos = 0;
  this->vram_output_buffer[pos++] = static_cast<uint8_t>(valid_strips);

  size_t emitted = 0;
  for (const auto &ch : this->lights) {
    if (!ch.Valid() || emitted >= 255) {
      continue;
    }

    const auto &ch_name = ch.Name();
    const uint8_t nlen = static_cast<uint8_t>(std::min<size_t>(ch_name.size(), 255));
    this->vram_output_buffer[pos++] = nlen;
    std::memcpy(this->vram_output_buffer + pos, ch_name.data(), nlen);
    pos += nlen;

    const uint16_t count = static_cast<uint16_t>(std::min<size_t>(ch.NumberOfLeds(), 65535));
    this->vram_output_buffer[pos++] = static_cast<uint8_t>(count & 0xFF);
    this->vram_output_buffer[pos++] = static_cast<uint8_t>((count >> 8) & 0xFF);

    const bool has_w = ch.HasWhite();
    const uint8_t flags = has_w ? 0x01 : 0x00;
    this->vram_output_buffer[pos++] = flags;

    const LightPixel *pixels = ch.Pixels();
    for (size_t i = 0; i < count; ++i) {
      const LightPixel &px = pixels[i];
      this->vram_output_buffer[pos++] = px.r;
      this->vram_output_buffer[pos++] = px.g;
      this->vram_output_buffer[pos++] = px.b;
      if (has_w) {
        this->vram_output_buffer[pos++] = px.w;
      }
    }
    emitted++;
  }

  *out_len = pos;
  return this->vram_output_buffer;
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
    const uint8_t w_val = (has_white && target_has_white) ? data[off + 3] : static_cast<uint8_t>(0);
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

void LightControllerComponent::Finish() {
  ESP_LOGI("light_ctrl", "Finish Called");

  for (auto &ch : this->lights) {
    size_t count = ch.NumberOfLeds();
    if (count == 0 && ch.GetState() != nullptr) {  // or pull from state->get_output()
      auto *addr = static_cast<light::AddressableLight *>(ch.GetState()->get_output());
      if (addr != nullptr && addr->size() > 0) {
        count = static_cast<size_t>(addr->size());
        ch.SetNumLeds(count);
      }
    }

    if (count > 0 && !ch.Valid()) {
      LightPixel *buf = static_cast<LightPixel *>(
          heap_caps_calloc(count, sizeof(LightPixel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (buf == nullptr) {
        buf = static_cast<LightPixel *>(
            heap_caps_calloc(count, sizeof(LightPixel), MALLOC_CAP_8BIT));
      }
      if (buf != nullptr) {
        ch.InitVram(buf, [](LightPixel *ptr) { heap_caps_free(ptr); });
      }
    }
  }

  if (vram_output_buffer == nullptr) {
    vram_output_capacity = 0;
    for (const auto &ch : this->lights) {
      vram_output_capacity += ch.NumberOfLeds() * sizeof(LightPixel);
    }
    if (vram_output_capacity > 0) {
      vram_output_buffer = static_cast<uint8_t *>(
          heap_caps_malloc(vram_output_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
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

void LightControllerComponent::setup() {

}

void LightControllerComponent::loop() {
     this->on_loop_callbacks_.call();
}

float LightControllerComponent::get_setup_priority() const {
    return setup_priority::AFTER_CONNECTION; 
}

};
};