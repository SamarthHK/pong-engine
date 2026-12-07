from concurrent.futures import ThreadPoolExecutor
import unittest

import numpy as np
import pong_module
import math


class BatchApiTests(unittest.TestCase):
    def test_explicit_single_sim_uses_array_api(self):
        game = pong_module.Game(concurrent_sims=1, seed=11)
        states, indices, terminal = game.step(np.zeros((1, 2), dtype=np.int8), 0)
        self.assertEqual(game.concurrent_sims, 1)
        self.assertEqual(states.shape, (1, 13))
        self.assertIsNone(indices)
        self.assertEqual(terminal.shape, (0, 13))

    def test_none_threads_selects_automatic_worker_count(self):
        automatic = pong_module.Game(concurrent_sims=2, seed=17, num_threads=None)
        default = pong_module.Game(concurrent_sims=2, seed=17)
        actions = np.zeros((2, 2), dtype=np.int8)
        np.testing.assert_array_equal(automatic.step(actions, 0)[0], default.step(actions, 0)[0])

    def test_constructor_and_step_arguments(self):
        physics = (10, 10, 100, 640, 480, 80, 2000, 500, 1.05, 170)
        game = pong_module.Game(*physics, seed=None, concurrent_sims=1, num_threads=None)
        actions = np.zeros((1, 2), dtype=np.int8)
        self.assertEqual(game.step(actions=actions, delta_time=0)[0].shape, (1, 13))
        result = game.step(pong_module.Move.NONE, pong_module.Move.NONE, delta_time=0)
        self.assertIsInstance(result, pong_module.StepResult)
        with self.assertRaises(TypeError):
            pong_module.Game(*physics, 7)
        for count in (-1, 0, 2**20 + 1):
            with self.subTest(count=count), self.assertRaises(ValueError):
                pong_module.Game(concurrent_sims=count)

    def test_seeded_starting_states_are_distinct_and_repeatable(self):
        actions = np.zeros((64, 2), dtype=np.int8)
        first = pong_module.Game(concurrent_sims=64, seed=42, num_threads=1).step(actions, 0)[0]
        second = pong_module.Game(concurrent_sims=64, seed=42, num_threads=6).step(actions, 0)[0]
        self.assertEqual(first.shape, (64, 13))
        self.assertEqual(np.unique(first, axis=0).shape[0], 64)
        angles = np.unique(np.round(np.arctan2(first[:, 3], np.abs(first[:, 2])), 7))
        self.assertEqual(angles.size, 64)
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

    def test_rejects_out_of_range_int64_without_advancing(self):
        game = pong_module.Game(concurrent_sims=2, seed=91)
        untouched = pong_module.Game(concurrent_sims=2, seed=91)
        bad_actions = np.array([[0, 0], [0, 2**32]], dtype=np.int64)
        with self.assertRaises(ValueError):
            game.step(bad_actions, 1 / 60)
        zeros = np.zeros((2, 2), dtype=np.int8)
        np.testing.assert_array_equal(game.step(zeros, 1 / 60)[0], untouched.step(zeros, 1 / 60)[0])

    def test_invalid_timesteps_leave_batch_state_unchanged(self):
        game = pong_module.Game(concurrent_sims=3, seed=123)
        untouched = pong_module.Game(concurrent_sims=3, seed=123)
        actions = np.zeros((3, 2), dtype=np.int8)
        for timestep in (-1.0, -1e-50, float("nan"), float("inf"), -float("inf"), 1e40):
            with self.subTest(timestep=timestep), self.assertRaises(ValueError):
                game.step(actions, timestep)
        np.testing.assert_array_equal(game.step(actions, 1 / 60)[0], untouched.step(actions, 1 / 60)[0])

    def test_scalar_invalid_timestep_leaves_state_unchanged(self):
        game = pong_module.Game(seed=123)
        untouched = pong_module.Game(seed=123)
        moves = (pong_module.Move.UP, pong_module.Move.DOWN)
        with self.assertRaises(ValueError):
            game.step(*moves, -1e-50)
        stepped = game.step(*moves, 1 / 60)
        expected = untouched.step(*moves, 1 / 60)
        self.assertEqual(
            tuple(getattr(stepped, col) for col in pong_module.STATE_COLUMNS),
            tuple(getattr(expected, col) for col in pong_module.STATE_COLUMNS),
        )

    def test_legacy_batch_validates_integer_moves_before_conversion(self):
        game = pong_module.Batch(2, seed=45)
        untouched = pong_module.Batch(2, seed=45)
        for invalid in (
            np.array([[0, 0], [0, 0.75]]),
            np.array([[0, 0], [0, 2**32]], dtype=np.int64),
            np.array([[0, 0], [0, 2**64 - 1]], dtype=np.uint64),
        ):
            with self.subTest(dtype=invalid.dtype), self.assertRaises((TypeError, ValueError)):
                game.step(invalid, 0.1)
        actions = [[-1, 0], [1, 0]]
        with self.assertRaises(ValueError):
            game.step(actions, -1e-50)
        actual = game.step(actions=actions, delta_time=1 / 60)
        expected = untouched.step(np.array(actions, dtype=np.int32), 1 / 60)
        np.testing.assert_array_equal(actual, expected)
        self.assertEqual(actual.dtype, np.float32)
        self.assertTrue(actual.flags.owndata)

    def test_returned_states_are_owned_and_stable(self):
        game = pong_module.Game(concurrent_sims=4, seed=321)
        actions = np.zeros((4, 2), dtype=np.int8)
        first = game.step(actions, 1 / 60)[0]
        snapshot = first.copy()
        second = game.step(actions, 1 / 60)[0]
        self.assertTrue(first.flags.owndata)
        self.assertTrue(second.flags.owndata)
        np.testing.assert_array_equal(first, snapshot)

    def test_batch_requires_positive_normal_launch_speed(self):
        for speed in (0.0, -1.0, float("nan"), float("inf"), 1e-40):
            with self.subTest(speed=speed), self.assertRaises(ValueError):
                pong_module.Game(concurrent_sims=2, ball_vel=speed)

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
        self.assertEqual(indices.dtype, np.intp)
        self.assertTrue(indices.flags.owndata)
        self.assertTrue(terminal.flags.owndata)
        self.assertTrue(np.all(np.diff(indices) > 0))
        self.assertEqual(len(indices), terminal.shape[0])
        self.assertEqual(states.shape, (4, 13))
        self.assertTrue(np.all(terminal[:, 12] == 1))
        self.assertTrue(np.all(states[:, 12] == 0))

    def test_top_wall_bounce_changes_angle_by_at_most_ten_degrees(self):
        for seed in range(1, 100):
            game = pong_module.Game(ball_radius=1, player_width=2, player_height=1,
                field_width=10000, field_height=80, player_offset=10,
                player_accel=0, player_top_speed=1, ball_accel=1.05,
                ball_vel=10, seed=seed)
            initial = game.step(pong_module.Move.NONE, pong_module.Move.NONE, 0)
            if initial.ball_y_vel < 0:
                break
        else:
            self.fail("could not find a seeded upward serve")
        time_to_wall = (initial.ball_y - 1) / -initial.ball_y_vel
        bounced = game.step(pong_module.Move.NONE, pong_module.Move.NONE, time_to_wall + 0.001)
        self.assertGreater(bounced.ball_y_vel, 0)
        expected = math.atan2(-initial.ball_y_vel, initial.ball_x_vel)
        actual = math.atan2(bounced.ball_y_vel, bounced.ball_x_vel)
        difference = abs((actual - expected + math.pi) % (2 * math.pi) - math.pi)
        self.assertLessEqual(difference, math.radians(10) + 0.002)

    def test_paddle_bounce_changes_angle_by_at_most_ten_degrees(self):
        for seed in range(1, 100):
            game = pong_module.Game(ball_radius=1, player_width=10, player_height=10000,
                field_width=200, field_height=10000, player_offset=30,
                player_accel=0, player_top_speed=1, ball_accel=1,
                ball_vel=10, seed=seed)
            initial = game.step(pong_module.Move.NONE, pong_module.Move.NONE, 0)
            if initial.ball_x_vel < 0:
                break
        else:
            self.fail("could not find a leftward serve")
        time_to_paddle = (initial.ball_x - 30 - 10 - 1) / -initial.ball_x_vel
        bounced = game.step(pong_module.Move.NONE, pong_module.Move.NONE, time_to_paddle + 0.001)
        self.assertGreater(bounced.ball_x_vel, 0)
        expected = math.atan2(initial.ball_y_vel, -initial.ball_x_vel)
        actual = math.atan2(bounced.ball_y_vel, bounced.ball_x_vel)
        difference = abs((actual - expected + math.pi) % (2 * math.pi) - math.pi)
        self.assertLessEqual(difference, math.radians(10) + 0.002)


