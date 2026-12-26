#!/usr/bin/env python3
"""Unit tests for merge_sweep.py, on hand-built part JSON. Run by ctest."""
import os
import tempfile
import unittest

import merge_sweep as ms


def part(family, stopped=False, mismatches=0, wall=10, **prov):
    p = {"machine": "cn01", "cpu_model": "Xeon Gold 6130", "cmake_build_type": "Release", "spot_version": "2.15.1", "repo_commit": "abc",
         "repeat": 3, "timeout_seconds": 20, "n_min": 2, "n_max": 6,
         "subjects": ["s"], "budget_seconds": 4000000000, "spot_resolved_path": "/usr/local/lib",
         "families": [family],
         "stopped_early": stopped, "verdict_mismatch_count": mismatches,
         "sweep_wall_seconds": wall}
    p.update(prov)
    return {"provenance": p, "timings": [{"family": family, "stage": "wall_total", "max_ns": 3, "repetition_ns": [1, 2, 3]}],
            "structural": [{"family": family}], "ltlfsynt": [{"family": family, "ltlfsynt_max_ns": 3, "ltlfsynt_repetition_ns": [1, 2, 3]}]}


class MergeSweep(unittest.TestCase):
    def test_rows_concatenate_and_provenance_combines(self):
        m = ms.merge([part("a", wall=5), part("b", stopped=True, mismatches=2, wall=9)])
        self.assertEqual([r["family"] for r in m["timings"]], ["a", "b"])
        self.assertEqual(m["provenance"]["families"], ["a", "b"])
        self.assertTrue(m["provenance"]["stopped_early"])
        self.assertEqual(m["provenance"]["verdict_mismatch_count"], 2)
        self.assertEqual(m["provenance"]["sweep_wall_seconds"], 14)

    def test_failed_counts_are_summed_when_every_part_has_them(self):
        m = ms.merge([part("a", failed_mem_count=1, failed_fail_count=0),
                      part("b", failed_mem_count=2, failed_fail_count=3)])
        self.assertEqual((m["provenance"]["failed_mem_count"], m["provenance"]["failed_fail_count"]), (3, 3))

    def test_failed_counts_are_missing_not_zero_when_no_part_has_them(self):
        m = ms.merge([part("a"), part("b")])
        self.assertNotIn("failed_mem_count", m["provenance"])
        self.assertNotIn("failed_fail_count", m["provenance"])

    def test_failed_counts_are_missing_when_only_some_parts_have_them(self):
        m = ms.merge([part("a", failed_mem_count=1, failed_fail_count=1), part("b")])
        self.assertNotIn("failed_mem_count", m["provenance"])
        self.assertNotIn("failed_fail_count", m["provenance"])
        m = ms.merge([part("a"), part("b", failed_mem_count=1, failed_fail_count=1)])
        self.assertNotIn("failed_fail_count", m["provenance"])

    VERDICT_KEYS = ("declared_verdict_mismatch_count", "cross_method_disagreement_count",
                    "repetition_disagreement_count")

    def test_verdict_counts_are_summed_and_their_rows_kept_when_parts_have_mismatches(self):
        a = part("a", declared_verdict_mismatch_count=1, cross_method_disagreement_count=0,
                 repetition_disagreement_count=2)
        b = part("b", declared_verdict_mismatch_count=3, cross_method_disagreement_count=1,
                 repetition_disagreement_count=0)
        row_a = {"family": "a", "n": 2, "subject": "s", "verdict": "REALIZABLE", "declared_verdict": "UNREALIZABLE",
                 "declared_mismatch": True, "repetition_disagreement": False}
        row_b = {"family": "b", "n": 3, "subject": "s", "verdict": None, "declared_verdict": "REALIZABLE",
                 "declared_mismatch": False, "repetition_disagreement": True}
        dis = {"family": "b", "n": 3, "realizable": True, "realizable_by": ["s"], "unrealizable_by": ["t"]}
        a["verdicts"], b["verdicts"], b["cross_method_disagreements"] = [row_a], [row_b], [dis]
        m = ms.merge([a, b])
        self.assertEqual([m["provenance"][k] for k in self.VERDICT_KEYS], [4, 1, 2])
        self.assertEqual(m["verdicts"], [row_a, row_b])
        self.assertEqual(m["cross_method_disagreements"], [dis])

    def test_an_unknown_verdict_row_is_kept_and_counts_as_no_failure_or_mismatch(self):
        a, b = part("a", failed_mem_count=0, failed_fail_count=0), part("b", failed_mem_count=0, failed_fail_count=0)
        unk = {"family": "a", "n": 1, "realizable": True, "subject": "otf-mtdfa-agg-product", "verdict": None,
               "declared_verdict": "REALIZABLE", "declared_mismatch": False, "repetition_disagreement": False,
               "outcome": "unknown", "unknown_reason": "gate_failed", "had_conflict": True}
        a["verdicts"] = [unk]
        m = ms.merge([a, b])
        self.assertEqual(m["verdicts"], [unk])
        self.assertEqual((m["provenance"]["failed_mem_count"], m["provenance"]["failed_fail_count"]), (0, 0))

    def test_verdict_counts_are_missing_not_zero_when_a_part_lacks_them(self):
        old = part("a")
        new = part("b", declared_verdict_mismatch_count=1, cross_method_disagreement_count=1,
                   repetition_disagreement_count=1)
        for parts in ([old, new], [new, old], [old, part("c")]):
            m = ms.merge(parts)
            for k in self.VERDICT_KEYS:
                self.assertNotIn(k, m["provenance"])

    def test_parts_with_n_min_one_and_n_equals_one_rows_merge(self):
        a, b = part("a", n_min=1), part("hidden-counter", n_min=1)
        b["timings"] = [{"family": "hidden-counter", "n": 1}]
        m = ms.merge([a, b])
        self.assertEqual(m["provenance"]["n_min"], 1)
        self.assertEqual(m["timings"][1]["n"], 1)

    def test_per_family_n_parts_merge_into_the_spanning_grid(self):
        parts = [part("a", n_min=n, n_max=n) for n in (3, 2, 4)] + [part("b", n_min=12, n_max=12)]
        for p in parts:
            p["timings"][0]["n"] = p["provenance"]["n_min"]
        m = ms.merge(parts)
        self.assertEqual((m["provenance"]["n_min"], m["provenance"]["n_max"]), (2, 12))
        self.assertEqual(m["provenance"]["families"], ["a", "b"])

    def test_a_family_and_n_in_two_parts_is_refused(self):
        a, b = part("a", n_min=3, n_max=3), part("a", n_min=3, n_max=6)
        a["timings"][0]["n"] = b["timings"][0]["n"] = 3
        with self.assertRaisesRegex(ValueError, "both ran family 'a' at n=3"):
            ms.merge([a, b])

    def test_parts_of_different_sweeps_are_refused(self):
        with self.assertRaisesRegex(ValueError, "repeat"):
            ms.merge([part("a"), part("b", repeat=1)])

    def test_parts_with_different_subjects_are_refused(self):
        with self.assertRaisesRegex(ValueError, "subjects"):
            ms.merge([part("a"), part("b", subjects=["t"])])

    def test_a_short_family_set_is_refused_when_expected(self):
        parts = [part("a"), part("b")]
        self.assertEqual(ms.merge(parts, ["a", "b"])["provenance"]["families"], ["a", "b"])
        with self.assertRaisesRegex(ValueError, "expected"):
            ms.merge(parts, ["a", "b", "c"])

    def test_parts_from_two_hostnames_of_one_cpu_model_merge_listing_both(self):
        m = ms.merge([part("a"), part("b", machine="cn02"), part("c", machine="cn01")])
        self.assertEqual(m["provenance"]["machines"], ["cn01", "cn02"])
        self.assertNotIn("machine", m["provenance"])

    def test_parts_from_two_cpu_models_are_refused(self):
        with self.assertRaisesRegex(ValueError, "cpu_model"):
            ms.merge([part("a"), part("b", machine="cn02", cpu_model="Xeon Gold 6230")])

    def test_a_part_without_cpu_model_is_refused(self):
        a, b = part("a"), part("b")
        del a["provenance"]["cpu_model"], b["provenance"]["cpu_model"]
        with self.assertRaisesRegex(ValueError, "cpu_model"):
            ms.merge([a, b])

    def test_parts_with_an_unknown_cpu_model_are_refused(self):
        with self.assertRaisesRegex(ValueError, "cpu_model"):
            ms.merge([part("a", cpu_model="unknown"), part("b", machine="cn02", cpu_model="unknown")])

    def test_cpu_model_comes_from_the_task_log(self):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "ek-sweep-7_1.log"), "w") as f:
                f.write("cn05\nArchitecture: x86_64\nModel name:            Xeon Gold 6130 CPU\n")
            with open(os.path.join(d, "ek-sweep-7_0.log"), "w") as f:
                f.write("cn01\nModel name: Other CPU\n")
            self.assertEqual(ms.cpu_model_from_log(d, "x/part-1.json"), "Xeon Gold 6130 CPU")
            self.assertEqual(ms.cpu_model_from_log(d, "x/part-0.json"), "Other CPU")
            self.assertIsNone(ms.cpu_model_from_log(d, "x/part-2.json"))
            self.assertIsNone(ms.cpu_model_from_log(d, "x/other.json"))

    def test_main_fills_missing_models_from_logs_and_refuses_the_rest(self):
        import contextlib
        import io
        import json
        with tempfile.TemporaryDirectory() as d:
            paths = []
            for i in range(2):
                p = part("abc"[i])
                del p["provenance"]["cpu_model"]
                paths.append(os.path.join(d, f"part-{i}.json"))
                with open(paths[-1], "w") as f:
                    json.dump(p, f)
            for i in range(2):
                with open(os.path.join(d, f"ek-sweep-9_{i}.log"), "w") as f:
                    f.write("Model name: Xeon Gold 6130\n")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                ms.main(["--cpu-model-from-logs", d] + paths)
            self.assertEqual(json.loads(out.getvalue())["provenance"]["cpu_model"], "Xeon Gold 6130")
            with self.assertRaisesRegex(SystemExit, "cpu_model"):
                ms.main(paths)
            os.remove(os.path.join(d, "ek-sweep-9_1.log"))
            with self.assertRaisesRegex(SystemExit, "cpu_model"):
                ms.main(["--cpu-model-from-logs", d] + paths)
            with open(os.path.join(d, "ek-sweep-9_1.log"), "w") as f:
                f.write("Model name: Xeon Gold 6230\n")
            with self.assertRaisesRegex(SystemExit, "differs on cpu_model"):
                ms.main(["--cpu-model-from-logs", d] + paths)

    def test_no_parts_is_refused(self):
        with self.assertRaises(ValueError):
            ms.merge([])


if __name__ == "__main__":
    unittest.main()
