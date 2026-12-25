#!/usr/bin/env python3
"""LaTeX fragments for summary-paper §8.1-8.2, drawn from one committed HPC sweep JSON only.

    python3 scripts/summary_paper_tables.py SWEEP.json OUT_DIR

Writes OUT_DIR/rq1.tex, rq2.tex (tabular bodies for tab:rq1, tab:rq2) and prune-ratio.tex,
speedup.tex (pgfplots series for fig:prune, fig:speedup). The knowledge / knowledge-as-formula pair is
`otf-mtdfa-product-otfsolve-simp` against `otf-mtdfa-product-as-formula-otfsolve-simp`; ltlfsynt is full
synthesis, with the summed stage times it prints as its internal time: the stages column is their
median, followed by (min--max) over every repetition when the sweep recorded them and they differ.
"""
import argparse
import json
import os
import statistics
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sweep_pairs  # noqa: E402
import sweep_report  # noqa: E402
from sweep_report import family_group  # noqa: E402

SIMP = "otf-mtdfa-product-otfsolve-simp"
SIMP_AS_FORMULA = "otf-mtdfa-product-as-formula-otfsolve-simp"
# RQ1 alone also lists the explicit and MTDFA variants; each is a (knowledge, knowledge-as-formula) pair.
RQ1_VARIANTS = [
    ("dfa", "dfa-product", "dfa-product-as-formula"),
    ("nfa", "nfa-product", "nfa-product-as-formula"),
    ("mtdfa", "mtdfa-product", "mtdfa-product-as-formula"),
    ("mtnfa", "mtnfa-product", "mtnfa-product-as-formula"),
    ("otf-solve-simp", SIMP, SIMP_AS_FORMULA),
]


def _med(xs):
    return statistics.median(xs) if xs else None


def _fmt_ms(ms):
    return "n/a" if ms is None else f"{ms:.2f}"


def _fmt_range(r):
    """`median (min--max)` of a (min, median, max) in ms, or `n/a` for none."""
    return "n/a" if r is None else f"{r[1]:.2f} ({r[0]:.2f}--{r[2]:.2f})"


def _pool(ranges):
    """One (min, median, max) over several cells' (min, median, max): the median of the cells' medians
    between the lowest minimum and the highest maximum. None when there are no cells."""
    ranges = list(ranges)
    if not ranges:
        return None
    return (min(r[0] for r in ranges), statistics.median(r[1] for r in ranges), max(r[2] for r in ranges))


def stage_sums(timings):
    """(family, n, realizable, subject) -> (min, median, max) in ms of the cell's stage sum over its
    repetitions, for the cells whose every repeat finished. The stage sum is the `wall_total` row, which
    sums the canonical stages (`simplification` included for the `-simp` subjects)."""
    markers = sweep_report.cell_markers(timings)
    out = {}
    for r in timings:
        key = (r["family"], r["n"], r["realizable"], r["subject"])
        if r["stage"] == "wall_total" and r.get("median_ns") is not None and r.get("repetition_ns") \
                and key not in markers:
            out[key] = (min(r["repetition_ns"]) / 1e6, r["median_ns"] / 1e6, max(r["repetition_ns"]) / 1e6)
    return out


def _fmt_speedup(x, bound=False):
    if x is None:
        return "n/a"
    return f"{x:.2f}$\\times$" if not bound else f"$\\ge$ {x:.2f}$\\times$"


def _tabular(head, rows):
    cols = "l" + "r" * (len(head) - 1)
    lines = [f"\\begin{{tabular}}{{{cols}}}", "\\toprule", " & ".join(head) + " \\\\", "\\midrule"]
    lines += [" & ".join(r) + " \\\\" for r in rows]
    return "\n".join(lines + ["\\bottomrule", "\\end{tabular}"]) + "\n"


