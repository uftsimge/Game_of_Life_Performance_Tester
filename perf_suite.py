"""
Saf Performans Test Merkezi (C++ vs Saf Python vs Python+NumPy)
===============================================================
Arkadasinin game_of_life.py dosyasina DOKUNMADAN iki cekirdegi ayni PC'de,
grafik katmani sifir karisacak sekilde ayri alt sureclerde yaristirir.

Kullanim:
  python perf_suite.py --quick          # Hizli deneme (~20 sn: 100/200/400 + desenler)
  python perf_suite.py                  # Tam rapor testi (100..1600 + tum desenler)
  python perf_suite.py --only-patterns  # Sadece patterns/ icindeki ozel desenleri olc
"""

from __future__ import annotations

import argparse
import csv
import html
import json
import math
import os
import platform
import statistics
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
if hasattr(sys.stderr, "reconfigure"):
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")

HERE = Path(__file__).resolve().parent
PATTERNS_DIR = HERE / "patterns"
RESULTS_DIR = HERE / "results"
CPP_EXE = HERE / ("GameOfLife.exe" if os.name == "nt" else "GameOfLife")

STARTER_PATTERNS = {
    "rpentomino.cells": "!Name: R-Pentomino\n.OO\nOO.\n.O.\n",
    "gosper.cells": (
        "!Name: Gosper Glider Gun\n"
        "........................O...........\n"
        "......................O.O...........\n"
        "............OO......OO............OO\n"
        "...........O...O....OO............OO\n"
        "OO........O.....O...OO..............\n"
        "OO........O...O.OO....O.O...........\n"
        "..........O.....O.......O...........\n"
        "...........O...O....................\n"
        "............OO......................\n"
    ),
    "gun_eater.cells": (
        "!Name: Gosper Gun + Eater 1 (Turing Sinyal + Yutucu)\n"
        "........................O...........\n"
        "......................O.O...........\n"
        "............OO......OO............OO\n"
        "...........O...O....OO............OO\n"
        "OO........O.....O...OO..............\n"
        "OO........O...O.OO....O.O...........\n"
        "..........O.....O.......O...........\n"
        "...........O...O....................\n"
        "............OO......................\n"
        "....................................\n"
        "....................................\n"
        "....................................\n"
        "....................................\n"
        "....................................\n"
        "....................................\n"
        "....................................\n"
        "....................................\n"
        "...............................OO...\n"
        "...............................O.O..\n"
        ".................................O..\n"
        ".................................OO.\n"
    ),
}


def ensure_starter_patterns() -> None:
    PATTERNS_DIR.mkdir(exist_ok=True)
    if not any(PATTERNS_DIR.glob("*.cells")) and not any(PATTERNS_DIR.glob("*.rle")):
        for fname, content in STARTER_PATTERNS.items():
            (PATTERNS_DIR / fname).write_text(content, encoding="utf-8")


def fnv1a_64_hex(data: bytes | bytearray) -> str:
    h = 0xCBF29CE484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def parse_pattern_file(filepath: Path) -> list[tuple[int, int]]:
    content = filepath.read_text(encoding="utf-8", errors="ignore")
    coords: list[tuple[int, int]] = []
    if filepath.suffix.lower() == ".rle":
        body_parts = []
        for line in content.splitlines():
            s = line.strip()
            if not s or s.startswith("#") or s[0] in ("x", "X"):
                continue
            body_parts.append(s)
        body = "".join(body_parts)
        r = c = run_count = 0
        for ch in body:
            if ch == "!":
                break
            if ch.isdigit():
                run_count = run_count * 10 + int(ch)
            elif ch in ("b", "o", "$"):
                cnt = run_count or 1
                run_count = 0
                if ch == "b":
                    c += cnt
                elif ch == "o":
                    for _ in range(cnt):
                        coords.append((r, c))
                        c += 1
                elif ch == "$":
                    r += cnt
                    c = 0
    else:
        r = 0
        for line in content.splitlines():
            if line.startswith("!"):
                continue
            for c, ch in enumerate(line):
                if ch in ("O", "o", "#"):
                    coords.append((r, c))
            r += 1
    return coords


