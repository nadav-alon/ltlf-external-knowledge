# otfagg (Method 3.2)

`latex/main.tex` `\cref{otfagg}`. Status: first draft, from a conversation on 2026-12-25; the
developer has not said it back yet.

- **Idea:** merge product states that have the same remaining goal, so the game is never larger than
  the goal's own DFA.
- **Accepted:** merging loses knowledge. That is the price of the smaller game, known from the start,
  and not a defect to repair.
- **Why the next method exists:** dynamic aggregation (Method 3.3) keeps all the knowledge until the
  product passes a size limit, and only then starts merging.
- **Now:** a merged state keeps the knowledge of the first history to reach it. That is a guess, so
  the controller is checked against the real knowledge afterwards. The answer is "realizable" or
  "unknown", never "unrealizable".
- **Open:** whether a second, always-safe game is worth solving when the answer is "unknown" (#642).
