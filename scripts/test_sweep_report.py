#!/usr/bin/env python3
"""Unit tests for sweep_report.py, on hand-built sweep JSON. Run by ctest."""
import unittest

import sweep_report as sr


def timing(family, n, real, subject, ns, med, stage="wall_total"):
    return {"family": family, "n": n, "realizable": real, "subject": subject,
            "stage": stage, "ns": ns, "median_ns": med, "timed_out": False,
            "max_ns": None if med is None else max(med, ns),
            "repetition_ns": [] if med is None else [ns, med, max(med, ns)]}


def structural(family, n, real, subject, value, metric="product_states"):
    return {"family": family, "n": n, "realizable": real, "subject": subject,
            "metric": metric, "value": value}


# One cell: raw as-formula product ratio 7/2, minimized 3/2.
_RAW_AND_MINIMIZED = [
    structural("fam", 2, True, sr.EK_PRODUCT, 7),
    structural("fam", 2, True, sr.EK_AS_FORMULA, 2),
    structural("fam", 2, True, sr.EK_PRODUCT, 3, sr.PRODUCT_STATES_MIN),
    structural("fam", 2, True, sr.EK_AS_FORMULA, 2, sr.PRODUCT_STATES_MIN)]


def lt(family, n, real, ns, med, status="ok"):
    return {"family": family, "n": n, "realizable": real, "status": status,
            "ltlfsynt_ns": ns, "ltlfsynt_median_ns": med,
            "ltlfsynt_max_ns": None if med is None else max(med, ns),
            "ltlfsynt_repetition_ns": [] if med is None else [ns, med, max(med, ns)]}


def sweep(timings=(), structural_rows=(), ltlfsynt=()):
    return {"provenance": {"cmake_build_type": "Release", "spot_version": "2.15.1",
                           "repo_commit": "abcdef0123", "repeat": 3,
                           "timeout_seconds": 20, "stopped_early": False,
                           "verdict_mismatch_count": 0},
            "timings": list(timings), "structural": list(structural_rows),
            "ltlfsynt": list(ltlfsynt)}


EK = sr.EK_SUBJECT


def vrow(subject, verdict, declared="REALIZABLE", **flags):
    return dict({"family": "f", "n": 3, "realizable": True, "subject": subject, "verdict": verdict,
                 "declared_verdict": declared, "declared_mismatch": False, "repetition_disagreement": False}, **flags)


class VerdictFlags(unittest.TestCase):
    def test_a_sweep_without_verdicts_adds_no_lines(self):
        self.assertEqual(sr.verdict_lines(sweep()), [])
        self.assertNotIn("subject verdicts", sr.render(sweep()))

    def test_counts_and_every_verdict_row_are_listed_with_clean_rows_unflagged(self):
        s = sweep()
        s["provenance"].update(declared_verdict_mismatch_count=1, cross_method_disagreement_count=1,
                               repetition_disagreement_count=1)
        s["verdicts"] = [vrow("good", "REALIZABLE"),
                         vrow("bad", "UNREALIZABLE", declared_mismatch=True),
                         vrow("flaky", None, repetition_disagreement=True)]
        s["cross_method_disagreements"] = [{"family": "f", "n": 3, "realizable": True,
                                            "realizable_by": ["a"], "unrealizable_by": ["b"]}]
        text = sr.render(s)
        self.assertIn("- subject verdicts differing from the declared verdict: 1", text)
        self.assertIn("- subject verdicts cross-method disagreements: 1", text)
        self.assertIn("- subject verdicts repetition disagreements: 1", text)
        self.assertIn("`bad`: verdict UNREALIZABLE, declared REALIZABLE; differs from declared", text)
        self.assertIn("`flaky`: verdict none, declared REALIZABLE; repetitions disagree", text)
        self.assertIn("realizable by a; unrealizable by b", text)
        self.assertIn("`good`: verdict REALIZABLE, declared REALIZABLE; no flags", text)


