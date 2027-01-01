"""Makes a theme from one color.

    python tools/new_theme.py pink "#FF4D8D"
    python tools/new_theme.py pink "#FF4D8D" --light --radius 20
"""
import argparse
import colorsys
import json
import os
import re
import sys
from pathlib import Path


def tone(hue: float, saturation: float, lightness: float, alpha: int = 255) -> str:
    rgb = colorsys.hls_to_rgb(hue, lightness, saturation)
    return "#" + "".join(f"{round(c * 255):02X}" for c in rgb) + (f"{alpha:02X}" if alpha < 255 else "")


def palette(accent: str, light: bool) -> dict[str, str]:
    r, g, b = (int(accent[i:i + 2], 16) / 255 for i in (1, 3, 5))
    h, _, s = colorsys.rgb_to_hls(r, g, b)
    s = min(s, 0.35)  # only a tint, so that text stays easy to read
    if light:
        return {"accent": accent, "text": tone(h, s, 0.10), "muted": tone(h, s * 0.5, 0.36),
                "background": tone(h, s, 0.95), "sidebar": tone(h, s, 0.94, 0x80), "panel": tone(h, s, 0.985, 0xD8),
                "code": tone(h, s, 0.92), "widget": tone(h, s, 0.97, 0xD8), "widget2": tone(h, s, 0.92, 0xD8)}
    return {"accent": accent, "text": tone(h, s, 0.96), "muted": tone(h, s * 0.5, 0.70),
            "background": tone(h, s, 0.09), "sidebar": tone(h, s, 0.10, 0x60), "panel": tone(h, s, 0.10, 0xB0),
            "code": tone(h, s, 0.06), "widget": tone(h, s, 0.11, 0xD8), "widget2": tone(h, s, 0.16, 0xD8)}


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    p = argparse.ArgumentParser(description="Makes a theme from one color.")
    p.add_argument("id", help="file name: lowercase letters, digits and hyphens")
    p.add_argument("color", help="main color, for example #FF4D8D")
    p.add_argument("--name", help="name of the theme")
    p.add_argument("--light", action="store_true", help="a light theme")
    p.add_argument("--radius", type=int, default=12, help="corner radius from 0 to 32")
    p.add_argument("--backdrop", choices=["acrylic", "mica", "tabbed", "none"], default="acrylic")
    p.add_argument("--out", type=Path, help="folder; the default is your own Frostpane themes")
    a = p.parse_args()
    if not re.fullmatch(r"[a-z0-9-]{1,40}", a.id):
        p.error("id may contain only lowercase letters a-z, digits and hyphens")
    if not re.fullmatch(r"#[0-9a-fA-F]{6}", a.color):
        p.error("the color must be #RRGGBB")
    if not 0 <= a.radius <= 32:
        p.error("the radius must be from 0 to 32")
    data = os.environ.get("FROSTPANE_DATA") or Path(os.environ["LOCALAPPDATA"]) / "Frostpane"
    folder = a.out or Path(data) / "themes"
    file = folder / f"{a.id}.json"
    if file.exists():
        p.error(f"{file} already exists")
    theme = {"name": a.name or a.id.replace("-", " ").capitalize(), "base": "light" if a.light else "dark",
             "backdrop": a.backdrop, "radius": a.radius, "colors": palette(a.color.upper(), a.light)}
    folder.mkdir(parents=True, exist_ok=True)
    file.write_text(json.dumps(theme, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"Done: {file}\nChoose it in Frostpane on the Settings page.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
