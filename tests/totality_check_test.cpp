#include <stdexcept>
#include <string>

#include <gtest/gtest.h>
#include <bddx.h>
#include <spot/twa/bdddict.hh>
#include <spot/twa/twagraph.hh>

#include "ltlf_ek/dfa_product.hpp"
#include "ltlf_ek/mtdfa_product.hpp"
#include "ltlf_ek/mtnfa_product.hpp"
#include "ltlf_ek/nfa_product.hpp"
#include "ltlf_ek/otf_mtdfa_product.hpp"
#include "ltlf_ek/output_labeled_transducer.hpp"
#include "ltlf_ek/product.hpp"
#include "ltlf_ek/role.hpp"
#include "ltlf_ek/variables.hpp"
#include "ltlf_ek/verify_controller.hpp"

#include "support/fixtures.hpp"

// docs/GLOSSARY.md "Totality check": T_in and T_out must be total --- delta
// defined on every full letter, lambda on every Sigma0 valuation --- and
// require_total_knowledge rejects a partial one at solve entry.
namespace {

using ltlf_ek::OutputLabeledTransducer;
using ltlf_ek::Role;
using ltlf_ek::VariablePartition;
using ltlf_ek::test_support::Phi;

// I = {i, k} with k known, O = {o, p} with p known: T_in has Sigma0 = {i},
// Sigma1 = {k}; T_out has Sigma0 = {i, k, o}, Sigma1 = {p}.
VariablePartition Vars() {
  return VariablePartition::split({"i", "k"}, {"o", "p"}, /*governed=*/{"k", "p"});
}

struct Knowledge {
  OutputLabeledTransducer t_in;
  OutputLabeledTransducer t_out;
};

// One single-state transducer.  `role` picks the committed variable (k for
// T_in, p for T_out); `delta_partial` drops the self-loop on !o;
// `lambda_partial` commits only when the observation is true (i for T_in, o
// for T_out), so lambda is undefined on the other valuations.
OutputLabeledTransducer Make(const spot::bdd_dict_ptr& dict, Role role,
                             bool delta_partial, bool lambda_partial) {
  auto g = spot::make_twa_graph(dict);
  for (const char* ap : {"i", "k", "o", "p"}) g->register_ap(ap);
  const bdd i = bdd_ithvar(g->register_ap("i")), k = bdd_ithvar(g->register_ap("k")),
            o = bdd_ithvar(g->register_ap("o")), p = bdd_ithvar(g->register_ap("p"));
  const bool is_in = role == Role::t_in;
  const bdd produced = is_in ? k : p;
  const bdd observed = is_in ? i : o;
  g->new_states(1);
  g->set_init_state(0);
  g->new_edge(0, 0, delta_partial ? o : bddtrue);
  const bdd lambda = lambda_partial ? (observed & produced) : produced;
  const bdd sigma0 = is_in ? i : (i & k & o);
  return OutputLabeledTransducer(g, {lambda}, sigma0, produced);
}

Knowledge Build(const spot::bdd_dict_ptr& dict, bool in_dp, bool in_lp,
                bool out_dp, bool out_lp) {
  return {Make(dict, Role::t_in, in_dp, in_lp),
          Make(dict, Role::t_out, out_dp, out_lp)};
}

void ExpectRejected(bool in_dp, bool in_lp, bool out_dp, bool out_lp,
                    const std::string& who, const std::string& what) {
  auto dict = spot::make_bdd_dict();
  const auto k = Build(dict, in_dp, in_lp, out_dp, out_lp);
  try {
    ltlf_ek::require_total_knowledge(Vars(), k.t_in, k.t_out);
    FAIL() << "a partial transducer was accepted";
  } catch (const std::invalid_argument& e) {
    const std::string msg = e.what();
    EXPECT_NE(msg.find(who), std::string::npos) << msg;
    EXPECT_NE(msg.find(what + " is undefined at state 0"), std::string::npos) << msg;
  }
}

TEST(TotalityCheck, AcceptsTotalTInAndTOut) {
  auto dict = spot::make_bdd_dict();
  const auto k = Build(dict, false, false, false, false);
  EXPECT_NO_THROW(ltlf_ek::require_total_knowledge(Vars(), k.t_in, k.t_out));
}

TEST(TotalityCheck, RejectsADeltaPartialTInNamingTheStateAndALetter) {
  ExpectRejected(true, false, false, false, "T_in", "delta");
}

TEST(TotalityCheck, RejectsALambdaPartialTInNamingTheStateAndAValuation) {
  ExpectRejected(false, true, false, false, "T_in", "lambda");
}

TEST(TotalityCheck, RejectsADeltaPartialTOutNamingTheStateAndALetter) {
  ExpectRejected(false, false, true, false, "T_out", "delta");
}

TEST(TotalityCheck, RejectsALambdaPartialTOutNamingTheStateAndAValuation) {
  ExpectRejected(false, false, false, true, "T_out", "lambda");
}

TEST(TotalityCheck, NamesAnUncoveredLetterTheTransducerReallyLacks) {
  auto dict = spot::make_bdd_dict();
  const auto k = Build(dict, true, false, false, false);
  try {
    ltlf_ek::require_total_knowledge(Vars(), k.t_in, k.t_out);
    FAIL();
  } catch (const std::invalid_argument& e) {
    EXPECT_NE(std::string(e.what()).find("!o"), std::string::npos) << e.what();
  }
}

TEST(TotalityCheck, EveryMethodRejectsAPartialKnowledgeTransducerBeforeSolving) {
  struct Case {
    bool in_dp, in_lp, out_dp, out_lp;
    const char* who;
    const char* what;
  };
  const Case cases[] = {{true, false, false, false, "T_in", "delta"},
                        {false, true, false, false, "T_in", "lambda"},
                        {false, false, true, false, "T_out", "delta"},
                        {false, false, false, true, "T_out", "lambda"}};
  const auto phi = Phi("o");
  ltlf_ek::DfaProduct dfa;
  ltlf_ek::NfaProduct nfa;
  ltlf_ek::MtdfaProduct mtdfa;
  ltlf_ek::MtnfaProduct mtnfa;
  ltlf_ek::OtfMtdfaProduct otf;
  for (const Case& c : cases) {
    auto dict = spot::make_bdd_dict();
    const auto k = Build(dict, c.in_dp, c.in_lp, c.out_dp, c.out_lp);
    for (ltlf_ek::Synthesis* m : std::initializer_list<ltlf_ek::Synthesis*>{
             &dfa, &nfa, &mtdfa, &mtnfa, &otf}) {
      try {
        m->synthesize(phi, Vars(), k.t_in, k.t_out);
        ADD_FAILURE() << c.who << " " << c.what << ": partial input accepted";
      } catch (const std::invalid_argument& e) {
        const std::string msg = e.what();
        EXPECT_NE(msg.find("require_total_knowledge"), std::string::npos) << msg;
        EXPECT_NE(msg.find(std::string(c.who) + " is partial"), std::string::npos)
            << msg;
        EXPECT_NE(msg.find(std::string(c.what) + " is undefined"),
                  std::string::npos)
            << msg;
      }
    }
  }
}

TEST(TotalityCheck, VerifyControllerRejectsAPartialKnowledgeTransducer) {
  auto dict = spot::make_bdd_dict();
  const auto partial = Build(dict, false, false, true, false);
  auto g = spot::make_twa_graph(dict);
  for (const char* ap : {"i", "k", "o", "p"}) g->register_ap(ap);
  g->new_states(1);
  g->set_init_state(0);
  g->new_edge(0, 0, bddtrue);
  const bdd o = bdd_ithvar(g->register_ap("o"));
  const OutputLabeledTransducer t_c(g, {o}, bdd_ithvar(g->register_ap("i")), o);
  try {
    ltlf_ek::verify_controller(Phi("o"), Vars(), partial.t_in, partial.t_out, t_c);
    FAIL() << "a partial transducer was accepted";
  } catch (const std::invalid_argument& e) {
    EXPECT_NE(std::string(e.what()).find("T_out is partial"), std::string::npos)
        << e.what();
  }
}

}  // namespace
