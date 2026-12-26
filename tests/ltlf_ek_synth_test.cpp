#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

#include <gtest/gtest.h>
#include <spot/parseaut/public.hh>
#include <spot/tl/parse.hh>
#include <spot/twa/bdddict.hh>

#include "ltlf_ek/cli.hpp"
#include "ltlf_ek/detail/util.hpp"
#include "ltlf_ek/dfa_product.hpp"
#include "ltlf_ek/output_labeled_transducer.hpp"
#include "ltlf_ek/synthesis.hpp"
#include "ltlf_ek/variables.hpp"
#include "ltlf_ek/verify_controller.hpp"

#ifndef LTLF_EK_SYNTH_BINARY
#error "LTLF_EK_SYNTH_BINARY must be defined by CMake (see CMakeLists.txt)"
#endif

// End-to-end / subprocess oracles for the `ltlf-ek-synth` executable
// (docs/prd/cli-wrapper.md "Test oracles", "Edge cases").  main() is a thin
// orchestration layer not linked into `unit_tests` (per the PRD's "Developer
// comments"), so it is exercised here as a subprocess.  The library-level
// pieces it wires together (parse_partition_file, trivial_transducer,
// make_synthesis_method) have direct unit fixtures in tests/cli_test.cpp.
namespace {

using ltlf_ek::DfaProduct;
using ltlf_ek::OutputLabeledTransducer;
using ltlf_ek::Role;
using ltlf_ek::trivial_transducer;
using ltlf_ek::VariablePartition;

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
    path_ = ltlf_ek::detail::temp_template("ltlf_ek_synth_test");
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

// Runs the built ltlf-ek-synth binary with `args` via a POSIX shell (so each
// stream can be redirected to its own temp file), returning its exit code,
// stdout, and stderr.
CliResult RunCli(const std::vector<std::string>& args) {
  ScopedTempFile out_capture, err_capture;
  std::ostringstream cmd;
  cmd << ShellQuote(LTLF_EK_SYNTH_BINARY);
  for (const auto& a : args) cmd << " " << ShellQuote(a);
  cmd << " >" << ShellQuote(out_capture.path()) << " 2>"
      << ShellQuote(err_capture.path());
  const int rc = std::system(cmd.str().c_str());

  CliResult result;
  result.exit_code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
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

// True iff `text` parses back as a well-formed Spot automaton (structural
// check on print_hoa's output, not a string comparison).
bool ParsesAsHoa(const std::string& text) {
  auto dict = spot::make_bdd_dict();
  spot::automaton_stream_parser parser(text.c_str(), "<cli-stdout>");
  spot::parsed_aut_ptr pa = parser.parse(dict);
  return pa && !pa->aborted && pa->errors.empty() && pa->aut != nullptr;
}

// ---------------------------------------------------------------------------
// Golden realizable output.
// ---------------------------------------------------------------------------

TEST(LtlfEkSynth, RealizableFormulaPrintsAParsableHoaControllerOnStdout) {
  const CliResult r = RunCli({"--dfa-product", "--formula=G(i -> o)",
                              "--inputs", "i", "--outputs", "o"});
  EXPECT_EQ(r.exit_code, 0);
  EXPECT_TRUE(ParsesAsHoa(r.stdout_text)) << r.stdout_text;
}

// Every WIRED method flag must survive ParseArgs and reach its method.  Wiring
// a flag takes TWO edits --- make_synthesis_method (src/cli.cpp) AND
// kMethodFlags (src/ltlf_ek_synth.cpp) --- and only the first is covered by the
// per-method make_synthesis_method tests, so a flag can be "wired" everywhere
// except the arg parser and still look green.  That is exactly how
// --mtnfa-product shipped unreachable (docs/prd/mtnfa-product.md domain-review
// finding D1); this test is the regression guard.  Kept as one loop so the next
// wired flag is a one-line addition.
// The MONA split is deliberate and required: only the NFA-route methods
// need mona (via ltlf_to_nfa), so gating the WHOLE loop on MONA_FOUND would
// make a mona-less build skip the guard entirely --- including for the three
// flags that need no mona, which is precisely when an unreachable-flag bug
// would ship unnoticed.
void ExpectMethodFlagReachesItsMethod(const std::string& flag) {
  SCOPED_TRACE(flag);
  const CliResult r = RunCli({flag, "--formula=G(i -> o)", "--inputs", "i",
                              "--outputs", "o", "--realizable"});
  EXPECT_EQ(r.stderr_text.find("unrecognised flag"), std::string::npos)
      << "flag missing from kMethodFlags (src/ltlf_ek_synth.cpp) --- adding it "
        "to make_synthesis_method alone is not enough";
  EXPECT_EQ(r.exit_code, 0) << "stderr: " << r.stderr_text;
  EXPECT_EQ(r.stdout_text, "REALIZABLE\n");
}

TEST(LtlfEkSynth, EveryWiredMonaFreeMethodFlagIsAcceptedEndToEnd) {
  for (const std::string& flag :
       {"--dfa-product", "--mtdfa-product", "--otf-mtdfa-product"})
    ExpectMethodFlagReachesItsMethod(flag);
}

// --otf-solve reaches OtfMtdfaProduct and keeps both verdicts.
TEST(LtlfEkSynth, OtfSolveFlagKeepsTheVerdictsOfOtfMtdfaProduct) {
  const CliResult yes = RunCli({"--otf-mtdfa-product", "--otf-solve",
                                "--formula=G(i -> o)", "--inputs", "i",
                                "--outputs", "o", "--realizable"});
  EXPECT_EQ(yes.exit_code, 0) << yes.stderr_text;
  EXPECT_EQ(yes.stdout_text, "REALIZABLE\n");
  const CliResult no = RunCli({"--otf-mtdfa-product", "--otf-solve",
                               "--formula=X[!] i", "--inputs", "i",
                               "--outputs", "o", "--realizable"});
  EXPECT_EQ(no.exit_code, 20) << no.stderr_text;
  EXPECT_EQ(no.stdout_text, "UNREALIZABLE\n");
}

// --simplify-formula reaches OtfMtdfaProduct and keeps both verdicts.
TEST(LtlfEkSynth, SimplifyFormulaFlagKeepsTheVerdictsOfOtfMtdfaProduct) {
  const CliResult yes = RunCli({"--otf-mtdfa-product", "--simplify-formula",
                                "--formula=G(i -> o)", "--inputs", "i",
                                "--outputs", "o", "--realizable"});
  EXPECT_EQ(yes.exit_code, 0) << yes.stderr_text;
  EXPECT_EQ(yes.stdout_text, "REALIZABLE\n");
  const CliResult no = RunCli({"--otf-mtdfa-product", "--otf-solve",
                               "--simplify-formula", "--formula=X[!] i",
                               "--inputs", "i", "--outputs", "o",
                               "--realizable"});
  EXPECT_EQ(no.exit_code, 20) << no.stderr_text;
  EXPECT_EQ(no.stdout_text, "UNREALIZABLE\n");
}

// --project-dependent-outputs reaches OtfMtdfaProduct; with no known output it
// changes nothing, so both verdicts stay.
TEST(LtlfEkSynth,
     ProjectDependentOutputsFlagKeepsTheVerdictsWithoutKnownOutputs) {
  const CliResult yes = RunCli({"--otf-mtdfa-product", "--otf-solve",
                                "--project-dependent-outputs",
                                "--formula=G(i -> o)", "--inputs", "i",
                                "--outputs", "o", "--realizable"});
  EXPECT_EQ(yes.exit_code, 0) << yes.stderr_text;
  EXPECT_EQ(yes.stdout_text, "REALIZABLE\n");
  const CliResult no = RunCli({"--otf-mtdfa-product",
                               "--project-dependent-outputs",
                               "--formula=X[!] i", "--inputs", "i",
                               "--outputs", "o", "--realizable"});
  EXPECT_EQ(no.exit_code, 20) << no.stderr_text;
  EXPECT_EQ(no.stdout_text, "UNREALIZABLE\n");
}

// The flag's old name is removed with no alias, so it is an unknown flag.
TEST(LtlfEkSynth, TheRemovedFixDependentOutputsFlagIsAnUnrecognisedFlag) {
  const CliResult r = RunCli({"--otf-mtdfa-product", "--fix-dependent-outputs",
                              "--formula=G(i -> o)", "--inputs", "i",
                              "--outputs", "o", "--realizable"});
  EXPECT_NE(r.exit_code, 0);
  EXPECT_NE(r.stderr_text.find("unrecognised flag: --fix-dependent-outputs"),
            std::string::npos)
      << r.stderr_text;
}

// The path the race takes: a known output with a Tout, the flag, and the
// controller verified against the formula.
TEST(LtlfEkSynth,
     ProjectDependentOutputsWithAKnownOutputTransducerYieldsAVerifiedController) {
  const ScopedTempFile part_file(
      "input_free: i\n"
      "input_known:\n"
      "output_free:\n"
      "output_known: o\n");
  const ScopedTempFile tout_file(
      "HOA: v1\n"
      "States: 1\n"
      "Start: 0\n"
      "AP: 2 \"i\" \"o\"\n"
      "acc-name: all\n"
      "Acceptance: 0 t\n"
      "--BODY--\n"
      "State: 0\n"
      "  [t] 0\n"
      "--END--\n"
      "%%LAMBDA\n"
      "state 0: o <-> i\n");
  const std::vector<std::string> base{
      "--otf-mtdfa-product", "--otf-solve", "--project-dependent-outputs",
      "--formula=G(o <-> i)", "--part-file", part_file.path(),
      "--known-output-transducer", tout_file.path()};
  std::vector<std::string> realizable = base;
  realizable.push_back("--realizable");
  const CliResult yes = RunCli(realizable);
  EXPECT_EQ(yes.exit_code, 0) << yes.stderr_text;
  EXPECT_EQ(yes.stdout_text, "REALIZABLE\n");
  std::vector<std::string> checked = base;
  checked.push_back("--model-check");
  const CliResult safe = RunCli(checked);
  EXPECT_EQ(safe.exit_code, 0) << safe.stderr_text;
  EXPECT_EQ(safe.stdout_text, "SAFE\n");
}

TEST(LtlfEkSynth, EveryWiredNfaRouteMethodFlagIsAcceptedEndToEnd) {
#ifndef MONA_FOUND
  GTEST_SKIP() << "mona not found (CMake find_program(mona)); the NFA-route "
                  "methods need it via ltlf_to_nfa";
#else
  for (const std::string& flag : {"--nfa-product", "--mtnfa-product"})
    ExpectMethodFlagReachesItsMethod(flag);
#endif
}

// ---------------------------------------------------------------------------
// Verdict codes (PRD "Behaviour" #6).
// ---------------------------------------------------------------------------

TEST(LtlfEkSynth, RealizableFlagPrintsRealizableVerdict) {
  const CliResult r = RunCli({"--dfa-product", "--formula=G(i -> o)",
                              "--inputs", "i", "--outputs", "o",
                              "--realizable"});
  EXPECT_EQ(r.exit_code, 0);
  EXPECT_EQ(r.stdout_text, "REALIZABLE\n");
}

// X[!] i on a free i is unrealizable (tests/dfa_product_test.cpp
// StrongNextOnFreeInputIsUnrealizable).
TEST(LtlfEkSynth, RealizableFlagPrintsUnrealizableVerdictOnStdout) {
  const CliResult r = RunCli({"--dfa-product", "--formula=X[!] i", "--inputs",
                              "i", "--outputs", "o", "--realizable"});
  EXPECT_EQ(r.exit_code, 20);
  EXPECT_EQ(r.stdout_text, "UNREALIZABLE\n");
}

TEST(LtlfEkSynth, DefaultModeUnrealizablePrintsToStderrNotStdout) {
  const CliResult r = RunCli(
      {"--dfa-product", "--formula=X[!] i", "--inputs", "i", "--outputs", "o"});
  EXPECT_EQ(r.exit_code, 20);
  EXPECT_TRUE(r.stdout_text.empty());
  EXPECT_EQ(r.stderr_text, "UNREALIZABLE\n");
}

// ---------------------------------------------------------------------------
// Exit-code matrix: usage errors -> 2 (PRD "Edge cases").
// ---------------------------------------------------------------------------

TEST(LtlfEkSynthExitCodes, NoMethodFlagIsUsageError) {
  EXPECT_EQ(RunCli({"--formula=1", "--inputs", "i"}).exit_code, 2);
}

TEST(LtlfEkSynthExitCodes, TwoMethodFlagsIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--nfa-product", "--formula=1",
                    "--inputs", "i"})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, MissingFormulaIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--inputs", "i"}).exit_code, 2);
}

