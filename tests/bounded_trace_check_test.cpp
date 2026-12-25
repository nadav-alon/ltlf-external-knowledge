#include <chrono>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <bddx.h>
#include <gtest/gtest.h>
#include <spot/tl/parse.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twa/twagraph.hh>

#include "ltlf_ek/bounded_trace_check.hpp"
#include "ltlf_ek/ltlf_to_dfa.hpp"
#include "ltlf_ek/output_labeled_transducer.hpp"
#include "ltlf_ek/synthesis.hpp"
#include "ltlf_ek/verify_controller.hpp"

namespace {

using ltlf_ek::holds_on_trace;
using Trace = std::vector<std::set<std::string>>;

spot::formula F(const std::string& s) {
  auto pf = spot::parse_infix_psl(s);
  EXPECT_FALSE(pf.format_errors(std::cerr)) << s;
  return pf.f;
}

bool Holds(const std::string& s, const Trace& t) {
  return holds_on_trace(F(s), t);
}

TEST(HoldsOnTrace, ConstantsAreIndependentOfTheTrace) {
  EXPECT_TRUE(Holds("1", {{}}));
  EXPECT_FALSE(Holds("0", {{"p"}, {"p"}}));
}

TEST(HoldsOnTrace, AtomIsReadAtPositionZero) {
  EXPECT_TRUE(Holds("p", {{"p"}, {}}));
  EXPECT_FALSE(Holds("p", {{}, {"p"}}));
}

TEST(HoldsOnTrace, NegationFlipsTheVerdict) {
  EXPECT_FALSE(Holds("!p", {{"p"}}));
  EXPECT_TRUE(Holds("!q", {{"p"}}));
}

TEST(HoldsOnTrace, ConjunctionNeedsBothOperands) {
  const Trace t = {{"p"}};
  EXPECT_TRUE(Holds("p & !q", t));
  EXPECT_FALSE(Holds("p & q", t));
}

TEST(HoldsOnTrace, DisjunctionNeedsOneOperand) {
  const Trace t = {{"p"}};
  EXPECT_TRUE(Holds("q | p", t));
  EXPECT_FALSE(Holds("q | !p", t));
}

TEST(HoldsOnTrace, ImplicationFailsOnlyFromTrueToFalse) {
  const Trace t = {{"p"}};
  EXPECT_TRUE(Holds("q -> p", t));
  EXPECT_FALSE(Holds("p -> q", t));
}

TEST(HoldsOnTrace, EquivalenceHoldsExactlyWhenOperandsAgree) {
  const Trace t = {{"p"}};
  EXPECT_TRUE(Holds("p <-> !q", t));
  EXPECT_FALSE(Holds("p <-> q", t));
}

TEST(HoldsOnTrace, ExclusiveOrHoldsExactlyWhenOperandsDiffer) {
  const Trace t = {{"p"}};
  EXPECT_TRUE(Holds("p xor q", t));
  EXPECT_FALSE(Holds("p xor !q", t));
}

TEST(HoldsOnTrace, WeakNextIsTrueAtTheLastPositionStrongNextIsFalse) {
  EXPECT_TRUE(Holds("X p", {{}}));
  EXPECT_FALSE(Holds("X[!] p", {{}}));
  EXPECT_TRUE(Holds("X p", {{}, {"p"}}));
  EXPECT_TRUE(Holds("X[!] p", {{}, {"p"}}));
  EXPECT_FALSE(Holds("X p", {{"p"}, {}}));
  EXPECT_FALSE(Holds("X[!] p", {{"p"}, {}}));
}

TEST(HoldsOnTrace, FinallyNeedsSomePositionIncludingTheLast) {
  EXPECT_TRUE(Holds("F p", {{"p"}}));
  EXPECT_FALSE(Holds("F p", {{}}));
  EXPECT_TRUE(Holds("F p", {{}, {}, {"p"}}));
  EXPECT_FALSE(Holds("F p", {{}, {}, {}}));
}

TEST(HoldsOnTrace, GloballyNeedsEveryPosition) {
  EXPECT_TRUE(Holds("G p", {{"p"}}));
  EXPECT_FALSE(Holds("G p", {{}}));
  EXPECT_TRUE(Holds("G p", {{"p"}, {"p"}, {"p"}}));
  EXPECT_FALSE(Holds("G p", {{"p"}, {"p"}, {}}));
}

TEST(HoldsOnTrace, UntilNeedsItsGoalWithinTheTrace) {
  EXPECT_TRUE(Holds("p U q", {{"q"}}));
  EXPECT_FALSE(Holds("p U q", {{"p"}}));
  EXPECT_TRUE(Holds("p U q", {{"p"}, {"p"}, {"q"}}));
  EXPECT_FALSE(Holds("p U q", {{"p"}, {}, {"q"}}));
  EXPECT_FALSE(Holds("p U q", {{"p"}, {"p"}, {"p"}}));
}

TEST(HoldsOnTrace, ReleaseHoldsVacuouslyWhenGoalHoldsToTheEnd) {
  EXPECT_TRUE(Holds("p R q", {{"q"}}));
  EXPECT_FALSE(Holds("p R q", {{}}));
  EXPECT_TRUE(Holds("p R q", {{"q"}, {"q"}, {"q"}}));
  EXPECT_TRUE(Holds("p R q", {{"q"}, {"p", "q"}, {}}));
  EXPECT_FALSE(Holds("p R q", {{"q"}, {"q"}, {}}));
  EXPECT_FALSE(Holds("p R q", {{"q"}, {"p"}, {"q"}}));
}

TEST(HoldsOnTrace, WeakUntilAcceptsAnUnbrokenPrefixWithoutGoal) {
  EXPECT_TRUE(Holds("p W q", {{"p"}, {"p"}, {"p"}}));
  EXPECT_TRUE(Holds("p W q", {{"p"}, {"q"}}));
  EXPECT_FALSE(Holds("p W q", {{"p"}, {}, {"q"}}));
  EXPECT_FALSE(Holds("p W q", {{}}));
}

TEST(HoldsOnTrace, StrongReleaseNeedsTheReleasingPosition) {
  EXPECT_TRUE(Holds("p M q", {{"q"}, {"p", "q"}}));
  EXPECT_FALSE(Holds("p M q", {{"q"}, {"q"}, {"q"}}));
  EXPECT_FALSE(Holds("p M q", {{"q"}, {"p"}}));
  EXPECT_TRUE(Holds("p M q", {{"p", "q"}}));
}

TEST(HoldsOnTrace, MixedNestedOperatorsMatchHandComputedVerdicts) {
  // G(p -> F(q U r)): every p is followed by a q-run ending in r.
  const std::string f = "G(p -> F(q U r))";
  EXPECT_TRUE(Holds(f, {{"p"}, {"q"}, {"r"}}));
  EXPECT_FALSE(Holds(f, {{"p"}, {"q"}, {}}));
  EXPECT_TRUE(Holds(f, {{}, {}, {}}));
  // F(p & X[!] G !q): p at 1, then q never after.
  const std::string g = "F(p & X[!] G !q)";
  EXPECT_TRUE(Holds(g, {{"q"}, {"p"}, {}}));
  EXPECT_FALSE(Holds(g, {{"q"}, {"p"}, {"q"}}));
  EXPECT_FALSE(Holds(g, {{"q"}, {}, {"p"}}));  // p last: strong next fails
  // X(p R X[!] q): from position 1, q must hold at the next position until p releases it.
  EXPECT_TRUE(Holds("X(p R X[!] q)", {{}, {"p"}, {"q"}}));
  EXPECT_FALSE(Holds("X(p R X[!] q)", {{}, {}, {"q"}}));
}

TEST(HoldsOnTrace, EmptyTraceThrowsInvalidArgument) {
  EXPECT_THROW(holds_on_trace(F("1"), {}), std::invalid_argument);
}

TEST(HoldsOnTrace, UnsupportedOperatorThrowsNamingIt) {
  const spot::formula sere = F("{p[*]}[]->q");
  try {
    holds_on_trace(sere, {{"p", "q"}});
    FAIL() << "expected std::invalid_argument";
  } catch (const std::invalid_argument& e) {
    EXPECT_NE(std::string(e.what()).find(sere.kindstr()), std::string::npos)
        << e.what();
  }
}

// ---- agreement with ltlf_to_dfa on a fixed-seed generated corpus -----------

spot::formula RandomFormula(std::mt19937& rng, const std::vector<std::string>& atoms,
                            int depth) {
  auto pick = [&](std::size_t n) {
    return std::uniform_int_distribution<std::size_t>(0, n - 1)(rng);
  };
  if (depth == 0 || pick(5) == 0) {
    if (pick(8) == 0) return pick(2) ? spot::formula::tt() : spot::formula::ff();
    return spot::formula::ap(atoms[pick(atoms.size())]);
  }
  auto sub = [&] { return RandomFormula(rng, atoms, depth - 1); };
  switch (pick(14)) {
    case 0: return spot::formula::Not(sub());
    case 1: return spot::formula::And({sub(), sub()});
    case 2: return spot::formula::Or({sub(), sub()});
    case 3: return spot::formula::Implies(sub(), sub());
    case 4: return spot::formula::X(sub());
    case 5: return spot::formula::strong_X(sub());
    case 6: return spot::formula::F(sub());
    case 7: return spot::formula::G(sub());
    case 8: return spot::formula::U(sub(), sub());
    case 9: return spot::formula::R(sub(), sub());
    case 10: return spot::formula::W(sub(), sub());
    case 11: return spot::formula::Equiv(sub(), sub());
    case 12: return spot::formula::Xor(sub(), sub());
    default: return spot::formula::M(sub(), sub());
  }
}

// Does `dfa` accept `trace` as a word?  The DFA is complete and deterministic;
// the trace is accepted iff the state reached after its last letter is final.
bool DfaAccepts(const spot::twa_graph_ptr& dfa, const Trace& trace) {
  const auto dict = dfa->get_dict();
  unsigned s = dfa->get_init_state_number();
  for (const auto& letter : trace) {
    bdd cube = bddtrue;
    for (const spot::formula& ap : dfa->ap()) {
      const bdd v = bdd_ithvar(dict->varnum(ap));
      cube &= letter.count(ap.ap_name()) ? v : bdd_not(v);
    }
    bool moved = false;
    for (const auto& e : dfa->out(s)) {
      if ((e.cond & cube) != bddfalse) {
        s = e.dst;
        moved = true;
        break;
      }
    }
    if (!moved) return false;
  }
  return dfa->state_is_accepting(s);
}

TEST(HoldsOnTrace, AgreesWithLtlfToDfaOnGeneratedFormulasAndTraces) {
  std::mt19937 rng(489);
  for (int c = 0; c < 400; ++c) {
    const std::size_t n_atoms = 2 + c % 2;
    std::vector<std::string> atoms = {"a", "b", "c"};
    atoms.resize(n_atoms);
    const spot::formula phi = RandomFormula(rng, atoms, 4);
    auto dict = spot::make_bdd_dict();
    const auto dfa = ltlf_ek::ltlf_to_dfa(phi, dict);
    for (int t = 0; t < 8; ++t) {
      const std::size_t len = 1 + rng() % 6;
      Trace trace(len);
      for (auto& letter : trace)
        for (const auto& a : atoms)
          if (rng() % 2) letter.insert(a);
      std::string shown;
      for (const auto& letter : trace) {
        shown += "{";
        for (const auto& a : letter) shown += a + ",";
        shown += "} ";
      }
      EXPECT_EQ(holds_on_trace(phi, trace), DfaAccepts(dfa, trace))
          << "phi = " << phi << "\ntrace = " << shown;
    }
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// bounded_trace_check: hand-built transducers and strategies.
// ---------------------------------------------------------------------------
namespace {

using ltlf_ek::BoundedOutcome;
using ltlf_ek::bounded_trace_check;
using ltlf_ek::BoundedTraceResult;
using ltlf_ek::Controller;
using ltlf_ek::OutputLabeledTransducer;
using ltlf_ek::Role;
using ltlf_ek::trivial_transducer;
using ltlf_ek::VariablePartition;
using ltlf_ek::verify_controller;

constexpr std::size_t kBudget = 10000;

// A one-state strategy graph over I = {i}, O = {o}: a graph that registers the
// APs so its edges can be written as BDDs.
struct Mealy {
  spot::bdd_dict_ptr dict = spot::make_bdd_dict();
  spot::twa_graph_ptr g = spot::make_twa_graph(dict);
  bdd i, o, k, p;
  Mealy(unsigned states) {
    i = bdd_ithvar(g->register_ap("i"));
    o = bdd_ithvar(g->register_ap("o"));
    k = bdd_ithvar(g->register_ap("k"));
    p = bdd_ithvar(g->register_ap("p"));
    g->new_states(states);
    g->set_init_state(0);
  }
  Controller controller() const { return Controller{g}; }
};

VariablePartition IoVars() {
  return VariablePartition::split({"i"}, {"o"}, /*governed=*/{});
}

// Winning: o is committed at every step, so F(o)-style phi closes at once.
Mealy AlwaysO() {
  Mealy m(1);
  m.g->new_edge(0, 0, m.o);
  return m;
}

// Unsplit controller that commits o at the first step and then has no move.
Mealy OneStepThenStuck() {
  Mealy m(2);
  m.g->new_edge(0, 1, m.o);
  return m;
}

// The same two controllers in the split shape: env node -> sys node -> env.
Mealy AlwaysOSplit() {
  Mealy m(2);
  m.g->new_edge(0, 1, bddtrue);
  m.g->new_edge(1, 0, m.o);
  m.g->set_named_prop("state-player", new std::vector<bool>{false, true});
  return m;
}

Mealy OneStepThenStuckSplit() {
  Mealy m(3);
  m.g->new_edge(0, 1, bddtrue);
  m.g->new_edge(1, 2, m.o);
  m.g->set_named_prop("state-player", new std::vector<bool>{false, true, false});
  return m;
}

BoundedTraceResult Check(const std::string& phi, const Mealy& m,
                         std::size_t budget = kBudget) {
  auto t_in = trivial_transducer(IoVars(), Role::t_in, m.dict);
  auto t_out = trivial_transducer(IoVars(), Role::t_out, m.dict);
  return bounded_trace_check(F(phi), IoVars(), t_in, t_out, m.controller(),
                             budget);
}

TEST(BoundedTraceCheck, WinningControllerPassesAtTheDepthTheLastPlayCloses) {
  const BoundedTraceResult r = Check("F o", AlwaysO());
  EXPECT_EQ(r.outcome, BoundedOutcome::pass);
  EXPECT_EQ(r.depth, 1u);
  EXPECT_FALSE(r.play.has_value());
}

TEST(BoundedTraceCheck, PassDepthIsTheLayerWhereTheLastPlayCloses) {
  // o holds at every position, so `o & X[!] o` first holds on a trace of
  // length 2.
  const BoundedTraceResult r = Check("o & X[!] o", AlwaysO());
  EXPECT_EQ(r.outcome, BoundedOutcome::pass);
  EXPECT_EQ(r.depth, 2u);
}

TEST(BoundedTraceCheck, ControllerWithNoMoveAfterOneStepFailsWithThatPlay) {
  const BoundedTraceResult r = Check("o & X[!] o", OneStepThenStuck());
  EXPECT_EQ(r.outcome, BoundedOutcome::fail);
  EXPECT_EQ(r.depth, 1u);
  ASSERT_TRUE(r.play.has_value());
  EXPECT_EQ(*r.play, (Trace{{"o"}}));
}

TEST(BoundedTraceCheck, ControllerWithNoMoveAtTheStartFailsWithTheEmptyPlay) {
  Mealy m(1);
  m.g->new_edge(0, 0, m.i & m.o);  // no output when !i.
  const BoundedTraceResult r = Check("F o", m);
  EXPECT_EQ(r.outcome, BoundedOutcome::fail);
  EXPECT_EQ(r.depth, 0u);
  ASSERT_TRUE(r.play.has_value());
  EXPECT_TRUE(r.play->empty());
}

TEST(BoundedTraceCheck, ControllerLoopingWithoutSatisfyingPhiIsInconclusive) {
  const BoundedTraceResult r = Check("0", AlwaysO(), /*budget=*/50);
  EXPECT_EQ(r.outcome, BoundedOutcome::inconclusive);
  EXPECT_FALSE(r.play.has_value());
  EXPECT_GE(r.depth, 1u);
}

TEST(BoundedTraceCheck, SplitAndUnsplitShapesOfTheSameControllerAgree) {
  const BoundedTraceResult a = Check("F o", AlwaysO());
  const BoundedTraceResult b = Check("F o", AlwaysOSplit());
  EXPECT_EQ(a.outcome, b.outcome);
  EXPECT_EQ(a.depth, b.depth);

  const BoundedTraceResult c = Check("o & X[!] o", OneStepThenStuck());
  const BoundedTraceResult d = Check("o & X[!] o", OneStepThenStuckSplit());
  EXPECT_EQ(c.outcome, d.outcome);
  EXPECT_EQ(c.depth, d.depth);
  EXPECT_EQ(c.play, d.play);
}

TEST(BoundedTraceCheck, DontCareWithOneLosingCompletionFails) {
  // The strategy leaves o free at the first step; o = 1 closes the play, o = 0
  // leaves it open and the controller then has no move.
  Mealy m(2);
  m.g->new_edge(0, 1, bddtrue);
  const BoundedTraceResult r = Check("o", m);
  EXPECT_EQ(r.outcome, BoundedOutcome::fail);
  EXPECT_EQ(r.depth, 1u);
  ASSERT_TRUE(r.play.has_value());
  EXPECT_EQ(*r.play, (Trace{{}}));
}

TEST(BoundedTraceCheck, DontCareWithOnlyWinningCompletionsPasses) {
  Mealy m(1);
  m.g->new_edge(0, 0, bddtrue);
  const BoundedTraceResult r = Check("o | !o", m);
  EXPECT_EQ(r.outcome, BoundedOutcome::pass);
  EXPECT_EQ(r.depth, 1u);
}

TEST(BoundedTraceCheck, AgreesWithVerifyControllerOnTheFixtures) {
  for (const auto& [phi, make] :
       std::vector<std::pair<std::string, Mealy (*)()>>{
           {"F o", AlwaysO}, {"o & X[!] o", AlwaysO},
           {"o & X[!] o", OneStepThenStuck},
           // One completion of the don't-care wins and one loses.
           {"o", [] { Mealy m(2); m.g->new_edge(0, 1, bddtrue); return m; }},
           {"o | !o", [] { Mealy m(1); m.g->new_edge(0, 0, bddtrue); return m; }},
           // The controller has no output at all when !i.
           {"F o", [] { Mealy m(1); m.g->new_edge(0, 0, m.i & m.o); return m; }},
           {"F o", [] { Mealy m(1); return m; }}}) {
    const Mealy m = make();
    auto t_in = trivial_transducer(IoVars(), Role::t_in, m.dict);
    auto t_out = trivial_transducer(IoVars(), Role::t_out, m.dict);
    const bool ok = verify_controller(F(phi), IoVars(), t_in, t_out,
                                      m.controller())
                        .ok;
    EXPECT_EQ(ok, Check(phi, m).outcome == BoundedOutcome::pass) << phi;
  }
}

// ---- Known inputs and outputs, and the rejected tables. -------------------

// A one-state transducer over I = {i, k} (k known), O = {o, p} (p known).
struct KnowledgeFixture {
  Mealy m{1};
  VariablePartition vars = VariablePartition::split({"i", "k"}, {"o", "p"},
                                                    /*governed=*/{"k", "p"});
  OutputLabeledTransducer table(bdd lambda, bdd sigma0, bdd sigma1) const {
    auto g = spot::make_twa_graph(m.dict);
    g->register_ap("i"); g->register_ap("k");
    g->register_ap("o"); g->register_ap("p");
    g->new_states(1);
    g->set_init_state(0);
    g->new_edge(0, 0, bddtrue);
    return OutputLabeledTransducer(g, {lambda}, sigma0, sigma1);
  }
  OutputLabeledTransducer t_in(bdd lambda) const {
    return table(lambda, m.i, m.k);
  }
  OutputLabeledTransducer t_out(bdd lambda) const {
    return table(lambda, m.i & m.k & m.o, m.p);
  }
  Controller echo() {  // o on every input.
    m.g->new_edge(0, 0, m.o);
    return m.controller();
  }
};

TEST(BoundedTraceCheck, KnownInputsAndOutputsAreReadFromTheirOwnTables) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  // T_in commits k; T_out commits p exactly when o.
  const BoundedTraceResult r = bounded_trace_check(
      F("k & p"), f.vars, f.t_in(f.m.k), f.t_out(bdd_biimp(f.m.o, f.m.p)), c,
      kBudget);
  EXPECT_EQ(r.outcome, BoundedOutcome::pass);
  EXPECT_EQ(r.depth, 1u);
}

// A strategy edge guarded by the known output p is asked about the letter T_out
// has committed p in: T_out commits p, so the edge allows every free output.
TEST(BoundedTraceCheck, StrategyGuardOverAKnownOutputSeesTOutsCommitment) {
  KnowledgeFixture f;
  f.m.g->new_edge(0, 0, f.m.p);
  const BoundedTraceResult r = bounded_trace_check(
      F("p"), f.vars, f.t_in(f.m.k), f.t_out(f.m.p), f.m.controller(), kBudget);
  EXPECT_EQ(r.outcome, BoundedOutcome::pass);
  EXPECT_EQ(r.depth, 1u);
}

TEST(BoundedTraceCheck, StrategyGuardOverAKnownOutputThatTOutDeniesIsADeadEnd) {
  KnowledgeFixture f;
  f.m.g->new_edge(0, 0, f.m.p);
  const BoundedTraceResult r = bounded_trace_check(
      F("p"), f.vars, f.t_in(f.m.k), f.t_out(!f.m.p), f.m.controller(), kBudget);
  EXPECT_EQ(r.outcome, BoundedOutcome::fail);
  EXPECT_EQ(r.depth, 0u);
}

// The message of the std::invalid_argument the check throws.
template <class Fn>
std::string RejectionOf(Fn&& fn) {
  try {
    fn();
  } catch (const std::invalid_argument& e) {
    return e.what();
  }
  return "";
}

TEST(BoundedTraceCheck, TInWithUndefinedLambdaIsRejectedAsPartial) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  const std::string what = RejectionOf([&] {
    bounded_trace_check(F("k"), f.vars, f.t_in(bddfalse),
                        f.t_out(bdd_biimp(f.m.o, f.m.p)), c, kBudget);
  });
  EXPECT_NE(what.find("T_in is partial: lambda"), std::string::npos) << what;
}

TEST(BoundedTraceCheck, TInWithLambdaUndefinedOnOneInputIsRejectedAsPartial) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  // lambda commits k only when i: undefined on the letters with !i.
  const std::string what = RejectionOf([&] {
    bounded_trace_check(F("k"), f.vars, f.t_in(f.m.i & f.m.k),
                        f.t_out(bdd_biimp(f.m.o, f.m.p)), c, kBudget);
  });
  EXPECT_NE(what.find("T_in is partial: lambda"), std::string::npos) << what;
}

TEST(BoundedTraceCheck, TInWithUndefinedDeltaIsRejectedAsPartial) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  auto g = spot::make_twa_graph(f.m.dict);
  g->register_ap("i"); g->register_ap("k");
  g->register_ap("o"); g->register_ap("p");
  g->new_states(1);
  g->set_init_state(0);
  g->new_edge(0, 0, f.m.i);  // delta undefined on the letters with !i.
  const OutputLabeledTransducer t_in(g, {f.m.k}, f.m.i, f.m.k);
  const std::string what = RejectionOf([&] {
    bounded_trace_check(F("k"), f.vars, t_in, f.t_out(bdd_biimp(f.m.o, f.m.p)),
                        c, kBudget);
  });
  EXPECT_NE(what.find("T_in is partial: delta"), std::string::npos) << what;
}

