from dataclasses import dataclass
import struct
from typing import Iterable, Tuple
import urllib.parse
import urllib.request


@dataclass
class StripVram:
    name: str
    has_white: bool
    pixels: list[Tuple[int, int, int] | Tuple[int, int, int, int]]


class EspLuaVramClient:
    def __init__(self, base_url: str, timeout: float = 3.0):
        self.base_url = base_url.rstrip("/")
        self.timeout = timeout

    def get_vram(self) -> dict[str, StripVram]:
        with urllib.request.urlopen(f"{self.base_url}/lua/vram", timeout=self.timeout) as resp:
            data = resp.read()

        pos = 0
        strip_count = data[pos]
        pos += 1
        strips: dict[str, StripVram] = {}

        for _ in range(strip_count):
            nlen = data[pos]
            pos += 1
            name = data[pos : pos + nlen].decode("utf-8", errors="replace")
            pos += nlen

            count = struct.unpack_from("<H", data, pos)[0]
            pos += 2

            flags = data[pos]
            pos += 1
            has_white = bool(flags & 0x01)
            stride = 4 if has_white else 3

            pixels = []
            for i in range(count):
                o = pos + i * stride
                if has_white:
                    pixels.append((data[o], data[o + 1], data[o + 2], data[o + 3]))
                else:
                    pixels.append((data[o], data[o + 1], data[o + 2]))
            pos += count * stride

            strips[name] = StripVram(name=name, has_white=has_white, pixels=pixels)

        return strips

    def pack_pixels(self, pixels: Iterable[Tuple[int, ...]], has_white: bool) -> bytes:
        out = bytearray()
        for px in pixels:
            r = px[0] & 0xFF
            g = px[1] & 0xFF
            b = px[2] & 0xFF
            if has_white:
                w = (px[3] if len(px) > 3 else 0) & 0xFF
                out.extend((r, g, b, w))
            else:
                out.extend((r, g, b))
        return bytes(out)

    def set_vram(
        self,
        strip_id: str,
        pixels: Iterable[Tuple[int, ...]],
        has_white: bool | None = None,
        offset: int = 0,
        show: bool = True,
        set_vram_path: str = "/lua/vram",
    ) -> bytes:
        if has_white is None:
            strips = self.get_vram()
            matched = strips.get(strip_id)
            has_white = matched.has_white if matched is not None else False

        payload = self.pack_pixels(pixels, has_white=has_white)
        query = urllib.parse.urlencode({
            "strip": strip_id,
            "offset": offset,
            "has_white": int(bool(has_white)),
            "show": int(bool(show)),
        })
        req = urllib.request.Request(
            f"{self.base_url}{set_vram_path}?{query}",
            data=payload,
            method="POST",
            headers={"Content-Type": "application/octet-stream"},
        )
        with urllib.request.urlopen(req, timeout=self.timeout) as resp:
            return resp.read()
