"""
Conway's Game of Life (Hayat Oyunu) — Python sürümü
====================================================
MTM 4661 Nesneye Yönelik İleri Programlama — C++ / Python karşılaştırma ödevi.

Kurallar (B3/S23): her hücrenin 8 komşusu sayılır.
  * Canlı hücre 2 veya 3 canlı komşuyla yaşar, aksi hâlde ölür.
  * Ölü hücre tam 3 canlı komşuyla canlanır.
  * Tahtanın dışı ölü kabul edilir: kenardaki hücrenin tahta dışına düşen
    komşuları 0 sayılır (varsayılan). --wrap ile kenarlar birbirine bağlanabilir.

Nesne yönelimli tasarım
  Rule (soyut)        -> LifeLikeRule -> ConwayRule, HighLifeRule   (kalıtım + çok biçimlilik)
  Grid                -> hücreleri tek boyutlu bytearray'de tutar (C++'taki std::vector<uint8_t> karşılığı)
  LcgRandom           -> C++ ile BİREBİR aynı başlangıç ızgarasını üreten rastgele sayı üreteci
  GameOfLife          -> Grid + Rule bileşimi (composition), nesil hesaplama
  NumpyGameOfLife     -> GameOfLife'tan türetilir, step() metodunu NumPy ile ezer (override)
  Renderer (soyut)    -> ConsoleRenderer
  PatternLibrary      -> hazır desenler

Kullanım:
  python game_of_life.py                          # rastgele başlangıç, terminalde animasyon
  python game_of_life.py --pattern gosper --width 50 --height 30
  python game_of_life.py --rule highlife --seed 7
  python game_of_life.py --list

Yalnızca standart kütüphane gerekir (NumpyGameOfLife hariç).
"""

from __future__ import annotations

import argparse
import os
import sys
import time
from abc import ABC, abstractmethod


# ═════════════════════════════════════════════
#  KURALLAR  (soyut sınıf + kalıtım)
# ═════════════════════════════════════════════

class Rule(ABC):
    """Bir hücrenin sonraki durumunu belirleyen kural arayüzü."""

    name: str = "rule"

    @abstractmethod
    def next_state(self, alive: bool, neighbors: int) -> bool:
        ...

    def transition_table(self) -> bytes:
        """18 elemanlı arama tablosu: tablo[canlı*9 + komşu] -> 0/1.
        Çok biçimli next_state() çağrısı her hücrede değil, bir kez yapılır."""
        return bytes(int(self.next_state(a == 1, n)) for a in (0, 1) for n in range(9))

    def __repr__(self) -> str:
        return f"{type(self).__name__}()"


class LifeLikeRule(Rule):
    """B/S gösterimiyle tanımlanan 'Life-like' kurallar (ör. B3/S23)."""

    def __init__(self, birth: set[int], survive: set[int], name: str | None = None):
        self.birth = frozenset(birth)
        self.survive = frozenset(survive)
        self.name = name or "B{}/S{}".format("".join(map(str, sorted(birth))),
                                             "".join(map(str, sorted(survive))))

    def next_state(self, alive: bool, neighbors: int) -> bool:
        return neighbors in (self.survive if alive else self.birth)


class ConwayRule(LifeLikeRule):
    def __init__(self):
        super().__init__({3}, {2, 3}, "Conway (B3/S23)")


class HighLifeRule(LifeLikeRule):
    def __init__(self):
        super().__init__({3, 6}, {2, 3}, "HighLife (B36/S23)")


RULES: dict[str, type[Rule]] = {"conway": ConwayRule, "highlife": HighLifeRule}


# ═════════════════════════════════════════════
#  RASTGELE SAYI ÜRETECİ  (C++ ile aynı sonuç)
# ═════════════════════════════════════════════

