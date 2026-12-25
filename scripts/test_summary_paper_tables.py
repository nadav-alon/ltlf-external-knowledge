#!/usr/bin/env python3
"""Unit tests for summary_paper_tables.py, on hand-built sweep JSON. Run by ctest."""
import unittest

import summary_paper_tables as spt
from test_sweep_report import lt, structural, sweep, timing

K, AS_FORMULA = spt.SIMP, spt.SIMP_AS_FORMULA


def hpc_sweep(**kw):
    s = sweep(**kw)
    s["provenance"]["n_max"] = 2
    return s


def lt_row(family, n, real, med, internal):
    return dict(lt(family, n, real, med, med), ltlfsynt_internal_ns=internal)


class Rq2(unittest.TestCase):
    def test_rq2_headers_name_the_sides_as_transducer_and_as_formula(self):
        s = hpc_sweep(
            timings=[timing("zeta", 2, True, K, 2e6, 2e6), timing("zeta", 2, True, AS_FORMULA, 8e6, 8e6)],
            ltlfsynt=[lt_row("zeta", 2, True, 20e6, 5e6)])
        head = spt.rq2(s).splitlines()[2]
        self.assertIn("as transducer (ms) & as formula (ms) & transducer speed-up", head)

    def test_rq2_row_pairs_the_simplified_solves_and_reads_ltlfsynt_full_and_stage_time(self):
        s = hpc_sweep(
            timings=[timing("zeta", 2, True, K, 2e6, 2e6), timing("zeta", 2, True, AS_FORMULA, 8e6, 8e6)],
            ltlfsynt=[lt_row("zeta", 2, True, 20e6, 5e6)])
        row = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row, "zeta & 2 & 2.00 (2.00--2.00) & 8.00 (8.00--8.00) & 4.00$\\times$ & 0 & 20.00 (20.00--20.00) & 5.00 \\\\")

    def test_rq2_sides_carry_the_min_and_max_of_the_stage_sum_over_the_repetitions(self):
        k = timing("zeta", 2, True, K, 1e6, 2e6)
        k["repetition_ns"], k["max_ns"] = [1e6, 2e6, 4e6], 4e6
        s = hpc_sweep(timings=[k, timing("zeta", 2, True, AS_FORMULA, 8e6, 8e6)])
        row = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0].split(" & ")
        self.assertEqual(row[2:5], ["2.00 (1.00--4.00)", "8.00 (8.00--8.00)", "4.00$\\times$"])

    def test_rq2_shows_the_min_and_max_of_ltlfsynts_stage_sums_beside_their_median(self):
        s = hpc_sweep(
            timings=[timing("zeta", 2, True, K, 2e6, 2e6), timing("zeta", 2, True, AS_FORMULA, 8e6, 8e6)],
            ltlfsynt=[dict(lt_row("zeta", 2, True, 20e6, 5e6), ltlfsynt_internal_repetition_ns=[4e6, 5e6, 7e6])])
        row = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0]
        self.assertTrue(row.endswith("& 5.00 (4.00--7.00) \\\\"), row)

    def test_rq2_prints_no_range_for_a_row_missing_the_repetitions_or_when_they_are_all_equal(self):
        timings = [timing("zeta", 2, True, K, 2e6, 2e6), timing("zeta", 2, True, AS_FORMULA, 8e6, 8e6)]
        for reps in (None, [5e6, 5e6, 5e6]):
            row = dict(lt_row("zeta", 2, True, 20e6, 5e6))
            if reps is not None:
                row["ltlfsynt_internal_repetition_ns"] = reps
            line = [l for l in spt.rq2(hpc_sweep(timings=timings, ltlfsynt=[row])).splitlines()
                    if l.startswith("zeta ")][0]
            self.assertTrue(line.endswith("& 5.00 \\\\"), line)

    def test_rq2_prints_no_range_when_only_some_cells_recorded_their_repetitions(self):
        timings = [timing("zeta", 2, True, K, 2e6, 2e6), timing("zeta", 2, False, K, 2e6, 2e6),
                   timing("zeta", 2, True, AS_FORMULA, 8e6, 8e6), timing("zeta", 2, False, AS_FORMULA, 8e6, 8e6)]
        old = lt_row("zeta", 2, True, 20e6, 5e6)
        new = dict(lt_row("zeta", 2, False, 20e6, 5e6), ltlfsynt_internal_repetition_ns=[4e6, 7e6])
        line = [l for l in spt.rq2(hpc_sweep(timings=timings, ltlfsynt=[old, new])).splitlines()
                if l.startswith("zeta ")][0]
        self.assertTrue(line.endswith("& 5.00 \\\\"), line)

    def test_rq2_reads_t_o_and_a_lower_bound_when_the_as_formula_side_never_finishes(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6),
                               timing("zeta", 2, True, AS_FORMULA, 0, None, stage="TIMEOUT")])
        s["provenance"]["timeout_seconds"] = 1
        row = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row.split(" & ")[3:5], ["t/o", "$\\ge$ 1000.00$\\times$"])

    def test_rq2_reads_t_o_for_a_side_with_an_unfinished_cell_not_the_median_of_the_rest(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6), timing("zeta", 2, False, K, 1e6, 1e6),
                               timing("zeta", 2, True, AS_FORMULA, 2e6, 2e6),
                               timing("zeta", 2, False, AS_FORMULA, 0, None, stage="TIMEOUT")],
                      ltlfsynt=[lt_row("zeta", 2, True, 20e6, 5e6),
                                dict(lt_row("zeta", 2, False, 0, 0), status="timeout")])
        s["provenance"]["timeout_seconds"] = 1
        row = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row.split(" & ")[2:], ["1.00 (1.00--1.00)", "t/o", "$\\ge$ 501.00$\\times$", "0", "t/o", "t/o \\\\"])

    def test_rq2_reads_as_formula_t_o_only_when_it_timed_out_where_the_knowledge_side_is_partial(self):
        def row(as_formula_true):
            s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6),
                                   timing("zeta", 2, False, K, 0, None, stage="TIMEOUT"),
                                   timing("zeta", 2, False, AS_FORMULA, 3e6, 3e6), as_formula_true])
            return [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0].split(" & ")[2:5]
        self.assertEqual(row(timing("zeta", 2, True, AS_FORMULA, 0, None, stage="TIMEOUT")), ["t/o", "t/o", "n/a"])
        self.assertEqual(row(timing("zeta", 2, True, AS_FORMULA, 2e6, 2e6)), ["t/o", "n/a", "n/a"])

    def test_rq2_reads_mem_or_fail_for_a_failed_as_formula_cell_and_excludes_it_from_the_speedup(self):
        def row(stage):
            s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6), timing("zeta", 2, False, K, 1e6, 1e6),
                                   timing("zeta", 2, True, AS_FORMULA, 4e6, 4e6),
                                   timing("zeta", 2, False, AS_FORMULA, 0, None, stage=stage)])
            return [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0].split(" & ")[2:6]
        self.assertEqual(row("FAILED_mem"), ["1.00 (1.00--1.00)", "mem", "4.00$\\times$", "1"])
        self.assertEqual(row("FAILED_exit_1"), ["1.00 (1.00--1.00)", "fail", "4.00$\\times$", "1"])

    def test_rq2_shows_the_worst_marker_and_a_bound_over_the_timed_out_cells_only(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6), timing("zeta", 2, False, K, 1e6, 1e6),
                               timing("zeta", 2, True, AS_FORMULA, 0, None, stage="TIMEOUT"),
                               timing("zeta", 2, False, AS_FORMULA, 0, None, stage="FAILED_mem")])
        s["provenance"]["timeout_seconds"] = 1
        row = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0].split(" & ")
        self.assertEqual(row[3:6], ["mem", "$\\ge$ 1000.00$\\times$", "1"])

    def test_rq2_reads_the_knowledge_side_marker_when_it_failed(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, K, 0, None, stage="FAILED_mem"),
                               timing("zeta", 2, True, AS_FORMULA, 4e6, 4e6)])
        row = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")][0].split(" & ")
        self.assertEqual(row[2:5], ["mem", "n/a", "n/a"])

    def test_rq2_lists_each_slippery_arm_on_its_own_row(self):
        s = hpc_sweep(timings=[timing(f, 2, True, k, 2e6, 2e6) for f in ("slippery-binary", "slippery-onehot")
                               for k in (K, AS_FORMULA)])
        rows = [l.split(" & ")[0] for l in spt.rq2(s).splitlines()]
        self.assertIn("slippery-binary", rows)
        self.assertIn("slippery-onehot", rows)

    def test_rq2_ignores_every_n_but_the_familys_largest(self):
        s = hpc_sweep(timings=[timing("zeta", n, True, k, 2e6 * n, 2e6 * n) for n in (1, 2) for k in (K, AS_FORMULA)])
        rows = [l for l in spt.rq2(s).splitlines() if l.startswith("zeta ")]
        self.assertEqual(len(rows), 1)
        self.assertTrue(rows[0].startswith("zeta & 2 &"))

    def test_rq2_reads_each_family_at_its_own_largest_n_of_a_merged_per_n_sweep(self):
        s = hpc_sweep(timings=[timing(f, n, True, k, 2e6, 2e6) for f, top in (("zeta", 2), ("eta", 4))
                               for n in range(2, top + 1) for k in (K, AS_FORMULA)])
        rows = {l.split(" & ")[0]: l.split(" & ")[1] for l in spt.rq2(s).splitlines() if " & " in l}
        self.assertEqual((rows["zeta"], rows["eta"]), ("2", "4"))


