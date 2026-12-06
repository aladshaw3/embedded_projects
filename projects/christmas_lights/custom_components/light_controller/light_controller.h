#pragma once
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/light/addressable_light.h"
#include "esphome/components/light/color_mode.h"
#include "esphome/core/automation.h"
#include <cstdint>
#include <memory>
#include <vector>

namespace esphome {
namespace light_controller {

const uint32_t kMaxVramSize = 1000 * 4 + 256;

enum class BlendMode : uint8_t {
  REPLACE = 0,
  ADD = 1,
  MAX_LIGHTEN = 2,
};

struct LightPixel {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint8_t w;

  bool operator==(const LightPixel &other) const;
};

class LightChannel {
  public:
    LightChannel(std::string name, size_t num_leds, bool has_white);
    ~LightChannel() = default;

    LightChannel(const LightChannel &) = delete;
    LightChannel &operator=(const LightChannel &) = delete;
    LightChannel(LightChannel &&) = default;
    LightChannel &operator=(LightChannel &&) = default;

    const std::string &Name() const;
    size_t NumberOfLeds() const;
    bool Valid() const;
    bool HasWhite() const;

    void SetLed(ptrdiff_t idx, LightPixel px);
    bool GetLed(ptrdiff_t idx, LightPixel &out) const;
    void FillLed(ptrdiff_t start, ptrdiff_t stop, LightPixel color);
    void FillHSV(ptrdiff_t start, ptrdiff_t stop, float h_start, float h_end,
                 uint8_t sat = 255, uint8_t val = 255);
    void FadeLed(ptrdiff_t start, ptrdiff_t stop, uint8_t amount);
    void ShiftLed(ptrdiff_t step, bool wrap);
    void ClearLeds();
    void SetBuffer(const uint8_t *data, size_t byte_len, size_t start_idx, bool has_white);

    // [A] Repeating palette/flag tiler with wrap-around and signed phase offset
    void FillPattern(const LightPixel *pattern, size_t pattern_len,
                     size_t repeat, ptrdiff_t phase, bool blend_over = false);

    // [B] Copy or mirror a span of LEDs onto another position
    void CopySpan(size_t src_start, size_t dst_start, size_t len, bool mirror = false);

    // [C] Composite a raw RGB/RGBW buffer with blend modes
    void OverlayBuffer(const uint8_t *data, size_t byte_len, size_t start_idx,
                       bool has_white, BlendMode mode = BlendMode::REPLACE);

    // [D] Procedural sine/triangle wave across LEDs between two colors
    void FillWave(LightPixel c1, LightPixel c2, float cycles, float phase,
                  bool triangle = false);

    void StampPattern(ptrdiff_t start_pixel,
                                const LightPixel *pattern,
                                size_t pattern_len,
                                size_t repeat = 1,
                                size_t pattern_repeats = 1);

    void Render();
    void SetState(light::LightState *s);
    light::LightState *GetState() const;
    void SetNumLeds(size_t count);

  protected:
    light::AddressableLight *Output() const;
    size_t ActiveCount(const light::AddressableLight *out) const;
    bool ClampRange(ptrdiff_t &start, ptrdiff_t &stop, size_t &s_idx,
                    size_t &e_idx) const;

    std::string name;
    light::LightState *state{nullptr};
    size_t num_leds{0};
    bool has_white{false};
    mutable std::vector<Color> shift_buf_;
    mutable std::vector<Color> copy_buf_;
    mutable std::vector<Color> pattern_buf_;
};

class LightControllerComponent : public Component {
  public:
    ~LightControllerComponent() = default;

    void AddLight(const std::string &name, light::LightState *state);
    uint8_t *BuildVramSnapshot(size_t *out_len);
    bool WriteVramBytes(const std::string &strip_id, size_t offset,
                        const uint8_t *data, size_t byte_len, bool has_white, bool show);
    void FinishedAdding();
    LightChannel *GetChannel(const std::string &name);
    void RenderAll();

    // ESP HOME SECTION
    void setup() override;
    void loop() override;
    float get_setup_priority() const override;
    template <typename F>
    void add_on_loop_callback(F &&callback) {
      this->on_loop_callbacks_.add(std::forward<F>(callback));
    }

  protected:
    CallbackManager<void()> on_loop_callbacks_{};
    std::vector<std::unique_ptr<LightChannel>> lights;
};

}  // namespace light_controller
}  // namespace esphome