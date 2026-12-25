#pragma once

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <spot/tl/formula.hh>

#include "ltlf_ek/synthesis.hpp"
#include "ltlf_ek/transducer.hpp"
#include "ltlf_ek/variables.hpp"
#include "ltlf_ek/verify_controller.hpp"

namespace ltlf_ek {

// holds_on_trace(phi, trace) --- does the finite trace satisfy phi?
//
// A direct recursive evaluator of the LTLf satisfaction relation (the
// semantic half of the bounded trace check), sharing nothing with the
// translations: no ltlf_to_dfa, no Spot translator, no progression, no BDDs.
// trace[i] is the set of atoms true at position i; phi is evaluated at
// position 0.  Weak X is true at the last position, strong X[!] is false there.
// Atoms are matched by name (ap_name()).
//
// Supported: constants, atoms, !, &, |, ->, <->, xor, X, X[!], F, G, U, R, W, M.
//
// Throws std::invalid_argument if `trace` is empty (LTLf traces have length
// >= 1) or if phi contains an operator not listed above, naming the operator.
bool holds_on_trace(const spot::formula& phi,
                    const std::vector<std::set<std::string>>& trace);

enum class BoundedOutcome { pass, fail, inconclusive };

struct BoundedTraceResult {
  BoundedOutcome outcome;
  // pass: the layer at which the last open play closed.  fail: length of
  // `play`.  inconclusive: length of the longest play generated when the
  // budget ran out.
  std::size_t depth;
  // fail only: the letters (atoms true at each position) of the play that
  // reached a dead end, from the first step up to the dead-end state.
  std::optional<std::vector<std::set<std::string>>> play;
};

// bounded_trace_check --- the bounded trace check: a controller check that
// shares no code with verify_controller or the synthesis methods (not
// build_product, ltlf_to_dfa or controller_as_transducer).  It enumerates the
// plays of `controller` against T_in / T_out breadth-first and evaluates phi on
// each with holds_on_trace.  For small instances only; it does not replace
// verify_controller.
//
// One layer per step.  At each step the environment picks every free-input
// valuation (ascending index, bit k = k-th name of vars.input_free in set
// order); T_in gives the known inputs, the controller its free outputs (every
// output its strategy allows is followed, so every completion of a
// don't-care must win) and T_out the known outputs, each read from its own
// data.  `controller.strategy` is read directly, split (state-player property
// present) or unsplit, and is asked about the full letter, the known outputs
// T_out commits included (T_out's lambda does not read them, so they are known
// before the strategy is consulted); replay_witness asks the same way.  A play
// closes when its trace (length >= 1; the empty trace is never evaluated) first
// satisfies phi.
//
//   pass          no open play is left.
//   fail          a play reaches a dead end: some free-input valuation has no
//                 letter the controller allows.  With total T_in and T_out
//                 that is the controller having no move, a loss.
//   inconclusive  more than `budget` steps (one per play extended by one
//                 letter) were explored.  The count can run out before a dead
//                 end later in the same layer is reached, so fail is reported
//                 only when the budget has not run out first.
//
// Throws std::invalid_argument when T_in or T_out is partial (delta or lambda
// undefined at a reachable state on some letter) or non-functional (lambda
// leaves a produced variable undetermined); when the controller's graph is on
// another bdd_dict than T_in's; or when I∪O has more than 63 variables.
BoundedTraceResult bounded_trace_check(const spot::formula& phi,
                                       const VariablePartition& vars,
                                       const Transducer& t_in,
                                       const Transducer& t_out,
                                       const Controller& controller,
                                       std::size_t budget);

// How many times replay_witness unrolls a lasso (prefix plus one cycle) at most,
// whatever its budget.
inline constexpr std::size_t kReplayUnrollMultiple = 4;

enum class ReplayOutcome { confirmed, refuted, inconclusive };

// replay_witness --- replays verify_controller's lasso against the tables
// directly; it shares no code with verify_controller or the synthesis methods,
// as bounded_trace_check does (the Witness type is the only thing shared with
// verify_controller).  The witness's
// prefix, then its cycle repeated, is unrolled for up to
// min(budget, kReplayUnrollMultiple * (prefix + cycle)) letters; each letter must be one the tables allow (T_in's and T_out's lambda agree on
// the known variables, the controller's strategy has an edge for it) and no
// non-empty prefix of the unrolled trace may satisfy phi.  A dead-end witness
// (empty cycle) must also leave, at the last state, some free-input valuation
// with no allowed letter.
//
//   confirmed     every check holds to the end of the unrolling.
//   refuted       some letter is not allowed (or is not a full letter over
//                 I∪O), some non-empty prefix satisfies phi, or the dead end
//                 is absent.
//   inconclusive  `budget` ran out before the lasso was unrolled once (prefix
//                 plus one cycle) and nothing was refuted.
//
// The replay claims only that no non-empty prefix of the unrolled trace
// satisfies phi, not that none of the infinite trace does.  So `confirmed` can
// miss a satisfying prefix that comes later: a 1-letter cycle of `o` is
// confirmed against X[!]X[!]X[!]X[!] o, first satisfied at length 5.  phi is
// re-evaluated on each prefix of the unrolled trace, so the cost is quadratic
// in the unrolled length, independent of a large `budget`.  Same rejections as
// bounded_trace_check.
ReplayOutcome replay_witness(const spot::formula& phi,
                             const VariablePartition& vars,
                             const Transducer& t_in, const Transducer& t_out,
                             const Controller& controller,
                             const Witness& witness, std::size_t budget);

}  // namespace ltlf_ek