def _ltlfsynt_ns(sweep, group=family_group):
    """(group, n) -> (median full-synthesis ms, median internal-stage ms, (min, max) internal-stage ms).

    The median is over the group's ok cells; the range is over every finished repetition of those
    cells, or None unless every one of those cells recorded its repetitions."""
    acc = defaultdict(lambda: ([], [], [], []))
    for r in sweep["ltlfsynt"]:
        if r["status"] != "ok":
            continue
        full, internal, reps, recorded = acc[(group(r["family"]), r["n"])]
        if r.get("ltlfsynt_median_ns") is not None:
            full.append(r["ltlfsynt_median_ns"] / 1e6)
        if r.get("ltlfsynt_internal_ns") is not None:
            internal.append(r["ltlfsynt_internal_ns"] / 1e6)
            cell = r.get("ltlfsynt_internal_repetition_ns") or []
            reps.extend(ns / 1e6 for ns in cell)
            recorded.append(bool(cell))
    return {k: (_med(f), _med(i), (min(p), max(p)) if p and all(ok) else None)
            for k, (f, i, p, ok) in acc.items()}


def _largest_n(sweep, group):
    """{group: the largest N any of its timing rows ran}. Families run to different N_MAX, so a
    merged sweep has no single largest N."""
    out = {}
    for r in sweep["timings"]:
        g = group(r["family"])
        out[g] = max(out.get(g, r["n"]), r["n"])
    return out


def rq2(sweep):
    """Per family (slippery by arm) at its own largest N: knowledge vs no knowledge, and ltlfsynt.

    Each side is the median stage sum with its min--max over the repetitions. ltlfsynt's full time
    carries its range; its `--verbose` stage sum is recorded as a median only, so it carries none.

    A column reads `t/o`, `mem` or `fail` (the worst, `fail` > `mem` > `t/o`) when any of the
    family's cells did not finish on that side, never a median over the cells that did. With the
    as-formula side timed out the speed-up becomes the lower bound sweep_pairs counts at timeout
    over the knowledge median; with the knowledge side unfinished it is `n/a`. Where every cell
    finished, the speed-up is the ratio of the two printed medians, so a row recomputes from itself.
    The ltlfsynt stages column is the median stage sum, with (min--max) of every repetition when all
    the cells recorded them and the two differ. An as-formula cell
    that ran out of memory or crashed gives neither a speed-up nor a bound; `excluded` counts them.
    """
    largest = _largest_n(sweep, lambda family: family)
    timeout_ms = sweep["provenance"]["timeout_seconds"] * 1e3
    pairs = sweep_pairs.build_rows(sweep, SIMP, SIMP_AS_FORMULA, arms=True)
    ltlfsynt_ms = _ltlfsynt_ns(sweep, group=lambda family: family)
    sums = defaultdict(list)
    for (fam, cell_n, _, subject), rng in stage_sums(sweep["timings"]).items():
        sums[(fam, cell_n, subject)].append(rng)
    lt_full = defaultdict(list)
    for r in sweep["ltlfsynt"]:
        if r["status"] == "ok" and r.get("ltlfsynt_repetition_ns"):
            reps = [x / 1e6 for x in r["ltlfsynt_repetition_ns"]]
            lt_full[(r["family"], r["n"])].append((min(reps), r["ltlfsynt_median_ns"] / 1e6, max(reps)))
    lt_timed_out = {(r["family"], r["n"]) for r in sweep["ltlfsynt"] if sweep_report.ltlfsynt_timed_out(r)}
    rows = []
    for g in sorted({g for g, _ in pairs}):
        n = largest.get(g)
        p = pairs.get((g, n))
        if p is None:
            continue
        internal, spread = ltlfsynt_ms.get((g, n), (None, None, None))[1:]
        if (g, n) in lt_timed_out:
            full = internal = "t/o"
        else:
            full, internal = _fmt_range(_pool(lt_full[(g, n)])), _fmt_ms(internal)
            if spread is not None and spread[0] != spread[1]:
                internal += f" ({_fmt_ms(spread[0])}--{_fmt_ms(spread[1])})"
        k_pool, af_pool = _pool(sums[(g, n, SIMP)]), _pool(sums[(g, n, SIMP_AS_FORMULA)])
        knowledge = _fmt_range(k_pool)
        no_knowledge = _fmt_range(af_pool)
        if p["ek_finished"] < p["cells"]:
            knowledge = p["ek_marker"] or "n/a"
            speedup = "n/a"
            # formula_ms covers only cells where knowledge finished, so it is never printed here.
            no_knowledge = p["formula_marker"] or "n/a"
        elif p["formula_marker"]:
            # Failed cells give no speedup and no bound: the speed-up is over the cells both sides
            # finished, plus the timed-out ones as a lower bound when there are any.
            no_knowledge = p["formula_marker"]
            speedup = _fmt_speedup(p["bound"], bound=True) if p["bound"] is not None \
                else _fmt_speedup(p["speedup"])
            if p["unfinished"] == p["cells"]:
                # Every cell timed out: the bound is the timeout over the knowledge median printed.
                speedup = _fmt_speedup(timeout_ms / k_pool[1], bound=True)
        else:
            # Every cell finished on both sides: the ratio of the two medians the cells print.
            speedup = _fmt_speedup(af_pool[1] / k_pool[1]) if af_pool else _fmt_speedup(p["speedup"])
        rows.append([g, f"{n}", knowledge, no_knowledge, speedup, str(p["failed"]), full, internal])
    head = ["family", "$N$", "knowledge (ms)", "no knowledge (ms)", "knowledge speed-up",
            "excluded", "\\tool{ltlfsynt} (ms)", "\\tool{ltlfsynt} stages (ms; min--max)"]
    return _tabular(head, rows)