class LcgRandom:
    """Doğrusal eşlik üreteci (LCG). C++ sürümü aynı sabitleri kullanır,
    böylece iki dil de aynı başlangıç ızgarasını ve aynı sonucu üretir.
        state = (state * 1103515245 + 12345) mod 2^31
        değer = state >> 16          (0 .. 32767)"""

    A, C, MASK = 1103515245, 12345, 0x7FFFFFFF

    def __init__(self, seed: int = 42):
        self.state = seed & self.MASK

    def next(self) -> int:
        self.state = (self.state * self.A + self.C) & self.MASK
        return self.state >> 16


# ═════════════════════════════════════════════
#  IZGARA
# ═════════════════════════════════════════════

class Grid:
    """width x height hücre; satır-öncelikli tek boyutlu bytearray (1 bayt/hücre)."""

    __slots__ = ("width", "height", "wrap", "cells")

    def __init__(self, width: int, height: int, wrap: bool = False):
        if width <= 0 or height <= 0:
            raise ValueError("Genişlik ve yükseklik pozitif olmalı.")
        self.width = width
        self.height = height
        self.wrap = wrap  # False: tahta dışı ölü (varsayılan) / True: kenarlar birbirine bağlı (torus)
        self.cells = bytearray(width * height)

    # --- erişim ---
    def get(self, row: int, col: int) -> bool:
        return self.cells[(row % self.height) * self.width + (col % self.width)] == 1

    def set(self, row: int, col: int, alive: bool = True) -> None:
        self.cells[(row % self.height) * self.width + (col % self.width)] = 1 if alive else 0

    def clear(self) -> None:
        self.cells = bytearray(self.width * self.height)

    # --- doldurma ---
    def fill_random(self, rng: LcgRandom, density_percent: int = 30) -> None:
        """Satır-öncelikli sırayla her hücre için bir sayı çekilir."""
        cells = self.cells
        for i in range(len(cells)):
            cells[i] = 1 if rng.next() % 100 < density_percent else 0

    # --- sorgular ---
    def count_neighbors(self, row: int, col: int) -> int:
        count = 0
        for dr in (-1, 0, 1):
            for dc in (-1, 0, 1):
                if dr == 0 and dc == 0:
                    continue
                r, c = row + dr, col + dc
                if self.wrap:
                    r %= self.height
                    c %= self.width
                elif not (0 <= r < self.height and 0 <= c < self.width):
                    continue
                count += self.cells[r * self.width + c]
        return count

    def population(self) -> int:
        return self.cells.count(1)

    def snapshot(self) -> bytes:
        return bytes(self.cells)

    def __eq__(self, other: object) -> bool:
        return (isinstance(other, Grid) and self.width == other.width
                and self.height == other.height and self.cells == other.cells)

    def __repr__(self) -> str:
        return f"Grid({self.width}x{self.height}, wrap={self.wrap}, canlı={self.population()})"


# ═════════════════════════════════════════════
#  OYUN  (Grid + Rule bileşimi)
# ═════════════════════════════════════════════

class GameOfLife:
    """Saf Python uygulaması. Her nesilde tüm hücreler eşzamanlı güncellenir
    (eski ızgaradan okunur, yeni ızgaraya yazılır — çift tampon)."""

    def __init__(self, grid: Grid, rule: Rule | None = None):
        self.grid = grid
        self.rule = rule or ConwayRule()
        self.generation = 0
        self._table = self.rule.transition_table()

    def step(self) -> None:
        g = self.grid
        w, h, src = g.width, g.height, g.cells
        dst = bytearray(w * h)
        table = self._table
        zero_row = bytes(w + 1)

        # Komşu sütun indeksleri. Her satırın sonuna 1 adet 0 eklenir (indeks w);
        # sınırlı tahtada kenar dışı komşular bu 0'a yönlendirilir.
        if g.wrap:
            left = [(c - 1) % w for c in range(w)]
            right = [(c + 1) % w for c in range(w)]
        else:
            left = [w] + list(range(w - 1))
            right = list(range(1, w)) + [w]
        cols = list(zip(range(w), left, right))

        def row(r: int) -> bytes:
            if not g.wrap and (r < 0 or r >= h):
                return zero_row
            start = (r % h) * w
            return src[start:start + w] + b"\x00"

        above, cur = row(-1), row(0)
        for r in range(h):
            below = row(r + 1)
            base = r * w
            for c, l, rr in cols:
                n = (above[l] + above[c] + above[rr]
                     + cur[l] + cur[rr]
                     + below[l] + below[c] + below[rr])
                dst[base + c] = table[cur[c] * 9 + n]
            above, cur = cur, below

        g.cells = dst
        self.generation += 1

    def run(self, generations: int) -> None:
        for _ in range(generations):
            self.step()

    def population(self) -> int:
        return self.grid.population()


