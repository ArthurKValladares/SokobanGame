"""Exact raw-sample timing statistics shared by offline performance tools."""
from __future__ import annotations

import math
import statistics
from typing import Sequence


STATISTICS = ("mean", "p50", "p95", "p99", "max", "tail5_mean", "tail1_mean")
TAIL_DIVISORS = {"tail5_mean": 20, "tail1_mean": 100}


def tail_count(samples: int, divisor: int) -> int:
    """ceil(N / divisor), using integer arithmetic at exact boundaries."""
    return (samples + divisor - 1) // divisor


def _mean(values: Sequence[float]) -> float:
    try:
        return statistics.fmean(values)
    except OverflowError:
        # Nonnegative durations can have a finite mean even when their sum
        # overflows; do not emit Infinity into an otherwise valid report.
        scale = max(values)
        return math.fsum(value / scale for value in values) / len(values) * scale


def metric_statistics(values: Sequence[float], budget: float | None = None) -> dict:
    """Higher durations are slower; tail means use exactly the largest top K.

    Callers supply valid measured values, with unavailable samples excluded.
    No percentile threshold is used to select tails, so ties cannot silently
    expand a nominal five-percent tail into most of the recording.
    """
    if any(isinstance(value, bool) or not isinstance(value, (int, float))
           or not math.isfinite(value) or value < 0 for value in values):
        raise ValueError("Statistics require finite, nonnegative numeric samples.")
    ordered = sorted(values)
    count = len(ordered)
    if not count:
        return {}
    middle = count // 2
    median = ordered[middle] if count % 2 else ordered[middle - 1] / 2 + ordered[middle] / 2
    result = {
        "mean": _mean(ordered), "p50": median,
        "p95": ordered[(95 * count + 99) // 100 - 1],
        "p99": ordered[(99 * count + 99) // 100 - 1],
        "max": ordered[-1], "min": ordered[0], "samples": count,
    }
    for name, divisor in TAIL_DIVISORS.items():
        selected = tail_count(count, divisor)
        result[name] = _mean(ordered[-selected:])
        result[name.replace("mean", "samples")] = selected
    if budget is not None:
        result["over_budget_count"] = sum(value > budget for value in ordered)
        result["over_budget_fraction"] = result["over_budget_count"] / count
    return result