class Rq1(unittest.TestCase):
    def test_rq1_row_lists_every_variant_as_knowledge_over_as_formula_at_the_largest_n(self):
        s = hpc_sweep(timings=[
            timing("zeta", 2, True, "nfa-product", 3e6, 3e6), timing("zeta", 2, True, "nfa-product-as-formula", 6e6, 6e6),
            timing("zeta", 1, True, "nfa-product", 9e6, 9e6)])
        row = [l for l in spt.rq1(s).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row.split(" & ")[3], "3.00 (3.00--3.00) / 6.00 (6.00--6.00)")

    def test_rq1_reads_each_family_at_its_own_largest_n(self):
        s = hpc_sweep(timings=[
            timing("zeta", 2, True, "nfa-product", 3e6, 3e6), timing("eta", 2, True, "nfa-product", 9e6, 9e6),
            timing("eta", 4, True, "nfa-product", 5e6, 5e6)])
        rows = {l.split(" & ")[0]: l.split(" & ")[3] for l in spt.rq1(s).splitlines() if " & " in l}
        self.assertEqual((rows["zeta"], rows["eta"]), ("3.00 (3.00--3.00) / n/a", "5.00 (5.00--5.00) / n/a"))

    def test_rq1_cell_is_the_median_stage_sum_with_its_min_and_max_over_the_repetitions(self):
        t = timing("zeta", 2, True, "nfa-product", 2e6, 3e6)
        t["repetition_ns"], t["max_ns"] = [2e6, 3e6, 5e6], 5e6
        row = [l for l in spt.rq1(hpc_sweep(timings=[t])).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row.split(" & ")[3], "3.00 (2.00--5.00) / n/a")

    def test_rq1_names_the_largest_n_of_each_family_in_its_own_column(self):
        s = hpc_sweep(timings=[timing("zeta", n, True, K, 1e6, 1e6) for n in (1, 3)])
        rows = [l.split(" & ")[:2] for l in spt.rq1(s).splitlines()]
        self.assertIn(["zeta", "3"], rows)

    def test_rq1_reads_t_o_for_a_variant_with_no_finished_cell(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, "dfa-product", 0, None, stage="TIMEOUT")])
        row = [l for l in spt.rq1(s).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row.split(" & ")[2], "t/o / n/a")

    def test_rq1_reads_t_o_when_only_some_of_a_variants_cells_finished(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, "dfa-product", 3e6, 3e6),
                               timing("zeta", 2, False, "dfa-product", 0, None, stage="TIMEOUT")])
        row = [l for l in spt.rq1(s).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row.split(" & ")[2], "t/o / n/a")

    def test_rq1_reads_mem_and_fail_and_the_worst_of_several_cells(self):
        def cell(*stages):
            s = hpc_sweep(timings=[timing("zeta", 2, bool(i), "dfa-product", 0, None, stage=st)
                                   for i, st in enumerate(stages)])
            return [l for l in spt.rq1(s).splitlines() if l.startswith("zeta ")][0].split(" & ")[2]
        self.assertEqual(cell("FAILED_mem"), "mem / n/a")
        self.assertEqual(cell("FAILED_exit_1"), "fail / n/a")
        self.assertEqual(cell("TIMEOUT", "FAILED_mem"), "mem / n/a")
        self.assertEqual(cell("FAILED_mem", "FAILED_exit_1"), "fail / n/a")
        self.assertEqual(cell("TIMEOUT", "TIMEOUT"), "t/o / n/a")

    def test_rq1_reads_n_a_for_a_variant_the_family_never_ran(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, "dfa-product", 3e6, 3e6)])
        row = [l for l in spt.rq1(s).splitlines() if l.startswith("zeta ")][0]
        self.assertEqual(row.split(" & ")[2], "3.00 (3.00--3.00) / n/a")

    def test_rq1_counts_a_familys_verdict_mismatches(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6)],
                      ltlfsynt=[dict(lt_row("zeta", 1, True, 1e6, 1e6), verdict_mismatch=True),
                                dict(lt_row("zeta", 2, True, 1e6, 1e6), verdict_mismatch=False)])
        row = [l for l in spt.rq1(s).splitlines() if l.startswith("zeta ")][0]
        self.assertTrue(row.endswith("& 1 \\\\"))

    def test_flagged_verdicts_count_per_family_group_and_leave_rq1_unchanged(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6)])
        before = spt.rq1(s)
        row = {"family": "zeta", "n": 2, "realizable": True, "subject": K, "verdict": "REALIZABLE",
               "declared_verdict": "REALIZABLE", "declared_mismatch": False, "repetition_disagreement": False}
        s["verdicts"] = [row, dict(row, declared_mismatch=True), dict(row, repetition_disagreement=True, verdict=None)]
        self.assertEqual(spt.flagged_verdicts(s), {"zeta": (1, 1)})
        self.assertEqual(spt.rq1(s), before)
        self.assertEqual(spt.flagged_verdicts(hpc_sweep()), {})
        s["cross_method_disagreements"] = [{"family": "zeta", "n": 2, "realizable": True,
                                            "realizable_by": ["a"], "unrealizable_by": ["b"]}]
        self.assertEqual(spt.cross_method_disagreements(s), {"zeta": 1})
        self.assertEqual(spt.rq1(s), before)
        self.assertEqual(spt.cross_method_disagreements(hpc_sweep()), {})

    def test_rq1_last_column_is_headed_by_what_it_counts(self):
        s = hpc_sweep(timings=[timing("zeta", 2, True, K, 1e6, 1e6)])
        header = [l for l in spt.rq1(s).splitlines() if l.startswith("family ")][0]
        self.assertTrue(header.endswith("& \\tool{ltlfsynt} vs declared \\\\"))


