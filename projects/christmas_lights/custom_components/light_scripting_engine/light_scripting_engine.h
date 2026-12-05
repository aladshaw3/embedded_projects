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
namespace light_scripting_engine {

class LightScriptingEngineComponent : public Component {
};

};
};