class Markers(unittest.TestCase):
    def marker(self, stage, **kw):
        return sr.row_marker(dict(timing("f", 1, True, EK, 0, None, stage=stage), **kw))

    def test_a_timeout_row_and_a_partial_timeout_row_are_t_o(self):
        self.assertEqual(self.marker("TIMEOUT"), "t/o")
        self.assertEqual(self.marker("PARTIAL_TIMEOUT_2_of_5"), "t/o")

    def test_failed_mem_is_mem(self):
        self.assertEqual(self.marker("FAILED_mem"), "mem")

    def test_any_other_failed_row_including_the_old_exit_1_is_fail(self):
        self.assertEqual(self.marker("FAILED_exit_1"), "fail")
        self.assertEqual(self.marker("FAILED_signal_11"), "fail")

    def test_a_partial_failure_is_fail_unless_its_message_classifies_it_as_mem(self):
        self.assertEqual(self.marker("PARTIAL_FAILED_1_of_5"), "fail")
        self.assertEqual(self.marker("PARTIAL_FAILED_1_of_5", failure_message="std::bad_alloc"), "mem")
        self.assertEqual(self.marker("PARTIAL_FAILED_1_of_5", failure_message="exit 1"), "fail")

    def test_a_measurement_row_has_no_marker(self):
        self.assertIsNone(self.marker("wall_total"))

    def test_a_cell_shows_the_worst_marker_fail_over_mem_over_t_o(self):
        self.assertEqual(sr.worst_marker(["t/o", "mem", None]), "mem")
        self.assertEqual(sr.worst_marker(["mem", "fail", "t/o"]), "fail")
        self.assertIsNone(sr.worst_marker([None]))
        got = sr.cell_markers([timing("f", 1, True, EK, 0, None, stage="TIMEOUT"),
                               timing("f", 1, True, EK, 0, None, stage="FAILED_mem")])
        self.assertEqual(got, {("f", 1, True, EK): "mem"})


class MarkersInReport(unittest.TestCase):
    def test_the_report_counts_ek_cells_without_a_figure_by_marker(self):
        s = sweep(timings=[timing("fam", 2, True, EK, 0, None, stage="TIMEOUT"),
                           timing("fam", 2, False, EK, 0, None, stage="FAILED_mem")])
        self.assertEqual(sr.build_rows(s)["fam"][2]["ek_unfinished"], "1 mem, 1 t/o")
        md = sr.render(s)
        self.assertIn("| EK unfinished |", md)
        self.assertIn("`t/o` timed out (20 s), `mem` ran out of memory, `fail` crashed", md)

    def test_an_unknown_cell_is_unk_apart_from_the_failures_and_has_no_figure(self):
        s = sweep(timings=[timing("fam", 2, True, EK, 10, 10), timing("fam", 2, False, EK, 10, 10),
                           timing("fam", 3, True, EK, 0, None, stage="FAILED_fail")])
        s["verdicts"] = [{"family": "fam", "n": 2, "realizable": True, "subject": EK, "verdict": None,
                          "declared_verdict": "REALIZABLE", "declared_mismatch": False,
                          "repetition_disagreement": False, "outcome": "unknown",
                          "unknown_reason": "gate_failed", "had_conflict": True}]
        rows = sr.build_rows(s)["fam"]
        self.assertEqual(rows[2]["ek_unfinished"], "1 unk")
        self.assertEqual(rows[2]["cells"], 1)
        self.assertEqual(rows[3]["ek_unfinished"], "1 fail")
        text = sr.render(s)
        self.assertIn("`unk` gave no verdict", text)
        self.assertIn("verdict none, declared REALIZABLE; unk (gate_failed), conflict", text)

    def test_unk_ranks_below_every_failure(self):
        self.assertEqual(sr.worst_marker(["unk", "t/o"]), "t/o")
        self.assertEqual(sr.worst_marker(["unk"]), "unk")

    def test_a_cell_that_finished_has_no_unfinished_note(self):
        s = sweep(timings=[timing("fam", 2, True, EK, 10, 10)])
        self.assertEqual(sr.build_rows(s)["fam"][2]["ek_unfinished"], "-")


