#include "ltlf_ek/dfa_product.hpp"

#include <vector>

#include <bddx.h>
#include <spot/twa/twagraph.hh>

#include "ltlf_ek/bench.hpp"
#include "ltlf_ek/ltlf_to_dfa.hpp"
#include "ltlf_ek/product.hpp"
#include "ltlf_ek/solve_dfa.hpp"
#include "ltlf_ek/variables.hpp"

namespace ltlf_ek {

std::optional<Controller> DfaProduct::synthesize(const spot::formula& phi,
                                                 const VariablePartition& vars,
                                                 const Transducer& t_in,
                                                 const Transducer& t_out) {
  const std::vector<const Transducer*> taus{&t_in, &t_out};

  // --- Validation (PRD "Validation policy"): phi's APs ⊆ I∪O, one shared dict.
  validate_product_inputs(phi, vars, taus);
  require_total_knowledge(vars, t_in, t_out);

  const spot::bdd_dict_ptr dict = t_in.dict();

  // --- LtlfToDfa: A on the shared dict (accepting states = F_D). ---
  spot::twa_graph_ptr dfa;
  {
    BenchTimer timer(Stage::automaton_construction);
    dfa = ltlf_to_dfa(phi, dict);
  }
  // Charge table (docs/prd/benchmark-suite.md B2): DfaProduct charges
  // goal_dfa_states to goal->num_states().
  record_size_metric(SizeMetric::goal_dfa_states, dfa->num_states());

  // --- Product P (alg:dfa_product) via the symbolic build (docs/prd/
  //     symbolic-dfa-product.md): per-dst guards computed directly from
  //     delta_edges/emits_region + Goal out-edges --- no LetterAlphabet, no
  //     minterm loop. --- Materialize: one twa_graph state per reachable
  //     ProductState, one guarded edge per destination. One benchmarking span
  //     covers both (docs/prd/benchmarking.md "What DfaProduct emits").
  spot::twa_graph_ptr product;
  {
    BenchTimer timer(Stage::product_construction);
    const ProductState init{dfa->get_init_state_number(),
                            {t_in.initial_state(), t_out.initial_state()}};
    const ProductGuards pg = build_product_symbolic(dfa, taus, init);
    product = materialize_product(pg, init, dict, vars);
  }
  // Charge table: DfaProduct charges product_states to the materialized
  // product's num_states() --- the structure handed to game solving.
  record_size_metric(SizeMetric::product_states, product->num_states());
  // The minimization is a measurement, not a stage: outside every timed span,
  // and skipped when nothing is recording.
  if (bench_scope_active())
    record_size_metric(SizeMetric::product_states_min,
                       minimized_state_count(product));

  // --- SolveDfa: solve the product game and lift the controller. ---
  std::optional<Controller> controller;
  {
    BenchTimer timer(Stage::game_solving);
    controller = solve_dfa(product, vars);
  }
  // Charge table: controller_states, absent (not zero) when unrealizable.
  if (controller)
    record_size_metric(SizeMetric::controller_states,
                       controller->strategy->num_states());
  return controller;
}

}  // namespace ltlf_ek