def load_pattern_into_grid(grid, filepath: Path) -> None:
    coords = parse_pattern_file(filepath)
    if not coords:
        return
    ph = max(r for r, _ in coords) + 1
    pw = max(c for _, c in coords) + 1
    start_r = max(0, (grid.height - ph) // 2)
    start_c = max(0, (grid.width - pw) // 2)
    for r, c in coords:
        rr, cc = start_r + r, start_c + c
        if grid.wrap or (0 <= rr < grid.height and 0 <= cc < grid.width):
            grid.set(rr, cc, True)


def peak_memory_mb() -> float:
    if os.name == "nt":
        import ctypes
        from ctypes import wintypes

        class PMC(ctypes.Structure):
            _fields_ = [
                ("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD),
                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t),
            ]

        pmc = PMC()
        pmc.cb = ctypes.sizeof(PMC)
        k32 = ctypes.WinDLL("kernel32")
        k32.GetCurrentProcess.restype = wintypes.HANDLE
        psapi = ctypes.WinDLL("psapi")
        psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(PMC), wintypes.DWORD]
        psapi.GetProcessMemoryInfo(k32.GetCurrentProcess(), ctypes.byref(pmc), pmc.cb)
        return pmc.PeakWorkingSetSize / (1024 * 1024)
    import resource
    rss = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    return rss / (1024 * 1024) if sys.platform == "darwin" else rss / 1024


def system_info() -> dict:
    info = {
        "os": platform.platform(),
        "cpu": platform.processor(),
        "logical_cores": os.cpu_count(),
        "python": f"{platform.python_implementation()} {platform.python_version()}",
        "python_compiler": platform.python_compiler(),
    }
    if os.name == "nt":
        try:
            import winreg
            key = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0")
            info["cpu"] = winreg.QueryValueEx(key, "ProcessorNameString")[0].strip()
            import ctypes

            class MS(ctypes.Structure):
                _fields_ = [
                    ("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                    ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                    ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                    ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                    ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
                ]
            ms = MS()
            ms.dwLength = ctypes.sizeof(MS)
            ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(ms))
            info["ram_gb"] = round(ms.ullTotalPhys / (1024**3), 1)
        except OSError:
            pass
    try:
        import numpy
        info["numpy"] = numpy.__version__
    except ImportError:
        info["numpy"] = "yok"
    return info


def py_worker(mode: str, impl: str, args_list: list[str]) -> dict:
    base_mem = peak_memory_mb()
    from game_of_life import GameOfLife, Grid, LcgRandom, NumpyGameOfLife
    if impl == "numpy":
        import numpy  # noqa: F401

    t0 = time.perf_counter()
    if mode == "random":
        size, gens, seed, density = map(int, args_list)
        w = h = size
        grid = Grid(w, h, wrap=False)
        grid.fill_random(LcgRandom(seed), density)
    else:
        fpath = Path(args_list[0])
        w, h, gens, wrap_i = int(args_list[1]), int(args_list[2]), int(args_list[3]), int(args_list[4])
        grid = Grid(w, h, wrap=(wrap_i != 0))
        load_pattern_into_grid(grid, fpath)

    game = NumpyGameOfLife(grid) if impl == "numpy" else GameOfLife(grid)
    init_s = time.perf_counter() - t0

    w0, c0 = time.perf_counter(), time.process_time()
    game.run(gens)
    sim_s = time.perf_counter() - w0
    cpu_s = time.process_time() - c0

    return {
        "init_s": init_s,
        "sim_s": sim_s,
        "cpu_s": cpu_s,
        "cpu_pct": (100.0 * cpu_s / sim_s) if sim_s > 0 else 0.0,
        "ns_per_cell": (sim_s / (w * h * gens) * 1e9) if gens > 0 else 0.0,
        "base_mem_mb": base_mem,
        "peak_mem_mb": peak_memory_mb(),
        "grid_kb": sys.getsizeof(grid.cells) / 1024.0,
        "population": game.population(),
        "board_hash": fnv1a_64_hex(grid.cells),
    }


def run_cpp_worker(mode: str, args_list: list[str]) -> dict:
    if mode == "random":
        cmd = [str(CPP_EXE), "--worker", *args_list]
    else:
        cmd = [str(CPP_EXE), "--worker-pattern", *args_list]
    res = subprocess.run(cmd, capture_output=True, text=True, check=True, cwd=HERE)
    parts = res.stdout.strip().splitlines()[-1].split(",")
    return {
        "init_s": float(parts[0]),
        "sim_s": float(parts[1]),
        "cpu_s": float(parts[2]),
        "cpu_pct": float(parts[3]),
        "ns_per_cell": float(parts[4]),
        "base_mem_mb": float(parts[5]),
        "peak_mem_mb": float(parts[6]),
        "grid_kb": float(parts[7]),
        "population": int(parts[8]),
        "board_hash": parts[9].strip(),
    }


def run_py_worker_subprocess(mode: str, impl: str, args_list: list[str]) -> dict:
    cmd = [sys.executable, str(Path(__file__).resolve()), "--py-worker", mode, impl, *args_list]
    res = subprocess.run(cmd, capture_output=True, text=True, check=True, cwd=HERE)
    return json.loads(res.stdout.strip().splitlines()[-1])


AVG_KEYS = ["init_s", "sim_s", "cpu_s", "cpu_pct", "ns_per_cell", "base_mem_mb", "peak_mem_mb", "grid_kb"]


def summarize(rows: list[dict], meta: dict) -> dict:
    avg = dict(meta)
    for k in AVG_KEYS:
        avg[k] = statistics.mean(r[k] for r in rows)
    avg["sim_s_stdev"] = statistics.stdev(r["sim_s"] for r in rows) if len(rows) > 1 else 0.0
    avg["population"] = rows[0]["population"]
    avg["board_hash"] = rows[0]["board_hash"]
    return avg


def write_csv(path: Path, fieldnames: list[str], rows: list[dict]) -> None:
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=fieldnames, extrasaction="ignore")
        w.writeheader()
        for r in rows:
            w.writerow({k: (round(v, 6) if isinstance(v, float) else v) for k, v in r.items()})


