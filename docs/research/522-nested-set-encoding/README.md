# #522: MONA encoding variants, measured 2026-12-25

Throwaway, not for master. `enc.cpp` writes one MONA file per variant; the chosen one is **F**.
`results.tsv` holds single runs of `mona -q -w -n`. Paths in `build.sh` are the scratch layout it ran in.

- A: master, one first-order variable per occurrence
- B: every set under one outer `ex2` (branch `issue-522-encode-mirror-set-variables`)
- C: a set used once is bound at its use site
- D: X/X[!] first-order, other operators as in B
- E: D and C together
- F: C, with X/X[!] over a purely boolean operand kept first-order

F was equivalent to A (MONA) on 320 random formulas and on slippery n = 2, 3.
It has not been run through the C++ product or ctest.
