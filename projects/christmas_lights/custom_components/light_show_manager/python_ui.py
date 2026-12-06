#!/usr/bin/env python3
from __future__ import annotations

import argparse
import threading
import time
import tkinter as tk
from tkinter import ttk
from typing import Dict, Optional, Sequence, Tuple
import urllib.error
import urllib.parse
import urllib.request

BLACK: Tuple[int, int, int] = (0, 0, 0)
Pixel = Tuple[int, int, int] | Tuple[int, int, int, int]


def rgb_to_hex(rgb: Tuple[int, int, int]) -> str:
    r = max(0, min(255, int(rgb[0])))
    g = max(0, min(255, int(rgb[1])))
    b = max(0, min(255, int(rgb[2])))
    return f"#{r:02x}{g:02x}{b:02x}"


def apply_color_order(rgb: Tuple[int, int, int], order: str) -> Tuple[int, int, int]:
    r, g, b = int(rgb[0]), int(rgb[1]), int(rgb[2])
    mode = order.upper()
    if mode == "GRB":
        return (g, r, b)
    if mode == "BGR":
        return (b, g, r)
    if mode == "BRG":
        return (b, r, g)
    return (r, g, b)


def undo_color_order(wire_rgb: Tuple[int, int, int], order: str) -> Tuple[int, int, int]:
    c0, c1, c2 = int(wire_rgb[0]), int(wire_rgb[1]), int(wire_rgb[2])
    mode = order.upper()
    if mode == "GRB":
        return (c1, c0, c2)
    if mode == "BGR":
        return (c2, c1, c0)
    if mode == "BRG":
        return (c1, c2, c0)
    return (c0, c1, c2)


class VramRateLimiter:
    """Coalesces per-LED writes and enforces a minimum interval between device flushes."""

    def __init__(self, min_interval_s: float = 0.05) -> None:
        self.min_interval_s = max(0.01, float(min_interval_s))
        self._lock = threading.Lock()
        self._pending_by_led: Dict[int, Tuple[int, int, int]] = {}
        self._last_flush_ts: float = 0.0
        self._in_flight: bool = False

    def enqueue(self, led_index: int, rgb: Tuple[int, int, int]) -> None:
        with self._lock:
            self._pending_by_led[led_index] = rgb

    def enqueue_many(self, updates: Sequence[Tuple[int, Tuple[int, int, int]]]) -> None:
        with self._lock:
            for led_index, rgb in updates:
                self._pending_by_led[led_index] = rgb

    def pop_batch_if_ready(self, now: Optional[float] = None) -> Optional[list[Tuple[int, Tuple[int, int, int]]]]:
        ts = time.monotonic() if now is None else now
        with self._lock:
            if self._in_flight or not self._pending_by_led:
                return None
            if (ts - self._last_flush_ts) < self.min_interval_s:
                return None
            batch = list(self._pending_by_led.items())
            self._pending_by_led.clear()
            self._in_flight = True
            return batch

    def mark_done(self, now: Optional[float] = None) -> None:
        ts = time.monotonic() if now is None else now
        with self._lock:
            self._in_flight = False
            self._last_flush_ts = ts