class NumpyGameOfLife(GameOfLife):
    """Aynı algoritma, vektörleştirilmiş NumPy ile (yalnızca step() ezilir).
    Python'da performans için C ile yazılmış kütüphanelere başvurmanın etkisini gösterir."""

    def __init__(self, grid: Grid, rule: Rule | None = None):
        super().__init__(grid, rule)
        import numpy as np  # isteğe bağlı bağımlılık
        self._np = np
        self._lut = np.frombuffer(self._table, dtype=np.uint8)

    def step(self) -> None:
        np = self._np
        g = self.grid
        a = np.frombuffer(g.cells, dtype=np.uint8).reshape(g.height, g.width)
        if g.wrap:
            n = sum(np.roll(np.roll(a, dr, 0), dc, 1)
                    for dr in (-1, 0, 1) for dc in (-1, 0, 1) if dr or dc)
        else:
            p = np.pad(a, 1)
            n = sum(p[1 + dr:1 + dr + g.height, 1 + dc:1 + dc + g.width]
                    for dr in (-1, 0, 1) for dc in (-1, 0, 1) if dr or dc)
        new = self._lut[a.astype(np.intp) * 9 + n]
        g.cells = bytearray(new.tobytes())
        self.generation += 1


# ═════════════════════════════════════════════
#  DESENLER
# ═════════════════════════════════════════════

class PatternLibrary:
    """Hazır desenler: (satır, sütun) koordinatları, sol-üst köşeye göre."""

    PATTERNS: dict[str, list[tuple[int, int]]] = {
        "blinker": [(0, 0), (0, 1), (0, 2)],
        "block": [(0, 0), (0, 1), (1, 0), (1, 1)],
        "beehive": [(0, 1), (0, 2), (1, 0), (1, 3), (2, 1), (2, 2)],
        "toad": [(0, 1), (0, 2), (0, 3), (1, 0), (1, 1), (1, 2)],
        "beacon": [(0, 0), (0, 1), (1, 0), (2, 3), (3, 2), (3, 3)],
        "glider": [(0, 1), (1, 2), (2, 0), (2, 1), (2, 2)],
        "lwss": [(0, 1), (0, 4), (1, 0), (2, 0), (2, 4), (3, 0), (3, 1), (3, 2), (3, 3)],
        "pulsar": [(r0, c) for r0 in (0, 5, 7, 12) for c in (2, 3, 4, 8, 9, 10)]
                  + [(r, c0) for c0 in (0, 5, 7, 12) for r in (2, 3, 4, 8, 9, 10)],
        "gosper": [
            (5, 1), (5, 2), (6, 1), (6, 2),
            (5, 11), (6, 11), (7, 11), (4, 12), (8, 12), (3, 13), (9, 13), (3, 14), (9, 14),
            (6, 15), (4, 16), (8, 16), (5, 17), (6, 17), (7, 17), (6, 18),
            (3, 21), (4, 21), (5, 21), (3, 22), (4, 22), (5, 22), (2, 23), (6, 23),
            (1, 25), (2, 25), (6, 25), (7, 25),
            (3, 35), (4, 35), (3, 36), (4, 36),
        ],
    }

    @classmethod
    def names(cls) -> list[str]:
        return sorted(cls.PATTERNS)

    @classmethod
    def place(cls, grid: Grid, name: str, top: int | None = None, left: int | None = None) -> None:
        if name not in cls.PATTERNS:
            raise KeyError(f"Bilinmeyen desen: {name}. Seçenekler: {', '.join(cls.names())}")
        cells = cls.PATTERNS[name]
        ph = max(r for r, _ in cells) + 1
        pw = max(c for _, c in cells) + 1
        if ph > grid.height or pw > grid.width:
            raise ValueError(f"'{name}' deseni ({pw}x{ph}) tahtaya ({grid.width}x{grid.height}) sığmıyor.")
        top = (grid.height - ph) // 2 if top is None else top
        left = (grid.width - pw) // 2 if left is None else left
        for r, c in cells:
            grid.set(top + r, left + c, True)


