#include "ltlf_ek/otf_mtdfa_agg_product.hpp"

#include <string>

#include "ltlf_ek/bench.hpp"
#include "ltlf_ek/otf_mtdfa_product.hpp"
#include "ltlf_ek/product.hpp"
#include "ltlf_ek/solve_mtdfa.hpp"
#include "ltlf_ek/turn_order.hpp"
#include "ltlf_ek/verify_controller.hpp"

namespace ltlf_ek {

spot::mtdfa_ptr otf_agg_product_to_mtdfa(const spot::formula& phi,
                                         const std::vector<const Transducer*>& taus,
                                         const VariablePartition& vars,
                                         const spot::bdd_dict_ptr& dict,
                                         bool* had_conflict) {
  return otf_product_to_mtdfa_keyed(phi, taus, vars, dict, /*aggregate=*/true,
                                    had_conflict);
}

OtfAggResult otf_agg_solve(const spot::formula& phi, const VariablePartition& vars,
                           const Transducer& t_in, const Transducer& t_out) {
  const std::vector<const Transducer*> taus{&t_in, &t_out};
  validate_product_inputs(phi, vars, taus);
  require_total_knowledge(vars, t_in, t_out);
  const spot::bdd_dict_ptr dict = t_in.dict();
  require_turn_order_aps(vars, dict);

  OtfAggResult result;
  spot::mtdfa_ptr product;
  {
    BenchTimer t(Stage::product_construction);
    product = otf_agg_product_to_mtdfa(phi, taus, vars, dict, &result.had_conflict);
  }
  std::optional<Controller> controller;
  {
    BenchTimer t(Stage::game_solving);
    controller = solve_mtdfa(product, vars);
    product.reset();
  }
  if (!controller) {
    if (result.had_conflict)
      result.unknown_reason = OtfAggUnknownReason::merged_game_lost;
    return result;
  }
  if (result.had_conflict) {
    BenchTimer t(Stage::verification);
    if (!verify_controller(phi, vars, t_in, t_out, *controller).ok) {
      result.unknown_reason = OtfAggUnknownReason::gate_failed;
      return result;
    }
  }
  result.controller = std::move(controller);
  return result;
}

UnknownVerdict::UnknownVerdict(OtfAggUnknownReason reason)
    : std::runtime_error(reason == OtfAggUnknownReason::gate_failed
                             ? "unknown: the merged game was won but "
                               "verify_controller rejected its controller"
                             : "unknown: the merged game, which lost "
                               "knowledge, has no winning strategy"),
      reason_(reason) {}

std::optional<Controller> OtfMtdfaAggProduct::synthesize(
    const spot::formula& phi, const VariablePartition& vars, const Transducer& t_in,
    const Transducer& t_out) {
  OtfAggResult r = otf_agg_solve(phi, vars, t_in, t_out);
  if (r.unknown_reason) throw UnknownVerdict(*r.unknown_reason);
  return std::move(r.controller);
}

}  // namespace ltlf_ek