@unittest.skipUnless(hasattr(pong_module.Game, "_arm_step_pause"), "requires the native step test latch")
class OverlappingStepTests(unittest.TestCase):
    def assert_same_step_result(self, actual, expected):
        if isinstance(expected, pong_module.StepResult):
            for column in pong_module.STATE_COLUMNS:
                self.assertEqual(getattr(actual, column), getattr(expected, column))
        elif isinstance(expected, tuple):
            for actual_part, expected_part in zip(actual, expected, strict=True):
                if expected_part is None:
                    self.assertIsNone(actual_part)
                else:
                    np.testing.assert_array_equal(actual_part, expected_part)
        else:
            np.testing.assert_array_equal(actual, expected)

    def check_overlap(self, make_game, first_args, overlapping_args):
        game = make_game()
        reference = make_game()
        independent = make_game()
        game._arm_step_pause()
        with ThreadPoolExecutor(max_workers=2) as threads:
            accepted = threads.submit(game.step, *first_args, 1 / 60)
            try:
                self.assertTrue(game._wait_for_step_pause())
                with self.assertRaisesRegex(RuntimeError, "overlapping step"):
                    game.step(*overlapping_args, 1 / 60)
                concurrent = threads.submit(independent.step, *first_args, 1 / 60)
                independent_result = concurrent.result(timeout=5)
            finally:
                game._resume_step()
            actual = accepted.result(timeout=5)

        expected = reference.step(*first_args, 1 / 60)
        self.assert_same_step_result(actual, expected)
        self.assert_same_step_result(independent_result, expected)
        with self.assertRaises(ValueError):
            game.step(*first_args, -1)
        self.assert_same_step_result(game.step(*first_args, 1 / 60), reference.step(*first_args, 1 / 60))

    def test_game_step_overloads_share_the_guard(self):
        array_args = (np.zeros((1, 2), dtype=np.int8),)
        scalar_args = (pong_module.Move.UP, pong_module.Move.DOWN)

        def make_game():
            return pong_module.Game(seed=42)

        for first, overlapping in ((array_args, array_args), (array_args, scalar_args),
                                   (scalar_args, array_args)):
            with self.subTest(first_arity=len(first), overlapping_arity=len(overlapping)):
                self.check_overlap(make_game, first, overlapping)

    def test_legacy_batch_step_rejects_overlap(self):
        actions = (np.zeros((2, 2), dtype=np.int32),)
        self.check_overlap(lambda: pong_module.Batch(2, seed=42), actions, actions)


if __name__ == "__main__":
    unittest.main()
