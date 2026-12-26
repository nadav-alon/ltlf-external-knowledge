// External, independent realizability oracle (docs/prd/ltlfsynt-oracle.md):
// drives the built `ltlf-ek-synth` binary (Method 2 / DfaProduct, known-input
// Tin) and Spot's own `ltlfsynt` binary as two *separate* subprocesses on the
// equirealizable assumption-reduction encoding psi_in -> phi, and compares
// only the printed REALIZABLE/UNREALIZABLE verdict word.  The two paths share
// no code -- that is what makes the check independent (PRD "Behaviour" #1);
// this file adds no production C++, only test fixtures.
//
// GTEST_SKIP()s wholesale when `ltlfsynt` cannot be located/run (CMake
// find_program(LTLFSYNT_EXECUTABLE) + the LTLFSYNT_BIN env override), so a
// clean CI box without Spot's CLI tools is a no-op, not a failure.

// Pre-2.13 op::strong_X opt-in (docs/prd/generated-corpus-oracle.md "Formula
// generation"): must precede the *first* transitive inclusion of
// <spot/tl/formula.hh> below (e.g. via <spot/tl/parse.hh>), hence this file's
// very first lines.  Since Spot 2.13 strong_X is unconditionally part of the
// public op enum and this define is a no-op there, but it is kept for
// portability to Spot [2.9, 2.13).
#define SPOT_USES_STRONG_X 1

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <queue>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

#include <gtest/gtest.h>
#include <spot/misc/optionmap.hh>
#include <spot/misc/random.hh>
#include <spot/tl/defaultenv.hh>
#include <spot/tl/parse.hh>
#include <spot/tl/print.hh>
#include <spot/tl/randomltl.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twa/formula2bdd.hh>
#include <spot/twa/bddprint.hh>
#include <spot/twaalgos/backprop.hh>
#include <spot/twaalgos/ltlf2dfa.hh>
#include <spot/twaalgos/complete.hh>
#include <spot/twaalgos/hoa.hh>
#include <spot/twaalgos/isdet.hh>
#include <spot/twaalgos/powerset.hh>

#include "ltlf_ek/bounded_trace_check.hpp"
#include "ltlf_ek/cli.hpp"
#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"
#include "ltlf_ek/detail/util.hpp"
#include "ltlf_ek/dfa_product.hpp"
#include "ltlf_ek/ltlf_to_dfa.hpp"
#include "ltlf_ek/ltlf_to_nfa.hpp"
#include "ltlf_ek/mtdfa_product.hpp"
#include "ltlf_ek/nfa_product.hpp"
#include "ltlf_ek/nfa_to_dfa.hpp"
#include "ltlf_ek/otf_mtdfa_agg_product.hpp"
#include "ltlf_ek/otf_mtdfa_product.hpp"
#include "ltlf_ek/output_labeled_transducer.hpp"
#include "ltlf_ek/product.hpp"
#include "ltlf_ek/transducer_io.hpp"
#include "ltlf_ek/turn_order.hpp"
#include "ltlf_ek/variables.hpp"
#include "ltlf_ek/verify_controller.hpp"
#include "ltlf_ek/window_source.hpp"

#ifndef LTLF_EK_SYNTH_BINARY
#error "LTLF_EK_SYNTH_BINARY must be defined by CMake (see CMakeLists.txt)"
#endif

namespace {

using ltlf_ek::build_product;
using ltlf_ek::build_product_symbolic;
using ltlf_ek::collect_aps;
using ltlf_ek::Controller;
using ltlf_ek::DfaProduct;
using ltlf_ek::LetterAlphabet;
using ltlf_ek::ltlf_to_dfa;
using ltlf_ek::ltlf_to_nfa;
using ltlf_ek::detail::past_ltlf_to_dfa;
using ltlf_ek::MtdfaProduct;
using ltlf_ek::NfaProduct;
using ltlf_ek::nfa_to_dfa;
using ltlf_ek::OtfMtdfaProduct;
using ltlf_ek::OutputLabeledTransducer;
using ltlf_ek::parse_transducer;
using ltlf_ek::ProductGuards;
using ltlf_ek::ProductState;
using ltlf_ek::register_turn_order_aps;
using ltlf_ek::Role;
using ltlf_ek::SigmaSlices;
using ltlf_ek::sigma_slices;
using ltlf_ek::to_guard_map;
using ltlf_ek::Transducer;
using ltlf_ek::trivial_transducer;
using ltlf_ek::VariablePartition;
using ltlf_ek::WindowKindName;
using ltlf_ek::WindowSource;
using ltlf_ek::draw_window_source;
using ltlf_ek::draw_output_window_source;
using ltlf_ek::free_input_name;
using ltlf_ek::window_psi_in;
using ltlf_ek::window_psi_out;
using ltlf_ek::window_tout_file;
using ltlf_ek::window_tin_file;
using ltlf_ek::verify_controller;

// ---------------------------------------------------------------------------
// Subprocess harness (mirrors tests/ltlf_ek_synth_test.cpp's RunCli /
// ShellQuote / ScopedTempFile; duplicated rather than shared across
// translation units, matching this project's existing one-file-per-suite
// style). Generalised to run *either* binary, since this suite drives two.
// ---------------------------------------------------------------------------

struct CliResult {
  int exit_code = -1;
  std::string stdout_text;
  std::string stderr_text;
};

std::string ShellQuote(const std::string& s) {
  std::string out = "'";
  for (char c : s) {
    if (c == '\'')
      out += "'\\''";
    else
      out += c;
  }
  out += "'";
  return out;
}

// A self-deleting temp file, used both to capture a subprocess's stdout/
// stderr and to hold fixture input (part-files, transducer files).
class ScopedTempFile {
 public:
  explicit ScopedTempFile(const std::string& contents = "") {
    path_ = ltlf_ek::detail::temp_template("ltlfsynt_oracle_test");
    const int fd = mkstemp(path_.data());
    EXPECT_GE(fd, 0) << "mkstemp failed for " << path_;
    if (fd >= 0) {
      if (!contents.empty()) {
        const ssize_t n = write(fd, contents.data(), contents.size());
        EXPECT_EQ(static_cast<std::size_t>(n), contents.size());
      }
      close(fd);
    }
  }
  ~ScopedTempFile() { std::remove(path_.c_str()); }
  const std::string& path() const { return path_; }

 private:
  std::string path_;
};

// Runs `binary` with `args` via a POSIX shell (so each stream can be
// redirected to its own temp file), returning its exit code, stdout, stderr.
// Optional-timeout extension (docs/prd/generated-corpus-oracle.md "Subprocess
// timeout"): when `timeout_secs` is set, the command is prefixed with
// coreutils `timeout <N>s ` and a wall-clock kill maps to `*timed_out` (exit
// 124 from `timeout`, or a signalled child) -- otherwise `*timed_out` (if
// non-null) is left false.  Both are defaulted (nullopt / nullptr), so every
// existing call site is untouched by this extension.
CliResult RunSubprocess(const std::string& binary,
                        const std::vector<std::string>& args,
                        std::optional<unsigned> timeout_secs = std::nullopt,
                        bool* timed_out = nullptr) {
  if (timed_out) *timed_out = false;
  ScopedTempFile out_capture, err_capture;
  std::ostringstream cmd;
  if (timeout_secs) cmd << "timeout " << *timeout_secs << "s ";
  cmd << ShellQuote(binary);
  for (const auto& a : args) cmd << " " << ShellQuote(a);
  cmd << " >" << ShellQuote(out_capture.path()) << " 2>"
      << ShellQuote(err_capture.path());
  const int rc = std::system(cmd.str().c_str());

  CliResult result;
  result.exit_code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
  if (timeout_secs && timed_out &&
      ((WIFEXITED(rc) && WEXITSTATUS(rc) == 124) || WIFSIGNALED(rc)))
    *timed_out = true;
  std::ifstream out_in(out_capture.path());
  std::ostringstream out_ss;
  out_ss << out_in.rdbuf();
  result.stdout_text = out_ss.str();
  std::ifstream err_in(err_capture.path());
  std::ostringstream err_ss;
  err_ss << err_in.rdbuf();
  result.stderr_text = err_ss.str();
  return result;
}

CliResult RunEkSynth(const std::vector<std::string>& args,
                     std::optional<unsigned> timeout_secs = std::nullopt,
                     bool* timed_out = nullptr) {
  return RunSubprocess(LTLF_EK_SYNTH_BINARY, args, timeout_secs, timed_out);
}

// ---------------------------------------------------------------------------
// `ltlfsynt` binary resolution (PRD "Interfaces & types"): the LTLFSYNT_BIN
// runtime env override takes precedence over the CMake-configured
// LTLFSYNT_BINARY compile define.
// ---------------------------------------------------------------------------

std::string ResolveLtlfsyntBinary() {
  if (const char* env = std::getenv("LTLFSYNT_BIN"); env && *env) return env;
#ifdef LTLFSYNT_BINARY
  return LTLFSYNT_BINARY;
#else
  return "";
#endif
}

bool IsRunnable(const std::string& binary) {
  if (binary.empty()) return false;
  std::ostringstream cmd;
  cmd << ShellQuote(binary) << " --version >/dev/null 2>&1";
  const int rc = std::system(cmd.str().c_str());
  return WIFEXITED(rc) && WEXITSTATUS(rc) == 0;
}

// ---------------------------------------------------------------------------
// Verdict parsing (PRD "Behaviour" #3 / "Edge cases" "Verdict-vs-error
// ambiguity"): parse the printed word, never the exit code alone.
// ltlf-ek-synth's {realizable, unrealizable} exit-code pair is {0, 20};
// ltlfsynt's is {0, 1} -- deliberately different, and neither tool's *other*
// exit codes (usage/parse errors) may be silently read as a verdict.  An
// unexpected exit code or a missing verdict word fails loudly with the
// captured stderr.
// ---------------------------------------------------------------------------

enum class Verdict { kRealizable, kUnrealizable };

Verdict ParseEkSynthVerdict(const CliResult& r) {
  if (r.exit_code == 0 && r.stdout_text == "REALIZABLE\n")
    return Verdict::kRealizable;
  if (r.exit_code == 20 && r.stdout_text == "UNREALIZABLE\n")
    return Verdict::kUnrealizable;
  ADD_FAILURE() << "ltlf-ek-synth: no verdict word on stdout, or exit code "
                << "outside {0, 20} (exit " << r.exit_code << "); stdout=["
                << r.stdout_text << "] stderr=[" << r.stderr_text << "]";
  return Verdict::kUnrealizable;
}

Verdict ParseLtlfsyntVerdict(const CliResult& r) {
  if (r.exit_code == 0 && r.stdout_text == "REALIZABLE\n")
    return Verdict::kRealizable;
  if (r.exit_code == 1 && r.stdout_text == "UNREALIZABLE\n")
    return Verdict::kUnrealizable;
  ADD_FAILURE() << "ltlfsynt: no verdict word on stdout, or exit code "
                << "outside {0, 1} (exit " << r.exit_code << "); stdout=["
                << r.stdout_text << "] stderr=[" << r.stderr_text << "]";
  return Verdict::kUnrealizable;
}

bool IsRealizable(Verdict v) { return v == Verdict::kRealizable; }

// ---------------------------------------------------------------------------
// Fixture: skips the whole suite when ltlfsynt is not runnable (PRD
// "Interfaces & types" / "Edge cases": never a hard failure).
// ---------------------------------------------------------------------------

class LtlfsyntOracleTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ltlfsynt_binary_ = ResolveLtlfsyntBinary();
    if (!IsRunnable(ltlfsynt_binary_))
      GTEST_SKIP() << "ltlfsynt not found/runnable (checked the LTLFSYNT_BIN "
                      "env override and CMake find_program(ltlfsynt)); "
                      "skipping the external oracle";
  }

  CliResult RunLtlfsynt(const std::vector<std::string>& args,
                        std::optional<unsigned> timeout_secs = std::nullopt,
                        bool* timed_out = nullptr) {
    return RunSubprocess(ltlfsynt_binary_, args, timeout_secs, timed_out);
  }

  // RunLtlfsynt as a callable, for helpers that live outside the fixture.
  std::function<CliResult(const std::vector<std::string>&, unsigned, bool*)>
  ltlfsynt_runner() {
    return [this](const std::vector<std::string>& args, unsigned timeout_secs,
                  bool* timed_out) {
      return RunLtlfsynt(args, timeout_secs, timed_out);
    };
  }

 private:
  std::string ltlfsynt_binary_;
};

// ---------------------------------------------------------------------------
// The Tin fixture files (PRD "Test oracles"): three single-state files
// sharing one delta (self-loop on [t]) and one lambda formula each, plus one
// 2-state delay file. Partition shared by Tables A-D:
// input_free=a, input_known=k, output_free=o.
// ---------------------------------------------------------------------------

constexpr char kPartFileAKO[] =
    "input_free:   a\n"
    "input_known:  k\n"
    "output_free:  o\n"
    "output_known:\n";

