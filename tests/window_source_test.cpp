#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <gtest/gtest.h>
#include <sstream>
#include "ltlf_ek/role.hpp"
#include "ltlf_ek/transducer_io.hpp"
#include "ltlf_ek/variables.hpp"
#include "ltlf_ek/window_source.hpp"

namespace ltlf_ek {
namespace {

int Count(const std::string& text, const std::string& needle) {
  int n = 0;
  for (std::size_t at = text.find(needle); at != std::string::npos;
       at = text.find(needle, at + 1))
    ++n;
  return n;
}

TEST(WindowSource, WeakNextNestsXAroundTheInner) {
  EXPECT_EQ(weak_next(0, "k"), "k");
  EXPECT_EQ(weak_next(3, "!k"), "X(X(X(!k)))");
}

TEST(WindowSource, DelayTableReadsTheFreeInputDepthStepsBack) {
  for (int d = 1; d <= 3; ++d) {
    const WindowSource src = delay_window_source(d);
    EXPECT_EQ(src.kind, WindowKind::kDelay);
    EXPECT_EQ(src.free_inputs, 1);
    EXPECT_EQ(src.depth, d);
    ASSERT_EQ(src.table.size(), 1u << (d + 1));
    for (unsigned idx = 0; idx < src.table.size(); ++idx)
      EXPECT_EQ(src.table[idx], ((idx >> d) & 1u) != 0) << "d=" << d;
  }
}

TEST(WindowSource, TinFileHasTwoToTheMTimesDStates) {
  for (int d = 1; d <= 3; ++d) {
    const std::string text = window_tin_file(delay_window_source(d));
    EXPECT_NE(text.find("States: " + std::to_string(1 << d) + "\n"),
              std::string::npos);
    EXPECT_EQ(Count(text, "State: "), 1 << d);
  }
}

TEST(WindowSource, DelayDepthOnePsiInIsTheGuardedWeakXShape) {
  const std::string psi = window_psi_in(delay_window_source(1));
  // d = 1: one head clause of length 1, then G of the length-2 clause.
  EXPECT_EQ(Count(psi, "G("), 1);
  EXPECT_EQ(Count(psi, "->"), 2 + 4);
  EXPECT_EQ(psi.find("X[!]"), std::string::npos);
}

TEST(WindowSource, PsiInClauseCountFollowsTheWindowOfTheDrawnSource) {
  std::mt19937 rng(7);
  for (int i = 0; i < 20; ++i) {
    const WindowSource src = draw_window_source(rng);
    const int m = src.free_inputs, d = src.depth;
    int clauses = 1 << (m * (d + 1));
    for (int s = 0; s < d; ++s) clauses += 1 << (m * (s + 1));
    EXPECT_EQ(Count(window_psi_in(src), "->"), clauses)
        << WindowKindName(src.kind) << " m=" << m << " d=" << d;
    EXPECT_EQ(src.table.size(), 1u << (m * (d + 1)));
  }
}

TEST(WindowSource, KindNamesAreTheLowercaseMemberNames) {
  EXPECT_STREQ(WindowKindName(WindowKind::kConst), "const");
  EXPECT_STREQ(WindowKindName(WindowKind::kCopy), "copy");
  EXPECT_STREQ(WindowKindName(WindowKind::kDelay), "delay");
  EXPECT_STREQ(WindowKindName(WindowKind::kWindow), "window");
  EXPECT_EQ(free_input_name(3), "a3");
}

// Golden text captured from draw_window_source(mt19937(6)) on 6c774e2, the
// commit before the sources/target fields: four draws, each "=== kind m d",
// the T_in file, "---", then psi_in; then the next raw rng output.
const char* const kTinGolden = R"GOLD(=== window m=2 d=0
HOA: v1
States: 1
Start: 0
AP: 3 "a0" "a1" "k"
acc-name: all
Acceptance: 0 t
--BODY--
State: 0
  [!0&!1] 0
  [0&!1] 0
  [!0&1] 0
  [0&1] 0
--END--
%%LAMBDA
state 0: ((1 & !a0 & !a1) & !k) | ((1 & a0 & !a1) & k) | ((1 & !a0 & a1) & k) | ((1 & a0 & a1) & !k)
---
1 & G(1 & ((1 & !a0 & !a1) -> !k) & ((1 & a0 & !a1) -> k) & ((1 & !a0 & a1) -> k) & ((1 & a0 & a1) -> !k))
=== const m=1 d=0
HOA: v1
States: 1
Start: 0
AP: 2 "a0" "k"
acc-name: all
Acceptance: 0 t
--BODY--
State: 0
  [!0] 0
  [0] 0
--END--
%%LAMBDA
state 0: ((1 & !a0) & !k) | ((1 & a0) & !k)
---
1 & G(1 & ((1 & !a0) -> !k) & ((1 & a0) -> !k))
=== copy m=1 d=0
HOA: v1
States: 1
Start: 0
AP: 2 "a0" "k"
acc-name: all
Acceptance: 0 t
--BODY--
State: 0
  [!0] 0
  [0] 0
--END--
%%LAMBDA
state 0: ((1 & !a0) & !k) | ((1 & a0) & k)
---
1 & G(1 & ((1 & !a0) -> !k) & ((1 & a0) -> k))
=== delay m=1 d=1
HOA: v1
States: 2
Start: 0
AP: 2 "a0" "k"
acc-name: all
Acceptance: 0 t
--BODY--
State: 0
  [!0] 0
  [0] 1
State: 1
  [!0] 0
  [0] 1
--END--
%%LAMBDA
state 0: ((1 & !a0) & !k) | ((1 & a0) & !k)
state 1: ((1 & !a0) & k) | ((1 & a0) & k)
---
1 & (1 & ((1 & !a0) -> !k) & ((1 & a0) -> !k)) & G(1 & ((1 & !a0 & !X(a0)) -> X(!k)) & ((1 & a0 & !X(a0)) -> X(k)) & ((1 & !a0 & X(a0)) -> X(!k)) & ((1 & a0 & X(a0)) -> X(k)))
NEXT 2073750689
)GOLD";

TEST(WindowSource, DefaultSeedTinPairTextIsUnchangedByTheSourcesField) {
  std::mt19937 rng(6);
  std::string got;
  for (int i = 0; i < 4; ++i) {
    const WindowSource src = draw_window_source(rng);
    EXPECT_TRUE(src.sources.empty());
    EXPECT_EQ(src.target, "k");
    got += std::string("=== ") + WindowKindName(src.kind) +
           " m=" + std::to_string(src.free_inputs) +
           " d=" + std::to_string(src.depth) + "\n" + window_tin_file(src) +
           "---\n" + window_psi_in(src) + "\n";
  }
  got += "NEXT " + std::to_string(rng()) + "\n";
  EXPECT_EQ(got, kTinGolden);
}

// The delay member at d = 1 as 6c774e2 wrote it, in full.
TEST(WindowSource, DelayDepthOneTinPairTextIsUnchanged) {
  const WindowSource src = delay_window_source(1);
  EXPECT_EQ(window_tin_file(src),
            "HOA: v1\nStates: 2\nStart: 0\nAP: 2 \"a0\" \"k\"\n"
            "acc-name: all\nAcceptance: 0 t\n--BODY--\n"
            "State: 0\n  [!0] 0\n  [0] 1\n"
            "State: 1\n  [!0] 0\n  [0] 1\n--END--\n%%LAMBDA\n"
            "state 0: ((1 & !a0) & !k) | ((1 & a0) & !k)\n"
            "state 1: ((1 & !a0) & k) | ((1 & a0) & k)\n");
  EXPECT_EQ(window_psi_in(src),
            "1 & (1 & ((1 & !a0) -> !k) & ((1 & a0) -> !k)) & "
            "G(1 & ((1 & !a0 & !X(a0)) -> X(!k)) & ((1 & a0 & !X(a0)) -> "
            "X(k)) & ((1 & !a0 & X(a0)) -> X(!k)) & ((1 & a0 & X(a0)) -> "
            "X(k)))");
}

VariablePartition ToutPartition() {
  VariablePartition p;
  p.input_free = {"a0", "a1"};
  p.input_known = {"k"};
  p.output_free = {"o0", "o1"};
  p.output_known = {"x"};
  return p;
}

WindowSource HandSource(WindowKind kind, int depth, const std::string& signal,
                        std::vector<bool> table) {
  WindowSource src;
  src.kind = kind;
  src.free_inputs = 1;
  src.depth = depth;
  src.table = std::move(table);
  src.sources = {signal};
  src.target = "x";
  return src;
}

TEST(WindowSource, ToutCopyFromOfreeHasTheHandCheckedText) {
  const WindowSource src = HandSource(WindowKind::kCopy, 0, "o0", {false, true});
  EXPECT_EQ(window_tout_file(src),
            "HOA: v1\nStates: 1\nStart: 0\nAP: 2 \"o0\" \"x\"\n"
            "acc-name: all\nAcceptance: 0 t\n--BODY--\n"
            "State: 0\n  [!0] 0\n  [0] 0\n--END--\n%%LAMBDA\n"
            "state 0: ((1 & !o0) & !x) | ((1 & o0) & x)\n");
  EXPECT_NE(window_psi_out(src).find("((1 & o0) -> x)"), std::string::npos);
}

TEST(WindowSource, ToutDelayOnOfreeHasTheHandCheckedText) {
  const WindowSource src = delay_window_source(1);
  WindowSource d = HandSource(WindowKind::kDelay, 1, "o0", src.table);
  EXPECT_EQ(window_tout_file(d),
            "HOA: v1\nStates: 2\nStart: 0\nAP: 2 \"o0\" \"x\"\n"
            "acc-name: all\nAcceptance: 0 t\n--BODY--\n"
            "State: 0\n  [!0] 0\n  [0] 1\n"
            "State: 1\n  [!0] 0\n  [0] 1\n--END--\n%%LAMBDA\n"
            "state 0: ((1 & !o0) & !x) | ((1 & o0) & !x)\n"
            "state 1: ((1 & !o0) & x) | ((1 & o0) & x)\n");
  const std::string psi = window_psi_out(d);
  EXPECT_NE(psi.find("o0"), std::string::npos);
  EXPECT_EQ(psi.find("X[!]"), std::string::npos);
  EXPECT_EQ(psi.find("a0"), std::string::npos);
}

void ExpectDrawnToutsParseDeterministicAndTotal(bool with_k) {
  std::vector<std::string> readable = {"a0", "a1", "o0", "o1"};
  if (with_k) readable.push_back("k");
  VariablePartition partition = ToutPartition();
  if (!with_k) partition.input_known.clear();
  std::mt19937 rng(508);
  for (int i = 0; i < 64; ++i) {
    const WindowSource src = draw_output_window_source(rng, readable);
    EXPECT_EQ(src.target, "x");
    EXPECT_LE(src.free_inputs, 2);
    EXPECT_LE(src.depth, 2);
    EXPECT_LE(src.free_inputs * (src.depth + 1), 4);
    const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
    std::istringstream in(window_tout_file(src));
    const OutputLabeledTransducer tau =
        parse_transducer(in, partition, Role::t_out, dict);
    const spot::const_twa_graph_ptr g = tau.delta_dfa();
    // Total and deterministic: each state's outgoing guards partition 1.
    for (unsigned q = 0; q < g->num_states(); ++q) {
      bdd seen = bdd_false();
      for (const auto& e : g->out(q)) {
        EXPECT_EQ(seen & e.cond, bdd_false()) << "case " << i;
        seen |= e.cond;
      }
      EXPECT_EQ(seen, bdd_true()) << "case " << i;
    }
    // lambda is total and functional: on every Sigma0 letter (I u Ofree) each
    // state emits exactly x or !x, the table's value for that window.
    const spot::twa_graph_ptr probe = spot::make_twa_graph(dict);
    const bdd x = bdd_ithvar(probe->register_ap("x"));
    std::vector<std::string> sigma0 = {"a0", "a1", "o0", "o1"};
    if (with_k) sigma0.push_back("k");
    const int m = src.free_inputs;
    for (unsigned q = 0; q < g->num_states(); ++q) {
      for (unsigned bits = 0; bits < (1u << sigma0.size()); ++bits) {
        bdd v = bdd_true();
        std::map<std::string, bool> value;
        for (std::size_t j = 0; j < sigma0.size(); ++j) {
          value[sigma0[j]] = (bits >> j) & 1u;
          const bdd var = bdd_ithvar(probe->register_ap(sigma0[j]));
          v &= value[sigma0[j]] ? var : !var;
        }
        unsigned c = 0;
        for (int s = 0; s < m; ++s)
          if (value.at(src.sources[s])) c |= 1u << s;
        const bool want = src.table[c | (q << m)];
        EXPECT_EQ(tau.lambda(q, v), std::optional<bdd>(want ? x : !x))
            << "case " << i << " state " << q << " bits " << bits;
      }
    }
  }
}

TEST(WindowSource, EveryDrawnOutOnlyToutParsesAsToutDeterministicAndTotal) {
  ExpectDrawnToutsParseDeterministicAndTotal(/*with_k=*/false);
}

TEST(WindowSource, EveryDrawnToutWithKnownInputParsesAsToutDeterministicAndTotal) {
  ExpectDrawnToutsParseDeterministicAndTotal(/*with_k=*/true);
}

TEST(WindowSource, DrawOutputRejectsEmptyOrDuplicateReadable) {
  std::mt19937 rng(1);
  EXPECT_THROW(draw_output_window_source(rng, {}), std::invalid_argument);
  EXPECT_THROW(draw_output_window_source(rng, {"a0", "a0"}),
               std::invalid_argument);
}

}  // namespace
}  // namespace ltlf_ek
