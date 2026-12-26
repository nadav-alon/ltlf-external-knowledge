#!/usr/bin/env python3
"""Markdown report of an ltlf-ek-bench sweep JSON, one section per family.

    python3 scripts/sweep_report.py SWEEP.json [--subject otf-mtdfa-product] > report.md

Column definitions and the handling of unfinished cells are in the legend the report prints.
"""
import argparse
import json
import re
import statistics
import sys
from collections import defaultdict

EK_SUBJECT = "otf-mtdfa-product"
EK_UNPRUNED = "dfa-product-unpruned"
EK_PRODUCT = "dfa-product"
EK_AS_FORMULA = "dfa-product-as-formula"
OTF_AS_FORMULA = "otf-mtdfa-product-as-formula"
PRODUCT_STATES_MIN = "product_states_min"
PRODUCT_MTDFA_ROOTS = "product_mtdfa_roots"


_RECORDED_NK = re.compile(r"-nk(?=$|-otfsolve)")


def read_recorded_subjects(sweep):
    """Rename, in place, each recorded `<method>-nk[-otfsolve[-simp]]` subject id to `<method>-as-formula[...]`.

    Sweeps recorded before the -nk subjects were renamed keep the old ids; ids already renamed are left alone, so a
    sweep that mixes the two reads uniformly."""
    for rows in sweep.values():
        if isinstance(rows, list):
            for row in rows:
                if isinstance(row, dict) and isinstance(row.get("subject"), str):
                    row["subject"] = _RECORDED_NK.sub("-as-formula", row["subject"])
    return sweep


def load_sweep(path):
    with open(path) as f:
        return read_recorded_subjects(json.load(f))


def family_group(name):
    return "slippery" if name.startswith("slippery-") else name


def finished_wall(timings):
    """(family, n, realizable, subject) -> (min_ns, median_ns), cells whose every repeat finished."""
    out, failed = {}, set()
    for r in timings:
        key = (r["family"], r["n"], r["realizable"], r["subject"])
        if row_marker(r):
            failed.add(key)
        elif r["stage"] == "wall_total" and r.get("median_ns") is not None:
            out[key] = (r["ns"], r["median_ns"])
    for key in failed:
        out.pop(key, None)
    return out


TIMEOUT_MARKER, MEM_MARKER, FAIL_MARKER, UNKNOWN_MARKER = "t/o", "mem", "fail", "unk"
# Worst last: a table cell covering several sweep cells shows the highest. `unk` is an answer, not a
# failure (the method gave no verdict), so it ranks below every failure.
_SEVERITY = {UNKNOWN_MARKER: -1, TIMEOUT_MARKER: 0, MEM_MARKER: 1, FAIL_MARKER: 2}
_MEM_MESSAGE = re.compile(r"bad_alloc|out of memory|out-of-memory|\boom\b|memory", re.IGNORECASE)


def row_marker(row):
    """The marker a timing row stands for (`t/o`, `mem`, `fail`), or None for a row that is neither.

    TIMEOUT and PARTIAL_TIMEOUT_* are `t/o`; FAILED_mem is `mem`; any other FAILED_* is `fail`;
    PARTIAL_FAILED_* is `fail` unless the row's failure_message reads as memory exhaustion.
    """
    stage = row["stage"]
    if stage == "TIMEOUT" or stage.startswith("PARTIAL_TIMEOUT_"):
        return TIMEOUT_MARKER
    if stage == "FAILED_mem":
        return MEM_MARKER
    if stage.startswith("FAILED_"):
        return FAIL_MARKER
    if stage.startswith("PARTIAL_FAILED_"):
        return MEM_MARKER if _MEM_MESSAGE.search(row.get("failure_message") or "") else FAIL_MARKER
    return None


def worst_marker(markers):
    """The worst of the markers (`fail` > `mem` > `t/o`), None when there are none."""
    return max((m for m in markers if m), key=_SEVERITY.__getitem__, default=None)


def unknown_cells(sweep):
    """The (family, n, realizable, subject) cells whose answer was unknown (`outcome` "unknown" in a verdicts row)."""
    return {(r["family"], r["n"], r["realizable"], r["subject"])
            for r in sweep.get("verdicts", []) if r.get("outcome") == "unknown"}


