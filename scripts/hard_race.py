#!/usr/bin/env python3
"""Race EK against the knowledge-as-formula product and ltlfsynt on the hard instances of the output-dependency race.

    python3 scripts/hard_race.py [--specs DIR] [--out FILE.json] [--timeout S] [--repeat N] [--family F] [--n-min N] [--n-max N]

Every instance of DIR (tests/data/hard-instances: NAME.ltlf, NAME.part, and NAME.tout where a
hand-written compact Tout exists: every mux and shift; at a mux size that is not a power of 2 the
Tout sets `out` false for select values >= n, where the formula leaves it free: see
hard_instances.py) is run under four arms, each a cell of the JSON:

  as-formula   ltlf-ek-synth on the formula alone, the knowledge-as-formula product (the instance's own part file)
  ltlfsynt     Spot's ltlfsynt, full synthesis (the controller is built, then discarded), same formula
  ek-extracted ltlf-ek-deps --direction out emits the part file and the Tout, then ltlf-ek-synth
               reads them; extract_s is the deps stage, synth_s the synthesis, wall_s their sum
  ek-handwritten
               ltlf-ek-synth with the hand-written Tout and every output known
  ek-extracted-projected, ek-handwritten-projected
               the same two, with --project-dependent-outputs (experimental; a negative result: no
               >=2x speedup over both the knowledge-as-formula product and ltlfsynt on the hard families, see
               docs/runs/2026-11-14-full-hard-race.md): the known outputs leave the controller's
               choice. A projected cell that finishes REALIZABLE is run again, once per cell (on the first
               repetition that finishes REALIZABLE), with --model-check, which verifies its
               controller against the formula (verify_s). An
               unsafe controller makes the cell an error; an unverifiable one (the verifier ran out
               of time or memory, or exited otherwise than SAFE or UNSAFE; recorded in verify_limit)
               leaves the cell ok but its instance unchecked unless a baseline verdict agrees. A projected
               cell that finishes takes its instance into the bar (below), and a verdict that differs
               from the as-formula arm's or ltlfsynt's fails the run.

--repeat N (default 3) runs every arm of an instance once before the next repetition starts, so a load
spike on a shared node reaches every arm alike. A cell keeps each repetition under `repetitions` and
reports `wall_s_median`, `wall_s_min`, `wall_s_max` over the finished ones; its `wall_s` is the median, and
the bar's speedups use it (the evidence adds `speedup_geomean_range`). A cell whose repetitions disagree on
verdict, mix finished with timed-out or errored, or number fewer than `--repeat` is `unstable`: listed in `unstable_cells`, named on
stderr, counted in the bar's `unstable` (any makes `met` false), and a non-zero exit like a verdict mismatch.
A stray errored repetition beside finished ones leaves the cell ok; an unsafe controller makes it an error.

ltlf-ek-synth runs --otf-mtdfa-product --otf-solve --simplify-formula --realizable in every EK and
as-formula cell; --realizable only suppresses printing the controller, which is still built. A
cell names its arm and ends as ok (verdict REALIZABLE / UNREALIZABLE), timeout, error, or none
(ek-extracted only: no output dependency found, so there is no Tout to race). The run's
verdict_mismatches lists every instance on which two finished arms disagree, and its `bar` says
whether the bar is met: on at least one hard family (mux n>=16, shift n>=20), a projected arm is
at least 2x faster than both the knowledge-as-formula product and ltlfsynt (geometric mean over the family's instances where
that projected arm finished and checked, that is a finished as-formula or ltlfsynt verdict agrees or its
controller was verified; a baseline that timed out counts as its timeout, a lower bound; an
instance whose baseline errored is left out), with 0 verdict mismatches, 0 projected failures and 0 unstable cells.
The evidence reports the checked and unchecked instances side by side; unchecked ones never
count towards `met`.
"""
import argparse
import datetime
import json
import math
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

import hard_instances

REPO = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
DEFAULT_SPECS = os.path.join(REPO, "tests", "data", "hard-instances")
SYNTH_FLAGS = ["--otf-mtdfa-product", "--otf-solve", "--simplify-formula", "--realizable"]
ARMS = ("as-formula", "ltlfsynt", "ek-extracted", "ek-handwritten", "ek-extracted-projected", "ek-handwritten-projected")
FIX_FLAG = "--project-dependent-outputs"
BAR_SPEEDUP = 2.0
HARD_FAMILIES = {"mux": 16, "shift": 20}  # family -> smallest n of the hard range
MEM_KIB = 8 * 1024 * 1024
VERDICTS = {0: "REALIZABLE", 20: "UNREALIZABLE"}