TEST(LtlfEkSynthExitCodes, BothPartitionSourcesIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--inputs", "i",
                    "--part-file", "/nonexistent/does-not-matter.partfile"})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, NeitherPartitionSourceIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1"}).exit_code, 2);
}

TEST(LtlfEkSynthExitCodes, OverlappingInputsOutputsIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--inputs", "i",
                    "--outputs", "i"})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, MalformedFormulaIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=G(i ->", "--inputs", "i",
                    "--outputs", "o"})
                .exit_code,
            2);
}

// z is neither an input nor an output; DfaProduct::synthesize rejects it
// (dfa_product_test.cpp ThrowsOnFormulaApOutsideInputsOutputs), surfaced by
// the CLI as a usage error.
TEST(LtlfEkSynthExitCodes, FormulaApOutsideInputsOutputsIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=z", "--inputs", "i",
                    "--outputs", "o"})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, TransducerFlagGivenButKnownSetEmptyIsUsageError) {
  // --inputs/--outputs shorthand always makes V = ∅; supplying a known-input
  // transducer flag on top of that is ambiguous (the file need not even
  // exist --- validation rejects the flag combination first).
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--inputs", "i",
                    "--outputs", "o", "--known-input-transducer",
                    "/nonexistent/does-not-matter.hoa"})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, KnownSetNonEmptyMissingTransducerFlagIsUsageError) {
  const ScopedTempFile part_file(
      "input_free:\n"
      "input_known: i\n"
      "output_free: o\n"
      "output_known:\n");
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--part-file",
                    part_file.path()})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, MalformedPartFileIsUsageError) {
  const ScopedTempFile part_file("not_a_real_key: a\n");
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--part-file",
                    part_file.path()})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, CannotOpenPartFileIsUsageError) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--part-file",
                    "/nonexistent/path/to/nothing.partfile"})
                .exit_code,
            2);
}

