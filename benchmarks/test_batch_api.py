import unittest

import numpy as np
import pong_module


class BatchApiTests(unittest.TestCase):
    def test_seeded_starting_states_are_distinct_and_repeatable(self):
        actions = np.zeros((64, 2), dtype=np.int8)
        first = pong_module.Game(concurrent_sims=64, seed=42, num_threads=1).step(actions, 0)[0]
        second = pong_module.Game(concurrent_sims=64, seed=42, num_threads=6).step(actions, 0)[0]
        self.assertEqual(first.shape, (64, 13))
        self.assertEqual(np.unique(first, axis=0).shape[0], 64)
        np.testing.assert_array_equal(first, second)

    def test_bad_actions_do_not_step(self):
        game = pong_module.Game(concurrent_sims=2, seed=5)
        before = game.step(np.zeros((2, 2), dtype=np.int8), 0)[0].copy()
        with self.assertRaises(ValueError):
            game.step(np.zeros((1, 2), dtype=np.int8), .1)
        with self.assertRaises(TypeError):
            game.step(np.zeros((2, 2), dtype=np.float32), .1)
        with self.assertRaises(ValueError):
            game.step(np.zeros((2, 4), dtype=np.int8)[:, ::2], .1)
        after = game.step(np.zeros((2, 2), dtype=np.int8), 0)[0]
        np.testing.assert_array_equal(before, after)

    def test_identical_actions_keep_seeded_trajectories_distinct(self):
        actions = np.zeros((32, 2), dtype=np.int64)
        serial = pong_module.Game(concurrent_sims=32, seed=712, num_threads=1)
        parallel = pong_module.Game(concurrent_sims=32, seed=712, num_threads=6)
        for _ in range(120):
            a = serial.step(actions, 1 / 60)
            b = parallel.step(actions, 1 / 60)
            np.testing.assert_array_equal(a[0], b[0])
            self.assertEqual(np.unique(a[0], axis=0).shape[0], 32)

    def test_single_game_scalar_api(self):
        game = pong_module.Game(seed=42)
        state = game.step(pong_module.Move.NONE, pong_module.Move.NONE, 0)
        self.assertTrue(hasattr(state, "ball_x"))

    def test_finished_rows_return_terminal_and_fresh_serve_together(self):
        game = pong_module.Game(concurrent_sims=4, seed=7, ball_vel=10000)
        states, indices, terminal = game.step(np.zeros((4, 2), dtype=np.int8), 1)
        self.assertIsNotNone(indices)
        self.assertEqual(len(indices), terminal.shape[0])
        self.assertEqual(states.shape, (4, 13))
        self.assertTrue(np.all(terminal[:, 12] == 1))
        self.assertTrue(np.all(states[:, 12] == 0))


if __name__ == "__main__":
    unittest.main()
