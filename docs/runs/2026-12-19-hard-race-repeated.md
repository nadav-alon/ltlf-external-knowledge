# Hard-instance race with repetitions, 2026-12-19

Issue #443, decided in #383. Raw cells: `2026-12-19-hard-race-repeated.json`. All 71 instances of
`tests/data/hard-instances` (mux 16..64, shift 20..40, TwoCountersDisButAC), all six arms, 3 repetitions with the
arms interleaved, 120 s per cell, 8 GiB per process. It repeats `2026-11-14-full-hard-race.md`, which had one
repetition.

Provenance: HPC, SLURM array 1491563 (one instance per task, so every speedup is timed within one node; 2 CPUs,
16G, `--constraint=gold6130`), image job 1491560, commit `3018eba`, Spot 2.15.1. Every task ran on an Intel Xeon
Gold 6130 at 2.10 GHz: cn01, cn03, cn04, cn05, cn06, cn07, cn09, cn10, cn13. The JSON's `instance_host` gives each instance's node.

The nodes were shared. Their 1-minute load was 16 to 52 when a task started (median 17) and 24 to 56 when it ended
(median 26), counting the race's own tasks.

The JSON merges the 71 parts; `verdict_mismatches`, `fixed_failures`, `unstable_cells` and `bar` are recomputed over
all of them with `scripts/hard_race.py` as of `3018eba`. That commit has the older arm ids, which the JSON keeps:

| JSON arm id | name here |
|---|---|
| `nk` | NK |
| `ek-derived` | extracted |
| `ek-derived-fixed` | extracted-projected |
| `ek-compact` | hand-written |
| `ek-compact-fixed` | hand-written-projected |

## Checks