// Tin: const-true (state 0: k). psi_in = G(k).
constexpr char kTinConstTrue[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 2 \"a\" \"k\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: k\n";

// Tin: const-false (state 0: !k). psi_in = G(!k).
constexpr char kTinConstFalse[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 2 \"a\" \"k\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: !k\n";

// Tin: copy, k = a (state 0: a <-> k). psi_in = G(k <-> a).
constexpr char kTinCopy[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 2 \"a\" \"k\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: a <-> k\n";

// Tin: one-step delay, k_t = a_{t-1}, k_0 = false; 2-state.
// psi_in (docs/prd/oracle-faithfulness-guard.md "Behaviour" #1) is
// kPsiInDelayCorrected below: pure-safety, k_t=a_{t-1}/k_0=bot, weak X in the
// guarded form (a total strategy imposes safety only, must not force
// continuation).  The former string, (!k) & G(X(k <-> a)), actually encoded
// copy-from-step-1 (k_t<->a_t for t>=1) -- a different language -- which is
// why it is kept below ONLY as the known-bad pairing for the faithfulness
// guard meta-oracle, never as a corpus psi_in.
constexpr char kTinDelay[] =
    "HOA: v1\n"
    "States: 2\n"
    "Start: 0\n"
    "AP: 2 \"a\" \"k\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [!0] 0\n"
    "  [0]  1\n"
    "State: 1\n"
    "  [!0] 0\n"
    "  [0]  1\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: !k\n"
    "state 1: k\n";

// Corrected delay psi_in (docs/prd/oracle-faithfulness-guard.md "Behaviour"
// #1): pure safety, k_t=a_{t-1}, k_0=bot.  Weak X in the guarded form (not
// X[!]) so a total strategy imposes safety only and adds no forced-
// continuation obligation; unlike the naive (!k) & G(a <-> X k), it does not
// spuriously force `a` true at the last step (weak `X k` at the final
// position returns true, collapsing `a <-> X k` to `a`).
constexpr char kPsiInDelayCorrected[] =
    "(!k) & G(a -> X k) & G(!a -> X !k)";

// ---------------------------------------------------------------------------
// Tables A-D: known-input Tin corpus (PRD "Test oracles").
// ---------------------------------------------------------------------------

struct KnownInputRow {
  std::string name;  // gtest-safe identifier suffix
  const char* tin_file;
  std::string psi_in;
  std::string phi;
  bool realizable;
  bool verdict_flip;  // if true: the bare-phi verdict must differ (a flip)
};

// Without this, GoogleTest's `--gtest_list_tests` (which CMake's
// gtest_discover_tests folds into the CTest test name) falls back to a raw
// memory dump of the struct; print the readable row name instead.
void PrintTo(const KnownInputRow& row, std::ostream* os) { *os << row.name; }

std::vector<KnownInputRow> BuildKnownInputCorpus() {
  return {
      // --- Table A: Tin const-true, psi_in = G(k) ---
      {"A_k", kTinConstTrue, "G(k)", "k", true, true},
      {"A_XBang_k", kTinConstTrue, "G(k)", "X[!] k", true, true},
      {"A_XBang_XBang_k", kTinConstTrue, "G(k)", "X[!](X[!] k)", true, true},
      {"A_G_k", kTinConstTrue, "G(k)", "G(k)", true, true},
      {"A_F_k", kTinConstTrue, "G(k)", "F(k)", true, true},
      {"A_XBang_k_and_o", kTinConstTrue, "G(k)", "X[!](k & o)", true, true},
      {"A_XBang_k_implies_o", kTinConstTrue, "G(k)", "X[!](k -> o)", true,
       false},
      {"A_G_k_implies_o", kTinConstTrue, "G(k)", "G(k -> o)", true, false},

      // --- Table B: Tin const-false, psi_in = G(!k) ---
      {"B_not_k", kTinConstFalse, "G(!k)", "!k", true, true},
      {"B_G_not_k", kTinConstFalse, "G(!k)", "G(!k)", true, true},
      {"B_XBang_not_k", kTinConstFalse, "G(!k)", "X[!] !k", true, true},
      {"B_F_not_k", kTinConstFalse, "G(!k)", "F(!k)", true, true},
      {"B_XBang_k", kTinConstFalse, "G(!k)", "X[!] k", false, false},
      {"B_G_k", kTinConstFalse, "G(!k)", "G(k)", false, false},

      // --- Table C: Tin copy (k = a), psi_in = G(k <-> a) ---
      {"C_XBang_k_iff_a", kTinCopy, "G(k <-> a)", "X[!](k <-> a)", true,
       true},
      {"C_G_a_implies_k", kTinCopy, "G(k <-> a)", "G(a -> k)", true, true},
      {"C_G_k_implies_a", kTinCopy, "G(k <-> a)", "G(k -> a)", true, true},
      {"C_G_o_iff_k", kTinCopy, "G(k <-> a)", "G(o <-> k)", true, false},
      {"C_XBang_a_and_k", kTinCopy, "G(k <-> a)", "X[!](a & k)", false,
       false},
      {"C_F_k_and_not_a", kTinCopy, "G(k <-> a)", "F(k & !a)", false, false},

      // --- Table D: Tin one-step delay, psi_in = kPsiInDelayCorrected ---
      {"D_XBang_k", kTinDelay, kPsiInDelayCorrected, "X[!] k", false, false},
      {"D_G_a_implies_XBang_k", kTinDelay, kPsiInDelayCorrected,
       "G(a -> X[!] k)", false, false},
      {"D_F_k", kTinDelay, kPsiInDelayCorrected, "F(k)", false, false},
      {"D_XBang_XBang_k", kTinDelay, kPsiInDelayCorrected, "X[!](X[!] k)",
       false, false},
      {"D_k", kTinDelay, kPsiInDelayCorrected, "k", false, false},
      {"D_G_o_iff_k", kTinDelay, kPsiInDelayCorrected, "G(o <-> k)", true,
       false},
  };
}

class KnownInputOracleTest
    : public LtlfsyntOracleTest,
      public ::testing::WithParamInterface<KnownInputRow> {};

TEST_P(KnownInputOracleTest, MatchesLtlfsyntUnderAssumptionReduction) {
  const KnownInputRow& row = GetParam();
  const ScopedTempFile part_file(kPartFileAKO);
  const ScopedTempFile transducer_file(row.tin_file);

  const CliResult ek =
      RunEkSynth({"--dfa-product", "--formula=" + row.phi, "--part-file",
                  part_file.path(), "--known-input-transducer",
                  transducer_file.path(), "--realizable"});
  const Verdict ek_verdict = ParseEkSynthVerdict(ek);
  EXPECT_EQ(IsRealizable(ek_verdict), row.realizable)
      << "ltlf-ek-synth verdict for phi=" << row.phi
      << " does not match the PRD corpus (docs/prd/ltlfsynt-oracle.md)";

  const std::string reduced = "(" + row.psi_in + ") -> (" + row.phi + ")";
  const CliResult synt =
      RunLtlfsynt({"--ins=a,k", "--outs=o", "--semantics=Mealy",
                   "--realizability", "-f", reduced});
  const Verdict synt_verdict = ParseLtlfsyntVerdict(synt);

  // The oracle itself: ltlf-ek-synth (known-input problem) and ltlfsynt
  // (psi_in -> phi reduction) must agree on realizability.
  EXPECT_EQ(IsRealizable(ek_verdict), IsRealizable(synt_verdict))
      << "phi=" << row.phi << ", psi_in=" << row.psi_in;

  if (row.verdict_flip) {
    // Verdict-flip guard (see PRD "Behaviour" #4): the bare-phi verdict (drop
    // psi_in, keep k on --ins) must be the *opposite* of the reduction's
    // verdict, proving psi_in actually changed the outcome.
    const CliResult bare =
        RunLtlfsynt({"--ins=a,k", "--outs=o", "--semantics=Mealy",
                     "--realizability", "-f", row.phi});
    const Verdict bare_verdict = ParseLtlfsyntVerdict(bare);
    EXPECT_NE(IsRealizable(bare_verdict), IsRealizable(synt_verdict))
        << "verdict-flip guard failed: psi_in did not change the verdict "
           "for phi="
        << row.phi;
  }
}

INSTANTIATE_TEST_SUITE_P(
    KnownInputCorpus, KnownInputOracleTest,
    ::testing::ValuesIn(BuildKnownInputCorpus()),
    [](const ::testing::TestParamInfo<KnownInputRow>& info) {
      return info.param.name;
    });

// ---------------------------------------------------------------------------
// Table E: empty knowledge (V = empty), no transducer -- the Mealy-only
// payoff rows (`o <-> i`, `G(o <-> i)`) the Moore baseline
// (EmptyKnowledgeMatchesMonolithicBaseline, tests/dfa_product_test.cpp:160)
// cannot cover.  Also covers the empty-trace convention alignment ("0"; PRD
// "Open theory questions").
// ---------------------------------------------------------------------------

struct EmptyKnowledgeRow {
  std::string name;
  std::string phi;
  bool realizable;
};

void PrintTo(const EmptyKnowledgeRow& row, std::ostream* os) {
  *os << row.name;
}

std::vector<EmptyKnowledgeRow> BuildEmptyKnowledgeCorpus() {
  return {
      {"o", "o", true},
      {"zero", "0", false},
      {"one", "1", true},
      {"i", "i", false},
      {"G_i_implies_o", "G(i -> o)", true},
      {"XBang_i", "X[!] i", false},
      {"XBang_o", "X[!] o", true},
      {"F_o", "F o", true},
      {"G_i", "G i", false},
      {"o_U_i", "o U i", false},
      {"i_U_o", "i U o", true},
      {"G_o_or_i", "G(o) | i", true},
      {"o_iff_i", "o <-> i", true},        // Mealy-only
      {"G_o_iff_i", "G(o <-> i)", true},   // Mealy-only
  };
}

class EmptyKnowledgeOracleTest
    : public LtlfsyntOracleTest,
      public ::testing::WithParamInterface<EmptyKnowledgeRow> {};

TEST_P(EmptyKnowledgeOracleTest, MatchesBareLtlfsyntUnderMealySemantics) {
  const EmptyKnowledgeRow& row = GetParam();
  const CliResult ek =
      RunEkSynth({"--dfa-product", "--formula=" + row.phi, "--inputs", "i",
                  "--outputs", "o", "--realizable"});
  const Verdict ek_verdict = ParseEkSynthVerdict(ek);
  EXPECT_EQ(IsRealizable(ek_verdict), row.realizable)
      << "ltlf-ek-synth verdict for phi=" << row.phi
      << " does not match the PRD corpus";

  const CliResult synt = RunLtlfsynt({"--ins=i", "--outs=o",
                                       "--semantics=Mealy", "--realizability",
                                       "-f", row.phi});
  const Verdict synt_verdict = ParseLtlfsyntVerdict(synt);
  EXPECT_EQ(IsRealizable(ek_verdict), IsRealizable(synt_verdict))
      << "empty-knowledge Mealy disagreement for phi=" << row.phi;
}

INSTANTIATE_TEST_SUITE_P(
    EmptyKnowledgeCorpus, EmptyKnowledgeOracleTest,
    ::testing::ValuesIn(BuildEmptyKnowledgeCorpus()),
    [](const ::testing::TestParamInfo<EmptyKnowledgeRow>& info) {
      return info.param.name;
    });

// ---------------------------------------------------------------------------
// Edge case: empty Ofree (PRD "Edge cases" "Empty Ofree") -- smoke-test that
// ltlfsynt accepts an empty/omitted --outs the same way ltlf-ek-synth accepts
// an empty --outputs (tests/ltlf_ek_synth_test.cpp
// EmptyOutputsShorthand{TriviallyTruePhiIsRealizable,
// FreeInputGoalIsUnrealizable}). No fixture table above exercises this
// partition shape, so it is not folded into the parameterised corpus.
// ---------------------------------------------------------------------------

TEST_F(LtlfsyntOracleTest, EmptyOutputsAcceptedByBothToolsTriviallyTrue) {
  const CliResult ek = RunEkSynth(
      {"--dfa-product", "--formula=1", "--inputs", "i", "--realizable"});
  EXPECT_TRUE(IsRealizable(ParseEkSynthVerdict(ek)));
  const CliResult synt = RunLtlfsynt(
      {"--ins=i", "--semantics=Mealy", "--realizability", "-f", "1"});
  EXPECT_TRUE(IsRealizable(ParseLtlfsyntVerdict(synt)));
}

TEST_F(LtlfsyntOracleTest, EmptyOutputsAcceptedByBothToolsFreeInputGoal) {
  const CliResult ek = RunEkSynth(
      {"--dfa-product", "--formula=i", "--inputs", "i", "--realizable"});
  EXPECT_FALSE(IsRealizable(ParseEkSynthVerdict(ek)));
  const CliResult synt = RunLtlfsynt(
      {"--ins=i", "--semantics=Mealy", "--realizability", "-f", "i"});
  EXPECT_FALSE(IsRealizable(ParseLtlfsyntVerdict(synt)));
}

// ---------------------------------------------------------------------------
// AP naming (PRD "Edge cases" "AP naming"): a typo'd AP silently becomes a
// fresh free input to ltlfsynt and can flip the verdict. Assert every
// fixture's phi/psi_in stays inside its declared partition -- pure formula
// parsing, does not invoke either subprocess, so it always runs.
// ---------------------------------------------------------------------------

TEST(LtlfsyntOracleApNaming, KnownInputCorpusApsMatchPartFile) {
  const std::set<std::string> allowed = {"a", "k", "o"};
  for (const auto& row : BuildKnownInputCorpus()) {
    SCOPED_TRACE(row.name);
    for (const std::string& ap : collect_aps(spot::parse_formula(row.phi)))
      EXPECT_TRUE(allowed.count(ap)) << "phi AP outside partition: " << ap;
    for (const std::string& ap : collect_aps(spot::parse_formula(row.psi_in)))
      EXPECT_TRUE(allowed.count(ap)) << "psi_in AP outside partition: " << ap;
  }
}

TEST(LtlfsyntOracleApNaming, EmptyKnowledgeCorpusApsMatchPartition) {
  const std::set<std::string> allowed = {"i", "o"};
  for (const auto& row : BuildEmptyKnowledgeCorpus()) {
    SCOPED_TRACE(row.name);
    for (const std::string& ap : collect_aps(spot::parse_formula(row.phi)))
      EXPECT_TRUE(allowed.count(ap)) << "phi AP outside partition: " << ap;
  }
}

// ---------------------------------------------------------------------------
// Corrected-witness verdict flip (docs/prd/oracle-faithfulness-guard.md
// "Behaviour" #1, formerly the DISABLED_ "excluded class" divergence
// witness): with the corrected delay psi_in this pairing is a normal
// PASSING agreement (both REALIZABLE), and it is a verdict flip (bare phi is
// UNREALIZABLE).  What looked like a soundness boundary of the assumption
// reduction was a psi_in <-> transducer mis-encoding (copy-from-step-1
// instead of delay) -- not a genuine reduction divergence.
// ---------------------------------------------------------------------------

TEST_F(LtlfsyntOracleTest, DelayCorrectedPsiInAgreesAndFlipsTheBarePhiVerdict) {
  const std::string phi = "X[!](a -> X[!] k)";
  const ScopedTempFile part_file(kPartFileAKO);
  const ScopedTempFile transducer_file(kTinDelay);

  const CliResult ek =
      RunEkSynth({"--dfa-product", "--formula=" + phi, "--part-file",
                  part_file.path(), "--known-input-transducer",
                  transducer_file.path(), "--realizable"});
  EXPECT_EQ(ParseEkSynthVerdict(ek), Verdict::kRealizable);

  const std::string reduced =
      "(" + std::string(kPsiInDelayCorrected) + ") -> (" + phi + ")";
  const CliResult synt =
      RunLtlfsynt({"--ins=a,k", "--outs=o", "--semantics=Mealy",
                   "--realizability", "-f", reduced});
  EXPECT_EQ(ParseLtlfsyntVerdict(synt), Verdict::kRealizable);

  // Verdict-flip guard (see docs/prd/oracle-faithfulness-guard.md
  // "Behaviour" #1): the bare-phi verdict (drop psi_in) must be the
  // opposite, proving psi_in actually changed the outcome.
  const CliResult bare = RunLtlfsynt({"--ins=a,k", "--outs=o",
                                       "--semantics=Mealy", "--realizability",
                                       "-f", phi});
  EXPECT_EQ(ParseLtlfsyntVerdict(bare), Verdict::kUnrealizable);
}

// ---------------------------------------------------------------------------
// Tables F-J: known-output (Tout-only) corpus (docs/prd/
// ltlfsynt-oracle-known-output.md "Test oracles", Phase 1). Oknown goes on
// --outs beside Ofree (PRD "Behaviour" #1): the reduction is a conjunction
// phi & psi_out, never an implication -- putting x on --ins would model an
// adversarial Oknown, a different game. The verdict flip direction is
// INVERTED relative to Tables A-C (PRD "Behaviour" #2): psi_out only removes
// system choice, so a discriminating row is bare-R -> guarantee-U, never the
// Tin U -> R shape. Every row below was executed live against both binaries
// during the PRD grill (Spot 2.15.1); this is a mechanical translation, not
// fixture design -- a row that fails to reproduce is a signal to investigate,
// never to quietly adjust.
//
// Partition: input_free=a, input_known=(empty), output_free=o,
// output_known=x.
// ---------------------------------------------------------------------------

constexpr char kPartFileAOX[] =
    "input_free:   a\n"
    "input_known:\n"
    "output_free:  o\n"
    "output_known: x\n";

// The four single-state Tout files (PRD "Test oracles" Tables F-J): one
// state self-looping on [t], AP: 3 "a" "o" "x" (Sigma0=I∪Ofree={a,o},
// Sigma1=Oknown={x}).

// Tout: const-false (state 0: !x). psi_out = G(!x).
constexpr char kToutConstFalse[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 3 \"a\" \"o\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: !x\n";

// Tout: const-true (state 0: x). psi_out = G(x).
constexpr char kToutConstTrue[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 3 \"a\" \"o\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: x\n";

// Tout: copy from Ofree, x = o (state 0: o <-> x). psi_out = G(x <-> o).
// The turn-order payoff fixture (PRD "Test oracles" Table G): the ONLY
// family that can detect Tout observing merely I instead of I∪Ofree -- a
// wrong Sigma0=I would put `o` outside Sigma0∪Sigma1 and parse_transducer's
// Validation 3 (AP scope, src/transducer_io.cpp:185-190) would reject the
// fixture outright rather than compute a wrong answer.
constexpr char kToutCopyFromOfree[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 3 \"a\" \"o\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: o <-> x\n";

// Tout: copy from I, x = a (state 0: a <-> x). psi_out = G(x <-> a).
constexpr char kToutCopyFromI[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 3 \"a\" \"o\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: a <-> x\n";

// Tout: one-step delay, x_t = a_{t-1}, x_0 = bot; 2-state (PRD "Test
// oracles" Table J), structurally identical to kTinDelay with x in place of
// k. psi_out (kPsiOutDelayCorrected below) is the corrected weak-X guarded-
// safety shape, NOT X[!] (see Table J-bad, the deliberate divergence
// witness below).
constexpr char kToutDelay[] =
    "HOA: v1\n"
    "States: 2\n"
    "Start: 0\n"
    "AP: 3 \"a\" \"o\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [!0] 0\n"
    "  [0]  1\n"
    "State: 1\n"
    "  [!0] 0\n"
    "  [0]  1\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: !x\n"
    "state 1: x\n";

// Corrected delay psi_out: pure safety, x_t=a_{t-1}, x_0=bot, weak X in the
// guarded form -- the Tout analogue of kPsiInDelayCorrected.
constexpr char kPsiOutDelayCorrected[] =
    "(!x) & G(a -> X x) & G(!a -> X !x)";

// Over-strong (X[!]) delay psi_out: the negative-control pairing for Table
// J-bad below. Deliberately NOT used in the agreeing corpus.
constexpr char kPsiOutDelayOverStrong[] =
    "(!x) & G(a -> X[!] x) & G(!a -> X[!] !x)";

// Product back-ends every known-knowledge row drives: the hand-written
// known-output and mixed tables and the co-generated differential. nfa and
// mtnfa need mona, so they are listed only under MONA_FOUND.
const std::vector<std::string> kKnownKnowledgeMethods = {
    "--dfa-product", "--mtdfa-product", "--otf-mtdfa-product",
#ifdef MONA_FOUND
    "--nfa-product", "--mtnfa-product",
#endif
};

struct KnownOutputRow {
  std::string name;  // gtest-safe identifier suffix
  const char* tout_file;
  std::string psi_out;
  std::string phi;
  bool realizable;
  bool verdict_flip;  // if true: the bare-phi verdict must differ (a flip)
};

void PrintTo(const KnownOutputRow& row, std::ostream* os) { *os << row.name; }

std::vector<KnownOutputRow> BuildKnownOutputCorpus() {
  return {
      // --- Table F: Tout const-false, psi_out = G(!x) ---
      {"F_F_x", kToutConstFalse, "G(!x)", "F(x)", false, true},
      {"F_x", kToutConstFalse, "G(!x)", "x", false, true},
      {"F_XBang_x", kToutConstFalse, "G(!x)", "X[!] x", false, true},
      {"F_G_not_x", kToutConstFalse, "G(!x)", "G(!x)", true, false},
      {"F_not_x", kToutConstFalse, "G(!x)", "!x", true, false},
      {"F_o", kToutConstFalse, "G(!x)", "o", true, false},
      {"F_G_o_iff_a", kToutConstFalse, "G(!x)", "G(o <-> a)", true, false},
      {"F_F_x_or_o", kToutConstFalse, "G(!x)", "F(x) | o", true, false},

      // --- Table G: Tout copy-from-Ofree (x=o), psi_out = G(x <-> o) ---
      {"G_x_iff_not_o", kToutCopyFromOfree, "G(x <-> o)", "G(x <-> !o)",
       false, true},
      {"G_x_and_not_o", kToutCopyFromOfree, "G(x <-> o)", "x & !o", false,
       true},
      {"G_XBang_x_and_not_o", kToutCopyFromOfree, "G(x <-> o)",
       "X[!](x & !o)", false, true},
      {"G_x_iff_o", kToutCopyFromOfree, "G(x <-> o)", "G(x <-> o)", true,
       false},
      {"G_F_x_and_o", kToutCopyFromOfree, "G(x <-> o)", "F(x & o)", true,
       false},
      {"G_G_a_implies_x", kToutCopyFromOfree, "G(x <-> o)", "G(a -> x)",
       true, false},
      {"G_x_iff_o_flat", kToutCopyFromOfree, "G(x <-> o)", "x <-> o", true,
       false},
      {"G_G_x_implies_o", kToutCopyFromOfree, "G(x <-> o)", "G(x -> o)",
       true, false},

      // --- Table H: Tout copy-from-I (x=a), psi_out = G(x <-> a) ---
      {"H_x_iff_not_a", kToutCopyFromI, "G(x <-> a)", "G(x <-> !a)", false,
       true},
      {"H_F_x", kToutCopyFromI, "G(x <-> a)", "F(x)", false, true},
      {"H_x_iff_a", kToutCopyFromI, "G(x <-> a)", "G(x <-> a)", true, false},
      {"H_G_a_implies_x", kToutCopyFromI, "G(x <-> a)", "G(a -> x)", true,
       false},
      {"H_G_x_iff_o", kToutCopyFromI, "G(x <-> a)", "G(x <-> o)", true,
       false},
      {"H_x_and_not_a", kToutCopyFromI, "G(x <-> a)", "x & !a", false,
       false},  // both U: a is free, x & !a is env-hard anyway

      // --- Table I: Tout const-true, psi_out = G(x) ---
      {"I_G_not_x", kToutConstTrue, "G(x)", "G(!x)", false, true},
      {"I_F_not_x", kToutConstTrue, "G(x)", "F(!x)", false, true},
      {"I_not_x", kToutConstTrue, "G(x)", "!x", false, true},
      {"I_G_x", kToutConstTrue, "G(x)", "G(x)", true, false},
      {"I_x", kToutConstTrue, "G(x)", "x", true, false},
      {"I_o", kToutConstTrue, "G(x)", "o", true, false},

      // --- Table J: Tout one-step delay, psi_out = kPsiOutDelayCorrected ---
      {"J_x", kToutDelay, kPsiOutDelayCorrected, "x", false, true},
      {"J_F_x", kToutDelay, kPsiOutDelayCorrected, "F(x)", false, true},
      {"J_XBang_x", kToutDelay, kPsiOutDelayCorrected, "X[!] x", false,
       true},
      {"J_G_not_x", kToutDelay, kPsiOutDelayCorrected, "G(!x)", true, false},
      {"J_G_x_iff_o", kToutDelay, kPsiOutDelayCorrected, "G(x <-> o)", true,
       false},
      {"J_G_x_implies_a", kToutDelay, kPsiOutDelayCorrected, "G(x -> a)",
       true, false},
      {"J_G_a_implies_XBang_x", kToutDelay, kPsiOutDelayCorrected,
       "G(a -> X[!] x)", false,
       false},  // both U: X[!] forces a continuation the delay cannot
                // promise at trace end
  };
}

class KnownOutputOracleTest
    : public LtlfsyntOracleTest,
      public ::testing::WithParamInterface<KnownOutputRow> {};

TEST_P(KnownOutputOracleTest, MatchesLtlfsyntUnderGuaranteeReduction) {
  const KnownOutputRow& row = GetParam();
  const ScopedTempFile part_file(kPartFileAOX);
  const ScopedTempFile transducer_file(row.tout_file);

  std::vector<std::pair<std::string, Verdict>> ek_verdicts;
  for (const std::string& method : kKnownKnowledgeMethods) {
    const CliResult ek =
        RunEkSynth({method, "--formula=" + row.phi, "--part-file",
                    part_file.path(), "--known-output-transducer",
                    transducer_file.path(), "--realizable"});
    const Verdict ek_verdict = ParseEkSynthVerdict(ek);
    EXPECT_EQ(IsRealizable(ek_verdict), row.realizable)
        << method << ": ltlf-ek-synth verdict for phi=" << row.phi
        << " does not match the PRD corpus "
           "(docs/prd/ltlfsynt-oracle-known-output.md)";
    ek_verdicts.emplace_back(method, ek_verdict);
  }

  const std::string reduced = "(" + row.phi + ") & (" + row.psi_out + ")";
  const CliResult synt =
      RunLtlfsynt({"--ins=a", "--outs=o,x", "--semantics=Mealy",
                   "--realizability", "-f", reduced});
  const Verdict synt_verdict = ParseLtlfsyntVerdict(synt);

  // The oracle itself: ltlf-ek-synth (known-output problem) and ltlfsynt
  // (phi & psi_out reduction) must agree on realizability.
  for (const auto& [method, ek_verdict] : ek_verdicts)
    EXPECT_EQ(IsRealizable(ek_verdict), IsRealizable(synt_verdict))
        << method << ": phi=" << row.phi << ", psi_out=" << row.psi_out;

  if (row.verdict_flip) {
    // Verdict-flip guard (see PRD "Behaviour" #3): drop psi_out, keep x on
    // --outs; the bare verdict must be the *opposite* of the reduction's,
    // proving psi_out actually changed the outcome. psi_out=top is the
    // extremal weakening, so no weaker-but-nonzero guarantee could
    // discriminate better.
    const CliResult bare =
        RunLtlfsynt({"--ins=a", "--outs=o,x", "--semantics=Mealy",
                     "--realizability", "-f", row.phi});
    const Verdict bare_verdict = ParseLtlfsyntVerdict(bare);
    EXPECT_NE(IsRealizable(bare_verdict), IsRealizable(synt_verdict))
        << "verdict-flip guard failed: psi_out did not change the verdict "
           "for phi="
        << row.phi;
  }
}

INSTANTIATE_TEST_SUITE_P(
    KnownOutputCorpus, KnownOutputOracleTest,
    ::testing::ValuesIn(BuildKnownOutputCorpus()),
    [](const ::testing::TestParamInfo<KnownOutputRow>& info) {
      return info.param.name;
    });

// ---------------------------------------------------------------------------
// Table J-bad: NEGATIVE CONTROL, the Phase-2 faithfulness-guard meta-oracle
// witness (PRD "Test oracles" Table J-bad / "Behaviour" #5). Same delay
// Tout file, paired with the OVER-STRONG (X[!]) psi_out
// (kPsiOutDelayOverStrong). Encoded as a DELIBERATE DIVERGENCE on 2 of 4
// rows -- never as a passing agreement, and never "fixed" by adjusting the
// expectation. This is the Tout analogue of
// FaithfulnessGuardMetaOracle.FiresOnOldCopyFromStepOnePsiInDelayPairing;
// Phase 2 asserts the generalized run_faithfulness_guard fires ("too
// STRONG") on this exact pairing.
// ---------------------------------------------------------------------------

struct KnownOutputDivergenceRow {
  std::string name;
  std::string phi;
  bool ek_realizable;
  bool reduction_realizable;
};

void PrintTo(const KnownOutputDivergenceRow& row, std::ostream* os) {
  *os << row.name;
}

std::vector<KnownOutputDivergenceRow> BuildKnownOutputDivergenceCorpus() {
  return {
      {"Jbad_G_not_x", "G(!x)", true, false},        // EK=R, reduction=U: DIVERGES
      {"Jbad_G_x_iff_o", "G(x <-> o)", true, false},  // EK=R, reduction=U: DIVERGES
      {"Jbad_x", "x", false, false},                  // both U: agrees
      {"Jbad_F_x", "F(x)", false, false},             // both U: agrees
  };
}

class KnownOutputDivergenceTest
    : public LtlfsyntOracleTest,
      public ::testing::WithParamInterface<KnownOutputDivergenceRow> {};

TEST_P(KnownOutputDivergenceTest, OverStrongPsiOutDivergesFromEkOnDelay) {
  const KnownOutputDivergenceRow& row = GetParam();
  const ScopedTempFile part_file(kPartFileAOX);
  const ScopedTempFile transducer_file(kToutDelay);

  const CliResult ek =
      RunEkSynth({"--dfa-product", "--formula=" + row.phi, "--part-file",
                  part_file.path(), "--known-output-transducer",
                  transducer_file.path(), "--realizable"});
  EXPECT_EQ(IsRealizable(ParseEkSynthVerdict(ek)), row.ek_realizable)
      << "ek-synth verdict for phi=" << row.phi
      << " does not match the PRD corpus (Table J-bad)";

  const std::string reduced =
      "(" + row.phi + ") & (" + std::string(kPsiOutDelayOverStrong) + ")";
  const CliResult synt =
      RunLtlfsynt({"--ins=a", "--outs=o,x", "--semantics=Mealy",
                   "--realizability", "-f", reduced});
  EXPECT_EQ(IsRealizable(ParseLtlfsyntVerdict(synt)), row.reduction_realizable)
      << "reduction verdict for phi=" << row.phi
      << " does not match the PRD corpus (Table J-bad)";
}

INSTANTIATE_TEST_SUITE_P(
    KnownOutputDivergenceCorpus, KnownOutputDivergenceTest,
    ::testing::ValuesIn(BuildKnownOutputDivergenceCorpus()),
    [](const ::testing::TestParamInfo<KnownOutputDivergenceRow>& info) {
      return info.param.name;
    });

TEST(LtlfsyntOracleApNaming, KnownOutputCorpusApsMatchPartFile) {
  const std::set<std::string> allowed = {"a", "o", "x"};
  for (const auto& row : BuildKnownOutputCorpus()) {
    SCOPED_TRACE(row.name);
    for (const std::string& ap : collect_aps(spot::parse_formula(row.phi)))
      EXPECT_TRUE(allowed.count(ap)) << "phi AP outside partition: " << ap;
    for (const std::string& ap :
         collect_aps(spot::parse_formula(row.psi_out)))
      EXPECT_TRUE(allowed.count(ap)) << "psi_out AP outside partition: "
                                      << ap;
  }
  for (const auto& row : BuildKnownOutputDivergenceCorpus()) {
    SCOPED_TRACE(row.name);
    for (const std::string& ap : collect_aps(spot::parse_formula(row.phi)))
      EXPECT_TRUE(allowed.count(ap)) << "phi AP outside partition: " << ap;
  }
  for (const std::string& ap :
       collect_aps(spot::parse_formula(kPsiOutDelayOverStrong)))
    EXPECT_TRUE(allowed.count(ap))
        << "kPsiOutDelayOverStrong AP outside partition: " << ap;
}

// ---------------------------------------------------------------------------
// Edge case: empty Ofree with non-empty Oknown (PRD "Edge cases"): Tout's
// Sigma0 collapses to I, and the system has no free moves at all while x is
// still forced. One smoke fixture, mirroring EmptyOutputsAcceptedByBothTools*
// above. Tout is const-true (x always forced true, AP: 2 "a" "x"); phi=!x
// contradicts the forced x directly, so the reduction (!x) & G(x) is UNSAT
// regardless of partition -- a fixture that is safe by construction, not
// just by having been hand-run once.
// ---------------------------------------------------------------------------

constexpr char kPartFileAX[] =
    "input_free:   a\n"
    "input_known:\n"
    "output_free:\n"
    "output_known: x\n";

constexpr char kToutConstTrueAX[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 2 \"a\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: x\n";

TEST_F(LtlfsyntOracleTest, EmptyOfreeWithNonEmptyOknownForcesXAndStaysUnrealizable) {
  const ScopedTempFile part_file(kPartFileAX);
  const ScopedTempFile transducer_file(kToutConstTrueAX);

  const CliResult ek = RunEkSynth(
      {"--dfa-product", "--formula=!x", "--part-file", part_file.path(),
       "--known-output-transducer", transducer_file.path(), "--realizable"});
  EXPECT_FALSE(IsRealizable(ParseEkSynthVerdict(ek)));

  const CliResult synt = RunLtlfsynt({"--ins=a", "--outs=x",
                                       "--semantics=Mealy", "--realizability",
                                       "-f", "(!x) & (G(x))"});
  EXPECT_FALSE(IsRealizable(ParseLtlfsyntVerdict(synt)));

  // Verdict flip: bare phi=!x alone (drop psi_out) is trivially realizable
  // (the system can just always output !x), proving G(x) carried the flip.
  const CliResult bare = RunLtlfsynt(
      {"--ins=a", "--outs=x", "--semantics=Mealy", "--realizability", "-f",
       "!x"});
  EXPECT_TRUE(IsRealizable(ParseLtlfsyntVerdict(bare)));
}

// ---------------------------------------------------------------------------
// Tables M1-M2: mixed (Tin AND Tout) corpus (PRD "Test oracles"). Tin is the
// copy fixture reused verbatim from Table C (kTinCopy, psi_in = G(k <-> a)).
// Partition: input_free=a, input_known=k, output_free=o, output_known=x.
// ltlfsynt --ins=a,k --outs=o,x -f "(psi_in) -> ((phi) & (psi_out))"; bare
// drops both conjuncts: -f "phi". Each table exhibits BOTH flip directions
// (PRD "Test oracles"): the assumption half turns U into R, the guarantee
// half turns R into U against the same phi/transducer partition -- the
// strongest available evidence that the COMPOSED reduction
// psi_in -> (phi & psi_out) is under test, not one half riding along
// inertly on the other.
// ---------------------------------------------------------------------------

constexpr char kPartFileAKOX[] =
    "input_free:   a\n"
    "input_known:  k\n"
    "output_free:  o\n"
    "output_known: x\n";

constexpr char kMixedPsiIn[] = "G(k <-> a)";

// Tout: copy from Ofree, x = o. AP: 4 "a" "k" "o" "x" (mixed partition).
constexpr char kToutCopyFromOfreeMixed[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 4 \"a\" \"k\" \"o\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: o <-> x\n";

// Tout: const-false. AP: 4 "a" "k" "o" "x" (mixed partition).
constexpr char kToutConstFalseMixed[] =
    "HOA: v1\n"
    "States: 1\n"
    "Start: 0\n"
    "AP: 4 \"a\" \"k\" \"o\" \"x\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n"
    "  [t] 0\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: !x\n";

struct MixedRow {
  std::string name;  // gtest-safe identifier suffix
  const char* tout_file;
  std::string psi_out;
  std::string phi;
  bool realizable;
  bool verdict_flip;  // if true: the bare-phi verdict must differ (a flip)
};

void PrintTo(const MixedRow& row, std::ostream* os) { *os << row.name; }

std::vector<MixedRow> BuildMixedCorpus() {
  return {
      // --- Table M1: Tin copy, Tout copy-from-Ofree, psi_out=G(x<->o) ---
      {"M1_G_k_iff_a", kToutCopyFromOfreeMixed, "G(x <-> o)", "G(k <-> a)",
       true, true},  // flip U->R (assumption half)
      {"M1_G_a_implies_k", kToutCopyFromOfreeMixed, "G(x <-> o)",
       "G(a -> k)", true, true},  // flip U->R (assumption half)
      {"M1_G_x_iff_not_o", kToutCopyFromOfreeMixed, "G(x <-> o)",
       "G(x <-> !o)", false, true},  // flip R->U (guarantee half)
      {"M1_x_and_not_o", kToutCopyFromOfreeMixed, "G(x <-> o)", "x & !o",
       false, true},  // flip R->U (guarantee half)
      {"M1_G_x_iff_o", kToutCopyFromOfreeMixed, "G(x <-> o)", "G(x <-> o)",
       true, false},
      {"M1_G_o_iff_k", kToutCopyFromOfreeMixed, "G(x <-> o)", "G(o <-> k)",
       true, false},
      {"M1_F_k_and_not_a", kToutCopyFromOfreeMixed, "G(x <-> o)",
       "F(k & !a)", false,
       false},  // both U: copy makes k & !a unsatisfiable

      // --- Table M2: Tin copy, Tout const-false, psi_out=G(!x) ---
      {"M2_G_a_implies_k", kToutConstFalseMixed, "G(!x)", "G(a -> k)", true,
       true},  // flip U->R (assumption half)
      {"M2_G_k_iff_a_and_G_not_x", kToutConstFalseMixed, "G(!x)",
       "G(k <-> a) & G(!x)", true, true},  // flip U->R (assumption half)
      {"M2_F_x", kToutConstFalseMixed, "G(!x)", "F(x)", false,
       true},  // flip R->U (guarantee half)
      {"M2_x", kToutConstFalseMixed, "G(!x)", "x", false,
       true},  // flip R->U (guarantee half)
      {"M2_G_not_x", kToutConstFalseMixed, "G(!x)", "G(!x)", true, false},
  };
}

class MixedOracleTest : public LtlfsyntOracleTest,
                        public ::testing::WithParamInterface<MixedRow> {};

TEST_P(MixedOracleTest, MatchesLtlfsyntUnderComposedReduction) {
  const MixedRow& row = GetParam();
  const ScopedTempFile part_file(kPartFileAKOX);
  const ScopedTempFile tin_file(kTinCopy);
  const ScopedTempFile tout_file(row.tout_file);

  std::vector<std::pair<std::string, Verdict>> ek_verdicts;
  for (const std::string& method : kKnownKnowledgeMethods) {
    const CliResult ek = RunEkSynth(
        {method, "--formula=" + row.phi, "--part-file", part_file.path(),
         "--known-input-transducer", tin_file.path(),
         "--known-output-transducer", tout_file.path(), "--realizable"});
    const Verdict ek_verdict = ParseEkSynthVerdict(ek);
    EXPECT_EQ(IsRealizable(ek_verdict), row.realizable)
        << method << ": ltlf-ek-synth verdict for phi=" << row.phi
        << " does not match the PRD corpus "
           "(docs/prd/ltlfsynt-oracle-known-output.md)";
    ek_verdicts.emplace_back(method, ek_verdict);
  }

  const std::string reduced = "(" + std::string(kMixedPsiIn) + ") -> ((" +
                               row.phi + ") & (" + row.psi_out + "))";
  const CliResult synt =
      RunLtlfsynt({"--ins=a,k", "--outs=o,x", "--semantics=Mealy",
                   "--realizability", "-f", reduced});
  const Verdict synt_verdict = ParseLtlfsyntVerdict(synt);

  // The oracle itself: ltlf-ek-synth (mixed known-input/known-output
  // problem) and ltlfsynt (the composed reduction) must agree.
  for (const auto& [method, ek_verdict] : ek_verdicts)
    EXPECT_EQ(IsRealizable(ek_verdict), IsRealizable(synt_verdict))
        << method << ": phi=" << row.phi << ", psi_out=" << row.psi_out;

  if (row.verdict_flip) {
    // Verdict-flip guard: bare phi alone (drop BOTH psi_in and psi_out)
    // must give the opposite verdict, proving the composed guarantee
    // actually changed the outcome -- regardless of which half (assumption
    // or guarantee) is doing the work for this particular row.
    const CliResult bare =
        RunLtlfsynt({"--ins=a,k", "--outs=o,x", "--semantics=Mealy",
                     "--realizability", "-f", row.phi});
    const Verdict bare_verdict = ParseLtlfsyntVerdict(bare);
    EXPECT_NE(IsRealizable(bare_verdict), IsRealizable(synt_verdict))
        << "verdict-flip guard failed: the composed reduction did not "
           "change the verdict for phi="
        << row.phi;
  }
}

INSTANTIATE_TEST_SUITE_P(
    MixedCorpus, MixedOracleTest, ::testing::ValuesIn(BuildMixedCorpus()),
    [](const ::testing::TestParamInfo<MixedRow>& info) {
      return info.param.name;
    });

TEST(LtlfsyntOracleApNaming, MixedCorpusApsMatchPartFile) {
  const std::set<std::string> allowed = {"a", "k", "o", "x"};
  for (const std::string& ap : collect_aps(spot::parse_formula(kMixedPsiIn)))
    EXPECT_TRUE(allowed.count(ap)) << "kMixedPsiIn AP outside partition: "
                                    << ap;
  for (const auto& row : BuildMixedCorpus()) {
    SCOPED_TRACE(row.name);
    for (const std::string& ap : collect_aps(spot::parse_formula(row.phi)))
      EXPECT_TRUE(allowed.count(ap)) << "phi AP outside partition: " << ap;
    for (const std::string& ap :
         collect_aps(spot::parse_formula(row.psi_out)))
      EXPECT_TRUE(allowed.count(ap)) << "psi_out AP outside partition: "
                                      << ap;
  }
}

// ---------------------------------------------------------------------------
// Faithfulness guard (docs/prd/oracle-faithfulness-guard.md "Behaviour" #2;
// generalized over Role in docs/prd/ltlfsynt-oracle-known-output.md "Phase
// 2"): a mechanical, author-blind-spot-independent cross-check that a
// fixture's psi (psi_in for Role::t_in, psi_out for Role::t_out) and its
// transducer FILE denote the same produced-trace language.  Drives the
// *same* two artifacts the author already wrote against each other --
// parse_transducer's run engine and ltlf_to_dfa's finite-LTLf membership --
// never a third, hand-labeled trace (which would inherit the author's own
// blind spot and pass vacuously).  Library-only: no subprocess, so it runs
// even where `ltlfsynt` is absent (PRD "Edge cases").
//
// Role-generic: the observed/produced slices (Sigma0/Sigma1) come from
// sigma_slices(partition, role) rather than being hard-coded to
// (Ifree, Iknown), so the same engine below also drives the Tout corpus
// (Sigma0 = I u Ofree, Sigma1 = Oknown) -- see the "too STRONG"/"too WEAK"
// mutation, which flips a single Sigma1 bit (Iknown under t_in, Oknown under
// t_out).
// ---------------------------------------------------------------------------

constexpr unsigned kGuardMaxSeqLen = 5;          // N (PRD "Behaviour" #2).
constexpr std::size_t kGuardEnumCap = 4096;      // exhaustive iff alphabet^len <= cap.
constexpr std::size_t kGuardSampleCount = 4096;  // K, else fixed-seed sampling.
constexpr unsigned kGuardSampleSeed = 20260705;   // fixed seed (deterministic).

// run_transducer (PRD "Interfaces"): drive delta/lambda from q0 over one
// Sigma0-sequence (Role-generic: Ifree for Role::t_in, I u Ofree for
// Role::t_out -- caller derives the vars via sigma_slices).  Each letter is
// `sigma0_slice & lambda(q, sigma0_slice)` -- well-defined because tau is
// deterministic and total in the committed Case-A regime (main.tex
// \cref{def:consistency}, glossary "Partial transducers -- resolved").  For
// Role::t_in no Ofree slice is materialised: none of the four Tin fixtures'
// transducer files or psi_in strings mention an Ofree AP, so there is
// nothing to fix to a canonical value for that corpus (PRD "Edge cases"
// "Ofree don't-cares"); for Role::t_out the sequence already ranges over
// I u Ofree directly, so no such gap exists.  A step whose delta/lambda is
// undefined (partial transducer, main.tex §114-115) yields no trace for that
// sequence -- signalled by nullopt, so the caller can skip it (PRD "Edge
// cases" "Partial transducer").
std::optional<std::vector<bdd>> run_transducer(
    const OutputLabeledTransducer& tau, const std::vector<bdd>& sigma0_seq) {
  std::vector<bdd> trace;
  trace.reserve(sigma0_seq.size());
  unsigned q = tau.initial_state();
  for (const bdd& sigma0 : sigma0_seq) {
    const std::optional<bdd> sigma1 = tau.lambda(q, sigma0);
    if (!sigma1) return std::nullopt;
    const bdd letter = sigma0 & *sigma1;
    const std::optional<unsigned> next = tau.delta(q, letter);
    if (!next) return std::nullopt;
    trace.push_back(letter);
    q = *next;
  }
  return trace;
}

// accepts_ltlf (PRD "Interfaces"): walk a concrete finite trace through
// ltlf_to_dfa(psi_in)'s automaton and test the finite-acceptance mark
// (accepting = F_D, see ltlf_to_dfa.hpp) at the reached state.  Same
// delta-navigation idiom as dfa_product.cpp's dfa_delta /
// OutputLabeledTransducer::delta: a letter satisfies guard e.cond exactly
// when (v & e.cond) != bddfalse.  ltlf_to_dfa completes the DFA
// (spot::complete_here), so delta is total here.
bool accepts_ltlf(const spot::twa_graph_ptr& a_psi,
                   const std::vector<bdd>& trace) {
  unsigned s = a_psi->get_init_state_number();
  for (const bdd& v : trace) {
    std::optional<unsigned> next;
    for (const auto& e : a_psi->out(s)) {
      if ((v & e.cond) != bddfalse) {
        next = e.dst;
        break;
      }
    }
    if (!next)
      throw std::runtime_error(
          "accepts_ltlf: ltlf_to_dfa's automaton is expected complete");
    s = *next;
  }
  return a_psi->state_is_accepting(s);
}

// Every full letter over `vars`: the exponential enumeration base, same
// idiom as dfa_product.cpp's all_letters.
std::vector<bdd> all_letters_over(const std::vector<int>& vars) {
  const std::size_t n = vars.size();
  std::vector<bdd> letters;
  letters.reserve(std::size_t{1} << n);
  for (std::size_t k = 0; k < (std::size_t{1} << n); ++k) {
    bdd v = bddtrue;
    for (std::size_t i = 0; i < n; ++i)
      v &= (k >> i & 1) ? bdd_ithvar(vars[i]) : bdd_nithvar(vars[i]);
    letters.push_back(v);
  }
  return letters;
}

// base^exp, saturating at kGuardEnumCap + 1 on overflow so a huge exponent
// always compares as "exceeds the cap" rather than wrapping around.
std::size_t pow_saturating(std::size_t base, unsigned exp) {
  std::size_t r = 1;
  for (unsigned i = 0; i < exp; ++i) {
    if (r > kGuardEnumCap / (base == 0 ? 1 : base)) return kGuardEnumCap + 1;
    r *= base;
    if (r > kGuardEnumCap) return kGuardEnumCap + 1;
  }
  return r;
}

// Every Sigma0-sequence of exactly `len` (PRD "Behaviour" #2): exhaustive iff
// alphabet^len <= kGuardEnumCap, else kGuardSampleCount fixed-seed random
// sequences.  `letters` ranges over Ifree (Role::t_in) or I u Ofree
// (Role::t_out); the enumeration/sampling split is identical either way.
std::vector<std::vector<bdd>> sigma0_sequences_of_length(
    const std::vector<bdd>& letters, unsigned len) {
  const std::size_t alphabet = letters.size();
  std::vector<std::vector<bdd>> sequences;
  if (alphabet == 0) {
    sequences.push_back(std::vector<bdd>(len, bddtrue));
    return sequences;
  }

  if (pow_saturating(alphabet, len) <= kGuardEnumCap) {
    const std::size_t total = pow_saturating(alphabet, len);
    for (std::size_t idx = 0; idx < total; ++idx) {
      std::vector<bdd> seq(len);
      std::size_t rem = idx;
      for (unsigned t = 0; t < len; ++t) {
        seq[t] = letters[rem % alphabet];
        rem /= alphabet;
      }
      sequences.push_back(std::move(seq));
    }
  } else {
    std::mt19937 rng(kGuardSampleSeed);
    std::uniform_int_distribution<std::size_t> pick(0, alphabet - 1);
    for (std::size_t i = 0; i < kGuardSampleCount; ++i) {
      std::vector<bdd> seq(len);
      for (unsigned t = 0; t < len; ++t) seq[t] = letters[pick(rng)];
      sequences.push_back(std::move(seq));
    }
  }
  return sequences;
}

// sigma0_sequences "up to N=5" (PRD "Behaviour" #2 pseudocode): every length
// from 1 through max_len, so the guard also exercises the shorter traces
// where a last-position weak-X trap can hide.  `sigma0_vars` is Ifree under
// Role::t_in and I u Ofree under Role::t_out (docs/prd/ltlfsynt-oracle-
// known-output.md "Interfaces & types"); for the corpus partition
// (I u Ofree = {a,o}) 4^5 = 1024 <= kGuardEnumCap, so Tout pairs still
// enumerate exhaustively here, same as Tin's 2^5=32.  Length 0 (the empty
// trace) is deliberately excluded: LTLf traces are non-empty (main.tex §85,
// models range over (2^{I∪O})^+ -- glossary/memory "ltlf-weak-x-and-
// termination-semantics"), so ltlf_to_dfa's initial state is non-accepting
// for EVERY psi (psi_in or psi_out), even a trivially-true one
// (tests/ltlf_to_dfa_test.cpp
// TriviallyTrueRejectsEmptyWordButAcceptsAfterOneStep) -- testing it here
// would spuriously trip assertion (a) on every fixture, not just a
// genuinely-drifted one.
std::vector<std::vector<bdd>> sigma0_sequences(
    const std::vector<int>& sigma0_vars, unsigned max_len) {
  const std::vector<bdd> letters = all_letters_over(sigma0_vars);
  std::vector<std::vector<bdd>> all;
  for (unsigned len = 1; len <= max_len; ++len) {
    std::vector<std::vector<bdd>> for_len =
        sigma0_sequences_of_length(letters, len);
    all.insert(all.end(), for_len.begin(), for_len.end());
  }
  return all;
}

// single_bit_sigma1_mutations (PRD "Interfaces" / "Mutation soundness"):
// every trace obtained by flipping exactly one Sigma1 bit (Iknown under
// Role::t_in, Oknown under Role::t_out) at exactly one position, holding
// everything else (the Sigma0 history and every other Sigma1 bit) fixed at
// tau's own committed value.  Relies on tau's determinism + totality: the
// required Sigma1 value at that position is a function of the fixed
// Sigma0-history alone, so the flip is genuinely out of psi's language
// whenever psi is neither too strong nor too weak.
std::vector<std::vector<bdd>> single_bit_sigma1_mutations(
    const std::vector<bdd>& trace, const std::vector<int>& sigma1_vars) {
  std::vector<std::vector<bdd>> mutations;
  for (std::size_t pos = 0; pos < trace.size(); ++pos) {
    for (int x : sigma1_vars) {
      std::vector<bdd> m = trace;
      const bool was_true = (trace[pos] & bdd_ithvar(x)) != bddfalse;
      const bdd rest = bdd_exist(trace[pos], bdd_ithvar(x));
      m[pos] = rest & (was_true ? bdd_nithvar(x) : bdd_ithvar(x));
      mutations.push_back(std::move(m));
    }
  }
  return mutations;
}

// run_faithfulness_guard result: `ok` is false the first time either
// assertion (a) psi-too-STRONG or (b) psi-too-WEAK trips; `detail`
// explains which.  A plain bool-returning helper (not gtest assertions
// itself) so the guard meta-oracle can assert it FAILS without turning the
// whole suite red (PRD "Behaviour" #3).
struct GuardResult {
  bool ok = true;
  std::string detail;
};

// run_faithfulness_guard (PRD "Interfaces", generalized over Role in
// docs/prd/ltlfsynt-oracle-known-output.md "Phase 2"): ties run_transducer,
// accepts_ltlf, sigma0_sequences and single_bit_sigma1_mutations together
// for one (transducer, psi, role) triple, on a FRESH, private bdd_dict
// (never the CLI harness's or another guard call's, so no cross-fixture
// variable-numbering leak can mask a mismatch).
//
// `role` is NOT defaulted: a defaulted Role is exactly how a Tout pair could
// silently get guarded under Tin slices and pass vacuously (PRD "Interfaces
// & types").  The observed/produced slices come from sigma_slices(partition,
// role) rather than being hard-coded to (Ifree, Iknown), so under
// Role::t_out the enumeration fixes all of I u Ofree per step (Tout's
// Sigma0 legitimately contains Ofree) and the "too weak" mutation flips a
// single Oknown bit instead of an Iknown bit.
GuardResult run_faithfulness_guard(const std::string& transducer_src,
                                   const std::string& psi,
                                   const VariablePartition& partition,
                                   Role role) {
  const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
  std::istringstream transducer_in(transducer_src);
  const OutputLabeledTransducer tau =
      parse_transducer(transducer_in, partition, role, dict);
  const spot::twa_graph_ptr a_psi =
      ltlf_to_dfa(spot::parse_formula(psi), dict);

  const SigmaSlices slices = sigma_slices(partition, role);
  std::vector<int> sigma0_vars, sigma1_vars;
  for (const std::string& n : slices.sigma0)
    sigma0_vars.push_back(a_psi->register_ap(n));
  for (const std::string& n : slices.sigma1)
    sigma1_vars.push_back(a_psi->register_ap(n));

  for (const std::vector<bdd>& seq :
       sigma0_sequences(sigma0_vars, kGuardMaxSeqLen)) {
    const std::optional<std::vector<bdd>> trace = run_transducer(tau, seq);
    if (!trace) continue;  // partial delta/lambda: skip (PRD "Edge cases").

    if (!accepts_ltlf(a_psi, *trace))
      return {false,
              "psi too STRONG: rejects a trace tau itself produced"};

    for (const std::vector<bdd>& mutated :
         single_bit_sigma1_mutations(*trace, sigma1_vars)) {
      if (accepts_ltlf(a_psi, mutated))
        return {false,
                "psi too WEAK: accepts a single-bit Sigma1 mutation of a "
                "trace tau produced"};
    }
  }
  return {true, ""};
}

// Shared partition for the guard's own fixtures (mirrors kPartFileAKO).
const VariablePartition kPartitionAKO{
    /*input_free=*/{"a"}, /*input_known=*/{"k"}, /*output_free=*/{"o"},
    /*output_known=*/{}};

struct FaithfulnessFixture {
  std::string name;
  std::string tin_file;
  std::string psi_in;
};

void PrintTo(const FaithfulnessFixture& f, std::ostream* os) {
  *os << f.name;
}

std::vector<FaithfulnessFixture> BuildFaithfulnessFixtures() {
  return {
      {"ConstTrue", kTinConstTrue, "G(k)"},
      {"ConstFalse", kTinConstFalse, "G(!k)"},
      {"Copy", kTinCopy, "G(k <-> a)"},
      {"DelayCorrected", kTinDelay, kPsiInDelayCorrected},
  };
}

// Guard over the whole Tin corpus (PRD "Test oracles"): all four fixtures
// pass -- only delay's string changed, this confirms the other three were
// already faithful.  Not gated on ltlfsynt (library-only): a plain
// TestWithParam, not LtlfsyntOracleTest.
class FaithfulnessGuardTest
    : public ::testing::TestWithParam<FaithfulnessFixture> {};

TEST_P(FaithfulnessGuardTest, TinFixtureIsFaithfulToItsPsiIn) {
  const FaithfulnessFixture& f = GetParam();
  const GuardResult result =
      run_faithfulness_guard(f.tin_file, f.psi_in, kPartitionAKO, Role::t_in);
  EXPECT_TRUE(result.ok) << result.detail;
}

INSTANTIATE_TEST_SUITE_P(
    TinCorpus, FaithfulnessGuardTest,
    ::testing::ValuesIn(BuildFaithfulnessFixtures()),
    [](const ::testing::TestParamInfo<FaithfulnessFixture>& info) {
      return info.param.name;
    });

// Guard meta-oracle (PRD "Behaviour" #3): a guard that never fires is
// worthless.  Run it on the known-bad pairing -- the delay transducer with
// the OLD, buggy "(!k) & G(X(k <-> a))" string (copy-from-step-1, not delay;
// see the comment above kTinDelay) -- and assert it FAILS.  An explicit
// "expected the guard trips" assertion, never a silently-skipped case.
TEST(FaithfulnessGuardMetaOracle, FiresOnOldCopyFromStepOnePsiInDelayPairing) {
  const GuardResult result = run_faithfulness_guard(
      kTinDelay, "(!k) & G(X(k <-> a))", kPartitionAKO, Role::t_in);
  EXPECT_FALSE(result.ok)
      << "faithfulness guard failed to fire on the known-bad delay / "
         "G(X(k<->a)) (copy-from-step-1) pairing -- the guard is a no-op";
  // Discriminating check, the Tin mirror of the Table J-bad assertion below
  // (PRD "Developer comments" Phase 2 deferred item 1): assert the guard
  // fires for the RIGHT reason, not merely that it fires.  The reason is
  // "too STRONG": copy-from-step-1 rejects traces kTinDelay itself produces
  // (any sequence with a_{t-1} != a_t).  It can never be "too WEAK" -- the
  // bad psi pins k exactly (k_0 = bot, k_t = a_t for t >= 1), so every
  // single-bit Iknown mutation of a produced trace is rejected.
  EXPECT_NE(result.detail.find("too STRONG"), std::string::npos)
      << result.detail;
}

// ---------------------------------------------------------------------------
// Faithfulness guard applied to the Tout corpus (docs/prd/ltlfsynt-oracle-
// known-output.md "Phase 2" / "Implementation phases" -- Phase 2's green
// checkpoint: "every Tout pair passes its guard").  The engine above is
// already Role-generic; this instantiates it against every DISTINCT
// (tout_file, psi_out) pair from the Phase-1 corpus (Tables F-J and the
// mixed M1-M2 pairs) -- one guard fixture per table, not per phi row, since
// several phi rows in one table share a single (tout_file, psi_out) pair and
// the guard doesn't look at phi at all.
//
// Enumeration check (PRD "Interfaces & types" "Bounds and determinism"): for
// the Tout-only partition (kPartitionAOX, I u Ofree = {a,o}) the guard's
// alphabet is 4, so 4^kGuardMaxSeqLen = 4^5 = 1024 <= kGuardEnumCap = 4096 --
// every length is exhaustive, no sampling.  The mixed partition
// (kPartitionAKOX) has a wider I u Ofree = {a,k,o}, alphabet 8; the
// enumerate-vs-sample split is decided per LENGTH
// (sigma0_sequences_of_length), so lengths 1-4 (8^4 = 4096 <= kGuardEnumCap)
// still enumerate exhaustively and only length 5 (8^5 = 32768 > 4096) falls
// back to the existing fixed-seed sampling path (kGuardSampleCount = 4096,
// kGuardSampleSeed = 20260705) -- exactly what pow_saturating already
// decides for a wider Tin partition; no special case was added for it.
// ---------------------------------------------------------------------------

const VariablePartition kPartitionAOX{
    /*input_free=*/{"a"}, /*input_known=*/{}, /*output_free=*/{"o"},
    /*output_known=*/{"x"}};

const VariablePartition kPartitionAKOX{
    /*input_free=*/{"a"}, /*input_known=*/{"k"}, /*output_free=*/{"o"},
    /*output_known=*/{"x"}};

// The empty-Ofree regime of EmptyOfreeWithNonEmptyOknownForcesXAndStays-
// Unrealizable (kPartFileAX, in VariablePartition form).  Sigma0 = I u Ofree
// degenerates to I = {a} here, which is exactly why it is worth guarding: it
// is the one shipped Tout fixture whose observed slice does NOT contain an
// Ofree variable, so it exercises the sigma_slices derivation at the empty
// -Ofree boundary the Tables F-J partitions never reach.
const VariablePartition kPartitionAX{
    /*input_free=*/{"a"}, /*input_known=*/{}, /*output_free=*/{},
    /*output_known=*/{"x"}};

struct KnownOutputFaithfulnessFixture {
  std::string name;
  const char* tout_file;
  std::string psi_out;
  VariablePartition partition;
};

void PrintTo(const KnownOutputFaithfulnessFixture& f, std::ostream* os) {
  *os << f.name;
}

std::vector<KnownOutputFaithfulnessFixture>
BuildKnownOutputFaithfulnessFixtures() {
  return {
      // --- Tables F-J (Tout-only regime, kPartitionAOX) ---
      {"F_ConstFalse", kToutConstFalse, "G(!x)", kPartitionAOX},
      {"G_CopyFromOfree", kToutCopyFromOfree, "G(x <-> o)", kPartitionAOX},
      {"H_CopyFromI", kToutCopyFromI, "G(x <-> a)", kPartitionAOX},
      {"I_ConstTrue", kToutConstTrue, "G(x)", kPartitionAOX},
      {"J_DelayCorrected", kToutDelay, kPsiOutDelayCorrected, kPartitionAOX},
      // --- Tables M1-M2 (mixed regime, kPartitionAKOX) ---
      {"M1_CopyFromOfreeMixed", kToutCopyFromOfreeMixed, "G(x <-> o)",
       kPartitionAKOX},
      {"M2_ConstFalseMixed", kToutConstFalseMixed, "G(!x)", kPartitionAKOX},
      // --- The empty-Ofree smoke fixture (PRD "Developer comments" Phase 2
      // deferred item 2).  Not a corpus row -- it belongs to the TEST_F
      // EmptyOfreeWithNonEmptyOknownForcesXAndStaysUnrealizable -- but its
      // (tout_file, psi_out) pair is guardable like any other, and it is the
      // only shipped pair whose Sigma0 contains no Ofree variable.
      {"EmptyOfree_ConstTrueAX", kToutConstTrueAX, "G(x)", kPartitionAX},
  };
}

// Guard over the whole Tout corpus (PRD "Test oracles" / "Definition of
// done"): every (tout_file, psi_out) pair from Tables F-J and M1-M2 passes.
// Not gated on ltlfsynt (library-only): a plain TestWithParam, not
// LtlfsyntOracleTest.
class KnownOutputFaithfulnessGuardTest
    : public ::testing::TestWithParam<KnownOutputFaithfulnessFixture> {};

TEST_P(KnownOutputFaithfulnessGuardTest, ToutFixtureIsFaithfulToItsPsiOut) {
  const KnownOutputFaithfulnessFixture& f = GetParam();
  const GuardResult result =
      run_faithfulness_guard(f.tout_file, f.psi_out, f.partition, Role::t_out);
  EXPECT_TRUE(result.ok) << result.detail;
}

INSTANTIATE_TEST_SUITE_P(
    ToutCorpus, KnownOutputFaithfulnessGuardTest,
    ::testing::ValuesIn(BuildKnownOutputFaithfulnessFixtures()),
    [](const ::testing::TestParamInfo<KnownOutputFaithfulnessFixture>& info) {
      return info.param.name;
    });

// Guard meta-oracle, the Tout analogue of
// FaithfulnessGuardMetaOracle.FiresOnOldCopyFromStepOnePsiInDelayPairing
// (PRD "Test oracles" Table J-bad / "Implementation phases" Phase 2): the
// SAME delay Tout file (kToutDelay) paired with the OVER-STRONG (X[!])
// kPsiOutDelayOverStrong must trip the guard and report "too STRONG" --
// proving the generalized guard is non-vacuous on the Tout side too, exactly
// the witness Table J-bad exists for.  Encoded against Table J-bad exactly
// as the PRD specifies (no additional satisfiable-but-wrong analogue witness
// -- that is an unapproved PRD change, see "Developer comments / PRD
// disagreements").
TEST(FaithfulnessGuardMetaOracle,
     FiresOnOverStrongPsiOutDelayPairingTableJBad) {
  const GuardResult result = run_faithfulness_guard(
      kToutDelay, kPsiOutDelayOverStrong, kPartitionAOX, Role::t_out);
  EXPECT_FALSE(result.ok)
      << "faithfulness guard failed to fire on the known-bad delay / "
         "over-strong X[!] psi_out (Table J-bad) pairing -- the guard is a "
         "no-op";
  // Discriminating check: the guard must fire for the RIGHT reason. It
  // trips because the over-strong psi_out rejects a trace kToutDelay itself
  // produced ("too STRONG"), not because it happens to accept some mutation
  // ("too WEAK") -- the latter would still make EXPECT_FALSE above pass, but
  // would not be evidence of the failure mode Table J-bad exists to catch.
  EXPECT_NE(result.detail.find("too STRONG"), std::string::npos)
      << result.detail;
}

// ---------------------------------------------------------------------------
// Generated corpus (docs/prd/generated-corpus-oracle.md): a fixed-seed
// formula / partition generator, graded by the suite's self-labeling
// oracles instead of a hand-authored expected value -- the oracle *is* the
// label.  Landed in phases (PRD "Implementation phases"); Phase 1 landed the
// corpus scaffold plus the ltlf_to_dfa structural free-rider (determinism +
// completeness); Phase 2 grew GeneratedCase to also carry the built random
// Tin and added the synthesize->verify_controller metamorphic round-trip.
// This is **Phase 3**: adds the ltlfsynt differential (gated, V=empty,
// width<=3 subset) plus the RunSubprocess optional-timeout plumbing it needs.
// All test-local, no production C++.
// ---------------------------------------------------------------------------

constexpr unsigned kCorpusSeed = 20260706;     // fixed seed (deterministic).
constexpr std::size_t kCorpusCaseCount = 256;  // corpus size (tunable).

// Wall-clock timeout for each differential subprocess (PRD "Subprocess
// timeout"): with the ≤3 differential width cap timeouts should be rare, but
// a slow ltlfsynt is a skip, never a test failure.
constexpr unsigned kCorpusSubprocessTimeoutSecs = 10;

// Tree-size cap before mandatory trivial simplifications (PRD "Formula
// generation"): kept small (<=~8-10 nodes) so ltlf_to_dfa / ltlfsynt stay
// tractable, while nesting depth >=3 is still reachable.
constexpr int kCorpusTreeSizeMin = 1;
constexpr int kCorpusTreeSizeMax = 10;

// X[!] injection probability (PRD "Formula generation"): the fraction of
// weak-X (op::X) nodes rewritten to strong-X (op::strong_X) after
// generation -- randltl only emits weak X by default, and X[!] is the
// operator that stresses the system-controlled-termination /
// weak-X-at-final-position region (memory
// "ltlf-weak-x-and-termination-semantics").
constexpr double kCorpusStrongXProbability = 0.30;

// Probability that a given input AP is marked Iknown when building a random
// partition (PRD "Partition generation": "a random subset of the inputs is
// marked Iknown, may be empty"); a plain per-element coin flip -- the PRD
// does not pin this exact probability, only that the subset may be empty.
constexpr double kCorpusIknownProbability = 0.5;
// Probability each generated output is externally governed (lands in Oknown).
constexpr double kCorpusOknownProbability = 0.5;

// |I| / |O| upper bounds for random_partition (docs/prd/generated-corpus-
// soak-mode.md "Configuration struct"), extracted from the formerly-inline
// input_count(1,5)/output_count(0,5) literals so CorpusConfig has a default
// to fall back to.
constexpr int kCorpusInputMax = 5;
constexpr int kCorpusOutputMax = 5;

// random_tin's state-count upper bound (soak-mode PRD "Configuration
// struct"), extracted from the formerly-inline state_count(1,3) literal.
constexpr int kCorpusTinStatesMax = 3;

// GeneratedCorpusDifferential's |I union O| cap (soak-mode PRD
// "Configuration struct"), extracted from the formerly-inline
// `if (width > 3) continue;`.
constexpr std::size_t kCorpusDiffWidthCap = 3;

// Escalation-ladder ceilings (soak-mode PRD "Escalation ladder", "Width
// ceilings guard against OOM, not just time"): random_tin enumerates
// 2^|Ifree| cubes and build_product materialises 2^|I union O| letters, so
// an unbounded width climb crashes on memory before the soak timer fires.
// kCorpusWidthCeiling bounds |I| (hence |Ifree|); kCorpusUnionCeiling bounds
// |I union O| (the joint clamp in random_partition, below);
// kCorpusDiffWidthSoakCap is the ladder's ceiling on diff_width_cap, distinct
// from kCorpusDiffWidthCap (the level-0/default cap).  Values (10/12/5) and
// their lowering from the PRD-pinned 12/16 are recorded in
// docs/prd/generated-corpus-soak-mode.md "Developer comments / PRD
// disagreements" (2026-07-12); they back-stop, and do not replace, the soak
// loop's per-case bad_alloc catch below.
constexpr int kCorpusWidthCeiling = 10;
constexpr std::size_t kCorpusUnionCeiling = 12;
constexpr std::size_t kCorpusDiffWidthSoakCap = 5;

// random_partition draws |O| from [0, kCorpusUnionCeiling - |I|]; keeping the
// |I| ceiling strictly below the union ceiling guarantees that upper bound
// stays >= 1, so std::uniform_int_distribution never sees a negative range
// (which would be UB).  A future edit raising kCorpusWidthCeiling must not
// cross kCorpusUnionCeiling.
static_assert(kCorpusWidthCeiling < static_cast<int>(kCorpusUnionCeiling),
              "width ceiling must stay < union ceiling so random_partition's "
              "|O| range is non-negative");

// CorpusConfig (docs/prd/generated-corpus-soak-mode.md "Configuration
// struct"): every generated-corpus tunable, defaulting to the constants
// above. Phase 1 only: the per-knob env-override / replay layer -- no soak
// switch, no ladder (that is Phase 2).
struct CorpusConfig {
  unsigned seed = kCorpusSeed;
  std::size_t case_count = kCorpusCaseCount;
  int tree_size_min = kCorpusTreeSizeMin;
  int tree_size_max = kCorpusTreeSizeMax;
  int input_max = kCorpusInputMax;
  int output_max = kCorpusOutputMax;
  int tin_states_max = kCorpusTinStatesMax;
  std::size_t diff_width_cap = kCorpusDiffWidthCap;
  unsigned subprocess_timeout_secs = kCorpusSubprocessTimeoutSecs;
};

// EnvInt (soak-mode PRD "Env readers"): reads env var `name` as an integer
// (std::stoll); returns std::nullopt when the var is unset (so the caller
// keeps its default), the parsed value when present and in
// [min_value, max_value], or throws std::runtime_error naming `name` on a
// non-integer, trailing garbage, or an out-of-range value (loud-on-malformed,
// never a silent fallback -- soak-mode PRD "Parse failure is loud, never
// silent").
std::optional<long long> EnvInt(const char* name, long long min_value,
                                long long max_value) {
  const char* raw = std::getenv(name);
  if (raw == nullptr) return std::nullopt;
  const std::string text(raw);
  std::size_t consumed = 0;
  long long parsed = 0;
  try {
    parsed = std::stoll(text, &consumed);
  } catch (const std::exception&) {
    throw std::runtime_error(std::string("malformed env var ") + name +
                             "=\"" + text + "\": not an integer");
  }
  if (consumed != text.size())
    throw std::runtime_error(std::string("malformed env var ") + name +
                             "=\"" + text + "\": not an integer");
  if (parsed < min_value || parsed > max_value)
    throw std::runtime_error(std::string("env var ") + name + "=\"" + text +
                             "\" out of range");
  return parsed;
}

// corpus_config_from_env (soak-mode PRD "Configuration struct"): reads the
// LTLF_EK_CORPUS_* env vars over the CorpusConfig defaults; each unset var
// keeps its default, each malformed/negative/zero (or, for tree_size_min >
// tree_size_max, inconsistent) value throws std::runtime_error naming the
// var -- never a silent fallback.
CorpusConfig corpus_config_from_env() {
  CorpusConfig cfg;
  constexpr long long kIntMax = std::numeric_limits<int>::max();

  if (auto v = EnvInt("LTLF_EK_CORPUS_SEED", 0,
                      std::numeric_limits<unsigned>::max()))
    cfg.seed = static_cast<unsigned>(*v);
  if (auto v = EnvInt("LTLF_EK_CORPUS_CASES", 1, kIntMax))
    cfg.case_count = static_cast<std::size_t>(*v);
  if (auto v = EnvInt("LTLF_EK_CORPUS_TREE_MIN", 1, kIntMax))
    cfg.tree_size_min = static_cast<int>(*v);
  if (auto v = EnvInt("LTLF_EK_CORPUS_TREE_MAX", 1, kIntMax))
    cfg.tree_size_max = static_cast<int>(*v);

  if (cfg.tree_size_min > cfg.tree_size_max)
    throw std::runtime_error(
        "LTLF_EK_CORPUS_TREE_MIN must be <= LTLF_EK_CORPUS_TREE_MAX");

  if (auto v = EnvInt("LTLF_EK_CORPUS_INPUT_MAX", 1, kIntMax))
    cfg.input_max = static_cast<int>(*v);
  if (auto v = EnvInt("LTLF_EK_CORPUS_OUTPUT_MAX", 1, kIntMax))
    cfg.output_max = static_cast<int>(*v);
  if (auto v = EnvInt("LTLF_EK_CORPUS_STATES_MAX", 1, kIntMax))
    cfg.tin_states_max = static_cast<int>(*v);
  if (auto v = EnvInt("LTLF_EK_CORPUS_DIFF_WIDTH", 1, kIntMax))
    cfg.diff_width_cap = static_cast<std::size_t>(*v);
  if (auto v = EnvInt("LTLF_EK_CORPUS_TIMEOUT", 1, kIntMax))
    cfg.subprocess_timeout_secs = static_cast<unsigned>(*v);

  return cfg;
}

// env_soak_secs (soak-mode PRD "Soak switch and budget"): LTLF_EK_SOAK is
// both the soak switch and the wall-clock budget in seconds; unset or `0`
// means soak off (a single fast BuildGeneratedCorpus pass, run_corpus
// below).  Reuses EnvInt so a malformed value (non-integer, negative)
// throws std::runtime_error loudly rather than silently running the default
// corpus and masquerading as a pass.
unsigned env_soak_secs() {
  if (auto v = EnvInt("LTLF_EK_SOAK", 0, std::numeric_limits<int>::max()))
    return static_cast<unsigned>(*v);
  return 0;
}

// ladder (soak-mode PRD "Escalation ladder"): derives level L's CorpusConfig
// from the env-base config B by the pinned monotone schedule.  tree_size_max
// grows unbounded (+3 per level, no ceiling -- deeper formulas are the
// budget's main lever once width saturates); input_max/output_max/
// diff_width_cap saturate at their ceilings so a long soak never OOMs (the
// output_max/|I|-drawn interaction is realized by random_partition's joint
// width clamp, not here -- |I| is a per-case draw, not known at this
// per-level config-construction point).  tree_size_min, subprocess_timeout,
// case_count, and seed are left at B's values; run_corpus overwrites seed
// with the level's fresh mt19937 draw.
CorpusConfig ladder(const CorpusConfig& base, unsigned level) {
  // All additions are done in long long before the min-clamp so a pathological
  // env-supplied base max (corpus_config_from_env allows up to INT_MAX) cannot
  // signed-overflow before it is clamped -- the ceiling'd fields clamp to their
  // ceiling, the unbounded fields (tree_size_max, tin_states_max) saturate at
  // INT_MAX.
  const long long l = level;
  constexpr long long kIntMax = std::numeric_limits<int>::max();
  CorpusConfig cfg = base;
  cfg.tree_size_max =
      static_cast<int>(std::min(base.tree_size_max + 3 * l, kIntMax));
  cfg.input_max =
      static_cast<int>(std::min(base.input_max + l,
                                static_cast<long long>(kCorpusWidthCeiling)));
  cfg.output_max =
      static_cast<int>(std::min(base.output_max + l,
                                static_cast<long long>(kCorpusUnionCeiling)));
  cfg.tin_states_max =
      static_cast<int>(std::min(base.tin_states_max + l, kIntMax));
  cfg.diff_width_cap = static_cast<std::size_t>(
      std::min(static_cast<long long>(base.diff_width_cap) + l,
               static_cast<long long>(kCorpusDiffWidthSoakCap)));
  return cfg;
}

// GeneratedCase (PRD "Interfaces & types", Phase 2 shape): now also carries
// the built random Tin, on its own private bdd_dict (one dict per case, like
// the structural test's per-case dict) so the metamorphic body can replay
// synthesize/verify_controller on the identical (phi, partition, t_in)
// without rebuilding anything.
struct GeneratedCase {
  spot::formula phi;
  VariablePartition partition;
  OutputLabeledTransducer t_in;
  OutputLabeledTransducer t_out;
};

// is_commutative: the operators whose children Spot orders by allocation
// identity, so canonical_text and strengthen_next must both sort them.
bool is_commutative(spot::formula f) {
  return f.is(spot::op::And, spot::op::Or, spot::op::Xor, spot::op::Equiv);
}

// canonical_text: a printed form of `f` that does not depend on Spot's
// allocation-identity order of commutative children: the children of &, |,
// xor and <-> are listed in sorted order at every depth, so the text is a
// function of the formula alone, not of what the process built before it.
std::string canonical_text(spot::formula f) {
  if (f.size() == 0) return spot::str_psl(f);
  std::vector<std::string> children;
  for (spot::formula child : f) children.push_back(canonical_text(child));
  if (is_commutative(f)) std::sort(children.begin(), children.end());
  std::string text = std::string(f.kindstr()) + "(";
  for (std::size_t i = 0; i < children.size(); ++i)
    text += (i ? "," : "") + children[i];
  return text + ")";
}

// strengthen_next (PRD "Formula generation"): recursively rewrite every
// op::X node in `f` to op::strong_X (X[!]) with probability
// kCorpusStrongXProbability, drawn from `rng` so the rewrite is seeded and
// reproducible.  Both ltlf-ek-synth and ltlfsynt accept weak X and X[!], so
// this only shifts the generated distribution, never an encoding hazard.
// Bottom-up: children are rewritten first, so a nested X[X a] can
// independently promote either/both occurrences.  Spot orders the children of
// the commutative operators (&, |, xor, <->) by allocation identity, which
// differs between builds, so those children are visited in the order of their
// canonical_text instead: the rng draws then land on the same X nodes in every
// build, and the same seed yields the same corpus.
spot::formula strengthen_next(spot::formula f, std::mt19937& rng) {
  std::map<spot::formula, spot::formula> rewritten;
  if (is_commutative(f)) {
    std::vector<std::pair<std::string, spot::formula>> children;
    for (spot::formula child : f) children.emplace_back(canonical_text(child), child);
    std::sort(children.begin(), children.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [text, child] : children)
      rewritten.emplace(child, strengthen_next(child, rng));
  }
  spot::formula mapped = f.map([&](spot::formula child) {
    const auto it = rewritten.find(child);
    return it != rewritten.end() ? it->second : strengthen_next(child, rng);
  });
  std::bernoulli_distribution flip(kCorpusStrongXProbability);
  if (mapped.is(spot::op::X) && flip(rng))
    return spot::formula::unop(spot::op::strong_X, mapped[0]);
  return mapped;
}

// random_partition (PRD "Partition generation"): draws |I| in
// [1, config.input_max], |O| in [0, config.output_max] (0 hits the
// empty-Ofree edge case), fresh AP names p0, p1, ... up to |I \cup O|, and
// marks a random subset of the inputs Iknown (may be empty =
// degenerate empty-knowledge).  Oknown = empty always in v1 (Tout stays
// trivial, PRD "Partition generation").  Phase 1 (soak-mode PRD): the
// [1,5]/[0,5] literals now come from CorpusConfig::input_max/output_max
// (defaulting to kCorpusInputMax/kCorpusOutputMax).  Phase 2 (soak-mode PRD
// "Joint width clamp (pinned draw order)"): |I| is drawn first, capped at
// kCorpusWidthCeiling regardless of config.input_max, then |O| is drawn
// second, capped at kCorpusUnionCeiling minus the just-drawn |I|, so
// |I union O| <= kCorpusUnionCeiling and |Ifree| <= kCorpusWidthCeiling
// always hold under soak.  At the default level-0 ranges (5/5) both clamps
// are inert (min(5,12)=5, min(5,16-|I|)=5 since |I|<=5) so the mt19937 draw
// order and the non-soak corpus are unchanged from Phase 1.
VariablePartition random_partition(std::mt19937& rng,
                                   const CorpusConfig& config) {
  const int input_upper = std::min(config.input_max, kCorpusWidthCeiling);
  std::uniform_int_distribution<int> input_count(1, input_upper);
  const int n_inputs = input_count(rng);
  const int output_upper = std::max(
      0, std::min(config.output_max,
                  static_cast<int>(kCorpusUnionCeiling) - n_inputs));
  std::uniform_int_distribution<int> output_count(0, output_upper);
  const int n_outputs = output_count(rng);

  std::set<std::string> inputs, outputs;
  int next_id = 0;
  for (int i = 0; i < n_inputs; ++i)
    inputs.insert("p" + std::to_string(next_id++));
  for (int i = 0; i < n_outputs; ++i)
    outputs.insert("p" + std::to_string(next_id++));

  std::bernoulli_distribution is_known(kCorpusIknownProbability);
  std::set<std::string> governed;
  for (const std::string& name : inputs)
    if (is_known(rng)) governed.insert(name);
  std::bernoulli_distribution is_known_output(kCorpusOknownProbability);
  for (const std::string& name : outputs)
    if (is_known_output(rng)) governed.insert(name);

  return VariablePartition::split(inputs, outputs, governed);
}

// ---------------------------------------------------------------------------
// Ladder monotonicity + clamp (soak-mode PRD "Test oracles" #3): a cheap,
// pure-function unit test -- no formula generation (so none of
// generate_random_formula's Spot process-global-RNG/apid-recycling hazards
// documented above), no synthesis. Runs on the default ctest path.
// ---------------------------------------------------------------------------

// ladder(base, L) is non-decreasing in L for every ramped field, holds every
// unramped field fixed at base's value (PRD "Escalation ladder": "tree_size_
// min, subprocess_timeout, case_count = B.* (unchanged per level)"), and
// never exceeds the pinned ceilings (input_max <= kCorpusWidthCeiling,
// output_max <= kCorpusUnionCeiling, diff_width_cap <=
// kCorpusDiffWidthSoakCap) -- soak-mode PRD "Width ceilings guard against
// OOM, not just time".
TEST(Ladder, MonotoneAndClampedAcrossLevels) {
  const CorpusConfig base;  // CorpusConfig{} defaults (kCorpusSeed etc.).

  int prev_tree_max = base.tree_size_max;
  int prev_input_max = base.input_max;
  int prev_output_max = base.output_max;
  int prev_states_max = base.tin_states_max;
  std::size_t prev_diff_width = base.diff_width_cap;

  // 0..40 comfortably runs input_max/output_max/diff_width_cap past their
  // ceilings (reached by level ~7-13 from the defaults) while tree_size_max
  // and tin_states_max keep climbing unbounded, per the ladder schedule.
  for (unsigned level = 0; level <= 40; ++level) {
    SCOPED_TRACE("level=" + std::to_string(level));
    const CorpusConfig cfg = ladder(base, level);

    // Non-decreasing in L for every ramped field.
    EXPECT_GE(cfg.tree_size_max, prev_tree_max);
    EXPECT_GE(cfg.input_max, prev_input_max);
    EXPECT_GE(cfg.output_max, prev_output_max);
    EXPECT_GE(cfg.tin_states_max, prev_states_max);
    EXPECT_GE(cfg.diff_width_cap, prev_diff_width);

    // Ceilings never exceeded.
    EXPECT_LE(cfg.input_max, kCorpusWidthCeiling);
    EXPECT_LE(cfg.output_max, static_cast<int>(kCorpusUnionCeiling));
    EXPECT_LE(cfg.diff_width_cap, kCorpusDiffWidthSoakCap);

    // Unramped fields left at base's value (ladder itself; run_corpus is the
    // one that overwrites seed with the level's fresh mt19937 draw).
    EXPECT_EQ(cfg.seed, base.seed);
    EXPECT_EQ(cfg.tree_size_min, base.tree_size_min);
    EXPECT_EQ(cfg.case_count, base.case_count);
    EXPECT_EQ(cfg.subprocess_timeout_secs, base.subprocess_timeout_secs);

    prev_tree_max = cfg.tree_size_max;
    prev_input_max = cfg.input_max;
    prev_output_max = cfg.output_max;
    prev_states_max = cfg.tin_states_max;
    prev_diff_width = cfg.diff_width_cap;
  }

  // The ceilings are actually reached (not just never-exceeded vacuously) by
  // level 40 from the default base -- otherwise the LE checks above would be
  // trivially true without ever exercising the min()-clamp branch.
  const CorpusConfig high = ladder(base, 40);
  EXPECT_EQ(high.input_max, kCorpusWidthCeiling);
  EXPECT_EQ(high.output_max, static_cast<int>(kCorpusUnionCeiling));
  EXPECT_EQ(high.diff_width_cap, kCorpusDiffWidthSoakCap);
}

// The joint width clamp (soak-mode PRD "Joint width clamp (pinned draw
// order)"): a partition drawn by random_partition under a high-level,
// ceiling-saturated ladder config still respects |I| <=
// kCorpusWidthCeiling and |I union O| <= kCorpusUnionCeiling -- the property
// the clamp exists to guarantee, checked against the actual draw rather than
// just the config's declared maxes. random_partition alone (no formula
// generation) is deterministic pure-function machinery -- fixed-seed
// std::mt19937, no Spot RNG involved -- so this is safe on the default path.
TEST(Ladder, DrawnPartitionRespectsWidthCeilingsAtHighLevels) {
  const CorpusConfig base;
  std::mt19937 rng(kCorpusSeed);
  for (const unsigned level : {0u, 1u, 5u, 20u, 100u}) {
    const CorpusConfig cfg = ladder(base, level);
    for (int trial = 0; trial < 25; ++trial) {
      SCOPED_TRACE("level=" + std::to_string(level) +
                   " trial=" + std::to_string(trial));
      const VariablePartition p = random_partition(rng, cfg);
      EXPECT_LE(p.inputs().size(),
               static_cast<std::size_t>(kCorpusWidthCeiling));
      EXPECT_LE(p.universe().size(), kCorpusUnionCeiling);
    }
  }
}

// randltlgenerator wrapper (PRD "Formula generation"): thin wrapper over
// Spot's own spot::randltlgenerator (the class backing the `randltl`
// binary; not hand-rolled).  APs come from `partition`'s exact I \cup O
// set, not randltl's default p0..., so every generated phi's APs are a
// subset of I \cup O by construction (partition-first generation) -- no
// separate AP-scope guard is needed for generated cases.  Operator palette
// restricted to the LTLf-safe set (U, R, W, F, G, X, !, &, |, ->, <->):
// xor and M (strong release) are disabled via priorities; strongX stays at
// its library default of 0 -- X[!] is injected afterwards by
// strengthen_next, not by randltl itself.  Phase 1 (soak-mode PRD):
// tree_size_min/max now come from CorpusConfig (defaulting to
// kCorpusTreeSizeMin/Max).
spot::formula generate_random_formula(const VariablePartition& partition,
                                      std::mt19937& rng,
                                      const CorpusConfig& config) {
  std::set<std::string> ap_names = partition.inputs();
  for (const std::string& name : partition.outputs()) ap_names.insert(name);

  spot::atomic_prop_set aprops;
  for (const std::string& name : ap_names)
    aprops.insert(spot::default_environment::instance().require(name));

  spot::option_map opts;
  opts.set("output", spot::randltlgenerator::LTL);
  opts.set("tree_size_min", config.tree_size_min);
  opts.set("tree_size_max", config.tree_size_max);
  opts.set("seed", static_cast<int>(rng()));

  // parse_options (called by the randltlgenerator ctor) needs a mutable
  // char* buffer (it strtok()s in place), not a string literal.
  std::string priorities_str = "xor=0,M=0";
  std::vector<char> priorities(priorities_str.begin(), priorities_str.end());
  priorities.push_back('\0');

  spot::randltlgenerator rg(aprops, opts, priorities.data());
  const spot::formula drawn = rg.next();
  if (!drawn)
    throw std::runtime_error(
        "generate_random_formula: randltlgenerator produced no formula");

  // randltlgenerator picks atoms by their position in `aprops`, which Spot
  // orders by allocation identity -- not by name, and not the same in every
  // build.  Rename the k-th atom in that order to the k-th name in sorted
  // order, so the formula drawn for a seed does not depend on what the
  // process interned before.
  std::vector<spot::formula> by_identity(aprops.begin(), aprops.end());
  std::map<spot::formula, spot::formula> by_name;
  auto name_it = ap_names.begin();
  for (spot::formula ap : by_identity)
    by_name.emplace(ap, spot::formula::ap(*name_it++));
  std::function<spot::formula(spot::formula)> rename =
      [&](spot::formula f) -> spot::formula {
    if (f.is(spot::op::ap)) return by_name.at(f);
    return f.map(rename);
  };
  return rename(drawn);
}

// random_table_transducer: an in-memory OutputLabeledTransducer built directly
// on `dict`, deterministic + total by construction (the committed Case-A
// regime, \cref{def:consistency}) -- no validity check needed afterward.
// `role` fixes the observed/produced slices (glossary "Role"): delta has one
// edge per Sigma0 valuation, and lambda answers each with one full Sigma1
// assignment.  Only valid when the role's Sigma1 is non-empty; the empty case
// is trivial_transducer's.
OutputLabeledTransducer random_table_transducer(
    const VariablePartition& partition, Role role, std::mt19937& rng,
    const spot::bdd_dict_ptr& dict, const CorpusConfig& config) {
  auto g = spot::make_twa_graph(dict);
  // Register every I \cup O AP on this dict (PRD pseudocode), even the ones
  // delta/lambda never look at -- ltlf_to_dfa/synthesize will register phi's
  // own APs on this same dict later, by name.  Variable numbers are already
  // fixed by register_turn_order_aps; register_ap just looks them up.
  for (const std::string& n : partition.input_free) g->register_ap(n);
  for (const std::string& n : partition.input_known) g->register_ap(n);
  for (const std::string& n : partition.output_free) g->register_ap(n);
  for (const std::string& n : partition.output_known) g->register_ap(n);
  const SigmaSlices slices = sigma_slices(partition, role);
  std::vector<int> sigma0_vars, sigma1_vars;
  for (const std::string& n : slices.sigma0)
    sigma0_vars.push_back(g->register_ap(n));
  for (const std::string& n : slices.sigma1)
    sigma1_vars.push_back(g->register_ap(n));

  // tin_states_max bounds the state count of both T_in and T_out.
  std::uniform_int_distribution<int> state_count(1, config.tin_states_max);
  const int n = state_count(rng);
  g->new_states(n);
  g->set_init_state(0);

  const std::vector<bdd> sigma0_letters = all_letters_over(sigma0_vars);
  std::uniform_int_distribution<int> dst_dist(0, n - 1);
  std::bernoulli_distribution bit(0.5);
  std::vector<bdd> lambda_by_state(n, bddfalse);
  for (int q = 0; q < n; ++q) {
    bdd lambda_q = bddfalse;
    for (const bdd& sigma0_letter : sigma0_letters) {
      // delta: one edge per Sigma0-cube -- mutually exclusive, exhaustive
      // guards, so delta is deterministic + total over Sigma0.
      g->new_edge(q, dst_dist(rng), sigma0_letter);
      // lambda: a full Sigma1 assignment OR'd in per Sigma0-cube, so
      // lambda(q, .) is a total function Sigma0 -> 2^Sigma1.
      bdd sigma1_assignment = bddtrue;
      for (int x : sigma1_vars)
        sigma1_assignment &= bit(rng) ? bdd_ithvar(x) : bdd_nithvar(x);
      lambda_q |= sigma0_letter & sigma1_assignment;
    }
    lambda_by_state[q] = lambda_q;
  }

  bdd sigma0_cube = bddtrue;
  for (int x : sigma0_vars) sigma0_cube &= bdd_ithvar(x);
  bdd sigma1_cube = bddtrue;
  for (int x : sigma1_vars) sigma1_cube &= bdd_ithvar(x);
  return OutputLabeledTransducer(g, std::move(lambda_by_state), sigma0_cube,
                                 sigma1_cube);
}

// random_tin (PRD "Random Tin generation"): Role t_in => Sigma0 = Ifree,
// Sigma1 = Iknown.  Degenerate empty-Iknown case: trivial_transducer instead
// of a random table (PRD "Edge cases" "Empty Iknown").  The state count comes
// from config.tin_states_max (defaulting to kCorpusTinStatesMax).
OutputLabeledTransducer random_tin(const VariablePartition& partition,
                                   std::mt19937& rng,
                                   const spot::bdd_dict_ptr& dict,
                                   const CorpusConfig& config) {
  // Dict-setup site (docs/prd/mtdfa-product.md "Test oracles" #3:
  // "register_turn_order_aps must be called at every dict-setup site in
  // tests too, not just the CLI"): establishes Ifree (sorted) < Iknown <
  // Ofree < Oknown on `dict` BEFORE any other registration, on EITHER
  // branch below.
  register_turn_order_aps(partition, dict);

  if (partition.input_known.empty())
    return trivial_transducer(partition, Role::t_in, dict);
  return random_table_transducer(partition, Role::t_in, rng, dict, config);
}

// random_tout: Role t_out => Sigma0 = I union Ofree (the same step's inputs
// and free outputs), Sigma1 = Oknown.  Empty Oknown: trivial_transducer, as
// for random_tin.  `dict` must already carry the turn-order registration
// (GenerateOneCase registers it right after make_bdd_dict).
OutputLabeledTransducer random_tout(const VariablePartition& partition,
                                    std::mt19937& rng,
                                    const spot::bdd_dict_ptr& dict,
                                    const CorpusConfig& config) {
  if (partition.output_known.empty())
    return trivial_transducer(partition, Role::t_out, dict);
  return random_table_transducer(partition, Role::t_out, rng, dict, config);
}

// GenerateOneCase (soak-driver OOM fix, 2026-07-12:
// docs/prd/generated-corpus-soak-mode.md "Developer comments / PRD
// disagreements"): the per-case body factored out of BuildGeneratedCorpus's
// loop (random_partition -> generate_random_formula -> strengthen_next ->
// random_tin), so run_corpus's soak branch can generate-and-consume one case
// at a time -- checking the wall-clock deadline before each draw -- instead
// of building an entire per-level 256-case corpus up front (the original bug:
// one high-level BuildGeneratedCorpus call ran unbounded between deadline
// checks and could OOM before the timer ever fired). BuildGeneratedCorpus
// itself calls this once per case too, so the std::mt19937 draw order per
// (config, seed) is unchanged and the byte-identical default-corpus golden
// still holds.
GeneratedCase GenerateOneCase(std::mt19937& rng, const CorpusConfig& config) {
  VariablePartition partition = random_partition(rng, config);
  spot::formula phi = strengthen_next(
      generate_random_formula(partition, rng, config), rng);
  const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
  // Dict-setup site: random_tin and random_tout both rely on the turn order
  // already being fixed, so neither depends on the other's call order.
  register_turn_order_aps(partition, dict);
  OutputLabeledTransducer t_in = random_tin(partition, rng, dict, config);
  OutputLabeledTransducer t_out = random_tout(partition, rng, dict, config);
  return {phi, std::move(partition), std::move(t_in), std::move(t_out)};
}

// The seeded loop shared by every corpus: one std::mt19937(config.seed)
// consumed by `generate_one(rng, config)` once per case, so no corpus can
// diverge from another in how it draws from rng.
template <typename Case, typename GenerateOne>
std::vector<Case> BuildCorpus(const CorpusConfig& config,
                              GenerateOne&& generate_one) {
  std::mt19937 rng(config.seed);
  std::vector<Case> corpus;
  corpus.reserve(config.case_count);
  for (std::size_t i = 0; i < config.case_count; ++i)
    corpus.push_back(generate_one(rng, config));
  return corpus;
}

// BuildGeneratedCorpus (PRD "Determinism / seeding"): one seeded
// std::mt19937(config.seed), no reserved draw slots.  Emits config.case_count
// cases partition-first, so
// every phi's APs are in-partition by construction; each case's random Tin
// is built on its own private bdd_dict.  Phase 1 (soak-mode PRD
// "Configuration struct"): takes an explicit CorpusConfig (no default
// argument -- callers, including a future ladder, pass it explicitly) and
// threads it into random_partition / generate_random_formula / random_tin,
// preserving the exact std::mt19937 draw order (random_partition ->
// generate_random_formula -> strengthen_next -> random_tin, per case) so
// the default (all-env-unset) corpus stays byte-identical to pre-Phase-1.
// Unchanged by the soak-driver OOM fix: builds via GenerateOneCase (above)
// but is still called by the soak==0 fast path and the golden tests exactly
// as before, up front, with no deadline/OOM handling of its own.
std::vector<GeneratedCase> BuildGeneratedCorpus(const CorpusConfig& config) {
  return BuildCorpus<GeneratedCase>(config, GenerateOneCase);
}

// RunCorpusStats: bookkeeping returned by run_corpus (soak-mode PRD
// "Reproducibility of a soak run", "Skip/level accounting") so each body can
// RecordProperty("levels_reached", ...) / ("cases_run", ...).
// cases_skipped (soak-driver OOM fix, 2026-07-12: docs/prd/generated-corpus-
// soak-mode.md "Developer comments / PRD disagreements") is a PRD-unnamed
// addition, same rationale as levels_reached/cases_run: a case whose
// GenerateOneCase draw throws std::bad_alloc under soak is skipped, not
// fatal, and this counter makes that visible via RecordProperty rather than
// silently swallowed.
struct RunCorpusStats {
  unsigned levels_reached = 0;
  std::size_t cases_run = 0;
  std::size_t cases_skipped = 0;
};

// run_corpus (soak-mode PRD "The three bodies under soak"): the shared
// level/deadline driver factored out so it is not triplicated across the
// three bodies.  `per_case(const GeneratedCase&, const CorpusConfig& cfg,
// unsigned level, std::size_t index)` supplies the body's own unchanged
// per-case assertions.
//
// soak == 0 (LTLF_EK_SOAK unset/`0`): exactly Phase 1's single
// BuildGeneratedCorpus(base) pass -- byte-identical to Phase 1, including no
// spot::srand call here (that would perturb Spot's process-global RNG ahead
// of the very first randltlgenerator construction and risk shifting the
// byte-identical golden; the fast path must reproduce Phase 1 exactly, per
// the soak-mode PRD's Phase 2 green checkpoint).
//
// soak > 0: escalates level L = 0, 1, 2, ... until `deadline` (a soft
// deadline: the case in flight when it passes always finishes).  A single
// std::mt19937 seed_rng(base.seed) draws each level's seed as the L-th
// successive draw (not base.seed + L, to avoid low-bit correlation between
// adjacent levels), so the whole soak run is reproducible from base.seed.
//
// Generate-and-consume, one case at a time (soak-driver OOM fix, 2026-07-12:
// docs/prd/generated-corpus-soak-mode.md "Developer comments / PRD
// disagreements"): the level loop does NOT call BuildGeneratedCorpus(cfg) to
// materialise all cfg.case_count cases up front -- that ran the entire
// per-level corpus build unbounded between deadline checks, so one
// high-level build (large |Ifree|, growing Tin state count) could run past
// the wall-clock budget and exhaust memory before any check fired, even
// though the ceilings bound a single case's width. Instead each case is
// drawn on demand via GenerateOneCase, with the deadline checked
// immediately before every draw (not just between levels), and a per-case
// std::bad_alloc is caught and counted as a skip rather than aborting the
// body -- an over-large draw degrades gracefully instead of crashing the
// process.
//
// Spot global-RNG reset (soak-mode PRD "Fresh seed per level" warning):
// spot::randltlgenerator's "seed" option seeds Spot's process-*global* RNG
// (spot::srand), which a same-seed re-construction in the same process does
// not cleanly reset (empirically confirmed by the Phase 2 developer).
// run_corpus builds many corpora per process, so calling
// spot::srand(cfg.seed) immediately before each per-level BuildGeneratedCorpus
// resets that mechanism.  The other process-history leak, Spot's
// allocation-identity order of atomic propositions and of the commutative
// children (spot/tl/formula.cc fnode::ap), no longer reaches the corpus:
// BuildGeneratedCorpus renames each drawn formula's atoms in sorted order and
// strengthen_next visits commutative children in canonical_text order, so two
// same-seed builds in one process yield the same corpus (see
// GeneratedCorpusGenerator.SameSeedYieldsSameCorpusCaseForCase).
template <class PerCase>
RunCorpusStats run_corpus(const CorpusConfig& base, PerCase&& per_case) {
  RunCorpusStats stats;
  const unsigned soak = env_soak_secs();
  if (soak == 0) {
    const std::vector<GeneratedCase> corpus = BuildGeneratedCorpus(base);
    for (std::size_t i = 0; i < corpus.size(); ++i) {
      per_case(corpus[i], base, /*level=*/0u, i);
      ++stats.cases_run;
    }
    stats.levels_reached = 1;
    return stats;
  }

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(soak);
  std::mt19937 seed_rng(base.seed);
  for (unsigned level = 0; std::chrono::steady_clock::now() < deadline;
       ++level) {
    CorpusConfig cfg = ladder(base, level);
    cfg.seed = seed_rng();
    spot::srand(cfg.seed);  // Required: see comment above.
    std::mt19937 rng(cfg.seed);
    stats.levels_reached = level + 1;
    for (std::size_t i = 0; i < cfg.case_count; ++i) {
      if (std::chrono::steady_clock::now() >= deadline) break;
      // Deadline is checked before generating (not just before consuming) --
      // this is the fix: a single case's generation is the unbounded step
      // that could OOM, so it must never run outside a deadline check.
      try {
        GeneratedCase generated = GenerateOneCase(rng, cfg);
        per_case(generated, cfg, level, i);
        ++stats.cases_run;
      } catch (const std::bad_alloc&) {
        // An over-large draw degrades to a skip, not a crash (soak-driver
        // OOM fix, above). The mt19937 stream is left wherever the failed
        // draw advanced it to; per-run reproducibility is already accepted
        // as impossible under soak (PRD "Edge cases" "Per-run
        // non-reproducibility"), so this does not add a new hazard.
        ++stats.cases_skipped;
      }
    }
  }
  return stats;
}

// Renders a VariablePartition's four sets for SCOPED_TRACE (PRD "Behaviour"
// #1: "SCOPED_TRACE printing the offending phi + partition + case index").
std::string DescribeGeneratedPartition(const VariablePartition& p) {
  auto describe_set = [](const std::set<std::string>& s) {
    std::string out;
    for (const std::string& name : s) out += name + " ";
    return out;
  };
  std::ostringstream os;
  os << "input_free={" << describe_set(p.input_free) << "} "
     << "input_known={" << describe_set(p.input_known) << "} "
     << "output_free={" << describe_set(p.output_free) << "} "
     << "output_known={" << describe_set(p.output_known) << "}";
  return os.str();
}

// Renders a CorpusConfig's seed + range knobs for SCOPED_TRACE (soak-mode
// PRD "Reproducibility of a soak run": the replay recipe needs the seed and
// per-knob maxes a failing case ran under; Phase 1 prints them even for the
// single non-soak pass so the trace format is stable across both phases).
std::string DescribeCorpusConfig(const CorpusConfig& config) {
  std::ostringstream os;
  os << "seed=" << config.seed << " cases=" << config.case_count
     << " tree_min=" << config.tree_size_min
     << " tree_max=" << config.tree_size_max
     << " input_max=" << config.input_max
     << " output_max=" << config.output_max
     << " states_max=" << config.tin_states_max
     << " diff_width=" << config.diff_width_cap
     << " timeout=" << config.subprocess_timeout_secs;
  return os.str();
}

// ---------------------------------------------------------------------------
// Phase 1 harness tests (docs/prd/generated-corpus-soak-mode.md "Test oracles
// (for /test-writer)"): these exercise the *driver* (CorpusConfig,
// corpus_config_from_env, the config-parameterized BuildGeneratedCorpus)
// added by Phase 1, not new synthesis behaviour. Two properties, per the
// PRD: (1) the byte-identical default -- the critical guard that proves the
// constexpr->struct refactor did not shift the mt19937 draw order; (2) the
// per-knob env-override plumbing, including loud-on-malformed. Phase 2's
// ladder monotonicity/clamp test and the LTLF_EK_SOAK soak smoke test are
// out of scope here -- that code does not exist yet.
// ---------------------------------------------------------------------------

// ScopedEnvVar: sets (or, with value == nullptr, unsets) an environment
// variable for the lifetime of the guard and restores its prior value (or
// absence) on destruction, so LTLF_EK_CORPUS_* overrides in one test never
// leak into the next (PRD "Env override plumbing": "Set/unset env within
// the test via setenv/unsetenv and restore afterward").
class ScopedEnvVar {
 public:
  ScopedEnvVar(const char* name, const char* value) : name_(name) {
    const char* prev = std::getenv(name);
    had_prev_ = prev != nullptr;
    if (had_prev_) prev_value_ = prev;
    if (value == nullptr)
      unsetenv(name);
    else
      setenv(name, value, /*overwrite=*/1);
  }
  ScopedEnvVar(const ScopedEnvVar&) = delete;
  ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;
  ~ScopedEnvVar() {
    if (had_prev_)
      setenv(name_.c_str(), prev_value_.c_str(), /*overwrite=*/1);
    else
      unsetenv(name_.c_str());
  }

 private:
  std::string name_;
  bool had_prev_;
  std::string prev_value_;
};

// Every LTLF_EK_CORPUS_* knob name (soak-mode PRD "Configuration struct",
// "Env var names"), used to force a clean (fully-unset) environment before
// asserting the byte-identical default -- ambient env in a soaker's shell
// must not leak into the fast-gate guard.
constexpr const char* kAllCorpusEnvVars[] = {
    "LTLF_EK_CORPUS_SEED",  "LTLF_EK_CORPUS_CASES",
    "LTLF_EK_CORPUS_TREE_MIN", "LTLF_EK_CORPUS_TREE_MAX",
    "LTLF_EK_CORPUS_INPUT_MAX", "LTLF_EK_CORPUS_OUTPUT_MAX",
    "LTLF_EK_CORPUS_STATES_MAX", "LTLF_EK_CORPUS_DIFF_WIDTH",
    "LTLF_EK_CORPUS_TIMEOUT"};

// Builds an RAII bundle (one guard per knob, heap-held since ScopedEnvVar is
// non-movable) that unsets every corpus knob for the caller's scope; returned
// by value so the guards live as long as the caller needs them.
std::vector<std::unique_ptr<ScopedEnvVar>> UnsetAllCorpusEnvVars() {
  std::vector<std::unique_ptr<ScopedEnvVar>> guards;
  for (const char* name : kAllCorpusEnvVars)
    guards.push_back(std::make_unique<ScopedEnvVar>(name, nullptr));
  return guards;
}

// A case's random Tin or Tout as text, so two cases built on different private
// bdd_dicts compare by AP name rather than by BDD variable number, and by
// canonical_text rather than Spot's allocation-identity order of the
// commutative children: per state, every delta edge (guard -> destination)
// and the emits region.
std::string DescribeGeneratedTransducer(const OutputLabeledTransducer& t) {
  const spot::bdd_dict_ptr dict = t.dict();
  std::ostringstream os;
  os << "init=" << t.initial_state();
  const unsigned n = t.delta_dfa()->num_states();
  for (unsigned q = 0; q < n; ++q) {
    os << " q" << q << "{";
    for (const auto& [guard, dst] : t.delta_edges(q))
      os << "[" << canonical_text(spot::bdd_to_formula(guard, dict)) << "->"
         << dst << "]";
    os << " emits="
       << canonical_text(spot::bdd_to_formula(t.emits_region(q), dict))
       << "}";
  }
  return os.str();
}

// A portable, order-sensitive 64-bit FNV-1a fold over a generated corpus's
// (phi, partition, Tin, Tout) stream -- a stable stand-in for "the whole 256-case
// stream" so the byte-identical guard does not string-compare 256 cases by
// hand (PRD "Test oracles": "a stable checksum over the streamed cases").
// Deliberately NOT std::hash, whose output is implementation-defined -- a
// golden captured under one stdlib would false-fail under another and invite
// a spurious re-capture that masks real draw-order drift; FNV-1a is fixed
// across compilers/stdlibs so the golden stays a genuine drift detector.
std::uint64_t ChecksumGeneratedCorpus(const std::vector<GeneratedCase>& corpus) {
  std::uint64_t hash = 14695981039346656037ull;  // FNV-1a 64-bit offset basis
  for (const GeneratedCase& c : corpus) {
    const std::string s = canonical_text(c.phi) +
                          DescribeGeneratedPartition(c.partition) +
                          DescribeGeneratedTransducer(c.t_in) +
                          DescribeGeneratedTransducer(c.t_out);
    for (unsigned char byte : s) {
      hash ^= byte;
      hash *= 1099511628211ull;  // FNV-1a 64-bit prime
    }
  }
  return hash;
}

// Golden values of the default corpus (BuildGeneratedCorpus on
// corpus_config_from_env() with no env set).  A later mismatch means the
// mt19937 draw order drifted -- "investigate, don't adjust" (PRD "Edge cases"
// / repo-wide rule), never silently re-capture to make the test pass.
const std::string kGoldenDefaultCorpusPhi0 = "F(p1)";
const std::string kGoldenDefaultCorpusPartition0 =
    "input_free={p0 p1 p2 p3 } input_known={} output_free={p4 } "
    "output_known={}";
constexpr std::uint64_t kGoldenDefaultCorpusChecksum = 3526613798530469506ull;

// Byte-identical default (soak-mode PRD "Test oracles" #1, "the critical
// guard"): with no LTLF_EK_CORPUS_* env set, corpus_config_from_env() must
// return the plain CorpusConfig{} defaults, and BuildGeneratedCorpus on those
// defaults must reproduce the exact 256-case golden corpus captured above --
// proving the constexpr->struct refactor preserved the std::mt19937 draw
// order (random_partition -> generate_random_formula -> strengthen_next ->
// random_tin -> random_tout, per case).
TEST(GeneratedCorpus, DefaultCorpusIsByteIdenticalToGolden) {
  const std::vector<std::unique_ptr<ScopedEnvVar>> clean_env =
      UnsetAllCorpusEnvVars();

  const CorpusConfig config = corpus_config_from_env();
  EXPECT_EQ(config.seed, kCorpusSeed);
  EXPECT_EQ(config.case_count, kCorpusCaseCount);
  EXPECT_EQ(config.tree_size_min, kCorpusTreeSizeMin);
  EXPECT_EQ(config.tree_size_max, kCorpusTreeSizeMax);
  EXPECT_EQ(config.input_max, kCorpusInputMax);
  EXPECT_EQ(config.output_max, kCorpusOutputMax);
  EXPECT_EQ(config.tin_states_max, kCorpusTinStatesMax);
  EXPECT_EQ(config.diff_width_cap, kCorpusDiffWidthCap);
  EXPECT_EQ(config.subprocess_timeout_secs, kCorpusSubprocessTimeoutSecs);

  const std::vector<GeneratedCase> corpus = BuildGeneratedCorpus(config);
  ASSERT_EQ(corpus.size(), kCorpusCaseCount);

  EXPECT_EQ(canonical_text(corpus.front().phi), kGoldenDefaultCorpusPhi0)
      << "default corpus's case-0 phi drifted from the golden -- the "
         "CorpusConfig refactor may have shifted the mt19937 draw order";
  EXPECT_EQ(DescribeGeneratedPartition(corpus.front().partition),
            kGoldenDefaultCorpusPartition0)
      << "default corpus's case-0 partition drifted from the golden";
  EXPECT_EQ(ChecksumGeneratedCorpus(corpus), kGoldenDefaultCorpusChecksum)
      << "default corpus's full 256-case (phi, partition) stream drifted "
         "from the golden checksum -- some case beyond #0 shifted";
}

// PRD "Determinism / seeding": the same config yields the same corpus, case
// for case -- formula, partition and Tin -- even when built twice in one
// process, where Spot's allocation state differs between the two builds.
TEST(GeneratedCorpusGenerator, SameSeedYieldsSameCorpusCaseForCase) {
  const std::vector<std::unique_ptr<ScopedEnvVar>> clean_env =
      UnsetAllCorpusEnvVars();
  const CorpusConfig config = corpus_config_from_env();

  const std::vector<GeneratedCase> first = BuildGeneratedCorpus(config);
  const std::vector<GeneratedCase> second = BuildGeneratedCorpus(config);
  ASSERT_EQ(first.size(), second.size());
  for (std::size_t i = 0; i < first.size(); ++i) {
    SCOPED_TRACE("case " + std::to_string(i) + " phi=" +
                 spot::str_psl(first[i].phi));
    EXPECT_EQ(canonical_text(first[i].phi), canonical_text(second[i].phi));
    EXPECT_EQ(DescribeGeneratedPartition(first[i].partition),
              DescribeGeneratedPartition(second[i].partition));
    EXPECT_EQ(DescribeGeneratedTransducer(first[i].t_in),
              DescribeGeneratedTransducer(second[i].t_in));
    EXPECT_EQ(DescribeGeneratedTransducer(first[i].t_out),
              DescribeGeneratedTransducer(second[i].t_out));
  }
}

// PRD "Random Tin generation": every generated Tin is deterministic and total
// (the committed Case-A regime, \cref{def:consistency}).  Over the Ifree
// slice it observes: exactly one delta edge matches each Ifree valuation, the
// edge guards are pairwise disjoint, and lambda answers each valuation with one full Iknown assignment.
TEST(GeneratedCorpusGenerator, EveryGeneratedTinIsDeterministicAndTotal) {
  const std::vector<std::unique_ptr<ScopedEnvVar>> clean_env =
      UnsetAllCorpusEnvVars();
  const std::vector<GeneratedCase> corpus =
      BuildGeneratedCorpus(corpus_config_from_env());

  for (std::size_t i = 0; i < corpus.size(); ++i) {
    const GeneratedCase& c = corpus[i];
    SCOPED_TRACE("case " + std::to_string(i) + " phi=" + spot::str_psl(c.phi) +
                 " " + DescribeGeneratedPartition(c.partition) + " tin=" +
                 DescribeGeneratedTransducer(c.t_in));
    const spot::bdd_dict_ptr dict = c.t_in.dict();
    std::vector<int> ifree_vars;
    for (const std::string& name : c.partition.input_free)
      ifree_vars.push_back(dict->varnum(spot::formula::ap(name)));
    const std::vector<bdd> ifree_letters = all_letters_over(ifree_vars);

    const unsigned n = c.t_in.delta_dfa()->num_states();
    ASSERT_GE(n, 1u);
    EXPECT_LT(c.t_in.initial_state(), n);
    for (unsigned q = 0; q < n; ++q) {
      const auto edges = c.t_in.delta_edges(q);
      bdd covered = bddfalse;
      for (const auto& [guard, dst] : edges) {
        EXPECT_LT(dst, n) << "state " << q << " has an edge out of range";
        EXPECT_EQ(covered & guard, bddfalse)
            << "state " << q << " has overlapping edge guards";
        covered |= guard;
      }

      for (const bdd& ifree_letter : ifree_letters) {
        std::size_t matching = 0;
        unsigned matching_dst = 0;
        for (const auto& [guard, dst] : edges)
          if ((guard & ifree_letter) != bddfalse) {
            ++matching;
            matching_dst = dst;
          }
        EXPECT_EQ(matching, 1u) << "state " << q << " is not deterministic and "
                                << "total on an Ifree valuation";

        const std::optional<unsigned> dst = c.t_in.delta(q, ifree_letter);
        ASSERT_TRUE(dst.has_value());
        EXPECT_EQ(*dst, matching_dst)
            << "state " << q << " delta disagrees with its matching edge";
        const std::optional<bdd> out = c.t_in.lambda(q, ifree_letter);
        ASSERT_TRUE(out.has_value())
            << "state " << q << " has an Ifree valuation with no lambda";
        EXPECT_EQ(bdd_satcountset(*out, c.t_in.sigma1_cube()), 1.0)
            << "state " << q << " lambda is not one full Iknown assignment";
      }
    }
  }
}

// A table transducer is deterministic and total over `sigma0_vars`: edge
// guards pairwise disjoint and in range, delta defined on every Sigma0 letter,
// and lambda answering each with one full Sigma1 assignment.
void ExpectTableTransducerDeterministicAndTotal(
    const OutputLabeledTransducer& t, const std::vector<int>& sigma0_vars) {
  const std::vector<bdd> sigma0_letters = all_letters_over(sigma0_vars);
  const unsigned n = t.delta_dfa()->num_states();
  ASSERT_GE(n, 1u);
  EXPECT_LT(t.initial_state(), n);
  for (unsigned q = 0; q < n; ++q) {
    bdd covered = bddfalse;
    for (const auto& [guard, dst] : t.delta_edges(q)) {
      EXPECT_LT(dst, n);
      EXPECT_EQ(covered & guard, bddfalse) << "overlapping edge guards";
      covered |= guard;
    }
    for (const bdd& letter : sigma0_letters) {
      ASSERT_TRUE(t.delta(q, letter).has_value())
          << "state " << q << " has an unhandled Sigma0 valuation";
      const std::optional<bdd> out = t.lambda(q, letter);
      ASSERT_TRUE(out.has_value());
      EXPECT_EQ(bdd_satcountset(*out, t.sigma1_cube()), 1.0)
          << "lambda is not one full Sigma1 assignment";
    }
  }
}

// random_tout on a partition with a non-empty Oknown: a table transducer over
// Sigma0 = I union Ofree (the same step's inputs and free outputs) producing
// Sigma1 = Oknown, deterministic and total -- exactly one delta edge per
// Sigma0 valuation, and lambda answers it with one full Oknown assignment.
TEST(GeneratedCorpusGenerator, RandomToutIsDeterministicAndTotalOverInputsAndFreeOutputs) {
  const VariablePartition partition = VariablePartition::split(
      {"a", "b"}, {"c", "d", "e"}, /*governed=*/{"b", "d", "e"});
  ASSERT_EQ(partition.input_free, (std::set<std::string>{"a"}));
  ASSERT_EQ(partition.output_free, (std::set<std::string>{"c"}));
  ASSERT_EQ(partition.output_known, (std::set<std::string>{"d", "e"}));

  const CorpusConfig config;
  std::mt19937 rng(kCorpusSeed);
  for (int trial = 0; trial < 16; ++trial) {
    SCOPED_TRACE("trial " + std::to_string(trial));
    const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
    register_turn_order_aps(partition, dict);
    const OutputLabeledTransducer t_out =
        random_tout(partition, rng, dict, config);

    const SigmaSlices slices = sigma_slices(partition, Role::t_out);
    std::vector<int> sigma0_vars;
    for (const std::string& name : slices.sigma0)
      sigma0_vars.push_back(dict->varnum(spot::formula::ap(name)));
    ASSERT_EQ(sigma0_vars.size(), 3u);  // a, b, c.

    ExpectTableTransducerDeterministicAndTotal(t_out, sigma0_vars);
  }
}

// The corpus exercises a known-output strategy: some case has a non-empty
// Oknown, and its t_out is a table over Sigma0 = I union Ofree producing
// Sigma1 = Oknown -- deterministic and total, lambda one full Oknown
// assignment -- while an empty-Oknown case gets the trivial t_out.
TEST(GeneratedCorpusGenerator, EveryGeneratedToutIsDeterministicAndTotalAndSomeAreNonTrivial) {
  const std::vector<std::unique_ptr<ScopedEnvVar>> clean_env =
      UnsetAllCorpusEnvVars();
  const std::vector<GeneratedCase> corpus =
      BuildGeneratedCorpus(corpus_config_from_env());

  std::size_t with_oknown = 0;
  for (std::size_t i = 0; i < corpus.size(); ++i) {
    const GeneratedCase& c = corpus[i];
    SCOPED_TRACE("case " + std::to_string(i) + " phi=" + spot::str_psl(c.phi) +
                 " " + DescribeGeneratedPartition(c.partition));
    if (!c.partition.output_known.empty()) ++with_oknown;

    const spot::bdd_dict_ptr dict = c.t_out.dict();
    const SigmaSlices slices = sigma_slices(c.partition, Role::t_out);
    std::vector<int> sigma0_vars;
    for (const std::string& name : slices.sigma0)
      sigma0_vars.push_back(dict->varnum(spot::formula::ap(name)));
    ExpectTableTransducerDeterministicAndTotal(c.t_out, sigma0_vars);
  }
  EXPECT_GT(with_oknown, 0u) << "no generated case has a non-empty Oknown";
  EXPECT_LT(with_oknown, corpus.size()) << "every case has a non-empty Oknown";
}

// PRD "Partition generation": every generated partition splits the case's
// atoms into the four roles Ifree, Iknown, Ofree, Oknown with no atom in two
// roles; there is at least one input; both Iknown and Oknown are drawn non-empty
// somewhere in the corpus; the universe is
// exactly the fresh names p0, p1, ... within the configured widths; and the
// formula mentions no atom outside it.
TEST(GeneratedCorpusGenerator, EveryGeneratedPartitionSplitsTheAtomsIntoRoles) {
  const std::vector<std::unique_ptr<ScopedEnvVar>> clean_env =
      UnsetAllCorpusEnvVars();
  const CorpusConfig config = corpus_config_from_env();
  const std::vector<GeneratedCase> corpus = BuildGeneratedCorpus(config);

  for (std::size_t i = 0; i < corpus.size(); ++i) {
    const GeneratedCase& c = corpus[i];
    const VariablePartition& p = c.partition;
    SCOPED_TRACE("case " + std::to_string(i) + " phi=" + spot::str_psl(c.phi) +
                 " " + DescribeGeneratedPartition(p));

    const std::vector<const std::set<std::string>*> roles = {
        &p.input_free, &p.input_known, &p.output_free, &p.output_known};
    std::set<std::string> seen;
    std::size_t total = 0;
    for (const std::set<std::string>* role : roles) {
      total += role->size();
      seen.insert(role->begin(), role->end());
    }
    EXPECT_EQ(seen.size(), total) << "an atom has more than one role";
    EXPECT_EQ(seen, p.universe());

    EXPECT_GE(p.inputs().size(), 1u);
    EXPECT_LE(p.inputs().size(), static_cast<std::size_t>(config.input_max));
    EXPECT_LE(p.outputs().size(), static_cast<std::size_t>(config.output_max));

    std::set<std::string> fresh_names;
    for (std::size_t k = 0; k < total; ++k)
      fresh_names.insert("p" + std::to_string(k));
    EXPECT_EQ(seen, fresh_names);

    for (const std::string& atom : collect_aps(c.phi))
      EXPECT_EQ(seen.count(atom), 1u) << "phi mentions " << atom
                                      << " outside the partition";
  }
}

// Env override plumbing (PRD "Test oracles" #2): LTLF_EK_CORPUS_CASES=8
// shrinks both the reported config and the built corpus to exactly 8 cases.
TEST(CorpusConfigFromEnv, CasesOverrideChangesCorpusSize) {
  const ScopedEnvVar cases_guard("LTLF_EK_CORPUS_CASES", "8");

  const CorpusConfig config = corpus_config_from_env();
  EXPECT_EQ(config.case_count, 8u);

  const std::vector<GeneratedCase> corpus = BuildGeneratedCorpus(config);
  EXPECT_EQ(corpus.size(), 8u);
}

// Golden values for LTLF_EK_CORPUS_SEED=1.
const std::string kGoldenSeed1CorpusPhi0 =
    "And(X(R(Not(p2),U(Not(p0),Not(p2)))),p1)";
const std::string kGoldenSeed1CorpusPartition0 =
    "input_free={p0 p2 } input_known={p1 } output_free={p6 p7 } "
    "output_known={p3 p4 p5 }";
constexpr std::uint64_t kGoldenSeed1CorpusChecksum = 3773334576033281644ull;

// Env override plumbing (PRD "Test oracles" #2): LTLF_EK_CORPUS_SEED=1
// yields a *different* corpus than the default seed (from the golden
// checksum above), and that corpus is itself reproducible (a captured
// golden, verified the same way the default corpus's is).
TEST(CorpusConfigFromEnv, SeedOverrideChangesCorpusDeterministically) {
  const ScopedEnvVar seed_guard("LTLF_EK_CORPUS_SEED", "1");

  const CorpusConfig config = corpus_config_from_env();
  EXPECT_EQ(config.seed, 1u);

  const std::vector<GeneratedCase> corpus = BuildGeneratedCorpus(config);
  ASSERT_EQ(corpus.size(), kCorpusCaseCount);

  EXPECT_EQ(canonical_text(corpus.front().phi), kGoldenSeed1CorpusPhi0);
  EXPECT_EQ(DescribeGeneratedPartition(corpus.front().partition),
            kGoldenSeed1CorpusPartition0);
  const std::uint64_t checksum = ChecksumGeneratedCorpus(corpus);
  EXPECT_EQ(checksum, kGoldenSeed1CorpusChecksum)
      << "seed=1 corpus drifted from its captured golden";
  EXPECT_NE(checksum, kGoldenDefaultCorpusChecksum)
      << "seed=1 corpus is identical to the default-seed golden corpus -- "
         "the seed override is not reaching BuildGeneratedCorpus";
}

// Env override plumbing (PRD "Test oracles" #2, "Parse failure is loud,
// never silent"): a non-integer LTLF_EK_CORPUS_SEED value throws
// std::runtime_error rather than silently falling back to the default seed.
TEST(CorpusConfigFromEnv, MalformedSeedThrows) {
  const ScopedEnvVar seed_guard("LTLF_EK_CORPUS_SEED", "notanumber");
  EXPECT_THROW(corpus_config_from_env(), std::runtime_error);
}

// Env override plumbing (PRD "Test oracles" #2, "for counts/maxes -- zero"
// must throw): LTLF_EK_CORPUS_CASES=0 throws rather than silently building
// an empty (and therefore vacuously "passing") corpus.
TEST(CorpusConfigFromEnv, ZeroCasesThrows) {
  const ScopedEnvVar cases_guard("LTLF_EK_CORPUS_CASES", "0");
  EXPECT_THROW(corpus_config_from_env(), std::runtime_error);
}

// Env override plumbing (PRD "Edge cases", "tree_size_min > tree_size_max"):
// an internally-inconsistent tree-size range throws std::runtime_error
// instead of silently building with a swapped or clamped range.
TEST(CorpusConfigFromEnv, TreeMinGreaterThanMaxThrows) {
  const ScopedEnvVar min_guard("LTLF_EK_CORPUS_TREE_MIN", "20");
  const ScopedEnvVar max_guard("LTLF_EK_CORPUS_TREE_MAX", "5");
  EXPECT_THROW(corpus_config_from_env(), std::runtime_error);
}

// Structural free-rider (PRD "ltlf_to_dfa structural check", Phase 1's
// green checkpoint): for every generated phi, ltlf_to_dfa(phi) must be
// deterministic and complete (ltlf_to_dfa calls spot::complete_here, so
// completeness must hold) -- a pure library property, no external tool, no
// hand-labeled expected value.  This kills the "ltlf_to_dfa asserted on one
// formula" blind spot (PRD "Goal") at zero oracle cost.  Never gated on
// ltlfsynt: a plain TEST, not under LtlfsyntOracleTest, so it runs even
// where ltlfsynt is absent.  Phase 2 (soak-mode PRD "The three bodies under
// soak"): the single BuildGeneratedCorpus pass is now run_corpus's soak==0
// fast path (byte-identical to Phase 1); LTLF_EK_SOAK>0 escalates this same
// per-case assertion across levels until the deadline.
TEST(GeneratedCorpus, LtlfToDfaStructural) {
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));
        const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
        const spot::twa_graph_ptr dfa = ltlf_to_dfa(c.phi, dict);
        EXPECT_TRUE(spot::is_deterministic(dfa))
            << "ltlf_to_dfa returned a non-deterministic automaton";
        EXPECT_TRUE(spot::is_complete(dfa))
            << "ltlf_to_dfa returned an incomplete automaton";
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

// ---------------------------------------------------------------------------
// Soak smoke (soak-mode PRD "Test oracles" #4): with a tiny LTLF_EK_SOAK
// budget, run_corpus's escalating branch (not the soak==0 fast path, which
// trivially reports levels_reached=1 without escalating at all) reaches at
// least one full level and terminates within a small margin of the budget,
// with no OOM. DISABLED_ so the default `ctest` gate -- which runs the whole
// discovered suite, unfiltered -- never pays a real soak budget: GoogleTest
// skips any DISABLED_-prefixed test unless invoked with BOTH
// --gtest_filter=*SoakSmoke* AND --gtest_also_run_disabled_tests (a soaker
// opts in explicitly; see also the PRD's "per body" budget note -- this
// smokes exactly one body, the cheapest, library-only one, mirroring
// LtlfToDfaStructural's assertion so no ltlfsynt subprocess dependency is
// introduced). The LTLF_EK_SOAK=1 override is scoped to this test body via
// ScopedEnvVar (restored on exit), so even an explicitly-enabled run is
// never at the mercy of whatever LTLF_EK_SOAK a soaker's shell happens to
// have exported for an unrelated, real soak invocation.
// ---------------------------------------------------------------------------
TEST(GeneratedCorpusSoak, DISABLED_LtlfToDfaStructuralReachesAtLeastOneLevel) {
  constexpr unsigned kSmokeBudgetSecs = 1;
  const ScopedEnvVar soak_guard("LTLF_EK_SOAK", "1");

  const CorpusConfig base = corpus_config_from_env();
  ASSERT_EQ(env_soak_secs(), kSmokeBudgetSecs)
      << "LTLF_EK_SOAK override did not reach env_soak_secs()";

  const auto start = std::chrono::steady_clock::now();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));
        const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
        const spot::twa_graph_ptr dfa = ltlf_to_dfa(c.phi, dict);
        EXPECT_TRUE(spot::is_deterministic(dfa));
        EXPECT_TRUE(spot::is_complete(dfa));
      });
  const auto elapsed = std::chrono::steady_clock::now() - start;
  const auto elapsed_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();

  EXPECT_GE(stats.levels_reached, 1u)
      << "run_corpus(LTLF_EK_SOAK=1) did not reach a single escalation level";
  EXPECT_GT(stats.cases_run, 0u);
  // Soft deadline (PRD "Deadline mechanics"): the case in flight when the
  // deadline passes always finishes, so allow generous slack over the 1s
  // budget for a wide in-flight case plus process/CI scheduling jitter --
  // this is a runaway-escalation smoke check, not a tight timing assertion.
  EXPECT_LT(elapsed, std::chrono::seconds(30))
      << "run_corpus(LTLF_EK_SOAK=" << kSmokeBudgetSecs << ") took "
      << elapsed_ms
      << "ms -- far beyond budget + soft-deadline slack; possible runaway "
         "escalation or OOM-adjacent slowdown";
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
  RecordProperty("elapsed_ms", static_cast<int>(elapsed_ms));
}

// DumpTransducerForReplay, wrapped by DumpTinForReplay and
// DumpToutForReplay (soak-mode PRD "Test oracles" deliverable 3, "closing the
// metamorphic t_in replay gap"): renders the reachable (state, Ifree-letter)
// -> (lambda-over-Iknown, delta dst) table for a generated case's random
// Tin or Tout, so a MetamorphicRoundTrip failure is fully replayable even though the
// generated corpus itself has no reliable in-process regeneration recipe
// (run_corpus's Spot apid-recycling comment above) -- SCOPED_TRACE already
// prints phi + partition + the seed/config a failing case ran under, but
// until now nothing captured the random Tin those were paired with, so a
// failure's *transducer* half of the reproducer was lost. Enumerates only
// Sigma0 letters: the random table's delta guards are exactly Sigma0 cubes
// and lambda reads only its Sigma0 slice (Role t_in: Sigma0=Ifree,
// Sigma1=Iknown; Role t_out: Sigma0=I u Ofree, Sigma1=Oknown), so Sigma0
// alone determines every (delta, lambda) pair --
// same partial-cube idiom as run_transducer/single_bit_sigma1_mutations
// above. A throwaway registrar twa_graph on t_in's own dict resolves I∪O
// names to the exact variable numbers t_in's private graph already
// registered (register_ap is idempotent per dict), so no accessor needs to
// be added to OutputLabeledTransducer's public API for this. Intentionally
// failure-only: call this only from a failing EXPECT_*'s `<<` stream (which
// GoogleTest evaluates lazily -- only when the assertion actually fails),
// never unconditionally, so passing cases pay nothing extra.
std::string DumpTransducerForReplay(const char* label,
                                    const OutputLabeledTransducer& t,
                                    const VariablePartition& partition,
                                    Role role) {
  const spot::bdd_dict_ptr dict = t.dict();
  const spot::twa_graph_ptr registrar = spot::make_twa_graph(dict);
  std::vector<int> sigma0_vars;
  for (const std::string& n : sigma_slices(partition, role).sigma0)
    sigma0_vars.push_back(registrar->register_ap(n));
  const std::vector<bdd> sigma0_letters = all_letters_over(sigma0_vars);

  std::ostringstream os;
  os << label << " replay dump: initial_state=" << t.initial_state()
     << ", " << sigma0_letters.size() << " Sigma0 letter(s) per state\n";
  std::vector<unsigned> queue{t.initial_state()};
  std::set<unsigned> visited{t.initial_state()};
  for (std::size_t qi = 0; qi < queue.size(); ++qi) {
    const unsigned q = queue[qi];
    for (const bdd& sigma0 : sigma0_letters) {
      const std::optional<bdd> sigma1 = t.lambda(q, sigma0);
      os << "  state " << q
         << " sigma0=(" << spot::bdd_to_formula(sigma0, dict) << ")";
      if (!sigma1) {
        os << " lambda=undefined delta=undefined\n";
        continue;
      }
      os << " lambda=(" << spot::bdd_to_formula(*sigma1, dict) << ")";
      const std::optional<unsigned> dst = t.delta(q, sigma0 & *sigma1);
      if (!dst) {
        os << " delta=undefined\n";
        continue;
      }
      os << " delta=" << *dst << "\n";
      if (visited.insert(*dst).second) queue.push_back(*dst);
    }
  }
  return os.str();
}

std::string DumpTinForReplay(const OutputLabeledTransducer& t_in,
                             const VariablePartition& partition) {
  return DumpTransducerForReplay("t_in", t_in, partition, Role::t_in);
}

// The known-output half of the reproducer: Sigma0 = I union Ofree (Role
// t_out), so it enumerates every input/free-output letter.
std::string DumpToutForReplay(const OutputLabeledTransducer& t_out,
                              const VariablePartition& partition) {
  return DumpTransducerForReplay("t_out", t_out, partition, Role::t_out);
}

// Metamorphic round-trip (PRD "Test oracles" #1, Phase 2's green checkpoint;
// extended by docs/prd/mtdfa-product.md "Test oracles" #1 to a SECOND
// method, and by docs/prd/otf-mtdfa-product.md "Test oracles" Phase 1 green
// checkpoint to a THIRD): for every generated case, DfaProduct::synthesize
// (a), MtdfaProduct::synthesize (b) and OtfMtdfaProduct::synthesize (c) must
// AGREE on realizability (cross-method metamorphic -- route (a) leans on Spot
// semantics Phase 0 probes but does not prove, so this "roughly doubles
// corpus runtime; earns it"), and whichever of a/b/c returns a Controller
// must pass verify_controller on that same (phi, Tin, Tout, T_C) --
// the standing "every ...Product controller verifies" invariant
// (docs/prd/controller-verifier.md), now exercised on generated phi AND
// generated Tin, for all three methods independently.  The (b) vs (c) pair is
// the essential one for otf-mtdfa-product ("same solver, same substrate,
// same interning rule, so a disagreement isolates laziness", PRD "Goal"):
// checked directly (not just transitively through (a)) so a message names it
// specifically.  Unrealizable cases assert nothing further for that method --
// one-directional by design (PRD "Edge cases" "Unrealizable generated case").
// Never gated on ltlfsynt: a plain TEST, not under LtlfsyntOracleTest, so it
// runs even where ltlfsynt is absent (the differential half of oracle #1,
// "EXPECT_EQ(b.has_value(), ltlfsynt_verdict(...))", lives in
// GeneratedCorpusDifferential below, which IS gated on ltlfsynt since it
// drives it as a subprocess).
// Phase 2 (soak-mode PRD "The three bodies under soak"): driven by
// run_corpus, unchanged assertion; the per-case `continue` becomes an early
// lambda `return`.
TEST(GeneratedCorpus, MetamorphicRoundTrip) {
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const OutputLabeledTransducer& t_out = c.t_out;

        DfaProduct dfa_method;
        MtdfaProduct mtdfa_method;
        OtfMtdfaProduct otf_method;
        const std::optional<Controller> a =
            dfa_method.synthesize(c.phi, c.partition, c.t_in, t_out);
        const std::optional<Controller> b =
            mtdfa_method.synthesize(c.phi, c.partition, c.t_in, t_out);
        const std::optional<Controller> d =
            otf_method.synthesize(c.phi, c.partition, c.t_in, t_out);

        EXPECT_EQ(a.has_value(), b.has_value())
            << "cross-method metamorphic failure: DfaProduct and "
               "MtdfaProduct disagree on realizability -- t_in for replay "
               "(see DumpTinForReplay):\n"
            << DumpTinForReplay(c.t_in, c.partition)
            << DumpToutForReplay(c.t_out, c.partition);
        EXPECT_EQ(b.has_value(), d.has_value())
            << "cross-method metamorphic failure: MtdfaProduct and "
               "OtfMtdfaProduct disagree on realizability -- same solver, "
               "same substrate, same interning rule, so this isolates "
               "laziness (docs/prd/otf-mtdfa-product.md 'Goal') -- t_in for "
               "replay (see DumpTinForReplay):\n"
            << DumpTinForReplay(c.t_in, c.partition)
            << DumpToutForReplay(c.t_out, c.partition);

        if (a.has_value())
          EXPECT_TRUE(
              verify_controller(c.phi, c.partition, c.t_in, t_out, *a).ok)
              << "metamorphic round-trip failed: DfaProduct returned a "
                 "controller that verify_controller rejects -- t_in for "
                 "replay (see DumpTinForReplay):\n"
              << DumpTinForReplay(c.t_in, c.partition)
            << DumpToutForReplay(c.t_out, c.partition);
        if (b.has_value())
          EXPECT_TRUE(
              verify_controller(c.phi, c.partition, c.t_in, t_out, *b).ok)
              << "metamorphic round-trip failed: MtdfaProduct returned a "
                 "controller that verify_controller rejects -- t_in for "
                 "replay (see DumpTinForReplay):\n"
              << DumpTinForReplay(c.t_in, c.partition)
            << DumpToutForReplay(c.t_out, c.partition);
        if (d.has_value())
          EXPECT_TRUE(
              verify_controller(c.phi, c.partition, c.t_in, t_out, *d).ok)
              << "metamorphic round-trip failed: OtfMtdfaProduct returned a "
                 "controller that verify_controller rejects -- t_in for "
                 "replay (see DumpTinForReplay):\n"
              << DumpTinForReplay(c.t_in, c.partition)
            << DumpToutForReplay(c.t_out, c.partition);
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

// Method 3.2's merged product, built with the case's real transducers, never
// has more states than Method 3.1's on the same phi under trivial (one-state,
// all-letters) transducers: the merged states are distinct [psi] rows, and the
// real knowledge only removes letters from the trivial game.
TEST(OtfAggProductBuild, NeverHasMoreStatesThanMethod31WithTrivialTransducersOnTheCorpus) {
  const CorpusConfig base = corpus_config_from_env();
  run_corpus(base, [](const GeneratedCase& c, const CorpusConfig& cfg,
                      unsigned level, std::size_t i) {
    std::ostringstream phi_os;
    phi_os << c.phi;
    SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                 ", partition=" + DescribeGeneratedPartition(c.partition) +
                 ", level=" + std::to_string(level) + " " +
                 DescribeCorpusConfig(cfg));
    const spot::bdd_dict_ptr dict = c.t_in.dict();
    // Method 3.1's trivial knowledge is over the same APs with nothing known.
    const VariablePartition free_vars = VariablePartition::split(
        c.partition.inputs(), c.partition.outputs(), /*governed=*/{});
    const OutputLabeledTransducer trivial_in =
        trivial_transducer(free_vars, Role::t_in, dict);
    const OutputLabeledTransducer trivial_out =
        trivial_transducer(free_vars, Role::t_out, dict);
    const std::vector<const Transducer*> trivial{&trivial_in, &trivial_out};
    const std::vector<const Transducer*> real{&c.t_in, &c.t_out};
    const spot::mtdfa_ptr plain =
        ltlf_ek::otf_product_to_mtdfa(c.phi, trivial, free_vars, dict);
    const spot::mtdfa_ptr agg =
        ltlf_ek::otf_agg_product_to_mtdfa(c.phi, real, c.partition, dict);
    EXPECT_LE(agg->states.size(), plain->states.size());
  });
}

// With one-state transducers every vector is the same, so the merged build is
// Method 3.1's: the same states, in the same breadth-first order, with the same
// rows.  A depth-first merged build, or one that keeps another vector, numbers
// or fills them differently.
TEST(OtfAggProductBuild, OneStateTransducersGiveMethod31StatesAndRowsOnTheCorpus) {
  const CorpusConfig base = corpus_config_from_env();
  run_corpus(base, [](const GeneratedCase& c, const CorpusConfig& cfg,
                      unsigned level, std::size_t i) {
    std::ostringstream phi_os;
    phi_os << c.phi;
    SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                 ", partition=" + DescribeGeneratedPartition(c.partition) +
                 ", level=" + std::to_string(level) + " " +
                 DescribeCorpusConfig(cfg));
    const spot::bdd_dict_ptr dict = c.t_in.dict();
    const VariablePartition free_vars = VariablePartition::split(
        c.partition.inputs(), c.partition.outputs(), /*governed=*/{});
    const OutputLabeledTransducer t_in = trivial_transducer(free_vars, Role::t_in, dict);
    const OutputLabeledTransducer t_out = trivial_transducer(free_vars, Role::t_out, dict);
    const std::vector<const Transducer*> taus{&t_in, &t_out};
    bool had_conflict = true;
    const spot::mtdfa_ptr plain =
        ltlf_ek::otf_product_to_mtdfa(c.phi, taus, free_vars, dict);
    const spot::mtdfa_ptr agg =
        ltlf_ek::otf_agg_product_to_mtdfa(c.phi, taus, free_vars, dict, &had_conflict);
    EXPECT_EQ(agg->states, plain->states);
    EXPECT_FALSE(had_conflict);
  });
}

// OtfMtdfaAggProduct against Method 3.1 on the generated corpus: a controller
// only where Method 3.1 says realizable (and it passes verify_controller and
// bounded_trace_check), unrealizable only where Method 3.1 says unrealizable,
// and never unknown without a conflict.  An inconclusive bounded check is
// counted, not failed.
TEST(OtfMtdfaAggProduct, AgreesWithMethod31OnTheGeneratedCorpus) {
  constexpr std::size_t kBudget = 1000000;
  const CorpusConfig base = corpus_config_from_env();
  int cases = 0, conflict = 0, realizable = 0, unrealizable = 0, gate_failed = 0,
      merged_game_lost = 0, method31_realizable = 0, bounded_inconclusive = 0;
  run_corpus(base, [&](const GeneratedCase& c, const CorpusConfig& cfg,
                       unsigned level, std::size_t i) {
    std::ostringstream phi_os;
    phi_os << c.phi;
    SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                 ", partition=" + DescribeGeneratedPartition(c.partition) +
                 ", level=" + std::to_string(level) + " " +
                 DescribeCorpusConfig(cfg));
    ++cases;
    OtfMtdfaProduct method31;
    const bool m31 = method31.synthesize(c.phi, c.partition, c.t_in, c.t_out)
                         .has_value();
    const ltlf_ek::OtfAggResult r =
        ltlf_ek::otf_agg_solve(c.phi, c.partition, c.t_in, c.t_out);
    const std::string replay = DumpTinForReplay(c.t_in, c.partition) +
                               DumpToutForReplay(c.t_out, c.partition);
    if (m31) ++method31_realizable;
    if (r.had_conflict) ++conflict;
    EXPECT_FALSE(r.controller && r.unknown_reason);
    if (r.controller) {
      ++realizable;
      EXPECT_TRUE(m31) << "controller while Method 3.1 says unrealizable "
                          "(stop-list: one of them is wrong)\n" << replay;
      const ltlf_ek::VerifyResult v = verify_controller(
          c.phi, c.partition, c.t_in, c.t_out, *r.controller);
      EXPECT_TRUE(v.ok) << replay;
      const ltlf_ek::BoundedTraceResult b = ltlf_ek::bounded_trace_check(
          c.phi, c.partition, c.t_in, c.t_out, *r.controller, kBudget);
      EXPECT_NE(b.outcome, ltlf_ek::BoundedOutcome::fail)
          << "verify_controller and bounded_trace_check disagree (stop-list)\n"
          << replay;
      if (b.outcome == ltlf_ek::BoundedOutcome::inconclusive) ++bounded_inconclusive;
    } else if (r.unknown_reason) {
      EXPECT_TRUE(r.had_conflict) << "unknown without a conflict\n" << replay;
      if (*r.unknown_reason == ltlf_ek::OtfAggUnknownReason::gate_failed)
        ++gate_failed;
      else
        ++merged_game_lost;
    } else {
      ++unrealizable;
      EXPECT_FALSE(m31) << "unrealizable while Method 3.1 says realizable\n"
                        << replay;
    }
    if (!r.had_conflict)
      EXPECT_EQ(r.controller.has_value(), m31)
          << "no conflict, but the verdict differs from Method 3.1's "
             "(stop-list)\n" << replay;
  });
  std::cout << "OtfMtdfaAggProduct corpus: cases=" << cases
            << " conflict=" << conflict << " realizable=" << realizable
            << " unrealizable=" << unrealizable << " gate_failed=" << gate_failed
            << " merged_game_lost=" << merged_game_lost
            << " method31_realizable=" << method31_realizable
            << " bounded_inconclusive=" << bounded_inconclusive << std::endl;
  RecordProperty("conflict", conflict);
  RecordProperty("realizable", realizable);
  RecordProperty("unrealizable", unrealizable);
  RecordProperty("gate_failed", gate_failed);
  RecordProperty("merged_game_lost", merged_game_lost);
  RecordProperty("method31_realizable", method31_realizable);
  RecordProperty("bounded_inconclusive", bounded_inconclusive);
}

// BoundedTraceCheckGeneratedCorpus: the bounded trace check as an oracle on
// the generated corpus.  Every controller DfaProduct, MtdfaProduct,
// OtfMtdfaProduct and (when mona is found) NfaProduct synthesize is run through
// verify_controller and bounded_trace_check (budget 10^6); when
// verify_controller says UNSAFE its witness goes to replay_witness.  A
// disagreement fails the test; an inconclusive outcome does not, it is counted.
struct BoundedCorpusCounts {
  int controllers = 0;
  int bounded_pass = 0, bounded_fail = 0, bounded_inconclusive = 0;
  int replay_confirmed = 0, replay_refuted = 0, replay_inconclusive = 0;
  int disagreements = 0;
};

std::string DescribeStrategyForReplay(const Controller& controller) {
  std::ostringstream os;
  spot::print_hoa(os, controller.strategy);
  return os.str();
}

std::string DescribeBoundedPlay(const ltlf_ek::BoundedTraceResult& r) {
  std::ostringstream os;
  if (!r.play) return "(no play)";
  for (const auto& letter : *r.play) {
    os << "{";
    const char* sep = "";
    for (const std::string& a : letter) {
      os << sep << a;
      sep = ",";
    }
    os << "} ";
  }
  return os.str();
}

std::string DescribeWitness(const ltlf_ek::Witness& w, const spot::bdd_dict_ptr& dict) {
  std::ostringstream os;
  auto letters = [&](const std::vector<bdd>& v) {
    for (const bdd& l : v)
      os << canonical_text(spot::bdd_to_formula(l, dict)) << " ; ";
  };
  os << "prefix: ";
  letters(w.prefix);
  os << "cycle: ";
  letters(w.cycle);
  return os.str();
}

TEST(BoundedTraceCheckGeneratedCorpus, AgreesWithVerifyControllerOnEveryController) {
  constexpr std::size_t kBudget = 1000000;
  const CorpusConfig base = corpus_config_from_env();
  BoundedCorpusCounts counts;
  run_corpus(
      base, [&counts](const GeneratedCase& c, const CorpusConfig& cfg,
                      unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));
        DfaProduct dfa_method;
        MtdfaProduct mtdfa_method;
        OtfMtdfaProduct otf_method;
#ifdef MONA_FOUND
        NfaProduct nfa_method;
#endif
        const std::pair<const char*, ltlf_ek::Synthesis*> methods[] = {
            {"DfaProduct", &dfa_method},
            {"MtdfaProduct", &mtdfa_method},
            {"OtfMtdfaProduct", &otf_method},
#ifdef MONA_FOUND
            {"NfaProduct", &nfa_method},
#endif
        };
        for (const auto& [name, method] : methods) {
          const std::optional<Controller> ctrl =
              method->synthesize(c.phi, c.partition, c.t_in, c.t_out);
          if (!ctrl) continue;
          ++counts.controllers;
          const ltlf_ek::VerifyResult v =
              verify_controller(c.phi, c.partition, c.t_in, c.t_out, *ctrl);
          const ltlf_ek::BoundedTraceResult b = ltlf_ek::bounded_trace_check(
              c.phi, c.partition, c.t_in, c.t_out, *ctrl, kBudget);
          using ltlf_ek::BoundedOutcome;
          switch (b.outcome) {
            case BoundedOutcome::pass: ++counts.bounded_pass; break;
            case BoundedOutcome::fail: ++counts.bounded_fail; break;
            case BoundedOutcome::inconclusive:
              ++counts.bounded_inconclusive;
              break;
          }
          const std::string context =
              std::string("method=") + name + "\nphi=" + phi_os.str() +
              "\npartition=" + DescribeGeneratedPartition(c.partition) +
              "\ncontroller:\n" + DescribeStrategyForReplay(*ctrl) +
              "\nT_in: " + DescribeGeneratedTransducer(c.t_in) +
              "\nT_out: " + DescribeGeneratedTransducer(c.t_out) +
              "\nbounded play: " + DescribeBoundedPlay(b) + "\n" +
              DumpTinForReplay(c.t_in, c.partition) +
              DumpToutForReplay(c.t_out, c.partition);
          if (v.ok && b.outcome == BoundedOutcome::fail) {
            ++counts.disagreements;
            ADD_FAILURE() << "verify_controller ok but bounded_trace_check "
                             "fail\n" << context;
          }
          if (!v.ok) {
            const ltlf_ek::ReplayOutcome r = ltlf_ek::replay_witness(
                c.phi, c.partition, c.t_in, c.t_out, *ctrl, *v.counterexample,
                kBudget);
            const std::string wit =
                DescribeWitness(*v.counterexample, c.t_in.dict());
            switch (r) {
              case ltlf_ek::ReplayOutcome::confirmed:
                ++counts.replay_confirmed;
                break;
              case ltlf_ek::ReplayOutcome::inconclusive:
                ++counts.replay_inconclusive;
                break;
              case ltlf_ek::ReplayOutcome::refuted:
                ++counts.replay_refuted;
                ++counts.disagreements;
                ADD_FAILURE() << "replay_witness refuted verify_controller's "
                                 "witness\n" << context << "\nwitness: " << wit;
                break;
            }
            if (b.outcome == BoundedOutcome::pass) {
              ++counts.disagreements;
              ADD_FAILURE() << "verify_controller UNSAFE but "
                               "bounded_trace_check pass\n"
                            << context << "\nwitness: " << wit;
            }
          }
        }
      });
  std::ostringstream summary;
  summary << "BoundedTraceCheckGeneratedCorpus: controllers=" << counts.controllers
          << " bounded pass=" << counts.bounded_pass
          << " fail=" << counts.bounded_fail
          << " inconclusive=" << counts.bounded_inconclusive
          << " replays confirmed=" << counts.replay_confirmed
          << " inconclusive=" << counts.replay_inconclusive
          << " refuted=" << counts.replay_refuted;
  std::cout << summary.str() << std::endl;
  RecordProperty("controllers_checked", counts.controllers);
  RecordProperty("bounded_pass", counts.bounded_pass);
  RecordProperty("bounded_fail", counts.bounded_fail);
  RecordProperty("bounded_inconclusive", counts.bounded_inconclusive);
  RecordProperty("replays_confirmed", counts.replay_confirmed);
  RecordProperty("replays_inconclusive", counts.replay_inconclusive);
  RecordProperty("replays_refuted", counts.replay_refuted);
}

