#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <spot/tl/parse.hh>

#include "ltlf_ek/bounded_trace_check.hpp"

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

TEST(HoldsOnTrace, BooleanConnectives) {
  const Trace t = {{"p"}};
  EXPECT_FALSE(Holds("!p", t));
  EXPECT_TRUE(Holds("p & !q", t));
  EXPECT_FALSE(Holds("p & q", t));
  EXPECT_TRUE(Holds("q | p", t));
  EXPECT_FALSE(Holds("q | !p", t));
  EXPECT_TRUE(Holds("q -> p", t));
  EXPECT_FALSE(Holds("p -> q", t));
  EXPECT_TRUE(Holds("p <-> !q", t));
  EXPECT_FALSE(Holds("p <-> q", t));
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

TEST(HoldsOnTrace, NestedMixedOperatorsDepthThree) {
  // G(p -> F(q U r)) -- depth 4.
  const std::string f = "G(p -> F(q U r))";
  EXPECT_TRUE(Holds(f, {{"p"}, {"q"}, {"r"}}));
  EXPECT_FALSE(Holds(f, {{"p"}, {"q"}, {}}));
  EXPECT_TRUE(Holds(f, {{}, {}, {}}));
  // F(p & X[!] G !q): p at 1, then q never after.
  const std::string g = "F(p & X[!] G !q)";
  EXPECT_TRUE(Holds(g, {{"q"}, {"p"}, {}}));
  EXPECT_FALSE(Holds(g, {{"q"}, {"p"}, {"q"}}));
  EXPECT_FALSE(Holds(g, {{"q"}, {}, {"p"}}));  // p last: strong next fails
  // X(p R X[!] q) on a 3-trace.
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

}  // namespace
