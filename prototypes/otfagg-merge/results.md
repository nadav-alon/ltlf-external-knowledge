# otfagg merge-rule prototype: results

## node run.js 2000
## witness
| instance | full (states) | exactness | first-rep A | first-rep B | union exact | union reach |
|---|---|---|---|---|---|---|
| witness-as-#421 | R 9 | lossy(3) | R+gate✓ b6/g3 | R+gate✓ b6/g3 | R+gate✓ b15 | R+gate✓ b13 |
| witness-as-#421 (fresh copy) | R 9 | lossy(3) | R+gate✓ b6/g3 | R+gate✓ b6/g3 | R+gate✓ b15 | R+gate✓ b13 |
| witness-fixed | R 9 | lossy(3) | R+gate✗ b6/g5 | R+gate✗ b6/g5 | U b15 | U b13 |
| witness-fixed (fresh copy) | U 9 | lossy(3) | R+gate✗ b6/g5 | U b6/g0 | U b15 | U b13 |








## hidden-counter
| instance | full (states) | exactness | first-rep A | first-rep B | union exact | union reach |
|---|---|---|---|---|---|---|
| counter n=1 m=1 | R 5 | exact | R+gate✓ b5/g2 | R+gate✓ b5/g2 | R+gate✓ b10 | R+gate✓ b7 |
| counter n=1 m=2 | R 7 | exact | R+gate✓ b7/g3 | R+gate✓ b7/g3 | R+gate✓ b14 | R+gate✓ b9 |
| counter n=1 m=3 | R 9 | exact | R+gate✓ b9/g4 | R+gate✓ b9/g4 | R+gate✓ b18 | R+gate✓ b11 |
| counter n=1 m=4 | R 11 | exact | R+gate✓ b11/g5 | R+gate✓ b11/g5 | R+gate✓ b22 | R+gate✓ b13 |
| counter n=2 m=1 | R 9 | lossy(4) | R+gate✗ b5/g3 | R+gate✗ b5/g3 | U b14 | U b8 |
| counter n=2 m=2 | R 13 | lossy(6) | R+gate✗ b7/g5 | R+gate✗ b7/g5 | U b20 | U b10 |
| counter n=2 m=3 | R 17 | lossy(8) | R+gate✗ b9/g7 | R+gate✗ b9/g7 | U b26 | U b12 |
| counter n=2 m=4 | R 21 | lossy(10) | R+gate✗ b11/g9 | R+gate✗ b11/g9 | U b32 | U b14 |
| counter n=3 m=1 | R 11 | lossy(4) | R+gate✗ b5/g3 | R+gate✗ b5/g3 | U b16 | U b9 |
| counter n=3 m=2 | R 17 | lossy(6) | R+gate✗ b7/g5 | R+gate✗ b7/g5 | U b24 | U b11 |
| counter n=3 m=3 | R 23 | lossy(8) | R+gate✗ b9/g7 | R+gate✗ b9/g8 | U b32 | U b13 |
| counter n=3 m=4 | R 29 | lossy(10) | R+gate✗ b11/g9 | R+gate✗ b11/g10 | U b40 | U b15 |
| counter n=4 m=1 | R 13 | lossy(4) | R+gate✗ b5/g3 | R+gate✗ b5/g3 | U b18 | U b10 |
| counter n=4 m=2 | R 19 | lossy(6) | R+gate✗ b7/g5 | R+gate✗ b7/g5 | U b26 | U b12 |
| counter n=4 m=3 | R 27 | lossy(8) | R+gate✗ b9/g7 | R+gate✗ b9/g8 | U b36 | U b14 |
| counter n=4 m=4 | R 35 | lossy(10) | R+gate✗ b11/g9 | R+gate✗ b11/g12 | U b46 | U b16 |

## generated (2000)  full realizable 1230, exact 512, full states total 20949
| rule | merged R | false R (pre-gate) | gate ✗ | output R | lost R | build states | gate states | exact & disagree |
|---|---|---|---|---|---|---|---|---|
| firstRepA | 1209 | 29 | 413 | 796 | 434 | 9091 | 3688 | 0 |
| firstRepB | 1192 | 25 | 549 | 643 | 587 | 9106 | 3559 | 0 |
| unionExact | 1063 | 0 | 0 | 1063 | 167 | 30373 | 3171 | 0 |
| unionReach | 1037 | 0 | 0 | 1037 | 193 | 16465 | 3102 | 0 |
| noKnowledge | 841 | 0 | 0 | 841 | 389 | 9916 | 0 | 0 |
lossy instances: 1488; of those full R: 907
  firstRepA lost on lossy: 434
  firstRepB lost on lossy: 587
  unionExact lost on lossy: 167
  unionReach lost on lossy: 191
  noKnowledge lost on lossy: 287
first-rep A vs B merged verdicts differ: 117
firstRepA R where unionExact not: 42
unionExact R where firstRepA not: 309
firstRepB R where unionExact not: 12
unionExact R where unionReach not: 26
unionReach R where unionExact not: 0
either first-rep order verified: 802  first-rep-or-union-exact: 1105
knowledge matters (full R, noKnowledge U): 389
  firstRepA keeps R there: 218
  firstRepB keeps R there: 170
  unionExact keeps R there: 222
  unionReach keeps R there: 196
unionReach or firstRepA verified: 1096
odd: [] 0

## node cert.js
random: n=2000 fullR=1230 | cert-vs-exact mismatches=0 | certified 512, of which first-rep verdict≠full: 0, gate✗: 0
   states: full 20949, minimized-transducer product 19655, merged(first-rep) 9091
   verified R: firstRepA 796, unionReach 1037, firstRepA-then-unionReach 1096, unionExact 1063; lossy with gate✗ 413
psi-determined: n=1000 fullR=513 | cert-vs-exact mismatches=0 | certified 1000, of which first-rep verdict≠full: 0, gate✗: 0
   states: full 4586, minimized-transducer product 4586, merged(first-rep) 4586
   verified R: firstRepA 513, unionReach 484, firstRepA-then-unionReach 513, unionExact 513; lossy with gate✗ 0
counter+witness: n=18 fullR=17 | cert-vs-exact mismatches=0 | certified 4, of which first-rep verdict≠full: 0, gate✗: 0
   states: full 284, minimized-transducer product 284, merged(first-rep) 140
   verified R: firstRepA 4, unionReach 4, firstRepA-then-unionReach 4, unionExact 4; lossy with gate✗ 14
