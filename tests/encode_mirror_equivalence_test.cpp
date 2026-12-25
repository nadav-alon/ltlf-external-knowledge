#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <spot/misc/optionmap.hh>
#include <spot/tl/defaultenv.hh>
#include <spot/tl/parse.hh>
#include <spot/tl/print.hh>
#include <spot/tl/randomltl.hh>
#include <spot/twa/bdddict.hh>

#include "ltlf_ek/bench_suite.hpp"
#include "ltlf_ek/detail/mona_dfa.hpp"
#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"
#include "support/first_order_mirror.hpp"

// encode_mirror's set-variable encoding against the first-order reference
// (tests/support/first_order_mirror.hpp): for each formula, MONA itself
// decides that the two encodings define the same language.
namespace {

using ltlf_ek::detail::encode_mirror;
using ltlf_ek::test_support::MonaFindsEncodingsEquivalent;

constexpr unsigned kRandomSeed = 522;
constexpr int kRandomFormulaCount = 300;

std::string Str(const spot::formula& f) {
  std::ostringstream os;
  os << f;
  return os.str();
}

// Every operator kind occurring in f.
void CollectKinds(const spot::formula& f, std::set<spot::op>& kinds) {
  kinds.insert(f.kind());
  for (const spot::formula& child : f) CollectKinds(child, kinds);
}

// kRandomFormulaCount random LTLf formulas over {a, b, c}, tree sizes 4 to 13,
// drawn with every operator encode_mirror covers given a nonzero priority.
std::vector<spot::formula> RandomFormulas() {
  spot::atomic_prop_set aps;
  for (const char* name : {"a", "b", "c"})
    aps.insert(spot::default_environment::instance().require(name));
  std::vector<spot::formula> out;
  for (int i = 0; i < kRandomFormulaCount; ++i) {
    spot::option_map opts;
    opts.set("output", spot::randltlgenerator::LTL);
    opts.set("tree_size_min", 4 + i % 10);
    opts.set("tree_size_max", 4 + i % 10);
    opts.set("seed", static_cast<int>(kRandomSeed + i));
    // Unsimplified, so xor, implies and equiv survive the draw.
    opts.set("simplification_level", 0);
    char priorities[] =
        "true=1,false=1,strongX=2,X=2,F=1,G=1,U=1,R=1,W=1,M=1,xor=1,"
        "implies=1,equiv=1";
    spot::randltlgenerator generator(aps, opts, priorities);
    const spot::formula f = generator.next();
    if (!f) throw std::runtime_error("randltlgenerator produced no formula");
    out.push_back(f);
  }
  return out;
}

TEST(EncodeMirrorEquivalence, RandomFormulasCoverEveryOperator) {
  std::set<spot::op> kinds;
  for (const spot::formula& f : RandomFormulas()) CollectKinds(f, kinds);
  for (spot::op kind :
       {spot::op::tt, spot::op::ff, spot::op::ap, spot::op::Not, spot::op::And,
        spot::op::Or, spot::op::Xor, spot::op::Implies, spot::op::Equiv,
        spot::op::X, spot::op::strong_X, spot::op::F, spot::op::G, spot::op::U,
        spot::op::R, spot::op::W, spot::op::M})
    EXPECT_TRUE(kinds.count(kind))
        << "no random formula contains op " << static_cast<int>(kind);
}

TEST(EncodeMirrorEquivalence, MonaFindsEncodingsEquivalentOnRandomFormulas) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona))";
#endif
  for (const spot::formula& f : RandomFormulas())
    EXPECT_TRUE(MonaFindsEncodingsEquivalent(f)) << "phi = " << Str(f);
}

// The formulas the past_ltlf_to_dfa, ltlf_to_nfa and MTNFA tests use by name.
TEST(EncodeMirrorEquivalence, MonaFindsEncodingsEquivalentOnTestFormulas) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona))";
#endif
  for (const char* text :
       {"1", "0", "a", "a & !b", "a | b", "!a", "!a&b", "a&!b", "a&b", "G(a)",
        "F(a)", "X[!] a", "!(a & b) | c", "G(i -> o)", "G(k -> o)", "G(o)",
        "F(o)", "X[!](X[!]1 & (o <-> X[!]k))",
        "G((a0 -> X(X(k))) & (!a0 -> X(X(!k))))", "X(a) & X[!](b)",
        "a W b", "a M b", "(a U b) & (a W b) & G(a) & (b R a)"}) {
    const spot::formula f = spot::parse_formula(text);
    EXPECT_TRUE(MonaFindsEncodingsEquivalent(f)) << "phi = " << text;
  }
}