def instance_key(name):
    """(family, n): `mux-16` -> ("mux", 16); a name without a size is its own family, n None."""
    m = re.fullmatch(r"(.+)-(\d+)", name)
    return (m.group(1), int(m.group(2))) if m else (name, None)


def read_part(path):
    """The four keys of a part file as lists."""
    keys = {}
    with open(path) as f:
        for line in f:
            k, _, v = line.partition(":")
            keys[k.strip()] = v.split()
    return keys


def run(argv, timeout):
    """(rc, stdout, wall seconds); rc None on timeout. Memory is capped by a plain ulimit -v."""
    t0 = time.monotonic()
    try:
        p = subprocess.run(["bash", "-c", 'ulimit -v %d; exec "$@"' % MEM_KIB, "bash", *argv],
                           capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return None, "", time.monotonic() - t0
    return p.returncode, p.stdout, time.monotonic() - t0


def cell(arm, status, wall, verdict=None, **extra):
    """One cell of the run JSON: the only place that knows its keys."""
    return {"arm": arm, "status": status, "verdict": verdict, "wall_s": wall, **extra}


def synth_cell(arm, synth, formula, args, timeout, flags=()):
    rc, out, wall = run([synth, *SYNTH_FLAGS, *flags, "--formula", formula, *args], timeout)
    if rc is None:
        return cell(arm, "timeout", wall)
    if rc in VERDICTS:
        return cell(arm, "ok", wall, VERDICTS[rc])
    return cell(arm, "error", wall, rc=rc)


def verification(rc, out):
    """`--model-check`'s outcome: verified (SAFE), unsafe (a counterexample), else unverifiable (the verifier
    ran out of time or memory, or exited otherwise than SAFE or UNSAFE: a crash or a usage error)."""
    if rc == 0 and out.strip() == "SAFE":
        return "verified"
    return "unsafe" if out.startswith("UNSAFE") else "unverifiable"


def verified_cell(arm, synth, formula, args, timeout, verify=True):
    """A projected arm: the timed synthesis, then (on REALIZABLE, and when `verify`) a --model-check of its
    controller under the same timeout."""
    got = synth_cell(arm, synth, formula, args, timeout, [FIX_FLAG])
    if not verify or got["status"] != "ok" or got["verdict"] != "REALIZABLE":
        return got
    flags = [f for f in SYNTH_FLAGS if f != "--realizable"] + [FIX_FLAG, "--model-check"]
    rc, out, verify_wall = run([synth, *flags, "--formula", formula, *args], timeout)
    got["verify_s"] = verify_wall
    got["controller"] = verification(rc, out)
    if got["controller"] == "unverifiable":
        got["verify_limit"] = "timeout" if rc is None else "rc %d" % rc
    if got["controller"] == "unsafe":
        got.update(status="error", rc=rc)
    return got


def ltlfsynt_cell(ltlfsynt, formula, part, timeout):
    rc, out, wall = run([ltlfsynt, "--ins=" + ",".join(part["input_free"]),
                         "--outs=" + ",".join(part["output_free"]), "-f", formula], timeout)
    if rc is None:
        return cell("ltlfsynt", "timeout", wall)
    verdict = out.split("\n", 1)[0].strip()
    if rc in (0, 1) and verdict in VERDICTS.values():
        return cell("ltlfsynt", "ok", wall, verdict)
    return cell("ltlfsynt", "error", wall, rc=rc)


def derived_cell(build, formula, part_path, scratch, timeout, to_verify=()):
    emitted, tout = os.path.join(scratch, "derived.part"), os.path.join(scratch, "derived.tout")
    rc, out, extract = run([os.path.join(build, "ltlf-ek-deps"), "--direction", "out", "--formula", formula,
                            "--part-file", part_path, "--emit-part", emitted, "--transducer", tout], timeout)
    if rc is None:
        return [cell("ek-extracted", "timeout", extract, extract_s=extract)]
    if rc != 0:
        return [cell("ek-extracted", "error", extract, extract_s=extract, rc=rc)]
    if not os.path.exists(tout):
        return [cell("ek-extracted", "none", extract, extract_s=extract)]
    synth = os.path.join(build, "ltlf-ek-synth")
    args = ["--part-file", emitted, "--known-output-transducer", tout]
    cells = []
    left = max(timeout - extract, 1)
    for synthed in (synth_cell("ek-extracted", synth, formula, args, left),
                    verified_cell("ek-extracted-projected", synth, formula, args, left, "ek-extracted-projected" in to_verify)):
        synthed.update(extract_s=extract, synth_s=synthed["wall_s"], wall_s=extract + synthed["wall_s"])
        cells.append(synthed)
    return cells


def compact_cell(build, formula, part, tout_path, scratch, timeout, to_verify=()):
    known = os.path.join(scratch, "compact.part")
    with open(known, "w") as f:
        f.write(hard_instances.part_text(part["input_free"], part["output_free"], known=part["output_free"]))
    synth = os.path.join(build, "ltlf-ek-synth")
    args = ["--part-file", known, "--known-output-transducer", tout_path]
    return [synth_cell("ek-handwritten", synth, formula, args, timeout),
            verified_cell("ek-handwritten-projected", synth, formula, args, timeout, "ek-handwritten-projected" in to_verify)]


def race_round(name, specs, build, ltlfsynt, timeout, to_verify=()):
    """Every arm of one instance, once; only the projected arms in `to_verify` get their controller verified."""
    base = os.path.join(specs, name)
    with open(base + ".ltlf") as f:
        formula = f.read().strip()
    part = read_part(base + ".part")
    synth = os.path.join(build, "ltlf-ek-synth")
    cells = [synth_cell("as-formula", synth, formula, ["--part-file", base + ".part"], timeout),
             ltlfsynt_cell(ltlfsynt, formula, part, timeout)]
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as scratch:
        cells += derived_cell(build, formula, base + ".part", scratch, timeout, to_verify)
        if os.path.exists(base + ".tout"):
            cells += compact_cell(build, formula, part, base + ".tout", scratch, timeout, to_verify)
    return cells


def spread(walls):
    """median, min and max of `walls`; all None when there are none."""
    if not walls:
        return {"wall_s_median": None, "wall_s_min": None, "wall_s_max": None}
    return {"wall_s_median": statistics.median(walls), "wall_s_min": min(walls), "wall_s_max": max(walls)}


def aggregate(reps, expected=None):
    """One cell out of one arm's repetitions (in order). `repetitions` keeps each one; `wall_s` is the median
    over the finished ones (over all when none finished, a timeout's lower bound). Status is error when a
    repetition's controller was unsafe, else ok when any finished, else error when any errored, else the first
    one's: a stray error beside finished repetitions does not discard them. `verdict` is the first finished
    repetition's, and `extract_s` and `synth_s` are medians like `wall_s`. `unstable` names how the repetitions
    disagree (verdicts, finished beside timed-out or errored, or fewer than `expected` of them), and is absent
    when they agree."""
    finished = [r for r in reps if r["status"] == "ok"]
    statuses = {r["status"] for r in reps}
    verdicts = {r["verdict"] for r in finished}
    first = finished[0] if finished else reps[0]
    if any(r.get("controller") == "unsafe" for r in reps):
        status = "error"
    else:
        status = "ok" if finished else "error" if "error" in statuses else first["status"]
    checked = next((r for r in reps if "controller" in r), {})
    kept = {k: v for k, v in first.items() if k not in ("rc", "extract_s", "synth_s")}
    kept.update({k: v for k, v in checked.items() if k in ("controller", "verify_s", "verify_limit")})
    for k in ("extract_s", "synth_s"):
        if k in first:
            kept[k] = statistics.median(r[k] for r in finished or reps)
    got = dict(kept, status=status, **spread([r["wall_s"] for r in finished]),
               repetitions=[{k: v for k, v in r.items() if k != "arm"} for r in reps])
    got["wall_s"] = got["wall_s_median"] if finished else statistics.median(r["wall_s"] for r in reps)
    if status == "error" and "rc" in first:
        got["rc"] = first["rc"]
    if len(verdicts) > 1:
        got["unstable"] = "verdicts " + "/".join(sorted(verdicts))
    elif len(statuses) > 1:
        got["unstable"] = "statuses " + "/".join(sorted(statuses))
    elif expected is not None and len(reps) < expected:
        got["unstable"] = "%d of %d repetitions" % (len(reps), expected)
    return got


def race_instance(name, specs, build, ltlfsynt, timeout, repeat=1):
    """Repetition i runs every arm once before repetition i+1 starts, so a load spike on a shared node
    reaches every arm alike; each arm's repetitions then make one cell."""
    family, n = instance_key(name)
    by_arm = {}
    to_verify = {"ek-extracted-projected", "ek-handwritten-projected"}  # --model-check once per projected cell
    for _ in range(repeat):
        for c in race_round(name, specs, build, ltlfsynt, timeout, to_verify):
            by_arm.setdefault(c["arm"], []).append(c)
            if "controller" in c:
                to_verify.discard(c["arm"])
    return [dict(aggregate(reps, repeat), instance=name, family=family, n=n) for reps in by_arm.values()]


def verdict_mismatches(cells):
    """Instances on which two finished arms disagree on realizability."""
    seen = {}
    for c in cells:
        if c["status"] == "ok":
            seen.setdefault(c["instance"], {})[c["arm"]] = c["verdict"]
    return {i: v for i, v in sorted(seen.items()) if len(set(v.values())) > 1}


def unstable_cells(cells):
    """`instance:arm` of every cell whose repetitions disagree."""
    return [c["instance"] + ":" + c["arm"] for c in cells if "unstable" in c]


def geomean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs))