TEST(BoundedTraceCheck, TOutWithUndefinedLambdaIsRejectedAsPartial) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  const std::string what = RejectionOf([&] {
    bounded_trace_check(F("k"), f.vars, f.t_in(f.m.k), f.t_out(bddfalse), c,
                        kBudget);
  });
  EXPECT_NE(what.find("T_out is partial: lambda"), std::string::npos) << what;
}

TEST(BoundedTraceCheck, TOutWithUndefinedDeltaIsRejectedAsPartial) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  auto g = spot::make_twa_graph(f.m.dict);
  g->register_ap("i"); g->register_ap("k");
  g->register_ap("o"); g->register_ap("p");
  g->new_states(1);
  g->set_init_state(0);
  g->new_edge(0, 0, f.m.o);  // delta undefined on the letters with !o.
  const OutputLabeledTransducer t_out(g, {bdd_biimp(f.m.o, f.m.p)},
                                      f.m.i & f.m.k & f.m.o, f.m.p);
  const std::string what = RejectionOf([&] {
    bounded_trace_check(F("k"), f.vars, f.t_in(f.m.k), t_out, c, kBudget);
  });
  EXPECT_NE(what.find("T_out is partial: delta"), std::string::npos) << what;
}

TEST(BoundedTraceCheck, NonFunctionalTInIsRejected) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  EXPECT_THROW(bounded_trace_check(F("k"), f.vars, f.t_in(bddtrue),
                                   f.t_out(bdd_biimp(f.m.o, f.m.p)), c, kBudget),
               std::invalid_argument);
}