def svg_bar_chart(title: str, groups: list[tuple[str, dict[str, float]]], unit: str) -> str:
    colors = {"cpp": "#34d399", "numpy": "#60a5fa", "pure": "#f87171"}
    labels = {"cpp": "C++17", "numpy": "Python + NumPy", "pure": "Python (Saf)"}
    all_vals = [v for _, d in groups for v in d.values() if v > 0]
    if not all_vals:
        return ""
    max_log = max(math.log10(v) for v in all_vals)
    min_log = min(math.log10(v) for v in all_vals)
    lo = math.floor(min_log) - 0.5
    hi = max(lo + 1.0, math.ceil(max_log) + 0.3)

    w, h = 760, 270
    pad_l, pad_r, pad_t, pad_b = 64, 24, 38, 48
    cw, ch = w - pad_l - pad_r, h - pad_t - pad_b
    n = len(groups)
    gw = cw / max(n, 1)

    parts = [f'<svg viewBox="0 0 {w} {h}" class="chart">']
    parts.append(f'<text x="{pad_l}" y="22" fill="#e5e7eb" font-size="14" font-weight="600">{html.escape(title)} (Log Olcek - {unit})</text>')
    parts.append(f'<line x1="{pad_l}" y1="{pad_t+ch}" x2="{w-pad_r}" y2="{pad_t+ch}" stroke="#475569"/>')

    for i, (gname, vals) in enumerate(groups):
        gx = pad_l + i * gw
        keys = [k for k in ("pure", "numpy", "cpp") if k in vals]
        bw = min(28, (gw - 16) / max(len(keys), 1))
        start_x = gx + (gw - bw * len(keys)) / 2
        for j, k in enumerate(keys):
            v = max(vals[k], 1e-9)
            frac = (math.log10(v) - lo) / (hi - lo)
            bh = max(3, frac * ch)
            x = start_x + j * bw
            y = pad_t + ch - bh
            parts.append(
                f'<rect x="{x:.1f}" y="{y:.1f}" width="{bw-3:.1f}" height="{bh:.1f}" '
                f'rx="3" fill="{colors[k]}"><title>{labels[k]}: {v:.4f} {unit}</title></rect>'
            )
            parts.append(
                f'<text x="{x + (bw-3)/2:.1f}" y="{y - 4:.1f}" text-anchor="middle" '
                f'fill="#cbd5e1" font-size="9">{v:.3g}</text>'
            )
        parts.append(
            f'<text x="{gx + gw/2:.1f}" y="{pad_t + ch + 18}" text-anchor="middle" '
            f'fill="#94a3b8" font-size="11">{html.escape(gname)}</text>'
        )

    lx = w - 260
    for idx, k in enumerate(("pure", "numpy", "cpp")):
        parts.append(f'<rect x="{lx + idx*88}" y="10" width="10" height="10" rx="2" fill="{colors[k]}"/>')
        parts.append(f'<text x="{lx + idx*88 + 14}" y="19" fill="#cbd5e1" font-size="10">{labels[k]}</text>')
    parts.append("</svg>")
    return "\n".join(parts)