class LightShowVramClient:
    """Client using GET /lua/vram and POST /lua/vram directly."""

    def __init__(self, base_url: str, timeout: float = 3.0) -> None:
        self.base_url = base_url.rstrip("/")
        self.timeout = timeout

    def _request(
        self,
        method: str,
        path: str,
        body: Optional[bytes] = None,
        content_type: str = "application/octet-stream",
    ) -> Tuple[int, bytes]:
        req = urllib.request.Request(
            url=f"{self.base_url}{path}",
            data=body,
            headers={"Content-Type": content_type},
            method=method,
        )
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                return resp.status, resp.read()
        except urllib.error.HTTPError as exc:
            return exc.code, exc.read() if exc.fp is not None else b""

    def read_vram(self, channels: int = 3, color_order: str = "RGB") -> Optional[list[Tuple[int, int, int]]]:
        if channels not in (3, 4):
            raise ValueError("channels must be 3 or 4")
        status, data = self._request("GET", "/lua/vram")
        if status == 204 or len(data) == 0:
            return None
        if status != 200:
            raise RuntimeError(f"GET /lua/vram failed ({status})")
        n = len(data) // channels
        out: list[Tuple[int, int, int]] = []
        for i in range(n):
            base = i * channels
            r, g, b = undo_color_order((data[base], data[base + 1], data[base + 2]), color_order)
            if channels == 4:
                w = data[base + 3]
                r = min(255, r + w)
                g = min(255, g + w)
                b = min(255, b + w)
            out.append((r, g, b))
        return out

    def write_vram(
        self,
        strip_id: str,
        pixels: Sequence[Pixel],
        offset: int = 0,
        has_white: bool = False,
        show: bool = True,
        color_order: str = "RGB",
    ) -> Tuple[int, str]:
        ch_count = 4 if has_white else 3
        payload = bytearray()
        for px in pixels:
            if len(px) < ch_count:
                raise ValueError(f"Pixel {px} requires {ch_count} channels")
            mapped_r, mapped_g, mapped_b = apply_color_order((int(px[0]), int(px[1]), int(px[2])), color_order)
            for val in (mapped_r, mapped_g, mapped_b):
                if not (0 <= val <= 255):
                    raise ValueError(f"Channel value {val} outside 0..255")
                payload.append(val)
            if has_white:
                w_val = int(px[3])
                if not (0 <= w_val <= 255):
                    raise ValueError(f"White value {w_val} outside 0..255")
                payload.append(w_val)

        query = urllib.parse.urlencode(
            {
                "strip": strip_id,
                "offset": offset,
                "white": 1 if has_white else 0,
                "show": 1 if show else 0,
            }
        )
        status, data = self._request(
            "POST",
            f"/lua/vram?{query}",
            body=bytes(payload),
            content_type="application/octet-stream",
        )
        return status, data.decode("utf-8", errors="replace")


