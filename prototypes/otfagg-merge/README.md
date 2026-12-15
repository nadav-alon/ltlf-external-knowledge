# PROTOTYPE (#496): otfagg's three merge rules. Throwaway, not for master.

- `index.html`: open it in a browser. Walkthroughs, free play, generated corpus.
- `logic.js`: the pure module (own LTLf progression, product, merged games, gate, knowledge-equivalence).
- `run.js`: `node run.js [N]` prints the tables. `results.md` is the output for N = 2000.
- `index.html` = `shell.html` with `/*LOGIC*/` replaced by `logic.js`.

The gate is the `verify_controller` analogue: a reachability fixpoint over the real product under the lifted T_C. The bounded trace check (#402) is not modelled.
union-reach: union over states reachable in T_in alone × states reachable in T_out alone, with letters filtered by each one's cons.
- `cert.js`: the exactness certificate and the adopted rule on three corpora. `dep.js`: the dependency-like corpus.
- Decision recorded on #496: first-rep + exactness certificate + gate, union-reach fallback.
