#!/usr/bin/env python3
"""Plot one metric from a sweep CSV against one parameter.

usage: plot_sweep.py results/matmul_l2.csv --x l2.size_bytes --y l2_misses \
           --out results/matmul_l2_misses.png

If other parameters vary too, y is averaged over them for each x value.
"""
import argparse
import csv
from collections import defaultdict


def parse_label(label: str) -> dict:
    # "l2.size_bytes=8192,dram.latency=100" -> {"l2.size_bytes": "8192", "dram.latency": "100"}
    out = {}
    for part in label.split(","):
        key, value = part.split("=", 1)
        out[key] = value
    return out


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("csv")
    ap.add_argument("--x", required=True, help="parameter name inside the label column")
    ap.add_argument("--y", required=True, help="metric column")
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    with open(args.csv, newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        ap.error("sweep CSV has no data rows")
    if args.y not in rows[0]:
        ap.error(f"no column {args.y!r}; columns are {', '.join(rows[0])}")

    # collect every y value seen at each x value
    groups = defaultdict(list)
    for row in rows:
        params = parse_label(row["label"])
        if args.x not in params:
            ap.error(f"no parameter {args.x!r} in label {row['label']!r}")
        groups[float(params[args.x])].append(float(row[args.y]))

    # one point per x: the mean over the other parameters
    xs = sorted(groups)
    ys = [sum(groups[x]) / len(groups[x]) for x in xs]

    import matplotlib.pyplot as plt

    fig, ax = plt.subplots()
    ax.plot(xs, ys, "o-")
    # cache sizes double each step, so a log-2 axis spaces them evenly
    if all(x > 0 for x in xs):
        ax.set_xscale("log", base=2)
    ax.set_xticks(xs)
    ax.set_xticklabels([f"{x:g}" for x in xs])
    averaged = max(len(v) for v in groups.values()) > 1
    ax.set(xlabel=args.x, ylabel=args.y + (" (mean)" if averaged else ""),
           title=f"{args.y} vs {args.x}")
    ax.grid(True)
    fig.tight_layout()
    fig.savefig(args.out)
    plt.close(fig)


if __name__ == "__main__":
    main()
