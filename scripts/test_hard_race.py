#!/usr/bin/env python3
"""Tests for hard_race.py. The ones that run the binaries are skipped without build/ltlf-ek-*."""
import json
import os
import shutil
import tempfile
import unittest

import hard_instances as hi
import hard_race as hr

HAVE_BINARIES = all(os.path.exists(os.path.join(hr.REPO, "build", b)) for b in ("ltlf-ek-synth", "ltlf-ek-deps"))
HAVE_LTLFSYNT = shutil.which("ltlfsynt") is not None


def cell(instance, arm, verdict, status="ok"):
    return {"instance": instance, "arm": arm, "status": status, "verdict": verdict}


class HardRace(unittest.TestCase):
    def test_instance_key_reads_family_and_size(self):
        self.assertEqual(hr.instance_key("mux-16"), ("mux", 16))
        self.assertEqual(hr.instance_key("TwoCountersDisButAC"), ("TwoCountersDisButAC", None))

    def test_two_finished_arms_that_disagree_are_a_verdict_mismatch(self):
        cells = [cell("a", "as-formula", "REALIZABLE"), cell("a", "ltlfsynt", "UNREALIZABLE"),
                 cell("b", "as-formula", "REALIZABLE"), cell("b", "ek-extracted", "REALIZABLE")]
        self.assertEqual(hr.verdict_mismatches(cells), {"a": {"as-formula": "REALIZABLE", "ltlfsynt": "UNREALIZABLE"}})

    def test_an_unfinished_arm_is_no_mismatch(self):
        cells = [cell("a", "as-formula", "REALIZABLE"), cell("a", "ltlfsynt", None, "timeout")]
        self.assertEqual(hr.verdict_mismatches(cells), {})

    def test_instances_filter_by_family_and_size(self):
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
            for name in ("mux-16", "mux-32", "shift-20", "Two"):
                open(os.path.join(d, name + ".ltlf"), "w").close()
            self.assertEqual(hr.instances(d, "mux", 20, None), ["mux-32"])
            self.assertEqual(hr.instances(d), ["Two", "mux-16", "mux-32", "shift-20"])

    def test_committed_specs_cover_the_issue_ranges(self):
        names = set(hr.instances(hr.DEFAULT_SPECS))
        self.assertTrue({"mux-%d" % n for n in range(16, 65)} <= names)
        self.assertTrue({"shift-%d" % n for n in range(20, 41)} <= names)
        self.assertIn("TwoCountersDisButAC", names)

    def test_the_bar_is_met_when_a_projected_arm_is_twice_as_fast_as_both_baselines(self):
        def mux16_cells(projected_wall, as_formula_wall=10.0, as_formula_status="ok"):
            return [dict(cell("mux-16", "as-formula", "REALIZABLE", as_formula_status), wall_s=as_formula_wall),
                    dict(cell("mux-16", "ltlfsynt", "REALIZABLE"), wall_s=8.0),
                    dict(cell("mux-16", "ek-handwritten-projected", "REALIZABLE"), wall_s=projected_wall)]
        self.assertTrue(hr.bar(mux16_cells(4.0), 60, {}, [])["met"])
        self.assertFalse(hr.bar(mux16_cells(4.1), 60, {}, [])["met"])
        self.assertFalse(hr.bar(mux16_cells(1.0), 60, {"mux-16": {}}, [])["met"])
        self.assertTrue(hr.bar(mux16_cells(3.9, as_formula_wall=99.0, as_formula_status="timeout"), 60, {}, [])["met"])
        self.assertFalse(hr.bar(mux16_cells(1.0), 60, {}, ["mux-16:ek-handwritten-projected"])["met"])
        self.assertFalse(hr.bar(mux16_cells(1.0, as_formula_wall=99.0, as_formula_status="error"), 60, {}, [])["met"])
        self.assertEqual(hr.bar(mux16_cells(1.0, as_formula_status="error"), 60, {}, [])["evidence"], [])

    def test_unchecked_instances_report_beside_the_checked_and_never_make_the_bar_met(self):
        def shift21_cells(controller=None, projected_verdict="REALIZABLE"):
            return [dict(cell("shift-21", "as-formula", None, "timeout"), wall_s=60.0),
                    dict(cell("shift-21", "ltlfsynt", None, "timeout"), wall_s=60.0),
                    dict(cell("shift-21", "ek-handwritten-projected", projected_verdict), wall_s=1.0, controller=controller)]
        unchecked = hr.bar(shift21_cells("unverifiable"), 60, {}, [])
        self.assertFalse(unchecked["met"])
        e = unchecked["evidence"][0]
        self.assertEqual((e["instances"], e["checked"], e["unchecked"]), (1, 0, 1))
        self.assertAlmostEqual(e["speedup_geomean"], 60.0)
        self.assertIsNone(e["checked_speedup_geomean"])
        verified = hr.bar(shift21_cells("verified"), 60, {}, [])
        self.assertTrue(verified["met"])
        self.assertEqual(verified["evidence"][0]["checked"], 1)
        # no mismatch is recorded, yet as-formula finished and disagrees: the unverifiable controller leaves it unchecked
        unchecked_despite_a_finished_baseline = [dict(cell("mux-16", "as-formula", "UNREALIZABLE"), wall_s=10.0),
                       dict(cell("mux-16", "ltlfsynt", None, "timeout"), wall_s=60.0),
                       dict(cell("mux-16", "ek-handwritten-projected", "REALIZABLE"), wall_s=1.0, controller="unverifiable")]
        self.assertFalse(hr.bar(unchecked_despite_a_finished_baseline, 60, {}, [])["met"])

    def test_a_verifier_exit_that_is_neither_safe_nor_unsafe_is_unverifiable(self):
        self.assertEqual(hr.verification(2, "usage: ...\n"), "unverifiable")
        self.assertEqual(hr.verification(0, ""), "unverifiable")

    def test_a_crashed_model_check_leaves_the_cell_ok_with_its_exit_code_and_the_instance_unchecked(self):
        calls = []

        def fake_run(cmd, timeout):
            calls.append(cmd)
            return (0, "", 1.0) if len(calls) == 1 else (2, "usage: ...\n", 0.5)
        real, hr.run = hr.run, fake_run
        try:
            got = hr.verified_cell("ek-handwritten-projected", "synth", "F a", [], 60)
        finally:
            hr.run = real
        self.assertEqual((got["status"], got["controller"], got["verify_limit"]), ("ok", "unverifiable", "rc 2"))
        cells = [dict(cell("shift-21", "as-formula", None, "timeout"), wall_s=60.0),
                 dict(cell("shift-21", "ltlfsynt", None, "timeout"), wall_s=60.0),
                 dict(got, instance="shift-21", wall_s=1.0)]
        self.assertFalse(hr.bar(cells, 60, {}, [])["met"])

    def test_the_bar_speedup_uses_medians_and_reports_the_range_of_the_projected_time(self):
        cells = [dict(cell("mux-16", "as-formula", "REALIZABLE"), wall_s=10.0, wall_s_min=1.0, wall_s_max=99.0),
                 dict(cell("mux-16", "ltlfsynt", "REALIZABLE"), wall_s=8.0),
                 dict(cell("mux-16", "ek-handwritten-projected", "REALIZABLE"), wall_s=2.0, wall_s_min=1.0, wall_s_max=4.0)]
        e = hr.bar(cells, 60, {}, [])["evidence"][0]
        self.assertAlmostEqual(e["speedup_geomean"], 4.0)
        self.assertEqual([round(x, 6) for x in e["speedup_geomean_range"]], [2.0, 8.0])

    def test_the_bar_ignores_instances_below_the_hard_range(self):
        cells = [dict(cell("mux-8", "as-formula", "REALIZABLE"), wall_s=10.0), dict(cell("mux-8", "ltlfsynt", "REALIZABLE"), wall_s=10.0),
                 dict(cell("mux-8", "ek-handwritten-projected", "REALIZABLE"), wall_s=0.1)]
        self.assertEqual(hr.bar(cells, 60, {}, [])["evidence"], [])

    def test_a_verifier_that_runs_out_of_memory_leaves_the_controller_unverifiable_not_unsafe(self):
        self.assertEqual(hr.verification(0, "SAFE\n"), "verified")
        self.assertEqual(hr.verification(20, "UNSAFE\nprefix: {i}\n"), "unsafe")
        self.assertEqual(hr.verification(1, ""), "unverifiable")
        self.assertEqual(hr.verification(None, ""), "unverifiable")

    def test_a_projected_cell_that_errors_is_a_projected_failure(self):
        cells = [cell("a", "ek-handwritten-projected", None, "error"), cell("b", "ek-handwritten", None, "error"),
                 cell("c", "ek-extracted-projected", "REALIZABLE")]
        self.assertEqual(hr.projected_failures(cells), ["a:ek-handwritten-projected"])

    def test_repetitions_interleave_across_arms_and_each_arm_keeps_every_wall(self):
        seen = []

        def fake_round(name, *rest):
            seen.append(len(seen))
            w = 1.0 + 10 * len(seen)
            return [dict(cell(name, a, "REALIZABLE"), wall_s=w) for a in ("as-formula", "ltlfsynt")]
        real, hr.race_round = hr.race_round, fake_round
        try:
            got = hr.race_instance("mux-16", "", "", "", 60, 3)
        finally:
            hr.race_round = real
        self.assertEqual([c["arm"] for c in got], ["as-formula", "ltlfsynt"])
        as_formula = got[0]
        self.assertEqual([r["wall_s"] for r in as_formula["repetitions"]], [11.0, 21.0, 31.0])
        self.assertEqual((as_formula["wall_s_median"], as_formula["wall_s_min"], as_formula["wall_s_max"], as_formula["wall_s"]), (21.0, 11.0, 31.0, 21.0))
        self.assertNotIn("unstable", as_formula)

    def test_repetitions_that_disagree_or_mix_finished_and_timed_out_make_a_flagged_cell(self):
        def reps(*cells):
            return [dict(cell("a", "as-formula", v, s), wall_s=w) for v, s, w in cells]
        verdicts = hr.aggregate(reps(("REALIZABLE", "ok", 1.0), ("UNREALIZABLE", "ok", 2.0)))
        self.assertIn("unstable", verdicts)
        mixed = hr.aggregate(reps((None, "timeout", 60.0), ("REALIZABLE", "ok", 5.0), ("REALIZABLE", "ok", 7.0)))
        self.assertIn("unstable", mixed)
        self.assertEqual((mixed["status"], mixed["wall_s"], mixed["wall_s_max"]), ("ok", 6.0, 7.0))
        timed_out = hr.aggregate(reps((None, "timeout", 60.0), (None, "timeout", 61.0)))
        self.assertNotIn("unstable", timed_out)
        self.assertEqual((timed_out["status"], timed_out["wall_s_median"], timed_out["wall_s"]), ("timeout", None, 60.5))
        self.assertEqual(hr.unstable_cells([dict(mixed, instance="a")]), ["a:as-formula"])

    def test_a_stray_error_keeps_the_finished_repetitions_but_an_unsafe_controller_errors_the_cell(self):
        def reps(*cells):
            return [dict(cell("a", "ek-handwritten-projected", v, s), wall_s=w, **x) for v, s, w, x in cells]
        stray = hr.aggregate(reps(("REALIZABLE", "ok", 1.0, {}), (None, "error", 2.0, {"rc": 9}),
                                  ("REALIZABLE", "ok", 3.0, {})), 3)
        self.assertEqual((stray["status"], stray["wall_s"], stray["verdict"]), ("ok", 2.0, "REALIZABLE"))
        self.assertIn("unstable", stray)
        unsafe = hr.aggregate(reps(("REALIZABLE", "ok", 1.0, {"controller": "unsafe"})), 1)
        self.assertEqual(unsafe["status"], "error")

    def test_a_cell_with_fewer_repetitions_than_asked_is_unstable_and_unstable_cells_fail_the_bar(self):
        short = hr.aggregate([dict(cell("a", "as-formula", "REALIZABLE"), wall_s=1.0)], 3)
        self.assertIn("unstable", short)
        self.assertNotIn("unstable", hr.aggregate([dict(cell("a", "as-formula", "REALIZABLE"), wall_s=1.0)], 1))
        cells = [dict(cell("mux-16", "as-formula", "REALIZABLE"), wall_s=10.0),
                 dict(cell("mux-16", "ltlfsynt", "REALIZABLE"), wall_s=8.0),
                 dict(cell("mux-16", "ek-handwritten-projected", "REALIZABLE"), wall_s=1.0)]
        self.assertTrue(hr.bar(cells, 60, {}, [])["met"])
        got = hr.bar(cells, 60, {}, [], ["mux-16:as-formula"])
        self.assertFalse(got["met"])
        self.assertEqual(got["unstable"], 1)

    def test_model_check_runs_once_per_projected_cell_not_per_repetition(self):
        seen = []

        def fake_round(name, specs, build, ltlfsynt, timeout, unverified):
            seen.append(set(unverified))
            projected = dict(cell(name, "ek-handwritten-projected", "REALIZABLE"), wall_s=1.0)
            if "ek-handwritten-projected" in unverified:
                projected.update(controller="verified", verify_s=0.5)
            return [projected]
        real, hr.race_round = hr.race_round, fake_round
        try:
            got = hr.race_instance("shift-3", "", "", "", 60, 3)
        finally:
            hr.race_round = real
        self.assertEqual([("ek-handwritten-projected" in u) for u in seen], [True, False, False])
        self.assertEqual((got[0]["controller"], got[0]["verify_s"]), ("verified", 0.5))
        self.assertEqual(sum("verify_s" in r for r in got[0]["repetitions"]), 1)

    def test_verified_cell_skips_the_model_check_when_told_to(self):
        calls = []

        def fake_run(cmd, timeout):
            calls.append(cmd)
            return 0, "", 1.0
        real, hr.run = hr.run, fake_run
        try:
            got = hr.verified_cell("ek-handwritten-projected", "synth", "F a", [], 60, verify=False)
        finally:
            hr.run = real
        self.assertEqual((len(calls), "controller" in got), (1, False))

    def small_race(self):
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
            for inst in (hi.mux(4), hi.mux(6), hi.shift(3)):
                hi.write(d, inst)
            out = os.path.join(d, "run.json")
            self.assertEqual(hr.main(["--specs", d, "--out", out, "--timeout", "60", "--repeat", "2"]), 0)
            with open(out) as f:
                run = json.load(f)
        return run, {(c["instance"], c["arm"]): c for c in run["cells"]}

    @unittest.skipUnless(HAVE_BINARIES and HAVE_LTLFSYNT, "needs build/ltlf-ek-* and ltlfsynt")
    def test_every_cell_of_a_small_race_names_its_arm(self):
        _, arms = self.small_race()
        self.assertEqual({a for (i, a) in arms if i == "shift-3"}, set(hr.ARMS))
        self.assertEqual({a for (i, a) in arms if i == "mux-6"},
                         set(hr.ARMS) - {"ek-extracted-projected"})
        self.assertEqual(arms[("mux-6", "ek-extracted")]["status"], "none")
        self.assertTrue(all(c["status"] == "ok" for k, c in arms.items() if k != ("mux-6", "ek-extracted")))

    @unittest.skipUnless(HAVE_BINARIES and HAVE_LTLFSYNT, "needs build/ltlf-ek-* and ltlfsynt")
    def test_a_realizable_projected_cell_has_its_controller_verified(self):
        run, arms = self.small_race()
        for key in (("shift-3", "ek-handwritten-projected"), ("shift-3", "ek-extracted-projected"),
                    ("mux-6", "ek-handwritten-projected")):
            got = arms[key]
            self.assertEqual((got["verdict"], got.get("controller")), ("REALIZABLE", "verified"), key)
        self.assertEqual(run["projected_failures"], [])
        self.assertIn("met", run["bar"])

    @unittest.skipUnless(HAVE_BINARIES and HAVE_LTLFSYNT, "needs build/ltlf-ek-* and ltlfsynt")
    def test_the_arms_of_a_small_race_agree_on_every_verdict(self):
        run, _ = self.small_race()
        self.assertEqual(run["verdict_mismatches"], {})


if __name__ == "__main__":
    unittest.main()