// --otf-solve over the generated corpus (docs/prd/otf-mtdfa-product.md
// Phase 2 green checkpoint): the fused solver and build-then-solve return the
// same verdict, expand no more states, hand back a controller the verifier
// accepts, and agree with Spot's backprop graph over the fully built product.
TEST(GeneratedCorpus, OtfSolveAgreesWithBuildThenSolve) {
  const CorpusConfig base = corpus_config_from_env();
  run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));
        const std::vector<const Transducer*> taus{&c.t_in, &c.t_out};
        const spot::bdd_dict_ptr dict = c.t_in.dict();

        std::size_t expanded = 0;
        const std::optional<Controller> on =
            ltlf_ek::otf_solve_fused(c.phi, taus, c.partition, dict, &expanded);
        OtfMtdfaProduct off_method;
        const std::optional<Controller> off =
            off_method.synthesize(c.phi, c.partition, c.t_in, c.t_out);
        const spot::mtdfa_ptr full =
            ltlf_ek::otf_product_to_mtdfa(c.phi, taus, c.partition, dict);

        EXPECT_EQ(on.has_value(), off.has_value());
        EXPECT_LE(expanded, full->num_roots());
        if (on.has_value())
          EXPECT_TRUE(
              verify_controller(c.phi, c.partition, c.t_in, c.t_out, *on).ok)
              << DumpTinForReplay(c.t_in, c.partition)
              << DumpToutForReplay(c.t_out, c.partition);

        bdd cube = bddtrue;
        std::set<std::string> controllable = c.partition.output_free;
        for (const std::string& n : c.partition.known()) controllable.insert(n);
        for (const std::string& n : controllable)
          cube &= bdd_ithvar(dict->varnum(spot::formula::ap(n)));
        full->set_controllable_variables(cube);
        const spot::backprop_graph g = spot::mtdfa_to_backprop(full, true);
        EXPECT_EQ(on.has_value(), g.is_determined(0) && g.winner(0));
      });
}