TEST(LtlfEkSynthExitCodes, MalformedTransducerFileIsUsageError) {
  const ScopedTempFile part_file(
      "input_free:\n"
      "input_known: i\n"
      "output_free: o\n"
      "output_known:\n");
  const ScopedTempFile transducer_file("not a valid automaton\n--END--\n");
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--part-file",
                    part_file.path(), "--known-input-transducer",
                    transducer_file.path()})
                .exit_code,
            2);
}

// A partial T_out file parses; the totality check rejects it at solve entry,
// for a method and for --model-check alike, exit 2 naming the transducer.
TEST(LtlfEkSynthExitCodes, PartialKnownTransducerFileIsRejectedAtSolveEntry) {
  const ScopedTempFile part_file(
      "input_free: i\n"
      "input_known:\n"
      "output_free:\n"
      "output_known: o\n");
  const ScopedTempFile tout_file(
      "HOA: v1\n"
      "States: 1\n"
      "Start: 0\n"
      "AP: 2 \"i\" \"o\"\n"
      "acc-name: all\n"
      "Acceptance: 0 t\n"
      "--BODY--\n"
      "State: 0\n"
      "  [0] 0\n"
      "--END--\n"
      "%%LAMBDA\n"
      "state 0: o <-> i\n");
  for (const bool model_check : {false, true}) {
    std::vector<std::string> args{"--dfa-product", "--formula=G(o <-> i)",
                                  "--part-file", part_file.path(),
                                  "--known-output-transducer", tout_file.path()};
    if (model_check) args.push_back("--model-check");
    const CliResult r = RunCli(args);
    EXPECT_EQ(r.exit_code, 2) << r.stderr_text;
    EXPECT_NE(r.stderr_text.find("T_out is partial"), std::string::npos)
        << r.stderr_text;
  }
}

