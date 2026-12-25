# otfagg (Method 3.2)

`latex/main.tex` `\cref{otfagg}`. Status: updated from the developer's own account in the brief of
2026-12-26 (#422).

- **Idea:** walk only the goal's own DFA. At each state, take the first knowledge that arrives as
  fixed, and throw away whatever the transducers say on later arrivals. It is a guess more than a
  merge.
- **What it really solves:** the same goal under different knowledge, the guessed one. That knowledge
  can be written as a copy of the DFA whose states hold the guess. The two run in parallel, so their
  product does not blow up.
- **Accepted:** the guess loses knowledge. That is the price of the smaller game, known from the start,
  and not a defect to repair.
- **When the guess was right:** if no later arrival ever differs from the first (no *conflict*), the
  guessed game is the real one. The answer is exact, "unrealizable" included, and needs no check.
- **After a conflict:** a controller is checked against the real knowledge, and the answer is
  "realizable" or "unknown". A lost game is "unknown", because the lost knowledge may be the reason.
- **Time:** the check counts as solve time only where the answer depends on it, which is after a
  conflict.
- **What we measure:** how often the guess loses a game that could be won (#422).
- **Why the next method exists:** dynamic aggregation (Method 3.3) keeps all the knowledge until the
  product passes a size limit, and only then starts merging.
- **Open:** whether a second, always-safe game is worth solving when the answer is "unknown" (#642),
  and whether a cheaper check is worth building (#658).