class Figures(unittest.TestCase):
    def test_speedup_point_is_the_ratio_of_median_stage_sums_with_a_min_max_bar(self):
        k = timing("zeta", 1, True, K, 100e6, 200e6)
        k["repetition_ns"], k["max_ns"] = [100e6, 200e6, 400e6], 400e6
        s = hpc_sweep(timings=[k], ltlfsynt=[lt_row("zeta", 1, True, 1e9, 800e6)])
        self.assertEqual(spt.speedup(s).splitlines()[0],
                         "\\addplot+[error bars/.cd, y dir=both, y explicit] coordinates "
                         "{(1,4) += (0,4) -= (0,2)};")

    def test_speedup_draws_a_point_only_where_the_faster_sides_median_is_at_least_100_ms(self):
        def series(k_ms, lt_ms):
            s = hpc_sweep(timings=[timing("zeta", 1, True, K, k_ms * 1e6, k_ms * 1e6)],
                          ltlfsynt=[lt_row("zeta", 1, True, lt_ms * 1e6, lt_ms * 1e6)])
            return spt.speedup(s).strip()
        self.assertEqual(series(99, 500), "")
        self.assertEqual(series(500, 99), "")
        self.assertIn("(1,", series(100, 500))
        self.assertIn("(1,", series(500, 100))

    def test_prune_series_is_the_explored_roots_of_the_simplified_pair_not_the_explicit_product(self):
        s = hpc_sweep(timings=[timing("zeta", 1, True, K, 1e6, 1e6), timing("zeta", 1, True, AS_FORMULA, 1e6, 1e6)],
                      structural_rows=[structural("zeta", 1, True, K, 3, "product_mtdfa_roots"),
                                       structural("zeta", 1, True, AS_FORMULA, 12, "product_mtdfa_roots")])
        self.assertEqual(spt.prune_ratio(s).splitlines()[0], "\\addplot coordinates {(1,0.25)};")

    def test_speedup_series_omits_an_n_where_a_cell_timed_out(self):
        s = hpc_sweep(
            timings=[timing("zeta", 1, True, K, 200e6, 200e6), timing("zeta", 2, True, K, 200e6, 200e6),
                     timing("zeta", 2, False, K, 200e6, 200e6)],
            ltlfsynt=[lt_row("zeta", 1, True, 1e9, 1e9), lt_row("zeta", 2, True, 1e9, 1e9),
                      dict(lt_row("zeta", 2, False, 0, 0), status="timeout")])
        line = spt.speedup(s).splitlines()[0]
        self.assertIn("(1,5)", line)
        self.assertNotIn("(2,", line)

    def test_a_family_with_no_figure_has_no_series(self):
        s = hpc_sweep(timings=[timing("zeta", 1, True, K, 2e6, 2e6)])
        self.assertEqual(spt.speedup(s), "\n")


class Header(unittest.TestCase):
    def test_every_generated_file_names_the_sweep_json_it_was_drawn_from(self):
        import json, os, tempfile
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
            src = os.path.join(d, "race.json")
            with open(src, "w") as f:
                json.dump(hpc_sweep(timings=[timing("zeta", 1, True, K, 1e6, 1e6)]), f)
            spt.main([src, d])
            for name in ("rq1.tex", "rq2.tex", "speedup.tex", "prune-ratio.tex"):
                with open(os.path.join(d, name)) as f:
                    self.assertIn(src, f.readline())


if __name__ == "__main__":
    unittest.main()
