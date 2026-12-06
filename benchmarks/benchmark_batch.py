"""Measure Python-to-C++ Pong batch stepping and plot the results."""
import csv
import statistics
import time
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import pong_module

ROOT = Path(__file__).resolve().parent
SIZES = [2**power for power in range(13)]
THREADS = [1, 2, 4, 6, 8, 12]
REPEATS = 31


def measure(size, threads):
    game = pong_module.Game(concurrent_sims=size, num_threads=threads, seed=20261206)
    actions = np.zeros((size, 2), dtype=np.int8)
    for _ in range(5):
        game.step(actions, 1 / 60)
    samples = []
    for _ in range(REPEATS):
        started = time.perf_counter_ns()
        game.step(actions, 1 / 60)
        samples.append((time.perf_counter_ns() - started) / 1_000_000)
    return samples


rows = []
raw_rows = []
for size in SIZES:
    for threads in THREADS:
        samples = measure(size, threads)
        raw_rows.extend((size, threads, repeat, elapsed) for repeat, elapsed in enumerate(samples))
        median_ms = statistics.median(samples)
        p95_ms = float(np.percentile(samples, 95))
        rows.append((size, threads, median_ms, p95_ms, size * 1000 / median_ms))
with (ROOT / "batch_timings.csv").open("w", newline="") as stream:
    writer = csv.writer(stream)
    writer.writerow(("batch_size", "threads", "median_ms", "p95_ms", "games_per_second"))
    writer.writerows(rows)
with (ROOT / "batch_timing_samples.csv").open("w", newline="") as stream:
    writer = csv.writer(stream)
    writer.writerow(("batch_size", "threads", "repeat", "elapsed_ms"))
    writer.writerows(raw_rows)

fig, axes = plt.subplots(1, 2, figsize=(13, 5))
for threads in THREADS:
    subset = [row for row in rows if row[1] == threads]
    x = [row[0] for row in subset]
    axes[0].plot(x, [row[2] for row in subset], marker="o", label=f"{threads} threads")
    axes[0].fill_between(x, [row[2] for row in subset], [row[3] for row in subset], alpha=.12)
    axes[1].plot(x, [row[4] for row in subset], marker="o", label=f"{threads} threads")
for axis in axes:
    axis.set_xscale("log", base=2)
    axis.grid(True, which="both", alpha=.25)
    axis.set_xlabel("Concurrent games")
axes[0].set_ylabel("Milliseconds per step, median (shade to p95)")
axes[1].set_ylabel("Game steps per second")
for size in SIZES:
    points = [row for row in rows if row[0] == size]
    for previous, current in zip(points, points[1:]):
        if current[4] < previous[4]:
            axes[1].scatter(size, current[4], marker="v", color="black", s=24, zorder=5)
    best = max(row[4] for row in points)
    previous_size_best = max((row[4] for row in rows if row[0] == size // 2), default=None)
    if previous_size_best is not None and best < previous_size_best:
        axes[1].scatter(size, best, marker="x", color="red", s=32, zorder=6)
axes[1].legend()
fig.tight_layout()
fig.savefig(ROOT / "batch_performance.png", dpi=160)
print(ROOT / "batch_performance.png")