// --- --otf-mtdfa-agg-product (Method 3.2) and the UNKNOWN answer -------------

// T_in of the echo fixture (tests/otf_mtdfa_agg_product_test.cpp): reads a at
// step 0 and announces k at step 2 equal to it.
const char kEchoPartFile[] =
    "input_free: a\n"
    "input_known: k\n"
    "output_free: o\n"
    "output_known:\n";
const char kEchoTin[] =
    "HOA: v1\n"
    "States: 5\n"
    "Start: 0\n"
    "AP: 3 \"a\" \"k\" \"o\"\n"
    "acc-name: all\n"
    "Acceptance: 0 t\n"
    "--BODY--\n"
    "State: 0\n  [0] 1\n  [!0] 2\n"
    "State: 1\n  [t] 3\n"
    "State: 2\n  [t] 4\n"
    "State: 3\n  [t] 3\n"
    "State: 4\n  [t] 4\n"
    "--END--\n"
    "%%LAMBDA\n"
    "state 0: !k\nstate 1: !k\nstate 2: !k\nstate 3: k\nstate 4: !k\n";
// A conflict whose merged game is won but whose controller verify rejects.
const char kEchoUnknownPhi[] = "X[!](X[!]true & (o <-> X[!]k))";

CliResult RunEchoAgg(const std::string& phi, bool realizable,
                     bool model_check = false) {
  const ScopedTempFile part(kEchoPartFile);
  const ScopedTempFile tin(kEchoTin);
  std::vector<std::string> args{"--otf-mtdfa-agg-product", "--formula=" + phi,
                                "--part-file", part.path(),
                                "--known-input-transducer", tin.path()};
  if (realizable) args.push_back("--realizable");
  if (model_check) args.push_back("--model-check");
  return RunCli(args);
}

