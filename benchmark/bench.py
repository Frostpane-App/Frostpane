"""Measure Frostpane: how fast it starts and how much CPU and memory it uses.

    python benchmark/bench.py                    without plugins, then each plugin separately
    python benchmark/bench.py dock --seconds 10  only the selected plugins
    python benchmark/bench.py --save before.json    save the results
    python benchmark/bench.py --compare before.json

The plugins will briefly appear on screen. A temporary folder is used, so your settings stay as they are.
"""
import argparse
import ctypes as c
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes as w
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BIN = ROOT / "build" / "bin"
WM_QUIT_APP = 0x8006

user = c.WinDLL("user32")
kernel = c.WinDLL("kernel32")
user.FindWindowW.restype = w.HWND
user.FindWindowW.argtypes = [w.LPCWSTR, w.LPCWSTR]
user.IsWindowVisible.argtypes = [w.HWND]
user.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
kernel.GetProcessTimes.argtypes = [w.HANDLE] + [c.POINTER(w.FILETIME)] * 4


class Memory(c.Structure):
    _fields_ = [("cb", w.DWORD), ("faults", w.DWORD)] + [(n, c.c_size_t) for n in (
        "peak_working", "working", "peak_paged", "paged", "peak_nonpaged", "nonpaged", "pagefile",
        "peak_pagefile", "private")]


kernel.K32GetProcessMemoryInfo.argtypes = [w.HANDLE, c.POINTER(Memory), w.DWORD]


def cpu_seconds(handle: int) -> float:
    t = [w.FILETIME() for _ in range(4)]
    kernel.GetProcessTimes(handle, *map(c.byref, t))
    return sum((x.dwHighDateTime << 32 | x.dwLowDateTime) / 1e7 for x in t[2:])


def private_mb(handle: int) -> float:
    m = Memory(cb=c.sizeof(Memory))
    kernel.K32GetProcessMemoryInfo(handle, c.byref(m), m.cb)
    return m.private / 2**20


def measure(plugin: str | None, seconds: float) -> dict[str, float]:
    with tempfile.TemporaryDirectory(prefix="frostpane-bench-", ignore_cleanup_errors=True) as tmp:
        data = Path(tmp)
        (data / "installed").mkdir()
        if plugin:
            shutil.copytree(ROOT / "example" / plugin, data / "installed" / plugin)
            (data / "state.txt").write_text(f"{plugin} 1 0 0 0\n")
        start = time.perf_counter()
        p = subprocess.Popen([BIN / "Frostpane.exe", "--tray"], env=dict(os.environ, FROSTPANE_DATA=tmp))
        handle = int(p._handle)
        try:
            wanted = "FrostpaneWidget" if plugin else "FrostpaneStore"
            while True:
                h = user.FindWindowW(wanted, None)
                if h and (not plugin or user.IsWindowVisible(h)):
                    break
                if p.poll() is not None or time.perf_counter() - start > 10:
                    raise RuntimeError(f"{plugin or 'Frostpane'}: window did not appear")
                time.sleep(0.001)
            shown = time.perf_counter() - start
            time.sleep(1)  # startup is not counted towards the load
            cpu, begin = cpu_seconds(handle), time.perf_counter()
            time.sleep(seconds)
            load = (cpu_seconds(handle) - cpu) / (time.perf_counter() - begin)
            return {"start_ms": round(shown * 1000, 1), "cpu": round(load * 100, 2),
                    "memory_mb": round(private_mb(handle), 1)}
        finally:
            if store := user.FindWindowW("FrostpaneStore", None):
                user.PostMessageW(store, WM_QUIT_APP, 0, 0)
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    p = argparse.ArgumentParser(description="Measure Frostpane startup, CPU and memory.")
    p.add_argument("plugins", nargs="*", help="plugin ids from example/")
    p.add_argument("--seconds", type=float, default=5, help="how long to measure CPU for")
    p.add_argument("--save", type=Path)
    p.add_argument("--compare", type=Path)
    a = p.parse_args()
    if not (BIN / "Frostpane.exe").exists():
        p.error("build the project first: cmake --build build")
    if user.FindWindowW("FrostpaneStore", None):
        p.error("Frostpane is running, quit it first")
    known = sorted(f.parent.name for f in (ROOT / "example").glob("*/manifest.json"))
    for name in a.plugins:
        if name not in known:
            p.error(f"plugin {name} is not in example/")
    before = json.loads(a.compare.read_text(encoding="utf-8")) if a.compare else {}
    results = {}
    print(f"{'':16}{'startup':>14}{'cpu':>14}{'memory':>14}")
    for plugin in a.plugins or [None, *known]:
        name = plugin or "no plugins"
        r = results[name] = measure(plugin, a.seconds)
        print(f"{name:16}{r['start_ms']:>11} ms{r['cpu']:>12} %{r['memory_mb']:>11} MB", flush=True)
        if old := before.get(name):
            print(f"{'  before':16}{old['start_ms']:>11} ms{old['cpu']:>12} %{old['memory_mb']:>11} MB")
    print("CPU: 100 % is one whole core.")
    if a.save:
        a.save.write_text(json.dumps(results, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
