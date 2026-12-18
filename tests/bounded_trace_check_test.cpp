#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <spot/tl/parse.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twa/twagraph.hh>

#include "ltlf_ek/bounded_trace_check.hpp"
#include "ltlf_ek/ltlf_to_dfa.hpp"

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