# ═════════════════════════════════════════════
#  GÖRÜNTÜLEME
# ═════════════════════════════════════════════

class Renderer(ABC):
    @abstractmethod
    def render(self, game: GameOfLife) -> None:
        ...


class ConsoleRenderer(Renderer):
    def __init__(self, alive: str = "█", dead: str = "·"):
        self.alive, self.dead = alive, dead
        self._clear = "cls" if os.name == "nt" else "clear"

    def to_text(self, grid: Grid) -> str:
        w = grid.width
        return "\n".join(
            "".join(self.alive if v else self.dead for v in grid.cells[r * w:(r + 1) * w])
            for r in range(grid.height))

    def render(self, game: GameOfLife) -> None:
        os.system(self._clear)
        print(self.to_text(game.grid))
        print(f"\n{game.rule.name}   Nesil: {game.generation}   "
              f"Canlı hücre: {game.population()}   (Çıkış: Ctrl+C)")


def animate(game: GameOfLife, renderer: Renderer, generations: int, delay: float) -> None:
    """Popülasyon sıfırlanırsa veya desen tekrar ederse durur."""
    seen: dict[bytes, int] = {}
    try:
        while generations <= 0 or game.generation <= generations:
            renderer.render(game)
            state = game.grid.snapshot()
            if game.population() == 0:
                print("Tüm hücreler öldü.")
                break
            if state in seen:
                period = game.generation - seen[state]
                kind = "durağan" if period == 1 else f"periyot {period} osilatör"
                print(f"Desen tekrar ediyor ({kind}), {seen[state]}. nesilden beri.")
                break
            seen[state] = game.generation
            game.step()
            time.sleep(delay)
    except KeyboardInterrupt:
        print("\nDurduruldu.")


def main() -> None:
    parser = argparse.ArgumentParser(description="Conway's Game of Life")
    parser.add_argument("--width", type=int, default=40)
    parser.add_argument("--height", type=int, default=20)
    parser.add_argument("--pattern", choices=PatternLibrary.names(), help="Hazır desen (verilmezse rastgele)")
    parser.add_argument("--rule", choices=sorted(RULES), default="conway")
    parser.add_argument("--density", type=int, default=30, help="Rastgele başlangıçta canlı yüzdesi")
    parser.add_argument("--seed", type=int, default=42, help="Rastgele tohum")
    parser.add_argument("--generations", type=int, default=200, help="0 = sınırsız")
    parser.add_argument("--delay", type=float, default=0.1, help="Nesiller arası bekleme (sn)")
    parser.add_argument("--wrap", action="store_true",
                        help="Kenarları birbirine bağla (varsayılan: tahta dışı ölü)")
    parser.add_argument("--list", action="store_true", help="Desenleri listele ve çık")
    args = parser.parse_args()

    # Windows konsolu (cp1254) "█" karakterini basamaz; çıktıyı UTF-8'e çevir
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")

    if args.list:
        print("Hazır desenler:", ", ".join(PatternLibrary.names()))
        return

    grid = Grid(args.width, args.height, wrap=args.wrap)
    if args.pattern:
        PatternLibrary.place(grid, args.pattern)
    else:
        grid.fill_random(LcgRandom(args.seed), args.density)
    animate(GameOfLife(grid, RULES[args.rule]()), ConsoleRenderer(), args.generations, args.delay)


if __name__ == "__main__":
    main()