TEST(LtlfEkSynth, OtfMtdfaAggProductFlagIsAcceptedEndToEnd) {
  ExpectMethodFlagReachesItsMethod("--otf-mtdfa-agg-product");
}

// The echo T_in makes k at step 2 equal a at step 0, so a free input a forces
// k and the goal "a -> !k at step 2" is lost only through the knowledge.
const char kEchoKnowledgeUnrealizablePhi[] = "a -> X[!]X[!]!k";

TEST(LtlfEkSynth, OtfMtdfaAggProductUnrealizableExitsTwenty) {
  const CliResult r =
      RunEchoAgg(kEchoKnowledgeUnrealizablePhi, /*realizable=*/true);
  EXPECT_EQ(r.exit_code, 20) << r.stderr_text;
  EXPECT_EQ(r.stdout_text, "UNREALIZABLE\n");
}

TEST(LtlfEkSynth, OtfMtdfaAggProductModelCheckOfAnUnrealizableGoalExitsTwenty) {
  const CliResult r = RunEchoAgg(kEchoKnowledgeUnrealizablePhi,
                                 /*realizable=*/false, /*model_check=*/true);
  EXPECT_EQ(r.exit_code, 20) << r.stderr_text;
  EXPECT_EQ(r.stdout_text, "");
  EXPECT_NE(r.stderr_text.find("UNREALIZABLE"), std::string::npos);
}

TEST(LtlfEkSynth, OtfMtdfaAggProductUnknownExitsThirtyWithTheReasonOnStderr) {
  const CliResult on_stdout = RunEchoAgg(kEchoUnknownPhi, /*realizable=*/true);
  EXPECT_EQ(on_stdout.exit_code, 30) << on_stdout.stderr_text;
  EXPECT_EQ(on_stdout.stdout_text, "UNKNOWN\n");
  EXPECT_NE(on_stdout.stderr_text.find("verify_controller"), std::string::npos);

  const CliResult on_stderr = RunEchoAgg(kEchoUnknownPhi, /*realizable=*/false);
  EXPECT_EQ(on_stderr.exit_code, 30);
  EXPECT_EQ(on_stderr.stdout_text, "");
  EXPECT_NE(on_stderr.stderr_text.find("UNKNOWN\n"), std::string::npos);
  EXPECT_NE(on_stderr.stderr_text.find("verify_controller"), std::string::npos);
}

