# Glossary — Ubiquitous Language

This project has **one** vocabulary, shared by the math (`main.tex`), the prose,
and the C++ code. Every domain concept has exactly one canonical term and one
canonical C++ identifier. If you find yourself inventing a synonym, either reuse
the existing term or update this file via `/glossary` — do not let drift happen.

**How to read an entry**

- **Term** — the canonical English name.
- **`main.tex`** — the math symbol / name and where it is defined.
- **Definition** — one sentence.
- **C++** — the canonical identifier (type, function, or member).
- **Do not call it** — rejected synonyms that must never appear.

> Maintained by `/glossary`. Enforced by `docs/project-standards.md`
> (a new public C++ identifier for a domain concept must appear here).

---

## Problem Definition

### Goal formula
- **`main.tex`:** $\varphi$, an $\text{LTL}_f$ formula over $\mathcal{I}\cup\mathcal{O}$ (§Problem Definition).
- **Definition:** the specification to synthesize a controller for.
- **C++:** `phi` (`spot::formula`).
- **Do not call it:** spec, goal (unqualified), target.

### Inputs / Outputs
- **`main.tex`:** $\mathcal{I}$, $\mathcal{O}$ with $\mathcal{I}\cap\mathcal{O}=\emptyset$.
- **Definition:** environment-controlled vs system-controlled variables.
- **C++:** `VariablePartition::inputs()` / `::outputs()`.
- **Do not call it:** in/out vars, signals.

### Closed universe of APs
- **`main.tex`:** $\mathcal{I}\cup\mathcal{O}$ (§Problem Definition; no dedicated macro).
- **Definition:** the set every atomic proposition must lie in — an AP of
  $\varphi$, of a transducer file's HOA header, or of a `%%LAMBDA` formula
  outside it is a validation error (`std::invalid_argument`), never silently
  registered. This is the *variable* set; the set of *letters* over it is the
  **Letter alphabet** below.
- **C++:** `VariablePartition::universe()` (= `inputs()` ∪ `outputs()`;
  introduced by `docs/prd/architecture-cleanup.md`, replacing the four
  hand-built `universe` locals).
- **Do not call it:** all APs, AP set (bare), vocabulary, alphabet (that is
  the letter set $2^{\mathcal{I}\cup\mathcal{O}}$, not the variable set).

### Governed variables (V)
- **`main.tex`:** $\mathcal{V}\subseteq(\mathcal{I}\cup\mathcal{O})$, $\mathcal{V}=\Iknown\cup\Oknown$.
- **Definition:** the variables decided by external knowledge strategies.
- **C++:** `VariablePartition::known()`.
- **Do not call it:** external vars, known set (as a bare noun); **dependent
  variables** — but note this is now a *distinction*, not a ban: since
  `\cref{def:outdep}` (see *Dependent output set*) "dependent" is a technical
  term, and the two are related but not equal. $\Xdep$ is an analysis **result**
  that *becomes* $\Oknown\subseteq\mathcal{V}$ once extraction has run, whereas
  $\mathcal{V}$ is a partition **input** the caller supplies. So a variable may
  be governed without being dependent (a hand-authored $\Tout$), and calling
  $\mathcal{V}$ "the dependent variables" wrongly asserts it came from
  `dependent_outputs`.

### Free inputs / Known inputs / Free outputs / Known outputs
- **`main.tex`:** $\Ifree,\Iknown,\Ofree,\Oknown$ (§Problem Definition align block).
- **Definition:** the four-way split — free = decided by env / controller,
  known = produced by an external strategy.
- **C++:** `VariablePartition::input_free / input_known / output_free / output_known`.
- **Do not call it:** unknown/uncontrolled (for free), fixed (for known).

### External knowledge strategy
- **`main.tex`:** $\Sin,\Sout$ (input/output knowledge strategies).
- **Definition:** pure functions producing the known variables from history.
- **C++:** modeled as `Transducer` (their regular representation); the input one
  and output one are `t_in` / `t_out`.
- **Do not call it:** oracle, helper, assumption.

### Turn order
- **`main.tex`:** the single canonical per-step order (§83); *named* "turn order"
  at §107; committed to **Mealy** by the `\na` at §100.
- **Definition:** the order the parties move in at **every** step — the
  environment picks $\Ifree$, then $\Sin$ produces $\Iknown$, then $S_C$ produces
  $\Ofree$, then $\Sout$ produces $\Oknown$ — where *each party observes every
  earlier party's moves and nothing later*. It is what makes each $\lambda$'s
  **observed slice** $\Sigma_0$ well-defined (see *Observed / produced slice*:
  $\Ifree$ for $\Tin$, $\mathcal{I}\cup\Ofree$ for $\Tout$, $\mathcal{I}$ for
  $T_C$), and it is **Mealy** — $S_C$ sees the *same* step's $\mathcal{I}$, not
  only earlier steps. A Moore option is anticipated but unbuilt (§100 `\na`; see
  *Open theory questions*).
- **C++:** **no single identifier** — turn order is *encoded*, and each
  *Representation* encodes it differently. The two are easy to confuse and are
  not interchangeable:
  - **explicit:** turn order is **structural** — `solve_dfa`'s `split_2step`
    builds the env-moves-then-system-moves arena, so the BDD variable order is
    irrelevant to correctness. Separately, `LetterAlphabet` (`product.hpp`)
    registers APs in the block order $\Ifree,\Iknown,\Ofree,\Oknown$ so that a
    **letter's index bits** are turn-ordered (`ifree_index(idx)` masks the low
    bits). That is an *indexing* convention, is the class's **own invariant, not a
    caller obligation**, and holds at **any** BDD level order.
  - **mtdfa:** turn order is carried **only** by the **BDD variable order on the
    shared `bdd_dict`** — there is no split arena, and the MTDFA game reads the
    move order straight off the variable levels. So here it *is* a **caller
    obligation**: `register_turn_order_aps(vars, dict)` establishes it at dict
    setup; `require_turn_order_aps(vars, dict)` throws `std::invalid_argument` if
    it is violated. See *Game solving*, `docs/prd/mtdfa-product.md` Phase 0/Q2.

  Two properties of the mtdfa encoding are essential and non-obvious.
  **(1) The rule `require_turn_order_aps` enforces is the *necessary and
  sufficient* one:** every $\Ifree$ variable strictly **above** every
  *controllable* ($\Ofree\cup\Iknown\cup\Oknown$ — $\Iknown,\Oknown$ are
  controllable-but-forced, see *Game solving*). Order *among* the controllables is
  **free**. It deliberately does **not** demand the registrar's canonical
  $\Ifree,\Iknown,\Ofree,\Oknown$ sequence: that is a convention, and a check that
  rejected a correct-but-non-canonical order would be a bug source, not a guard.
  **(2) Violating it does not crash** — it silently reinterprets the game as
  **Moore** and returns a wrong "unrealizable". And since `register_ap` is
  **idempotent**, the order can only ever be *established* before an AP's first
  registration — **never repaired afterwards**. That is why the ordering lives at
  dict setup rather than inside a method, and why there is no
  `ltlf_ek::ltlf_to_mtdfa` wrapper (see *Goal DFA construction*).
- **Do not call it:** player order, move order, step order, canonical order
  (bare), priority; **variable order / AP order (bare)** — those name one
  *encoding*, not the concept; mode (reserved for the Mealy/Moore axis, see
  *Role*). For the mtdfa functions, not `register_ek_ap_order` (stutters inside
  `ltlf_ek::`) or `assert_mtdfa_ap_order` (it **throws**; `assert` implies an
  `NDEBUG`-compiled-out check) — both were `docs/prd/mtdfa-product.md` Phase 0
  placeholders, superseded here; nor `set_var_order`, `force_ifree_first`,
  `check_ap_order`.

### Controller (system strategy)
- **`main.tex`:** $S_C$ / $T_C$, signature $\ldots\to 2^{\Ofree}$ (Def. probDef / probDefTransducer).
- **Definition:** the strategy we synthesize; produces the free outputs.
- **C++:** `Controller`.
- **Do not call it:** solution, policy, winning strategy.

### Agreement
- **`main.tex`:** "$\varphi$ *agrees* with $S$" — $v_t\cap \Sigma_1 = S(v_0\cdots v_{t-1},\ v_t\cap \Sigma_0)$ (§90).
- **Definition:** a trace is consistent with a strategy at every step: what $S$ is
  *responsible for* ($\Sigma_1$) is exactly what it produces from the history plus
  what it is *allowed to see* ($\Sigma_0$) — the two slices *Turn order* fixes.
- **C++:** `agrees(...)` (per-trace); cf. `consistent` (per-letter, below).
- **Do not call it:** satisfies, matches.

## Automata & Transducers

### Transducer
- **`main.tex`:** $\tau=(Q,\Sigma,\delta,\lambda,q_0)$ (§Transducers).
- **Definition:** a DFA with a **lambda-split** output function
  $\lambda:Q\times\Sigma_0\to\Sigma_1$ implementing a strategy. Has **no**
  acceptance condition (unlike the Goal automata).
- **C++:** `Transducer` (abstract base).
- **Do not call it:** Mealy machine, automaton (bare), FST.

### Output-labeled transducer
- **`main.tex`:** — (no separate symbol; a concrete realization of $\tau$, §Transducers).
- **Definition:** the concrete `Transducer` whose $\delta$ reuses a
  `spot::twa_graph` (used purely as a deterministic transition structure —
  **acceptance ignored**) and whose $\lambda$ is stored as an explicit per-state
  output relation, one BDD over $\Sigma_0\cup\Sigma_1$ per state.
- **C++:** `OutputLabeledTransducer` (constructed from a `spot::twa_graph_ptr`,
  the per-state `lambda` BDDs, and `sigma0_cube` / `sigma1_cube`).
- **Do not call it:** BddTransducer, ExplicitTransducer, SpotTransducer, Mealy
  machine, labeled DFA.

### Controller-as-transducer view
- **`main.tex`:** — (no symbol; `\cref{def:probDefTransducer}` §129 already calls
  $T_C$ a transducer, but this *materialisation* is code-only).
- **Definition:** materialise a synthesized `Controller`'s strategy graph as a
  `Role::t_c` `OutputLabeledTransducer` ($\Sigma_0=\mathcal{I},\Sigma_1=\Ofree$):
  $\lambda_C$ is read off the Mealy strategy edges (the $\Ofree$ slice of the
  matched edge guard), $\delta_C$ off the edge destinations — the same "delta via
  edges, output derived" idiom `OutputLabeledTransducer` uses. Lets the controller
  be consumed uniformly wherever a `Transducer` is expected (e.g. the *Controller
  verifier* product). $\lambda_C$ may be a relation: a strategy edge that leaves
  $\Ofree$ variables open is a don't-care, and one free-input valuation then has
  several agreeing letters. The verifier treats each as an environment move and
  requires every completion to win; nothing fills the don't-cares in.
- **C++:** `controller_as_transducer(controller, vars)` → `OutputLabeledTransducer`.
- **Do not call it:** to_transducer, as_transducer (bare), wrap, lift.

### Transition function (delta)
- **`main.tex`:** $\delta:Q\times 2^{\mathcal{I}\cup\mathcal{O}}\to Q$.
- **Definition:** successor over the *full* letter; tracks full state history.
- **C++:** `Transducer::delta(q, v)` (per-letter). The **symbolic** (whole-set)
  form is `Transducer::delta_edges(q)` → `std::vector<std::pair<bdd, unsigned>>`,
  the deterministic δ out of $q$ as `(guard, dst)` pairs (for
  `OutputLabeledTransducer`, its `twa_graph` out-edges; acceptance ignored). A
  letter covered by no guard is δ-undefined there (a partial transducer; rejected at solve
  entry for $\Tin$/$\Tout$ by the *Totality check*, legal only for $T_C$ and internal
  automata). Same δ,
  region form — lets a symbolic product build compute successors without
  enumerating letters (new; `docs/prd/symbolic-dfa-product.md`).
- **Do not call it:** step, next, move; for the symbolic form, not `successors`,
  `transitions`, `out_edges`/`edges` (bare).

### Output function (lambda)
- **`main.tex`:** $\lambda:Q\times\Sigma_0\to\Sigma_1$ (the turn-order-restricted output).
- **Definition:** what the transducer commits to; it is passed the **full letter**
  $v$ and internally reads only its $\Sigma_0$ slice (abuse-of-notation,
  `main.tex` footnote §87), returning a cube over $\Sigma_1$.
- **C++:** `Transducer::lambda(q, v)`.
- **Do not call it:** output (bare), emit, label.

### Observed / produced slice (Σ₀ / Σ₁)
- **`main.tex`:** $\Sigma_0,\Sigma_1\subseteq\Sigma$ (§Transducers §105); instantiated
  per transducer in the align block (§124–133).
- **Definition:** the cube of variables a transducer may **observe** ($\Sigma_0$)
  versus the cube it **produces** ($\Sigma_1$); for $\Tin$ this is
  $(\Ifree,\,\Iknown)$, for $\Tout$ it is
  $(\mathcal{I}\cup\Ofree,\,\Oknown)$, and for the controller $T_C$ it is
  $(\mathcal{I},\,\Ofree)$ (see *Role* `t_c`).
- **C++:** as `bdd` cubes, `sigma0_cube` / `sigma1_cube` (construction-time data
  of `OutputLabeledTransducer`); as variable-**name** sets, the `SigmaSlices`
  members `sigma0` / `sigma1` (`std::set<std::string>`), derived from
  `(partition, role)` by `sigma_slices` (see *Role*) — the same slice in
  `bdd`-free form, e.g. to build the cubes or a trivial transducer.
- **Do not call it:** input/output mask, visible set (bare), domain/range; for
  the name-set form, not `SliceNames` (the former file-private struct).

### Produced-trace language
- **`main.tex`:** $\psiin,\psiout$ (conjecture note after `\cref{def:probDefTransducer}`, `main.tex:139`).
- **Definition:** the $\text{LTL}_f$ language of the traces a transducer
  produces — $\psiin$ for $\Tin$, $\psiout$ for $\Tout$; it is what the
  monolithic conjecture (`main.tex:139`) feeds in as the assumption (for $\Tin$)
  or guarantee (for $\Tout$) pinning a strategy's governed variables.
- **C++:** — (no dedicated type; a hand-authored `spot::formula`/string per
  oracle fixture, e.g. `psi_in` in `tests/ltlfsynt_oracle_test.cpp`). **Not**
  auto-derived from the transducer — that would defeat oracle independence
  (see *Faithfulness guard*).
- **Do not call it:** the assumption / the guarantee (those name its *role* in
  the reduction, not the language), trace set, transducer language (bare).

### Cube
- **`main.tex`:** — (no symbol; a BuDDy/BDD representation primitive, not a domain object).
- **Definition:** a `bdd` that is a conjunction of literals — geometrically a
  subcube of the Boolean hypercube over $\mathcal{I}\cup\mathcal{O}$. It plays
  **two distinct roles**, which is the whole reason to name it here:
  - a **value cube** fixes variables to truth values (polarity matters); a
    *full* value cube fixing every variable is a **letter** (see below);
  - a **variable cube** (varset) is a positive-literal cube that only *names a
    set of variables*, e.g. `sigma0_cube`, passed as the "which variables"
    argument to `bdd_exist` / `bdd_restrict`.
- **C++:** `bdd`; variable-cube members are suffixed `_cube` (`sigma0_cube`,
  `sigma1_cube`). Prefer the name **letter** when it is a full value cube.
- **Do not call it:** term, product, bitmask, mask; do not call a variable cube
  a "valuation" (it carries no truth values).

### Letter
- **`main.tex`:** $v\in 2^{\mathcal{I}\cup\mathcal{O}}$.
- **Definition:** one full assignment of all variables at a step — i.e. a *full
  value cube* (see Cube).
- **C++:** `bdd v` (a full cube over I∪O).
- **Do not call it:** symbol, event, valuation.

### Letter alphabet
- **`main.tex`:** $\Sigma$, with $\Sigma=2^{\mathcal{I}\cup\mathcal{O}}$
  (§Transducers §105); the enumeration / index structure is code-only.
- **Definition:** the full-letter alphabet materialised as an explicitly
  enumerated vector of letters, LSB-first over a **fixed $\Ifree$-first
  variable order** ($\Ifree$, $\Iknown$, $\Ofree$, $\Oknown$; lexicographic
  within each block) — i.e. *Turn order*, encoded as **letter-index bit
  positions**, so a letter index's low bits are exactly its $\Ifree$
  combination (`ifree_index(idx)`). The AP registration order is the class's
  own invariant, not a caller obligation — this is the type that replaces the
  former `io_vars`-ordering comment-contract between the *Product* core and
  the *Controller verifier*.
  **Not the mtdfa route's ordering contract** (*Turn order*, mtdfa): that one is
  about actual **BDD variable levels** on the shared dict and *is* a caller
  obligation. This class's indexing is level-agnostic — it works at any BDD order,
  and constructing a `LetterAlphabet` does **not** discharge the mtdfa obligation.
  (It registers the same blocks in the same sequence, so on a *fresh* dict it
  would establish that order incidentally — do not rely on that.)
- **C++:** `LetterAlphabet` (`product.hpp`; consumed by `build_product`,
  whose `ProductNode` edges index into `letters()`). Introduced by
  `docs/prd/architecture-cleanup.md`, absorbing the former free function
  `all_letters` (now file-local to `src/product.cpp`).
- **Do not call it:** `all_letters` (the absorbed free function),
  alphabet (bare), Letters, LetterEnumeration, letter set, Sigma (bare —
  that is the math symbol, not the C++ type).

### NFA / DFA for the Goal
- **`main.tex`:** $N$ (Method 1), $A$ (Method 2); `LtlfToNfa` / `LtlfToDfa`.
- **Definition:** the automaton recognizing the models of $\varphi$, in the
  **explicit** *Representation* — states are graph nodes, acceptance is
  **state-based** ($F_D$ = the accepting states). Contrast *MTDFA* below, the
  same automaton in the mtdfa representation.
- **C++:** `spot::twa_graph_ptr` (the automaton *object*; the DFA $A$ is built by
  `ltlf_to_dfa` — see *Goal DFA construction* — and the NFA $N$ by `ltlf_to_nfa`
  — see *Goal NFA construction* — both below).
- **Do not call it:** the graph, the machine.

