#!/usr/bin/env python3
"""Unit tests for bench_xlsx_export.py's CSV output (stdlib only, so no openpyxl needed). Run by ctest."""
import csv
import os
import tempfile
import unittest

import bench_xlsx_export as bx


def read(path):
    with open(path, newline="", encoding="utf-8") as f:
        return list(csv.reader(f))


class VerdictSheets(unittest.TestCase):
    def test_each_subjects_verdict_and_flags_get_a_sheet_and_disagreements_list_their_methods(self):
        report = {"provenance": {"declared_verdict_mismatch_count": 1},
                  "verdicts": [{"family": "f", "n": 3, "realizable": True, "subject": "s", "verdict": None,
                                "declared_verdict": "REALIZABLE", "declared_mismatch": False,
                                "repetition_disagreement": True},
                               {"family": "f", "n": 3, "realizable": True, "subject": "t", "verdict": "UNREALIZABLE",
                                "declared_verdict": "REALIZABLE", "declared_mismatch": True,
                                "repetition_disagreement": False}],
                  "cross_method_disagreements": [{"family": "f", "n": 3, "realizable": True,
                                                  "realizable_by": ["a", "b"], "unrealizable_by": ["c"]}]}
        with tempfile.TemporaryDirectory() as d:
            written = bx.write_csv_fallback(report, os.path.join(d, "out.xlsx"))
            self.assertEqual(len(written), 7)
            v = read(os.path.join(d, "out_verdicts.csv"))
            x = read(os.path.join(d, "out_cross_method_disagreements.csv"))
        self.assertEqual(v[0], bx.SHEET_COLUMNS["verdicts"])
        self.assertEqual(v[1][3:], ["s", "", "REALIZABLE", "False", "True"])
        self.assertEqual(v[2][3:], ["t", "UNREALIZABLE", "REALIZABLE", "True", "False"])
        self.assertEqual(x[1], ["f", "3", "True", "a, b", "c"])

    def test_a_report_without_verdicts_gives_header_only_sheets(self):
        with tempfile.TemporaryDirectory() as d:
            bx.write_csv_fallback({"provenance": {}}, os.path.join(d, "out.xlsx"))
            self.assertEqual(len(read(os.path.join(d, "out_verdicts.csv"))), 1)


if __name__ == "__main__":
    unittest.main()
