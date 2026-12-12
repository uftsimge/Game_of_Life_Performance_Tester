"""Game of Life birim testleri.  Çalıştırma: python -m unittest test_game_of_life -v"""

import unittest

from game_of_life import (ConwayRule, GameOfLife, Grid, HighLifeRule, LcgRandom,
                          NumpyGameOfLife, PatternLibrary)


def make(width, height, cells=(), wrap=False, pattern=None, at=(None, None)):
    g = Grid(width, height, wrap=wrap)
    for r, c in cells:
        g.set(r, c)
    if pattern:
        PatternLibrary.place(g, pattern, *at)
    return GameOfLife(g)


def alive_cells(game):
    g = game.grid
    return {(r, c) for r in range(g.height) for c in range(g.width) if g.get(r, c)}


def period_of(game, max_gen=100):
    seen = {game.grid.snapshot(): 0}
    for i in range(1, max_gen + 1):
        game.step()
        s = game.grid.snapshot()
        if s in seen:
            return i - seen[s]
    return None


def reference_step(grid, rule):
    """Kuralların en yalın hâli: hızlı step() bununla karşılaştırılır."""
    new = Grid(grid.width, grid.height, grid.wrap)
    for r in range(grid.height):
        for c in range(grid.width):
            new.set(r, c, rule.next_state(grid.get(r, c), grid.count_neighbors(r, c)))
    return new


class TestRules(unittest.TestCase):
    def test_underpopulation(self):
        g = make(5, 5, [(2, 2), (2, 3)])
        g.step()
        self.assertEqual(g.population(), 0)

    def test_survival_and_birth(self):
        g = make(5, 5, [(1, 1), (1, 2), (2, 1)])
        g.step()
        self.assertEqual(alive_cells(g), {(1, 1), (1, 2), (2, 1), (2, 2)})

    def test_overpopulation(self):
        g = make(5, 5, [(2, 2), (1, 1), (1, 3), (3, 1), (3, 3)])
        g.step()
        self.assertFalse(g.grid.get(2, 2))

    def test_neighbors_wrap_vs_no_wrap(self):
        cells = [(0, 4), (4, 0), (4, 4)]
        self.assertEqual(make(5, 5, cells, wrap=True).grid.count_neighbors(0, 0), 3)
        self.assertEqual(make(5, 5, cells, wrap=False).grid.count_neighbors(0, 0), 0)

    def test_transition_tables(self):
        t = ConwayRule().transition_table()
        self.assertEqual([n for n in range(9) if t[n]], [3])          # doğum
        self.assertEqual([n for n in range(9) if t[9 + n]], [2, 3])   # hayatta kalma
        t = HighLifeRule().transition_table()
        self.assertEqual([n for n in range(9) if t[n]], [3, 6])


class TestImplementations(unittest.TestCase):
    """Hızlı step(), referans uygulama ve NumPy sürümü aynı sonucu vermeli."""

    def random_grid(self, w, h, wrap, seed):
        g = Grid(w, h, wrap)
        g.fill_random(LcgRandom(seed), 35)
        return g

    def test_fast_step_matches_reference(self):
        for wrap in (True, False):
            for rule in (ConwayRule(), HighLifeRule()):
                grid = self.random_grid(17, 11, wrap, seed=3)
                game = GameOfLife(grid, rule)
                for _ in range(10):
                    expected = reference_step(game.grid, rule)
                    game.step()
                    self.assertEqual(game.grid, expected, f"wrap={wrap} {rule}")

    def test_numpy_matches_pure(self):
        for wrap in (True, False):
            a = GameOfLife(self.random_grid(40, 25, wrap, seed=9))
            b = NumpyGameOfLife(self.random_grid(40, 25, wrap, seed=9))
            for _ in range(30):
                a.step()
                b.step()
                self.assertEqual(a.grid, b.grid, f"wrap={wrap}")

    def test_lcg_sequence(self):
        # C++ sürümü bu ilk değerleri üretmeli (KARSILASTIRMA_SPEC.md)
        rng = LcgRandom(42)
        self.assertEqual([rng.next() for _ in range(5)], [19081, 17033, 15269, 25461, 13856])


class TestPatterns(unittest.TestCase):
    def test_still_lifes(self):
        for name in ("block", "beehive"):
            self.assertEqual(period_of(make(10, 10, pattern=name)), 1, name)

    def test_oscillators(self):
        for name, period, size in (("blinker", 2, 7), ("toad", 2, 8), ("beacon", 2, 8), ("pulsar", 3, 17)):
            self.assertEqual(period_of(make(size, size, pattern=name)), period, name)

    def test_glider_moves_diagonally(self):
        g = make(10, 10, pattern="glider", at=(0, 0))
        before = alive_cells(g)
        g.run(4)
        self.assertEqual(alive_cells(g), {(r + 1, c + 1) for r, c in before})

    def test_gosper_gun_emits_gliders(self):
        g = make(60, 40, wrap=False, pattern="gosper", at=(1, 1))
        start = g.population()
        g.run(120)
        self.assertGreater(g.population(), start)

    def test_pattern_too_big(self):
        with self.assertRaises(ValueError):
            PatternLibrary.place(Grid(5, 5), "gosper")


if __name__ == "__main__":
    unittest.main()