TEST(LtlfEkSynth, OtfMtdfaAggProductModelCheckOfARealizableGoalIsSafe) {
  const CliResult r = RunEchoAgg("a -> X[!] true", /*realizable=*/false, /*model_check=*/true);
  EXPECT_EQ(r.exit_code, 0) << r.stderr_text;
  EXPECT_NE(r.stdout_text.find("SAFE"), std::string::npos);
}

TEST(LtlfEkSynth, OtfMtdfaAggProductModelCheckOfAnUnknownGoalExitsThirty) {
  const CliResult r = RunEchoAgg(kEchoUnknownPhi, /*realizable=*/false,
                                  /*model_check=*/true);
  EXPECT_EQ(r.exit_code, 30) << r.stderr_text;
  EXPECT_EQ(r.stdout_text, "");
  EXPECT_NE(r.stderr_text.find("UNKNOWN"), std::string::npos);
}

TEST(LtlfEkSynth, OtfMtdfaAggProductIgnoresTheKnobsOfOtherMethods) {
  const ScopedTempFile part(kEchoPartFile);
  const ScopedTempFile tin(kEchoTin);
  const CliResult r = RunCli(
      {"--otf-mtdfa-agg-product", "--formula=a -> X[!] true", "--part-file",
       part.path(), "--known-input-transducer", tin.path(), "--otf-solve",
       "--simplify-formula", "--project-dependent-outputs", "--minimize-mtdfa",
       "--realizable"});
  EXPECT_EQ(r.exit_code, 0) << r.stderr_text;
  EXPECT_EQ(r.stdout_text, "REALIZABLE\n");
}

// --- not-yet-implemented deferrals -> exit 1 --------------------------------

TEST(LtlfEkSynthExitCodes, UnwiredMethodFlagExitsOne) {
  const CliResult r = RunCli({"--otf-dfa-product", "--formula=1", "--inputs",
                              "i", "--outputs", "o"});
  EXPECT_EQ(r.exit_code, 1);
  EXPECT_NE(r.stderr_text.find("not yet implemented"), std::string::npos);
}

// --model-check self-check (no --controller): the wired method synthesizes a
// controller for the trivially-realizable goal, then verify_controller reports
// SAFE / exit 0 (docs/prd/controller-verifier.md "CLI --model-check wiring").
TEST(LtlfEkSynthExitCodes, ModelCheckSelfCheckOfRealizableGoalIsSafe) {
  const CliResult r = RunCli({"--dfa-product", "--model-check",
                              "--formula=1", "--inputs", "i", "--outputs",
                              "o"});
  EXPECT_EQ(r.exit_code, 0);
  EXPECT_NE(r.stdout_text.find("SAFE"), std::string::npos);
}

// --model-check with an explicit --controller short-circuits before method
// dispatch (docs/prd/controller-verifier.md "CLI --model-check wiring"): the
// unwired --otf-dfa-product is never even constructed, so no "not yet
// implemented" deferral is emitted and the given artifact is verified
// directly (SAFE here).
TEST(LtlfEkSynthExitCodes, ModelCheckControllerShortCircuitsUnwiredMethod) {
  // Role::t_c artifact (Sigma0 = I = {i}, Sigma1 = Ofree = {o}): a total
  // controller for the trivially-true goal `1` (any non-empty trace stops).
  ScopedTempFile controller(
      "HOA: v1\n"
      "States: 1\n"
      "Start: 0\n"
      "AP: 2 \"i\" \"o\"\n"
      "acc-name: all\n"
      "Acceptance: 0 t\n"
      "--BODY--\n"
      "State: 0\n"
      "  [t] 0\n"
      "--END--\n"
      "\n"
      "%%LAMBDA\n"
      "state 0: o\n");
  const CliResult r = RunCli({"--otf-dfa-product", "--model-check",
                              "--controller", controller.path(), "--formula=1",
                              "--inputs", "i", "--outputs", "o"});
  EXPECT_EQ(r.exit_code, 0);
  EXPECT_NE(r.stdout_text.find("SAFE"), std::string::npos);
  EXPECT_EQ(r.stderr_text.find("not yet implemented"), std::string::npos);
}