// The oracle can fail: MONA rejects the equivalence of two different
// languages, for each pair of an operator and its dual.
TEST(EncodeMirrorEquivalence, MonaRejectsEncodingsOfDifferentFormulas) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona))";
#endif
  for (const auto& [reference, encoded] :
       std::vector<std::pair<const char*, const char*>>{
           {"F a", "G a"}, {"X a", "X[!] a"}, {"a U b", "a W b"},
           {"a R b", "a M b"}}) {
    EXPECT_FALSE(MonaFindsEncodingsEquivalent(
        spot::parse_formula(reference), spot::parse_formula(encoded)))
        << reference << " vs " << encoded;
  }
}

// A temporal subformula used more than once gets one set under the top `ex2`;
// one used once is bound at its use site; X over a boolean operand gets none.
TEST(EncodeMirrorEquivalence, RepeatedSubformulaSharesOneSet) {
  const std::string source =
      encode_mirror(spot::parse_formula("(F a & G b) | (F a & X[!] F a)"))
          .source;
  // F a is used three times (twice directly, once under X[!]): one shared
  // set.  G b and X[!] F a are used once each: bound at the use site.
  EXPECT_NE(source.find("\nex2 _ekset0: "), std::string::npos) << source;
  EXPECT_EQ(source.find("_ekset0,"), std::string::npos) << source;
  EXPECT_EQ(source.find("_ekset3"), std::string::npos) << source;
  EXPECT_NE(source.find("(ex2 _ekset1: "), std::string::npos) << source;
}

TEST(EncodeMirrorEquivalence, SingleUseSetIsBoundAtItsUseSite) {
  const std::string source = encode_mirror(spot::parse_formula("F a")).source;
  EXPECT_EQ(source.find("\nex2"), std::string::npos) << source;
  EXPECT_NE(source.find("(ex2 _ekset0: "), std::string::npos) << source;
}

TEST(EncodeMirrorEquivalence, NextOverBooleanOperandGetsNoSet) {
  for (const char* text : {"X a", "X[!] (a & !b)", "X a & X a"}) {
    const std::string source = encode_mirror(spot::parse_formula(text)).source;
    EXPECT_EQ(source.find("ex2"), std::string::npos) << source;
  }
  // X over a temporal operand does get one.
  EXPECT_NE(encode_mirror(spot::parse_formula("X F a")).source.find("ex2"),
            std::string::npos);
}

TEST(EncodeMirrorEquivalence, PurelyBooleanFormulaDeclaresNoSet) {
  const std::string source = encode_mirror(spot::parse_formula("a & !b")).source;
  EXPECT_EQ(source.find("ex2"), std::string::npos) << source;
}

TEST(EncodeMirrorEquivalence, RejectsApWithReservedSetPrefix) {
  EXPECT_THROW(encode_mirror(spot::formula::ap("_ekset0")), std::runtime_error);
  EXPECT_THROW(encode_mirror(spot::formula::ap("_eksetx")), std::runtime_error);
}

// The encoder's own names are variables MONA takes: a formula using a set and
// a position variable compiles.
TEST(EncodeMirrorEquivalence, EncoderNamesAreMonaVariables) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona))";
#endif
  EXPECT_NO_THROW(ltlf_ek::detail::run_mona(
      encode_mirror(spot::parse_formula("a U X[!] b")).source));
}

// The co-generated n = 6 knowledge-as-formula goal (the nfa-product-nk arm's
// `psi_in -> phi`) took 5393 position variables under the first-order
// encoding, past MONA's 16-bit variable index.
TEST(EncodeMirrorEquivalence, CoGeneratedSixAsFormulaPassesMona) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona))";
#endif
  const ltlf_ek::BenchFamily* family = nullptr;
  for (const auto& f : ltlf_ek::bench_families())
    if (f->name() == "co-generated") family = f.get();
  ASSERT_NE(family, nullptr);
  for (std::int64_t realizable : {1, 0}) {
    const ltlf_ek::BenchCase c =
        family->instantiate({{"n", 6}, {"realizable", realizable}});
    ASSERT_TRUE(c.psi_in.has_value());
    const spot::formula goal = spot::parse_formula(
        "(" + *c.psi_in + ") -> (" + spot::str_psl(c.phi) + ")");
    EXPECT_NO_THROW(
        ltlf_ek::detail::past_ltlf_to_dfa(goal, spot::make_bdd_dict()))
        << "realizable = " << realizable;
  }
}

}  // namespace