def build_dashboard(info: dict, rand_summary: list[dict], pat_summary: list[dict]) -> None:
    labels = {"cpp": "C++17", "numpy": "Python + NumPy", "pure": "Python (Saf)"}

    def build_table(rows: list[dict], label_fn) -> tuple[str, list[tuple[str, dict[str, float]]]]:
        grouped: dict[str, dict[str, dict]] = defaultdict(dict)
        order = []
        for r in rows:
            gk = label_fn(r)
            if gk not in grouped:
                order.append(gk)
            grouped[gk][r["impl"]] = r

        trs = []
        chart_groups = []
        for gk in order:
            im = grouped[gk]
            hashes = {r["board_hash"] for r in im.values()}
            pops = {r["population"] for r in im.values()}
            ok = (len(hashes) == 1 and len(pops) == 1)
            badge = '<span class="ok">[OK] %100 Eslesme</span>' if ok else '<span class="err">[FARK] FARK VAR</span>'
            cpp_t = im["cpp"]["sim_s"] if "cpp" in im else None
            chart_groups.append((gk, {k: v["sim_s"] for k, v in im.items()}))

            for impl in ("pure", "numpy", "cpp"):
                if impl not in im:
                    continue
                r = im[impl]
                speedup = f"{r['sim_s'] / cpp_t:.1f}x yavas" if (cpp_t and cpp_t > 0 and impl != "cpp") else ("1.0x (Baz)" if impl == "cpp" else "-")
                trs.append(
                    f"<tr><td><strong>{html.escape(gk)}</strong></td>"
                    f"<td><span class='tag tag-{impl}'>{labels[impl]}</span></td>"
                    f"<td>{r['sim_s']:.4f} s <small>+/-{r['sim_s_stdev']:.4f}</small></td>"
                    f"<td>{speedup}</td>"
                    f"<td>{r['ns_per_cell']:.1f} ns</td>"
                    f"<td>{r['peak_mem_mb']:.1f} MB</td>"
                    f"<td>{r['cpu_pct']:.0f}%</td>"
                    f"<td>{r['population']:,}</td>"
                    f"<td><code>{r['board_hash'][:8]}</code> {badge}</td></tr>"
                )
        return "\n".join(trs), chart_groups

    rand_trs, rand_chart_data = build_table(rand_summary, lambda r: f"{r['size']}x{r['size']}")
    pat_trs, pat_chart_data = build_table(pat_summary, lambda r: r["pattern"])

    info_cards = "".join(
        f"<div class='card'><div class='k'>{html.escape(str(k))}</div><div class='v'>{html.escape(str(v))}</div></div>"
        for k, v in info.items()
    )

    page = f"""<!doctype html>
<html lang="tr">
<head>
<meta charset="utf-8">
<title>Game of Life — Saf Performans Dashboard</title>
<style>
  body {{ font-family: system-ui, -apple-system, sans-serif; background: #0f172a; color: #e2e8f0; margin: 0; padding: 24px; }}
  h1 {{ margin: 0 0 6px; font-size: 24px; }}
  .sub {{ color: #94a3b8; margin-bottom: 20px; font-size: 14px; }}
  h2 {{ margin: 28px 0 12px; font-size: 18px; border-left: 4px solid #34d399; padding-left: 10px; }}
  .cards {{ display: grid; grid-template-columns: repeat(auto-fit, minmax(180px, 1fr)); gap: 10px; margin-bottom: 20px; }}
  .card {{ background: #1e293b; padding: 12px; border-radius: 8px; border: 1px solid #334155; }}
  .card .k {{ font-size: 11px; text-transform: uppercase; color: #94a3b8; }}
  .card .v {{ font-size: 14px; font-weight: 600; margin-top: 4px; word-break: break-word; }}
  table {{ width: 100%; border-collapse: collapse; background: #1e293b; border-radius: 8px; overflow: hidden; font-size: 13px; }}
  th, td {{ padding: 9px 11px; border-bottom: 1px solid #334155; text-align: left; }}
  th {{ background: #0b1220; color: #94a3b8; font-weight: 600; }}
  tr:hover {{ background: #263349; }}
  .tag {{ padding: 2px 8px; border-radius: 99px; font-size: 12px; font-weight: 600; }}
  .tag-cpp {{ background: #064e3b; color: #6ee7b7; }}
  .tag-numpy {{ background: #1e3a8a; color: #93c5fd; }}
  .tag-pure {{ background: #7f1d1d; color: #fca5a5; }}
  .ok {{ color: #34d399; font-weight: 600; }}
  .err {{ color: #f87171; font-weight: 700; }}
  .chart {{ width: 100%; max-width: 820px; background: #1e293b; border: 1px solid #334155; border-radius: 8px; margin: 12px 0 18px; display: block; }}
  code {{ background: #0f172a; padding: 2px 5px; border-radius: 4px; color: #cbd5e1; }}
</style>
</head>
<body>
  <h1>Game of Life — Saf Performans Karsilastirma Merkezi</h1>
  <div class="sub">Grafik katmani tamamen izole edilerek, ayri alt sureclerde 3'er tekrar ile olculmustur (FNV-1a tahta hash dogrulamali).</div>

  <div class="cards">{info_cards}</div>

  {"<h2>1. Olceklenebilirlik Testi (Rastgele Tahta, %30 Yogunluk)</h2>" + svg_bar_chart("Calisma Suresi - Izgara Boyutu", rand_chart_data, "sn") + "<table><thead><tr><th>Izgara</th><th>Motor</th><th>Ort. Sure</th><th>C++ Fark</th><th>Maliyet</th><th>Tepe RAM</th><th>CPU</th><th>Son Canli</th><th>Hash Dogrulama</th></tr></thead><tbody>" + rand_trs + "</tbody></table>" if rand_summary else ""}

  {"<h2>2. Ozel Desen / Turing Testleri (patterns/ klasoru)</h2>" + svg_bar_chart("Calisma Suresi - Ozel Desenler", pat_chart_data, "sn") + "<table><thead><tr><th>Desen</th><th>Motor</th><th>Ort. Sure</th><th>C++ Fark</th><th>Maliyet</th><th>Tepe RAM</th><th>CPU</th><th>Son Canli</th><th>Hash Dogrulama</th></tr></thead><tbody>" + pat_trs + "</tbody></table>" if pat_summary else ""}
</body>
</html>"""
    (RESULTS_DIR / "dashboard.html").write_text(page, encoding="utf-8")


