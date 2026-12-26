#include <memory>
#include <stdexcept>
#include <vector>

#include <bddx.h>
#include <gtest/gtest.h>
#include <spot/tl/formula.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twa/twagraph.hh>
#include <spot/twaalgos/ltlf2dfa.hh>

#include "ltlf_ek/otf_mtdfa_agg_product.hpp"
#include "ltlf_ek/otf_mtdfa_product.hpp"
#include "ltlf_ek/output_labeled_transducer.hpp"
#include "ltlf_ek/role.hpp"
#include "ltlf_ek/transducer.hpp"
#include "ltlf_ek/variables.hpp"

#include "support/fixtures.hpp"

// Suite for otf_agg_product_to_mtdfa (docs/GLOSSARY.md "Aggregation"; main.tex
// \cref{otfagg}): Method 3.1's build loop keyed on [psi] alone.
namespace {

using ltlf_ek::otf_agg_product_to_mtdfa;
using ltlf_ek::otf_product_to_mtdfa;
using ltlf_ek::OutputLabeledTransducer;
using ltlf_ek::Role;
using ltlf_ek::Transducer;
using ltlf_ek::trivial_transducer;
using ltlf_ek::VariablePartition;
using ltlf_ek::test_support::Phi;

// The letters of the closed universe {a, b} as full cubes.
std::vector<bdd> Letters(const spot::bdd_dict_ptr& dict) {
  const int a = dict->varnum(spot::formula::ap("a"));
  const int b = dict->varnum(spot::formula::ap("b"));
  std::vector<bdd> out;
  for (bool va : {false, true})
    for (bool vb : {false, true})
      out.push_back((va ? bdd_ithvar(a) : bdd_nithvar(a)) &
                    (vb ? bdd_ithvar(b) : bdd_nithvar(b)));
  return out;
}

// Verdict of `dfa` on `word`, acceptance read off the transition taken.
bool Accepts(const spot::mtdfa_ptr& dfa, const std::vector<bdd>& word) {
  if (word.empty()) return false;
  bdd cur = dfa->states[0];
  bool accepting = false;
  for (const bdd& letter : word) {
    if (cur == bddtrue) { accepting = true; continue; }
    if (cur == bddfalse) { accepting = false; continue; }
    bdd node = cur;
    while (node != bddfalse && node != bddtrue && !bdd_is_terminal(node))
      node = ((letter & bdd_ithvar(bdd_var(node))) != bddfalse) ? bdd_high(node)
                                                                : bdd_low(node);
    if (node == bddfalse) { cur = bddfalse; accepting = false; continue; }
    if (node == bddtrue) { cur = bddtrue; accepting = true; continue; }
    const int t = bdd_get_terminal(node);
    accepting = (t % 2) == 1;
    cur = dfa->states[static_cast<unsigned>(t) / 2];
  }
  return accepting;
}

struct OneStateKnowledge {
  spot::bdd_dict_ptr dict = spot::make_bdd_dict();
  VariablePartition vars = VariablePartition::split({"a", "b"}, {}, {});
  OutputLabeledTransducer t_in = trivial_transducer(vars, Role::t_in, dict);
  OutputLabeledTransducer t_out = trivial_transducer(vars, Role::t_out, dict);
  std::vector<const Transducer*> taus{&t_in, &t_out};
};

TEST(OtfAggProductBuild, OneStateTransducersGiveTheStatesAndRowsOfMethod31) {
  for (const char* text : {"G(a -> X b)", "a U b", "X[!](X[!]tt & (a <-> X[!]b))",
                           "F(a & X[!] b) | G b", "a", "tt", "ff"}) {
    OneStateKnowledge k;
    const spot::formula phi = Phi(text);
    const spot::mtdfa_ptr plain = otf_product_to_mtdfa(phi, k.taus, k.vars, k.dict);
    const spot::mtdfa_ptr agg =
        otf_agg_product_to_mtdfa(phi, k.taus, k.vars, k.dict);
    ASSERT_NE(agg, nullptr) << text;
    EXPECT_EQ(agg->states, plain->states) << text;
  }
}

TEST(OtfAggProductBuild, AcceptanceStaysOnTransitions) {
  // Same successor [psi], different acceptance bit by the history (#421).
  for (const char* text : {"G(a -> X b) | X[!] G(a -> X b)", "X[!] G(a -> X b)",
                           "G(a -> X b)"}) {
    OneStateKnowledge k;
    const spot::formula phi = Phi(text);
    const spot::mtdfa_ptr plain = otf_product_to_mtdfa(phi, k.taus, k.vars, k.dict);
    const spot::mtdfa_ptr agg =
        otf_agg_product_to_mtdfa(phi, k.taus, k.vars, k.dict);
    const std::vector<bdd> letters = Letters(k.dict);
    for (const bdd& l1 : letters) {
      EXPECT_EQ(Accepts(agg, {l1}), Accepts(plain, {l1})) << text;
      for (const bdd& l2 : letters) {
        EXPECT_EQ(Accepts(agg, {l1, l2}), Accepts(plain, {l1, l2})) << text;
        for (const bdd& l3 : letters)
          EXPECT_EQ(Accepts(agg, {l1, l2, l3}), Accepts(plain, {l1, l2, l3}))
              << text;
      }
    }
  }
}

TEST(OtfAggProductBuild, ViolatedAndSatisfiedBranchesCollapseToTheSinksWithoutStates) {
  OneStateKnowledge k;
  const spot::mtdfa_ptr d = otf_agg_product_to_mtdfa(Phi("a"), k.taus, k.vars, k.dict);
  ASSERT_EQ(d->states.size(), 1u);
  const int a = k.dict->varnum(spot::formula::ap("a"));
  EXPECT_EQ(bdd_high(d->states[0]), bddtrue);
  EXPECT_EQ(bdd_low(d->states[0]), bddfalse);
  EXPECT_EQ(bdd_var(d->states[0]), a);
}

TEST(OtfAggProductBuild, OverlappingDeltaEdgeGuardsThrowAsInMethod31) {
  const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
  const VariablePartition vars = VariablePartition::split({"a", "b"}, {}, {});
  auto tin_g = spot::make_twa_graph(dict);
  tin_g->register_ap("a");
  const int b = tin_g->register_ap("b");
  tin_g->new_states(3);
  tin_g->set_init_state(0);
  tin_g->new_edge(0, 1, bdd_ithvar(b));
  tin_g->new_edge(0, 2, bddtrue);
  tin_g->new_edge(1, 1, bddtrue);
  tin_g->new_edge(2, 2, bddtrue);
  const OutputLabeledTransducer t_in(tin_g, {bddtrue, bddtrue, bddtrue}, bddtrue,
                                     bddtrue);
  const OutputLabeledTransducer t_out = trivial_transducer(vars, Role::t_out, dict);
  const std::vector<const Transducer*> taus{&t_in, &t_out};
  std::string plain_text, agg_text;
  try { (void)otf_product_to_mtdfa(Phi("a"), taus, vars, dict); }
  catch (const std::runtime_error& e) { plain_text = e.what(); }
  try { (void)otf_agg_product_to_mtdfa(Phi("a"), taus, vars, dict); }
  catch (const std::runtime_error& e) { agg_text = e.what(); }
  EXPECT_FALSE(agg_text.empty());
  EXPECT_EQ(agg_text, plain_text);
}

TEST(OtfAggProductBuild, MoreTransducersThanTheStateKeyHoldsThrowsAsInMethod31) {
  OneStateKnowledge k;
  const std::vector<const Transducer*> five(5, &k.t_in);
  EXPECT_THROW(otf_agg_product_to_mtdfa(Phi("a"), five, k.vars, k.dict),
               std::invalid_argument);
}

// phi = X[!](X[!]tt & (o <-> X[!]k)); T_in reads a at step 0 and announces k
// at step 2 equal to it.  Method 3.1 keeps the a and !a histories apart past
// step 1; the merged product keys step 1 on [psi] alone.
struct EchoKnowledge {
  spot::bdd_dict_ptr dict = spot::make_bdd_dict();
  VariablePartition vars =
      VariablePartition::split({"a", "k"}, {"o"}, /*governed=*/{"k"});
  std::unique_ptr<OutputLabeledTransducer> t_in;
  std::unique_ptr<OutputLabeledTransducer> t_out;
  std::vector<const Transducer*> taus;

