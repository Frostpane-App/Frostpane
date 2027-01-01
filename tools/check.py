"""Checks the whole project: build, tests, plugins, themes and formatting.

    python tools/check.py
"""
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"


def step(name: str, command: list, env: dict) -> bool:
    r = subprocess.run([str(c) for c in command], cwd=ROOT, env=env, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    warned = "warning:" in r.stdout + r.stderr
    ok = r.returncode == 0 and not warned
    print(f"{'ok   ' if ok else 'ERROR'} {name}")
    if not ok:
        print((r.stdout + r.stderr).strip()[-4000:])
    return ok


def phrases() -> bool:
    """Every text shown to the user has a translation in lang/*.json, and no translation is left over."""
    app = [f for d in ("src", "include") for f in (ROOT / d).rglob("*.[ch]pp")]
    app += (ROOT / "assets" / "themes").glob("*.json")
    places = [(ROOT / "assets" / "lang", app)]
    for d in (ROOT / "example").iterdir():
        places.append((d / "lang", [*(d / "src").rglob("*.lua"), d / "manifest.json"]))
    problems = []
    for lang, files in places:
        code = "\n".join(f.read_text(encoding="utf-8") for f in files)
        code = re.sub(r"^\s*//.*$", "", code, flags=re.M)
        code = re.sub(r'(?<!\\)"\s*\n\s*"', "", code)  # one text on more lines
        used = {json.loads(f'"{t}"') for t in re.findall(r'\btrw?\(\s*"((?:[^"\\]|\\.)*)"', code)}
        for file in lang.glob("*.json"):
            known = json.loads(file.read_text(encoding="utf-8"))
            problems += [f"{file}: missing {t!r}" for t in sorted(used - known.keys())]
            problems += [f"{file}: not used {t!r}" for t in known if json.dumps(t, ensure_ascii=False) not in code]
    print("ERROR translations" if problems else "ok    translations", *problems, sep="\n      ")
    return not problems


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    cache = BUILD / "CMakeCache.txt"
    if not cache.exists():
        print("Prepare the project first: cmake --preset release")
        return 1
    compiler = re.search(r"^CMAKE_CXX_COMPILER:\w+=(.+)$", cache.read_text(encoding="utf-8"), re.M)
    env = dict(os.environ)
    if compiler:  # the compiler needs its own DLLs even when it is not in PATH
        env["PATH"] = str(Path(compiler[1]).parent) + os.pathsep + env["PATH"]
    ok = step("build", [shutil.which("cmake", path=env["PATH"]) or "cmake", "--build", BUILD], env)
    if ok:
        tests = BUILD / "bin" / "core_tests.exe"
        ok = step("tests, plugins and themes", [tests, ROOT / "example", ROOT / "assets" / "themes"], env)
    ok &= phrases()
    if tool := shutil.which("clang-format", path=env["PATH"]):
        files = [f for d in ("src", "include", "tests", "discord") for f in (ROOT / d).rglob("*.[ch]pp")]
        ok &= step("formatting", [tool, "--dry-run", "--Werror", *files], env)
    else:
        print("----- formatting (clang-format is missing)")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