def flagged_verdicts(sweep):
    """Per family group, how many subject verdicts differ from the declared verdict and how many
    have repetitions that disagree: {group: (declared_mismatches, repetition_disagreements)}.
    Reads the sweep's `verdicts` rows; a sweep from before the bench recorded them gives {}."""
    # TODO[#420]: print these in tab:times once that ticket decides what it shows.
    out = defaultdict(lambda: (0, 0))
    for r in sweep.get("verdicts", []):
        d, e = out[family_group(r["family"])]
        out[family_group(r["family"])] = (d + bool(r.get("declared_mismatch")), e + bool(r.get("repetition_disagreement")))
    return dict(out)


def cross_method_disagreements(sweep):
    """Per family group, how many (family, N, realizability) cells have methods that disagree on the verdict:
    {group: count}. Reads the sweep's `cross_method_disagreements` rows; an older sweep gives {}."""
    out = defaultdict(int)
    for d in sweep.get("cross_method_disagreements", []):
        out[family_group(d["family"])] += 1
    return dict(out)


def rq1(sweep):
    """Per family at its own largest N: each variant's median stage sum (min--max over the repetitions)
    with / without knowledge.

    A variant reads `t/o`, `mem` or `fail` (the worst of its cells) when any of the family's cells
    has an unfinished repeat, so a median is always over every cell the family ran. A variant the
    family never ran (no psi_in, so no -as-formula subject), or with an unfinished cell that has no marker,
    reads `n/a`.
    The last column counts the family's ltlfsynt verdicts that differ from its declared verdict, over every N.
    """
    largest = _largest_n(sweep, family_group)
    groups = sorted(largest)

    def at_largest(fam, n):
        return n == largest[family_group(fam)]

    sums = stage_sums(sweep["timings"])
    meds = defaultdict(list)
    for (fam, cell_n, _, subject), rng in sums.items():
        if at_largest(fam, cell_n):
            meds[(family_group(fam), subject)].append(rng)
    markers = sweep_report.cell_markers(sweep["timings"])
    cell_marker = defaultdict(list)
    for (fam, cell_n, _, subject), m in markers.items():
        if at_largest(fam, cell_n):
            cell_marker[(family_group(fam), subject)].append(m)
    cells_ran = defaultdict(int)
    for fam, _, subject in {(r["family"], r["realizable"], r["subject"]) for r in sweep["timings"]
                            if at_largest(r["family"], r["n"])}:
        cells_ran[(family_group(fam), subject)] += 1
    mismatches = defaultdict(int)
    for r in sweep["ltlfsynt"]:
        mismatches[family_group(r["family"])] += bool(r.get("verdict_mismatch"))

    def cell(g, subject):
        if (g, subject) not in cells_ran:
            return "n/a"
        if len(meds[(g, subject)]) < cells_ran[(g, subject)]:
            return sweep_report.worst_marker(cell_marker[(g, subject)]) or "n/a"
        return _fmt_range(_pool(meds[(g, subject)]))

    rows = [[g, f"{largest[g]}"] + [f"{cell(g, k)} / {cell(g, af)}" for _, k, af in RQ1_VARIANTS] + [str(mismatches[g])]
            for g in groups]
    head = ["family", "$N$"] + [name for name, _, _ in RQ1_VARIANTS] + ["\\tool{ltlfsynt} vs declared"]
    return _tabular(head, rows)


