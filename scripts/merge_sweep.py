#!/usr/bin/env python3
"""Merge the per-family sweep JSONs of a SLURM job array into one sweep JSON.

    python3 scripts/merge_sweep.py [--expect-families=A,B,...] [--cpu-model-from-logs DIR] PART.json [PART.json ...] > sweep.json

Each part is one ltlf-ek-bench invocation over a subset of the families, or of the grid
(sweep.sbatch runs one family at one n per part; the merged n_min and n_max span the parts). The
row lists (timings, structural, ltlfsynt, and any other top-level list) are
concatenated (a (family, n) timed in two parts is refused: they were two runs); the provenance of the first part stands, with the family list
unioned, stopped_early OR-ed, verdict_mismatch_count summed, failed_mem_count, failed_fail_count and the
verdict-provenance counts (declared_verdict_mismatch_count, cross_method_disagreement_count,
repetition_disagreement_count) summed when every part has them (omitted otherwise: unknown, not 0) and
sweep_wall_seconds the sum of the parts. Parts may come from different hostnames of one CPU model: the merged
provenance lists every hostname under "machines" (each task times EK and
ltlfsynt itself, so a cell's speedup never crosses nodes). Parts that disagree
on cpu_model, build type, Spot version, commit, repeat,
timeout, budget, subjects or resolved Spot path were not one sweep, so
the merge refuses them. With --expect-families, a merged family set that is not
exactly the expected one is refused too.

A part written before the bench recorded cpu_model has none. With
--cpu-model-from-logs DIR, such a part (file part-<a>.json) takes the "Model name"
of the lscpu output in the log of task <a>, DIR/*_<a>.log (sweep.sbatch's
ek-sweep-<A>_<a>.log); a part with no field and no such log is still refused.
"""
import glob
import json
import os
import re
import sys

SAME = ("cpu_model", "cmake_build_type", "spot_version", "repo_commit", "repeat", "timeout_seconds",
        "subjects", "budget_seconds", "spot_resolved_path")
# Provenance counts of cells that ran out of memory / crashed; absent when a part does not record them.
FAILED_COUNTS = ("failed_mem_count", "failed_fail_count")
# Provenance counts of the subjects' own verdicts disagreeing; absent in a part from before the bench recorded them.
VERDICT_COUNTS = ("declared_verdict_mismatch_count", "cross_method_disagreement_count",
                  "repetition_disagreement_count")


def cpu_model_from_log(log_dir, part_path):
    """The lscpu "Model name" in the SLURM log of the task that wrote part_path, or None."""
    task = re.fullmatch(r"part-(\d+)\.json", os.path.basename(part_path))
    if not task:
        return None
    for log in sorted(glob.glob(os.path.join(glob.escape(log_dir), f"*_{task.group(1)}.log"))):
        with open(log, errors="replace") as f:
            for line in f:
                m = re.match(r"\s*Model name:\s*(.+?)\s*$", line)
                if m:
                    return m.group(1)
    return None


def merge(parts, expect_families=None):
    if not parts:
        raise ValueError("merge_sweep: no parts")
    for i, part in enumerate(parts):
        model = part["provenance"].get("cpu_model")
        if model in (None, "", "unknown"):
            raise ValueError(f"merge_sweep: part {i} has no usable cpu_model ({model!r}); "
                             f"its hardware is unknown, so it cannot be told to match the others")
    prov = dict(parts[0]["provenance"])
    # Per-(family, N) parts each cover one n: the merged grid spans them all.
    prov["n_min"] = min(p["provenance"]["n_min"] for p in parts)
    prov["n_max"] = max(p["provenance"]["n_max"] for p in parts)
    for i, part in enumerate(parts[1:], 1):
        for key in SAME:
            if part["provenance"].get(key) != prov.get(key):
                raise ValueError(f"merge_sweep: part {i} differs on {key}: "
                                 f"{part['provenance'].get(key)!r} vs {prov.get(key)!r}")
    cells = {}
    for i, part in enumerate(parts):
        for key in {(r["family"], r["n"]) for r in part.get("timings", []) if "n" in r}:
            if cells.setdefault(key, i) != i:
                raise ValueError(f"merge_sweep: parts {cells[key]} and {i} both ran family {key[0]!r} at n={key[1]}")
    seen = [f for p in parts for f in p["provenance"].get("families", [])]
    machines = [p["provenance"].get("machine") for p in parts]
    prov.pop("machine", None)
    prov["machines"] = list(dict.fromkeys(m for m in machines if m is not None))
    prov["families"] = list(dict.fromkeys(seen))
    if expect_families is not None and set(prov["families"]) != set(expect_families):
        raise ValueError(f"merge_sweep: families {sorted(prov['families'])} are not the "
                         f"expected {sorted(expect_families)}")
    prov["stopped_early"] = any(p["provenance"]["stopped_early"] for p in parts)
    prov["verdict_mismatch_count"] = sum(p["provenance"]["verdict_mismatch_count"] for p in parts)
    for key in FAILED_COUNTS + VERDICT_COUNTS:
        # A part from before the counts existed has none: the total is then unknown, not a smaller sum.
        if all(key in p["provenance"] for p in parts):
            prov[key] = sum(p["provenance"][key] for p in parts)
        else:
            prov.pop(key, None)
    prov["sweep_wall_seconds"] = sum(p["provenance"].get("sweep_wall_seconds", 0) for p in parts)
    merged = {"provenance": prov}
    for part in parts:
        for key, value in part.items():
            if isinstance(value, list):
                merged.setdefault(key, []).extend(value)
    return merged


def main(argv=None):
    args = sys.argv[1:] if argv is None else argv
    expect = None
    log_dir = None
    paths = []
    it = iter(args)
    for arg in it:
        if arg.startswith("--expect-families="):
            expect = [f for f in arg.split("=", 1)[1].split(",") if f]
        elif arg == "--cpu-model-from-logs":
            log_dir = next(it, None)
            if log_dir is None:
                sys.exit(__doc__)
        else:
            paths.append(arg)
    if not paths:
        sys.exit(__doc__)
    parts = []
    for path in paths:
        with open(path) as f:
            part = json.load(f)
        if log_dir is not None and part["provenance"].get("cpu_model") in (None, "", "unknown"):
            model = cpu_model_from_log(log_dir, path)
            if model:
                part["provenance"]["cpu_model"] = model
        parts.append(part)
    try:
        merged = merge(parts, expect)
    except ValueError as e:
        sys.exit(str(e))
    json.dump(merged, sys.stdout)
    sys.stdout.write("\n")


if __name__ == "__main__":
    main()