class LedGridGuiApp:
    def __init__(
        self,
        root: tk.Tk,
        rows: int = 4,
        cols: int = 16,
        tile_size: int = 24,
        gap: int = 2,
        highlight: Tuple[int, int, int] = (0, 220, 255),
        serpentine: bool = False,
        client: Optional[LightShowVramClient] = None,
        strip_id: str = "strip_0",
        channels: int = 3,
        push_vram: bool = False,
        min_interval_s: float = 0.05,
        offset_mode: str = "bytes",
        color_order: str = "RGB",
        debug: bool = False,
    ) -> None:
        self.root = root
        self.rows = max(1, rows)
        self.cols = max(1, cols)
        self.tile_size = max(4, tile_size)
        self.gap = max(1, gap)
        self.active_color = highlight
        self.serpentine = serpentine
        self.client = client
        self.strip_id = strip_id
        self.channels = channels
        self.offset_mode = offset_mode if offset_mode in ("bytes", "leds") else "bytes"
        self.color_order = color_order.upper()
        self.debug = debug
        self.push_var = tk.BooleanVar(value=push_vram and client is not None)
        self.limiter = VramRateLimiter(min_interval_s=min_interval_s)
        self._closed = False
        self._resize_after_id: Optional[str] = None
        self._last_canvas_size: Tuple[int, int] = (0, 0)

        self.grid: list[list[Tuple[int, int, int]]] = [
            [BLACK for _ in range(self.cols)] for _ in range(self.rows)
        ]
        self.rect_ids: list[list[int]] = [[0 for _ in range(self.cols)] for _ in range(self.rows)]
        self.selected: Optional[Tuple[int, int]] = None

        self.root.title("Light Show VRAM Grid GUI")
        self.root.configure(bg="#18181b")
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)

        toolbar = ttk.Frame(root, padding=8)
        toolbar.pack(fill=tk.X)

        ttk.Button(toolbar, text="Clear All (Black)", command=self.clear_all_black).pack(side=tk.LEFT, padx=(0, 6))
        if self.client is not None:
            ttk.Button(toolbar, text="Read VRAM", command=self.pull_vram).pack(side=tk.LEFT, padx=(0, 6))
            ttk.Checkbutton(toolbar, text="Write VRAM", variable=self.push_var).pack(
                side=tk.LEFT, padx=(0, 10)
            )

        self.status_var = tk.StringVar(
            value="Hover for LED # & RGB | Click or use Arrow keys to move selected pixel"
        )
        ttk.Label(toolbar, textvariable=self.status_var).pack(side=tk.LEFT, fill=tk.X, expand=True)

        canvas_w = self.gap + self.cols * (self.tile_size + self.gap)
        canvas_h = self.gap + self.rows * (self.tile_size + self.gap)

        self.canvas = tk.Canvas(
            root,
            width=canvas_w,
            height=canvas_h,
            bg="#111114",
            highlightthickness=0,
            takefocus=1,
        )
        self.canvas.pack(fill=tk.BOTH, expand=True, padx=10, pady=(0, 10))

        self._build_tiles()
        self.canvas.bind("<Motion>", self._on_motion)
        self.canvas.bind("<Leave>", self._on_leave)
        self.canvas.bind("<Button-1>", self._on_click)
        self.canvas.bind("<Configure>", self._on_canvas_configure)

        self.root.bind("<Left>", lambda e: self._step_led_index(-1))
        self.root.bind("<Right>", lambda e: self._step_led_index(1))
        self.root.bind("<Up>", lambda e: self._step_row(-1))
        self.root.bind("<Down>", lambda e: self._step_row(1))

        if self.client is not None:
            self.pull_vram()

        self._schedule_flush()

    def _on_close(self) -> None:
        self._closed = True
        if self._resize_after_id is not None:
            try:
                self.root.after_cancel(self._resize_after_id)
            except tk.TclError:
                pass
            self._resize_after_id = None
        self.root.destroy()

    def _compute_fit_tile_size(self, width: int, height: int) -> int:
        usable_w = max(1, width - self.gap * (self.cols + 1))
        usable_h = max(1, height - self.gap * (self.rows + 1))
        cell_w = usable_w // self.cols
        cell_h = usable_h // self.rows
        return max(4, min(cell_w, cell_h))

    def _on_canvas_configure(self, event: tk.Event) -> None:
        if self._closed:
            return
        w = int(event.width)
        h = int(event.height)
        if w <= 1 or h <= 1:
            return
        if (w, h) == self._last_canvas_size:
            return
        self._last_canvas_size = (w, h)
        if self._resize_after_id is not None:
            self.root.after_cancel(self._resize_after_id)
        self._resize_after_id = self.root.after(60, lambda width=w, height=h: self._apply_resize(width, height))

    def _apply_resize(self, width: int, height: int) -> None:
        self._resize_after_id = None
        if self._closed:
            return
        new_tile = self._compute_fit_tile_size(width, height)
        self.tile_size = new_tile
        self._build_tiles()

    def coords_to_led_index(self, row: int, col: int) -> int:
        if self.serpentine and (row % 2 == 1):
            return row * self.cols + (self.cols - 1 - col)
        return row * self.cols + col

    def led_index_to_coords(self, led_index: int) -> Tuple[int, int]:
        total = self.rows * self.cols
        clamped = max(0, min(total - 1, led_index))
        r = clamped // self.cols
        rem = clamped % self.cols
        c = (self.cols - 1 - rem) if (self.serpentine and r % 2 == 1) else rem
        return (r, c)

    def _build_tiles(self) -> None:
        self.canvas.delete("all")
        outline_w = 1 if self.tile_size >= 10 else 0
        for r in range(self.rows):
            for c in range(self.cols):
                x0 = self.gap + c * (self.tile_size + self.gap)
                y0 = self.gap + r * (self.tile_size + self.gap)
                x1 = x0 + self.tile_size
                y1 = y0 + self.tile_size
                rect_id = self.canvas.create_rectangle(
                    x0,
                    y0,
                    x1,
                    y1,
                    fill=rgb_to_hex(self.grid[r][c]),
                    outline="#3f3f46",
                    width=outline_w,
                )
                self.rect_ids[r][c] = rect_id

    def _queue_pixel_vram(self, row: int, col: int, rgb: Tuple[int, int, int]) -> None:
        if not self.push_var.get() or self.client is None:
            return
        led_idx = self.coords_to_led_index(row, col)
        self.limiter.enqueue(led_idx, rgb)

    def _schedule_flush(self) -> None:
        if self._closed:
            return
        self._try_flush_now()
        delay_ms = max(10, int(self.limiter.min_interval_s * 1000))
        self.root.after(delay_ms, self._schedule_flush)

    def _try_flush_now(self) -> None:
        if not self.push_var.get() or self.client is None:
            return
        batch = self.limiter.pop_batch_if_ready()
        if not batch:
            return
        threading.Thread(target=self._send_batch_worker, args=(batch,), daemon=True).start()

    def _send_run(self, run_start_led: int, run_pixels: list[Pixel], has_white: bool, bpp: int) -> None:
        if self.client is None or not run_pixels:
            return
        wire_offset = run_start_led * bpp if self.offset_mode == "bytes" else run_start_led
        if self.debug:
            print(
                f"[write_vram] strip={self.strip_id} start_led={run_start_led} "
                f"count={len(run_pixels)} offset={wire_offset} ({self.offset_mode}) "
                f"bytes={len(run_pixels) * bpp} order={self.color_order}"
            )
        status, body = self.client.write_vram(
            strip_id=self.strip_id,
            pixels=run_pixels,
            offset=wire_offset,
            has_white=has_white,
            show=True,
            color_order=self.color_order,
        )
        if status != 200:
            print(f"[write_vram ERR] status={status} body={body}")

    def _send_batch_worker(self, batch: list[Tuple[int, Tuple[int, int, int]]]) -> None:
        has_white = self.channels == 4
        bpp = 4 if has_white else 3
        try:
            ordered = sorted(batch, key=lambda item: item[0])
            run_start = ordered[0][0]
            run_pixels: list[Pixel] = []
            prev_idx: Optional[int] = None

            for led_idx, rgb in ordered:
                px: Pixel = (rgb[0], rgb[1], rgb[2], 0) if has_white else rgb
                if prev_idx is None or led_idx == prev_idx + 1:
                    run_pixels.append(px)
                else:
                    self._send_run(run_start, run_pixels, has_white, bpp)
                    run_start = led_idx
                    run_pixels = [px]
                prev_idx = led_idx

            if run_pixels:
                self._send_run(run_start, run_pixels, has_white, bpp)
        finally:
            self.limiter.mark_done()

    def _set_tile(self, row: int, col: int, rgb: Tuple[int, int, int]) -> None:
        self.grid[row][col] = rgb
        self.canvas.itemconfig(self.rect_ids[row][col], fill=rgb_to_hex(rgb))
        self._queue_pixel_vram(row, col, rgb)

    def _select_tile(self, row: int, col: int) -> None:
        target = (row, col)
        if self.selected is not None and self.selected != target:
            prev_r, prev_c = self.selected
            self._set_tile(prev_r, prev_c, BLACK)
        self.selected = target
        self._set_tile(row, col, self.active_color)
        self.status_var.set(self._format_hover_status(row, col))

    def _step_led_index(self, delta: int) -> None:
        total = self.rows * self.cols
        if total <= 0:
            return
        if self.selected is None:
            next_idx = 0 if delta >= 0 else total - 1
        else:
            cur_idx = self.coords_to_led_index(*self.selected)
            next_idx = (cur_idx + delta) % total
        nr, nc = self.led_index_to_coords(next_idx)
        self._select_tile(nr, nc)

    def _step_row(self, row_delta: int) -> None:
        if self.selected is None:
            self._select_tile(0, 0)
            return
        cur_r, cur_c = self.selected
        next_r = max(0, min(self.rows - 1, cur_r + row_delta))
        self._select_tile(next_r, cur_c)

    def _point_to_tile(self, x: int, y: int) -> Optional[Tuple[int, int]]:
        stride = self.tile_size + self.gap
        if x < self.gap or y < self.gap:
            return None
        col = (x - self.gap) // stride
        row = (y - self.gap) // stride
        if not (0 <= row < self.rows and 0 <= col < self.cols):
            return None
        in_x = (x - self.gap) % stride
        in_y = (y - self.gap) % stride
        if in_x >= self.tile_size or in_y >= self.tile_size:
            return None
        return (row, col)

    def _format_hover_status(self, row: int, col: int) -> str:
        led_idx = self.coords_to_led_index(row, col)
        r, g, b = self.grid[row][col]
        sel_str = f"Selected: LED #{self.coords_to_led_index(*self.selected)}" if self.selected else "Selected: none"
        return f"LED #{led_idx} (row={row}, col={col}) | RGB=({r}, {g}, {b}) | {sel_str}"

    def _on_motion(self, event: tk.Event) -> None:
        target = self._point_to_tile(event.x, event.y)
        if target is None:
            sel_str = f"Selected: LED #{self.coords_to_led_index(*self.selected)}" if self.selected else "Selected: none"
            self.status_var.set(f"LED #: -- | RGB: (0, 0, 0) | {sel_str}")
            return
        r, c = target
        self.status_var.set(self._format_hover_status(r, c))

    def _on_leave(self, _event: tk.Event) -> None:
        sel_str = f"Selected: LED #{self.coords_to_led_index(*self.selected)}" if self.selected else "Selected: none"
        self.status_var.set(f"LED #: -- | RGB: (0, 0, 0) | {sel_str}")

    def _on_click(self, event: tk.Event) -> None:
        self.canvas.focus_set()
        target = self._point_to_tile(event.x, event.y)
        if target is None:
            return
        self._select_tile(*target)

    def clear_all_black(self) -> None:
        self.selected = None
        updates: list[Tuple[int, Tuple[int, int, int]]] = []
        for r in range(self.rows):
            for c in range(self.cols):
                self.grid[r][c] = BLACK
                self.canvas.itemconfig(self.rect_ids[r][c], fill=rgb_to_hex(BLACK))
                updates.append((self.coords_to_led_index(r, c), BLACK))
        if self.push_var.get() and self.client is not None:
            self.limiter.enqueue_many(updates)
        self.status_var.set("LED #: -- | RGB: (0, 0, 0) | All tiles cleared to black")

    def pull_vram(self) -> None:
        if self.client is None:
            return
        try:
            pixels = self.client.read_vram(channels=self.channels, color_order=self.color_order)
        except Exception as exc:
            self.status_var.set(f"VRAM read error: {exc}")
            return

        self.selected = None
        for r in range(self.rows):
            for c in range(self.cols):
                self.grid[r][c] = BLACK
                self.canvas.itemconfig(self.rect_ids[r][c], fill=rgb_to_hex(BLACK))

        if not pixels:
            self.status_var.set("VRAM snapshot empty (204 No Content)")
            return

        if self.debug:
            print(f"[read_vram] received {len(pixels)} pixels across {self.rows}x{self.cols} grid")

        total = self.rows * self.cols
        for idx in range(min(total, len(pixels))):
            r = idx // self.cols
            rem = idx % self.cols
            c = (self.cols - 1 - rem) if (self.serpentine and r % 2 == 1) else rem
            self.grid[r][c] = pixels[idx]
            self.canvas.itemconfig(self.rect_ids[r][c], fill=rgb_to_hex(pixels[idx]))
        self.status_var.set(f"Read {min(total, len(pixels))} pixels from /lua/vram")