def _plot(rows, field):
    """pgfplots series, one per family, of `field` against N; a family with no figure is omitted."""
    lines = []
    for g in sorted(rows):
        points = [(n, r[field]) for n, r in sorted(rows[g].items()) if r.get(field) is not None]
        if points:
            coords = " ".join(f"({n},{v:.4g})" for n, v in points)
            lines.append(f"\\addplot coordinates {{{coords}}};\n\\addlegendentry{{{g}}}")
    return "\n".join(lines) + "\n"


def prune_ratio(sweep):
    """fig:prune: explored product roots of the otf-solve-simp pair, with knowledge over without."""
    rows = defaultdict(dict)
    for (g, n), r in sweep_pairs.build_rows(sweep, SIMP, SIMP_AS_FORMULA).items():
        rows[g][n] = r
    return _plot(rows, "roots")


SPEEDUP_FLOOR_MS = 100.0


def speedup(sweep):
    """fig:speedup: ltlfsynt over the knowledge subject, per family, over every N it ran.

    The ratio is of median stage sums: ltlfsynt's summed `--verbose` stages over the knowledge
    subject's stage sum. The error bar is that ratio at the knowledge side's max and min over the
    repetitions; ltlfsynt's stage sum is recorded as a median only, so it adds no spread.
    A point is drawn only where every cell of the family at that N finished on both sides and the
    faster side's median is at least SPEEDUP_FLOOR_MS.
    """
    ek = defaultdict(list)
    for (fam, n, real, subject), rng in stage_sums(sweep["timings"]).items():
        if subject == SIMP:
            ek[(family_group(fam), n)].append(((fam, n, real), rng))
    cells = defaultdict(int)
    for fam, n, real in {(r["family"], r["n"], r["realizable"]) for r in sweep["timings"]
                         if r["subject"] == SIMP}:
        cells[(family_group(fam), n)] += 1
    lt = {(r["family"], r["n"], r["realizable"]): r["ltlfsynt_internal_ns"] / 1e6
          for r in sweep["ltlfsynt"] if r["status"] == "ok" and r.get("ltlfsynt_internal_ns")}
    lines = []
    for g in sorted({g for g, _ in ek}):
        points = []
        for (grp, n), found in sorted(ek.items()):
            if grp != g or len(found) < cells[(g, n)] or any(key not in lt for key, _ in found):
                continue
            lo, med, hi = _pool(rng for _, rng in found)
            lt_med = statistics.median(lt[key] for key, _ in found)
            if min(lt_med, med) < SPEEDUP_FLOOR_MS:
                continue
            ratio = lt_med / med
            points.append(f"({n},{ratio:.4g}) += (0,{lt_med / lo - ratio:.4g}) -= (0,{ratio - lt_med / hi:.4g})")
        if points:
            lines.append("\\addplot+[error bars/.cd, y dir=both, y explicit] coordinates {"
                         + " ".join(points) + "};\n\\addlegendentry{" + g + "}")
    return "\n".join(lines) + "\n"


def render(sweep):
    return {"rq1.tex": rq1(sweep), "rq2.tex": rq2(sweep),
            "prune-ratio.tex": prune_ratio(sweep), "speedup.tex": speedup(sweep)}


def _header(sweep_path, out_dir):
    return f"% generated by python3 scripts/summary_paper_tables.py {sweep_path} {out_dir}; do not edit\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("sweep")
    ap.add_argument("out_dir")
    args = ap.parse_args(argv)
    with open(args.sweep) as f:
        sweep = json.load(f)
    os.makedirs(args.out_dir, exist_ok=True)
    for name, text in render(sweep).items():
        with open(os.path.join(args.out_dir, name), "w") as out:
            out.write(_header(args.sweep, args.out_dir) + text)


if __name__ == "__main__":
    main()