def cell_markers(timings):
    """(family, n, realizable, subject) -> the worst marker among that cell's rows."""
    by_cell = defaultdict(list)
    for r in timings:
        by_cell[(r["family"], r["n"], r["realizable"], r["subject"])].append(row_marker(r))
    return {k: worst_marker(v) for k, v in by_cell.items() if worst_marker(v)}


def _metric_by_cell(structural, subject, metric="product_states"):
    return {
        (r["family"], r["n"], r["realizable"]): r["value"]
        for r in structural
        if r["subject"] == subject and r["metric"] == metric
    }


def _ratio(c, name, num, den, key):
    """Append num[key] / den[key] to c[name] when both are present and den is nonzero."""
    if key in num and den.get(key):
        c[name].append(num[key] / den[key])


def ltlfsynt_timed_out(row):
    """True when an ltlfsynt row's run (or one of its repeats) hit the timeout."""
    return row["status"] in ("timeout", "partial_timeout")


def build_rows(sweep, subject=EK_SUBJECT):
    """{group: {n: {'cells', 'both', 'total', 'lt_timeouts', 'lt_bounded', 'lt_errors', 'prune', 'prune_as_formula', 'as_formula_ratio_min', 'inproc_speedup', 'roots_ratio', 'internal_speedup', 'internal_missing', 'inproc_bound', 'as_formula_bounded', 'ek_med', 'ek_min', 'lt_med', 'lt_min',
    'speedup_med', 'speedup_min', 'bound'}}}; a figure is None when no cell has it."""
    wall = finished_wall(sweep["timings"])
    with_k = _metric_by_cell(sweep["structural"], EK_PRODUCT)
    without_k = _metric_by_cell(sweep["structural"], EK_UNPRUNED)
    as_formula_k = _metric_by_cell(sweep["structural"], EK_AS_FORMULA)
    with_k_min = _metric_by_cell(sweep["structural"], EK_PRODUCT, PRODUCT_STATES_MIN)
    as_formula_k_min = _metric_by_cell(sweep["structural"], EK_AS_FORMULA, PRODUCT_STATES_MIN)
    roots = _metric_by_cell(sweep["structural"], EK_SUBJECT, PRODUCT_MTDFA_ROOTS)
    roots_as_formula = _metric_by_cell(sweep["structural"], OTF_AS_FORMULA, PRODUCT_MTDFA_ROOTS)
    as_formula_timeout = {
        (r["family"], r["n"], r["realizable"])
        for r in sweep["timings"]
        if r["subject"] == OTF_AS_FORMULA
        and (r["stage"] == "TIMEOUT" or r["stage"].startswith("PARTIAL_TIMEOUT_"))
    }
    lt = {
        (r["family"], r["n"], r["realizable"]): r
        for r in sweep["ltlfsynt"]
        if r["status"] == "ok" and r.get("ltlfsynt_median_ns") is not None
    }

    lt_timeout = {
        (r["family"], r["n"], r["realizable"])
        for r in sweep["ltlfsynt"]
        if ltlfsynt_timed_out(r)
    }

    lt_error = {
        (r["family"], r["n"], r["realizable"])
        for r in sweep["ltlfsynt"]
        if r["status"] == "error"
    }

    lt_na = {
        (r["family"], r["n"], r["realizable"])
        for r in sweep["ltlfsynt"]
        if r["status"].startswith("n/a")
    }

    markers = cell_markers(sweep["timings"])
    unknown = unknown_cells(sweep)
    cells = defaultdict(lambda: defaultdict(lambda: defaultdict(list)))
    keys = {(r["family"], r["n"], r["realizable"]) for r in sweep["timings"]}
    for fam, n, real in sorted(keys):
        key = (fam, n, real)
        c = cells[family_group(fam)][n]
        c["total"].append(1)
        _ratio(c, "prune", with_k, without_k, key)
        _ratio(c, "prune_as_formula", with_k, as_formula_k, key)
        _ratio(c, "as_formula_ratio_min", with_k_min, as_formula_k_min, key)
        ek = wall.get(key + (subject,))
        if key + (subject,) in unknown:
            ek = None  # an unknown cell has timings but no answer: it gets no figure
            markers[key + (subject,)] = UNKNOWN_MARKER
        row = lt.get(key)
        otf_as_formula = wall.get(key + (OTF_AS_FORMULA,))
        otf = wall.get(key + (EK_SUBJECT,))
        if otf and otf_as_formula:
            c["inproc_speedup"].append(otf_as_formula[1] / otf[1])
            _ratio(c, "roots_ratio", roots, roots_as_formula, key)
        if otf and key in as_formula_timeout:
            c["inproc_bound"].append(sweep["provenance"]["timeout_seconds"] * 1e9 / otf[1])
        if ek:
            c["ek_min"].append(ek[0])
            c["ek_med"].append(ek[1])
        elif key + (subject,) in markers:
            c["ek_marker_" + markers[key + (subject,)]].append(1)
        if row:
            c["lt_min"].append(row["ltlfsynt_ns"])
            c["lt_med"].append(row["ltlfsynt_median_ns"])
        if ek and row:
            c["speedup_med"].append(row["ltlfsynt_median_ns"] / ek[1])
            c["speedup_min"].append(row["ltlfsynt_ns"] / ek[0])
            if row.get("ltlfsynt_internal_ns") is None:
                c["internal_missing"].append(1)
            else:
                c["internal_speedup"].append(row["ltlfsynt_internal_ns"] / ek[1])
        if key in lt_error:
            c["lt_error"].append(1)
        if key in lt_na:
            c["lt_na"].append(1)
        if key in lt_timeout:
            c["lt_timeout"].append(1)
        if ek and key in lt_timeout:
            c["bound"].append(sweep["provenance"]["timeout_seconds"] * 1e9 / ek[1])

    def med(xs):
        return statistics.median(xs) if xs else None

    return {
        g: {n: {k: med(v) for k, v in by_n[n].items()}
               | {"cells": len(by_n[n]["ek_med"]), "both": len(by_n[n]["speedup_med"]),
                  "total": len(by_n[n]["total"]), "lt_timeouts": len(by_n[n]["lt_timeout"]),
                  "lt_bounded": len(by_n[n]["bound"]),
                  "as_formula_bounded": len(by_n[n]["inproc_bound"]),
                  "lt_errors": len(by_n[n]["lt_error"]),
                  "lt_na": len(by_n[n]["lt_na"]),
                  "ek_unfinished": _unfinished_note({m: len(by_n[n]["ek_marker_" + m]) for m in _SEVERITY}),
                  "internal_missing": len(by_n[n]["internal_missing"])}
            for n in sorted(by_n)}
        for g, by_n in cells.items()
    }