class SweepReport(unittest.TestCase):
    def test_every_slippery_arm_is_one_family(self):
        rows = sr.build_rows(sweep(
            timings=[timing("slippery-binary", 2, True, EK, 10, 10),
                     timing("slippery-onehot", 2, True, EK, 10, 10),
                     timing("slippery-binary-compact", 2, True, EK, 10, 10)]))
        self.assertEqual(list(rows), ["slippery"])
        self.assertEqual(rows["slippery"][2]["cells"], 3)

    def test_speedup_is_the_ltlfsynt_median_over_the_ek_median(self):
        rows = sr.build_rows(sweep(
            timings=[timing("cons-prunes", 2, True, EK, 90, 100)],
            ltlfsynt=[lt("cons-prunes", 2, True, 400, 500)]))
        self.assertEqual(rows["cons-prunes"][2]["speedup_med"], 5.0)
        self.assertAlmostEqual(rows["cons-prunes"][2]["speedup_min"], 400 / 90)

    def test_a_family_figure_is_the_median_over_its_cells(self):
        rows = sr.build_rows(sweep(
            timings=[timing("slippery-binary", 2, True, EK, 1, 100),
                     timing("slippery-onehot", 2, True, EK, 1, 100),
                     timing("slippery-binary-compact", 2, True, EK, 1, 100)],
            ltlfsynt=[lt("slippery-binary", 2, True, 1, 200),
                      lt("slippery-onehot", 2, True, 1, 400),
                      lt("slippery-binary-compact", 2, True, 1, 1000)]))
        self.assertEqual(rows["slippery"][2]["speedup_med"], 4.0)

    def test_prune_ratio_is_knowledge_product_over_the_unpruned_product(self):
        rows = sr.build_rows(sweep(
            timings=[timing("cons-prunes", 3, True, EK, 1, 1)],
            structural_rows=[structural("cons-prunes", 3, True, sr.EK_PRODUCT, 5),
                             structural("cons-prunes", 3, True, sr.EK_UNPRUNED, 10),
                             structural("cons-prunes", 3, True, sr.EK_AS_FORMULA, 4)]))
        self.assertEqual(rows["cons-prunes"][3]["prune"], 0.5)
        self.assertEqual(rows["cons-prunes"][3]["prune_as_formula"], 1.25)

    def test_minimized_as_formula_ratio_is_the_as_formula_ratio_over_the_minimized_counts(self):
        rows = sr.build_rows(sweep(
            timings=[timing("fam", 2, True, EK, 1, 1)],
            structural_rows=_RAW_AND_MINIMIZED))
        self.assertEqual(rows["fam"][2]["prune_as_formula"], 3.5)
        self.assertEqual(rows["fam"][2]["as_formula_ratio_min"], 1.5)

    def test_minimized_ratio_is_n_a_without_the_minimized_counts(self):
        rows = sr.build_rows(sweep(
            timings=[timing("fam", 2, True, EK, 1, 1)],
            structural_rows=[structural("fam", 2, True, sr.EK_PRODUCT, 7),
                             structural("fam", 2, True, sr.EK_AS_FORMULA, 2)]))
        self.assertIsNone(rows["fam"][2].get("as_formula_ratio_min"))

    def test_the_table_prints_the_minimized_ratio_beside_the_raw_one(self):
        out = sr.render(sweep(
            timings=[timing("fam", 2, True, EK, 1, 1)],
            structural_rows=_RAW_AND_MINIMIZED))
        self.assertIn("| as-formula product ratio | minimized as-formula product ratio |", out)
        self.assertIn("| 3.500 | 1.500 |", out)

    def test_the_header_says_ltlfsynt_runs_as_full_synthesis(self):
        header = sr.render(sweep()).split("## ")[0]
        self.assertIn("run as full synthesis", header)

    def test_the_header_defines_the_minimized_ratio_and_its_sink_treatment(self):
        header = sr.render(sweep()).split("## ")[0]
        self.assertIn("minimized as-formula product ratio", header)
        self.assertIn("completion sink is counted on neither side", header)

    def test_a_timed_out_ek_cell_is_not_a_finished_cell(self):
        rows = sr.build_rows(sweep(
            timings=[timing("f", 2, True, EK, 1, 1),
                     timing("f", 3, True, EK, 20 * 10**9, None, stage="TIMEOUT")],
            ltlfsynt=[lt("f", 2, True, 1, 1), lt("f", 3, True, 1, 1)]))
        self.assertIsNone(rows["f"][3].get("speedup_med"))

    def test_headline_is_the_largest_n_that_finished_on_both_sides(self):
        out = sr.render(sweep(
            timings=[timing("f", 2, True, EK, 1, 100), timing("f", 3, True, EK, 1, 100),
                     timing("f", 4, True, EK, 1, 100)],
            ltlfsynt=[lt("f", 2, True, 1, 300), lt("f", 3, True, 1, 700),
                      lt("f", 4, True, 1, 0, status="timeout")]))
        self.assertIn("(N=3, 1 of 1 cells): 7.00x", out)
        self.assertIn("ltlfsynt timed out (20 s) at N=4 in 1 of 1 cells", out)
        self.assertIn("speedup at least 200000000.00x", out)

    def test_a_partially_timed_out_ek_cell_is_left_out(self):
        rows = sr.build_rows(sweep(
            timings=[timing("f", 2, True, EK, 1, 1),
                     timing("f", 2, True, EK, 0, None, stage="PARTIAL_TIMEOUT_4_of_5"),
                     timing("f", 2, False, EK, 1, 100)],
            ltlfsynt=[lt("f", 2, True, 1, 1), lt("f", 2, False, 1, 500)]))
        self.assertEqual(rows["f"][2]["cells"], 1)
        self.assertEqual(rows["f"][2]["speedup_med"], 5.0)

    def test_a_partially_timed_out_ltlfsynt_cell_is_left_out(self):
        rows = sr.build_rows(sweep(
            timings=[timing("f", 2, True, EK, 1, 100)],
            ltlfsynt=[lt("f", 2, True, 1, 1, status="partial_timeout")]))
        self.assertIsNone(rows["f"][2].get("speedup_med"))

    def test_headline_prefers_the_largest_n_with_every_cell_finished(self):
        out = sr.render(sweep(
            timings=[timing("f", 2, True, EK, 1, 100), timing("f", 2, False, EK, 1, 100),
                     timing("f", 3, True, EK, 1, 100), timing("f", 3, False, EK, 1, 100)],
            ltlfsynt=[lt("f", 2, True, 1, 300), lt("f", 2, False, 1, 300),
                      lt("f", 3, True, 1, 900)]))
        self.assertIn("(N=2, 2 of 2 cells): 3.00x", out)

    def test_headline_names_the_cell_count_when_no_n_is_complete(self):
        out = sr.render(sweep(
            timings=[timing("f", 3, True, EK, 1, 100), timing("f", 3, False, EK, 1, 100)],
            ltlfsynt=[lt("f", 3, True, 1, 900)]))
        self.assertIn("(N=3, 1 of 2 cells): 9.00x", out)

    def test_an_ltlfsynt_error_cell_gets_a_note_naming_n_and_the_count(self):
        out = sr.render(sweep(
            timings=[timing("f", 2, True, EK, 1, 100), timing("f", 2, False, EK, 1, 100)],
            ltlfsynt=[lt("f", 2, True, 1, 300), lt("f", 2, False, 0, None, status="error")]))
        self.assertIn("ltlfsynt errored at N=2 in 1 of 2 cells", out)

    def test_the_table_shows_how_many_cells_raced_on_both_sides(self):
        out = sr.render(sweep(
            timings=[timing("f", 2, True, EK, 1, 100), timing("f", 2, False, EK, 1, 100)],
            ltlfsynt=[lt("f", 2, True, 1, 300), lt("f", 2, False, 0, None, status="error")]))
        self.assertIn("| N | cells | raced |", out)
        self.assertIn("| 2 | 2 | 1 |", out)

    def test_headline_says_why_it_stopped_at_that_n(self):
        out = sr.render(sweep(
            timings=[timing("f", n, r, EK, 1, 100) for n in (4, 5) for r in (True, False)],
            ltlfsynt=[lt("f", 4, True, 1, 300), lt("f", 4, False, 1, 300),
                      lt("f", 5, True, 1, 300), lt("f", 5, False, 0, None, status="error")]))
        self.assertIn("(N=4, 2 of 2 cells): 3.00x (median); stops at N=4 because "
                      "N=5 has 1 ltlfsynt error.", out)

    def test_an_error_below_a_complete_headline_n_is_not_called_every_cell(self):
        out = sr.render(sweep(
            timings=[timing("f", n, r, EK, 1, 100) for n in (2, 3) for r in (True, False)],
            ltlfsynt=[lt("f", 2, True, 1, 300), lt("f", 2, False, 0, None, status="error"),
                      lt("f", 3, True, 1, 300), lt("f", 3, False, 1, 300)]))
        self.assertIn("(N=3, 2 of 2 cells): 3.00x (median); every cell at N=3 finished.", out)

    def test_headline_calls_the_last_n_partial_when_no_n_is_complete(self):
        out = sr.render(sweep(
            timings=[timing("f", 3, True, EK, 1, 100), timing("f", 3, False, EK, 1, 100)],
            ltlfsynt=[lt("f", 3, True, 1, 900), lt("f", 3, False, 0, None, status="error")]))
        self.assertIn("(N=3, 1 of 2 cells): 9.00x (median); partial: N=3 has 1 ltlfsynt error.", out)

    def test_an_ltlfsynt_timeout_is_named_even_when_ek_did_not_finish(self):
        out = sr.render(sweep(
            timings=[timing("f", 2, True, EK, 1, 100),
                     timing("f", 2, False, EK, 0, None, stage="TIMEOUT")],
            ltlfsynt=[lt("f", 2, True, 1, 300), lt("f", 2, False, 0, None, status="timeout")]))
        self.assertIn("partial: N=2 has 1 ltlfsynt timeout.", out)

    def test_headline_says_every_cell_finished_when_nothing_was_lost(self):
        out = sr.render(sweep(timings=[timing("f", 2, True, EK, 1, 100)],
                              ltlfsynt=[lt("f", 2, True, 1, 300)]))
        self.assertIn("3.00x (median); every cell finished.", out)

    def test_a_stopped_early_sweep_is_flagged_at_the_top(self):
        s = sweep(timings=[timing("f", 2, True, EK, 1, 1)])
        s["provenance"]["stopped_early"] = True
        self.assertIn("STOPPED EARLY", sr.render(s).splitlines()[2])

    def test_a_family_ltlfsynt_cannot_encode_says_so_instead_of_a_speedup(self):
        out = sr.render(sweep(timings=[timing("knowledge-chain", 2, True, EK, 1, 1)],
                              ltlfsynt=[lt("knowledge-chain", 2, True, None, None,
                                           status="n/a -- by expressibility")]))
        self.assertIn("Not raced against ltlfsynt: the family declares no psi_in", out)
        self.assertIn("EK finished 1 of 1 cells", out)

    def test_a_raced_family_with_no_cell_finished_on_both_sides_does_not_blame_psi_in(self):
        out = sr.render(sweep(timings=[timing("f", 2, True, EK, 1, 1)],
                              ltlfsynt=[lt("f", 2, True, None, None, status="timeout")]))
        self.assertIn("No speedup over ltlfsynt: no cell finished on both sides.", out)
        self.assertNotIn("psi_in, so", out)

    def test_a_partially_timed_out_as_formula_cell_enters_the_in_process_lower_bound(self):
        rows = sr.build_rows(sweep(timings=[
            timing("f", 2, True, EK, 1, 1e9),
            timing("f", 2, True, sr.OTF_AS_FORMULA, 0, None, stage="PARTIAL_TIMEOUT_3_of_5")]))
        self.assertEqual(rows["f"][2]["as_formula_bounded"], 1)

    def test_in_process_speedup_is_the_as_formula_median_over_the_ek_median(self):
        rows = sr.build_rows(sweep(timings=[
            timing("f", 2, True, EK, 1, 4), timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 10)]))
        self.assertEqual(rows["f"][2]["inproc_speedup"], 10 / 4)

    def test_in_process_speedup_and_roots_ratio_ignore_the_subject_flag(self):
        s = sweep(
            timings=[timing("f", 2, True, EK, 1, 4), timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 10),
                     timing("f", 2, True, "mtdfa-product", 1, 99)],
            structural_rows=[structural("f", 2, True, EK, 9, sr.PRODUCT_MTDFA_ROOTS),
                             structural("f", 2, True, sr.OTF_AS_FORMULA, 4, sr.PRODUCT_MTDFA_ROOTS),
                             structural("f", 2, True, "mtdfa-product", 7, sr.PRODUCT_MTDFA_ROOTS)])
        self.assertEqual(sr.build_rows(s, "mtdfa-product")["f"][2]["inproc_speedup"], 10 / 4)
        self.assertEqual(sr.build_rows(s, "mtdfa-product")["f"][2]["roots_ratio"], 9 / 4)

    def test_in_process_speedup_is_n_a_without_the_as_formula_subject(self):
        s = sweep(timings=[timing("f", 2, True, EK, 1, 4)])
        self.assertIsNone(sr.build_rows(s)["f"][2].get("inproc_speedup"))
        row = [l for l in sr.render(s).splitlines() if l.startswith("| 2 |")][0]
        self.assertTrue(row.endswith("| n/a | n/a |"), row)

    def test_a_timed_out_as_formula_cell_has_no_in_process_speedup(self):
        for stage in ("TIMEOUT", "PARTIAL_TIMEOUT_wall_total", "FAILED_x"):
            rows = sr.build_rows(sweep(timings=[
                timing("f", 2, True, EK, 1, 4),
                timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 10, stage=stage)]))
            self.assertIsNone(rows["f"][2].get("inproc_speedup"), stage)

    def test_a_timed_out_as_formula_cell_where_ek_finished_gives_a_lower_bound_note(self):
        out = sr.render(sweep(timings=[
            timing("f", 2, True, EK, 1, 4), timing("f", 2, True, sr.OTF_AS_FORMULA, 0, None, stage="TIMEOUT"),
            timing("f", 2, False, EK, 1, 4), timing("f", 2, False, sr.OTF_AS_FORMULA, 1, 10)]))
        self.assertIn("otf-mtdfa-product-as-formula timed out (20 s) at N=2 in 1 of 2 cells where "
                      "otf-mtdfa-product finished: in-process speedup at least ", out)

    def test_no_lower_bound_note_when_the_as_formula_cell_finished(self):
        out = sr.render(sweep(timings=[
            timing("f", 2, True, EK, 1, 4), timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 10)]))
        self.assertNotIn("in-process speedup at least", out)

    def test_a_timed_out_ek_cell_has_no_in_process_speedup(self):
        rows = sr.build_rows(sweep(timings=[
            timing("f", 2, True, EK, 1, 4, stage="TIMEOUT"),
            timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 10)]))
        self.assertIsNone(rows["f"][2].get("inproc_speedup"))

    def test_explored_roots_ratio_is_ek_roots_over_as_formula_roots(self):
        rows = sr.build_rows(sweep(
            timings=[timing("f", 2, True, EK, 1, 1), timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 1)],
            structural_rows=[
                structural("f", 2, True, EK, 9, sr.PRODUCT_MTDFA_ROOTS),
                structural("f", 2, True, sr.OTF_AS_FORMULA, 4, sr.PRODUCT_MTDFA_ROOTS)]))
        self.assertEqual(rows["f"][2]["roots_ratio"], 9 / 4)

    def test_explored_roots_ratio_leaves_out_a_cell_that_did_not_finish(self):
        for ek_stage, as_formula_stage in (("TIMEOUT", "wall_total"), ("wall_total", "TIMEOUT")):
            rows = sr.build_rows(sweep(
                timings=[timing("f", 2, True, EK, 1, 1, stage=ek_stage),
                         timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 1, stage=as_formula_stage)],
                structural_rows=[
                    structural("f", 2, True, EK, 9, sr.PRODUCT_MTDFA_ROOTS),
                    structural("f", 2, True, sr.OTF_AS_FORMULA, 4, sr.PRODUCT_MTDFA_ROOTS)]))
            self.assertIsNone(rows["f"][2].get("roots_ratio"), (ek_stage, as_formula_stage))

    def test_explored_roots_ratio_is_n_a_without_the_as_formula_roots(self):
        rows = sr.build_rows(sweep(
            timings=[timing("f", 2, True, EK, 1, 1), timing("f", 2, True, sr.OTF_AS_FORMULA, 1, 1)],
            structural_rows=[structural("f", 2, True, EK, 9, sr.PRODUCT_MTDFA_ROOTS)]))
        self.assertIsNone(rows["f"][2].get("roots_ratio"))

    def test_the_table_has_both_new_columns_and_the_header_defines_them(self):
        out = sr.render(sweep(timings=[timing("f", 2, True, EK, 1, 1)]))
        self.assertIn("| in-process speedup | explored-roots ratio |", out)
        self.assertIn("- in-process speedup:", out)
        self.assertIn("- explored-roots ratio:", out)