// --simplify-formula over the generated corpus: the verdict with the knob on
// equals the verdict with it off, for both solve paths, and a controller it
// yields passes the verifier.
TEST(GeneratedCorpus, SimplifyFormulaKeepsTheVerdict) {
  const CorpusConfig base = corpus_config_from_env();
  run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));
        for (const bool otf_solve : {false, true}) {
          OtfMtdfaProduct on(otf_solve, /*simplify_formula=*/true);
          OtfMtdfaProduct off(otf_solve);
          const auto a = on.synthesize(c.phi, c.partition, c.t_in, c.t_out);
          const auto b = off.synthesize(c.phi, c.partition, c.t_in, c.t_out);
          EXPECT_EQ(a.has_value(), b.has_value());
          if (a.has_value())
            EXPECT_TRUE(
                verify_controller(c.phi, c.partition, c.t_in, c.t_out, *a).ok)
                << DumpTinForReplay(c.t_in, c.partition)
                << DumpToutForReplay(c.t_out, c.partition);
        }
      });
}

// ---------------------------------------------------------------------------
// NfaProduct cross-method realizability oracle + metamorphic round-trip
// (docs/prd/nfa-product.md "Test oracles", Phase 2's green checkpoint): for
// every generated case, NfaProduct::synthesize and DfaProduct::synthesize
// must AGREE on realizability -- "the strongest Method-1 oracle and the
// reason NfaProduct is the baseline" -- and any NfaProduct controller
// returned must pass verify_controller on the same (phi, Tin, Tout,
// T_C), the same "every ...Product controller verifies" invariant already
// exercised for DfaProduct/MtdfaProduct in MetamorphicRoundTrip above.
// NfaProduct::synthesize shells out to mona via ltlf_to_nfa, so this test is
// MONA_FOUND-gated (unlike MetamorphicRoundTrip, which needs no mona) and
// kept as its own TEST rather than folded into MetamorphicRoundTrip, so a
// mona-less box still runs the DfaProduct/MtdfaProduct half unaffected.
// ---------------------------------------------------------------------------

