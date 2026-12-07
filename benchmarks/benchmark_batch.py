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
REPEATS = 101


def measure(size):
    games = {
        threads: pong_module.Game(concurrent_sims=size, num_threads=threads, seed=20261206)
        for threads in THREADS
    }
    actions = np.zeros((size, 2), dtype=np.int8)
    for game in games.values():
        for _ in range(10):
            game.step(actions, 1 / 60)

    samples = {threads: [] for threads in THREADS}
    for repeat in range(REPEATS):
        # Rotate the order so each thread count runs throughout the measurement.
        first = repeat % len(THREADS)
        for threads in THREADS[first:] + THREADS[:first]:
            started = time.perf_counter_ns()
            games[threads].step(actions, 1 / 60)
            samples[threads].append((time.perf_counter_ns() - started) / 1_000_000)
    return samples


rows = []
raw_rows = []
for size in SIZES:
    for threads, samples in measure(size).items():
        raw_rows.extend((size, threads, repeat, elapsed) for repeat, elapsed in enumerate(samples))
        median_ms = statistics.median(samples)
        p95_ms = float(np.percentile(samples, 95))
        rows.append((size, threads, median_ms, p95_ms, size * 1000 / median_ms))
with (ROOT / "batch_timings.csv").open("w", newline="") as stream:
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(("batch_size", "threads", "median_ms", "p95_ms", "games_per_second"))
    writer.writerows(rows)
with (ROOT / "batch_timing_samples.csv").open("w", newline="") as stream:
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(("batch_size", "threads", "repeat", "elapsed_ms"))
    writer.writerows(raw_rows)

fig, axes = plt.subplots(1, 2, figsize=(13, 5))
for threads in THREADS:
    subset = [row for row in rows if row[1] == threads]
    x = [row[0] for row in subset]
    label = "1 thread" if threads == 1 else f"{threads} threads"
    axes[0].plot(x, [row[2] for row in subset], marker="o", label=label)
    axes[0].fill_between(x, [row[2] for row in subset], [row[3] for row in subset], alpha=.12)
    axes[1].plot(x, [row[4] for row in subset], marker="o", label=label)
for axis in axes:
    axis.set_xscale("log", base=2)
    axis.grid(True, which="both", alpha=.25)
    axis.set_xlabel("Concurrent games")
axes[0].set_yscale("log")
axes[0].set_ylabel("Milliseconds per batch step, median (shade to p95)")
axes[1].set_ylabel("Game steps per second")
slower_x, slower_y = [], []
plateau_x, plateau_y = [], []
peak_drop_x, peak_drop_y = [], []
previous_peak = None
for size in SIZES:
    points = [row for row in rows if row[0] == size]
    for previous, current in zip(points, points[1:]):
        if current[4] < previous[4]:
            slower_x.append(size)
            slower_y.append(current[4])
        elif current[4] <= previous[4] * 1.05:
            plateau_x.append(size)
            plateau_y.append(current[4])
    peak = max(row[4] for row in points)
    if previous_peak is not None and peak < previous_peak:
        peak_drop_x.append(size)
        peak_drop_y.append(peak)
    previous_peak = peak
    fastest = min(row[2] for row in points)
    chosen = min(row[1] for row in points if row[2] <= fastest * 1.05)
    print(f"{size:4d} games: {chosen:2d} threads within 5% of the fastest median")

axes[1].scatter(slower_x, slower_y, marker="v", color="black", s=26, zorder=5,
                label="More threads, lower throughput")
axes[1].scatter(plateau_x, plateau_y, marker="D", facecolors="none", edgecolors="black", s=40, zorder=5,
                label="More threads, 0–5% gain")
axes[1].scatter(peak_drop_x, peak_drop_y, marker="x", color="red", s=36, zorder=6,
                label="Peak drops from prior batch size")
axes[1].legend(loc="upper left", fontsize=8)
fig.tight_layout()
fig.savefig(ROOT / "batch_performance.png", dpi=160)
print(ROOT / "batch_performance.png")
