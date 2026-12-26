#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include <spot/tl/formula.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twaalgos/ltlf2dfa.hh>

#include "ltlf_ek/synthesis.hpp"
#include "ltlf_ek/transducer.hpp"
#include "ltlf_ek/variables.hpp"

namespace ltlf_ek {

// Method 3.1's product: the cons-filtered product of the Goal automaton with
// the knowledge transducers, with the Goal side built ON THE FLY by forward
// progression --- alg:otfdfa_product, fused so that no Goal automaton object
// ever exists.  Sibling of mtnfa_product_to_mtdfa (which fuses cons with
// subset determinization); this one fuses cons with the Goal CONSTRUCTION
// itself.
//
// `phi`  : the Goal formula.
// `taus` : the knowledge transducers, T_in then T_out --- the same
//          n-transducer generalization build_product* / mtnfa_product_to_mtdfa
//          use; the product state carries one state per element.
// `vars` : the closed AP universe; supplies the output mtdfa's `aps`.
// `dict` : the shared bdd_dict (phi carries none, unlike mtnfa's Mtnfa::dict).
//
// NOT LANGUAGE-EXACT --- an OVER-APPROXIMATION, by design (I5, see the leaf
// triage in Relabel).  Once phi is irrevocably satisfied the row collapses to
// the accepting sink, which accepts EVERY continuation, so the cons filter
// stops being enforced past that point: L(result) is a strict superset of the
// true cons-filtered product language.  E.g. phi = a with a t_in whose
// emits_region excludes some letter v: the exact product rejects a.v, this one
// accepts it.  Sound for THIS consumer only because solve_mtdfa plus
// system-controlled termination make the two equirealizable with the same
// controller (docs/prd/otf-mtdfa-product.md I5).  A second consumer that reads
// L(P) itself --- Method 3.2's aggregation, a language-equality oracle, model
// checking over P --- would get wrong answers silently.
//
// Preconditions:
//   - every tau and `vars` share `dict`   (validate_product_inputs)
//   - phi's APs are a subset of vars.universe()
//   - every tau is deterministic (delta_edges guards pairwise disjoint) ---
//     CHECKED, throws std::runtime_error, same wording as
//     mtnfa_product_to_mtdfa / build_product_symbolic
//   - at most 4 transducers (the product state's inline key capacity; every
//     caller passes 2, 4 is headroom, not a derived bound) --- CHECKED before
//     any work, throws std::invalid_argument
// The returned product also owns the ForwardProgression whose caches back its
// rows; they are freed when the last copy is dropped, not on return.
// Does NOT check the Turn order contract: that is solve_mtdfa's
// precondition, discharged by OtfMtdfaProduct::synthesize.
//
// nullptr is NEVER returned.
spot::mtdfa_ptr otf_product_to_mtdfa(const spot::formula& phi,
                                     const std::vector<const Transducer*>& taus,
                                     const VariablePartition& vars,
                                     const spot::bdd_dict_ptr& dict,
                                     bool project_dependent_outputs = false);

// The build behind otf_product_to_mtdfa and otf_agg_product_to_mtdfa: with
// `aggregate` false, exactly otf_product_to_mtdfa; with it true, product states
// are keyed on the row [psi] alone (Method 3.2), and `*had_conflict`, if
// non-null, receives whether a transducer-state vector reached a known [psi]
// and differed from its representative.  Not for other callers.
spot::mtdfa_ptr otf_product_to_mtdfa_keyed(
    const spot::formula& phi, const std::vector<const Transducer*>& taus,
    const VariablePartition& vars, const spot::bdd_dict_ptr& dict,
    bool aggregate, bool* had_conflict = nullptr);

// Free-form size metric label (docs/GLOSSARY.md) for the number of states whose
// row was expanded; recorded by OtfMtdfaProduct::synthesize on both paths so
// they are comparable.
inline constexpr const char* kStatesExpandedMetric = "states_expanded";

// Spot's LTLf formula simplifier (spot::ltlf_simplifier, the one
// `ltlfsynt --simplify-formula` runs) applied to `phi`.  The result is
// equivalent to `phi` over finite traces.
spot::formula simplify_ltlf_formula(const spot::formula& phi);

// Construction and game solving fused: the BFS above feeds a
// spot::backprop_graph as each row is expanded and stops as soon as the
// initial state is decided, or every state is expanded without it being
// decided (a loss).  nullopt = unrealizable.  When it stops early the
// discovered but unexpanded states are padded with bddfalse (losing) before
// the controller is extracted, which never changes a realizable verdict.
// `states_expanded`, if non-null, receives the number of states whose row was
// expanded.  Same preconditions as otf_product_to_mtdfa, and it requires the
// Turn order.
std::optional<Controller> otf_solve_fused(
    const spot::formula& phi, const std::vector<const Transducer*>& taus,
    const VariablePartition& vars, const spot::bdd_dict_ptr& dict,
    std::size_t* states_expanded = nullptr,
    bool project_dependent_outputs = false);

// Method 3.1 (main.tex §otfdfa) in the mtdfa Representation
// (docs/GLOSSARY.md "The five methods", "Representation") --- a method, not
// a representation variant of an existing one: the five-methods table's THIRD
// row, mtdfa cell.  That row's explicit cell (OtfDfaProduct) is the first in
// the table deliberately left unbuilt --- Forward progression yields an MTBDD
// natively, so flattening it into a twa_graph only to re-solve is pure loss ---
// which makes this the only implementation of Method 3.1 today.
class OtfMtdfaProduct final : public Synthesis {
 public:
  // otf_solve (docs/prd/otf-mtdfa-product.md Phase 2): solve the game on the
  // fly (otf_solve_fused) and abort as soon as the initial state is
  // determined.  Default OFF --- the proven build-then-solve path stays the
  // default until the benchmark says otherwise, the same discipline
  // MtdfaProduct's `minimize_mtdfa` knob follows.
  //
  // simplify_formula: run simplify_ltlf_formula on phi before progression.
  // Default OFF; it rewrites phi alone and keeps its meaning, so it is sound
  // under any transducer.
  //
  // project_dependent_outputs (--project-dependent-outputs, EXPERIMENTAL, a
  // NEGATIVE RESULT: no >=2x speedup over the as-formula arm and ltlfsynt on the hard
  // families, per docs/runs/2026-11-14-full-hard-race.md; kept so the race's
  // projected arms can be rerun): the known outputs leave the controller's
  // choice; the product substitutes
  // X_dep := lambda_Tout(state), so the game is solved over output_free only.
  // The controller already carries no known output, so the verifier still
  // composes it with Tout.  TODO[#302]: a lemma that the substitution
  // preserves realizability; until then the tests and the race compare its
  // verdicts with the default's, the as-formula arm's and ltlfsynt's.  A Tout whose lambda
  // does not determine a known output makes synthesize throw
  // std::runtime_error.
  explicit OtfMtdfaProduct(bool otf_solve = false, bool simplify_formula = false,
                           bool project_dependent_outputs = false)
      : otf_solve_(otf_solve),
        simplify_formula_(simplify_formula),
        project_dependent_outputs_(project_dependent_outputs) {}

  std::optional<Controller> synthesize(const spot::formula& phi,
                                       const VariablePartition& vars,
                                       const Transducer& t_in,
                                       const Transducer& t_out) override;

 private:
  bool otf_solve_;
  bool simplify_formula_;
  bool project_dependent_outputs_;
};

}  // namespace ltlf_ek