TEST(GeneratedCorpus, NfaProductMatchesDfaProductAndMetamorphic) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); NfaProduct "
                  "needs it via ltlf_to_nfa";
#endif
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const OutputLabeledTransducer& t_out = c.t_out;

        DfaProduct dfa_method;
        NfaProduct nfa_method;
        const std::optional<Controller> a =
            dfa_method.synthesize(c.phi, c.partition, c.t_in, t_out);
        const std::optional<Controller> b =
            nfa_method.synthesize(c.phi, c.partition, c.t_in, t_out);

        EXPECT_EQ(a.has_value(), b.has_value())
            << "cross-method realizability disagreement: DfaProduct and "
               "NfaProduct disagree -- t_in for replay (see "
               "DumpTinForReplay):\n"
            << DumpTinForReplay(c.t_in, c.partition)
            << DumpToutForReplay(c.t_out, c.partition);

        if (b.has_value())
          EXPECT_TRUE(
              verify_controller(c.phi, c.partition, c.t_in, t_out, *b).ok)
              << "metamorphic round-trip failed: NfaProduct returned a "
                 "controller that verify_controller rejects -- t_in for "
                 "replay (see DumpTinForReplay):\n"
              << DumpTinForReplay(c.t_in, c.partition)
            << DumpToutForReplay(c.t_out, c.partition);
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