def _unfinished_note(counts):
    """'1 t/o, 2 fail' for the EK cells without a figure, worst marker first; '-' when none."""
    parts = [f"{counts[m]} {m}" for m in sorted(counts, key=_SEVERITY.__getitem__, reverse=True) if counts[m]]
    return ", ".join(parts) or "-"


def _fmt(x, fmt):
    return "n/a" if x is None else fmt.format(x)


def _count(k, noun):
    return f"{k} {noun}{'s' * (k > 1)}"


def _unraced(r):
    """Why a cell at this N did not race on both sides, as 'a, b' (empty when all raced)."""
    parts = []
    if r["lt_errors"]:
        parts.append(_count(r["lt_errors"], "ltlfsynt error"))
    if r["lt_timeouts"]:
        parts.append(_count(r["lt_timeouts"], "ltlfsynt timeout"))
    other = r["total"] - r["both"] - r["lt_errors"] - r["lt_timeouts"]
    if other > 0:
        parts.append(f"{other} unfinished on another side")
    return ", ".join(parts)


def _stop_reason(by_n, n):
    """The clause the headline at N=n ends with, leading '; ' included.

    Names the first N >= n with an unraced cell: 'stops at' when it is above n,
    'partial' when n itself lost cells (no N was complete). Otherwise says every
    cell finished, or, when only an N below n lost cells, that every cell at n did.
    """
    for m in sorted(k for k in by_n if k >= n):
        why = _unraced(by_n[m])
        if why:
            if m == n:
                return f"; partial: N={n} has {why}"
            return f"; stops at N={n} because N={m} has {why}"
    if any(_unraced(r) for r in by_n.values()):
        return f"; every cell at N={n} finished"
    return "; every cell finished"


