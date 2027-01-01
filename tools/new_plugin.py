"""Creates a new plugin in example/.

    python tools/new_plugin.py my-clock --name "My clock"
"""
import argparse
import json
import re
import sys
from datetime import date
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

MAIN = """ui.window(220, 90)
ui.panel("background", {
  width = 220, height = 90, radius = "theme", glass = true,
  color = "widget/80", border = "widgetBorder",
})
ui.text("time", { x = 20, y = 18, width = 180, size = 32, color = "text" })
ui.text("date", { x = 20, y = 58, width = 180, size = 13, color = "muted" })

function update()
  local t = clock.now()
  ui.set("time", "text", string.format("%d:%02d", t.hour, t.min))
  ui.set("date", "text", string.format("%d-%02d-%02d", t.year, t.month, t.day))
end
"""

# Plugins are under MIT, unlike Frostpane itself.
MIT = """MIT License

Copyright (c) {year} {author}

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"""


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    p = argparse.ArgumentParser(description="Creates a new plugin in example/.")
    p.add_argument("id", help="lowercase letters, digits and hyphens")
    p.add_argument("--name", help="name in the store")
    p.add_argument("--author", default="Me")
    p.add_argument("--description", default="A clock with the date.")
    a = p.parse_args()
    if not re.fullmatch(r"[a-z0-9-]{1,40}", a.id):
        p.error("id may contain only lowercase letters a-z, digits and hyphens")
    folder = ROOT / "example" / a.id
    if folder.exists():
        p.error(f"{folder} already exists")
    name = a.name or a.id.replace("-", " ").capitalize()
    (folder / "src").mkdir(parents=True)
    manifest = {"id": a.id, "name": name, "version": "1.0.0", "author": a.author,
                "description": a.description, "interval": 1000, "permissions": []}
    text = json.dumps(manifest, ensure_ascii=False, indent=2) + "\n"
    (folder / "manifest.json").write_text(text, encoding="utf-8", newline="\n")
    (folder / "README.md").write_text(f"# {name}\n\n{a.description}\n", encoding="utf-8", newline="\n")
    (folder / "src" / "main.lua").write_text(MAIN, encoding="utf-8", newline="\n")
    license_text = MIT.format(year=date.today().year, author=a.author)
    (folder / "LICENSE").write_text(license_text, encoding="utf-8", newline="\n")
    print(f"Done: {folder}\nEdit src/main.lua and build the project; the plugin will be in the store. Guide: docs/plugin.md")
    return 0


if __name__ == "__main__":
    sys.exit(main())