// ---------------------------------------------------------------------------
// Build-equivalence metamorphic oracle, generated-corpus half
// (docs/prd/symbolic-dfa-product.md "Test oracles" #2): for every generated
// (phi, partition, Tin), build_product_symbolic(...) must equal
// to_guard_map(build_product(...), alphabet) on the SAME (goal, taus, init)
// DfaProduct::synthesize itself would build (src/dfa_product.cpp) --
// identical reachable ProductState set, identical acc flag, BDD-equal
// per-<src,dst> guards.  This is the "same game" check, distinct from
// MetamorphicRoundTrip above (which checks "same verdict" via
// synthesize->verify_controller) and from GeneratedCorpusDifferential below
// (realizability against an external oracle) -- it never calls synthesize or
// solve_dfa, so it needs no controller and runs unconditionally realizable or
// not.  Library-only, so -- like MetamorphicRoundTrip -- a plain TEST, not
// gated on ltlfsynt, and driven by run_corpus for soak escalation.
//
// DescribeProductState / ExpectProductGuardsEqual duplicate
// tests/product_build_equivalence_test.cpp's dedicated-fixture helpers
// (this project's one-file-per-suite duplication norm, matching CliResult /
// ShellQuote above) rather than sharing them across translation units.
// ---------------------------------------------------------------------------

