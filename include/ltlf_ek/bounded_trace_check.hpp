#pragma once

#include <set>
#include <string>
#include <vector>

#include <spot/tl/formula.hh>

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

}  // namespace ltlf_ek