def main() -> None:
    p = argparse.ArgumentParser(description="Game of Life C++ / Python Saf Performans Test Merkezi")
    p.add_argument("--quick", action="store_true", help="Hizli test (100, 200, 400; 50 nesil)")
    p.add_argument("--only-patterns", action="store_true", help="Sadece patterns/ icindeki desenleri olc")
    p.add_argument("--sizes", type=int, nargs="+", default=None)
    p.add_argument("--generations", type=int, default=None)
    p.add_argument("--pattern-width", type=int, default=120)
    p.add_argument("--pattern-height", type=int, default=100)
    p.add_argument("--pattern-gens", type=int, default=200)
    p.add_argument("--runs", type=int, default=3)
    p.add_argument("--seed", type=int, default=42)
    p.add_argument("--density", type=int, default=30)
    p.add_argument("--py-worker", nargs="+", help=argparse.SUPPRESS)
    a = p.parse_args()

    if a.py_worker:
        mode, impl, *rest = a.py_worker
        print(json.dumps(py_worker(mode, impl, rest)))
        return

    if not CPP_EXE.exists():
        raise SystemExit(
            f"HATA: '{CPP_EXE.name}' bulunamadi!\n"
            f"GameOfLife.cpp degil, derlenmis 'GameOfLife.exe' dosyasini bu klasore kopyalaman gerekiyor:\n  {HERE}"
        )

    ensure_starter_patterns()
    RESULTS_DIR.mkdir(exist_ok=True)

    info = system_info()
    impls = ["pure"]
    if info["numpy"] != "yok":
        impls.append("numpy")
    impls.append("cpp")

    sizes = a.sizes if a.sizes else ([100, 200, 400] if a.quick else [100, 200, 400, 800, 1600])
    gens = a.generations if a.generations is not None else (50 if a.quick else 100)
    pat_gens = 100 if a.quick else a.pattern_gens

    with open(RESULTS_DIR / "system_info.txt", "w", encoding="utf-8") as f:
        for k, v in info.items():
            f.write(f"{k}: {v}\n")

    print("=== SAF PERFORMANS TEST MERKEZI ===")
    print("Motorlar:", ", ".join(impls))
    print("CPU     :", info.get("cpu"), "| RAM:", info.get("ram_gb", "?"), "GB\n")

    # 1. Rastgele olceklenebilirlik testleri
    rand_summary: list[dict] = []
    if not a.only_patterns:
        print(f"--- 1. OLCEKLENEBILIRLIK TESTI (sizes={sizes}, nesil={gens}, tekrar={a.runs}) ---")
        for size in sizes:
            hashes_for_size = set()
            for impl in impls:
                runs_data = []
                wargs = [str(size), str(gens), str(a.seed), str(a.density)]
                for _ in range(a.runs):
                    row = run_cpp_worker("random", wargs) if impl == "cpp" else run_py_worker_subprocess("random", impl, wargs)
                    runs_data.append(row)
                s = summarize(runs_data, {"impl": impl, "size": size, "cells": size * size, "generations": gens})
                rand_summary.append(s)
                hashes_for_size.add((s["population"], s["board_hash"]))
                print(f"  {impl:5} | {size:4}x{size:<4} | {s['sim_s']:8.4f} s (+/-{s['sim_s_stdev']:.4f}) | "
                      f"{s['peak_mem_mb']:6.1f} MB | canli={s['population']:<7} | hash={s['board_hash'][:8]}")
            print("  >> Dogrulama:", "[OK] TUM MOTORLAR %100 ESIT\n" if len(hashes_for_size) == 1 else f"[FARK] FARKLI: {hashes_for_size}\n")

        sfields = ["impl", "size", "cells", "generations", "init_s", "sim_s", "sim_s_stdev",
                   "cpu_s", "cpu_pct", "ns_per_cell", "base_mem_mb", "peak_mem_mb", "grid_kb", "population"]
        write_csv(RESULTS_DIR / "python_summary.csv", sfields, [r for r in rand_summary if r["impl"] != "cpp"])
        write_csv(RESULTS_DIR / "cpp_summary.csv", sfields, [r for r in rand_summary if r["impl"] == "cpp"])

    # 2. Ozel desen testleri (patterns/*.cells ve patterns/*.rle)
    pat_files = sorted(list(PATTERNS_DIR.glob("*.cells")) + list(PATTERNS_DIR.glob("*.rle")))
    pat_summary: list[dict] = []
    if pat_files:
        print(f"--- 2. OZEL DESEN TESTLERI ({a.pattern_width}x{a.pattern_height}, {pat_gens} nesil, tekrar={a.runs}) ---")
        for pf in pat_files:
            hashes_for_pat = set()
            for impl in impls:
                runs_data = []
                wargs = [str(pf), str(a.pattern_width), str(a.pattern_height), str(pat_gens), "0"]
                for _ in range(a.runs):
                    row = run_cpp_worker("pattern", wargs) if impl == "cpp" else run_py_worker_subprocess("pattern", impl, wargs)
                    runs_data.append(row)
                s = summarize(runs_data, {
                    "pattern": pf.name, "impl": impl,
                    "width": a.pattern_width, "height": a.pattern_height,
                    "cells": a.pattern_width * a.pattern_height, "generations": pat_gens
                })
                pat_summary.append(s)
                hashes_for_pat.add((s["population"], s["board_hash"]))
                print(f"  {impl:5} | {pf.name:20} | {s['sim_s']:8.4f} s (+/-{s['sim_s_stdev']:.4f}) | "
                      f"{s['peak_mem_mb']:6.1f} MB | canli={s['population']:<6} | hash={s['board_hash'][:8]}")
            print("  >> Dogrulama:", "[OK] TUM MOTORLAR %100 ESIT\n" if len(hashes_for_pat) == 1 else f"[FARK] FARKLI: {hashes_for_pat}\n")

        pfields = ["pattern", "impl", "width", "height", "cells", "generations", "init_s", "sim_s",
                   "sim_s_stdev", "cpu_s", "cpu_pct", "ns_per_cell", "peak_mem_mb", "population", "board_hash"]
        write_csv(RESULTS_DIR / "pattern_summary.csv", pfields, pat_summary)

    build_dashboard(info, rand_summary, pat_summary)
    print(f"Tamamlandi! Dashboard hazir: {RESULTS_DIR / 'dashboard.html'}")
    print("Tarayicida acmak icin: start results\\dashboard.html")
    if not a.only_patterns:
        print("PNG grafikler ve tablo.md icin: python plot_results.py")


if __name__ == "__main__":
    main()