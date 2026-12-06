"""Run a short batch of seeded Pong games."""
import numpy as np
import pong_module


game = pong_module.Game(concurrent_sims=4, seed=7, num_threads=None)
actions = np.zeros((4, 2), dtype=np.int8)
states, terminal_indices, terminal_states = game.step(actions, 1 / 60)

print("columns:", pong_module.STATE_COLUMNS)
print("states:", states.shape)
print("finished rows:", terminal_indices)
print("terminal states:", terminal_states.shape)
