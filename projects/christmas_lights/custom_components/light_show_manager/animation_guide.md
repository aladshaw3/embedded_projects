# Christmas Light Animation Lua Scripting Guide

This guide documents how to write Lua scripts for the ESPHome `LightScriptingEngineComponent` (`light_scripting_engine` namespace). Scripts run inside a sandboxed Lua VM backed by a PSRAM bump arena with an instruction watchdog hook.

---

## 1. Execution Lifecycle & Runtime Constraints

### Script Entry & `on_loop(now_ms)`
* **Top-level chunk:** Runs once when `ExecuteCode` executes a script (at `setup()` for an initial script, or on the next `loop()` tick after `QueueScript`). Use it to initialize state, read channel lengths, or render a static look.
* **`on_loop(now_ms)` (optional):** If you define a global function `on_loop(now_ms)`, the engine calls it on every ESPHome `loop()` tick.
  * `now_ms` is `esphome::millis()` (milliseconds since boot).
  * If `on_loop` throws a runtime error, trips the instruction watchdog, or stops being a function, the engine logs the error and **disables `on_loop`** until a new script is loaded.

### Standard Libraries Available
`luaL_openselectedlibs` loads only these standard Lua libraries:
* Base (`LUA_GLIBK`), Coroutines (`LUA_COLIBK`), Table (`LUA_TABLIBK`), String (`LUA_STRLIBK`), UTF-8 (`LUA_UTF8LIBK`), and Math (`LUA_MATHLIBK`).
* I/O, OS, package/require, debug, and load/dofile are not included in this library set.

### Memory Arena & Watchdog Limits
* **Bump allocator in PSRAM (`psram_lua_alloc`):** Allocations are 8-byte aligned inside `lua_arena_` and **do not free individual blocks** (`nsize == 0` returns `nullptr`). `arena_reset()` only runs on `StopVM()` (when loading a new script or stopping the VM).
* **Practical implication:** Avoid allocating large tables, strings, or closures every frame inside `on_loop`. Reuse pre-allocated tables/buffers at module/top level and use built-in channel methods (`fill_pattern`, `fill_wave`, `fade_led`, `shift_led`, `overlay_buffer`) instead of per-pixel Lua loops where possible.
* **Watchdog hook:** Both the top-level chunk and each `on_loop` call run under a `LUA_MASKCOUNT` hook (`max_instructions_`). Infinite loops or overly heavy single-frame work trigger `"Watchdog tripped: script exceeded maximum instruction limit!"`.

---

## 2. Global Utility Functions

| Function | Signature | Description |
| :--- | :--- | :--- |
| `esphome_log` | `esphome_log(msg)` | Converts `msg` to string, logs at `INFO` level via `ESP_LOGI`, and appends an escaped entry to the internal ring log buffer (`GetJsonLogs()`). |
| `esp_time_us` | `esp_time_us()` | Returns `esp_timer_get_time()` (microseconds since boot, as a Lua number). |
| `esp_epoch_us` | `esp_epoch_us()` | Returns current wall-clock time in microseconds since Unix epoch via `gettimeofday` (`tv_sec * 1e6 + tv_usec`). |

---

## 3. `light_ctrl` API Reference

All channel methods take `ch_name` (string) as their first argument to look up the channel via `ctrl->GetChannel(name)`. If `ch_name` does not match a valid channel, calls safely no-op (or return `0` / `false` for queries).

### Pixel Tables & Color Values
* **Pixel table format:** `{r, g, b}` or `{r, g, b, w}` (1-indexed Lua array). Missing entries default to `0`.
* **Clamping:** Integer color components are clamped to `[0, 255]` (`<= 0` becomes `0`, `>= 255` becomes `255`).
* **Blend modes (`parse_blend_mode`):** Used by `overlay_buffer`. Accepts a string or integer:
  * `"replace"` (default) or `0`
  * `"add"` or `1`
  * `"max"` / `"max_lighten"` or `2`

### Channel Inspection
* `light_ctrl.valid(ch_name)` -> `boolean`
  Returns `true` if `ch_name` resolves to a valid `LightChannel`.
* `light_ctrl.num_leds(ch_name)` -> `integer`
  Returns the number of LEDs on `ch_name` (`0` if invalid).
* `light_ctrl.has_white(ch_name)` -> `boolean`
  Returns `true` if `ch_name` has a white channel (`W` in RGBW).

### Single-Pixel & Span Operations
* `light_ctrl.set_led(ch_name, idx, r, g, b, w)`
  Sets pixel at `idx` (integer index). `r`, `g`, `b`, `w` default to `0` if omitted/nil.
* `light_ctrl.get_led(ch_name, idx)` -> `r, g, b, w` or nothing
  Returns 4 integers (`r`, `g`, `b`, `w`) on success, or returns nothing (`0` values) if the channel is invalid or `GetLed` fails.
* `light_ctrl.fill_led(ch_name, start_idx, end_idx, r, g, b, w)`
  Fills pixels from `start_idx` to `end_idx` with `{r, g, b, w}` (defaults `0`).