def lt_verbose(family, n, real, internal, status="ok"):
    return lt(family, n, real, 400, 500, status) | {
        "ltlfsynt_internal_ns": internal}


class LtlfsyntVerboseColumns(unittest.TestCase):
    def test_internal_speedup_is_the_internal_time_over_the_ek_median(self):
        rows = sr.build_rows(sweep(
            timings=[timing("fam", 2, True, EK, 90, 100)],
            ltlfsynt=[lt_verbose("fam", 2, True, 300)]))
        self.assertEqual(rows["fam"][2]["internal_speedup"], 3.0)

    def test_a_missing_internal_time_is_left_out_and_reported_never_zero(self):
        rows = sr.build_rows(sweep(
            timings=[timing("fam", 2, True, EK, 90, 100)],
            ltlfsynt=[lt_verbose("fam", 2, True, None)]))
        r = rows["fam"][2]
        self.assertNotIn("internal_speedup", r)
        self.assertEqual(r["internal_missing"], 1)
        report = sr.render(sweep(
            timings=[timing("fam", 2, True, EK, 90, 100)],
            ltlfsynt=[lt_verbose("fam", 2, True, None)]))
        self.assertIn("internal time is missing at N=2 in 1 of 1 cells", report)

    def test_a_timed_out_cell_has_no_internal_speedup(self):
        rows = sr.build_rows(sweep(
            timings=[timing("fam", 2, True, EK, 90, 100)],
            ltlfsynt=[lt_verbose("fam", 2, True, None, status="timeout")]))
        self.assertNotIn("internal_speedup", rows["fam"][2])
        self.assertEqual(rows["fam"][2]["internal_missing"], 0)

    def test_the_table_ends_at_the_internal_speedup_and_notes_ltlfsynt_has_no_explored_size(self):
        report = sr.render(sweep(
            timings=[timing("fam", 2, True, EK, 90, 100)],
            ltlfsynt=[lt_verbose("fam", 2, True, 300)]))
        self.assertIn("| ltlfsynt internal speedup |\n", report)
        self.assertIn("ltlfsynt reports no explored size", report)
        self.assertIn("3.00x", report)


