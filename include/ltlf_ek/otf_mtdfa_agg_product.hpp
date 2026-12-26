#pragma once

#include <optional>
#include <stdexcept>
#include <vector>

#include <spot/tl/formula.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twaalgos/ltlf2dfa.hh>

#include "ltlf_ek/synthesis.hpp"
#include "ltlf_ek/transducer.hpp"
#include "ltlf_ek/variables.hpp"

namespace ltlf_ek {

// Method 3.2's merged product (main.tex \cref{otfagg},
// \cref{alg:otfdfa_agg_product}; docs/GLOSSARY.md "Aggregation"): Method 3.1's
// build loop with states keyed on [psi] alone.  The first transducer-state
// vector to reach [psi], in Method 3.1's breadth-first order (the paper's
// stack is a deliberate departure), is its representative, and only the
// representative is expanded; its `cons` filters every history ending at
// [psi].  Acceptance stays on transitions, so two letters into one [psi] may
// differ in it.
//
// Same preconditions, checks and error texts as otf_product_to_mtdfa, and the
// same false and true sinks.  LOSES KNOWLEDGE, but only after a conflict: a
// transducer-state vector that reaches a known [psi] and differs from its
// representative (compared directly).  `*had_conflict`, if non-null, receives
// whether the build saw one.  With no conflict the merged game is Method 3.1's
// product; after one, a controller from it counts only once verify_controller
// accepts it against the real transducers.
spot::mtdfa_ptr otf_agg_product_to_mtdfa(const spot::formula& phi,
                                         const std::vector<const Transducer*>& taus,
                                         const VariablePartition& vars,
                                         const spot::bdd_dict_ptr& dict,
                                         bool* had_conflict = nullptr);

// Why an answer is unknown.
enum class OtfAggUnknownReason {
  gate_failed,       // a conflict, the merged game won, verify_controller refused
  merged_game_lost,  // a conflict, and the merged game has no winning strategy
};

// The three answers of Method 3.2: realizable (`controller` set), unrealizable
// (neither field set, only when !had_conflict) or unknown (`unknown_reason`
// set).  At most one of the two fields is set.
struct OtfAggResult {
  std::optional<Controller> controller;
  std::optional<OtfAggUnknownReason> unknown_reason;
  bool had_conflict = false;
};

// Same checks as OtfMtdfaProduct::synthesize (validate_product_inputs, total
// knowledge, Turn order).  Builds the merged product, solves it with
// solve_mtdfa, and runs verify_controller on the controller only if the build
// saw a conflict.
OtfAggResult otf_agg_solve(const spot::formula& phi, const VariablePartition& vars,
                           const Transducer& t_in, const Transducer& t_out);

// Thrown by OtfMtdfaAggProduct::synthesize on an unknown answer.
class UnknownVerdict : public std::runtime_error {
 public:
  explicit UnknownVerdict(OtfAggUnknownReason reason);
  OtfAggUnknownReason reason() const { return reason_; }

 private:
  OtfAggUnknownReason reason_;
};

// Method 3.2 (main.tex \cref{otfagg}) in the mtdfa Representation.  No knobs.
// nullopt = unrealizable; throws UnknownVerdict on unknown.
class OtfMtdfaAggProduct final : public Synthesis {
 public:
  std::optional<Controller> synthesize(const spot::formula& phi,
                                       const VariablePartition& vars,
                                       const Transducer& t_in,
                                       const Transducer& t_out) override;
};

}  // namespace ltlf_ek