* `light_ctrl.fill_hsv(ch_name, start_idx, end_idx, h, s, v, w)`
  Fills `start_idx` to `end_idx` using HSV (`h` and `s` as numbers, `v` and `w` optional integers defaulting to `255`).
* `light_ctrl.fade_led(ch_name, start_idx, end_idx, amount)`
  Fades pixels from `start_idx` to `end_idx` by integer `amount`.
* `light_ctrl.shift_led(ch_name, delta, wrap)`
  Shifts pixels by integer `delta`; `wrap` (boolean) controls wrapping.
* `light_ctrl.clear_leds(ch_name)`
  Clears all LEDs on the channel.

### Pattern, Wave, Copy & Buffer Operations
* `light_ctrl.fill_pattern(ch_name, colors_array, repeat, phase, blend_over)`
  * `colors_array`: array of pixel tables, e.g. `{{255, 0, 0, 0}, {0, 255, 0, 0}}`.
  * `repeat`: positive integer (defaults to `1`, clamped to at least `1`).
  * `phase`: integer offset (defaults to `0`).
  * `blend_over`: boolean (defaults to `false`).
* `light_ctrl.stamp_pattern(ch_name, start_pixel, colors_array, repeat, pattern_repeat)`
  * Stamps `colors_array` (repeated `repeat` times, minimum `1`) starting at `start_pixel`.
* `light_ctrl.copy_span(ch_name, src_start, dst_start, len, mirror)`
  * Copies a span of length `len` from `src_start` to `dst_start`, optionally mirroring (`mirror` boolean). Negative integer inputs for `src_start`, `dst_start`, or `len` clamp to `0`.
* `light_ctrl.fill_wave(ch_name, c1_table, c2_table, cycles, phase, triangle)`
  * Interpolates a wave between pixel tables `c1_table` and `c2_table`.
  * `cycles` (number, default `1.0`), `phase` (number, default `0.0`), `triangle` (boolean, default `false` for sine vs. triangle wave).
* `light_ctrl.overlay_buffer(ch_name, data_str, start_idx, has_white, mode)`
  * Overlays raw byte data from Lua string `data_str` starting at `start_idx` (default `0`).
  * `has_white`: boolean (`false` if omitted/nil).
  * `mode`: `"replace"` / `"add"` / `"max"` (or `0` / `1` / `2`).

### Rendering
* `light_ctrl.render([ch_name])`
  * If `ch_name` (a string) is provided, renders only that channel (`ch->Render()`).
  * If omitted or not a string, calls `RenderAll()` across the controller.

---

## 4. Example: Christmas Candy-Cane Chase & Twinkle

```lua
local CH = "roofline"

-- Pre-allocate pattern tables outside on_loop to avoid repeated PSRAM arena growth
local CANDY_CANE = {
  { 220, 10, 10, 0 },   -- Christmas red
  { 220, 10, 10, 0 },
  { 0, 0, 0, 220 },     -- Warm white stripe
  { 0, 0, 0, 220 },
}

local SPARKLE_COLOR = { 255, 180, 60, 255 }
local last_step_ms = 0
local step_interval_ms = 60
local phase = 0

if not light_ctrl.valid(CH) then
  esphome_log("Channel '" .. CH .. "' not found")
end

function on_loop(now_ms)
  if not light_ctrl.valid(CH) then
    return
  end

  if now_ms - last_step_ms >= step_interval_ms then
    last_step_ms = now_ms
    phase = (phase + 1) % 1024

    light_ctrl.fill_pattern(CH, CANDY_CANE, 1, phase, false)

    -- Add occasional warm sparkles using deterministic math
    local n = light_ctrl.num_leds(CH)
    if n > 0 then
      local idx = (math.floor(now_ms / 137) * 13 + phase * 7) % n
      light_ctrl.set_led(
        CH,
        idx,
        SPARKLE_COLOR[1],
        SPARKLE_COLOR[2],
        SPARKLE_COLOR[3],
        SPARKLE_COLOR[4]
      )
    end

    light_ctrl.render(CH)
  end
end
```

---

## 5. Troubleshooting Tips

* **Arena exhaustion (`Lua PSRAM arena exhausted`):** You are likely allocating new tables, strings, or closures inside `on_loop`. Hoist tables and constants to file scope and throttle updates with a `now_ms` timer.
* **Watchdog tripped (`Watchdog tripped: script exceeded maximum instruction limit!`):** Your top-level script or a single `on_loop` call executed too many Lua VM instructions. Reduce loop iterations, precompute lookup tables, or split work across frames.
* **`on_loop` stops running:** Check logs (`GetJsonLogs()` or serial logs) for `[Lua]` / `Lua on_loop() error`. Any runtime error or watchdog trip disables `on_loop` until a script is re-queued/re-executed.
* **Script truncated:** Scripts larger than `kMaxScriptSize` are truncated when queued or executed; keep scripts compact.