TEST(BoundedTraceCheck, NonFunctionalTOutIsRejected) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  EXPECT_THROW(bounded_trace_check(F("k"), f.vars, f.t_in(f.m.k),
                                   f.t_out(bddtrue), c, kBudget),
               std::invalid_argument);
}

// ---------------------------------------------------------------------------
// replay_witness.
// ---------------------------------------------------------------------------

using ltlf_ek::ReplayOutcome;
using ltlf_ek::replay_witness;
using ltlf_ek::Witness;

bdd Letter(const Mealy& m, bool i, bool o) {
  return (i ? m.i : !m.i) & (o ? m.o : !m.o);
}

// Commits !o at every step, so F(o) is never met: a lasso counterexample.
Mealy AlwaysNotO() {
  Mealy m(1);
  m.g->new_edge(0, 0, !m.o);
  return m;
}

ReplayOutcome Replay(const std::string& phi, const Mealy& m, const Witness& w,
                     std::size_t budget = 200) {
  auto t_in = trivial_transducer(IoVars(), Role::t_in, m.dict);
  auto t_out = trivial_transducer(IoVars(), Role::t_out, m.dict);
  return replay_witness(F(phi), IoVars(), t_in, t_out, m.controller(), w,
                        budget);
}

Witness WitnessOf(const std::string& phi, const Mealy& m) {
  auto t_in = trivial_transducer(IoVars(), Role::t_in, m.dict);
  auto t_out = trivial_transducer(IoVars(), Role::t_out, m.dict);
  const auto r = verify_controller(F(phi), IoVars(), t_in, t_out, m.controller());
  EXPECT_FALSE(r.ok);
  return *r.counterexample;
}