def parse_rgb(s: str) -> Tuple[int, int, int]:
    parts = [int(x.strip()) for x in s.split(",")]
    if len(parts) != 3 or any(not (0 <= v <= 255) for v in parts):
        raise argparse.ArgumentTypeError("Color must be R,G,B with values 0..255")
    return (parts[0], parts[1], parts[2])


def main() -> None:
    parser = argparse.ArgumentParser(description="Interactive GUI LED Grid using /lua/vram")
    parser.add_argument("--rows", type=int, default=4, help="Number of grid rows")
    parser.add_argument("--cols", type=int, default=16, help="Number of grid columns")
    parser.add_argument("--tile-size", type=int, default=24, help="Initial tile width/height in pixels")
    parser.add_argument("--highlight", type=parse_rgb, default=(0, 220, 255), help="Active pixel color R,G,B")
    parser.add_argument("--serpentine", action="store_true", help="Zig-zag odd rows for LED index")
    parser.add_argument("--url", type=str, default="", help="ESPHome base URL (e.g. http://192.168.31.63)")
    parser.add_argument("--strip", type=str, default="strip_0", help="Target strip_id for write_vram")
    parser.add_argument("--channels", type=int, choices=(3, 4), default=3, help="VRAM bytes/pixel (3=RGB, 4=RGBW)")
    parser.add_argument("--push-vram", action="store_true", help="Write pixel updates via POST /lua/vram")
    parser.add_argument(
        "--min-interval",
        type=float,
        default=0.05,
        help="Minimum seconds between device VRAM flushes (default: 0.05 = 20 Hz)",
    )
    parser.add_argument(
        "--offset-mode",
        choices=("bytes", "leds"),
        default="bytes",
        help="Whether WriteVramBytes offset is in bytes or LED indices",
    )
    parser.add_argument(
        "--color-order",
        choices=("RGB", "GRB", "BGR", "BRG"),
        default="RGB",
        help="Hardware/VRAM byte channel order",
    )
    parser.add_argument("--debug", action="store_true", help="Print VRAM read/write diagnostics to stdout")
    args = parser.parse_args()

    client = LightShowVramClient(args.url) if args.url else None
    root = tk.Tk()
    LedGridGuiApp(
        root=root,
        rows=args.rows,
        cols=args.cols,
        tile_size=args.tile_size,
        highlight=args.highlight,
        serpentine=args.serpentine,
        client=client,
        strip_id=args.strip,
        channels=args.channels,
        push_vram=args.push_vram,
        min_interval_s=args.min_interval,
        offset_mode=args.offset_mode,
        color_order=args.color_order,
        debug=args.debug,
    )
    root.mainloop()


if __name__ == "__main__":
    main()