# LTLf Synthesis with External Information

C++ implementation of the synthesis methods described in `main.tex`: given an
$\text{LTL}_f$ Goal $\varphi$ over inputs $\mathcal{I}$ and outputs $\mathcal{O}$
and two external-knowledge transducers $T_{in}, T_{out}$, synthesize a
controller $T_C$ such that every trace agreeing with $T_{in}, T_{out}, T_C$
satisfies $\varphi$ — or report that no such controller exists (unrealizable).

Built on [Spot](https://spot.lre.epita.fr/) (thin domain wrappers), with custom
types for the non-standard lambda-split transducers and NFAs that have no native
Spot equivalent.

## Methods

The five methods of `main.tex` share one interface —
`Synthesis::synthesize(phi, vars, t_in, t_out)` returning
`std::optional<Controller>`:

1. **NFA product (`NfaProduct`, `MtnfaProduct`) — §nfa  *(implemented)***
2. **DFA product (`DfaProduct`, `MtdfaProduct`) — §fulldfa  *(implemented)***
3. On-the-fly: **no aggregation (`OtfMtdfaProduct`) *(implemented)*** /
   aggregated / dynamic aggregation — §otf

A method may have two *representations* — an explicit one (a materialized
automaton) and an **mtdfa** one (Spot's shared multi-terminal BDDs), which is
a second implementation of the same method, not a further method. Methods 1,
2 and 3.1 are implemented today in both or in mtdfa alone; Methods 3.2 and
3.3 are stubs at the CLI (see below).

## Build

Requires a C++20 compiler, CMake ≥ 3.16, and Spot (`libspot` on the
`pkg-config` path). GoogleTest is fetched automatically.

```sh
cmake -S . -B build
cmake --build build -j8
ctest --test-dir build --output-on-failure
```

Spot's own `ltlfsynt` CLI, if on `PATH`, is used as an external realizability
oracle in the tests; a clean box without it still builds and tests green
(that suite `GTEST_SKIP()`s instead).

## CLI

`ltlf-ek-synth` is a thin command-line front end over `Synthesis::synthesize`
(`docs/prd/cli-wrapper.md`) — no new synthesis semantics, just argument
assembly and output formatting. Nine method flags over the five methods (`--otf-agg-product` is the reserved
name of Method 3.2's unbuilt explicit cell):
`--dfa-product`, `--mtdfa-product`, `--nfa-product`, `--mtnfa-product` and
`--otf-mtdfa-product` and `--otf-mtdfa-agg-product` are wired; the remaining three (`--otf-dfa-product`,
`--otf-agg-product`, `--otf-dyn-agg-product`) are recognised but report "not
yet implemented". The `--nfa-product` / `--mtnfa-product` routes additionally
need `mona` on `PATH`.

```sh
build/ltlf-ek-synth --dfa-product --formula="G(i -> o)" \
    --inputs i --outputs o
# realizable -> the controller as Spot HOA on stdout, exit 0

build/ltlf-ek-synth --dfa-product --formula="G(i -> o)" \
    --inputs i --outputs o --realizable
# realizable -> "REALIZABLE" on stdout, exit 0; unrealizable -> "UNREALIZABLE", exit 20
```

The variable partition comes from exactly one of two mutually exclusive
sources: `--inputs`/`--outputs` (comma-separated, $\mathcal{V}=\emptyset$
shorthand) or `--part-file` (the full four-way $\Ifree,\Iknown,\Ofree,\Oknown$
split, line-based format):

```
# comment; blank lines ignored
input_free:   a b
input_known:  c
output_free:  x
output_known: y
```

A non-empty known set requires the matching transducer file
(`--known-input-transducer`, `--known-output-transducer`, `%%LAMBDA` format —
see `docs/prd/transducer-file-format.md`); an empty known set is filled in with
the Trivial transducer automatically.

`--benchmark=FILE` writes a per-stage timing report (JSON) for the run
(`docs/prd/benchmarking.md`); it is observability only — the controller and
verdict are byte-identical whether timing is on or off.

Exit codes: `0` realizable, `20` unrealizable, `30` unknown (only
`--otf-mtdfa-agg-product`: prints `UNKNOWN` where it would print `UNREALIZABLE`,
the reason on stderr), `2` usage error, `1` internal /
not-yet-implemented.

## Layout

```
include/ltlf_ek/      public headers (domain types + Synthesis interface)
src/                  implementations
tests/                GoogleTest unit tests + domain oracles
docs/GLOSSARY.md      ubiquitous language: math ↔ prose ↔ C++
docs/project-standards.md   this repo's coding standards
docs/grilling-contract.md   what a grilling here produces
docs/prd/             finished and unfinished PRDs, kept as history
docs/methods/         the developer's own statement of each method, and the brief log
docs/walkthroughs/    as-built guides for finished methods
scripts/              notation-macro sync for the Markdown docs (see scripts/README.md)
latex/                the theory (git submodule → Overleaf); main.tex is the
                      source of reference, not word of god — see
                      docs/overleaf-sync.md for the two-way sync workflow
```

`main.tex` is the primary but *fallible* reference for the math: the code may
expose a bug in it, in which case the fix lands in the paper under a `\cl`
note (see `/theory-review`).

## Working in this repo (skills)

Work is ticketed: issues on GitHub, worked by the manager's loop
(`nadav-alon/side-projects-manager`) under `AGENTS.md`. The project-scoped
Claude Code skills are interactive tools. Trigger them with a slash:

| Skill | Use |
|---|---|
| `/theory-review` | code↔math faithfulness &/or LaTeX soundness; may edit `main.tex` under `\cl` notes |
| `/brief` | conversational update on finished work, or before a decision → `docs/methods/` |
| `/walkthrough` | code-first guided tour of a finished method → `docs/walkthroughs/` |
| `/glossary` | maintain the 3-column glossary |
| `/grill-debug` | reproduce → localize → root-cause a bug, interactively |
| `/latex-style` | the house LaTeX conventions |

See `.claude/skills/*/SKILL.md`.
