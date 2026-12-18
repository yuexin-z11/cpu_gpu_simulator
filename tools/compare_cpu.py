#!/usr/bin/env python3
# compare_cpu: runs every example program on the simple CPU and on the pipelined CPU with
# each branch predictor, and writes one CSV row per (program, CPU)
"""usage: compare_cpu.py --socsim build/socsim --out results/cpu_pipeline.csv"""

import argparse
import csv
import json
import subprocess
import tempfile
from pathlib import Path

PROGRAMS = ["vecadd", "vecadd_strided", "branchy", "branchy_aligned", "matmul",
            "pipeline", "pipeline_sync"]
# (label, cpu settings layered over configs/default.json)
CPUS = [
    ("simple", {"model": "simple"}),
    ("pipelined_none", {"model": "pipelined", "predictor": "none"}),
    ("pipelined_not_taken", {"model": "pipelined", "predictor": "not_taken"}),
    ("pipelined_two_bit", {"model": "pipelined", "predictor": "two_bit"}),
]
COLUMNS = ["total_cycles", "cpu_instructions", "cpu_cpi", "cpu_branch_accuracy", "gpu_cycles"]


def run_one(socsim, program, cpu, work):
    # one-point sweep: the default chip with `cpu` merged into its cpu section
    base = json.loads(Path("configs/default.json").read_text())
    base["cpu"].update(cpu)
    sweep = work / "sweep.json"
    out = work / "out.csv"
    sweep.write_text(json.dumps({"program": f"programs/bin/{program}.elf", "base": base}))
    subprocess.run([socsim, "sweep", "--sweep", str(sweep), "--threads", "1", "--out", str(out)],
                   check=True)
    with open(out, newline="") as f:
        row = next(csv.DictReader(f))
    if row["passed"] != "1":
        raise SystemExit(f"{program} failed on {cpu}")
    return row


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--socsim", default="build/socsim")
    ap.add_argument("--out", default="results/cpu_pipeline.csv")
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmp, open(args.out, "w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["program", "cpu"] + COLUMNS)
        for program in PROGRAMS:
            for label, cpu in CPUS:
                row = run_one(args.socsim, program, cpu, Path(tmp))
                writer.writerow([program, label] + [row[c] for c in COLUMNS])
    print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
