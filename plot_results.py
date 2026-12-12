"""
Ölçüm sonuçlarından rapor için grafik ve tablo üretir.

Okur:   results/python_summary.csv   (benchmark.py çıktısı)
        results/cpp_summary.csv      (C++ ekibinin çıktısı — varsa, aynı sütunlar)
Yazar:  results/sure_grafik.png, results/hucre_basi_sure.png, results/bellek_grafik.png,
        results/tablo.md  (rapora yapıştırılabilir Markdown tablo)

Gerekli: pip install matplotlib
"""

from __future__ import annotations

import csv
from collections import defaultdict
from pathlib import Path

RESULTS = Path(__file__).resolve().parent / "results"
LABELS = {"pure": "Python (saf)", "numpy": "Python + NumPy", "cpp": "C++"}


def load() -> dict[str, list[dict]]:
    series: dict[str, list[dict]] = defaultdict(list)
    for name in ("python_summary.csv", "cpp_summary.csv"):
        path = RESULTS / name
        if not path.exists():
            continue
        with open(path, encoding="utf-8") as f:
            for row in csv.DictReader(f):
                for k, v in row.items():
                    if k != "impl":
                        row[k] = float(v) if v not in ("", None) else None
                series[row["impl"]].append(row)
    for rows in series.values():
        rows.sort(key=lambda r: r["cells"])
    return series


def write_table(series: dict[str, list[dict]]) -> None:
    lines = ["| Uygulama | Izgara | Hücre | Ort. süre (s) | Std. sapma | ns/hücre/nesil | Tepe bellek (MB) | Son canlı |",
             "|---|---|---:|---:|---:|---:|---:|---:|"]
    for impl, rows in series.items():
        for r in rows:
            size = int(r["size"])
            lines.append(f"| {LABELS.get(impl, impl)} | {size}×{size} | {int(r['cells']):,} | "
                         f"{r['sim_s']:.4f} | {r.get('sim_s_stdev') or 0:.4f} | {r['ns_per_cell']:.1f} | "
                         f"{r['peak_mem_mb']:.1f} | {int(r['population']):,} |")
    # C++ ile Python aynı sonucu buldu mu?
    by_size = defaultdict(set)
    for rows in series.values():
        for r in rows:
            by_size[int(r["size"])].add(int(r["population"]))
    ok = all(len(v) == 1 for v in by_size.values())
    lines.append("")
    lines.append("Doğruluk kontrolü: tüm uygulamalar aynı son canlı hücre sayısını "
                 + ("buldu ✔" if ok else f"BULMADI ✘ {dict(by_size)}"))
    (RESULTS / "tablo.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))


def plot(series: dict[str, list[dict]]) -> None:
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("\nmatplotlib yüklü değil; grafikler atlandı. Kurmak için: python -m pip install matplotlib")
        return

    charts = [
        ("sim_s", "Ortalama çalışma süresi (s)", "Çalışma süresi – ızgara boyutu", "sure_grafik.png", True),
        ("ns_per_cell", "ns / hücre / nesil", "Hücre başına maliyet", "hucre_basi_sure.png", False),
        ("peak_mem_mb", "Tepe bellek (MB)", "Bellek kullanımı – ızgara boyutu", "bellek_grafik.png", True),
    ]
    for key, ylabel, title, fname, logy in charts:
        fig, ax = plt.subplots(figsize=(7, 4.2), dpi=150)
        for impl, rows in series.items():
            ax.plot([r["cells"] for r in rows], [r[key] for r in rows], marker="o",
                    label=LABELS.get(impl, impl))
        ax.set_xscale("log")
        if logy:
            ax.set_yscale("log")
        ax.set_xlabel("Hücre sayısı (log)")
        ax.set_ylabel(ylabel + (" (log)" if logy else ""))
        ax.set_title(title)
        ax.grid(True, which="both", alpha=0.3)
        ax.legend()
        fig.tight_layout()
        fig.savefig(RESULTS / fname)
        plt.close(fig)
        print(f"Grafik: {RESULTS / fname}")


if __name__ == "__main__":
    data = load()
    if not data:
        raise SystemExit("results/ içinde özet CSV bulunamadı. Önce benchmark.py çalıştırın.")
    write_table(data)
    plot(data)