def is_checked(projected, base_cells):
    """Whether a finished projected cell's verdict is backed: a finished baseline (as-formula or ltlfsynt) agrees with it,
    or its controller was verified."""
    agreed = any(b["status"] == "ok" and b["verdict"] == projected["verdict"] for b in base_cells)
    return agreed or projected.get("controller") == "verified"


def bar(cells, timeout, mismatches, failures, unstable=()):
    """Whether the bar is met, with the evidence per (projected arm, hard family).

    speedup of an instance = min(as-formula wall, ltlfsynt wall) / projected wall, every wall a cell's median over its
    repetitions, a timed-out baseline counting as
    `timeout` and an instance with an errored baseline left out. An instance is checked when a finished
    as-formula or ltlfsynt verdict agrees with the projected arm's, or its controller was verified; otherwise it is
    unchecked. `speedup_geomean_range` is [low, high] of the same geometric mean with each instance's
    projected time taken at its slowest (max) and its fastest (min) repetition against the baseline's median.
    Per evidence, `instances` = `checked` + `unchecked`; `speedup_geomean` is the geometric mean
    over all of them and `checked_speedup_geomean` over the checked ones (None when there are none). Only
    the checked ones count towards `met`. `unverifiable` counts the evidence instances whose controller
    the verifier could not finish (a crash or usage error included), and `projected_unfinished` the family's
    instances the arm did not finish. `unverifiable` and `unchecked` differ: an unverifiable instance
    whose baseline verdict agrees is checked, so `unverifiable` can exceed `unchecked`.
    """
    by = {}
    for c in cells:
        by.setdefault(c["instance"], {})[c["arm"]] = c
    evidence = []
    for arm in ("ek-extracted-projected", "ek-handwritten-projected"):
        for family, n_min in HARD_FAMILIES.items():
            speedups, unverifiable, unfinished = [], 0, 0
            for inst, got in by.items():
                fam, n = instance_key(inst)
                projected = got.get(arm)
                if fam != family or n is None or n < n_min or not projected:
                    continue
                if projected["status"] != "ok":
                    unfinished += 1
                    continue
                base_cells = [got.get(a) for a in ("as-formula", "ltlfsynt")]
                if any(not b or b["status"] not in ("ok", "timeout") for b in base_cells):
                    continue
                base = [b["wall_s"] if b["status"] == "ok" else timeout for b in base_cells]
                unverifiable += projected.get("controller") == "unverifiable"
                speedup = min(base) / max(projected["wall_s"], 1e-3)
                fastest, slowest = (projected.get(k) or projected["wall_s"] for k in ("wall_s_min", "wall_s_max"))
                speedups.append((speedup, is_checked(projected, base_cells), min(base) / max(slowest, 1e-3),
                                 min(base) / max(fastest, 1e-3)))
            if speedups:
                all_speedups = [x for x, *_ in speedups]
                checked_speedups = [x for x, ok, *_ in speedups if ok]
                evidence.append({"arm": arm, "family": family, "instances": len(speedups),
                                 "checked": len(checked_speedups),
                                 "unchecked": len(speedups) - len(checked_speedups),
                                 "speedup_geomean": geomean(all_speedups),
                                 "speedup_geomean_range": [geomean([lo for *_, lo, _ in speedups]),
                                                           geomean([hi for *_, hi in speedups])],
                                 "checked_speedup_geomean": geomean(checked_speedups) if checked_speedups else None,
                                 "unverifiable": unverifiable, "projected_unfinished": unfinished})
    met = not mismatches and not failures and not unstable and any(
        e["checked_speedup_geomean"] is not None and e["checked_speedup_geomean"] >= BAR_SPEEDUP for e in evidence)
    return {"met": met, "required_speedup": BAR_SPEEDUP, "mismatches": len(mismatches), "projected_failures": len(failures),
            "unstable": len(unstable), "evidence": evidence}