TEST(ReplayWitness, ConfirmsTheLassoVerifyControllerReturns) {
  const Mealy m = AlwaysNotO();
  EXPECT_EQ(Replay("F o", m, WitnessOf("F o", m)), ReplayOutcome::confirmed);
}

TEST(ReplayWitness, ConfirmsTheDeadEndWitnessVerifyControllerReturns) {
  const Mealy m = OneStepThenStuck();
  EXPECT_EQ(Replay("o & X[!] o", m, WitnessOf("o & X[!] o", m)),
            ReplayOutcome::confirmed);
}

TEST(ReplayWitness, RefutesALetterTheControllerDoesNotAllow) {
  const Mealy m = AlwaysNotO();
  const Witness corrupted{{Letter(m, false, true)}, {Letter(m, false, false)}};
  EXPECT_EQ(Replay("F o", m, corrupted), ReplayOutcome::refuted);
}

TEST(ReplayWitness, RefutesAPrefixThatSatisfiesPhi) {
  const Mealy m = AlwaysO();
  const Witness corrupted{{Letter(m, false, true)}, {Letter(m, false, true)}};
  EXPECT_EQ(Replay("F o", m, corrupted), ReplayOutcome::refuted);
}

TEST(ReplayWitness, RefutesADeadEndWitnessWhereTheControllerStillHasAMove) {
  const Mealy m = AlwaysNotO();
  const Witness corrupted{{Letter(m, false, false)}, {}};
  EXPECT_EQ(Replay("F o", m, corrupted), ReplayOutcome::refuted);
}

