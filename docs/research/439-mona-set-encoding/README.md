# 439: set-variable MONA encoding prototype (2026-12-18)

Throwaway prototype behind the decision on #439. Not production code.

- `so.py IN.mona OUT.mona`: parses `encode_mirror`'s first-order output back into a
  hash-consed past-formula DAG and emits the set-variable encoding: one `ex2` set
  per distinct temporal subformula, pinned by its one-step rule, plus the root at
  the last position.
- `gen.cpp`: dumps the real `encode_mirror` source for 300 random LTLf formulas
  (3 APs, sizes 4-13, every operator incl. X[!], W, M, R, xor) into `rnd/`.
- `eq.sh`: for each dump, has MONA decide `old <=> new`; result 300/300 valid.
- `rename.py`: the rejected alternative, reusing bound names per paren depth.

## Results on the saved failing inputs (`build/testtmp/`)

| input | today | names reused | set encoding |
|---|---|---|---|
| co-generated n=6 (`cg6_nk.mona`) | 5393 vars, 16-bit index abort | 19 names, same abort | 21 sets, OK (8.1 s, 377 MB) |
| slippery-binary n=6 (`mona_fail_148`) | 1795 vars, index abort | same abort | 1025 sets, `BDD too large (>16777216 nodes)` (59 s, 2.6 GB) |
| slippery-onehot n=5 (`mona_fail_248`) | `<id%d>` buffer overflow | same | 513 sets, `bdd.c:1283` index abort (9 s, 534 MB) |

slippery-onehot n=6 was not tried (larger than n=5).
