local COLORS = {
  { 91,  206, 250, 0 }, -- Light Blue
  { 245, 169, 184, 0 }, -- Pink
  { 255, 255, 255, 0 }, -- White
  { 245, 169, 184, 0 }, -- Pink
  { 91,  206, 250, 0 }, -- Light Blue
}

local NUM_COLORS = #COLORS
local NUM_FLAGS = 5
local PIXELS_PER_COLOR = 8
local UPDATE_INTERVAL_MS = 100
local SLOW_DRAW_MS = 40.0

local total_leds = 0
local cycle_len = 0
local offset = 0
local last_drawn_offset = -1
local last_drawn_leds = 0
local last_offset = 0
local has_last_offset = false
local last_update_ms = 0

local function fill_wrapped(ch_name, n_leds, start_pos, count, px)
  if n_leds <= 0 or count <= 0 then
    return
  end

  local len = math.min(count, n_leds)
  local s = math.floor(((start_pos % n_leds) + n_leds) % n_leds)
  local end_no_wrap = s + len - 1

  if end_no_wrap < n_leds then
    light_ctrl.fill_led(ch_name, s, end_no_wrap, px[1], px[2], px[3], px[4])
  else
    light_ctrl.fill_led(ch_name, s, n_leds - 1, px[1], px[2], px[3], px[4])
    local rem = len - (n_leds - s)
    if rem > 0 then
      light_ctrl.fill_led(ch_name, 0, rem - 1, px[1], px[2], px[3], px[4])
    end
  end
end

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

  if current_leds ~= total_leds or cycle_len <= 0 then
    total_leds = current_leds
    cycle_len = math.floor(total_leds / NUM_FLAGS)
    esphome_log("Cycle Len: " .. tostring(cycle_len))
    if cycle_len <= 0 then
      return
    end
    offset = math.floor(((offset % cycle_len) + cycle_len) % cycle_len)
    has_last_offset = false
  end

  if offset == last_drawn_offset and total_leds == last_drawn_leds then
    return
  end

  local expected_offset = has_last_offset and math.floor((last_offset + 1) % cycle_len) or offset
  local jumped = has_last_offset and (offset ~= expected_offset)

  local t0_us = esp_time_us()

  light_ctrl.clear_leds("main")

  for flag = 0, NUM_FLAGS - 1 do
    local base = flag * cycle_len + offset
    for c = 1, NUM_COLORS do
      local seg_start = base + (c - 1) * PIXELS_PER_COLOR
      fill_wrapped("main", total_leds, seg_start, PIXELS_PER_COLOR, COLORS[c])
    end
  end

  light_ctrl.render("main")

  local draw_ms = (esp_time_us() - t0_us) / 1000.0
  local slow = draw_ms > SLOW_DRAW_MS

  if jumped or slow then
    esphome_log(string.format(
      "off=%d (exp=%d) draw=%.1fms%s%s",
      offset,
      expected_offset,
      draw_ms,
      jumped and " [OFFSET_JUMP]" or "",
      slow and " [SLOW_DRAW]" or ""
    ))
  end

  last_drawn_offset = offset
  last_drawn_leds = total_leds
  last_offset = offset
  has_last_offset = true
  offset = math.floor((offset + 1) % cycle_len)
end