### MTDFA (multi-terminal DFA)
- **`main.tex`:** — (no symbol; a Spot data structure, `\cite duret.25.ciaa`. The
  `\na` at `main.tex:350` gestures at it — *"This likely requires adjusting the
  definitions for MTDFA usage"* — but no definition commits to it.)
- **Definition:** a DFA held as **one MTBDD per state** (the `states[]` array),
  with each destination encoded in a *terminal* as $2d+b$ ($d$ = destination state,
  $b$ = the final bit) and `bddtrue`/`bddfalse` as the accepting/rejecting sinks.
  Acceptance is therefore **transition-based**, unlike the state-based *NFA / DFA
  for the Goal* — the two are **not** interchangeable without `mtdfa::as_twa()`,
  and that conversion is precisely the cost `docs/prd/mtdfa-product.md` exists to
  avoid. Because `bddfalse` already *is* the rejecting sink, completion is
  implicit: an MTDFA needs no `complete_here`.
- **C++:** `spot::mtdfa_ptr` (`spot/twaalgos/ltlf2dfa.hh`); built by
  `spot::ltlf_to_mtdfa`. Terminal manipulation is **not** public Spot API (only
  `ltlf_translator`, which Spot's own header marks *"Semi-internal… Do not rely on
  the interface to be stable"*), so a bespoke MTDFA product is unavailable — hence
  the *Output-agreement automaton* + `spot::product` route (see *Representation*).
  `spot::minimize_mtdfa` (Moore minimisation) is an optional, separately-measured
  knob on `MtdfaProduct` (constructor param `minimize_mtdfa`, CLI
  `--minimize-mtdfa`, default off; `docs/prd/mtdfa-product.md` Phase 2) — applied
  to the product mtdfa, not the Goal mtdfa alone.
- **Do not call it:** MTBDD (that is the node structure **one** state is held in,
  not the automaton), symbolic DFA (*symbolic* is **taken** — see *Product*,
  `build_product_symbolic`), multi-terminal BDD, mtdfa (bare, in prose — the type
  is `spot::mtdfa_ptr`, the concept is "an MTDFA").

### MTNFA (multi-terminal NFA)
- **`main.tex`:** — (no symbol; a **code-only** data structure on the
  *Representation* axis, the nondeterministic sibling of *MTDFA*. The `\na` at
  `main.tex:350` gestures at MTDFA for Method 3 but commits to no NFA form.)
- **Definition:** the NFA $N$ (*NFA / DFA for the Goal*) held as **one MTBDD per
  state** — the same per-state-MTBDD shape as *MTDFA*, except each **terminal
  encodes a set** of destination states (an interned index into a side table,
  index $0=\emptyset$), not a single destination. That set-valued terminal is
  exactly the nondeterminism, $\delta_N(s,v)\in 2^{S_N}$. Branching stays
  deterministic (one path per letter), so the diagram keeps BDD **canonicity** —
  unlike a general nondeterministic decision diagram (nBDD/nFBDD; the trade-off the
  "nondeterministic decision diagrams" investigation, issue #27, worried
  about). Acceptance is a per-state $F_N$ bit (the reversal's sole final state),
  **not** on the terminals. A non-covered letter keeps the $\emptyset$ terminal
  (partial $\delta_N$, **no** sink state — `alg:nfa_product` tolerates an empty
  $\delta_N(s,v)$). Determinized into a *MTDFA* by `mtnfa_to_mtdfa` (see *Goal
  automaton determinization*).
- **C++:** `Mtnfa` (`include/ltlf_ek/mtnfa.hpp`) — `std::vector<bdd> states`,
  `std::vector<bool> accepting`, `unsigned initial`, an owned **`mutable`**
  `detail::StateSetPool` interpreting the set-terminals, `spot::bdd_dict_ptr`, `aps`,
  and `spot::twa_graph_ptr source_nfa`. Introduced by `docs/prd/mtnfa.md`, **landed
  2026-07-17**. The last two members are not free-standing domain data: `pool` is
  `mutable` because `mtnfa_to_mtdfa` takes `const Mtnfa&` yet must intern newly-unioned
  successor sets into *this* pool (the terminals in `states` are meaningful only
  relative to it — logical constness), and `source_nfa` keeps the source `twa_graph`
  alive so the AP variables `states`' BDDs reference stay registered on `dict` for the
  `Mtnfa`'s lifetime (the `OutputLabeledTransducer::delta_dfa_` pattern; a `bdd_dict`
  frees an owner's variables when that owner's last reference dies). The set-terminal
  substrate
  (interning + the memoized union apply) is `detail::StateSetPool`
  (`include/ltlf_ek/detail/state_set_pool.hpp`) — internal plumbing, **no domain
  entry of its own** (cf. the `bench.hpp` `BenchTimer`/`BenchScope` infra).
- **Do not call it:** symbolic NFA, nondeterministic mtdfa / nondeterministic
  MTDFA, MTBDD-NFA (MTBDD is the node structure of **one** state, not the
  automaton), nBDD / nFBDD (those are the *lose-canonicity* diagrams the backlog
  investigation contrasts — the MTNFA keeps canonicity), set-terminal DFA, mtnfa
  (bare, in prose — the type is `Mtnfa`, the concept is "an MTNFA").

## Transducer I/O

### Transducer file format (%%LAMBDA block)
- **`main.tex`:** — (serialization of $\tau$, §Transducers; no math symbol).
- **Definition:** one self-contained on-disk transducer: a Spot **HOA** automaton
  for $\delta$ (acceptance ignored), then — after HOA's `--END--` — a **`%%LAMBDA`
  block** giving $\lambda$ as one boolean formula per HOA state
  (`state <n>: <formula>`, `false` = undefined there). The writer emits $\lambda$
  as a shared BDD DAG: `node @<id>: <ap> ? <hi> : <lo>` lines (children `true`,
  `false` or an earlier `@<id>`) and `state <n>: @<id>`; the reader accepts both
  forms. $\Sigma_0/\Sigma_1$ are
  **not** stored; they are derived from role + partition. See
  `docs/prd/transducer-file-format.md`.
- **C++:** the format read by `parse_transducer`; no dedicated type.
- **Do not call it:** HOA transducer (bare), lambda file, `.hoa`.

### Role
- **`main.tex`:** — (the align-block choice of $\Sigma_0/\Sigma_1$, §124–133).
- **Definition:** which strategy a transducer represents, selecting its
  observed/produced slices: `t_in` ⇒ $\Sigma_0=\Ifree,\Sigma_1=\Iknown$; `t_out`
  ⇒ $\Sigma_0=\mathcal{I}\cup\Ofree,\Sigma_1=\Oknown$; `t_c` ⇒
  $\Sigma_0=\mathcal{I},\Sigma_1=\Ofree$ — the **controller** row of the align
  block (`main.tex:136`, $\lambda_C:Q_C\times2^{\mathcal I}\to2^{\Ofree}$). Unlike
  `t_in`/`t_out` (external knowledge from a file), a `t_c` transducer is usually
  the synthesized `Controller` viewed as a transducer (see *Controller-as-transducer
  view*), or a controller read from a `--controller` file.
- **C++:** `enum class Role { t_in, t_out, t_c }`; the `(partition, role)` ⇒
  $(\Sigma_0,\Sigma_1)$ derivation is `sigma_slices(partition, role)` returning
  `SigmaSlices` (see *Observed / produced slice*).
- **Do not call it:** direction, kind, mode (mode is the reserved Mealy/Moore
  axis); for the derivation, not `derive_slices` (the former file-private name).

### Parse a transducer
- **`main.tex`:** — (no symbol; materialisation of $\tau$ from its file).
- **Definition:** read one transducer file (HOA $\delta$ + `%%LAMBDA` $\lambda$)
  on a shared `bdd_dict` and build the concrete `OutputLabeledTransducer`,
  orienting $\lambda$ from `(partition, role)` and validating $\delta$
  determinism, $\lambda$ functionality, AP scope, and state coverage.
- **C++:** `parse_transducer(in, partition, role, dict)`.
- **Do not call it:** load, read (bare), deserialize, from_hoa.

### Print a transducer
- **`main.tex`:** — (no symbol; serialization of $\tau$, §Transducers) — the
  exact inverse of *Parse a transducer* above.
- **Definition:** write one transducer to its file representation — the HOA for
  $\delta$, then `--END--`, then the `%%LAMBDA` block with $\lambda$ as a shared BDD
  DAG (`node` lines, then one `state q: @id` per state). As with the reader, $\Sigma_0/\Sigma_1$ are **not** written: the
  format does not carry them (see *Transducer file format*), so a $\Tout$ file
  is unusable without the part file naming $\Oknown$ — which is why
  *Output-dependency extraction* must emit both artifacts, not just the
  transducer.
- **C++:** `print_transducer(out, t)` (`transducer_io.hpp`, beside
  `parse_transducer`; `docs/prd/output-dependencies-tool.md` Phase 1). Reads
  $\delta$ through `OutputLabeledTransducer::delta_dfa()`, whose $\omega$-acceptance
  is **meaningless** (see *Output-labeled transducer*) — the accessor exists for
  this writer and carries the same warning. Round-trips by construction:
  `parse_transducer(print_transducer(t))` reproduces $t$ (same states, BDD-equal
  guards and $\lambda$). Throws `std::ios_base::failure` if the stream is in a
  failed state once the transducer is written, since the output is then
  truncated.
- **Do not call it:** write, dump, serialize, to_hoa, save_transducer,
  `print_hoa` (Spot's own primitive, the same rule that rejects `ltlf2dfa`).

## Algorithms

### Goal DFA construction (LtlfToDfa)
- **`main.tex`:** `LtlfToDfa`$(\varphi)$ (Method 2, `alg:dfa_product`);
  black-boxed algorithm, no math symbol beyond the automaton $A$ it returns.
- **Definition:** build the deterministic finite automaton $A$ for the Goal
  formula $\varphi$; a thin wrapper over Spot (`ltlf_to_mtdfa` then
  `mtdfa::as_twa()`) that carries finiteness in acceptance marks — **no extra
  AP** — so the alphabet stays $2^{\mathcal{I}\cup\mathcal{O}}$. Built on the
  transducers' shared `bdd_dict`.
- **C++:** per *Representation* —
  - **explicit:** `ltlf_to_dfa(phi, dict)` → `spot::twa_graph_ptr` (see *NFA / DFA
    for the Goal*). Pays `as_twa` + `complete_here`.
  - **mtdfa:** `spot::ltlf_to_mtdfa(phi, dict)` → `spot::mtdfa_ptr` (see *MTDFA*),
    called **directly**, stopping there — no `as_twa`, no `complete_here`
    (completion is implicit). **There is no `ltlf_ek` wrapper** — resolved by
    `docs/prd/mtdfa-product.md` Phase 0/Q2 (2026-07-15), which had reserved this
    slot for one that would force $\Ifree$-first AP registration on the shared
    `bdd_dict`. A wrapper **cannot** do that: `register_ap` is idempotent, so by
    the time a `Synthesis` method runs the APs are already registered and the
    wrapper could only validate. The ordering is a **dict-setup obligation**
    instead — see *Turn order*. (Had one survived, `ltlf_to_mtdfa` would have been
    unavailable as its name: it is Spot's own primitive, the same rule that rejects
    `ltlf2dfa` below.)

  The Method-1 NFA route is split: the NFA construction
  `LtlfToNfa`/`ltlf_to_nfa` is named below (*Goal NFA construction*); the explicit
  `NfaToDfa`/`nfa_to_dfa` (the product's subset determinization) is under *Goal
  automaton determinization* (`docs/prd/nfa-product.md`).
- **Do not call it:** to_dfa, ltlf2dfa (that is Spot's own header/primitive),
  build_dfa, translate.

### Goal NFA construction (LtlfToNfa)
- **`main.tex`:** `LtlfToNfa`$(\varphi)$ (`\cref{alg:ltlftonfa}`,
  Method 1 §`nfa`); black-boxed, returns the NFA $N$ of *NFA / DFA for the Goal*.
- **Definition:** build the **nondeterministic** finite automaton $N$ for the
  Goal formula $\varphi$ via the three-step pipeline $\mirror{\varphi}$ →
  `PastLtlfToDfa` → `Reverse` (see the three entries below),
  giving $L(N)=L(\varphi)$ at single-exponential size (`\cref{thm:nfa-mirror-size}`,
  proof TBD). Counterpart to *Goal DFA construction* but the NFA, not the DFA —
  only the *Product* is later determinized. Like `ltlf_to_dfa`, finiteness is in
  **acceptance marks, not an extra AP** (the sole final state is the reversal's
  $F_N=\{s_{D,0}\}$), the alphabet stays $2^{\mathcal{I}\cup\mathcal{O}}$, and it
  is built on the transducers' shared `bdd_dict`; **unlike** `ltlf_to_dfa` it is
  nondeterministic and **not** completed (`\cref{alg:nfa_product}` tolerates an
  empty $\delta_N(s,v)$).
- **C++:** `ltlf_to_nfa(phi, dict)` → `spot::twa_graph_ptr` (see *NFA / DFA for
  the Goal*). PRD `docs/prd/ltlf-to-nfa.md`, **landed** (all three phases). The
  mtdfa-representation counterpart is `ltlf_to_mtnfa` (see *Goal MTNFA construction*),
  which composes this with the `Mtnfa` lift.
- **Do not call it:** to_nfa, ltlf2nfa, build_nfa, translate; **not** `NfaToDfa`
  (that is the later product-determinization step, `nfa_to_dfa` — see *Goal
  automaton determinization*).

### Formula mirror
- **`main.tex`:** $\mirror{\varphi}$ (`\cref{def:mirror}`, §`nfa`; macro `\mirror`).
- **Definition:** the past-$\text{LTL}_f$ formula obtained from $\varphi$ by the
  syntactic substitution sending each future operator to its temporal dual,
  satisfying $w,0\models\varphi \iff \rev{w},|w|-1\models\mirror{\varphi}$ for
  every **non-empty** trace $w$ (read backwards, evaluated at its last position).
- **C++:** — (no dedicated identifier / no past-formula type). Spot's `op` enum
  has **no** past operators (`Y/S/O/H`), so the mirror is never materialized as a
  `spot::formula`; per `docs/prd/ltlf-to-nfa.md` it is **folded into the M2L-Str
  encoder** of `past_ltlf_to_dfa` — a future-operator walk emitted against
  decreasing positions, which is the same MONA source as the past dual at
  increasing positions.
- **Do not call it:** dual (bare), reverse formula, mirror image, negation,
  complement; not `reverse` (that is the *automaton* reversal below).

### Reverse-language DFA (PastLtlfToDfa)
- **`main.tex`:** `PastLtlfToDfa`$(\mirror{\varphi})$ (§`nfa`,
  `\cref{alg:ltlftonfa}` line `alg:ltlftonfa:mona`); returns the DFA $D$ with
  $L(D)=\{\,\rev{w} : w,0\models\varphi\,\}$ (the **reverse language** of $\varphi$).
- **Definition:** the black box realizing the mirror-to-DFA step via **MONA**
  (`/usr/bin/mona`, v1.4) — the C++ encoder emits M2L-Str for $\varphi$'s
  mirror, shells out to `mona`, and parses MONA's minimal DFA (deterministic,
  complete) back into a `spot::twa_graph` over the shared `bdd_dict`. Single
  exponential in $|\varphi|$. Because the *Formula mirror* is folded into the
  encoder, the C++ entry point takes the **future** $\varphi$ and applies the
  mirror internally (the composition of `PastLtlfToDfa` after the *Formula mirror*).
- **C++:** `past_ltlf_to_dfa(phi, dict)` → `spot::twa_graph_ptr` — **settled** by the
  implementation (`src/past_ltlf_to_dfa.cpp`, PRD `docs/prd/ltlf-to-nfa.md` landed);
  no longer tentative. Internal; the MONA-output parser is a separate `detail` helper
  (`src/mona_dfa.cpp`).
- **Do not call it:** mona (bare), to_dfa, `ltlf_to_dfa` (that is Method 2's
  *future* DFA $A$, double-exponential), reverse_dfa, ltlf2dfa.

### Automaton reversal (Reverse)
- **`main.tex`:** `Reverse`$(D)$ (`\cref{alg:ltlftonfa}` line
  `alg:ltlftonfa:reverse`; §160–169).
- **Definition:** turn the deterministic $D$ into the NFA $N$ for $\varphi$ by
  reversing every edge ($s\xrightarrow{v}t$ in $D$ becomes $t\xrightarrow{v}s$ in
  $N$), adding a **fresh** initial state $s_{N,0}$ with
  $\delta_N(s_{N,0},v)=\{s:\delta_D(s,v)\in F_D\}$, and taking $F_N=\{s_{D,0}\}$.
  The result is **not** completed (an NFA may have an empty $\delta_N(s,v)$);
  dead / unreachable states left by reversing MONA's complete $D$ are purged.
- **C++:** `reverse_dfa_to_nfa(dfa)` → `spot::twa_graph_ptr` — **settled** by the
  implementation (`src/reverse_dfa_to_nfa.cpp`, PRD `docs/prd/ltlf-to-nfa.md` landed);
  no longer tentative. Internal. It gives an edgeless final state an explicit
  `bddfalse`-guarded self-loop so its $F_N$-membership survives a later
  `state_is_accepting` read — the precondition `nfa_to_mtnfa` documents.
- **Do not call it:** transpose, flip, `mirror` (that is the *formula* mirror
  above), `NfaToDfa` (opposite direction, later step), determinize.

### Goal MTNFA construction (ltlf_to_mtnfa / nfa_to_mtnfa)
- **`main.tex`:** `\algname{LtlfToNfa}`$(\varphi)$ (`\cref{alg:ltlftonfa}`) in the
  **mtdfa** *Representation*; no dedicated symbol (returns the *MTNFA* form of $N$).
- **Definition:** build the *MTNFA* for the Goal formula $\varphi$. `nfa_to_mtnfa`
  is the **lift** of an explicit `twa_graph` NFA into an `Mtnfa`: per state, fold
  every out-edge $(\text{cond},\text{dst})$ by set-union of its guarded singleton —
  **overlapping guards merge** (that overlap is the nondeterminism), an uncovered
  letter stays $\emptyset$ — the NFA analog of Spot's `twadfa_to_mtdfa` (**ours**;
  Spot has no `twanfa_to_mtnfa`). `ltlf_to_mtnfa` composes `ltlf_to_nfa`$(\varphi)$
  (see *Goal NFA construction*, MONA-backed) with that lift. Same `(phi, dict)`
  shape and shared-`bdd_dict` precondition as `ltlf_to_nfa`; APs come from
  $\varphi$'s support.
- **C++:** `ltlf_to_mtnfa(phi, dict)` / `nfa_to_mtnfa(nfa)` → `Mtnfa` (see *MTNFA*)
  (`include/ltlf_ek/mtnfa.hpp`; `docs/prd/mtnfa.md`, **landed 2026-07-17**).
  `nfa_to_mtnfa` carries two acceptance preconditions inherited from
  `spot::twa_graph::state_is_accepting`: `nfa` must use state-based acceptance
  (`prop_state_acc()`, else it **throws**), and an accepting state with **no**
  out-edges reads back as non-accepting — so an edgeless final state needs an explicit
  `bddfalse`-guarded self-loop first, as `reverse_dfa_to_nfa` emits. `ltlf_to_nfa`
  satisfies both.
- **Do not call it:** to_mtnfa, ltlf2mtnfa, build_mtnfa, translate, `twanfa_to_mtnfa`
  (no such Spot primitive — our lift is `nfa_to_mtnfa`); **not** `mtnfa_to_mtdfa`
  (the reverse-direction determinization below).

### Goal automaton determinization (NfaToDfa)
- **`main.tex`:** `\algname{NfaToDfa}`$(P)$ (`\cref{alg:nfa_product}` line
  `alg:nfa_product:determinize`); black-boxed subset construction.
- **Definition:** subset-determinize an NFA into a DFA. A DFA state is a set
  $R\subseteq S$; the initial DFA state is $\{s_0\}$,
  $\delta_D(R,v)=\bigcup_{s\in R}\delta(s,v)$, and $R$ is accepting iff
  $R\cap F\neq\emptyset$. Realized per *Representation* below. In `main.tex` it runs
  on the **product** $P$; both PRDs also run it on the Goal NFA $N$ **alone** as
  their **isolated oracle** ($L=L(N)=L(\varphi)$, checked against an independent
  DFA), and it generalizes to the $(R,q_{in},q_{out})$ product states under the
  reachability invariant `main.tex:253` (a single transducer-state pair per
  reachable subset — the product determinizations `NfaProduct` / `MtnfaProduct`).
- **C++:** per *Representation* —
  - **explicit:** `nfa_to_dfa(nfa)` → `spot::twa_graph_ptr` — a **generic** subset
    construction (partition- and transducer-agnostic: enumerates full minterms over
    `nfa->ap()`), **state-based Büchi** output (matching the abused-DBA `as_twa`
    convention of `ltlf_to_dfa`, so `solve_dfa` reads $D$ like $A$; accepting iff a
    subset meets `nfa`'s finals). It **skips the empty subset** (missing edge =
    reject; incomplete output, no sink of its own) — so a $\cons$-consistent letter
    on which the goal dies must be made a *non-empty* subset **upstream** by the
    caller completing $N$ (`spot::complete_here`, as `NfaProduct` does), while a
    genuinely absent (non-$\cons$) letter stays skipped. `include/ltlf_ek/nfa_to_dfa.hpp`;
    `docs/prd/nfa-product.md`, landed 2026-07-17; never returns `nullptr`.
  - **mtdfa:** `mtnfa_to_mtdfa(nfa)` → `spot::mtdfa_ptr` — a symbolic BFS over
    reachable subsets, reusing the *MTNFA*'s set-union apply for the successor
    MTBDD, then relabeling set-terminals to `spot::mtdfa` terminals
    $2\cdot\mathrm{idx}(R')+b$ with $\emptyset\mapsto$ `bddfalse`. Here the empty
    subset is **kept** as `bddfalse` (the mtdfa rejecting sink — completion is
    implicit, cf. *MTDFA*), *not* skipped: that substrate difference is why the
    explicit route needs `spot::complete_here` and this one does not.
    `include/ltlf_ek/mtnfa.hpp`; `docs/prd/mtnfa.md`, **landed 2026-07-17**; never
    returns `nullptr`. **Precondition:** the initial state must not be accepting —
    $R_0=\{s_{N,0}\}$ is seeded at output index 0 and never rediscovered as a
    destination subset, so its acceptance bit is never read (asserted;
    `ltlf_to_mtnfa` always satisfies it).

    Applied to the **product** $P$ — which is where `\cref{alg:nfa_product}` actually
    calls `\algname{NfaToDfa}` — the mtdfa form is `mtnfa_product_to_mtdfa` (see
    *Product*), which **fuses** `alg:nfa_product`'s `:cons` and `:determinize` lines
    into a single symbolic pass rather than building $P$ and then determinizing it.
    So one C++ identifier realizes two `main.tex` steps here; the two entries are
    deliberately cross-referenced rather than merged.
- **Do not call it:** determinize (bare — direction-specific; cf. *Automaton
  reversal*'s rejected `determinize`), powerset (Spot's explicit primitive),
  subset_construction, `NfaToDfa` (bare CamelCase — that is the algorithm name;
  the C++ is representation-specific); for the explicit form, not `nfa2dfa`,
  `to_dfa`, `subset_dfa`; for the mtdfa form, not `mtnfa2mtdfa`, `to_mtdfa`
  (and Spot owns no `mtnfa_to_mtdfa` — it is ours).

### Consistency (cons)
- **`main.tex`:** $\cons(q_{in},q_{out},v)$ (`\cref{def:consistency}`, §206) — the per-letter filter.
- **Definition:** $v$'s V-variables are exactly what $\Tin,\Tout$ output.
- **C++:** `consistent(t_in, q_in, t_out, q_out, v)` — the two-transducer
  conjunction `emits(t_in, q_in, v) && emits(t_out, q_out, v)` (see *Output
  agreement*); same §206 concept, delegating the λ-agreement to `emits`.
- **Do not call it:** agrees, valid, matches, feasible.

### Output agreement (emits)
- **`main.tex`:** — (no symbol; code-only) — one conjunct of $\cons$
  (`\cref{def:consistency}`, §206), applied per transducer.
- **Definition:** a full letter $v$ *agrees with* one transducer $\tau$'s
  committed output at state $q$: $\tau$'s $\lambda$ is defined at $(q,v)$ **and**
  $v$ lies in the $\Sigma_1$ cube it commits to (`(v & lambda) != bddfalse`).
  This is the $\Sigma_1$-agnostic λ-agreement atom — neutral about which
  $\Sigma_1$: $V$ for $\Tin/\Tout$, $\Ofree$ for $T_C$, so on $T_C$ it is **not**
  $\cons$ (since $\Ofree\notin V$). δ-definedness is **not** part of `emits` (the
  caller reads it off the successor), matching $\cons$'s λ-only shape.
- **C++:** `emits(t, q, v)` (`consistency.hpp`, per-letter); $\cons$ is
  `emits(t_in,…) && emits(t_out,…)`, and the *Product* filter is
  `all_of(taus, emits)`. See `docs/prd/transducer-product.md`. The **symbolic**
  (whole-set) form is `Transducer::emits_region(q)` → `bdd`: the region of every
  letter whose $\Sigma_1$ slice agrees with $\lambda$ at $q$. For
  `OutputLabeledTransducer` it is exactly `lambda_by_state_[q]` — because that
  relation ranges over $\Sigma_0\cup\Sigma_1$ **only**, region membership ⟺
  per-letter `emits(t,q,v)` (the essential invariant is this variable scope,
  *not* λ-functionality — the equivalence holds even for a non-functional
  relation; `bddfalse` when λ is undefined, matching `emits`'s
  `nullopt`⇒`false`). The
  symbolic $\cons$ region is `emits_region(q_in) & emits_region(q_out)`, no
  separate function (new; `docs/prd/symbolic-dfa-product.md`; faithfulness to
  `\cref{def:consistency}` flagged for `/theory-review`).
  The **automaton** form is the *Output-agreement automaton* `emits_dfa(tau, dict)`
  → `spot::twa_graph_ptr` (new; `docs/prd/mtdfa-product.md`): the DFA accepting
  exactly those words whose every letter agrees with $\lambda$ along $\tau$'s run —
  $\delta$ from `delta_edges` guarded by `emits_region`, all of $Q$ accepting;
  deterministic but **incomplete** — an uncovered letter is a *missing edge*, and
  an edgeless state carries a `bddfalse`-guarded self-loop so its
  $F$-membership survives a `state_is_accepting` read
  (`detail::ensure_acceptance_readable`;
  `docs/prd/acceptance-mark-on-edgeless-states.md`).
  Exactly as with the symbolic form, the automaton $\cons$ is the
  **intersection** `product(emits_dfa(t_in), emits_dfa(t_out))` and there is **no
  cons automaton** — $\cons$ has a per-letter form and nothing else. Where the
  per-letter/symbolic forms *skip* a non-agreeing letter (for T_C and internal
  automata only; a partial T_in/T_out is rejected at solve entry, see *Totality check*) (`\cref{def:consistency}`,
  partiality clause), the automaton form **also skips** it — a missing edge, not a
  sink (sink dropped 2026-07-15). The two coincide by construction now, so the
  question this once flagged for `/theory-review` is **closed**: there is no
  sink-vs-skip encoding gap left to argue.
- **Do not call it:** agrees (that is per-trace *Agreement*), consistent /
  consistent_with (that is the two-transducer $\cons$), commits, produces (that
  is the *Produced-trace language*), matches; for the symbolic form, not
  `emits_set`, `agreeing_region`, `lambda_region`; for the automaton form, not
  `cons_dfa` / cons-DFA / *Consistency automaton* (that names the two-transducer
  $\cons$, which has no automaton form — this object takes **one** transducer),
  `lambda_dfa`, `agreement_dfa` (that is per-trace *Agreement*), filter automaton.

### Determinacy witness
- **`main.tex`:** — (no symbol; it *decides* the $\lambda$-functionality
  requirement implicit in $\lambda:Q\times\Sigma_0\to\Sigma_1$ being a function,
  §110 / `\cref{def:probDefTransducer}`, and the dependency condition of
  `\cref{lem:outdep-diagonal}` — the same predicate serves both).
- **Definition:** decide whether a `bdd` relation, read as a relation **from** its
  observed variables **to** a named produced set, is **functional** — and if not,
  return *which* produced variable some observation leaves undetermined.
  Per-variable cofactor form: no observation may admit a produced variable both
  true and false,
  `bdd_exist(R & x, cube) & bdd_exist(R & !x, cube) != bddfalse` ⇒ not functional.
  Two properties make it the right primitive rather than a convenience. It is
  correct for **sets**, not only singletons: two distinct produced tuples over one
  observation must differ in some coordinate, and that coordinate then admits both
  polarities — so $|{\rm produced}|$ tests suffice. And it needs **no fresh BDD
  variables and no renamed copy** of the relation, unlike the textbook
  $R\wedge R'\wedge(X\not\equiv X')$ encoding. The **empty relation `bddfalse` is
  functional**, vacuously — both cofactors are empty, so no variable is ever
  reported. That is not a degenerate corner to guard against but the mechanism by
  which a state with an empty *Live-letter region* correctly imposes no
  dependency constraint; `\cref{lem:outdep-diagonal}` is likewise vacuous there,
  since it quantifies over pairs drawn **from** $\liveset{s}$.
- **C++:** `undetermined_variable(relation, produced, produced_cube, aut)` →
  `std::optional<std::string>` (`nullopt` ⟺ functional)
  (`transducer_io.hpp`; `docs/prd/output-dependencies-tool.md` Phase 1). **Two
  callers, one implementation:** `parse_transducer`'s λ-functionality validation
  (extracted from the former inline loop at `src/transducer_io.cpp:191–203`, whose
  error text it preserves) and *Output-dependency extraction*'s dependency test,
  which passes a *Live-letter region* rather than a λ.
- **Do not call it:** `is_functional` / `functional` (it returns a **witness**, not
  a bool), `check_lambda` (it is λ-agnostic — the dependency caller passes a letter
  region, not an output function), `lambda_functional`, non-functional (that names
  the failure, not the predicate), `undetermined_var` (abbreviated).

### Totality check
- **`main.tex`:** none (implementation-only; the requirement is #394's decision, resting
  on `\cref{def:consistency}`'s partiality clause).
- **Definition:** the check that $\Tin$ and $\Tout$ are total — $\delta$ defined on every
  full letter and $\lambda$ on every $\Sigma_0$ valuation, at every state reachable by
  $\delta$. Run once on entry by every method and by `verify_controller`; a partial
  transducer throws `std::invalid_argument` naming the transducer, the state and one
  uncovered letter or valuation. The parser still accepts partial files; $T_C$ is not
  checked.
- **C++:** `require_total_knowledge(vars, t_in, t_out)` (`include/ltlf_ek/product.hpp`).
- **Do not call it:** validation (that is `validate_product_inputs`), completeness check.

### Product
- **`main.tex`:** $P$ (Methods 1 & 2); states $S\times Q_{in}\times Q_{out}$
  (generalized in code to $S\times Q_1\times\cdots\times Q_n$).
- **Definition:** the Goal automaton crossed with both knowledge transducers,
  keeping only consistent transitions (a non-consistent letter is skipped, as in
  all methods — `\cref{def:consistency}`, §206; partiality note §214). The knowledge
  transducers are total here (*Totality check*); a skipped letter comes from
  inconsistency, or from a partial $T_C$ / internal automaton.
- **C++:** `ProductState` (a struct — `unsigned goal` + `std::vector<unsigned>
  taus` — generalized to N transducers), the reusable `agreeing_successor`
  (lazy per-letter step) and `build_product` (eager per-letter driver → neutral
  map) in `product.hpp`, plus the `*Product` synthesis classes. See
  `docs/prd/transducer-product.md`. The **symbolic** builder is
  `build_product_symbolic(goal, taus, init)` → `ProductGuards` (new;
  `docs/prd/symbolic-dfa-product.md`), which computes the per-destination guards
  directly from `delta_edges`/`emits_region` + Goal out-edges, no minterm loop;
  `DfaProduct` uses it while the per-letter `build_product` stays for
  `verify_controller` and as the build-equivalence reference. The
  **nondeterministic** builder is
  `build_product_nondet(goal, taus, init, alphabet)` → `ProductGuards` (new;
  `docs/prd/nfa-product.md`, landed 2026-07-17): the per-letter driver for a
  **nondeterministic** Goal automaton (the NFA $N$), where one letter yields
  **many** goal successors — for each $s'\in\delta_N(s,v)$ it ORs $v$ into the guard
  of $\langle s',\delta_{in}(q_{in},v),\delta_{out}(q_{out},v)\rangle$, so
  `materialize_product` emits a **nondeterministic** `twa_graph` (later
  subset-determinized by `nfa_to_dfa`, see *Goal automaton determinization*).
  `NfaProduct`-only; precondition `goal` complete (`spot::complete_here`).
  `ProductGuards` is
  the shared neutral per-dst guard map both builds emit
  (`map<ProductState, {bool acc; map<ProductState, bdd> guard}>`);
  `materialize_product(pg, init, dict, vars)` → `spot::twa_graph_ptr` turns it into the game
  automaton (state-based Büchi $F_P$), and `to_guard_map(graph, alphabet)`
  compresses the per-letter `build_product` output into `ProductGuards` (the
  former inline `guards[dst] |= letters[idx]` loop).
  All of the above is the **explicit** *Representation*. In the **mtdfa**
  representation the product is a **language intersection** —
  `spot::product(spot::product(goal_mtdfa, emits_in), emits_out)` over the
  *Output-agreement automaton* of each transducer lifted by
  `spot::twadfa_to_mtdfa` (new; `docs/prd/mtdfa-product.md`). There is **no**
  `ProductState`, `ProductGuards` or `materialize_product` on that route: Spot owns
  the state numbering and terminal encoding, so the *Build-equivalence metamorphic
  oracle* does not apply to it (nothing to diff), and the two representations are
  cross-checked on **realizability verdicts** instead.
  Method **1**'s product in the mtdfa representation is
  `mtnfa_product_to_mtdfa(goal, taus, vars)` → `spot::mtdfa_ptr`
  (`include/ltlf_ek/mtnfa_product.hpp`; `docs/prd/mtnfa-product.md`, **landed**):
  the $\cons$-filtered product of the Goal *MTNFA* with the
  transducers, **fused** with its subset determinization (see *Goal automaton
  determinization*) into one symbolic BFS whose state is $(R,q_{in},q_{out})$ — a
  subset of $S_N$ plus one state per transducer, legitimate by the reachability
  invariant at `main.tex:253`. $\cons$ is applied as the region
  $\bigwedge_k$ `emits_region(q[k])` and the letter space is carved by the
  `delta_edges` guards, so no letter is ever enumerated; `taus` is the same
  N-transducer generalization `build_product*` uses. Like the Method-2 mtdfa route it
  has **no** `ProductState`/`ProductGuards`/`materialize_product` — and, being fused,
  **no intermediate product object at all**, which is why it emits no separable
  `determinize` benchmarking sub-span (contrast `NfaProduct`, which does).
  Method **3.1**'s product is `otf_product_to_mtdfa(phi, taus, vars, dict)` →
  `spot::mtdfa_ptr` (`include/ltlf_ek/otf_mtdfa_product.hpp`;
  `docs/prd/otf-mtdfa-product.md`): the $\cons$-filtered product of the Goal with
  the transducers, where the **Goal side is built on the fly** by *Forward
  progression* — so `\cref{alg:otfdfa_product}`'s $\cons$ filter is fused with the
  Goal **construction** itself, and **no Goal automaton object ever exists**. Its
  BFS state is $\langle[\psi], q_{in}, q_{out}\rangle$ interned on
  `(progress_row([\psi]), q)`; $\cons$ is the region
  $\bigwedge_k$ `emits_region(q[k])` and the letter space is carved by the
  `delta_edges` guards, exactly as in `mtnfa_product_to_mtdfa`, whose skeleton it
  mirrors. Two deviations from `\cref{alg:otfdfa_product}` are deliberate and
  documented in the PRD: acceptance is **transition**-based (the pseudocode's
  state-keyed $F_P$ over-accepts, I4), and a `bddtrue` leaf **collapses to the
  accepting sink**, pruning that branch — which makes $L(P)$ enforce $\cons$ only
  *up to* irrevocable satisfaction, so **there is no language-equality oracle on
  $P$** (verdicts are cross-checked instead, as on every mtdfa build).
  **This makes the builder unsafe to reuse blind:** $L(P)$ is a strict
  **over-approximation** of the true $\cons$-filtered product, sound *only* for a
  consumer that stops at the first accepting transition — `solve_mtdfa` under
  system-controlled termination, and `verify_controller`, whose $Bad$ fixpoint
  never propagates through an accepting state. Any consumer that reads $L(P)$
  itself — **Method 3.2's aggregation above all**, a language-equality oracle,
  model checking over $P$ — gets wrong answers with no diagnostic. The caveat is
  on the declaration in `include/ltlf_ek/otf_mtdfa_product.hpp`, not only here.
  This is the
  third sibling of `build_product_symbolic` / `mtnfa_product_to_mtdfa`; like them
  it has no `ProductState`/`ProductGuards`/`materialize_product`, and like the
  Method-1 mtdfa build it needs **no** final terminal-remap pass (the destination
  index is known when the terminal is emitted).
  **`otf_solve_fused`** (`--otf-solve`, `OtfMtdfaProduct(otf_solve=true)`) is the same
  BFS with game solving fused in: each expanded row feeds a `spot::backprop_graph`
  (one vertex per root, one per internal MTBDD node owned by the controllability
  of its variable) and the build stops as soon as the initial state is decided.
  Unrealizable ⇒ `nullopt` (also when every state is expanded and the initial
  state is still undecided: a loss through a cycle); realizable ⇒ the discovered but unexpanded states are
  padded with `bddfalse` and `solve_mtdfa` extracts the controller. main.tex: none
  (implementation-only). Both paths of `OtfMtdfaProduct::synthesize` record the
  free-form metric `kStatesExpandedMetric` (`"states_expanded"`, the number of
  states whose row was expanded), and `product_mtdfa_roots` is that same count.
  **`simplify_ltlf_formula`** (`--simplify-formula`,
  `OtfMtdfaProduct(…, simplify_formula=true)`) rewrites $\varphi$ alone with Spot's
  LTLf formula simplifier (`spot::ltlf_simplifier`, what `ltlfsynt --simplify-formula`
  runs) before progression; the result is LTLf-equivalent to $\varphi$, so it is sound
  with any transducer. main.tex: none (implementation-only). The bench subjects
  `otf-mtdfa-product-otfsolve-simp` and `otf-mtdfa-product-as-formula-otfsolve-simp` are the
  `--otf-solve` subjects with the knob on.
  **`project_dependent_outputs`** (`--project-dependent-outputs`,
  `OtfMtdfaProduct(…, project_dependent_outputs=true)`) is experimental and a negative result: it gave no
  ≥2× speedup over both the `as-formula` arm and `ltlfsynt` on the hard families (#243,
  `docs/runs/2026-11-14-full-hard-race.md`),
  and is kept so the race's projected arms can be rerun. The known
  outputs leave the controller's choice, each product row substituting
  $X_{dep} := \lambda_{T_{out}}(q)$ so the game is solved over $O_{free}$ only
  (the TACAS'24 mechanism). main.tex: `underspecified` — `def:outdep` has no
  soundness lemma yet, so the theory section does not claim it; §8 of the
  summary paper reports these arms, and the race checks every verdict against the `as-formula` arm
  and `ltlfsynt`. Not the *Projected live-letter region*, a different notion.
  Not `fix_dependent_outputs`, `--fix-dependent-outputs` or "fixed" (that word is
  reserved against *known* outputs; the paper's word is "project … out").
- **Do not call it:** composition, join, cross; for the symbolic pieces, not
  `symbolic_product`/`product_symbolic` (build), `GuardMap`/`product_map`
  (`ProductGuards`), `materialize`/`to_twa` (bare, for `materialize_product`);
  for the nondeterministic build, not `nondet_product`, `build_nfa_product`,
  `build_product_nfa` (for `build_product_nondet`); for the Method-1 mtdfa build, not
  `build_product_mtnfa`, `mtnfa_product` (bare — it *returns* an `spot::mtdfa`, and
  the name must say so), `product_mtnfa_to_mtdfa`, `mtnfa_to_mtdfa` (that is the
  Goal-NFA-alone determinization, a different function); for the Method-3.1 build,
  not `build_product_otf`, `otf_product` (bare — same rule: it *returns* an
  `spot::mtdfa`), `on_the_fly_product`, `otf_mtdfa_product` (that is how the
  `Synthesis` **class** `OtfMtdfaProduct` would be spelled, not the builder);
  for the dependent-outputs knob, not `fix_dependent_outputs`,
  `--fix-dependent-outputs` or "fixed" (see `project_dependent_outputs`).

### Forward progression
- **`main.tex`:** `FP`$(\psi,w)$ returning $(\psi',b)$ (`\cref{alg:fp}`, §`otf`);
  the algorithm **body** is a `TODO` stub — see *Open theory questions*.
- **Definition:** advance a formula by one letter, returning the progressed
  formula $\psi'$ and the bit $b$ = "the trace **ending at** this letter satisfies
  $\psi$". Realized **symbolically**: one MTBDD covering *every* letter at once —
  a **row**, in the *MTDFA* sense of one MTBDD per state — never a per-letter
  call. A leaf of that row is `bddfalse` ($\varphi$ irrevocably violated),
  `bddtrue` (irrevocably satisfied), or a terminal $2\cdot\mathrm{idx}(\psi')+b$;
  so $b$ rides on the **transition**, not on $\psi'$ (two different sources can
  reach the same $\psi'$ with different $b$ — the finding behind
  `docs/prd/otf-mtdfa-product.md` I4).
- **C++:** `ForwardProgression` (`include/ltlf_ek/progression.hpp`), with
  `progress_row(psi)` → `bdd` (the row) and `decode(terminal)` →
  `std::pair<spot::formula,bool>` (the leaf decode); `docs/prd/otf-mtdfa-product.md`.
  A deliberately **single-file** wrapper over
  `spot::ltlf_translator::ltlf_to_mtbdd`: Spot's own header marks that class
  *"Semi-internal… Do not rely on the interface to be stable"*, so confining it to
  one seam — rather than spreading the $2\cdot\mathrm{idx}+b$ decode through the
  product build — **is the point of the type**. `simplify_terms` is pinned true
  and not exposed (see *Canonical representative*).
  **There is no per-letter entry point.** `\cref{alg:fp}`'s per-letter form is
  *derived* — `bdd_restrict(row, v)` then `decode` — the same
  symbolic-vs-per-letter split as `emits`/`emits_region` and `delta`/`delta_edges`,
  except that here only the symbolic form is an API.
- **Do not call it:** derivative, unfold, step; **`progress(psi, w)`** (the name
  this entry reserved until 2026-07-28 — no such function exists or will),
  `progress` (bare), `progress_region` (it returns a **row**, a
  letter→destination map, *not* a region of letters — contrast `emits_region`),
  `ltlf_to_mtbdd` (Spot's own primitive, the same rule that rejects `ltlf2dfa`),
  `FP` / `Fp` as a C++ identifier.

### Canonical representative
- **`main.tex`:** $[\psi]$ (`main.tex:355`, §`otf`) — the representative of $\psi$
  after progression, *"so that semantically equal progressed formulae collapse to
  the same state"*.
- **Definition:** what makes two progressed formulae the **same** state.
  **Inherited from Spot, never computed by us:** it is `propeq_representative` —
  light rewrites ($G\alpha\wedge\alpha\equiv G\alpha$,
  $F\alpha\vee\alpha\equiv F\alpha$, $(\alpha U\beta)\vee\beta\equiv\alpha U\beta$,
  …), then the formula encoded as a BDD over its maximal **temporal** subformulas
  as atoms and interned by that encoding, first-seen-wins. Spot applies it when it
  **mints a terminal**, so `ForwardProgression::decode` already *returns* $[\psi]$.
  It is **propositional** equivalence, weaker than the semantic equivalence
  `main.tex:355` literally claims — flagged for `/theory-review`.
  A second, coarser merge sits **on top** of it in the *Product*: states whose
  **row** is identical are fused (Spot's `fuse_same_bdds`, applied componentwise
  on the goal part).
- **C++:** — (**no identifier**, deliberately. Re-canonicalizing on top of Spot's
  representative would coarsen differently from `spot::ltlf_to_mtdfa` and so
  de-sync state counts from the `MtdfaProduct` baseline that Method 3.1 is
  measured against; `docs/prd/otf-mtdfa-product.md` I7.)
- **Do not call it:** normal form, key, hash; **`canonical(psi)`** (the name this
  entry reserved until 2026-07-28 — retired, no such function), propeq (bare, in
  prose — that names Spot's mechanism, not the concept), equivalence class.

### Aggregation
- **`main.tex`:** Method 3.2 / 3.3 — key states on $[\psi]$ alone, collapsing
  transducer states.
- **Definition:** merge product states sharing a formula part; bounds size by
  the original DFA but **loses knowledge**. The rule is Alg 3.2's **first-rep merge**:
  the first transducer-state pair to reach $[\psi]$, in Method 3.1's breadth-first
  order, is its **representative**, and the representative's `cons` filters the letters
  for every history that ends at $[\psi]$.
  A **conflict** is a transducer-state vector that reaches a known $[\psi]$ and differs
  from its representative (compared directly, no equivalence classes); the build reports it
  as `had_conflict`. With no conflict the merged game is Method 3.1's product, so its verdict
  and controller are exact. After a conflict the merged game can be wrong in **both**
  directions. The three answers: **realizable** (a controller: no conflict and the merged game
  won, or a conflict and `verify_controller` against the real T_in/T_out, the **gate**,
  passed); **unrealizable** (no conflict and the merged game lost); **unknown** (a conflict and
  either the gate failed, `gate_failed`, or the merged game lost, `merged_game_lost`).
- **C++:** `otf_agg_product_to_mtdfa(phi, taus, vars, dict, had_conflict)` → `spot::mtdfa_ptr`
  (the merged product); `otf_agg_solve(phi, vars, t_in, t_out)` → `OtfAggResult`
  (`std::optional<Controller> controller`, set iff realizable;
  `std::optional<OtfAggUnknownReason> unknown_reason`, set iff unknown; `had_conflict`);
  `enum class OtfAggUnknownReason { gate_failed, merged_game_lost }`;
  `UnknownVerdict`, the exception `OtfMtdfaAggProduct::synthesize` throws on unknown,
  because its `std::nullopt` means unrealizable. All in
  `include/ltlf_ek/otf_mtdfa_agg_product.hpp`.
- **Do not call it:** minimization, dedup, quotient.

### T_in Moore quotient
- **`main.tex`:** none (implementation-only; a research-note measurement).
- **Definition:** the coarsest merge of `t_in` states that agree on the observed
  valuation (λ) and, letter by letter, on their successors' blocks — the smallest
  `t_in` with the same observable behaviour. Unlike *Aggregation* it never loses
  knowledge: it merges states of the *transducer*, not product states on ψ.
- **Python:** `quotient(...)`, `encode(..., moore_quotient=True)` in `scripts/fond_encode.py`.
- **Do not call it:** minimization (reserved against *Aggregation*'s list), aggregation.

### Knowledge-equivalent
- **`main.tex`:** `\cl` note after `\cref{alg:otfdfa_agg_product}` (§3.2).
- **Definition:** two transducer-state pairs `(q_in, q_out)` are knowledge-equivalent
  when they enable the same letters (`cons`), and the successors on each enabled
  letter are again knowledge-equivalent. In other words, a bisimulation over
  `Q_in × Q_out`, analogous to *T_in Moore quotient*.
- **Use:** if every two pairs that reach the same `[psi]` in the unmerged product
  are knowledge-equivalent, *Aggregation* loses nothing, under any merge rule.
- **C++:** — (none yet).
- **Do not call it:** cons-bisimilar, residual-equal, equivalent (bare).

### Game solving (SolveDfa)
- **`main.tex`:** `SolveDfa`$(P)$ (Methods 1 & 2, `alg:nfa_product:solve`
  / `alg:dfa_product:solve`); black-boxed, returns the controller $C$.
- **Definition:** solve the product game $P$ — the system tries to reach $F_P$ —
  and extract the `Controller`, or report unrealizable; a thin wrapper over
  Spot's synthesis pipeline (`set_synthesis_outputs` → `split_2step` →
  `solve_game` → `solved_game_to_mealy`). The $\Ofree$ variables are the
  synthesis outputs; the arena input partition ($\Ifree$ vs full $\mathcal{I}$)
  is a deferred `/theory-review` question (tracked in
  `docs/prd/dfa-product.md`).
- **C++:** per *Representation*, both → `std::optional<Controller>` (`nullopt` =
  unrealizable) —
  - **explicit:** `solve_dfa(product, vars)`.
  - **mtdfa:** `solve_mtdfa(product, vars)` (new; `docs/prd/mtdfa-product.md`),
    wrapping `set_controllable_variables` → `mtdfa_winning_strategy` →
    `mtdfa_strategy_to_mealy`. **Precondition:** the *Turn order* AP-ordering
    contract (`require_turn_order_aps`) — this route reads turn order off the BDD
    variable order alone, and a violation returns a wrong verdict rather than
    failing.

  Both **solve a product that already exists**. A **third** shape, built for
  Method 3.1 (`docs/prd/otf-mtdfa-product.md`), fuses solving *into* the
  construction: `otf_solve_fused` feeds `spot::backprop_graph` as rows are
  discovered and aborts once the initial state is determined, which is what
  `main.tex:351`'s `\na` calls the missing *"hanging fruit optimization"*.
  See **`otf_solve_fused`** under Method 3.1.

  They differ in **where the governed variables are projected**, and that is the
  interesting part: `solve_dfa` projects **arena-side** (`bdd_exist` per edge
  guard, `src/solve_dfa.cpp:49`), which `solve_mtdfa` **cannot** do — an MTDFA's
  destination lives inside its terminal, so quantifying would cross destinations.
  Instead `solve_mtdfa` makes $\Iknown,\Oknown$ **controllable** ($\cons$ pins each
  to exactly one legal value, so it is a *forced* move, not a real choice) and
  projects **strategy-side**, off the `twa_graph` that `mtdfa_strategy_to_mealy`
  returns. Both discharge the same `main.tex:315` `\na` by different routes — see
  *Open theory questions*.
- **Do not call it:** solve (bare), `solve_game` / `mtdfa_winning_strategy` (those
  are Spot's primitives, not our wrappers), synthesize (that is the `Synthesis`
  method), realize.

## Dependency extraction

The terms below belong to a **separate binary**, `ltlf-ek-deps`
(`docs/prd/output-dependencies-tool.md`), not to any `Synthesis` method: it
*produces* the external knowledge the five methods *consume*. The notion is
adapted from *On Dependent Variables in Reactive Synthesis* (arXiv:2401.11290, tool
`DepSynt`) from infinite-word LTL to $\text{LTL}_f$; both `main.tex` anchors are
**unproved lemmas** (see *Open theory questions*).

### Dependent output set
- **`main.tex`:** $\Xdep$ (`\cref{def:outdep}`, §`outdep`).
- **Definition:** a set of output variables whose value at every step is forced by
  the history together with the current values of *all* other variables — i.e.
  dependent on the *Dependency set* $\Ydep$. It is **subset-maximal, not
  maximum** (finding a maximum one is intractable), so the greedy scan's
  iteration order selects *which* maximal set is returned; that order is
  lexicographic and is a **contract**, since changing it changes the tool's
  output. Distinct from *Governed variables (V)*: $\Xdep$ is an analysis
  **result** that becomes $\Oknown$, not a partition input.
- **C++:** `DependentOutputs::dependent` (`std::set<std::string>`), one member of
  the `dependent_outputs` result alongside the updated `VariablePartition` and the
  emitted $\Tout$.
- **Do not call it:** governed variables / $\mathcal{V}$ / the known set (those are
  the partition notion — see *Governed variables (V)*), dependencies (bare),
  dependent variables (bare — **ambiguous** now that both directions exist; say
  *output*- or *input*-dependent, see *Dependent input set*), maximal set (bare),
  maximum dependent set (it is not maximum).

### Dependent input set
- **`main.tex`:** $\Xdep\subseteq\mathcal{I}$ (`\cref{def:indep}`, §`indep`).
- **Definition:** a set of **input** variables whose value at every step is forced
  by the history together with the current values of the *other inputs* — the
  environment's forced moves, where *Dependent output set* is the system's. It is
  **not** the output notion with a different variable set, and it is **not a
  strengthening** of it: two things change, and both are forced. (1) The analysed
  language is $L(\lnot\varphi)$, not $L(\varphi)$ — an input move is forced on the
  environment exactly when every alternative makes $\varphi$ unavoidable, so the
  analysis runs on the *Violation automaton*. (2) $\Ydep$ is
  $\mathcal{I}\setminus\Xdep$, not $(\mathcal{I}\cup\mathcal{O})\setminus\Xdep$,
  because $\Sin$ moves **before** the controller and so may not observe the
  current step's outputs — see *Projected live-letter region*. Subset-maximal (not
  maximum) and lexicographic-order-contracted exactly as the output notion; the
  greedy scan does **not** compose from singletons, and $\varphi=F(a\oplus b)$ is
  the witness ($\{a\}$ and $\{b\}$ each input-dependent, $\{a,b\}$ not).
  Becomes $\Iknown$, and is an analysis **result**, not a partition input.
- **C++:** `DependentInputs::dependent` (`std::set<std::string>`), one member of
  the `dependent_inputs` result alongside the updated `VariablePartition` and the
  emitted $\Tin$ (`docs/prd/input-dependencies-tool.md`).
- **Do not call it:** the dependent variables (bare — ambiguous, see above), the
  known inputs (that is $\Iknown$, a *partition* notion — this is what *becomes*
  it), input dependencies (bare), the forced inputs.

### Dependency set
- **`main.tex`:** $\Ydep$ — **two instantiations, one symbol**:
  $(\mathcal{I}\cup\mathcal{O})\setminus\Xdep$ for outputs (`\cref{def:outdep}`),
  $\mathcal{I}\setminus\Xdep$ for inputs (`\cref{def:indep}`).
- **Definition:** the variables $\Xdep$ is dependent **on**. Each direction's
  $\Ydep$ equals $\Sigma_0$ for **its** role, and in both cases that is the whole
  reason extraction emits a *transducer* rather than some new object:
  - **outputs** — once $\Oknown=\Xdep$, $\Ydep=\mathcal{I}\cup\Ofree$, which is
    $\Sigma_0$ for `Role::t_out` (`main.tex:133`). $\Sout$ moves **last** and so
    observes everything; no projection is needed.
  - **inputs** — once $\Iknown=\Xdep$, $\Ydep=\Ifree$, which is $\Sigma_0$ for
    `Role::t_in`. $\Sin$ moves **before** the controller, so $\lambda_{in}$ may
    **not** read $\mathcal{O}$ — which is why the input notion cannot reuse the
    output $\Ydep$, and why its criterion runs on the *Projected live-letter
    region* rather than on $\liveset{s}$ directly.
  **Conflating the two directions' $\Ydep$ is the Moore bug**, not a notational
  slip: using $(\mathcal{I}\cup\mathcal{O})\setminus\Xdep$ on the input side lets
  $\lambda_{in}$ observe the current step's outputs and breaks *Turn order*. It is
  also what makes the input case look like a mere parameter change to the output
  tool, when it is a different language plus a projection.
- **C++:** — (no identifier in either direction; derived from the
  `VariablePartition`, which already determines it, and never stored).
- **Do not call it:** observed slice / $\Sigma_0$ (they coincide **per role**, and
  treating that as one fact is the conflation above), the free variables, the
  remaining variables, $Y$ (bare, in prose).

### Violation automaton
- **`main.tex`:** $\Aneg$ (`\cref{lem:indep-diagonal}`, `\cref{lem:indep-transducer}`).
- **Definition:** a **deterministic** automaton with $L(\Aneg)=L(\lnot\varphi)$ —
  the automaton input-dependency extraction analyses, where output extraction
  analyses the Goal DFA. On it, *live* means the **environment** can still force a
  violation of $\varphi$, so a letter outside $\liveset{s}$ is one the
  **environment** loses by playing — the precise dual of the Goal DFA's reading,
  where it is one the *system* loses by playing. The lemma states it generically
  ("a deterministic automaton"), exactly as `\cref{lem:outdep-diagonal}` does for
  $A$; the commitment to a complete DFA is the implementation's, not the math's.
- **C++:** — (no dedicated constructor; it is
  `ltlf_to_dfa(spot::formula::Not(phi), dict)`). Building it by **translating the
  negation** is a design choice, not a soundness requirement: flipping acceptance
  on the complete deterministic $A_\varphi$ that `ltlf_to_dfa` builds (it calls
  `spot::complete_here`) yields $L(\lnot\varphi)$ (verified, including the
  empty/length-0 cases that `main.tex` never fixes — see *Open theory
  questions*), but translation is the definition here and O5-in's state-index
  comparison needs both sides to call the same `ltlf_to_dfa`.
  Completeness is required at emission — $\delta_{in}$ **is**
  $\delta_{\Aneg}$ of the complete automaton, so never purge before emitting.
- **Do not call it:** the negated DFA (that names the construction, not the
  concept), the complement automaton (it names a construction the code does
  not use: the automaton is built by translation, not by complementing
  $A_\varphi$), the environment automaton, $A_{\lnot\varphi}$ (bare, in prose).

### Live-letter region
- **`main.tex`:** $\liveset{s}$ (`\cref{lem:outdep-diagonal}`).
- **Definition:** at a state $s$ of the Goal DFA, the region of letters whose
  successor is **live**. It is the object both halves of extraction run on:
  dependency holds iff every reachable live $s$ has $\liveset{s}$ **functional**
  from $\Ydep$ to $\Xdep$ (*Determinacy witness*), and $\liveset{s}$ **totalised**
  with a default cube *is* the emitted $\lambda_{out}$
  (`\cref{lem:outdep-transducer}`).
  **Liveness is reflexive, and the construction needs that:** some accepting state is
  reachable from $s$ **including $s$ itself**, so an accepting $s$ is live even
  when every successor of $s$ is dead. Reflexivity is what places the **last**
  letter of a trace in the $\liveset{s}$ of the state that emits it: under an
  irreflexive reading, $\varphi=\lnot X[!]\mathtt{tt}$ over $\mathcal{I}=\{a\}$,
  $\mathcal{O}=\{x\}$ gives every state an empty region and so reports $\{x\}$
  dependent, which `\cref{def:outdep}` denies. The price is that $\liveset{s}$
  may be **empty at a live $s$** — exactly at a *terminal accepting state*, where
  $L(\varphi)$ is finite (e.g. $\varphi=a\wedge\lnot X[!]\mathtt{tt}$). That is
  **legal, not a contradiction**: no trace of $L(\varphi)$ reads a letter there,
  so the state carries no constraint (vacuously functional — see *Determinacy
  witness*) and $\lambda_{out}$ defaults every letter. Read
  $\liveset{s}=\emptyset$ at non-live $s$ too, so $\lambda_{out}$ is defined at
  every state of the complete $\delta_{out}$. Asserting the *negation* of this
  — "a live state must have a live successor" — aborts Debug builds on any
  finite-language $\varphi$ (fixed `9f8d295`); the strongest true invariant is
  the disjunction *live **non-accepting** ⇒ has a live successor*.
  Liveness is computed by our own backward BFS from `state_is_accepting`, **not**
  `spot::purge_dead_states` — that primitive is Büchi ("reaches an accepting
  *cycle*") and `ltlf_to_dfa` gives final states no absorbing self-loops, so it
  would purge $F_D$ outright. The BFS must **skip `bddfalse` edges**: an
  unsatisfiable guard can never be taken, so it must not propagate liveness, and
  such edges do occur here (the terminal accepting state of
  $(a\leftrightarrow x)\wedge\lnot X[!]\mathtt{tt}$ carries a `bddfalse`
  self-loop). Independent of $\Xdep$, hence computed once outside the greedy loop.
- **C++:** — (no public identifier; file-local to the extraction, computed from
  the Goal DFA's out-edges and the live-state set).
- **Do not call it:** `emits_region` (that is a **transducer**'s λ-agreement
  region over $\Sigma_0\cup\Sigma_1$ — a different object on a different automaton;
  see *Output agreement*), live edges, useful letters, surviving letters, the
  guard union (that would ignore liveness, which is precisely what makes the
  guard work).

### Projected live-letter region
- **`main.tex`:** $\liveproj{s}$ (`\cref{lem:indep-diagonal}`).
- **Definition:** the *Live-letter region* of the *Violation automaton* with
  $\mathcal{O}$ **existentially projected away** — the letters over $\mathcal{I}$
  the environment may still play. The quantifier is $\exists$, and it is the
  formal content of the **Moore restriction**: $\lambda_{in}$ commits $\Xdep$
  knowing only the history and the current $\Ifree$, so a value of $\Xdep$ counts
  as available to the environment when **some** completion by the outputs extends
  the history to a violation of $\varphi$.
  **$\forall$ is wrong, not merely stricter.** At a state whose live letters are
  $(a\wedge b\wedge x)\vee(a\wedge\lnot b\wedge\lnot x)$ (with
  $a,b\in\mathcal{I}$, $x\in\mathcal{O}$) the environment has two genuine options
  for $b$, yet neither survives both values of $x$ — so a universal reading finds
  no available value, passes the *Determinacy witness* test vacuously, and reports
  $\{b\}$ input-dependent. The emitted $\lambda_{in}$ would then forbid the
  environment a move plain synthesis grants it. Every liveness caveat of
  *Live-letter region* carries over verbatim, reflexivity included: $\liveproj{s}$
  may be **empty at a live $s$**, and that is legal and carries no constraint.
- **C++:** — (no public identifier; file-local to the shared extraction core, one
  `bdd_exist(live_region_s, output_cube)`, after which *Determinacy witness*
  applies verbatim because the result ranges over $\Ifree\cup\Xdep=\mathcal{I}$).
- **Do not call it:** $\liveset{s}$ / *Live-letter region* / `live_region` (that is
  the **unprojected** region over $\mathcal{I}\cup\mathcal{O}$ — conflating them is
  exactly the Moore bug), the input region, the observable region.

### Output-dependency extraction
- **`main.tex`:** `\cref{lem:outdep-transducer}` (the construction);
  `\cref{def:outdep}`, `\cref{lem:outdep-diagonal}` (what it decides). No
  algorithm name — it is not one of *The five methods*.
- **Definition:** find a *Dependent output set* of $\varphi$ and materialise it as
  external knowledge: greedy lexicographic accumulation over $\mathcal{O}$, each
  candidate $\Xdep\cup\{z\}$ tested by the *Determinacy witness* on every
  reachable live state's *Live-letter region*. **The accumulated $\Xdep$ must be
  used** — dependence of singletons does not compose ($G(x\leftrightarrow y)$:
  each of $\{x\},\{y\}$ is dependent, $\{x,y\}$ is not). Emits $\delta_{out}$ =
  the **complete** Goal DFA and $\lambda_{out}$ = the totalised
  $\liveset{s}$; **both totalities are soundness requirements**, since by
  `\cref{def:consistency}`'s partiality clause a missing $\delta$ or $\lambda$
  makes a letter inconsistent for *every* party — so a partial $\Tout$ would
  delete $\Ifree$ letters and illegally constrain the environment, which is
  $\Tout$'s single most dangerous failure mode.
- **C++:** `dependent_outputs(phi, partition, dict)` → `DependentOutputs`
  (`include/ltlf_ek/dependent_outputs.hpp`), driven by the `ltlf-ek-deps` binary
  (`docs/prd/output-dependencies-tool.md`). Emits **two** artifacts — the
  transducer file and an updated part file — because the format stores no
  $\Sigma_0/\Sigma_1$ (see *Print a transducer*). Under `--direction out` the
  binary **owns** the `output_free`/`output_known` keys and passes
  `input_free`/`input_known` through verbatim, which is what lets it compose with
  *Input-dependency extraction* on disjoint keys.
- **Do not call it:** `find_dependencies`, `extract_knowledge`,
  `maximal_dependent_set` (it also returns the partition and the $\Tout$, not just
  the set), `depsynt` (that is the LTL tool this adapts, not ours — the same rule
  that rejects `ltlf2dfa`), `output_dependencies` (the PRD *file* name is prose;
  the identifier names the **result** — the dependent outputs), `OutputDependencies`
  (for the struct — it holds the dependent outputs, hence `DependentOutputs`).

### Input-dependency extraction
- **`main.tex`:** `\cref{lem:indep-transducer}` (the construction);
  `\cref{def:indep}`, `\cref{lem:indep-diagonal}` (what it decides). No algorithm
  name — like its sibling, it is not one of *The five methods*.
- **Definition:** the environment-side sibling of *Output-dependency extraction*:
  find a *Dependent input set* of $\varphi$ and materialise it as a $\Tin$. Same
  greedy lexicographic accumulation with the same non-composition of singletons
  (witness $F(a\oplus b)$), and the same *Determinacy witness* test — but run over
  $\mathcal{I}$, on the *Violation automaton*, against the *Projected live-letter
  region*. Emits $\delta_{in}$ = the **complete** $\Aneg$ and $\lambda_{in}$ = the
  totalised $\liveproj{s}$.
  **Totality is a soundness requirement here too, but it fails in the opposite
  direction**, and that is worth stating because the reflex carried from the
  output side is wrong: there, a partial $\lambda_{out}$ deleted letters and
  illegally constrained the *environment*; here, an observation $\liveproj{s}$
  leaves uncovered is one the environment has **already lost**, so a partial
  $\lambda_{in}$ deletes exactly the environment's losing moves, hands it a
  strictly stronger position than plain synthesis does, and turns a realizable
  $\varphi$ apparently unrealizable. The sharpest case is a non-live $s$, where
  $\liveproj{s}=\emptyset$ and *every* observation is uncovered.
- **C++:** `dependent_inputs(phi, partition, dict)` → `DependentInputs`
  (`docs/prd/input-dependencies-tool.md`), driven by the same `ltlf-ek-deps`
  binary under `--direction in`. It **owns** the `input_free`/`input_known` keys
  and passes the output keys through verbatim — the mirror of its sibling, hence
  the disjoint-key composition.
- **Do not call it:** input dependencies (bare), `dependent_variables` /
  `find_dependencies` (bare — ambiguous across directions), `InputDependencies`
  (for the struct — it holds the dependent inputs, hence `DependentInputs`),
  the assumption extractor (a $\Tin$ from $\varphi$ is not an *assumption* in the
  $\psiin\rightarrow\varphi$ sense).

## The five methods

| Term | `main.tex` | C++ (explicit) | C++ (mtdfa) |
|---|---|---|---|
| NFA product | Method 1 (§nfa) | `NfaProduct` | `MtnfaProduct` |
| DFA product | Method 2 (§fulldfa) | `DfaProduct` | `MtdfaProduct` |
| On-the-fly DFA product | Method 3.1 (§otfdfa) | `OtfDfaProduct` (unbuilt) | `OtfMtdfaProduct` |
| On-the-fly aggregated | Method 3.2 (§otfagg) | `OtfAggProduct` (unbuilt) | `OtfMtdfaAggProduct` |
| Dynamic aggregation | Method 3.3 (§dynamicagg) | `OtfDynAggProduct` | — |

Common interface: `Synthesis::synthesize(phi, vars, t_in, t_out)`.

**Five rows, five methods.** The last two columns are the *Representation* axis
(below), **not** more methods — a sixth row would assert a sixth method, which is
exactly what `MtdfaProduct` is not. Methods 1, 2 **and 3.1** have mtdfa
implementations
(`docs/prd/mtnfa-product.md` — `MtnfaProduct`, landed;
`docs/prd/mtdfa-product.md` — `MtdfaProduct`, landed;
`docs/prd/otf-mtdfa-product.md` — `OtfMtdfaProduct`). `main.tex:350`'s `\na`
anticipated one for Method 3, and that PRD **is** the anticipated adjustment,
made in code first — `main.tex` still commits to no MTDFA definition. Method 3.1
is the first cell where the **explicit** column is deliberately left unbuilt:
*Forward progression* yields an MTBDD natively, so flattening it into a
`twa_graph` only to re-solve would be pure loss.
`make_synthesis_method` (`cli.hpp`) selects a **cell**: `--dfa-product` →
`DfaProduct`, `--mtdfa-product` → `MtdfaProduct`, `--nfa-product` → `NfaProduct`,
`--mtnfa-product` → `MtnfaProduct`, `--otf-mtdfa-product` → `OtfMtdfaProduct`.
That flag shape names a
method×representation cell rather than a method, and is a **known wart** — it does
not scale (a Method-3 mtdfa route would want `--mtdfa-otf-dfa-product`). Accepted
deliberately over an orthogonal `--representation=` selector; **revisited 2026-07-27**
when `MtnfaProduct` made a second method gain an mtdfa route, and **kept**: the two
mtdfa flags stay unambiguous because each representation has its own automaton type
in the name (`mtdfa` / `mtnfa`), so the wart is still latent rather than live. It
becomes live at Method 3, whose three sub-methods would need six flags.
**Revisited again 2026-07-28** at Method 3.1 — the predicted moment — and **kept a
third time**, on the same test: `--otf-mtdfa-product` keeps the automaton type in
the name, so it names its cell unambiguously, and the still-unbuilt explicit cell
keeps the reserved-not-wired `--otf-dfa-product` (`src/cli.cpp`'s
`kRecognisedNotWired`). The six-flag scenario is **not** discharged — it returns at
3.2/3.3, which would want `--otf-mtdfa-agg-product` and
`--otf-mtdfa-dyn-agg-product`. Re-decide there, not here.
**Re-decided 2026-12-25** for Method 3.2 (#499): `--otf-mtdfa-agg-product` → `OtfMtdfaAggProduct`,
on the same test. The unbuilt explicit cell keeps the reserved `--otf-agg-product`.

### Representation
- **`main.tex`:** — (no symbol; the `\na` at `main.tex:350` gestures at MTDFA for
  Method 3, but no definition commits to the axis).
- **Definition:** *prose note, not a domain entry* — pinned here to fix the spelling
  and stop drift. Which data structure a method holds its automata in: **explicit**
  (`spot::twa_graph`, see *NFA / DFA for the Goal*) or **mtdfa** (`spot::mtdfa`, see
  *MTDFA*). It is **orthogonal to the method**: `main.tex` has five methods, and a
  representation changes *how* one is executed, never *which* one it is.
  `MtdfaProduct` is Method 2 in the mtdfa representation, `MtnfaProduct` is
  Method 1 in it, and `OtfMtdfaProduct` is Method 3.1 in it — **not** a sixth,
  seventh and eighth method.
  The axis reaches **four** entries: *Goal DFA construction*, *Goal automaton
  determinization*, *Product*, and *Game solving* each name a per-representation C++
  identifier. *Forward progression* is **not** a fifth: it exists only in the mtdfa
  representation (there is no explicit counterpart to pair it against), so it names
  one identifier, not a per-representation pair.
- **C++:** — (no identifier; a modifier, not a type. There is deliberately **no**
  `enum class Representation`: the axis is selected per-method by CLI flag, and each
  cell is its own `Synthesis` class.)
- **Do not call it:** symbolic (**taken** — see *Product*, `build_product_symbolic`,
  which is the *explicit* Method 2's product build, not this axis), method, Method 6,
  backend, mode (reserved for the Mealy/Moore axis), variant, flavour.

## Benchmarking

### Canonical benchmarking stage
- **`main.tex`:** — (no symbol; code-only observability, `docs/prd/benchmarking.md`).
  Benchmarking is infrastructure with no math; the stage *values* alias existing
  spine-algorithm terms.
- **Definition:** one of a small **closed, soft registry** naming the timing axes
  that are **comparable across methods** — `automaton_construction` (*Goal DFA
  construction*, or the future NFA build), `product_construction` (*Product*),
  `game_solving` (*Game solving / SolveDfa*), `aggregation` (*Aggregation*,
  Methods 3.2/3.3 only), `simplification` (Spot's LTLf formula simplifier run
  on $\varphi$, `simplify_ltlf_formula`; only the subjects that simplify emit it),
  `verification` (`verify_controller` run as part of the method itself, Method 3.2's gate
  only; never the `--model-check` run or a test's check). Two methods' same-named canonical stages are comparable
  **only when they charge the same work to it**; a stage only *some* methods emit
  is fine (comparability means "when both emit it, they compare").
  **One live exception, and it is not a bug** (`docs/prd/otf-mtdfa-product.md`,
  2026-07-29): `OtfMtdfaProduct` fuses the Goal construction into the product, so
  it emits **no** `automaton_construction` and its `product_construction` absorbs
  work every other method charges to `automaton_construction`. Comparing
  `product_construction` alone across that boundary is *wrong* — it flatters the
  eager method by exactly the Goal-build cost. Compare
  `automaton_construction + product_construction` **summed**; `game_solving`
  still compares directly. Expect the same of Methods 3.2/3.3, which fuse at
  least as much. The registry is **soft**: adding, renaming,
  or re-mapping a value touches only the enum + its name table + this entry
  (never the generic collector/emitter) and is **not** a PRD-change event. Its
  counterpart is the **free-form sub-span** — an arbitrary-string nested span
  needing no registry change (the "a new phase needs no infra" tier).
- **C++:** `enum class Stage { automaton_construction, product_construction,
  game_solving, aggregation, simplification, verification }` with `stage_name(Stage)` → `std::string_view`
  (`include/ltlf_ek/bench.hpp`). The recording / emission plumbing (`BenchScope`,
  `BenchTimer`, `BenchSpan`, `BenchReport`) is **infra, not a domain concept**, so
  — like the `cli.hpp` CLI plumbing — it gets **no** glossary entry.
- **Do not call it:** phase, step, part (for a canonical stage); metric /
  measurement (that is the recorded datum, not the axis — and the **size** axis is
  *Canonical size metric*, below, not a stage); for the free-form tier,
  not "custom stage" (it is a *sub-span*, not a registry value).

### Canonical size metric
- **`main.tex`:** — (no symbol; code-only observability, `docs/prd/benchmark-suite.md`).
  Like timing, sizes are infrastructure with no math; the metric *values* alias
  existing spine-algorithm terms (*NFA / DFA for the Goal*, *MTDFA*, *Product*,
  *Controller*).
- **Definition:** one of a small **closed, soft registry** naming the **size** axes
  that are **comparable across methods** — the size sibling of *Canonical
  benchmarking stage*, which names the **time** axes. Two methods' same-named size
  metric is comparable **only when they charge the same structure to it**, the
  exact analogue of the stage rule. Three consequences worth stating, because each
  is a way the numbers could go quietly wrong:
  (1) A value names a count **and the representation it was counted on**. An
  explicit-automaton value and a symbolic-mtdfa value **never share a column**:
  `goal_dfa_states` / `product_states` are `twa_graph::num_states()` on an
  explicit automaton, while `goal_mtdfa_roots` / `product_mtdfa_roots` are
  `spot::mtdfa::num_roots()` on a symbolic one. *(Corrected 2026-08-10. This
  entry previously defined `product_states` by **role** — "the structure handed
  to *Game solving*" — and claimed `num_roots()` and `num_states()` were "the
  same unit", so the two representations shared one column. **That claim was
  false**: `num_roots()` excludes the `bddtrue`/`bddfalse` terminal states, and
  Spot ships a separate `mtdfa::num_states()` for exactly this reason. Because
  `ltlf_to_dfa` is `ltlf_to_mtdfa` → `as_twa(state_based=true)` →
  `complete_here`, `DfaProduct` and `MtdfaProduct` were charging one column two
  different counts of the same underlying object — 3 vs 1 on `G(i -> o)`. The
  gap is not constant, and `mtdfa::num_states()` does not close it either,
  because `as_twa`'s state splitting and `complete_here`'s sink remain. No
  accessor makes them commensurable, so the axis split.)*
  (2) **A shared column is a measured claim, not an assumption.**
  `goal_nfa_states` *is* shared by `NfaProduct` and `MtnfaProduct` — verified
  equal on five formulas, because `Mtnfa::states` holds one MTBDD per NFA state
  with set-valued terminals, so nothing inflates or deflates the count. Likewise
  `controller_states`, where all five methods return the same
  `spot::twa_graph_ptr`. Where the unit genuinely differs there is a **separate
  value** — `product_bdd_nodes` counts decision nodes
  (`spot::mtdfa_stats::nodes`) and no explicit-representation cell emits it.
  (3) **An absent metric is absent, never zero.** `OtfMtdfaProduct` builds no Goal
  automaton and so emits no `goal_*` value at all — the same shape as its missing
  `automaton_construction` stage — and an unrealizable run emits no
  `controller_states`. The registry is **soft** on the same terms as *Stage*:
  adding or re-mapping a value touches the enum, its name table and this entry
  only, and is **not** a PRD-change event. Its counterpart is the **free-form
  label**, for a quantity that is not comparable across methods.
- **C++:** `enum class SizeMetric { goal_dfa_states, goal_nfa_states,
  goal_mtdfa_roots, nfa_product_states, product_states, product_states_min,
  product_mtdfa_roots, product_bdd_nodes, controller_states }` with
  `size_metric_name(SizeMetric)` → `std::string_view` and
  `record_size_metric(SizeMetric, std::uint64_t)`
  (`include/ltlf_ek/bench.hpp`). Which method charges which value is the **charge
  table** in `docs/prd/benchmark-suite.md` (B2), not restated here. The recording /
  emission plumbing (`BenchSizeMetric`, the collector) and the benchmark registry
  types (`BenchFamily`, `BenchSubject`, `BenchCase`, `BenchParams`, `BenchRow`) are
  **infra, not domain concepts**, so — like `BenchScope`/`BenchTimer` and the
  `cli.hpp` plumbing — they get **no** glossary entry. The `knowledge-sizes`
  subject records two free-form labels that size a case's inputs rather than a
  method's work: `kTInStatesMetric` (`"t_in_states"`, $\lvert\Tin\rvert$ as the
  delta's state count) and `kPsiInSizeMetric` (`"psi_in_size"`,
  $\lvert\psiin\rvert$ as `formula_node_count`, the formula read as a tree).
- **Do not call it:** metric or measurement **bare** (that is the recorded datum,
  per *Canonical benchmarking stage* above); size *stage* (a stage is the time
  axis); state count (too narrow — `product_bdd_nodes` counts no states);
  statistic; size *class* (that is *Comparability tier*, below).

### Comparability tier
- **`main.tex`:** — (no symbol; code-only, `docs/prd/benchmark-suite.md`).
  **`main.tex` states no LTLf preliminaries at all**, and in particular not the
  LTLf $\equiv$ FO[$<$] $\equiv$ star-free correspondence that tier T3 rests on —
  see *Open theory questions*.
- **Definition:** the **declared** expressibility class of a benchmark family's
  $\Tin$, which governs whether racing an external tool (`ltlfsynt`) on that family
  is a legitimate claim. **T1** — a $\psiin$ exists and is $O(\lvert\tau\rvert)$:
  an honest wall-clock race, the only tier where an external comparison is a claim
  rather than an artifact. **T2** — $\tau$ is aperiodic so a $\psiin$ exists, but
  DFA→LTLf is non-elementary in general: reportable **only** with $\lvert\psi\rvert$
  as a column and never merged into the T1 table, because racing there measures the
  *encoding*, not the method. **T3** — $\tau$ is non-aperiodic, so **no** $\psiin$
  exists at any size: `n/a` **by expressibility**, a capability separation rather
  than a timing result. The essential rule is that a tier is **declared by the
  family and never sniffed at run time**; a T1 family therefore also carries its
  $\psiin$ as data (the hand-authored encodings in `tests/ltlfsynt_oracle_test.cpp`
  are the precedent), and nothing derives a $\psiin$ from a *Transducer*. If T2
  could silently drift into the T1 table, the headline external comparison would
  become dishonest by accident.
- **C++:** `enum class ComparabilityTier { t1, t2, t3 }` with
  `comparability_tier_name(ComparabilityTier)` → `std::string_view`
  (`include/ltlf_ek/bench_suite.hpp`); carried per case as `BenchCase::tier`.
- **Do not call it:** tier **bare** (tier of *what* — the name is the warning that
  a correctness rule rides on it); class, level, difficulty, category;
  encodability (that is the *condition* a tier records, not the declared label);
  and never speak of a tier as *measured* or *detected* — it is declared.

### Prune ratio
- **`main.tex`:** none (implementation-only: a benchmark report column).
- **Definition:** for one case, the number of *reachable* explicit-product states
  built **with** the knowledge over the number built **without** it —
  `product_states` of `dfa-product` over `product_states` of `dfa-product-unpruned`
  (the same Goal, `Iknown`/`Oknown` demoted to free, trivial transducers). Below 1
  where $\cons$ and the transducers cut the product; 1 where the knowledge is inert;
  **above 1** where the world model lives in $\Tin$ (the slippery arms), since the
  knowledge product then carries the transducer's states on top of the Goal's and is
  larger than the knowledge-free one. It is not a "fraction kept"; read a value above
  1 as the knowledge costing states, not saving them. It selects **pruning** cases
  only (ratio below 1, no 0.5 cut); the other kind of case a benchmark selects for is
  a [T_in flip](#verdict-flip). A pruning case may be realizable or unrealizable;
  the ranking, ascending by ratio, marks the verdict. Knowledge counts only when the
  Goal entails it (see [verdict flip](#verdict-flip)).
- **C++:** the `dfa-product-unpruned` bench subject (`src/bench_suite.cpp`); the
  ratio itself is computed by `scripts/sweep_report.py`, not stored. The report
  prints beside it the [as-formula product ratio](#as-formula-product-ratio).
- **Do not call it:** pruning factor, reduction ratio, compression; and not the
  as-formula product ratio, which has its own name.

### Verdict flip
- **`main.tex`:** none (implementation-only: a benchmark selection criterion).
- **Definition:** a case whose [ltlfsynt verdict](#ltlfsynt-verdict) with the
  knowledge differs from its verdict without it. Two directions, named:
  a **T_in flip** is UNREALIZABLE → REALIZABLE once $\psiin$ is assumed (knowledge
  as assumption); a **T_out flip** is REALIZABLE → UNREALIZABLE once $\psiout$ is
  guaranteed (knowledge as guarantee: it only removes controller choice).
  Benchmark selection counts the T_in flip, the second kind of case it selects
  for beside the pruning cases of the [prune ratio](#prune-ratio). A T_out flip
  does not count by itself (#423): a new family needs both kinds of knowledge, and
  the input knowledge decides who wins. A case's size is measured by the
  number of states of the [T_in Moore quotient](#t_in-moore-quotient) of the
  case's `t_in`, because the world model lives in $\Tin$ here, as in the FOND
  domains. Knowledge counts toward either kind of case (pruning or T_in flip)
  only when the Goal entails it: a $\tout$ split counts only then, and knowledge that strengthens the Goal
  formula does not.
- **Python:** the state count comes from `encode(..., moore_quotient=True)` in
  `scripts/fond_encode.py`; the flip itself is read off the two verdicts of a case.
- **Do not call it:** a prune-ratio member, load-bearing.

### Knowledge-as-formula product
- **`main.tex`:** none (implementation-only baseline).
- **Definition:** our method run on the folded formula $\psiin \to \varphi$ with both
  transducers trivial and $I_{known}$, $O_{known}$ demoted to free: the knowledge enters as
  a formula instead of cutting the product, so it poses the same decision problem as the
  knowledge product. It needs a $\psiin$; a case without one skips the subject. It is the
  baseline of the [as-formula product ratio](#as-formula-product-ratio).
- **C++:** the `<method>-as-formula` bench subjects (`dfa-product-as-formula`,
  `nfa-product-as-formula`, `mtdfa-product-as-formula`, `mtnfa-product-as-formula`,
  `otf-mtdfa-product-as-formula`, `otf-mtdfa-product-as-formula-otfsolve`,
  `otf-mtdfa-product-as-formula-otfsolve-simp`) in `src/bench_suite.cpp`.
- **Do not call it:** no-knowledge product, NK, knowledge-free.

### As-formula product ratio
- **`main.tex`:** none (implementation-only: a benchmark report column).
- **Definition:** for one case, `product_states` of `dfa-product` over
  `product_states` of `dfa-product-as-formula`: the knowledge product against the product
  of the `-as-formula` instance, which folds $\psiin$ into the Goal and so poses the same
  decision problem. It needs a $\psiin$, which the T2 families lack (the report
  prints n/a). It differs from the [prune ratio](#prune-ratio) wherever the world
  model lives in $\Tin$.
- **C++:** computed by `scripts/sweep_report.py`, not stored.
- **Do not call it:** prune ratio, the `-as-formula` ratio.

The report prints beside it the same ratio over [minimized product
states](#minimized-product-states), the *minimized as-formula product ratio*.

### Minimized as-formula product ratio
- **`main.tex`:** none (implementation-only: a benchmark report column).
- **Definition:** for one case, `product_states_min` of `dfa-product` over
  `product_states_min` of `dfa-product-as-formula`: the [as-formula product
  ratio](#as-formula-product-ratio) with both products Moore-minimized before their
  states are counted, the completion sink counted on neither side (see
  [minimized product states](#minimized-product-states)).
- **C++:** computed by `scripts/sweep_report.py` (`as_formula_ratio_min`), not stored.
- **Do not call it:** prune ratio, minimized prune ratio.

### In-process speedup
- **`main.tex`:** none (implementation-only: a benchmark report column).
- **Definition:** for one family at one N, the median over cells of `otf-mtdfa-product-as-formula`
  wall-clock median over `otf-mtdfa-product` wall-clock median, both timed in process, so
  no subprocess startup floor enters either side. Both run the same on-the-fly solver, the
  `-as-formula` one on $\psiin \to \varphi$. A cell where the `-as-formula` subject timed out is left out of
  the figure and reported as a lower bound in a note. It is n/a for a family without a
  $\psiin$.
- **Do not call it:** the speedup, which is over ltlfsynt and timed around a subprocess.

### Explored-roots ratio
- **`main.tex`:** none (implementation-only: a benchmark report column).
- **Definition:** for one family at one N, the median over finished cells of
  `product_mtdfa_roots` of `otf-mtdfa-product` over that of `otf-mtdfa-product-as-formula`: how much of
  the arena the on-the-fly solver explores with the knowledge against with $\psiin$ folded
  into the Goal. It is n/a for a family without a $\psiin$.
- **Do not call it:** the as-formula product ratio, which counts reachable `product_states` of the
  full products, not the roots an on-the-fly solve explored.

### Failed cell (`FAILED_mem`, `FAILED_fail`)
- **`main.tex`:** none (implementation-only: a benchmark report row).
- **Definition:** the stage of a sweep cell whose every repeat failed (the child threw, died by a
  signal, exited nonzero, or sent a truncated payload; a timeout is separate). `FAILED_mem` iff the
  last failure threw `std::bad_alloc` / `std::length_error` or died by a `SIGKILL` the bench did not
  send; `FAILED_fail` otherwise. Its `ns` is the shortest time to failure over the failed repeats and
  `timed_out` is false. A `PARTIAL_FAILED_k_of_K` row keeps its stage name and carries the same
  `failure_message`.
- **C++:** the `stage` string of a `TimingRow` in `src/ltlf_ek_bench.cpp`; kind is `FailureKind`.
- **Do not call it:** crash row, OOM row.

### `failure_message`
- **`main.tex`:** none (implementation-only: a benchmark report field).
- **Definition:** on a `FAILED_*` / `PARTIAL_FAILED_*` row, the exception's dynamic type plus
  `what()`, or `signal_N` / `exit_N` / a pipe-or-fork detail when there was no exception.

### `failed_mem_count`, `failed_fail_count`
- **`main.tex`:** none (implementation-only: provenance fields).
- **Definition:** the number of failed repeats over the whole sweep, by kind (`mem` / `fail`). Any
  `failed_fail_count > 0` makes `ltlf-ek-bench` exit 4 (3 when a verdict finding also holds); `mem` alone does not.

### ltlfsynt internal time
- **`main.tex`:** none (implementation-only: a benchmark quantity).
- **Definition:** the sum of the stage times `ltlfsynt --verbose` prints on stderr (for example
  `translation to MTDFA (1 roots, 0 APs) took 0.004 seconds`, and in full synthesis of a realizable
  spec `Mealy machine (1 states) created in 0.001 seconds`): the solver's work without process
  startup. It is missing, never 0, when the stage lines are missing or unparseable or the run
  timed out. The race JSON also lists the stage sum of every finished repeat that printed stage
  lines as `ltlfsynt_internal_repetition_ns`; the list is empty when none did, and the median is
  missing whenever a repeat lacked its stage lines, so the list can be shorter than the repeats.
- **C++:** `LtlfsyntVerbose::internal_ns` (`include/ltlf_ek/ltlfsynt_verbose.hpp`), read from
  the transcript by `parse_ltlfsynt_verbose`, which returns a `LtlfsyntVerbose`.
- **Do not call it:** ltlfsynt time, which is timed around a subprocess and includes the startup floor.

### ltlfsynt verdict
- **`main.tex`:** none (implementation-only: a benchmark quantity).
- **Definition:** whether a full-synthesis `ltlfsynt` run found the spec realizable, read from its exit
  code and stdout: `REALIZABLE` first on stdout with exit code 0 (the strategy follows), or exactly
  `UNREALIZABLE` with exit code 1. Missing for any other combination.
- **C++:** `parse_ltlfsynt_verdict` (`include/ltlf_ek/ltlfsynt_verbose.hpp`), returning
  `std::optional<bool>`.
- **Do not call it:** ltlfsynt internal time, which comes from stderr.

### Subject verdict
- **`main.tex`:** none (implementation-only: a benchmark quantity).
- **Definition:** whether a sweep subject found its instance realizable: `synthesize` returned a
  controller. Missing for a subject that skipped, timed out or failed. A subject may instead answer
  **unknown** (`otf-mtdfa-agg-product` only: the merged game was lost, or the verification gate
  failed): an outcome of its own, recorded with its reason, neither a failure nor a mismatch, and
  not changing the exit status. Unknown beside an answer in one cell's repetitions is a
  `repetition_disagreement`. The sweep checks it against
  the family's declared verdict, against every other finished method's on the same instance
  (`dfa-product-unpruned` excluded: it ignores the knowledge and decides a different game, so its
  verdict is recorded, never compared) and against the cell's other repetitions; a disagreement is
  recorded in the report, printed on stderr and ends the run with exit status 3 (a finished sweep with only a `fail`-kind cell exits 4).
- **C++:** `kVerdictMetric` (`"verdict_realizable"`, `include/ltlf_ek/bench_suite.hpp`), the row a
  subject reports it under; the report's `verdicts` array, whose entries carry `declared_verdict`,
  `declared_mismatch` (the verdict differs from the declared one), `repetition_disagreement` (the
  cell's repetitions disagree), and, for `otf-mtdfa-agg-product`, `outcome` (`realizable`,
  `unrealizable` or `unknown`; absent when the repetitions disagree), `unknown_reason`
  (`gate_failed` or `merged_game_lost`) and `had_conflict` (the merged build saw a conflict). Their
  rows are `kHadConflictMetric` (`"had_conflict"`) and `kUnknownReasonMetric` (`"unknown_reason"`,
  recorded instead of `kVerdictMetric`; coded by `unknown_reason_code` / `unknown_reason_name`); the `cross_method_disagreements` array; and the counts
  `declared_verdict_mismatch_count`, `cross_method_disagreement_count` and
  `repetition_disagreement_count`.
- **Do not call it:** [ltlfsynt verdict](#ltlfsynt-verdict), which is ltlfsynt's alone. Nor
  `verdict_mismatch_count`, which counts only ltlfsynt's disagreements with the declared verdict;
  `declared_verdict_mismatch_count` counts the EK and as-formula subjects'.

### Stage sum
- **`main.tex`:** none (implementation-only: a benchmark figure).
- **Definition:** the in-process sum of the canonical stages a subject runs (goal automaton,
  product construction, game solving, and `simplification` for the `-simp` subjects), as the
  `wall_total` row of a sweep; formula parsing and process startup are not in it. Reported as a
  median with its min--max over the repetitions.
- **C++:** `stage_sums` in `scripts/summary_paper_tables.py`.
- **Do not call it:** the wall-clock time, which includes startup.

### ltlfsynt internal speedup
- **`main.tex`:** none (implementation-only: a benchmark report column).
- **Definition:** for one family at one N, the median over cells of [ltlfsynt internal
  time](#ltlfsynt-internal-time) over the EK subject's [stage sum](#stage-sum) median (the paper's
  fig:speedup, `scripts/summary_paper_tables.py` `speedup`). `scripts/sweep_report.py`
  (`internal_speedup`) still computes it over the wall-clock median. A cell without an internal
  time is left out.
- **C++:** computed by the scripts above, not stored.
- **Do not call it:** the speedup, which is over ltlfsynt's wall-clock and includes its startup floor.

### Minimized product states
- **`main.tex`:** none (implementation-only: a benchmark report quantity).
- **Definition:** the number of language-equivalence classes of an explicit
  product's states, by Moore minimization, that can still reach an accepting
  state. Two states are merged when they agree on acceptance and, per destination
  class, on the union of their guards. The **completion sink is counted on neither
  side**: a state with no path to acceptance, and a letter with no edge, are the
  same implicit rejecting class and add nothing. It exists because the raw
  `product_states` of `dfa-product-as-formula` has Spot merge equivalent formula states
  while `dfa-product` keeps every reachable tuple, which biases the
  [as-formula product ratio](#as-formula-product-ratio) against the knowledge product.
- **C++:** `minimized_state_count(const spot::twa_graph_ptr&)`
  (`include/ltlf_ek/product.hpp`), charged by `DfaProduct` to the size metric
  `product_states_min`.
- **Do not call it:** reduced states, DFA size, product size.

### Hard-race output-dependency arm ids
- **`main.tex`:** none (implementation-only: a benchmark arm label).
- **Definition:** the four `scripts/hard_race.py` arms that race the output-dependency
  $T_{out}$, named by where $T_{out}$ comes from (extracted by `ltlf-ek-deps`, or
  hand-written) and `-projected` when the dependent outputs leave the controller's choice
  (`--project-dependent-outputs`) instead of staying in the game.
  - `ek-extracted` — $T_{out}$ extracted by `ltlf-ek-deps`, dependent outputs in the game.
  - `ek-handwritten` — hand-written $T_{out}$, dependent outputs in the game.
  - `ek-extracted-projected` — extracted $T_{out}$, dependent outputs projected.
  - `ek-handwritten-projected` — hand-written $T_{out}$, dependent outputs projected.
- **C++:** none (`ARMS` in `scripts/hard_race.py`; the report fields `projected_failures`
  and `projected_unfinished`).
- **Do not call it:** `ek-derived`, `ek-compact`, `ek-derived-fixed`, `ek-compact-fixed`,
  "fixed arm", `fixed_failures`, `fixed_unfinished`. `docs/runs/2026-11-14-*` keep the old ids (history).

## Testing & oracles

### ltlfsynt reductions
- **`main.tex`:** — (no symbol; test-only, `docs/prd/ltlfsynt-oracle.md`,
  `docs/prd/ltlfsynt-oracle-known-output.md`). The paper states the reduction in the
  `\na` note after `\cref{def:probDefTransducer}`: that definition is equirealizable
  with plain $\text{LTL}_f$ synthesis of $\psiin\to(\varphi\land\psiout)$. The note is
  headed "To be proven", so the equirealizability is a conjecture, not a result
  (`underspecified`: stated but unproven).
- **Definition:** the three names below fix how the oracle hands a known-knowledge
  problem to Spot's `ltlfsynt`, which is what lets it serve as an independent verdict
  oracle. Each is conjectured equirealizable with the known-knowledge problem under
  $\Tin$, $\Tout$ total (enforced by the *Totality check*; see *Open theory questions →
  Partial transducers*). The $\psiin$ and $\psiout$ are hand-paired with the transducer file per
  fixture and never derived from it (see *Faithfulness guard*).
  - **Assumption reduction** — the reduction of a known-input $\Tin$ to the
    $\text{LTL}_f$ assumption $\psiin$ (see *Produced-trace language*), moving $\Iknown$
    to the inputs of a plain synthesis problem $\psiin\to\varphi$.
  - **Guarantee reduction** — the $\Tout$ sibling: $\varphi\land\psiout$, a conjunction
    on the system side rather than an assumption.
  - **Composed reduction** — both together, $\psiin\to(\varphi\land\psiout)$.
- **C++:** the bench is the one production user of the assumption reduction. It builds
  `"(" + psi_in + ") -> (" + phi + ")"` from `BenchCase::psi_in`
  (`include/ltlf_ek/bench_suite.hpp`, required iff the case is tier `t1`; `"1"` when
  absent) for its `ltlfsynt` column in `src/ltlf_ek_bench.cpp`. The guarantee and
  composed reductions have no identifier outside tests. In
  `tests/ltlfsynt_oracle_test.cpp`: `KnownInputOracleTest`
  (`MatchesLtlfsyntUnderAssumptionReduction`), `KnownOutputOracleTest`
  (`MatchesLtlfsyntUnderGuaranteeReduction`), and `MixedOracleTest`
  (`MatchesLtlfsyntUnderComposedReduction`, assumption `kMixedPsiIn`).
- **Test-local helpers, deliberately absent as entries:** the **verdict-flip guard**
  (a `verdict_flip` fixture must flip verdict once $\psiin$ is dropped), the
  **empty-knowledge** corpus
  (`EmptyKnowledgeOracleTest`: bare $\varphi$, no knowledge), and the `Verdict` /
  `IsRealizable` helpers. They name test mechanics, not `main.tex` concepts.
- **Do not call it:** the assumption (bare — that names the *role* of $\psiin$, see
  *Produced-trace language*), ltlfsynt encoding, translation; for the assumption
  reduction also known-input encoding.

### Faithfulness guard
- **`main.tex`:** — (no symbol; test-only, `docs/prd/oracle-faithfulness-guard.md`;
  widened to $\Tout$ by `docs/prd/ltlfsynt-oracle-known-output.md`).
- **Definition:** a mechanical, author-blind-spot-independent cross-check that an
  oracle fixture's produced-trace language $\psi$ and its transducer **file**
  denote the same language, by driving the two artifacts the author already wrote
  against each other — the transducer's run engine (`parse_transducer`) versus
  $\psi$'s finite-$\text{LTL}_f$ membership (`ltlf_to_dfa`) — never a third
  hand-labeled trace (which would inherit the author's blind spot). It is
  **`Role`-generic** (see *Role*): under `t_in` it guards the pair
  $(\Tin,\psiin)$, under `t_out` the pair $(\Tout,\psiout)$, taking its
  observed/produced slices from `sigma_slices` instead of hard-coding
  $(\Ifree,\Iknown)$ — so under `t_out` the enumeration fixes all of
  $\mathcal{I}\cup\Ofree$ per step ($\Tout$'s $\Sigma_0$ legitimately contains
  $\Ofree$) and the mutation flips a single $\Oknown$ bit. Fails iff $\psi$ is too
  **strong** (rejects a trace the transducer produced) or too **weak** (accepts a
  single-bit $\Sigma_1$ mutation of one). Mutation soundness carries across both
  roles because agreement is a **per-trace** predicate, so it does not matter that
  $\Tout$'s $\Sigma_0$ contains system-controlled variables.
  **One caveat, and it matters** (Phase 1 theory review, 2026-08-02): the
  guard's own **negative control** is currently weaker on the $\Tout$ side than on
  the $\Tin$ side. Table J-bad's deliberately over-strong $\psiout$ is
  **unsatisfiable outright**, so the meta-oracle asserting the guard fires proves
  only "it fires on an unsatisfiable formula" — not the $\Tin$ analogue's stronger
  claim that it fires on a genuinely-too-strong *satisfiable* one. Until that
  fixture is replaced (proposed $(\lnot x)\land G(X(x\leftrightarrow a))$; a PRD
  change, **not** done), do not read a green $\Tout$ guard as evidence of equal
  strength to a green $\Tin$ one.
- **C++:** `run_faithfulness_guard(transducer_src, psi, partition, role)` →
  `GuardResult { bool ok; std::string detail; }` (test-local, anonymous namespace
  in `tests/ltlfsynt_oracle_test.cpp`; not a library API). `role` is deliberately
  **not defaulted**: a defaulted `Role` is exactly how a $\Tout$ pair could
  silently be guarded under $\Tin$ slices and pass vacuously.
- **Do not call it:** faithfulness check/test (bare), oracle guard, sanity check;
  for the formula parameter, not `psi_in` (it is `psi` — `role` decides which
  $\psi$ it is).

### Bounded trace check
- **`main.tex`:** none (implementation-only); the satisfaction relation $\models$ it
  evaluates is defined in the summary paper, `sec:background`, which also defines
  $\vee,\to,\leftrightarrow,\oplus,\mathsf{R},\mathsf{W},\mathsf{M}$ as abbreviations
  matching `holds_on_trace` clause for clause.
- **Definition:** deciding whether finite traces satisfy $\varphi$ without any
  automaton, and, on top of that, checking a controller against T_in / T_out by
  enumerating its plays. The semantic half is `holds_on_trace`, a recursive evaluator
  of $\models$ that shares nothing with `ltlf_to_dfa`, Spot's translator or
  progression, and uses no BDDs; the controller check builds BDD letters only to
  query the tables and the strategy, never to evaluate $\varphi$. Column
  "Bounded-checked" marks a result so checked, by either half.
- **C++:** `bounded_trace_check`, `replay_witness`, `BoundedTraceResult`,
  `BoundedOutcome`, `ReplayOutcome` (header `ltlf_ek/bounded_trace_check.hpp`);
  `holds_on_trace(phi, trace)` with `trace[i]` the atom names true at position $i$,
  evaluated at position 0; an empty trace or an operator outside its list throws
  `std::invalid_argument`.
- **Do not call it:** independent check, trace oracle, model check.
- **Controller check:** `bounded_trace_check(phi, vars, t_in, t_out, controller, budget)`
  enumerates the plays of a controller against T_in / T_out breadth-first, one layer
  per step, and evaluates $\varphi$ on each with `holds_on_trace`; it shares no code
  with `verify_controller` or the methods. It returns a `BoundedTraceResult`
  (`outcome`, `depth`, `play`) whose `BoundedOutcome` is `pass` (no open play left),
  `fail` (a play reaches a dead end: the controller has no move) or `inconclusive`
  (more than `budget` steps explored). A T_in or T_out that is partial or
  non-functional throws `std::invalid_argument`. Small instances only; no CLI flag.
- **Witness replay:** `replay_witness(phi, vars, t_in, t_out, controller, witness, budget)`
  unrolls a `Witness` from `verify_controller` against the tables, for at most
  `kReplayUnrollMultiple` times its prefix plus cycle, and returns a
  `ReplayOutcome`: `confirmed`, `refuted` (a letter the tables do not allow, a
  non-empty prefix that satisfies $\varphi$, or a claimed dead end that is not one) or
  `inconclusive` (budget below one unrolling).

### Produced-trace equivalence
- **`main.tex`:** — (no symbol; library API, `docs/prd/engineered-domain-families.md`).
  Decides equality of the *Produced-trace language* $L(\tau)$ and a declared
  $\psi$; it is a **language** statement, and in particular **not** the
  equirealizability of `\cref{lem:indep-transducer}` — see *Open theory questions*.
- **Definition:** the **complete** decision that a *Knowledge transducer*'s
  *produced-trace language* and a declared $\psi$ denote the same language over
  **non-empty** words, by walking a synchronous product of `emits_dfa(tau)` and
  `ltlf_to_dfa(psi)` built on one shared `bdd_dict`, with a missing edge on
  either side read as an implicit rejecting **sink**. It is the complete
  counterpart of the *Faithfulness guard*, which samples single-bit $\Sigma_1$
  mutations and is therefore sound but **not** complete: the guard can miss a
  disagreement no single-bit mutation reaches, this cannot. Both are
  **`Role`-generic** and neither defaults `role`, for the same reason (a
  defaulted `Role` is how a $\Tout$ pair silently gets checked under $\Tin$
  slices and passes vacuously).
  **The empty word is excluded from the verdict and reported on its own field,
  and this is required:** `emits_dfa`'s initial state is final by
  construction (a run of length 0 vacuously agrees with $\lambda$) while the
  repo's $\text{LTL}_f$ convention rejects the empty word, so the two sides
  **always** disagree there. That is a mismatch between two encodings of
  "language", not a fact about any transducer — folding it into the verdict would
  make every call fail. The counterexample is the **shortest** disagreeing
  non-empty word under BFS with letters in `bdd_dict` order, so it is
  reproducible rather than "some" witness.
  Its first use is to make a *Comparability tier* T1 declaration **checked**
  rather than hand-asserted (`docs/prd/benchmark-suite.md` B3): a T1 family
  carries its $\psiin$ as data, and this is what proves the datum honest.
- **C++:** `produced_trace_equivalent(tau, psi, vars, role)` →
  `EquivalenceResult { bool equivalent_on_nonempty; bool empty_word_agrees;
  std::optional<std::vector<bdd>> counterexample; unsigned tau_dfa_states;
  unsigned psi_dfa_states; unsigned product_states; }`
  (`include/ltlf_ek/produced_trace_equivalence.hpp`).
- **Do not call it:** **language-equivalence oracle** — that phrase is *already
  taken*, by `EmitsDfa.LanguageMatchesTheRunOfTauClaim`
  (`tests/emits_dfa_test.cpp:405`), which checks `emits_dfa`'s graph against a
  hand-written reference walker of $\tau$ by **bounded enumeration** (all words
  up to length 4). That one validates the *construction* and is bounded; this one
  validates a *declared $\psi$* and is complete. They are not renames of each
  other, and conflating them loses exactly the bounded-vs-complete distinction
  this API exists to provide. Also not: certificate (bare — that word is already
  doing work for *Controller verifier* in the run reports, and a certificate
  names the object checked, not the checking); equivalence check/test (bare);
  language equality (it is equality on **non-empty** words only, and the
  qualifier is the whole point); faithfulness guard (that is the mutation-based,
  incomplete one); and never speak of it as *sampling*, *approximating*, or
  *spot-checking* — it decides.

### Controller verifier
- **`main.tex`:** — (no symbol; decides the `\cref{def:probDefTransducer}`
  postcondition, §129–131; `docs/prd/controller-verifier.md`).
- **Definition:** the internal linchpin oracle — given $\varphi,\Tin,\Tout$ and a
  synthesized controller $T_C$, decide whether **every trace agreeing with
  $\Tin,\Tout,T_C$ satisfies $\varphi$** (`\cref{def:probDefTransducer}`). Built
  **directly on agreement**, not on the monolithic conjecture (`main.tex:139`);
  checks **reachability of $F_\varphi$ under adversarial env** (a one-player
  $\nu$-fixpoint on the $A_\varphi\times\Tin\times\Tout\times T_C$ product, since
  $T_C$ is fixed), *not* language inclusion. Reuses `ltlf_to_dfa` + `consistent`
  but **never** `solve_dfa`/`solve_game`, so it stays independent of the method it
  audits.
- **C++:** `verify_controller(phi, vars, t_in, t_out, t_c)` (and a `Controller`
  overload) → `VerifyResult { bool ok; std::optional<Witness> counterexample; }`;
  `Witness { std::vector<bdd> prefix; std::vector<bdd> cycle; }` is the
  counterexample lasso (empty `cycle` ⇒ a $\neg F_\varphi$ dead-end).
- **Do not call it:** model checker / model_check (bare — that is the *CLI flag*
  `--model-check`, not the function), checker, validator, `agrees` (that is the
  per-trace strategy-agreement predicate).

### Generated corpus & its grading modes (differential / metamorphic round-trip)
- **`main.tex`:** — (no symbol; test-only harness, `docs/prd/generated-corpus-oracle.md`).
- **Definition:** *prose note, not a domain entry* — these are **generic testing
  methodology** terms (industry-standard differential / metamorphic testing), not
  project domain concepts, so they carry no canonical C++ *domain* identifier;
  pinned here only to fix the spelling and stop synonym drift. A **generated
  corpus** is the fixed-seed list of `(phi, partition, Tin)` cases the generator
  emits; it is graded by two **self-labeling** modes — the **differential** (the
  built `ltlf-ek-synth` vs Spot's `ltlfsynt` must agree on the verdict) and the
  **metamorphic round-trip** (`synthesize`$\to$`verify_controller` must accept the
  controller it produced) — plus the `ltlf_to_dfa` structural free-rider
  (determinism + completeness). The oracle *is* the label; there is no
  hand-authored expected value. (The one pinned value is the byte-identical
  default-corpus checksum, `kGoldenDefaultCorpus*`, which guards the generator's
  determinism, not any verdict.)
- **C++:** the generators and corpus builders are test-local (anonymous
  namespace in `tests/ltlfsynt_oracle_test.cpp`), **not** a library API; only the
  bounded-memory window source is library (below). Test-local: `BuildGeneratedCorpus()` / `GeneratedCase`, the
  generators (`generate_random_formula`, `strengthen_next`, `random_partition`,
  `random_tin`), and the three `GeneratedCorpus.*` / `GeneratedCorpusDifferential`
  test bodies. The co-generated `(T_in, psi_in)` family adds
  `BuildCoGeneratedCorpus()` / `CoGeneratedCase` (test-local), and its
  bounded-memory source is library (`ltlf_ek/window_source.hpp`, shared with
  the `co-generated` sweep family of `src/bench_suite.cpp`): `WindowSource`,
  `WindowKind`, `WindowKindName`, `free_input_name`, `weak_next`,
  `delay_window_source`, `draw_window_source`, `window_tin_file` (the table
  T_in) and `window_psi_in` (the declared psi_in). The test bodies are the
  `WindowSource.*` fixtures (`tests/window_source_test.cpp`) and the `CoGeneratedCorpus.*` /
  `CoGeneratedKnownKnowledgeDifferential` test bodies. No canonical domain
  type — like the *Faithfulness guard*, it names a test artifact, not a
  `main.tex` concept.
- **Do not call it:** fuzzing / property test (bare — it is seeded + self-labeling,
  not shrinking random),
  round-trip test (bare), differential test (bare — pair the noun with *oracle* /
  *round-trip* as above).

### Window source
- **`main.tex`:** none (implementation-only test/bench generator).
- **Definition:** a bounded-memory source: the known atom `target` (`k` for $\Tin$, `x` for $\Tout$) is a total boolean function of a window of at most two `sources` signals over depth at most two (at most four window bits); the members are const / copy / delay / window. `draw_window_source` draws over the free inputs `a0…`; `draw_output_window_source` draws over a caller-passed readable list (Ifree ∪ Ofree, plus `k` in both-transducer mode, since $\Tout$ reads $\Sigma_0 = \mathcal{I}\cup\Ofree$).
- **C++:** `WindowSource`, `draw_window_source`, `draw_output_window_source`, `window_tin_file`, `window_tout_file` (the tables), `window_psi_in`, `window_psi_out` (the guarded weak-X safety formulas; never `X[!]`).
- **Do not call it:** generator (bare).

### Co-generated pair
- **`main.tex`:** none.
- **Definition:** a table and a safety formula built from one window source, denoting the same language by construction — $(\Tin,\psi_{in})$ or $(\Tout,\psi_{out})$; the faithfulness guard checks it.
- **C++:** test-local `CoGeneratedPair` / `CoGeneratedCase` (`tests/ltlfsynt_oracle_test.cpp`); the library side is *Window source*.

### Build-equivalence metamorphic oracle
- **`main.tex`:** — (no symbol; test-only, `docs/prd/symbolic-dfa-product.md`).
- **Definition:** *prose note, not a domain entry* — a **metamorphic** cross-check
  between **two builds of the same method**: `build_product_symbolic` and the
  per-letter `build_product` (compressed via `to_guard_map`) must yield the
  **identical** product game — same reachable `ProductState`s, same acceptance,
  and per-`⟨src,dst⟩` a **BDD-equal** guard (`==`; BuDDy canonicalises, so
  structural equality is semantic). It compares the **game / arena** ($P$, the
  input to `solve_dfa`), *not* realizability and *not* a `Controller` (winning
  strategies are non-unique — not comparable). This is the direct check on the
  symbolic rewrite's likeliest bug class (lost / mis-grouped transitions, the
  `|=`→`=` seeded bug); it complements — does **not** replace — the realizability
  oracles (*Controller verifier*, monolithic baseline, the corpus *differential*).
- **C++:** test-local (no library API); a dedicated assertion plus a library-only
  body over the *Generated corpus*.
- **Do not call it:** **differential** (bare — that is the corpus's *realizability*
  cross-check against `ltlfsynt`, a different oracle), build differential,
  product diff.

---

## Open theory questions (tracked, do not re-flag as novel)

These are the author's own `\na` notes / stubs in `main.tex`; `/theory-review`
is seeded with them:

- **`FP` is unspecified** — `\cref{alg:fp}`'s body is still a `TODO` in
  `main.tex`. **The code now commits to an answer** (`docs/prd/otf-mtdfa-product.md`):
  `FP` is Spot's own LTLf progression, reached through *Forward progression*'s
  wrapper. **`/theory-review` has now ruled (2026-07-29): `underspecified`, not a
  code-bug** — the commitment is sound, but `main.tex` must record four things it
  already depends on. (1) The **weak `X`** reading
  (`FP`$(X\psi,w)=(\psi,\top)$, `FP`$(X[!]\psi,w)=(\psi,\bot)$) — and note
  `main.tex` has **no $\text{LTL}_f$ preliminaries at all**, so this is unwritten
  paper-wide, not merely unwritten in `\cref{alg:fp}`. (2) $b$ rides the
  **transition**, not $\psi'$ (see the next entry). (3) All four corners of
  $\psi'\in\{\mathtt{tt},\mathtt{ff}\}$ against $b$ are reachable —
  $(\mathtt{tt},\bot)$ from `X[!]tt`, $(\mathtt{ff},\top)$ from `!X[!]tt` — so no
  rule may key on $\psi'$ alone; this is exactly why the mtdfa collapse is safe,
  since Spot's constant leaves replace only the *pairs*
  $(\mathtt{tt},\top)$/$(\mathtt{ff},\bot)$. (4) The returned $\psi'$ is already
  $[\psi']$, so `\cref{alg:otfdfa_product}` must not re-apply $[\cdot]$. A `\cl`
  note carrying all four is **written into `latex/main.tex`** (unpushed); the
  `\cref{alg:fp}` *stub itself* is still untouched.
- **Aggregated final-state overwrite** — Alg. "On The Fly Aggregated DFA
  Product": inserting into $F_P$ keyed on $[\psi']$ may be overwritten when the
  same $[\psi']$ later returns $b=\bot$; unresolved whether to remove.
  **Sharpened 2026-07-28 and no longer confined to 3.2** — the same defect is
  present in **un-aggregated** Method 3.1, `\cref{alg:otfdfa_product}` line
  `alg:otfdfa_product:final_insert`, because $b$ is **not a function of**
  $[\psi']$. Witness, verified against the linked libspot: both
  `G(a -> Xb)` and `X[!]G(a -> Xb)` progress under $\{\lnot a,\lnot b\}$ to the
  successor `G(a -> Xb)`, with $b=\top$ and $b=\bot$ respectively — so a
  state-keyed $F_P$ marks that state accepting and the product **over-accepts**.
  The author's uncertainty was therefore well-founded, and the answer is that
  $F_P$ must be **transition**-keyed, not state-keyed. `OtfMtdfaProduct` gets this
  right for free (mtdfa's $2d+b$ terminals), i.e. the implementation is strictly
  more faithful to $\text{LTL}_f$ than the pseudocode.
  **`/theory-review` has now RULED (2026-07-29): confirmed `doc-bug` — the
  pseudocode is unsound as written**, and it produced a strictly stronger
  witness than the one above, needing only a **single source state**:
  $\varphi=(c \wedge G(a \rightarrow Xb)) \vee (\lnot c \wedge X[!]G(a \rightarrow
  Xb))$ with trivial total $\Tin,\Tout$. The letters $\{c,\lnot a,\lnot b\}$ and
  $\{\lnot c,\lnot a,\lnot b\}$ both leave the **initial** state for
  $G(a \rightarrow Xb)$ with $b=\top$ and $b=\bot$; a state-keyed $F_P$ then
  accepts the one-letter word $\{\lnot c,\lnot a,\lnot b\}$, which does not
  satisfy $\varphi$. Under system-controlled termination that is not cosmetic:
  it tells the system it may stop and win where $\varphi$ is false, so
  `SolveDfa` can return a controller *Controller verifier* rejects. Repair:
  either $F_P \subseteq S_P \times 2^{\mathcal{I} \cup \mathcal{O}}$, or widen the
  state with $b$. A `\cl` note is **written into `latex/main.tex`** (unpushed);
  the pseudocode itself is untouched, so **Method 3.2 must fix this before it can
  be built** — it is the first method that cannot dodge it.
- **On-the-fly game solving** — Method 3 builds the product on the fly but still
  solves at the end unless `otf_solve` is set. The same
  `\na` continues (`main.tex:350`): *"This likely requires adjusting the definitions
  for MTDFA usage"* — i.e. the author anticipates a *Representation* change for
  Method 3. **Updated 2026-07-28** (the old "only Method 2 has one today" went
  stale when `MtnfaProduct` landed): Methods 1, 2 and 3.1 all have mtdfa routes
  now, and `docs/prd/otf-mtdfa-product.md` is the Method-3 adjustment the `\na`
  anticipated. Its on-the-fly *solving* (`backprop_graph`, early abort) is built
  behind the `otf_solve` knob (`otf_solve_fused`).
  The engineering half of this `\na` is thus built, but the **definitional**
  half is untouched: `main.tex` still solves at
  the end and still commits to no MTDFA definition. The knob also has a
  counter-argument on record now: 3.1's benchmark win is already ~5000× *and
  flat* where $\cons$ prunes, so on-the-fly solving would optimize a term that is
  no longer the bottleneck there.
- **Governed-variable projection** (`main.tex:315` `\na`) — *"Because the resulting
  game is being limited to transitions consistent with the external knowledge
  transducers, which govern the variable set $\mathcal{V}$, it can project these
  variables out without loss."* The supporting argument is drafted but **commented
  out** (`main.tex:317–318`), so the claim is currently unbacked in the live text.
  Both *Game solving* routes depend on it and discharge it **differently** —
  `solve_dfa` arena-side, `solve_mtdfa` by pinning the variables as forced
  controllable moves and projecting strategy-side. Flagged for `/theory-review`
  (`docs/prd/mtdfa-product.md`). Newly required; not previously listed here.
- **Mealy is baked into the signatures; no Moore option** (`main.tex:105` `\na`) —
  *"these signatures are commiting to a mealy turn order, and are not ready for
  adding a moore option. For that, the signatures would be dependent on the order
  of players."* Newly listed here because Phase 0/Q2 made it concrete rather than
  hypothetical: see *Turn order*. In the **explicit** *Representation* the
  Mealy commitment is structural (`split_2step`), but in the **mtdfa** one it is
  *nothing but* the BDD variable order — inverting that order is exactly what turns
  the game Moore, and it is a silent reinterpretation, not an error. Evidence the
  inversion is all a Moore option would take, mechanically: Spot's own `ltlfsynt`
  selects between the two with one flag on the same machinery
  (`bin/ltlfsynt.cc:481`, `unsigned val = mealy_semantics ? 1 : 2;`, over the
  comment *"For Mealy semantics, inputs should appear first in the MTBDDs. For
  Moore semantics, outputs should be first."*). The *math* is the open part, not
  the plumbing: §100 says the signatures themselves must change. Out of scope for
  `docs/prd/mtdfa-product.md`; `mode` stays reserved for this axis (see *Role*).
- **Trace-termination semantics** (`main.tex:98` `\na`) — `def:probDef` quantifies
  over "every trace that agrees" without saying who ends the trace. Both
  `solve_dfa` and the *Controller verifier* commit to the mainstream
  **system-controlled-termination reachability** reading (De Giacomo–Vardi). They
  **must** share it, or "every `solve_dfa` controller verifies" fails for a
  semantic, not a bug, reason — flagged for `/theory-review`
  (`docs/prd/controller-verifier.md`). `solve_mtdfa` adds a **third** consumer
  carrying **Spot's own** reading (`mtdfa_winning_strategy`); if it diverges,
  cross-method agreement between the two *Representation*s fails semantically
  rather than as a bug. Weak evidence it agrees: `ltlfsynt` runs that machinery and
  the existing differential already passes for `DfaProduct`.
  **Newly required 2026-07-28:** Method 3.1's accepting-sink collapse (a
  `bddtrue` leaf prunes its branch, *Product*) is sound **only** under the
  system-controlled-termination reading — the system reaching irrevocable
  satisfaction may stop there and win. If that reading changed, the collapse would
  have to be revisited, not merely re-benchmarked.

- **Both dependency-extraction lemmas are unproved** (§`outdep`, written
  2026-07-30 under `\cl` notes; `docs/prd/output-dependencies-tool.md`).
  `\cref{lem:outdep-diagonal}` claims the compatible-pair search of
  arXiv:2401.11290 collapses to the diagonal when the Goal automaton is
  deterministic, making the check per-state and linear in $|A|$;
  `\cref{lem:outdep-transducer}` claims the totalised construction is a valid
  $\Tout$ **and** that `\cref{def:probDefTransducer}` with it is equirealizable
  with plain $\text{LTL}_f$ synthesis of $\varphi$. The second is the essential
  one — it is what licenses the end-to-end `ltlfsynt` oracle — and its only
  evidence is that oracle passing, which is empirical, not a proof. Note the
  totality argument **depends on the trace-termination reading** below: the
  defaulted letters lose the system the game only under system-controlled
  termination. Separately, `\cref{lem:outdep-diagonal}` is **underspecified on
  liveness** (found 2026-07-30, via a Debug abort on finite-language $\varphi$):
  it never says whether "reachable" is reflexive, never notes that $\liveset{s}$
  can be **empty at a live $s$**, and leaves $\liveset{s}$ undefined at non-live
  $s$ even though `\cref{lem:outdep-transducer}` needs $\lambda_{out}$ at every
  state of a total $\delta_A$. All three are now settled in *Live-letter region*
  above and in the code (`9f8d295`); the `\cl` note stating them in `main.tex` is
  **written into `main.tex`** (2026-07-31, uncommitted and unpushed) by the
  theory review under `/code-reviewer` on the Phase 3 diff, alongside a second
  note on `\cref{lem:outdep-transducer}` recording that its "outside
  $L(\varphi)$" justification is a statement about prefixes and that its
  equirealizability claim is read under system-controlled termination. The
  citation shift both notes caused has already been repaired by
  `scripts/check-main-tex-refs.py --fix`, including this file's
  `latex/main.tex:624–629` below.
- **Input dependencies need a different notion** — `\cref{def:outdep}` is
  output-only, and $\Ydep$ cannot simply be re-pointed: `Role::t_in` observes only
  $\Ifree$, so a dependent *input* must be dependent on $\mathcal{I}\setminus\Xdep$
  **alone**, ignoring $\mathcal{O}$ — a strictly stronger condition and a
  different algorithm. This is the notion the **commented-out**
  `latex/main.tex:624–629` block gropes toward ("a potential set of dependent
  input variables $D\subseteq I$"), including its own alternative of deciding
  dependence by *counting synthesis strategies*. Left commented — the author's
  call, not to be uncommented by a skill.

**Resolved (kept here so they are not re-flagged as novel):**

- **Line-84 parameter gap** — *resolved.* `main.tex` §86 now names the missing
  variable set as $\Sigma_0\in\{\Ifree,\ \mathcal{I}\cup\Ofree,\ \mathcal{I}\}$
  and writes the intersection $v_t\cap\Sigma_0$; the code's `sigma0_cube`
  instantiates exactly that slice (see *Observed / produced slice*).
- **Partial transducers** — *resolved: total only (#394).* `\cref{def:consistency}`'s
  **partiality clause** ("a missing $\delta$ or $\lambda$ value is equivalent to an
  inconsistent letter") stays valid for every method, and the `std::optional` return
  on `Transducer::delta` / `::lambda` (`nullopt` = undefined) is **final**: a
  non-enabled letter is skipped. But $\Tin$ and $\Tout$ must be **total** (strictly:
  $\delta$ on every full letter, $\lambda$ on every $2^{\Sigma_0}$ valuation, at
  every state), because a partial one makes the folded reduction
  $\psiin\to(\varphi\land\psiout)$ invalid (the O5 witness,
  `docs/runs/2026-08-09-acceptance-mark-edgeless.md`). The *Totality check* rejects it
  at solve entry; partiality survives only for $T_C$ and internal automata.
  - **Terminology note (2026-07-16).** *Enabled* was once its own `main.tex`
    definition (`\label{def:enabled}`, "Enabled letter" = δ **and** λ defined at
    both states **and** $\cons$). An Overleaf update **removed it** and folded
    partiality into `\cref{def:consistency}` itself, so **`def:enabled` no
    longer resolves** and every reference was repointed to `def:consistency`.
    *Enabled* survives as **this project's** term for the same predicate — it is
    ours now, not `main.tex`'s. Cite `def:consistency`, never `def:enabled`.
  - **Resolved 2026-12-19 (#394).** The O5 witness showed partial and total transducers
    are *not* verdict-equivalent: totalizing a $\delta$-dead $\Tin$ via a sink supplies
    consistent letters that flip $\varphi = X[!]\mathtt{tt}$ from unrealizable to
    realizable. The decision is to forbid the partial input, not to model it.

- **LTLf $\equiv$ star-free is not stated in `main.tex`** — and *Comparability
  tier* T3 depends on it. The claim that a benchmark family's non-aperiodic $\Tin$
  (the input-triggered parity toggle) admits **no** $\psiin$ **at any size** rests
  on LTLf $\equiv$ FO[$<$] $\equiv$ star-free / aperiodic. `main.tex` contains no
  occurrence of *star-free*, *aperiodic* or FO[$<$] — consistent with its having no
  LTLf preliminaries at all (see the `FP` entry above). The benchmark suite needs
  the tier only as **declared data**, so nothing in the code depends on the proof;
  but it is a paper-level claim and `docs/prd/benchmark-suite.md` puts it on that
  PRD's Stop-list, off-limits to an unattended run. For `/theory-review`: the
  natural home is a `\cl` note introducing the correspondence. Note the near-miss
  recorded there — "$k$ alternates T,F,T,F" **is** star-free
  (`k & G(k -> X !k) & G(!k -> X k)`) and is not a witness; the toggle must be
  input-triggered.

- **The domain-framing lemma is missing** — a $\Tin$ built from the environment
  assumption $A$ **alone** is claimed sound for **every** task $\gamma$, and
  `main.tex` proves only the single-formula case.
  `\cref{lem:indep-transducer}` gives equirealizability for the formula the
  transducer was *extracted from*; the domain framing that
  `docs/prd/engineered-domain-families.md` rests on reuses one $\Tin$ across
  arbitrary $\gamma$ (there, one grid domain against both a corner goal and a
  centre goal). That generalization is unwritten, and it is the essential step
  of the whole "external knowledge as a reusable domain" story — which is what
  `main.tex`'s Introduction already asserts informally about PDDL domains
  ("*when solving PDDL problems, the domain is external knowledge to the goal*").
  **What does *not* rescue it:** *Produced-trace equivalence* decides
  $L(\Tin) \equiv L(A)$, a **language** fact; equirealizability of the two
  *synthesis problems* is a strictly stronger claim and is not implied by it.
  On that PRD's Stop-list (item 6), off-limits to an unattended run; scheduled as
  Thursday-night theory work in `docs/plans/2026-08-17-week.md`.