class RecordedSubjectIds(unittest.TestCase):
    OLD = ["dfa-product-nk", "mtnfa-product-nk", "otf-mtdfa-product-nk",
           "otf-mtdfa-product-nk-otfsolve", "otf-mtdfa-product-nk-otfsolve-simp"]
    NEW = ["dfa-product-as-formula", "mtnfa-product-as-formula", "otf-mtdfa-product-as-formula",
           "otf-mtdfa-product-as-formula-otfsolve", "otf-mtdfa-product-as-formula-otfsolve-simp"]

    def _read(self, subjects):
        rows = [timing("fam", 2, True, x, 1, 1) for x in subjects]
        got = sr.read_recorded_subjects({"timings": rows, "structural": [structural("f", 1, True, x, 1) for x in subjects],
                                         "provenance": {}})
        return [r["subject"] for r in got["timings"]], [r["subject"] for r in got["structural"]]

    def test_old_ids_are_read_as_as_formula(self):
        self.assertEqual(self._read(self.OLD), (self.NEW, self.NEW))

    def test_new_ids_are_unchanged(self):
        self.assertEqual(self._read(self.NEW), (self.NEW, self.NEW))

    def test_a_sweep_mixing_old_and_new_reads_uniformly(self):
        self.assertEqual(self._read(self.OLD[:2] + self.NEW[2:]), (self.NEW, self.NEW))

    def test_other_subjects_are_untouched(self):
        self.assertEqual(self._read(["dfa-product", "ltlfsynt-nkx"])[0], ["dfa-product", "ltlfsynt-nkx"])


if __name__ == "__main__":
    unittest.main()
