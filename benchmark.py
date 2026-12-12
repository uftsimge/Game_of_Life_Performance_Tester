"""
Ölçüm deneyi — Python tarafı
============================
Ödevin istediği şekilde: farklı ızgara boyutları (nesne/veri miktarı) için
her ölçüm 3 kez, her biri AYRI bir süreçte çalıştırılır ve ortalaması alınır.
Tahtanın dışı ölü kabul edilir (kenarlar bağlı değil), C++ sürümüyle aynı.

Ölçülenler (her çalıştırma için):
  init_s        ızgaranın oluşturulup LCG ile doldurulma süresi
  sim_s         G nesil simülasyonun duvar saati süresi (perf_counter)
  cpu_s         aynı aralıktaki işlemci süresi (process_time)
  cpu_pct       cpu_s / sim_s * 100  (tek iş parçacığı => ~%100 beklenir)
  ns_per_cell   sim_s / (hücre * nesil)  -> boyuttan bağımsız birim maliyet
  base_mem_mb   ızgara oluşturulmadan önceki süreç belleği (yorumlayıcı yükü)
  peak_mem_mb   sürecin tepe çalışma kümesi (Windows: PeakWorkingSetSize, Linux/mac: ru_maxrss)
  grid_kb       tek ızgara tamponunun boyutu (sys.getsizeof)
  population    son nesildeki canlı hücre sayısı (C++ sonucuyla birebir aynı olmalı)

Kullanım:
  python benchmark.py                               # varsayılan: 100..1600, 100 nesil, 3 tekrar
  python benchmark.py --sizes 100 200 --generations 50 --runs 3
  python benchmark.py --impl pure numpy            # NumPy sürümünü de ölç
Çıktılar: results/python_raw.csv, results/python_summary.csv, results/system_info.txt
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import platform
import statistics
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
RESULTS = HERE / "results"


# ───────────── bellek ve sistem bilgisi ─────────────

def peak_memory_mb() -> float:
    if os.name == "nt":
        import ctypes
        from ctypes import wintypes

        class PMC(ctypes.Structure):
            _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD),
                        ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                        ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]

        pmc = PMC()
        pmc.cb = ctypes.sizeof(PMC)
        k32 = ctypes.WinDLL("kernel32")
        k32.GetCurrentProcess.restype = wintypes.HANDLE
        psapi = ctypes.WinDLL("psapi")
        psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(PMC), wintypes.DWORD]
        psapi.GetProcessMemoryInfo(k32.GetCurrentProcess(), ctypes.byref(pmc), pmc.cb)
        return pmc.PeakWorkingSetSize / 2**20
    import resource
    rss = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    return rss / 2**20 if sys.platform == "darwin" else rss / 1024


def system_info() -> dict:
    info = {
        "os": platform.platform(),
        "cpu": platform.processor(),
        "logical_cores": os.cpu_count(),
        "python": f"{platform.python_implementation()} {platform.python_version()}",
        "python_build": " ".join(platform.python_build()),
        "python_compiler": platform.python_compiler(),
    }
    if os.name == "nt":
        try:
            import winreg
            key = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0")
            info["cpu"] = winreg.QueryValueEx(key, "ProcessorNameString")[0].strip()
            import ctypes

            class MS(ctypes.Structure):
                _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                            ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                            ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                            ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                            ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]
            ms = MS()
            ms.dwLength = ctypes.sizeof(MS)
            ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(ms))
            info["ram_gb"] = round(ms.ullTotalPhys / 2**30, 1)
        except OSError:
            pass
    try:
        import numpy
        info["numpy"] = numpy.__version__
    except ImportError:
        info["numpy"] = "yok"
    return info


# ───────────── tek çalıştırma (alt süreç) ─────────────

def worker(impl: str, size: int, generations: int, seed: int, density: int) -> dict:
    base_mem = peak_memory_mb()
    from game_of_life import GameOfLife, Grid, LcgRandom, NumpyGameOfLife
    if impl == "numpy":
        import numpy  # noqa: F401  (içe aktarma süresi init_s'e karışmasın)

    t0 = time.perf_counter()
    grid = Grid(size, size, wrap=False)
    grid.fill_random(LcgRandom(seed), density)
    game = NumpyGameOfLife(grid) if impl == "numpy" else GameOfLife(grid)
    init_s = time.perf_counter() - t0

    w0, c0 = time.perf_counter(), time.process_time()
    game.run(generations)
    sim_s = time.perf_counter() - w0
    cpu_s = time.process_time() - c0

    return {
        "impl": impl, "size": size, "cells": size * size, "generations": generations,
        "init_s": init_s, "sim_s": sim_s, "cpu_s": cpu_s,
        "cpu_pct": 100 * cpu_s / sim_s if sim_s else 0.0,
        "ns_per_cell": sim_s / (size * size * generations) * 1e9 if generations else 0.0,
        "base_mem_mb": base_mem, "peak_mem_mb": peak_memory_mb(),
        "grid_kb": sys.getsizeof(grid.cells) / 1024,
        "population": game.population(),
    }


# ───────────── ana deney ─────────────

FIELDS = ["impl", "size", "cells", "generations", "run", "init_s", "sim_s", "cpu_s", "cpu_pct",
          "ns_per_cell", "base_mem_mb", "peak_mem_mb", "grid_kb", "population"]
AVG = ["init_s", "sim_s", "cpu_s", "cpu_pct", "ns_per_cell", "base_mem_mb", "peak_mem_mb", "grid_kb"]


def main() -> None:
    p = argparse.ArgumentParser(description="Game of Life Python ölçüm deneyi")
    p.add_argument("--sizes", type=int, nargs="+", default=[100, 200, 400, 800, 1600])
    p.add_argument("--generations", type=int, default=100)
    p.add_argument("--runs", type=int, default=3)
    p.add_argument("--seed", type=int, default=42)
    p.add_argument("--density", type=int, default=30)
    p.add_argument("--impl", nargs="+", choices=["pure", "numpy"], default=["pure", "numpy"])
    p.add_argument("--worker", nargs=3, metavar=("IMPL", "SIZE", "GENS"), help=argparse.SUPPRESS)
    a = p.parse_args()

    if a.worker:
        impl, size, gens = a.worker
        print(json.dumps(worker(impl, int(size), int(gens), a.seed, a.density)))
        return

    RESULTS.mkdir(exist_ok=True)
    info = system_info()
    info.update(generations=a.generations, runs=a.runs, seed=a.seed, density=a.density, edges="tahta dışı ölü (wrap=False)")
    with open(RESULTS / "system_info.txt", "w", encoding="utf-8") as f:
        for k, v in info.items():
            f.write(f"{k}: {v}\n")
    print("\n".join(f"  {k}: {v}" for k, v in info.items()), "\n")

    raw, summary = [], []
    for impl in a.impl:
        for size in a.sizes:
            rows = []
            for run in range(1, a.runs + 1):
                out = subprocess.run(
                    [sys.executable, str(Path(__file__).resolve()), "--seed", str(a.seed),
                     "--density", str(a.density), "--worker", impl, str(size), str(a.generations)],
                    capture_output=True, text=True, check=True, cwd=HERE)
                row = json.loads(out.stdout) | {"run": run}
                rows.append(row)
                print(f"{impl:5} {size:5}x{size:<5} çalıştırma {run}: {row['sim_s']:8.3f} s  "
                      f"{row['peak_mem_mb']:7.1f} MB  canlı={row['population']}")
            pops = {r["population"] for r in rows}
            if len(pops) != 1:
                raise RuntimeError(f"Tekrarlar farklı sonuç verdi: {pops}")
            avg = {k: rows[0][k] for k in ("impl", "size", "cells", "generations", "population")}
            avg |= {k: statistics.mean(r[k] for r in rows) for k in AVG}
            avg["sim_s_stdev"] = statistics.stdev(r["sim_s"] for r in rows) if len(rows) > 1 else 0.0
            raw += rows
            summary.append(avg)
            print(f"      ortalama: {avg['sim_s']:.3f} s (±{avg['sim_s_stdev']:.3f})\n")

    with open(RESULTS / "python_raw.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, FIELDS)
        w.writeheader()
        w.writerows(raw)
    sfields = ["impl", "size", "cells", "generations"] + AVG[:2] + ["sim_s_stdev"] + AVG[2:] + ["population"]
    with open(RESULTS / "python_summary.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, sfields)
        w.writeheader()
        for r in summary:
            w.writerow({k: (round(v, 6) if isinstance(v, float) else v) for k, v in r.items()})
    print(f"Sonuçlar: {RESULTS}")


if __name__ == "__main__":
    main()