std::string DescribeProductState(const ProductState& s) {
  std::ostringstream os;
  os << "<goal=" << s.goal << ", taus=[";
  for (std::size_t i = 0; i < s.taus.size(); ++i) {
    if (i) os << ",";
    os << s.taus[i];
  }
  os << "]>";
  return os.str();
}

void ExpectProductGuardsEqual(const ProductGuards& symbolic,
                              const ProductGuards& reference) {
  ASSERT_EQ(symbolic.nodes.size(), reference.nodes.size())
      << "different number of reachable ProductStates between the symbolic "
         "and per-letter (reference) builds";
  for (const auto& [state, ref_entry] : reference.nodes) {
    SCOPED_TRACE("state " + DescribeProductState(state));
    ASSERT_TRUE(symbolic.nodes.count(state))
        << "symbolic build is missing a ProductState the reference build "
           "reached";
    const auto& [ref_acc, ref_guards] = ref_entry;
    const auto& [sym_acc, sym_guards] = symbolic.nodes.at(state);
    EXPECT_EQ(sym_acc, ref_acc) << "acc flag differs";
    ASSERT_EQ(sym_guards.size(), ref_guards.size())
        << "different number of outgoing destinations from this state";
    for (const auto& [dst, ref_guard] : ref_guards) {
      SCOPED_TRACE("dst " + DescribeProductState(dst));
      ASSERT_TRUE(sym_guards.count(dst))
          << "symbolic build is missing an edge to this destination";
      EXPECT_EQ(sym_guards.at(dst), ref_guard)
          << "guard BDD differs (BuDDy canonicalises, so == is semantic "
             "equality)";
    }
  }
}

TEST(GeneratedCorpus, BuildEquivalence) {
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const OutputLabeledTransducer& t_out = c.t_out;
        const std::vector<const Transducer*> taus{&c.t_in, &t_out};

        // Same (goal, taus, init) construction as DfaProduct::synthesize
        // (src/dfa_product.cpp): ltlf_to_dfa always returns a complete DFA,
        // so invariant 3 holds for every generated phi without a
        // hand-crafted goal.
        const spot::twa_graph_ptr goal = ltlf_to_dfa(c.phi, c.t_in.dict());
        const ProductState init{goal->get_init_state_number(),
                                {c.t_in.initial_state(), t_out.initial_state()}};

        const LetterAlphabet alphabet(c.partition, goal);
        const ProductGuards symbolic = build_product_symbolic(goal, taus, init);
        const std::map<ProductState, ltlf_ek::ProductNode> graph = build_product(
            goal, taus, init, alphabet, /*goal_must_be_complete=*/true);
        const ProductGuards reference = to_guard_map(graph, alphabet);

        ExpectProductGuardsEqual(symbolic, reference);
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

// Comma-joins an AP-name set for --inputs/--outputs (ek-synth) or the
// --ins=/--outs= form (ltlfsynt) -- both parse a plain comma-separated list
// (src/ltlf_ek_synth.cpp SplitCsv).  `sep` is "," for those and " " for the
// partition-file lines.
std::string JoinCsv(const std::set<std::string>& names,
                    const std::string& sep = ",") {
  std::string out;
  for (const std::string& name : names) {
    if (!out.empty()) out += sep;
    out += name;
  }
  return out;
}

// Differential (PRD "Test oracles" #2, Phase 3's green checkpoint): over the
// V = empty (all-free partition, psi_in = top) subset of the generated corpus
// whose width |I union O| <= 3 (PRD "Partition generation" "Differential
// width cap"), ltlf-ek-synth and `ltlfsynt --semantics=Mealy` must agree on
// the bare-phi REALIZABLE/UNREALIZABLE verdict -- no assumption reduction, so
// no verdict-flip guard (that concept only applies when psi_in != top).
// Random Tin is never fed here: this body only reads phi/partition off the
// generated case, matching the PRD's "differential body needs only phi +
// partition". Gated on ltlfsynt via LtlfsyntOracleTest (GTEST_SKIPs cleanly
// when it is absent, per "Edge cases").  Phase 2 (soak-mode PRD "The three
// bodies under soak"): driven by run_corpus; the width cap escalates too
// (config.diff_width_cap, clamped by the ladder to kCorpusDiffWidthSoakCap =
// 5), and the RunSubprocess timeout stays per-subprocess so a slow ltlfsynt
// is always a skip, never a failure, under soak.
//
// Extended by docs/prd/mtdfa-product.md "Test oracles" #1 (the differential
// line of the oracle's pseudocode, "EXPECT_EQ(b.has_value(),
// ltlfsynt_verdict(...))"): the SAME phi/partition are also driven through
// `--mtdfa-product`, and MtdfaProduct's verdict must agree with ltlfsynt too
// -- "the differential drives the binary as a subprocess, so it needs
// --mtdfa-product -- a Phase 1 dependency, not Phase 2."
TEST_F(LtlfsyntOracleTest, GeneratedCorpusDifferential) {
  const CorpusConfig base = corpus_config_from_env();
  std::size_t skipped = 0;
  const RunCorpusStats stats = run_corpus(
      base, [this, &skipped](const GeneratedCase& c, const CorpusConfig& cfg,
                             unsigned level, std::size_t i) {
        // V = empty subset only: an all-free partition (PRD "Behaviour",
        // differential item).
        if (!c.partition.input_known.empty() ||
            !c.partition.output_known.empty())
          return;
        // Differential width cap (soak-mode PRD "Configuration struct" /
        // "Escalation ladder"): was the literal `3`, now cfg.diff_width_cap
        // (defaulting to kCorpusDiffWidthCap = 3, ladder-clamped to
        // kCorpusDiffWidthSoakCap = 5 under soak).
        const std::size_t width =
            c.partition.input_free.size() + c.partition.output_free.size();
        if (width > cfg.diff_width_cap) return;

        std::ostringstream phi_os;
        phi_os << c.phi;
        const std::string phi_str = phi_os.str();
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_str +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        std::vector<std::string> ek_args = {
            "--dfa-product", "--formula=" + phi_str, "--inputs",
            JoinCsv(c.partition.input_free)};
        if (!c.partition.output_free.empty()) {
          ek_args.push_back("--outputs");
          ek_args.push_back(JoinCsv(c.partition.output_free));
        }
        ek_args.push_back("--realizable");

        std::vector<std::string> synt_args = {
            "--ins=" + JoinCsv(c.partition.input_free)};
        if (!c.partition.output_free.empty())
          synt_args.push_back("--outs=" + JoinCsv(c.partition.output_free));
        synt_args.push_back("--semantics=Mealy");
        synt_args.push_back("--realizability");
        synt_args.push_back("-f");
        synt_args.push_back(phi_str);

        bool ek_timed_out = false;
        const CliResult ek =
            RunEkSynth(ek_args, cfg.subprocess_timeout_secs, &ek_timed_out);
        if (ek_timed_out) {
          ++skipped;
          return;  // a slow subprocess is a skip, never a test failure.
        }
        bool synt_timed_out = false;
        const CliResult synt = RunLtlfsynt(
            synt_args, cfg.subprocess_timeout_secs, &synt_timed_out);
        if (synt_timed_out) {
          ++skipped;
          return;
        }

        // ParseEkSynthVerdict/ParseLtlfsyntVerdict ADD_FAILURE loudly (with
        // captured stderr) on any exit code/output outside the known verdict
        // contract, so a parse/usage error can never masquerade as a
        // verdict.
        const Verdict ek_verdict = ParseEkSynthVerdict(ek);
        const Verdict synt_verdict = ParseLtlfsyntVerdict(synt);
        EXPECT_EQ(IsRealizable(ek_verdict), IsRealizable(synt_verdict))
            << "generated-corpus differential disagreement for phi="
            << phi_str
            << ", partition=" << DescribeGeneratedPartition(c.partition);

        // MtdfaProduct half (docs/prd/mtdfa-product.md "Test oracles" #1):
        // same phi/partition, --mtdfa-product instead of --dfa-product,
        // compared against the SAME ltlfsynt verdict already computed above.
        std::vector<std::string> mtdfa_args = ek_args;
        mtdfa_args[0] = "--mtdfa-product";
        bool mtdfa_timed_out = false;
        const CliResult mtdfa_ek = RunEkSynth(
            mtdfa_args, cfg.subprocess_timeout_secs, &mtdfa_timed_out);
        if (mtdfa_timed_out) {
          ++skipped;
          return;
        }
        const Verdict mtdfa_verdict = ParseEkSynthVerdict(mtdfa_ek);
        EXPECT_EQ(IsRealizable(mtdfa_verdict), IsRealizable(synt_verdict))
            << "MtdfaProduct generated-corpus differential disagreement for "
               "phi="
            << phi_str
            << ", partition=" << DescribeGeneratedPartition(c.partition);

        // OtfMtdfaProduct half (docs/prd/otf-mtdfa-product.md "Test oracles",
        // Phase 1 green checkpoint: "corpus differential against ltlfsynt
        // passes"): same phi/partition, --otf-mtdfa-product instead of
        // --dfa-product, compared against the SAME ltlfsynt verdict already
        // computed above.
        std::vector<std::string> otf_args = ek_args;
        otf_args[0] = "--otf-mtdfa-product";
        bool otf_timed_out = false;
        const CliResult otf_ek = RunEkSynth(
            otf_args, cfg.subprocess_timeout_secs, &otf_timed_out);
        if (otf_timed_out) {
          ++skipped;
          return;
        }
        const Verdict otf_verdict = ParseEkSynthVerdict(otf_ek);
        EXPECT_EQ(IsRealizable(otf_verdict), IsRealizable(synt_verdict))
            << "OtfMtdfaProduct generated-corpus differential disagreement "
               "for phi="
            << phi_str
            << ", partition=" << DescribeGeneratedPartition(c.partition);

#ifdef MONA_FOUND
        // NfaProduct half (docs/prd/nfa-product.md "Test oracles": "the
        // existing GeneratedCorpusDifferential harness, adding the
        // --nfa-product method"): same phi/partition, --nfa-product instead
        // of --dfa-product, compared against the SAME ltlfsynt verdict
        // already computed above. Compiled out entirely (not just runtime-
        // skipped) when mona is absent on this box, so a mona-less box's
        // ek-synth --nfa-product invocation -- which would fail inside
        // ltlf_to_nfa -- is never attempted (PRD "Edge cases" "MONA
        // absent").
        std::vector<std::string> nfa_args = ek_args;
        nfa_args[0] = "--nfa-product";
        bool nfa_timed_out = false;
        const CliResult nfa_ek =
            RunEkSynth(nfa_args, cfg.subprocess_timeout_secs, &nfa_timed_out);
        if (nfa_timed_out) {
          ++skipped;
          return;
        }
        const Verdict nfa_verdict = ParseEkSynthVerdict(nfa_ek);
        EXPECT_EQ(IsRealizable(nfa_verdict), IsRealizable(synt_verdict))
            << "NfaProduct generated-corpus differential disagreement for "
               "phi="
            << phi_str
            << ", partition=" << DescribeGeneratedPartition(c.partition);
#endif
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
  RecordProperty("differential_skipped", static_cast<int>(skipped));
}

// ---------------------------------------------------------------------------
// Co-generated (T_in, psi_in) family: a known-knowledge differential.
//
// A free-form random T_in has no LTLf psi_in (a table can be a modular
// counter, regular but not star-free), and a random psi_in is rarely a total
// deterministic strategy.  The bounded-memory family has both views: Iknown_t
// is a total boolean function f of the window ifree_t .. ifree_{t-d}
// (ifree_{<0} = false).  One drawn parameter set (m free inputs, depth d,
// truth table of f) yields
//   * a table T_in whose state is the last d free-input letters, and
//   * psi_in, a safety formula in the guarded weak-X shape of
//     kPsiInDelayCorrected: for every assignment h of the window ahead of
//     position t, `G(h at t.. -> X^d (k <-> f(h)))`, plus the same implication
//     once per position s < d for the shorter prefixes.  Weak X makes the
//     implication vacuous where the window runs past the last position; X[!]
//     would instead force a continuation.
// so the two denote the same language by construction, and ltlfsynt can be
// fed `psi_in -> phi` against ltlf-ek-synth's known-input verdict.
// ---------------------------------------------------------------------------

constexpr int kCoGenOutputsMax = 2;          // |Ofree| in [1, this].
constexpr int kCoGenInputsMax = 2;           // |Ifree| in [1, this], out mode.

// Which transducers the co-generated case knows: T_in only ("in", the
// original family), T_out only, or both at once.
enum class CoGenMode { in, out, both };

const char* CoGenModeName(CoGenMode mode) {
  switch (mode) {
    case CoGenMode::in: return "in";
    case CoGenMode::out: return "out";
    case CoGenMode::both: return "both";
  }
  return "?";
}

// One co-generated pair, with the text of both views.  `tin_file`/`psi_in`
// are empty in out mode, `tout_file`/`psi_out` in in mode.
struct CoGeneratedPair {
  VariablePartition partition;
  std::string tin_file;
  std::string psi_in;
  std::string tout_file;
  std::string psi_out;
  std::string description;       // the T_in window, "" in out mode
  std::string out_description;   // the T_out window, "" in in mode
};

struct CoGeneratedCase {
  spot::formula phi;
  CoGeneratedPair pair;
};

std::string DescribeWindowSource(const WindowSource& src) {
  std::string d = std::string(WindowKindName(src.kind)) +
                  " m=" + std::to_string(src.free_inputs) +
                  " d=" + std::to_string(src.depth) + " f=";
  for (bool b : src.table) d += b ? '1' : '0';
  return d;
}

CoGeneratedCase GenerateOneCoGeneratedCase(std::mt19937& rng,
                                           const CorpusConfig& config,
                                           CoGenMode mode = CoGenMode::in) {
  const bool known_in = mode != CoGenMode::out;
  const bool known_out = mode != CoGenMode::in;
  WindowSource tin_src;
  int free_inputs;
  if (known_in) {
    tin_src = draw_window_source(rng);
    free_inputs = tin_src.free_inputs;
  } else {
    free_inputs = std::uniform_int_distribution<int>(1, kCoGenInputsMax)(rng);
  }
  std::set<std::string> ifree, ofree;
  for (int v = 0; v < free_inputs; ++v) ifree.insert(free_input_name(v));
  const int n_out =
      std::uniform_int_distribution<int>(1, kCoGenOutputsMax)(rng);
  for (int v = 0; v < n_out; ++v) ofree.insert("o" + std::to_string(v));

  VariablePartition partition;
  partition.input_free = ifree;
  if (known_in) partition.input_known = {"k"};
  partition.output_free = ofree;
  if (known_out) partition.output_known = {"x"};

  CoGeneratedPair pair;
  if (known_out) {
    // T_out reads Sigma0 = I u Ofree: the free inputs, k when T_in is known,
    // and the free outputs.
    std::vector<std::string> readable(ifree.begin(), ifree.end());
    if (known_in) readable.push_back("k");
    readable.insert(readable.end(), ofree.begin(), ofree.end());
    const WindowSource tout_src = draw_output_window_source(rng, readable);
    pair.tout_file = window_tout_file(tout_src);
    pair.psi_out = window_psi_out(tout_src);
    pair.out_description = DescribeWindowSource(tout_src);
  }
  spot::formula phi = strengthen_next(
      generate_random_formula(partition, rng, config), rng);
  if (known_in) {
    pair.tin_file = window_tin_file(tin_src);
    pair.psi_in = window_psi_in(tin_src);
    pair.description = DescribeWindowSource(tin_src);
  }
  pair.partition = std::move(partition);
  return {phi, std::move(pair)};
}

std::vector<CoGeneratedCase> BuildCoGeneratedCorpus(
    const CorpusConfig& config, CoGenMode mode = CoGenMode::in) {
  return BuildCorpus<CoGeneratedCase>(
      config, [mode](std::mt19937& rng, const CorpusConfig& c) {
        return GenerateOneCoGeneratedCase(rng, c, mode);
      });
}

TEST(CoGeneratedCorpus, EveryPairPassesTheFaithfulnessGuard) {
  const CorpusConfig base = corpus_config_from_env();
  const std::vector<CoGeneratedCase> corpus = BuildCoGeneratedCorpus(base);
  for (std::size_t i = 0; i < corpus.size(); ++i) {
    const CoGeneratedPair& p = corpus[i].pair;
    const GuardResult result =
        run_faithfulness_guard(p.tin_file, p.psi_in, p.partition, Role::t_in);
    EXPECT_TRUE(result.ok) << "case " << i << " (" << p.description
                           << "): " << result.detail
                           << "\npsi_in=" << p.psi_in;
  }
}

// True iff the table of `src` changes with source `v` at some window
// position, i.e. the pair really reads that signal.
bool TableDependsOnSource(const WindowSource& src, int v) {
  const int m = src.free_inputs;
  for (unsigned idx = 0; idx < src.table.size(); ++idx)
    for (int j = 0; j <= src.depth; ++j)
      if (src.table[idx] != src.table[idx ^ (1u << (j * m + v))]) return true;
  return false;
}

// The output-knowledge twin: 256 fixed-seed (T_out, psi_out) pairs over
// I u Ofree, out-only (readable = Ifree u Ofree) and with the known input k.
// The draw must read Ofree signals (the turn-order seam: Sigma0 of T_out
// contains Ofree), and with k some must read k --- counting only signals the
// table depends on.
void ExpectOutputWindowPairsPassTheGuard(bool with_k) {
  std::vector<std::string> readable = {"a0", "a1", "o0", "o1"};
  if (with_k) readable.push_back("k");
  VariablePartition partition;
  partition.input_free = {"a0", "a1"};
  if (with_k) partition.input_known = {"k"};
  partition.output_free = {"o0", "o1"};
  partition.output_known = {"x"};

  std::mt19937 rng(508);
  int reads_ofree = 0, reads_k = 0;
  for (int i = 0; i < 256; ++i) {
    const WindowSource src = draw_output_window_source(rng, readable);
    for (std::size_t v = 0; v < src.sources.size(); ++v) {
      if (!TableDependsOnSource(src, (int)v)) continue;
      const std::string& n = src.sources[v];
      if (partition.output_free.count(n)) ++reads_ofree;
      if (partition.input_known.count(n)) ++reads_k;
    }
    const GuardResult result =
        run_faithfulness_guard(window_tout_file(src), window_psi_out(src),
                               partition, Role::t_out);
    EXPECT_TRUE(result.ok)
        << "case " << i << " (" << WindowKindName(src.kind)
        << " d=" << src.depth << "): " << result.detail
        << "\npsi_out=" << window_psi_out(src);
  }
  EXPECT_GT(reads_ofree, 0);
  if (with_k) EXPECT_GT(reads_k, 0);
}

TEST(CoGeneratedCorpus, EveryOutOnlyOutputPairPassesTheFaithfulnessGuard) {
  ExpectOutputWindowPairsPassTheGuard(/*with_k=*/false);
}

TEST(CoGeneratedCorpus, EveryOutputPairWithKnownInputPassesTheFaithfulnessGuard) {
  ExpectOutputWindowPairsPassTheGuard(/*with_k=*/true);
}

TEST(CoGeneratedCorpus, SameSeedYieldsSamePairs) {
  CorpusConfig config = corpus_config_from_env();
  config.case_count = 16;
  const std::vector<CoGeneratedCase> a = BuildCoGeneratedCorpus(config);
  const std::vector<CoGeneratedCase> b = BuildCoGeneratedCorpus(config);
  for (std::size_t i = 0; i < a.size(); ++i) {
    EXPECT_EQ(canonical_text(a[i].phi), canonical_text(b[i].phi));
    EXPECT_EQ(a[i].pair.tin_file, b[i].pair.tin_file);
    EXPECT_EQ(a[i].pair.psi_in, b[i].pair.psi_in);
  }
}

// Bars from #29's split decision for the default 256-case in-mode corpus,
// which reaches 12-14 verdict-flip cases with none skipped: a generator change
// that makes most psi_in vacuous, or a corpus that mostly times out, must
// fail rather than pass quietly.
constexpr std::size_t kCoGenVerdictFlipFloor = 10;
constexpr std::size_t kCoGenSkippedCeiling = 8;
// Out mode, seed 510001, 256 cases: 19 T_out flips measured, none skipped;
// the floor is 75 %.
constexpr std::size_t kCoGenOutTOutFlipFloor = 14;
// Both mode, seed 510002, 512 cases: 40 T_out flips and 20 T_in flips
// measured, none skipped; each floor is 75 %.
constexpr std::size_t kCoGenBothTOutFlipFloor = 30;
constexpr std::size_t kCoGenBothTInFlipFloor = 15;

// The corpus config of one mode: the env overrides of corpus_config_from_env,
// under the mode's own fixed seed and default size.  in keeps kCorpusSeed and
// 256 cases; out and both draw from their own seeds.
CorpusConfig CoGenConfig(CoGenMode mode) {
  CorpusConfig config = corpus_config_from_env();
  const bool seed_set = std::getenv("LTLF_EK_CORPUS_SEED") != nullptr;
  const bool cases_set = std::getenv("LTLF_EK_CORPUS_CASES") != nullptr;
  if (!seed_set && mode == CoGenMode::out) config.seed = 510001;
  if (!seed_set && mode == CoGenMode::both) config.seed = 510002;
  if (!cases_set && mode == CoGenMode::both) config.case_count = 512;
  return config;
}

// The default corpus size of `mode`: the floors apply from there up.
std::size_t CoGenDefaultCaseCount(CoGenMode mode) {
  return mode == CoGenMode::both ? 512 : kCorpusCaseCount;
}

struct CoGenDifferentialResult {
  std::size_t verdict_flips = 0;  // in: T_in flips; out: T_out flips
  std::size_t t_out_flips = 0;    // both only
  std::size_t t_in_flips = 0;     // both only
  std::size_t skipped = 0;
  std::size_t cases = 0;
};

// Known-knowledge differential: ltlf-ek-synth under the co-generated
// transducers against ltlfsynt on
//   in:   psi_in -> phi
//   out:  phi & psi_out
//   both: psi_in -> (phi & psi_out)
// with --ins = I and --outs = Ofree u Oknown (x is controlled, never an
// adversarial input).  A case is a verdict flip when dropping a knowledge
// half changes the ltlfsynt verdict; the corpus must contain some, else the
// differential would pass vacuously.  Both mode counts the halves apart: a
// T_out flip is `psi_in -> phi` differing from the full formula, a T_in flip
// is `phi & psi_out` differing from it.
CoGenDifferentialResult RunCoGeneratedDifferential(
    CoGenMode mode,
    const std::function<CliResult(const std::vector<std::string>&, unsigned,
                                  bool*)>& run_ltlfsynt) {
  const CorpusConfig base = CoGenConfig(mode);
  const std::vector<CoGeneratedCase> corpus =
      BuildCoGeneratedCorpus(base, mode);
  CoGenDifferentialResult result;
  result.cases = corpus.size();
  const bool known_in = mode != CoGenMode::out;
  const bool known_out = mode != CoGenMode::in;
  for (std::size_t i = 0; i < corpus.size(); ++i) {
    const CoGeneratedCase& c = corpus[i];
    const VariablePartition& part = c.pair.partition;
    std::ostringstream phi_os;
    phi_os << c.phi;
    const std::string phi = phi_os.str();
    const std::string trace =
        "mode " + std::string(CoGenModeName(mode)) + ", case " +
        std::to_string(i) + " (seed " + std::to_string(base.seed) +
        "): phi=" + phi + ", T_in window: " +
        (known_in ? c.pair.description : "-") + ", T_out window: " +
        (known_out ? c.pair.out_description : "-") +
        ", psi_in=" + (known_in ? c.pair.psi_in : "-") +
        ", psi_out=" + (known_out ? c.pair.psi_out : "-");
    SCOPED_TRACE(trace);

    const ScopedTempFile part_file(
        "input_free: " + JoinCsv(part.input_free, " ") +
        "\ninput_known: " + JoinCsv(part.input_known, " ") +
        "\noutput_free: " + JoinCsv(part.output_free, " ") +
        "\noutput_known: " + JoinCsv(part.output_known, " ") + "\n");
    const ScopedTempFile tin_file(c.pair.tin_file);
    const ScopedTempFile tout_file(c.pair.tout_file);
    std::set<std::string> all_inputs = part.input_free;
    all_inputs.insert(part.input_known.begin(), part.input_known.end());
    std::set<std::string> all_outputs = part.output_free;
    all_outputs.insert(part.output_known.begin(), part.output_known.end());
    const std::string ins = JoinCsv(all_inputs);
    const std::string outs = JoinCsv(all_outputs);

    bool ek_timed_out = false;
    std::vector<std::pair<std::string, bool>> ek_verdicts;
    for (const std::string& method : kKnownKnowledgeMethods) {
      std::vector<std::string> args = {method, "--formula=" + phi,
                                       "--part-file", part_file.path()};
      if (known_in) {
        args.push_back("--known-input-transducer");
        args.push_back(tin_file.path());
      }
      if (known_out) {
        args.push_back("--known-output-transducer");
        args.push_back(tout_file.path());
      }
      args.push_back("--realizable");
      bool timed_out = false;
      const CliResult ek =
          RunEkSynth(args, base.subprocess_timeout_secs, &timed_out);
      if (timed_out) {
        ek_timed_out = true;
        break;
      }
      ek_verdicts.emplace_back(method, IsRealizable(ParseEkSynthVerdict(ek)));
    }

    bool any_timed_out = ek_timed_out;
    // ltlfsynt's verdict on `formula`; a timeout marks the case skipped.
    const auto synt_verdict = [&](const std::string& formula) {
      bool timed_out = false;
      const CliResult r = run_ltlfsynt(
          {"--ins=" + ins, "--outs=" + outs, "--semantics=Mealy",
           "--realizability", "-f", formula},
          base.subprocess_timeout_secs, &timed_out);
      if (timed_out) {
        any_timed_out = true;
        return false;
      }
      return IsRealizable(ParseLtlfsyntVerdict(r));
    };
    const std::string psi_in = "(" + c.pair.psi_in + ")";
    const std::string psi_out = "(" + c.pair.psi_out + ")";
    std::string full;
    switch (mode) {
      case CoGenMode::in: full = psi_in + " -> (" + phi + ")"; break;
      case CoGenMode::out: full = "(" + phi + ") & " + psi_out; break;
      case CoGenMode::both:
        full = psi_in + " -> ((" + phi + ") & " + psi_out + ")";
        break;
    }
    const bool full_verdict = synt_verdict(full);
    // The formula with psi_out dropped (T_out flip) / psi_in dropped (T_in).
    const bool without_out = known_out ? synt_verdict(
        known_in ? psi_in + " -> (" + phi + ")" : phi) : full_verdict;
    const bool without_in = mode == CoGenMode::both
        ? synt_verdict("(" + phi + ") & " + psi_out) : full_verdict;
    const bool bare = mode == CoGenMode::in ? synt_verdict(phi) : full_verdict;
    if (any_timed_out) {
      ++result.skipped;
      continue;
    }

    for (const auto& [method, ek_realizable] : ek_verdicts)
      EXPECT_EQ(ek_realizable, full_verdict)
          << "mode " << CoGenModeName(mode) << ", method " << method
          << ": co-generated known-knowledge differential disagreement";
    switch (mode) {
      case CoGenMode::in:
        if (bare != full_verdict) ++result.verdict_flips;
        break;
      case CoGenMode::out:
        if (without_out != full_verdict) ++result.verdict_flips;
        break;
      case CoGenMode::both:
        if (without_out != full_verdict) ++result.t_out_flips;
        if (without_in != full_verdict) ++result.t_in_flips;
        break;
    }
  }
  ::testing::Test::RecordProperty("differential_skipped",
                                  static_cast<int>(result.skipped));
  return result;
}

TEST_F(LtlfsyntOracleTest, CoGeneratedKnownKnowledgeDifferential) {
  const CoGenDifferentialResult r = RunCoGeneratedDifferential(CoGenMode::in, ltlfsynt_runner());
  RecordProperty("verdict_flips", static_cast<int>(r.verdict_flips));
  if (r.cases >= CoGenDefaultCaseCount(CoGenMode::in)) {
    EXPECT_GE(r.verdict_flips, kCoGenVerdictFlipFloor)
        << "too few verdict-flip co-generated cases: the differential is "
           "close to vacuous";
    EXPECT_LE(r.skipped, kCoGenSkippedCeiling)
        << "too many co-generated cases timed out: the differential is "
           "mostly unchecked";
  }
}

TEST_F(LtlfsyntOracleTest, CoGeneratedOutputKnowledgeDifferential) {
  const CoGenDifferentialResult r = RunCoGeneratedDifferential(CoGenMode::out, ltlfsynt_runner());
  RecordProperty("t_out_flips", static_cast<int>(r.verdict_flips));
  if (r.cases >= CoGenDefaultCaseCount(CoGenMode::out)) {
    EXPECT_GE(r.verdict_flips, kCoGenOutTOutFlipFloor)
        << "too few T_out flips: the output knowledge rarely matters";
    EXPECT_LE(r.skipped, kCoGenSkippedCeiling)
        << "too many co-generated cases timed out: the differential is "
           "mostly unchecked";
  }
}

TEST_F(LtlfsyntOracleTest, CoGeneratedBothTransducerDifferential) {
  const CoGenDifferentialResult r =
      RunCoGeneratedDifferential(CoGenMode::both, ltlfsynt_runner());
  RecordProperty("t_out_flips", static_cast<int>(r.t_out_flips));
  RecordProperty("t_in_flips", static_cast<int>(r.t_in_flips));
  if (r.cases >= CoGenDefaultCaseCount(CoGenMode::both)) {
    EXPECT_GE(r.t_out_flips, kCoGenBothTOutFlipFloor)
        << "too few T_out flips in both mode";
    EXPECT_GE(r.t_in_flips, kCoGenBothTInFlipFloor)
        << "too few T_in flips in both mode";
    EXPECT_LE(r.skipped, kCoGenSkippedCeiling)
        << "too many co-generated cases timed out: the differential is "
           "mostly unchecked";
  }
}

// ---------------------------------------------------------------------------
// Phase 2 checkpoint (docs/prd/ltlf-to-nfa.md "Implementation phases" Phase
// 2, "Test oracles"): L(past_ltlf_to_dfa(phi)) == reverse(L(phi)), verified
// two independent ways against the existing ltlf_to_dfa(phi) oracle -- exact
// determinize-and-compare (reverse the reference DFA's edges, determinize via
// spot::powerset, compare) and membership fuzz on random non-empty traces.
// GTEST_SKIP()s wholesale without `mona` (same policy as
// tests/mona_dfa_test.cpp's MonaDfaTest fixture): past_ltlf_to_dfa always
// shells out to it, so there is nothing to run on a clean box without it.
// ---------------------------------------------------------------------------

// Deterministic run from `dfa`'s initial state over `word` (a sequence of
// full-letter cubes); a letter with no matching out-edge (a partial
// automaton) rejects rather than throwing -- neither D nor the ltlf_to_dfa
// reference should ever be partial in practice (both are documented
// complete), but a membership check should report a mismatch, not crash, if
// that invariant is ever violated.
bool Accepts(const spot::twa_graph_ptr& dfa, const std::vector<bdd>& word) {
  unsigned s = dfa->get_init_state_number();
  for (const bdd& letter : word) {
    bool moved = false;
    for (const auto& e : dfa->out(s)) {
      if ((letter & e.cond) != bddfalse) {
        s = e.dst;
        moved = true;
        break;
      }
    }
    if (!moved) return false;
  }
  return dfa->state_is_accepting(s);
}

// A uniformly random full letter (independent fair coin per AP variable) --
// the membership fuzz's per-position draw.
bdd RandomLetter(const std::vector<int>& ap_vars, std::mt19937& rng) {
  std::bernoulli_distribution bit(0.5);
  bdd letter = bddtrue;
  for (int v : ap_vars) letter &= bit(rng) ? bdd_ithvar(v) : bdd_nithvar(v);
  return letter;
}

std::vector<bdd> RandomWord(const std::vector<int>& ap_vars, std::size_t length,
                            std::mt19937& rng) {
  std::vector<bdd> word;
  word.reserve(length);
  for (std::size_t t = 0; t < length; ++t) word.push_back(RandomLetter(ap_vars, rng));
  return word;
}

std::vector<int> ApVars(const spot::twa_graph_ptr& dfa) {
  std::vector<int> vars;
  for (const spot::formula& ap : dfa->ap())
    vars.push_back(dfa->register_ap(ap.ap_name()));
  return vars;
}

// Reverses `a`'s edges into an NFA R with L(R) = reverse(L(a)) -- the same
// generic construction as main.tex's alg:ltlftonfa:reverse (S160-169),
// applied here to the *reference* ltlf_to_dfa(phi) rather than to
// past_ltlf_to_dfa's D (which is Phase 3's production reverse_dfa_to_nfa, not
// yet landed): fresh initial state s_{R,0} reaching the v-predecessors of
// a's accepting states, F_R = {a's own initial state}, every other edge
// reversed.  R is nondeterministic and not completed (mirroring the PRD's
// "Reverse must not complete" invariant), and is determinized below via
// spot::tgba_powerset before comparison.
spot::twa_graph_ptr ReverseAutomaton(const spot::twa_graph_ptr& a) {
  auto r = spot::make_twa_graph(a->get_dict());
  for (const spot::formula& ap : a->ap()) r->register_ap(ap.ap_name());
  r->set_buchi();
  r->prop_state_acc(true);
  const unsigned n = a->num_states();
  r->new_states(n + 1);
  const unsigned fresh_init = n;
  r->set_init_state(fresh_init);
  const spot::acc_cond::mark_t kFinal = {0};
  const spot::acc_cond::mark_t kNone = {};
  const unsigned s0 = a->get_init_state_number();
  for (unsigned s = 0; s < n; ++s) {
    for (const auto& e : a->out(s)) {
      // Reversed edge e.dst --v--> s; its source (e.dst, post-reversal)
      // carries the final mark iff it is F_R = {s0} (state-based acceptance:
      // an edge's mark reflects whether its SOURCE state is accepting, same
      // convention as src/mona_dfa.cpp).
      r->new_edge(e.dst, s, e.cond, e.dst == s0 ? kFinal : kNone);
      // s_{R,0}'s out-edges reach the v-predecessors of a's accepting
      // states.
      if (a->state_is_accepting(e.dst))
        r->new_edge(fresh_init, s, e.cond, kNone);
    }
  }
  return r;
}

// Determinizes the nondeterministic `r` (spot::tgba_powerset, which ignores
// acceptance) and recomputes state-based acceptance from the power_map: a
// determinized state is accepting iff its constituent power-state contains
// `accepting_source_state` (R's F_R = {a's own initial state}, see
// ReverseAutomaton above).
//
// `r` is uncompleted (PRD invariant 3: Reverse must not complete), so a
// determinized state can be a genuine dead end (no outgoing edge at all) --
// e.g. the powerset image of {a's own initial state} alone, whenever nothing
// in `a` transitions back into its own init state.  spot::state_is_accepting
// (state-based acceptance) reads a state's acceptance off its *first
// outgoing edge's* mark, so an accepting dead-end state needs a defensive
// self-loop on bddfalse (never traversable, so it cannot affect the
// language) purely so that read has something to see; without it, a
// genuinely-accepting dead end would silently read back as non-accepting.
spot::twa_graph_ptr DeterminizeReversed(const spot::twa_graph_ptr& r,
                                        unsigned accepting_source_state) {
  spot::power_map pm;
  spot::twa_graph_ptr det = spot::tgba_powerset(r, pm);
  auto out = spot::make_twa_graph(det->get_dict());
  for (const spot::formula& ap : det->ap()) out->register_ap(ap.ap_name());
  out->set_buchi();
  out->prop_state_acc(true);
  out->new_states(det->num_states());
  out->set_init_state(det->get_init_state_number());
  const spot::acc_cond::mark_t kFinal = {0};
  const spot::acc_cond::mark_t kNone = {};
  for (unsigned s = 0; s < det->num_states(); ++s) {
    const bool acc = pm.states_of(s).count(accepting_source_state) > 0;
    bool added_edge = false;
    for (const auto& e : det->out(s)) {
      out->new_edge(s, e.dst, e.cond, acc ? kFinal : kNone);
      added_edge = true;
    }
    if (!added_edge && acc) out->new_edge(s, s, bddfalse, kFinal);
  }
  return out;
}

// Exact language equivalence of two deterministic finite-word (state-based
// acceptance) automata over the same bdd_dict: complete both (so every
// letter is defined everywhere, matching finite-word "missing transition =
// reject" semantics), then BFS the product of reachable state pairs -- since
// both sides are total, splitting on every (a-edge, b-edge) pair with a
// non-empty guard intersection exactly partitions the joint letter space, so
// this is exhaustive without enumerating concrete letters.
::testing::AssertionResult DfaLanguagesEqual(spot::twa_graph_ptr a,
                                             spot::twa_graph_ptr b) {
  spot::complete_here(a);
  spot::complete_here(b);
  std::set<std::pair<unsigned, unsigned>> visited;
  std::queue<std::pair<unsigned, unsigned>> worklist;
  const std::pair<unsigned, unsigned> start{a->get_init_state_number(),
                                            b->get_init_state_number()};
  visited.insert(start);
  worklist.push(start);
  while (!worklist.empty()) {
    const auto [sa, sb] = worklist.front();
    worklist.pop();
    if (a->state_is_accepting(sa) != b->state_is_accepting(sb))
      return ::testing::AssertionFailure()
             << "state pair (" << sa << "," << sb
             << ") disagrees on acceptance (a=" << a->state_is_accepting(sa)
             << ", b=" << b->state_is_accepting(sb) << ")";
    for (const auto& ea : a->out(sa)) {
      for (const auto& eb : b->out(sb)) {
        if ((ea.cond & eb.cond) == bddfalse) continue;
        const std::pair<unsigned, unsigned> next{ea.dst, eb.dst};
        if (visited.insert(next).second) worklist.push(next);
      }
    }
  }
  return ::testing::AssertionSuccess();
}

// Reverses+determinizes `reference` (ltlf_to_dfa(phi)) into the automaton D
// should be compared against for the P2 checkpoint (PRD "Test oracles" "P2
// checkpoint -- reverse-language equivalence").
spot::twa_graph_ptr ReverseAndDeterminize(const spot::twa_graph_ptr& reference) {
  const unsigned s0 = reference->get_init_state_number();
  return DeterminizeReversed(ReverseAutomaton(reference), s0);
}

TEST(GeneratedCorpus, PastLtlfToDfaReverseLanguageExact) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "past_ltlf_to_dfa reverse-language oracle";
#endif
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
        const spot::twa_graph_ptr d = past_ltlf_to_dfa(c.phi, dict);
        EXPECT_TRUE(spot::is_deterministic(d))
            << "past_ltlf_to_dfa returned a non-deterministic automaton";
        EXPECT_TRUE(spot::is_complete(d))
            << "past_ltlf_to_dfa returned an incomplete automaton";

        const spot::twa_graph_ptr reference = ltlf_to_dfa(c.phi, dict);
        const spot::twa_graph_ptr reversed_reference =
            ReverseAndDeterminize(reference);
        EXPECT_TRUE(DfaLanguagesEqual(d, reversed_reference))
            << "L(past_ltlf_to_dfa(phi)) != reverse(L(phi))";
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

TEST(GeneratedCorpus, PastLtlfToDfaReverseLanguageMembershipFuzz) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "past_ltlf_to_dfa reverse-language oracle";
#endif
  constexpr int kTracesPerCase = 6;
  constexpr std::size_t kMaxTraceLength = 6;
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
        const spot::twa_graph_ptr d = past_ltlf_to_dfa(c.phi, dict);
        const spot::twa_graph_ptr reference = ltlf_to_dfa(c.phi, dict);
        const std::vector<int> ap_vars = ApVars(reference);

        // Case-local std::mt19937, independent of Spot's global RNG (only
        // formula/AP generation touches that, per run_corpus's comment
        // above) -- deterministic given (cfg.seed, level, i).
        std::mt19937 word_rng(cfg.seed + 1000003u * level +
                              static_cast<unsigned>(i));
        std::uniform_int_distribution<std::size_t> len_dist(1, kMaxTraceLength);
        for (int t = 0; t < kTracesPerCase; ++t) {
          const std::vector<bdd> w =
              RandomWord(ap_vars, len_dist(word_rng), word_rng);
          std::vector<bdd> rev_w(w.rbegin(), w.rend());
          EXPECT_EQ(Accepts(d, w), Accepts(reference, rev_w))
              << "D.accepts(w) != ltlf_to_dfa(phi).accepts(reverse(w)) for a "
                 "length-" << w.size() << " trace";
        }
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

// PRD "Edge cases": phi=1 (tt) rejects the empty word but accepts every
// non-empty trace -- mirrored, D's language should be every non-empty word
// too (reverse of "everything" is "everything").
TEST(PastLtlfToDfa, TriviallyTrueRejectsEmptyAcceptsEveryNonEmptyWord) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "past_ltlf_to_dfa reverse-language oracle";
#endif
  auto dict = spot::make_bdd_dict();
  auto d = past_ltlf_to_dfa(spot::parse_formula("1"), dict);
  EXPECT_TRUE(spot::is_deterministic(d));
  EXPECT_TRUE(spot::is_complete(d));
  EXPECT_FALSE(d->state_is_accepting(d->get_init_state_number()))
      << "empty word (0 transitions from init) must be rejected";
  EXPECT_TRUE(Accepts(d, {bddtrue}));
  EXPECT_TRUE(Accepts(d, {bddtrue, bddtrue, bddtrue}));
}

// PRD "Edge cases": phi=0 (ff) has the empty language -- D must accept no
// word, of any length.
TEST(PastLtlfToDfa, TriviallyFalseHasEmptyLanguage) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "past_ltlf_to_dfa reverse-language oracle";
#endif
  auto dict = spot::make_bdd_dict();
  auto d = past_ltlf_to_dfa(spot::parse_formula("0"), dict);
  EXPECT_TRUE(spot::is_deterministic(d));
  EXPECT_TRUE(spot::is_complete(d));
  EXPECT_FALSE(Accepts(d, {bddtrue}));
  EXPECT_FALSE(Accepts(d, {bddtrue, bddtrue, bddtrue}));
}

// PRD "Edge cases": purely boolean phi (no temporal operator) constrains only
// the first position of the original trace -- i.e. the *last* position of
// the reversed trace D reads.  Verified against the independent
// ltlf_to_dfa(phi) oracle (exact equivalence), not by hand-computing D's
// language.
TEST(PastLtlfToDfa, PurelyBooleanPhiMatchesReversedReference) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "past_ltlf_to_dfa reverse-language oracle";
#endif
  for (const std::string& phi_str : {"a", "a & !b", "a | b", "!a"}) {
    SCOPED_TRACE("phi=" + phi_str);
    auto dict = spot::make_bdd_dict();
    const spot::formula phi = spot::parse_formula(phi_str);
    auto d = past_ltlf_to_dfa(phi, dict);
    EXPECT_TRUE(spot::is_deterministic(d));
    EXPECT_TRUE(spot::is_complete(d));
    const spot::twa_graph_ptr reference = ltlf_to_dfa(phi, dict);
    EXPECT_TRUE(DfaLanguagesEqual(d, ReverseAndDeterminize(reference)));
  }
}

