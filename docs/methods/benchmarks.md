# Benchmark families

`summary-paper/sections/07-benchmarks.tex`. Status: from the developer's own account in the brief of
2026-12-26 (#423).

- **What a family is for:** one problem that grows with a size, solved with the knowledge as a
  transducer and with the same knowledge inside the formula. The difference is the evidence.
- **Accepted:** a new family needs both input and output knowledge.
- **Accepted:** the controller must not be able to stop before the knowledge matters.
- **Accepted:** both sides are written small, the formula and the transducers. We do that when we
  construct the test case; minimization is not in the testers and not in the timings.
- **Accepted:** the input knowledge decides who wins. Output knowledge that only turns a win into a loss
  is not enough by itself.
- **Accepted:** three comparisons, no more: ours; `ltlfsynt` on the natural formula, where there is one;
  and `ltlfsynt` on the formula with helper variables, always.
- **Helper variables:** they represent the transducer's states, so the entire transducer logic is encoded
  in the LTLf formula. A program does it, from the transducer. If a trick on the formula is
  mechanical, we mention it; that is why this is a baseline.
- **Projection:** output dependencies are interesting when they save solve time without changing who
  wins: project them out and a smaller game is left. For that, the known outputs have to be filled in
  before the table of a state is built. Today the solver does all the work and only then projects.
  Each state's table has fewer variables, and the real controller relies on the dependencies to hold.
- **Against TACAS'24:** they derive the rules from the formula, so they need the full automaton first.
  We gain only where the rules are given ahead of time. For rules we extract ourselves, competing
  directly needs a tool that keeps the automaton and continues from it.
- **Open:** whether counters and lamps together still win at larger sizes (#661), and which version of
  the family is lost because of the knowledge.