- **0 verdict mismatches**, **0 projected failures**, **0 unstable cells** (no cell's repetitions disagree).
- **0 unsafe controllers.** Both projected arms on mux-16 verify SAFE. The other 8 finished REALIZABLE projected
  cells (mux 17..22, shift-20, shift-21, all hand-written-projected) are **unverifiable**: `--model-check` ran out of
  its 120 s.
- shift-21 is the one finished projected cell that nothing checked: both baselines time out on it.

## Bar of #243: not met

The bar: at least 2x faster than both NK and `ltlfsynt` on at least one hard family, with 0 mismatches, counting only
checked instances. Speedup is min(NK, `ltlfsynt`) over the projected arm, from medians, with a timed-out baseline
charged 120 s. The range takes the projected arm at its slowest and fastest repetition against the baseline's median.

| arm | family | checked | unchecked | geomean, all (range) | geomean, checked | unfinished |
|---|---|---|---|---|---|---|
| hand-written-projected | shift | 1 | 1 | 1.62x (1.56–1.64) | 1.60x | 19 |
| hand-written-projected | mux | 7 | 0 | 0.0034x (0.0032–0.0034) | 0.0034x | 42 |
| extracted-projected | mux | 1 | 0 | 0.026x (0.024–0.027) | 0.026x | 2 |

- **shift**: `ltlfsynt` times out on all 21. NK finishes only shift-20. Hand-written-projected finishes shift-20,
  1.60x faster than NK (1.57–1.61), and shift-21, at least 1.63x (1.55–1.67) faster than the 120 s limit both
  baselines hit. The single-repetition run had 1.74x and at least 1.77x.
- **mux**: `ltlfsynt` solves all 49 with medians of 0.014 to 0.022 s, so no arm can beat it. Against NK alone,
  hand-written-projected is 8.4x to 11.5x faster on mux 16..19, and finishes mux 20..22, where NK times out.
- **TwoCountersDisButAC** (UNREALIZABLE): extracting the knowledge costs far more than solving without it.

## Every instance and arm

Seconds: median (min–max) of 3 repetitions. `t/o`: all three timed out at 120 s. `none`: no output dependency found,
so there is no transducer to race. `–`: the arm has no cell (no hand-written transducer, or the extraction did not
deliver one). An extracted arm's time includes the extraction.

| instance | NK | ltlfsynt | extracted | extracted-projected | hand-written | hand-written-projected |
|---|---|---|---|---|---|---|
| TwoCountersDisButAC | 1.29 (1.27–1.34) | 0.0163 (0.0161–0.0211) | 55.2 (53.8–59.3) | 54.8 (53.3–58.7) | – | – |
| mux-16 | 2.44 (2.3–2.62) | 0.0139 (0.0137–0.022) | 3.55 (3.53–3.64) | 0.535 (0.522–0.571) | 3.44 (3.31–3.7) | 0.288 (0.286–0.308) |
| mux-17 | 6.61 (6.36–6.71) | 0.0145 (0.0143–0.0234) | none | – | 13.4 (13.2–13.6) | 0.783 (0.779–0.795) |
| mux-18 | 16.2 (15.8–16.7) | 0.0142 (0.0141–0.0231) | none | – | 34.9 (34.6–36.3) | 1.71 (1.62–1.71) |
| mux-19 | 43.9 (42.9–45.6) | 0.0147 (0.0142–0.0229) | none | – | 96.1 (94.7–105) | 3.81 (3.77–4.03) |
| mux-20 | t/o | 0.0144 (0.0144–0.0306) | none | – | t/o | 9.27 (9.18–9.72) |
| mux-21 | t/o | 0.0146 (0.0143–0.0304) | none | – | t/o | 25.2 (25.1–26.4) |
| mux-22 | t/o | 0.0149 (0.0145–0.0307) | none | – | t/o | 79.8 (75.8–82) |
| mux-23 | t/o | 0.0157 (0.0155–0.0308) | none | – | t/o | t/o |
| mux-24 | t/o | 0.0154 (0.0151–0.0333) | none | – | t/o | t/o |
| mux-25 | t/o | 0.0159 (0.0158–0.0309) | none | – | t/o | t/o |
| mux-26 | t/o | 0.0157 (0.0154–0.0317) | none | – | t/o | t/o |
| mux-27 | t/o | 0.0163 (0.0159–0.0321) | none | – | t/o | t/o |
| mux-28 | t/o | 0.0167 (0.016–0.0319) | none | – | t/o | t/o |
| mux-29 | t/o | 0.017 (0.0163–0.0324) | none | – | t/o | t/o |
| mux-30 | t/o | 0.0172 (0.017–0.032) | none | – | t/o | t/o |
| mux-31 | t/o | 0.0198 (0.019–0.0388) | none | – | t/o | t/o |
| mux-32 | t/o | 0.0195 (0.0183–0.0398) | t/o | t/o | t/o | t/o |
| mux-33 | t/o | 0.0213 (0.0197–0.0417) | none | – | t/o | t/o |
| mux-34 | t/o | 0.0176 (0.0173–0.0328) | none | – | t/o | t/o |
| mux-35 | t/o | 0.0173 (0.0172–0.0361) | none | – | t/o | t/o |
| mux-36 | t/o | 0.017 (0.017–0.0326) | none | – | t/o | t/o |
| mux-37 | t/o | 0.0172 (0.0171–0.0326) | none | – | t/o | t/o |
| mux-38 | t/o | 0.0175 (0.0172–0.0327) | none | – | t/o | t/o |
| mux-39 | t/o | 0.0174 (0.0173–0.0328) | none | – | t/o | t/o |
| mux-40 | t/o | 0.0177 (0.0175–0.0321) | none | – | t/o | t/o |
| mux-41 | t/o | 0.0185 (0.0178–0.0333) | none | – | t/o | t/o |
| mux-42 | t/o | 0.0179 (0.0178–0.0336) | none | – | t/o | t/o |
| mux-43 | t/o | 0.018 (0.0178–0.0332) | none | – | t/o | t/o |
| mux-44 | t/o | 0.0185 (0.0181–0.0335) | none | – | t/o | t/o |
| mux-45 | t/o | 0.0186 (0.0179–0.0333) | none | – | t/o | t/o |
| mux-46 | t/o | 0.0184 (0.0181–0.0336) | none | – | t/o | t/o |
| mux-47 | t/o | 0.0185 (0.0182–0.0334) | none | – | t/o | t/o |
| mux-48 | t/o | 0.0182 (0.0181–0.0337) | none | – | t/o | t/o |
| mux-49 | t/o | 0.0186 (0.0183–0.0339) | none | – | t/o | t/o |
| mux-50 | t/o | 0.0189 (0.0185–0.0338) | none | – | t/o | t/o |
| mux-51 | t/o | 0.0186 (0.0182–0.036) | none | – | t/o | t/o |
| mux-52 | t/o | 0.0188 (0.0182–0.0342) | none | – | t/o | t/o |
| mux-53 | t/o | 0.0198 (0.0189–0.0355) | none | – | t/o | t/o |
| mux-54 | t/o | 0.0199 (0.0192–0.0355) | none | – | t/o | t/o |
| mux-55 | t/o | 0.0199 (0.0194–0.0355) | none | – | t/o | t/o |
| mux-56 | t/o | 0.0198 (0.0197–0.0366) | none | – | t/o | t/o |
| mux-57 | t/o | 0.0201 (0.0195–0.0361) | none | – | t/o | t/o |
| mux-58 | t/o | 0.0203 (0.0202–0.0362) | none | – | t/o | t/o |
| mux-59 | t/o | 0.0203 (0.0199–0.0363) | none | – | t/o | t/o |
| mux-60 | t/o | 0.0202 (0.02–0.0365) | none | – | t/o | t/o |
| mux-61 | t/o | 0.0192 (0.0192–0.0342) | none | – | t/o | t/o |
| mux-62 | t/o | 0.0191 (0.019–0.0363) | none | – | t/o | t/o |
| mux-63 | t/o | 0.0213 (0.021–0.0379) | none | – | t/o | t/o |
| mux-64 | t/o | 0.0218 (0.021–0.0377) | t/o | t/o | t/o | t/o |
| shift-20 | 51.8 (51–52.4) | t/o | t/o | t/o | 83.6 (81.1–83.6) | 32.4 (32.1–33) |
| shift-21 | t/o | t/o | t/o | – | t/o | 73.4 (71.8–77.3) |
| shift-22 | t/o | t/o | t/o | – | t/o | t/o |
| shift-23 | t/o | t/o | t/o | – | t/o | t/o |
| shift-24 | t/o | t/o | t/o | – | t/o | t/o |
| shift-25 | t/o | t/o | t/o | – | t/o | t/o |
| shift-26 | t/o | t/o | t/o | – | t/o | t/o |
| shift-27 | t/o | t/o | t/o | – | t/o | t/o |
| shift-28 | t/o | t/o | t/o | – | t/o | t/o |
| shift-29 | t/o | t/o | t/o | – | t/o | t/o |
| shift-30 | t/o | t/o | t/o | – | t/o | t/o |
| shift-31 | t/o | t/o | t/o | – | t/o | t/o |
| shift-32 | t/o | t/o | t/o | – | t/o | t/o |
| shift-33 | t/o | t/o | t/o | – | t/o | t/o |
| shift-34 | t/o | t/o | t/o | – | t/o | t/o |
| shift-35 | t/o | t/o | t/o | – | t/o | t/o |
| shift-36 | t/o | t/o | t/o | – | t/o | t/o |
| shift-37 | t/o | t/o | t/o | – | t/o | t/o |
| shift-38 | t/o | t/o | t/o | – | t/o | t/o |
| shift-39 | t/o | t/o | t/o | – | t/o | t/o |
| shift-40 | t/o | t/o | t/o | – | t/o | t/o |
