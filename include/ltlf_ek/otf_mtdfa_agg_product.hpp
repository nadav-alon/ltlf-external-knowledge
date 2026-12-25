#pragma once

#include <vector>

#include <spot/tl/formula.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twaalgos/ltlf2dfa.hh>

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
// same false and true sinks.  LOSES KNOWLEDGE: the merged game can be wrong in
// both directions, so a controller from it counts only after verify_controller
// accepts it against the real transducers.
spot::mtdfa_ptr otf_agg_product_to_mtdfa(const spot::formula& phi,
                                         const std::vector<const Transducer*>& taus,
                                         const VariablePartition& vars,
                                         const spot::bdd_dict_ptr& dict);

}  // namespace ltlf_ek
