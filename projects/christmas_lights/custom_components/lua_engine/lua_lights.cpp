#include "lua_engine.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace esphome {
  namespace lua_engine {

    static const char *const TAG = "lua_lights";

    void LuaEngineComponent::init_vram() {
      this->free_vram();
      for (auto &ch : this->lights_) {
	if (ch.state == nullptr) continue;
	auto *strip = static_cast<light::AddressableLight *>(ch.state->get_output());
	if (strip == nullptr || strip->size() <= 0) continue;

	ch.num_leds = static_cast<size_t>(strip->size());
	ch.vram = static_cast<VramPixel *>(
					   heap_caps_calloc(ch.num_leds, sizeof(VramPixel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
	if (ch.vram != nullptr) {
	  ESP_LOGI(TAG, "Allocated %zu bytes PSRAM VRAM for '%s' (%zu LEDs)",
		   ch.num_leds * sizeof(VramPixel), ch.name.c_str(), ch.num_leds);
	} else {
	  ESP_LOGE(TAG, "Failed to allocate PSRAM VRAM for '%s'", ch.name.c_str());
	}
      }
    }

    void LuaEngineComponent::free_vram() {
      for (auto &ch : this->lights_) {
	if (ch.vram != nullptr) {
	  heap_caps_free(ch.vram);
	  ch.vram = nullptr;
	}
	ch.num_leds = 0;
      }
    }

    LightChannel *LuaEngineComponent::resolve_channel(lua_State *L, int arg_idx) {
      if (lua_type(L, arg_idx) == LUA_TNUMBER) {
	lua_Integer id = lua_tointeger(L, arg_idx);
	if (id >= 1 && static_cast<size_t>(id) <= this->lights_.size()) {
	  LightChannel *ch = &this->lights_[id - 1];
	  return ch->vram != nullptr ? ch : nullptr;
	}
	return nullptr;
      }
      if (lua_type(L, arg_idx) == LUA_TSTRING) {
	const char *name = lua_tostring(L, arg_idx);
	for (auto &ch : this->lights_) {
	  if (ch.name == name) {
	    return ch.vram != nullptr ? &ch : nullptr;
	  }
	}
      }
      return nullptr;
    }

    VramPixel LuaEngineComponent::hsv_to_rgbw(float h, uint8_t s, uint8_t v) {
      h = std::fmod(h, 360.0f);
      if (h < 0.0f) h += 360.0f;
      float sf = s / 255.0f;
      float vf = v / 255.0f;
      float c = vf * sf;
      float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
      float m = vf - c;

      float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;
      if (h < 60.0f) { r1 = c; g1 = x; }
      else if (h < 120.0f) { r1 = x; g1 = c; }
      else if (h < 180.0f) { g1 = c; b1 = x; }
      else if (h < 240.0f) { g1 = x; b1 = c; }
      else if (h < 300.0f) { r1 = x; b1 = c; }
      else { r1 = c; b1 = x; }

      return VramPixel{
	static_cast<uint8_t>((r1 + m) * 255.0f + 0.5f),
	static_cast<uint8_t>((g1 + m) * 255.0f + 0.5f),
	static_cast<uint8_t>((b1 + m) * 255.0f + 0.5f),
	0,
      };
    }

    int LuaEngineComponent::l_light_strip(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      const char *name = luaL_checkstring(L, 1);
      for (size_t i = 0; i < self->lights_.size(); i++) {
	if (self->lights_[i].name == name) {
	  lua_pushinteger(L, static_cast<lua_Integer>(i + 1));
	  return 1;
	}
      }
      lua_pushnil(L);
      return 1;
    }

    int LuaEngineComponent::l_light_count(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      lua_pushinteger(L, ch != nullptr ? static_cast<lua_Integer>(ch->num_leds) : 0);
      return 1;
    }

    int LuaEngineComponent::l_set_led(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr) return 0;
      lua_Integer idx = luaL_checkinteger(L, 2);
      if (idx >= 0 && static_cast<size_t>(idx) < ch->num_leds) {
	ch->vram[idx] = VramPixel{
	  static_cast<uint8_t>(luaL_checkinteger(L, 3)),
	  static_cast<uint8_t>(luaL_checkinteger(L, 4)),
	  static_cast<uint8_t>(luaL_checkinteger(L, 5)),
	  static_cast<uint8_t>(luaL_optinteger(L, 6, 0)),
	};
      }
      return 0;
    }

    int LuaEngineComponent::l_get_led(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      lua_Integer idx = luaL_checkinteger(L, 2);
      if (ch == nullptr || idx < 0 || static_cast<size_t>(idx) >= ch->num_leds) return 0;
      const VramPixel &px = ch->vram[idx];
      lua_pushinteger(L, px.r);
      lua_pushinteger(L, px.g);
      lua_pushinteger(L, px.b);
      lua_pushinteger(L, px.w);
      return 4;
    }

    int LuaEngineComponent::l_fill_led(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->num_leds == 0) return 0;

      lua_Integer start = luaL_checkinteger(L, 2);
      lua_Integer stop = luaL_checkinteger(L, 3);
      if (start > stop) std::swap(start, stop);
      if (stop < 0 || static_cast<size_t>(start) >= ch->num_leds) return 0;

      size_t s_idx = start < 0 ? 0 : static_cast<size_t>(start);
      size_t e_idx = std::min(static_cast<size_t>(stop), ch->num_leds - 1);

      VramPixel color{
	static_cast<uint8_t>(luaL_checkinteger(L, 4)),
	static_cast<uint8_t>(luaL_checkinteger(L, 5)),
	static_cast<uint8_t>(luaL_checkinteger(L, 6)),
	static_cast<uint8_t>(luaL_optinteger(L, 7, 0)),
      };
      for (size_t i = s_idx; i <= e_idx; i++) {
	ch->vram[i] = color;
      }
      return 0;
    }

    int LuaEngineComponent::l_fill_hsv(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->num_leds == 0) return 0;

      lua_Integer start = luaL_checkinteger(L, 2);
      lua_Integer stop = luaL_checkinteger(L, 3);
      float h_start = static_cast<float>(luaL_checknumber(L, 4));
      float h_end = static_cast<float>(luaL_checknumber(L, 5));
      uint8_t sat = static_cast<uint8_t>(luaL_optinteger(L, 6, 255));
      uint8_t val = static_cast<uint8_t>(luaL_optinteger(L, 7, 255));

      if (start > stop) {
	std::swap(start, stop);
	std::swap(h_start, h_end);
      }
      if (stop < 0 || static_cast<size_t>(start) >= ch->num_leds) return 0;

      size_t s_idx = start < 0 ? 0 : static_cast<size_t>(start);
      size_t e_idx = std::min(static_cast<size_t>(stop), ch->num_leds - 1);
      float span = static_cast<float>(e_idx - s_idx);

      for (size_t i = s_idx; i <= e_idx; i++) {
	float t = (span > 0.0f) ? (static_cast<float>(i - s_idx) / span) : 0.0f;
	ch->vram[i] = hsv_to_rgbw(h_start + (h_end - h_start) * t, sat, val);
      }
      return 0;
    }

    int LuaEngineComponent::l_fade_led(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->num_leds == 0) return 0;

      lua_Integer start = luaL_checkinteger(L, 2);
      lua_Integer stop = luaL_checkinteger(L, 3);
      uint8_t amount = static_cast<uint8_t>(luaL_checkinteger(L, 4));
      uint16_t scale = 255 - amount;

      if (start > stop) std::swap(start, stop);
      if (stop < 0 || static_cast<size_t>(start) >= ch->num_leds) return 0;

      size_t s_idx = start < 0 ? 0 : static_cast<size_t>(start);
      size_t e_idx = std::min(static_cast<size_t>(stop), ch->num_leds - 1);

      for (size_t i = s_idx; i <= e_idx; i++) {
	VramPixel &px = ch->vram[i];
	px.r = static_cast<uint8_t>((px.r * scale) >> 8);
	px.g = static_cast<uint8_t>((px.g * scale) >> 8);
	px.b = static_cast<uint8_t>((px.b * scale) >> 8);
	px.w = static_cast<uint8_t>((px.w * scale) >> 8);
      }
      return 0;
    }

    int LuaEngineComponent::l_shift_led(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->num_leds <= 1) return 0;

      lua_Integer step = luaL_checkinteger(L, 2);
      bool wrap = lua_toboolean(L, 3) != 0;
      if (step == 0) return 0;

      size_t n = ch->num_leds;
      if (step > 0) {
	size_t s = static_cast<size_t>(step) % n;
	if (s == 0) return 0;
	if (wrap) {
	  std::rotate(ch->vram, ch->vram + (n - s), ch->vram + n);
	} else {
	  std::memmove(ch->vram + s, ch->vram, (n - s) * sizeof(VramPixel));
	  std::memset(ch->vram, 0, s * sizeof(VramPixel));
	}
      } else {
	size_t s = static_cast<size_t>(-step) % n;
	if (s == 0) return 0;
	if (wrap) {
	  std::rotate(ch->vram, ch->vram + s, ch->vram + n);
	} else {
	  std::memmove(ch->vram, ch->vram + s, (n - s) * sizeof(VramPixel));
	  std::memset(ch->vram + (n - s), 0, s * sizeof(VramPixel));
	}
      }
      return 0;
    }

    int LuaEngineComponent::l_clear_led(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch != nullptr && ch->num_leds > 0) {
	std::memset(ch->vram, 0, ch->num_leds * sizeof(VramPixel));
      }
      return 0;
    }

    int LuaEngineComponent::l_set_buffer(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->num_leds == 0) return 0;

      size_t byte_len = 0;
      const uint8_t *data = reinterpret_cast<const uint8_t *>(luaL_checklstring(L, 2, &byte_len));
      size_t start_idx = static_cast<size_t>(std::max<lua_Integer>(0, luaL_optinteger(L, 3, 0)));
      bool has_white = lua_toboolean(L, 4) != 0;
      size_t stride = has_white ? 4 : 3;

      size_t pixel_count = byte_len / stride;
      for (size_t i = 0; i < pixel_count && (start_idx + i) < ch->num_leds; i++) {
	size_t off = i * stride;
	ch->vram[start_idx + i] = VramPixel{
	  data[off],
	  data[off + 1],
	  data[off + 2],
	  has_white ? data[off + 3] : static_cast<uint8_t>(0),
	};
      }
      return 0;
    }

    /*int LuaEngineComponent::l_light_show(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->state == nullptr) return 0;

      auto *strip = static_cast<light::AddressableLight *>(ch->state->get_output());
      if (strip == nullptr) return 0;

      strip->set_effect_active(true);

      size_t count = std::min(ch->num_leds, static_cast<size_t>(strip->size()));
      for (size_t i = 0; i < count; i++) {
      const VramPixel &px = ch->vram[i];
      (*strip)[i] = Color(px.r, px.g, px.b, px.w);
      }

      strip->schedule_show();
      return 0;
      }*/
    /*int LuaEngineComponent::l_light_show(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->state == nullptr || ch->vram == nullptr) return 0;

      auto *strip = static_cast<light::AddressableLight *>(ch->state->get_output());
      if (strip == nullptr) return 0;

      size_t count = std::min(ch->num_leds, static_cast<size_t>(strip->size()));
      if (ch->last_vram.size() != count) {
      ch->last_vram.assign(count, VramPixel{255, 255, 255, 255});  // force initial push
      }

      bool changed = false;
      for (size_t i = 0; i < count; i++) {
      if (!(ch->vram[i] == ch->last_vram[i])) {
      ch->last_vram[i] = ch->vram[i];
      changed = true;
      }
      }

      if (!changed) {
      return 0;
      }

      strip->set_effect_active(true);
      for (size_t i = 0; i < count; i++) {
      const VramPixel &px = ch->last_vram[i];
      (*strip)[i] = Color(px.r, px.g, px.b, px.w);
      }
      strip->schedule_show();
      return 0;
      }*/
    
    /*int LuaEngineComponent::l_light_show(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->state == nullptr) return 0;

      auto *strip = static_cast<light::AddressableLight *>(ch->state->get_output());
      if (strip == nullptr) return 0;

      static bool pattern_pushed = false;
      if (pattern_pushed) {
      return 0;
      }

      static const Color debug_colors[5] = {
      Color(255, 0, 0, 0),    // Red
      Color(0, 255, 0, 0),    // Green
      Color(0, 0, 255, 0),    // Blue
      Color(255, 200, 0, 0),  // Amber/Yellow
      Color(180, 0, 255, 0),  // Purple
      };

      strip->set_effect_active(true);

      size_t count = static_cast<size_t>(strip->size());
      for (size_t i = 0; i < count; i++) {
      size_t band = (i / 8) % 5;
      (*strip)[i] = debug_colors[band];
      }

      pattern_pushed = true;
      strip->schedule_show();
      return 0;
      }*/
    int LuaEngineComponent::l_light_show(lua_State *L) {
      auto *self = static_cast<LuaEngineComponent *>(lua_touserdata(L, lua_upvalueindex(1)));
      LightChannel *ch = self->resolve_channel(L, 1);
      if (ch == nullptr || ch->state == nullptr || ch->vram == nullptr) return 0;

      auto *strip = static_cast<light::AddressableLight *>(ch->state->get_output());
      if (strip == nullptr) return 0;

      size_t count = std::min(ch->num_leds, static_cast<size_t>(strip->size()));
      if (ch->last_vram.size() != count) {
	ch->last_vram.assign(count, VramPixel{255, 255, 255, 255});  // force initial push
      }

      bool changed = false;
      for (size_t i = 0; i < count; i++) {
	if (!(ch->vram[i] == ch->last_vram[i])) {
	  ch->last_vram[i] = ch->vram[i];
	  changed = true;
	}
      }

      if (!changed) {
	return 0;
      }

      strip->set_effect_active(true);
      for (size_t i = 0; i < count; i++) {
	const VramPixel &px = ch->last_vram[i];
	(*strip)[i] = Color(px.r, px.g, px.b, px.w);
      }
      strip->schedule_show();
      return 0;
    }
    void LuaEngineComponent::register_light_bindings() {
      auto reg_method = [this](const char *fn_name, lua_CFunction fn) {
	lua_pushlightuserdata(this->L_, this);
	lua_pushcclosure(this->L_, fn, 1);
	lua_setglobal(this->L_, fn_name);
      };
      reg_method("light_strip", l_light_strip);
      reg_method("light_count", l_light_count);
      reg_method("set_led", l_set_led);
      reg_method("get_led", l_get_led);
      reg_method("fill_led", l_fill_led);
      reg_method("fill_hsv", l_fill_hsv);
      reg_method("fade_led", l_fade_led);
      reg_method("shift_led", l_shift_led);
      reg_method("clear_led", l_clear_led);
      reg_method("set_buffer", l_set_buffer);
      reg_method("light_show", l_light_show);
    }
  }  // namespace lua_engine
}  // namespace esphome
