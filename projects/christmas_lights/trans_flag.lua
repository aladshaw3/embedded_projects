local COLORS = {
  { 91,  206, 250, 0 }, -- Light Blue
  { 245, 169, 184, 0 }, -- Pink
  { 255, 255, 255, 0 }, -- White
  { 245, 169, 184, 0 }, -- Pink
  { 91,  206, 250, 0 }, -- Light Blue
}

local PIXELS_PER_COLOR = 8 -- 40 LEDs per stamped flag
local FLAG_WIDTH = #COLORS * PIXELS_PER_COLOR
local NUM_FLAGS = 5
local FLAG_SPACING = 200 -- start offset per flag (0, 200, 400, 600, 800)
local STEP_PIXELS = 1
local UPDATE_INTERVAL_MS = 200
local SLOW_DRAW_MS = 40.0

local total_leds = 0
local scroll_offset = 0
local last_update_ms = 0
local tick_count = 0

function on_loop(now_ms)
  if (now_ms - last_update_ms) < UPDATE_INTERVAL_MS then
    return
  end
  last_update_ms = now_ms

  if not light_ctrl.valid("main") then
    return
  end

  local current_leds = light_ctrl.num_leds("main")
  if current_leds <= 0 then
    return
  end

  if current_leds ~= total_leds then
    total_leds = current_leds
    esphome_log(string.format(
      "Stamped Flags init: leds=%d num_flags=%d width=%d spacing=%d",
      total_leds, NUM_FLAGS, FLAG_WIDTH, FLAG_SPACING
    ))
  end

  local t0_us = esp_time_us()

  light_ctrl.clear_leds("main")
  for f = 0, NUM_FLAGS - 1 do
    local start_px = (f * FLAG_SPACING) + scroll_offset
    light_ctrl.stamp_pattern("main", start_px, COLORS, PIXELS_PER_COLOR)
  end
  light_ctrl.render("main")

  local draw_ms = (esp_time_us() - t0_us) / 1000.0
  tick_count = tick_count + 1

  if draw_ms > SLOW_DRAW_MS then
    esphome_log(string.format("SLOW_DRAW off=%d draw=%.1fms", scroll_offset, draw_ms))
  elseif (tick_count % 10) == 0 then
    esphome_log(string.format("tick leds=%d off=%d draw=%.1fms", total_leds, scroll_offset, draw_ms))
  end

  scroll_offset = (scroll_offset + STEP_PIXELS) % FLAG_SPACING
end