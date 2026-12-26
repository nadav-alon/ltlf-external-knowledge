#include "ltlf_ek/otf_mtdfa_agg_product.hpp"

#include "ltlf_ek/otf_mtdfa_product.hpp"

namespace ltlf_ek {

spot::mtdfa_ptr otf_agg_product_to_mtdfa(const spot::formula& phi,
                                         const std::vector<const Transducer*>& taus,
                                         const VariablePartition& vars,
                                         const spot::bdd_dict_ptr& dict) {
  return otf_product_to_mtdfa_keyed(phi, taus, vars, dict, /*aggregate=*/true);
}

}  // namespace ltlf_ek