def projected_failures(cells):
    """Projected-arm cells that errored: an unsafe controller, or a Tout whose lambda leaves a known output free."""
    return [c["instance"] + ":" + c["arm"] for c in cells if c["arm"].endswith("-projected") and c["status"] == "error"]


def instances(specs, family=None, n_min=None, n_max=None):
    names = sorted(f[:-5] for f in os.listdir(specs) if f.endswith(".ltlf"))
    keep = []
    for name in names:
        fam, n = instance_key(name)
        if family and fam != family:
            continue
        if n is not None and ((n_min is not None and n < n_min) or (n_max is not None and n > n_max)):
            continue
        keep.append(name)
    return sorted(keep, key=lambda s: (instance_key(s)[0], instance_key(s)[1] or 0))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--specs", default=DEFAULT_SPECS)
    ap.add_argument("--build", default=os.path.join(REPO, "build"))
    ap.add_argument("--ltlfsynt", default=shutil.which("ltlfsynt") or "ltlfsynt")
    ap.add_argument("--timeout", type=float, default=120.0, help="seconds per cell (default 120)")
    ap.add_argument("--repeat", type=int, default=3, help="repetitions per cell, interleaved across arms (default 3)")
    ap.add_argument("--family")
    ap.add_argument("--n-min", type=int)
    ap.add_argument("--n-max", type=int)
    ap.add_argument("--out", default=os.path.join(REPO, "docs", "runs",
                                                  datetime.date.today().isoformat() + "-hard-instance-race.json"))
    args = ap.parse_args(argv)
    if args.repeat < 1:
        ap.error("--repeat must be at least 1")
    cells = []
    for name in instances(args.specs, args.family, args.n_min, args.n_max):
        got = race_instance(name, args.specs, args.build, args.ltlfsynt, args.timeout, args.repeat)
        cells += got
        print(name, " ".join("%s=%s/%.2fs" % (c["arm"], c["verdict"] or c["status"], c["wall_s"]) for c in got),
              file=sys.stderr, flush=True)
        for c in got:
            if "unstable" in c:
                print("UNSTABLE %s:%s over %d repetitions: %s" % (name, c["arm"], len(c["repetitions"]), c["unstable"]),
                      file=sys.stderr, flush=True)
    result = {
        "provenance": {
            "date": datetime.date.today().isoformat(), "timeout_seconds": args.timeout, "repeat": args.repeat, "mem_kib": MEM_KIB,
            "host": platform.node(), "ltlfsynt": subprocess.run([args.ltlfsynt, "--version"], capture_output=True,
                                                                text=True).stdout.splitlines()[0],
            "synth_flags": SYNTH_FLAGS, "arms": ARMS,
            "specs": os.path.relpath(args.specs, REPO),
        },
        "cells": cells,
        "verdict_mismatches": verdict_mismatches(cells),
        "projected_failures": projected_failures(cells),
        "unstable_cells": unstable_cells(cells),
    }
    result["bar"] = bar(cells, args.timeout, result["verdict_mismatches"], result["projected_failures"],
                        result["unstable_cells"])
    with open(args.out, "w") as f:
        json.dump(result, f, indent=1)
        f.write("\n")
    return 1 if result["verdict_mismatches"] or result["projected_failures"] or result["unstable_cells"] else 0


if __name__ == "__main__":
    sys.exit(main())