def _headline(by_n, timeout_s):
    raced = [n for n, r in by_n.items() if r.get("speedup_med") is not None]
    complete = [n for n in raced if by_n[n]["both"] == by_n[n]["total"]]
    lines = []
    if raced:
        n = max(complete or raced)
        r = by_n[n]
        lines.append(f"**Speedup over ltlfsynt at the largest N finished "
                     f"(N={n}, {r['both']} of {r['total']} cells): "
                     f"{r['speedup_med']:.2f}x (median){_stop_reason(by_n, n)}.**")
    elif all(r["lt_na"] == r["total"] for r in by_n.values()):
        done = sum(r["cells"] for r in by_n.values())
        total = sum(r["total"] for r in by_n.values())
        lines.append("**Not raced against ltlfsynt: the family declares no psi_in, so ltlfsynt "
                     f"has no encoding of it (n/a by expressibility). EK finished {done} of "
                     f"{total} cells.**")
    else:
        lines.append("**No speedup over ltlfsynt: no cell finished on both sides.**")
    for n, r in by_n.items():
        if r["lt_bounded"]:
            lines += ["", f"ltlfsynt timed out ({timeout_s} s) at N={n} in "
                          f"{r['lt_bounded']} of {r['total']} cells where EK finished: "
                          f"speedup at least {r['bound']:.2f}x (median lower bound)."]
        if r["as_formula_bounded"]:
            lines += ["", f"{OTF_AS_FORMULA} timed out ({timeout_s} s) at N={n} in "
                          f"{r['as_formula_bounded']} of {r['total']} cells where {EK_SUBJECT} finished: "
                          f"in-process speedup at least {r['inproc_bound']:.2f}x "
                          "(median lower bound; the figure in the table leaves those cells out)."]
        if r["internal_missing"]:
            lines += ["", f"ltlfsynt internal time is missing at N={n} in "
                          f"{r['internal_missing']} of {r['total']} cells: those cells have "
                          "no internal speedup."]
        if r["lt_errors"]:
            lines += ["", f"ltlfsynt errored at N={n} in {r['lt_errors']} of "
                          f"{r['total']} cells: those cells have no speedup."]
    return lines


def verdict_flags(row):
    """The flags a verdicts row carries, as words."""
    flags = [name for key, name in (("declared_mismatch", "differs from declared"),
                                    ("repetition_disagreement", "repetitions disagree")) if row.get(key)]
    if row.get("outcome") == "unknown":
        flags.append(f"unk ({row['unknown_reason']})")
    if row.get("had_conflict") is not None:
        flags.append("conflict" if row["had_conflict"] else "no conflict")
    return flags


def verdict_lines(sweep):
    """Report lines for the subjects' own verdicts: the provenance counts, a row per subject verdict
    (flagged or clean) and the cross-method disagreements.
    Empty for a sweep from before the bench recorded them."""
    prov, out = sweep["provenance"], []
    counts = [(k, label) for k, label in (("declared_verdict_mismatch_count", "differing from the declared verdict"),
                                          ("cross_method_disagreement_count", "cross-method disagreements"),
                                          ("repetition_disagreement_count", "repetition disagreements")) if k in prov]
    out += [f"- subject verdicts {label}: {prov[k]}" for k, label in counts]
    for r in sorted(sweep.get("verdicts", []), key=lambda r: (r["family"], r["n"], r["realizable"], r["subject"])):
        out.append(f"  - `{r['family']}` N={r['n']} `{r['subject']}`: verdict {r['verdict'] or 'none'}, "
                   f"declared {r['declared_verdict']}; {', '.join(verdict_flags(r)) or 'no flags'}")
    for d in sweep.get("cross_method_disagreements", []):
        out.append(f"  - `{d['family']}` N={d['n']}: realizable by {', '.join(d['realizable_by'])}; "
                   f"unrealizable by {', '.join(d['unrealizable_by'])}")
    return out