// --- Oracle #6 extensions (docs/prd/controller-verifier.md "Test oracles"):
// SAFE self-check agreeing with the library; a hand-broken UNSAFE
// --controller artifact + witness; a malformed --controller file. ---------

// Self-check SAFE verdict must agree with calling the library
// verify_controller directly on the same DfaProduct-synthesized controller
// (extends CliVerdictMatchesDirectDfaProductAcrossFormulas to --model-check).
bool DirectSelfCheckSafe(const std::string& phi) {
  auto dict = spot::make_bdd_dict();
  const VariablePartition part =
      VariablePartition::split({"i"}, {"o"}, /*governed=*/{});
  const OutputLabeledTransducer t_in =
      trivial_transducer(part, Role::t_in, dict);
  const OutputLabeledTransducer t_out =
      trivial_transducer(part, Role::t_out, dict);
  DfaProduct method;
  const auto controller =
      method.synthesize(spot::parse_formula(phi), part, t_in, t_out);
  if (!controller) return false;
  return ltlf_ek::verify_controller(spot::parse_formula(phi), part, t_in,
                                    t_out, *controller)
      .ok;
}

TEST(LtlfEkSynth, ModelCheckSelfCheckSafeVerdictAgreesWithLibrary) {
  const std::vector<std::string> phis = {"G(i -> o)", "o", "X[!] o"};
  for (const auto& phi : phis) {
    SCOPED_TRACE(phi);
    const CliResult r = RunCli({"--dfa-product", "--model-check",
                                "--formula=" + phi, "--inputs", "i",
                                "--outputs", "o"});
    ASSERT_EQ(r.exit_code, 0) << r.stderr_text;
    EXPECT_NE(r.stdout_text.find("SAFE"), std::string::npos);
    EXPECT_TRUE(DirectSelfCheckSafe(phi));
  }
}

// A --controller artifact that always drives o false can never satisfy
// F(o) --- UNSAFE, exit 20, with a printed witness (docs/prd/
// controller-verifier.md "CLI --model-check wiring"; the always-false o
// %%LAMBDA fixture was verified this session as a valid UNSAFE lasso case).
TEST(LtlfEkSynthExitCodes, ModelCheckHandBrokenControllerIsUnsafeWithWitness) {
  const ScopedTempFile controller(
      "HOA: v1\n"
      "States: 1\n"
      "Start: 0\n"
      "AP: 1 \"o\"\n"
      "acc-name: all\n"
      "Acceptance: 0 t\n"
      "--BODY--\n"
      "State: 0\n"
      "  [t] 0\n"
      "--END--\n"
      "\n"
      "%%LAMBDA\n"
      "state 0: !o\n");
  const CliResult r = RunCli({"--otf-dfa-product", "--model-check",
                              "--controller", controller.path(),
                              "--formula=F(o)", "--outputs", "o"});
  EXPECT_EQ(r.exit_code, 20);
  EXPECT_NE(r.stdout_text.find("UNSAFE"), std::string::npos);
  EXPECT_NE(r.stdout_text.find("prefix:"), std::string::npos);
  EXPECT_NE(r.stdout_text.find("cycle:"), std::string::npos);
}

// A --controller file that fails to parse (Role::t_c) is a usage error
// (PRD "CLI --model-check wiring": "--controller file that fails to parse ->
// usage class, exit 2"), mirroring MalformedTransducerFileIsUsageError.
TEST(LtlfEkSynthExitCodes, ModelCheckMalformedControllerFileIsUsageError) {
  const ScopedTempFile bad_controller("not a valid automaton\n--END--\n");
  const CliResult r = RunCli({"--dfa-product", "--model-check", "--controller",
                              bad_controller.path(), "--formula=1", "--inputs",
                              "i", "--outputs", "o"});
  EXPECT_EQ(r.exit_code, 2);
}

// ---------------------------------------------------------------------------
// Empty outputs (PRD "Edge cases": legal, no system moves).
// ---------------------------------------------------------------------------