// ---------------------------------------------------------------------------
// Phase 3 checkpoint (docs/prd/ltlf-to-nfa.md "Implementation phases" Phase
// 3, "Test oracles"): L(ltlf_to_nfa(phi)) == L(phi), verified against the
// independent ltlf_to_dfa(phi) oracle two ways -- exact determinize-and-
// compare (spot::powerset per the PRD's "Primary (P3)" oracle) and
// membership fuzz on random non-empty traces -- plus the PRD's "Structural
// free-riders": N over exactly phi's support (invariant 1). F_N is
// mathematically {s_{D,0}}, a single state, but purge_unreachable_states can
// legitimately drop it when D has no accepting state reachable back into
// N's fresh init (e.g. phi=0, whose D has no accepting state at all) -- so
// "at most one accepting state" is the invariant checked at corpus scale;
// tests/reverse_dfa_to_nfa_test.cpp separately confirms "exactly one" on
// hand-picked D's where s_{D,0} is known reachable. N is deliberately never
// asserted deterministic (or non-deterministic) either way here, per PRD
// invariant 3 ("not required"). GTEST_SKIP()s wholesale without `mona`
// (ltlf_to_nfa's past_ltlf_to_dfa half always shells out to it), same policy
// as the Phase 2 checkpoint tests above.
// ---------------------------------------------------------------------------

// Subset-construction membership for N (possibly nondeterministic, possibly
// partial per PRD invariant 3): tracks the set of states reachable on
// `word`, accepting iff any survivor is accepting. An empty survivor set (N
// got stuck -- expected, since Reverse deliberately does not complete N)
// rejects.
bool NfaAccepts(const spot::twa_graph_ptr& n, const std::vector<bdd>& word) {
  std::set<unsigned> current{n->get_init_state_number()};
  for (const bdd& v : word) {
    std::set<unsigned> next;
    for (unsigned s : current)
      for (const auto& e : n->out(s))
        if ((v & e.cond) != bddfalse) next.insert(e.dst);
    current = std::move(next);
    if (current.empty()) return false;
  }
  for (unsigned s : current)
    if (n->state_is_accepting(s)) return true;
  return false;
}

// Determinizes reverse_dfa_to_nfa's production N via spot::tgba_powerset
// (ignores acceptance) + power_map, recomputing state-based acceptance as
// "the determinized state's power-set contains an N-accepting original
// state" -- the standard subset-construction rule for NFA finite-word
// acceptance. Distinct from DeterminizeReversed above (specific to the
// un-reversed, test-local ReverseAutomaton helper and its single-accepting-
// source convention): N already carries its own internally-consistent
// state-based acceptance marks (every out-edge of an N-state shares one
// mark -- reverse_dfa_to_nfa.cpp's own invariant), so acceptance is read
// directly off n->state_is_accepting. Mirrors DeterminizeReversed's
// defensive bddfalse self-loop for a genuine accepting dead-end (a
// determinized state that is accepting but has no outgoing edge at all).
spot::twa_graph_ptr DeterminizeNfa(const spot::twa_graph_ptr& n) {
  spot::power_map pm;
  spot::twa_graph_ptr det = spot::tgba_powerset(n, pm);
  auto out = spot::make_twa_graph(det->get_dict());
  for (const spot::formula& ap : det->ap()) out->register_ap(ap.ap_name());
  out->set_buchi();
  out->prop_state_acc(true);
  out->new_states(det->num_states());
  out->set_init_state(det->get_init_state_number());
  const spot::acc_cond::mark_t kFinal = {0};
  const spot::acc_cond::mark_t kNone = {};
  for (unsigned s = 0; s < det->num_states(); ++s) {
    bool acc = false;
    for (unsigned orig : pm.states_of(s))
      if (n->state_is_accepting(orig)) {
        acc = true;
        break;
      }
    bool added_edge = false;
    for (const auto& e : det->out(s)) {
      out->new_edge(s, e.dst, e.cond, acc ? kFinal : kNone);
      added_edge = true;
    }
    if (!added_edge && acc) out->new_edge(s, s, bddfalse, kFinal);
  }
  return out;
}

unsigned NumAcceptingStatesNfa(const spot::twa_graph_ptr& g) {
  unsigned count = 0;
  for (unsigned s = 0; s < g->num_states(); ++s)
    if (g->state_is_accepting(s)) ++count;
  return count;
}

std::set<std::string> NfaApNames(const spot::twa_graph_ptr& g) {
  std::set<std::string> names;
  for (const spot::formula& ap : g->ap()) names.insert(ap.ap_name());
  return names;
}

TEST(GeneratedCorpus, LtlfToNfaLanguageExact) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "ltlf_to_nfa language oracle";
#endif
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
        const spot::twa_graph_ptr n = ltlf_to_nfa(c.phi, dict);

        // Structural free-riders (PRD "Test oracles" / invariants 1-3).
        EXPECT_EQ(NfaApNames(n), collect_aps(c.phi))
            << "N's alphabet is not exactly phi's support";
        EXPECT_LE(NumAcceptingStatesNfa(n), 1u)
            << "F_N has more than one accepting state";

        const spot::twa_graph_ptr reference = ltlf_to_dfa(c.phi, dict);
        const spot::twa_graph_ptr determinized_n = DeterminizeNfa(n);
        EXPECT_TRUE(DfaLanguagesEqual(determinized_n, reference))
            << "L(ltlf_to_nfa(phi)) != L(phi) (vs ltlf_to_dfa)";
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

TEST(GeneratedCorpus, LtlfToNfaLanguageMembershipFuzz) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "ltlf_to_nfa language oracle";
#endif
  constexpr int kTracesPerCase = 6;
  constexpr std::size_t kMaxTraceLength = 6;
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
        const spot::twa_graph_ptr n = ltlf_to_nfa(c.phi, dict);
        const spot::twa_graph_ptr reference = ltlf_to_dfa(c.phi, dict);
        const std::vector<int> ap_vars = ApVars(reference);

        // Case-local std::mt19937 (see PastLtlfToDfaReverseLanguageMembership
        // Fuzz above for the same idiom); a distinct multiplier from that
        // test's word_rng seeding so the two bodies do not draw identical
        // word streams for the same (cfg.seed, level, i).
        std::mt19937 word_rng(cfg.seed + 3000017u * level +
                              static_cast<unsigned>(i));
        std::uniform_int_distribution<std::size_t> len_dist(1, kMaxTraceLength);
        for (int t = 0; t < kTracesPerCase; ++t) {
          const std::vector<bdd> w =
              RandomWord(ap_vars, len_dist(word_rng), word_rng);
          EXPECT_EQ(NfaAccepts(n, w), Accepts(reference, w))
              << "N.accepts(w) != ltlf_to_dfa(phi).accepts(w) for a length-"
              << w.size() << " trace";
        }
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

// ---------------------------------------------------------------------------
// docs/prd/nfa-product.md Phase 1 checkpoint, "Test oracles" #1 (primary,
// MONA-gated): L(nfa_to_dfa(ltlf_to_nfa(phi))) == L(phi), verified against
// the SAME independent ltlf_to_dfa(phi) oracle and the SAME DfaLanguagesEqual
// equivalence mechanism the LtlfToNfaLanguage* checkpoint above already
// establishes for L(N)=L(phi) -- reused, not reinvented. nfa_to_dfa's output
// is already a genuine deterministic DFA (unlike N itself), so no
// power-set-based DeterminizeNfa detour is needed here: compare it directly.
// ---------------------------------------------------------------------------

TEST(GeneratedCorpus, NfaToDfaIsolatedDeterminizeOracle) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "nfa_to_dfa isolated determinize oracle";
#endif
  const CorpusConfig base = corpus_config_from_env();
  const RunCorpusStats stats = run_corpus(
      base, [](const GeneratedCase& c, const CorpusConfig& cfg,
               unsigned level, std::size_t i) {
        std::ostringstream phi_os;
        phi_os << c.phi;
        SCOPED_TRACE("case " + std::to_string(i) + ": phi=" + phi_os.str() +
                     ", partition=" + DescribeGeneratedPartition(c.partition) +
                     ", level=" + std::to_string(level) + " " +
                     DescribeCorpusConfig(cfg));

        const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
        const spot::twa_graph_ptr n = ltlf_to_nfa(c.phi, dict);
        const spot::twa_graph_ptr d = nfa_to_dfa(n);
        EXPECT_TRUE(spot::is_deterministic(d))
            << "nfa_to_dfa returned a non-deterministic automaton";

        const spot::twa_graph_ptr reference = ltlf_to_dfa(c.phi, dict);
        EXPECT_TRUE(DfaLanguagesEqual(d, reference))
            << "L(nfa_to_dfa(ltlf_to_nfa(phi))) != L(phi) (vs ltlf_to_dfa)";
      });
  RecordProperty("levels_reached", static_cast<int>(stats.levels_reached));
  RecordProperty("cases_run", static_cast<int>(stats.cases_run));
  RecordProperty("cases_skipped", static_cast<int>(stats.cases_skipped));
}

// Copies `d` with EVERY state's acceptance flipped (accepting <-> not) ---
// the same copy-and-remark idiom DeterminizeNfa/DeterminizeReversed above
// use, repurposed here to deliberately manufacture a broken determinization.
// Structure (states, edges, guards) is preserved exactly; only marks change.
spot::twa_graph_ptr BreakAcceptance(const spot::twa_graph_ptr& d) {
  spot::twa_graph_ptr out = spot::make_twa_graph(d->get_dict());
  for (const spot::formula& ap : d->ap()) out->register_ap(ap.ap_name());
  out->set_buchi();
  out->prop_state_acc(true);
  out->new_states(d->num_states());
  out->set_init_state(d->get_init_state_number());
  const spot::acc_cond::mark_t kFinal = {0};
  const spot::acc_cond::mark_t kNone = {};
  for (unsigned s = 0; s < d->num_states(); ++s) {
    const bool flipped_acc = !d->state_is_accepting(s);
    for (const auto& e : d->out(s))
      out->new_edge(s, e.dst, e.cond, flipped_acc ? kFinal : kNone);
  }
  return out;
}

// Negative control (PRD "Test oracles" #1, non-negotiable per the
// mtdfa-product Phase-0 lesson: a naive oracle can be silently
// non-discriminating). First a sanity check that the CORRECT determinization
// agrees with the reference (or the control below would be meaningless);
// then a deliberately broken determinization (every acceptance mark flipped)
// must be caught as NOT language-equal.
TEST(NfaToDfaIsolatedDeterminizeOracle, NegativeControlBrokenDeterminizationIsNotLanguageEqual) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "nfa_to_dfa isolated determinize oracle negative control";
#endif
  const spot::bdd_dict_ptr dict = spot::make_bdd_dict();
  const spot::formula phi = spot::parse_formula("a");
  const spot::twa_graph_ptr n = ltlf_to_nfa(phi, dict);
  const spot::twa_graph_ptr reference = ltlf_to_dfa(phi, dict);
  const spot::twa_graph_ptr d = nfa_to_dfa(n);

  ASSERT_TRUE(DfaLanguagesEqual(d, reference))
      << "sanity: the correct determinization must actually agree first, or "
         "the negative control below proves nothing";

  const spot::twa_graph_ptr broken = BreakAcceptance(d);
  EXPECT_FALSE(DfaLanguagesEqual(broken, reference))
      << "negative control: a deliberately broken determinization (every "
         "state's acceptance flipped) must be reported as NOT language-equal "
         "-- the oracle must actually discriminate, not just always pass";
}

// PRD "Edge cases": phi=1 (tt) rejects the empty word, accepts every
// non-empty trace -- N must reflect this (cross-check vs ltlf_to_dfa(1),
// which the existing DfaProduct tests already pin as non-empty-trace "1").
TEST(LtlfToNfa, TriviallyTrueRejectsEmptyAcceptsEveryNonEmptyWord) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "ltlf_to_nfa language oracle";
#endif
  auto dict = spot::make_bdd_dict();
  auto n = ltlf_to_nfa(spot::parse_formula("1"), dict);
  EXPECT_FALSE(NfaAccepts(n, {}));
  EXPECT_TRUE(NfaAccepts(n, {bddtrue}));
  EXPECT_TRUE(NfaAccepts(n, {bddtrue, bddtrue, bddtrue}));
}

// PRD "Edge cases": phi=0 (ff) has the empty language -- N accepts no word,
// of any length.
TEST(LtlfToNfa, TriviallyFalseHasEmptyLanguage) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "ltlf_to_nfa language oracle";
#endif
  auto dict = spot::make_bdd_dict();
  auto n = ltlf_to_nfa(spot::parse_formula("0"), dict);
  EXPECT_FALSE(NfaAccepts(n, {}));
  EXPECT_FALSE(NfaAccepts(n, {bddtrue}));
  EXPECT_FALSE(NfaAccepts(n, {bddtrue, bddtrue, bddtrue}));
}

// PRD "Edge cases": purely boolean phi (no temporal operator) constrains
// only the first position of a length-1-or-more trace. Verified against the
// independent ltlf_to_dfa(phi) oracle (exact equivalence via determinize +
// compare), not by hand-computing N's language.
TEST(LtlfToNfa, PurelyBooleanPhiMatchesReference) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); skipping the "
                  "ltlf_to_nfa language oracle";
#endif
  for (const std::string& phi_str : {"a", "a & !b", "a | b", "!a"}) {
    SCOPED_TRACE("phi=" + phi_str);
    auto dict = spot::make_bdd_dict();
    const spot::formula phi = spot::parse_formula(phi_str);
    auto n = ltlf_to_nfa(phi, dict);
    auto reference = ltlf_to_dfa(phi, dict);
    EXPECT_TRUE(DfaLanguagesEqual(DeterminizeNfa(n), reference));
  }
}

}  // namespace