TEST(ReplayWitness, IsInconclusiveWhenTheBudgetIsBelowOneUnrolling) {
  const Mealy m = AlwaysNotO();
  const Witness w = WitnessOf("F o", m);
  ASSERT_GE(w.prefix.size() + w.cycle.size(), 1u);
  EXPECT_EQ(Replay("F o", m, w, /*budget=*/w.prefix.size() + w.cycle.size() - 1),
            ReplayOutcome::inconclusive);
}

TEST(ReplayWitness, UnrollsALassoToAFewMultiplesOfItsLengthNotTheBudget) {
  const Mealy m = AlwaysNotO();
  const Witness w = WitnessOf("F o", m);
  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(Replay("F o", m, w, /*budget=*/1000000), ReplayOutcome::confirmed);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(1));
}

TEST(ReplayWitness, StillRefutesAPrefixThatSatisfiesPhiAtTheDefaultBudget) {
  const Mealy m = AlwaysO();
  const Witness corrupted{{Letter(m, false, true)}, {Letter(m, false, true)}};
  EXPECT_EQ(Replay("F o", m, corrupted, /*budget=*/1000000),
            ReplayOutcome::refuted);
}

bdd KnowledgeLetter(const Mealy& m, bool i, bool k, bool o, bool p) {
  return (i ? m.i : !m.i) & (k ? m.k : !m.k) & (o ? m.o : !m.o) &
         (p ? m.p : !m.p);
}

// T_in commits k, T_out commits p exactly when o, the controller echoes o.
ReplayOutcome KnowledgeReplay(const Witness& w) {
  KnowledgeFixture f;
  const Controller c = f.echo();
  return replay_witness(F("F !o"), f.vars, f.t_in(f.m.k),
                        f.t_out(bdd_biimp(f.m.o, f.m.p)), c, w, 200);
}

TEST(ReplayWitness, ConfirmsALetterBothKnowledgeTablesAndTheControllerAllow) {
  const Mealy m(1);
  EXPECT_EQ(KnowledgeReplay({{}, {KnowledgeLetter(m, false, true, true, true)}}),
            ReplayOutcome::confirmed);
}

TEST(ReplayWitness, RefutesALetterTInsLambdaDisagreesWith) {
  const Mealy m(1);
  EXPECT_EQ(KnowledgeReplay({{}, {KnowledgeLetter(m, false, false, true, true)}}),
            ReplayOutcome::refuted);
}

TEST(ReplayWitness, RefutesALetterTOutsLambdaDisagreesWith) {
  const Mealy m(1);
  EXPECT_EQ(KnowledgeReplay({{}, {KnowledgeLetter(m, false, true, true, false)}}),
            ReplayOutcome::refuted);
}

}  // namespace