  EchoKnowledge() {
    auto g = spot::make_twa_graph(dict);
    const int a = g->register_ap("a");
    const int k = g->register_ap("k");
    g->register_ap("o");
    g->new_states(5);  // q0; q1 (saw a), q2 (saw !a); q3 (k), q4 (!k) sinks
    g->set_init_state(0);
    g->new_edge(0, 1, bdd_ithvar(a));
    g->new_edge(0, 2, bdd_nithvar(a));
    g->new_edge(1, 3, bddtrue);
    g->new_edge(2, 4, bddtrue);
    g->new_edge(3, 3, bddtrue);
    g->new_edge(4, 4, bddtrue);
    t_in = std::make_unique<OutputLabeledTransducer>(
        g,
        std::vector<bdd>{bdd_nithvar(k), bdd_nithvar(k), bdd_nithvar(k),
                         bdd_ithvar(k), bdd_nithvar(k)},
        /*sigma0=*/bdd_ithvar(a), /*sigma1=*/bdd_ithvar(k));
    t_out = std::make_unique<OutputLabeledTransducer>(
        trivial_transducer(vars, Role::t_out, dict));
    taus = {t_in.get(), t_out.get()};
  }
};

TEST(OtfAggProductBuild, HistoriesThatMeetOnTheFormulaShareOneStateWhereMethod31KeepsTwo) {
  EchoKnowledge e;
  const spot::formula phi = Phi("X[!](X[!]tt & (o <-> X[!]k))");
  const spot::mtdfa_ptr plain = otf_product_to_mtdfa(phi, e.taus, e.vars, e.dict);
  const spot::mtdfa_ptr agg = otf_agg_product_to_mtdfa(phi, e.taus, e.vars, e.dict);
  EXPECT_LT(agg->states.size(), plain->states.size());
}

TEST(OtfAggProductBuild, TwoBuildsOfTheSameInputGiveTheSameStatesInOrder) {
  EchoKnowledge e;
  const spot::formula phi = Phi("X[!](X[!]tt & (o <-> X[!]k))");
  const spot::mtdfa_ptr first = otf_agg_product_to_mtdfa(phi, e.taus, e.vars, e.dict);
  const spot::mtdfa_ptr second = otf_agg_product_to_mtdfa(phi, e.taus, e.vars, e.dict);
  EXPECT_EQ(first->states, second->states);
}

TEST(OtfAggProductBuild, ReportsAConflictWhenTwoVectorsMeetOnAKnownPsi) {
  EchoKnowledge e;
  bool had_conflict = false;
  (void)otf_agg_product_to_mtdfa(Phi("X[!](X[!]tt & (o <-> X[!]k))"), e.taus, e.vars,
                                 e.dict, &had_conflict);
  EXPECT_TRUE(had_conflict);
}

TEST(OtfAggProductBuild, ReportsNoConflictWithOneStateTransducers) {
  for (const char* text : {"G(a -> X b)", "a U b", "X[!](X[!]tt & (a <-> X[!]b))"}) {
    OneStateKnowledge k;
    bool had_conflict = true;
    (void)otf_agg_product_to_mtdfa(Phi(text), k.taus, k.vars, k.dict, &had_conflict);
    EXPECT_FALSE(had_conflict) << text;
  }
}

}  // namespace