TEST(LtlfEkSynth, EmptyOutputsShorthandTriviallyTruePhiIsRealizable) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=1", "--inputs", "i"})
                .exit_code,
            0);
}

TEST(LtlfEkSynth, EmptyOutputsShorthandFreeInputGoalIsUnrealizable) {
  EXPECT_EQ(RunCli({"--dfa-product", "--formula=i", "--inputs", "i"})
                .exit_code,
            20);
}

// ---------------------------------------------------------------------------
// Known-transducer path (PRD "Test oracles": hand-computed expectation).
// Mirrors tests/dfa_product_test.cpp KnowledgeTurnsUnrealizableIntoRealizable:
// phi ties o at step 0 to the input at step 1; free i loses, i known (T_in
// always committing i) wins.
// ---------------------------------------------------------------------------

TEST(LtlfEkSynth, FreeIGoalIsUnrealizable) {
  const std::string phi = "X[!] 1 & (o <-> X i)";
  const CliResult r = RunCli({"--dfa-product", "--formula=" + phi, "--inputs",
                              "i", "--outputs", "o", "--realizable"});
  EXPECT_EQ(r.exit_code, 20);
}

TEST(LtlfEkSynth, KnownInputTransducerTurnsUnrealizableIntoRealizable) {
  const std::string phi = "X[!] 1 & (o <-> X i)";
  const ScopedTempFile part_file(
      "input_free:\n"
      "input_known: i\n"
      "output_free: o\n"
      "output_known:\n");
  // T_in: single state, delta self-loops, lambda always commits i (Sigma0 =
  // Ifree = ∅, Sigma1 = Iknown = {i}) --- the file's analogue of
  // dfa_product_test.cpp's TinAlwaysI.
  const ScopedTempFile transducer_file(
      "HOA: v1\n"
      "States: 1\n"
      "Start: 0\n"
      "AP: 1 \"i\"\n"
      "acc-name: all\n"
      "Acceptance: 0 t\n"
      "--BODY--\n"
      "State: 0\n"
      "  [t] 0\n"
      "--END--\n"
      "%%LAMBDA\n"
      "state 0: i\n");
  const CliResult r =
      RunCli({"--dfa-product", "--formula=" + phi, "--part-file",
              part_file.path(), "--known-input-transducer",
              transducer_file.path(), "--realizable"});
  EXPECT_EQ(r.exit_code, 0);
  EXPECT_EQ(r.stdout_text, "REALIZABLE\n");
}

// ---------------------------------------------------------------------------
// Cross-check vs the library (PRD "Test oracles"): the CLI adds no semantics,
// so its verdict over the empty-V shorthand must match DfaProduct::synthesize
// invoked directly with Trivial transducers on the same formulas.
// ---------------------------------------------------------------------------

bool DirectDfaProductRealizable(const std::string& phi) {
  auto dict = spot::make_bdd_dict();
  const VariablePartition part =
      VariablePartition::split({"i"}, {"o"}, /*governed=*/{});
  const OutputLabeledTransducer t_in =
      trivial_transducer(part, Role::t_in, dict);
  const OutputLabeledTransducer t_out =
      trivial_transducer(part, Role::t_out, dict);
  DfaProduct method;
  return method.synthesize(spot::parse_formula(phi), part, t_in, t_out)
      .has_value();
}

TEST(LtlfEkSynth, CliVerdictMatchesDirectDfaProductAcrossFormulas) {
  const std::vector<std::string> phis = {"o",   "0",         "1",
                                         "i",   "G(i -> o)", "X[!] i",
                                         "X[!] o"};
  for (const auto& phi : phis) {
    SCOPED_TRACE(phi);
    const CliResult r = RunCli({"--dfa-product", "--formula=" + phi,
                                "--inputs", "i", "--outputs", "o",
                                "--realizable"});
    ASSERT_TRUE(r.exit_code == 0 || r.exit_code == 20)
        << "unexpected exit code " << r.exit_code << ", stderr: "
        << r.stderr_text;
    EXPECT_EQ(r.exit_code == 0, DirectDfaProductRealizable(phi));
  }
}

}  // namespace
