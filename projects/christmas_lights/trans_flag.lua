local strip = light_strip("main")
local total_leds = light_count(strip)

local colors = {
  {91, 206, 250},  -- Light Blue
  {245, 169, 184}, -- Pink
  {255, 255, 255}, -- White
  {245, 169, 184}, -- Pink
  {91, 206, 250}   -- Light Blue
}

local num_flags = 5
local pixels_per_color = 8
local cycle_len = (num_flags > 0) and math.floor(total_leds / num_flags) or 0
esphome_log("Cycle Len: " .. cycle_len)
local flag_width = #colors * pixels_per_color        -- 40 pixels wide

local offset = 0
local last_drawn_offset = nil
local last_drawn_leds = 0
local last_update = 0
local update_interval = 200 -- ms

local last_offset = nil
local last_step_ms = nil
local step_count = 0

local function fill_wrapped(s, start_idx, end_idx, r, g, b)
  if total_leds <= 0 then
    return
  end
  start_idx = start_idx % total_leds
  end_idx = end_idx % total_leds
  if start_idx <= end_idx then
    fill_led(s, start_idx, end_idx, r, g, b)
  else
    fill_led(s, start_idx, total_leds - 1, r, g, b)
    fill_led(s, 0, end_idx, r, g, b)
  end
end

local function log_frame_diagnostics(now_ms, current_offset, draw_us)
  local dt_ms = last_step_ms and (now_ms - last_step_ms) or 0
  local expected_offset = last_offset and ((last_offset + 1) % cycle_len) or current_offset
  local jumped = (last_offset ~= nil) and (current_offset ~= expected_offset)
  local slow = draw_us > 25000

  step_count = step_count + 1
  if jumped or slow or (step_count % 20 == 0) then
    esphome_log(string.format(
      "step=%d off=%d (exp=%d) dt=%dms draw=%.1fms%s%s",
      step_count,
      current_offset,
      expected_offset,
      dt_ms,
      draw_us / 1000.0,
      jumped and " [OFFSET_JUMP]" or "",
      slow and " [SLOW_DRAW]" or ""
    ))
  end

  last_offset = current_offset
  last_step_ms = now_ms
end

function on_loop(now_ms)
  -- Throttle execution to match update_interval: 200ms
  if now_ms - last_update < update_interval then
    return
  end
  last_update = now_ms

  -- Refresh LED count in case the strip finished initializing after script load
  if total_leds <= 0 or cycle_len <= 0 then
    total_leds = light_count(strip)
    cycle_len = (num_flags > 0) and math.floor(total_leds / num_flags) or 0
    if total_leds <= 0 or cycle_len <= 0 then
      return
    end
  end

  -- Skip redrawing when offset and LED count have not changed
  if offset == last_drawn_offset and total_leds == last_drawn_leds then
    return
  end

  local t0 = esp_time_us()

  clear_led(strip)

  for flag = 0, num_flags - 1 do
    local base = (flag * cycle_len) + offset

    for c = 1, #colors do
      local col = colors[c]
      local seg_start = base + ((c - 1) * pixels_per_color)
      local seg_end = seg_start + pixels_per_color - 1
      fill_wrapped(strip, seg_start, seg_end, col[1], col[2], col[3])
    end
  end

  light_show(strip)
  local draw_us = esp_time_us() - t0

  last_drawn_offset = offset
  last_drawn_leds = total_leds

  log_frame_diagnostics(now_ms, offset, draw_us)
  -- offset = (offset + 1) % cycle_len
end