def render(sweep, subject=EK_SUBJECT):
    prov = sweep["provenance"]
    rows = build_rows(sweep, subject)
    out = [
        "# Sweep report",
        "",
        f"- build `{prov['cmake_build_type']}`, Spot {prov['spot_version']}, "
        f"commit `{prov['repo_commit'][:7]}`, repeat={prov['repeat']}, "
        f"timeout={prov['timeout_seconds']} s",
        f"- EK subject: `{subject}` (wall-clock, median of the repeats); "
        "ltlfsynt on the monolithic `psi_in -> phi` encoding, run as full synthesis "
        "(it builds a strategy, not `--realizability`)",
        "- prune ratio: reachable product states with knowledge over without "
        "(`dfa-product` / `dfa-product-unpruned`)",
        "- as-formula product ratio: `dfa-product` over `dfa-product-as-formula` (psi_in folded into "
        "the Goal; the same decision problem ltlfsynt is given)",
        "- minimized as-formula product ratio: the as-formula product ratio with both products "
        "Moore-minimized before their states are counted (`product_states_min`); "
        "the completion sink is counted on neither side (a state with no path to "
        "acceptance adds nothing)",
        f"- in-process speedup: `{OTF_AS_FORMULA}` median over `{EK_SUBJECT}` median, both timed "
        "in process, whatever --subject says; n/a for a family without a psi_in",
        f"- explored-roots ratio: `{PRODUCT_MTDFA_ROOTS}` of `{EK_SUBJECT}` over that of "
        f"`{OTF_AS_FORMULA}`, whatever --subject says; n/a for a family without a psi_in",
        "- a family's figure at N is the median over its cells (arm x realizable); "
        "all slippery-* arms are one family",
        f"- markers: `t/o` timed out ({prov['timeout_seconds']} s), `mem` ran out of memory, `fail` crashed, `unk` gave no verdict (otf-mtdfa-agg-product after a conflict); "
        "a column that covers several cells shows the worst (`fail` > `mem` > `t/o`)",
        "- a cell with any timed-out or failed repeat, on either side, is left out "
        "(its median would cover the surviving repeats only)",
        "- ltlfsynt internal speedup: the sum of the stage times `ltlfsynt --verbose` prints, "
        "over the EK median; no process startup floor on the ltlfsynt side. A cell whose "
        "stage lines are missing or unparseable is left out and counted in a note; a cell that "
        "timed out is left out and counted in the ltlfsynt-timeout note",
        "- ltlfsynt reports no explored size: the `k` in its `translation to MTDFA (k roots, ...)` "
        "line counts the formulas it started from",
        "- ltlfsynt startup floor (~4 ms) is noted, not subtracted, in the wall-clock columns",
        f"- verdict mismatches: {prov['verdict_mismatch_count']}",
        *verdict_lines(sweep),
        "",
    ]
    if prov["stopped_early"]:
        out[2:2] = ["**STOPPED EARLY: the sweep hit its budget, so the grid is truncated "
                    "and the largest N rows are partial.**", ""]
    for group in sorted(rows):
        out += [f"## {group}", ""]
        out += ["| N | cells | raced | prune ratio | as-formula product ratio | minimized as-formula product ratio | EK unfinished | EK med (ms) | EK min (ms) | "
                "ltlfsynt med (ms) | speedup (med) | speedup (min) | in-process speedup | explored-roots ratio | ltlfsynt internal speedup |",
                "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
        for n, r in rows[group].items():
            out.append(
                f"| {n} | {r['cells']} | {r['both']} | {_fmt(r.get('prune'), '{:.3f}')} "
                f"| {_fmt(r.get('prune_as_formula'), '{:.3f}')} "
                f"| {_fmt(r.get('as_formula_ratio_min'), '{:.3f}')} "
                f"| {r['ek_unfinished']} "
                f"| {_fmt(r.get('ek_med') and r['ek_med'] / 1e6, '{:.2f}')} "
                f"| {_fmt(r.get('ek_min') and r['ek_min'] / 1e6, '{:.2f}')} "
                f"| {_fmt(r.get('lt_med') and r['lt_med'] / 1e6, '{:.2f}')} "
                f"| {_fmt(r.get('speedup_med'), '{:.2f}x')} "
                f"| {_fmt(r.get('speedup_min'), '{:.2f}x')} "
                f"| {_fmt(r.get('inproc_speedup'), '{:.2f}x')} "
                f"| {_fmt(r.get('roots_ratio'), '{:.3f}')} "
                f"| {_fmt(r.get('internal_speedup'), '{:.2f}x')} |")
        out.append("")
        out += _headline(rows[group], prov["timeout_seconds"])
        out.append("")
    return "\n".join(out)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("sweep")
    ap.add_argument("--subject", default=EK_SUBJECT)
    args = ap.parse_args(argv)
    sweep = load_sweep(args.sweep)
    sys.stdout.write(render(sweep, args.subject) + "\n")


if __name__ == "__main__":
    main()
