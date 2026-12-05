#pragma once
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/light/addressable_light.h"
#include "esphome/components/light/color_mode.h"
#include "esphome/core/automation.h"

namespace esphome {
namespace light_controller {

const uint32_t kMaxVramSize = 1000 * 4;

struct LightPixel {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint8_t w;

  bool operator==(const LightPixel &other) const;
};

class LightChannel {
  public:
    using BufferDeleter = std::function<void(LightPixel *)>;
    LightChannel(std::string name, size_t num_leds,
                bool has_white);
    ~LightChannel();

    const std::string &Name() const;
    size_t NumberOfLeds() const;
    const LightPixel *Pixels() const;
    bool Valid() const;
    const bool HasWhite() const;

    void SetLed(ptrdiff_t idx, LightPixel px);
    bool GetLed(ptrdiff_t idx, LightPixel &out) const;
    void FillLed(ptrdiff_t start, ptrdiff_t stop, LightPixel color);
    void FillHSV(ptrdiff_t start, ptrdiff_t stop, float h_start, float h_end,
                 uint8_t sat = 255, uint8_t val = 255);
    void FadeLed(ptrdiff_t start, ptrdiff_t stop, uint8_t amount);
    void ShiftLed(ptrdiff_t step, bool wrap);
    void ClearLeds();
    void SetBuffer(const uint8_t *data, size_t byte_len, size_t start_idx, bool has_white);
    void Render();
    void InitVram(LightPixel *vram, BufferDeleter&& deleter);
    void SetState(light::LightState *s) { this->state = s; }
    light::LightState *GetState() const { return this->state; }
    void SetNumLeds(size_t count) { this->num_leds = count; }
  protected:
    bool ClampRange(ptrdiff_t &start, ptrdiff_t &stop, size_t &s_idx,
                    size_t &e_idx) const;
    std::string name;
    light::LightState *state{nullptr};
    LightPixel *vram{nullptr};
    size_t num_leds{0};
    bool has_white{false};
    BufferDeleter deleter{};
};

class LightControllerComponent : public Component {
  public:
    ~LightControllerComponent();

    void AddLight(const std::string &name, light::LightState *state);
    uint8_t *BuildVramSnapshot(size_t *out_len);
    bool WriteVramBytes(const std::string &strip_id, size_t offset, 
        const uint8_t *data, size_t byte_len, bool has_white, bool show);
    void Finish();
    LightChannel *GetChannel(const std::string &name);

    // esphome overrides
    void setup() override;
    void loop() override;
    float get_setup_priority() const override;

    template <typename F>
    void add_on_loop_callback(F &&callback) {
      this->on_loop_callbacks_.add(std::forward<F>(callback));
    }

  protected:
    CallbackManager<void()> on_loop_callbacks_{};
    std::vector<LightChannel> lights;
    uint8_t *vram_output_buffer{nullptr};
    uint32_t vram_output_capacity{0};
};

};
};