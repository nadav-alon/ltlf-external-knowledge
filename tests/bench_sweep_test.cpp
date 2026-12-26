#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <sys/wait.h>

#include <gtest/gtest.h>

#ifndef LTLF_EK_BENCH_BINARY
#error "LTLF_EK_BENCH_BINARY must be defined by CMake (see CMakeLists.txt)"
#endif
#ifndef LTLF_EK_REPO_ROOT
#error "LTLF_EK_REPO_ROOT must be defined by CMake (see CMakeLists.txt)"
#endif

// The sweep columns of ltlf-ek-bench's JSON: the median next to the min of the
// repeats, the ltlfsynt column, the prune baseline.
// Subprocess-level like tests/bench_runner_isolation_test.cpp; the report is
// read back with regexes over the emitter's fixed key order rather than a
// JSON parser.
namespace {

// `tolerate_verdict_finding`: a stub ltlfsynt that answers one verdict for both
// polarities contradicts the other polarity's declared verdict, which the
// sweep reports with exit status 3; a test of the stub's timing columns is not
// about that.
std::string RunSweep(const std::string& tag, const std::string& flags,
                     bool tolerate_verdict_finding = false) {
  const std::string out = std::string(LTLF_EK_REPO_ROOT) + "/build/benchout/" +
                          tag + ".json";
  const std::string cmd = std::string("timeout 120s ") + LTLF_EK_BENCH_BINARY +
                          " " + flags + " --out=" + out + " >/dev/null 2>&1";
  const int rc = std::system(cmd.c_str());
  EXPECT_TRUE(WIFEXITED(rc) &&
              (WEXITSTATUS(rc) == 0 ||
               (tolerate_verdict_finding && WEXITSTATUS(rc) == 3)))
      << cmd;
  std::ifstream in(out);
  std::ostringstream ss;
  ss << in.rdbuf();
  std::remove(out.c_str());
  return ss.str();
}

// A -simp subject's wall_total is the sum of its canonical stages,
// simplification included; a subject that does not simplify has no
// simplification row.
TEST(BenchSweep, WallTotalOfASimpSubjectIncludesItsSimplificationStage) {
  const std::string json = RunSweep(
      "bench_sweep_simplification",
      "--families=cons-prunes --subjects=otf-mtdfa-product-otfsolve-simp,"
      "otf-mtdfa-product-otfsolve --n-min=2 --n-max=2 --repeat=1 --timeout=20 "
      "--ltlfsynt=/nonexistent");
  const std::regex row(
      "\"realizable\":(true|false),\"subject\":\"([a-z-]+)\","
      "\"stage\":\"([a-z_]+)\",\"ns\":([0-9]+)");
  const std::set<std::string> canonical = {
      "automaton_construction", "product_construction", "game_solving",
      "aggregation", "simplification"};
  std::map<std::string, std::uint64_t> stage_sum, wall_total;
  std::set<std::string> simplified;
  for (auto it = std::sregex_iterator(json.begin(), json.end(), row);
       it != std::sregex_iterator(); ++it) {
    const std::string cell = (*it)[2].str() + " realizable=" + (*it)[1].str();
    const std::string stage = (*it)[3];
    const std::uint64_t ns = std::stoull((*it)[4]);
    if (stage == "wall_total") wall_total[cell] = ns;
    if (canonical.count(stage)) stage_sum[cell] += ns;
    if (stage == "simplification") simplified.insert((*it)[2]);
  }
  ASSERT_EQ(wall_total.size(), 4u) << json;
  for (const auto& [cell, ns] : wall_total)
    EXPECT_EQ(ns, stage_sum[cell]) << cell;
  EXPECT_EQ(simplified,
            std::set<std::string>{"otf-mtdfa-product-otfsolve-simp"});
}

TEST(BenchSweep, WallTotalRowCarriesAMedianNotBelowItsMin) {
  const std::string json = RunSweep(
      "bench_sweep_median",
      "--families=cons-prunes --subjects=dfa-product --n-min=2 --n-max=2 "
      "--repeat=3 --timeout=20 --ltlfsynt=/nonexistent");
  const std::regex row(
      "\\{\"family\":\"cons-prunes\",\"n\":2,[^}]*\"stage\":\"wall_total\","
      "\"ns\":([0-9]+),\"median_ns\":([0-9]+),");
  std::size_t seen = 0;
  for (auto it = std::sregex_iterator(json.begin(), json.end(), row);
       it != std::sregex_iterator(); ++it, ++seen) {
    // wall_total's min is a sum of per-stage minima, so it can sit below
    // every single run's total, and so below the median of the totals.
    EXPECT_LE(std::stoull((*it)[1]), std::stoull((*it)[2]));
  }
  EXPECT_EQ(seen, 2u) << "one wall_total row per polarity (realizable 0/1)";
}

TEST(BenchSweep, NMinBelowAFamilysFloorStartsThatFamilyAtItsFloor) {
  const std::string json = RunSweep(
      "bench_sweep_floor",
      "--families=cons-prunes,hidden-counter --subjects=dfa-product "
      "--n-min=1 --n-max=2 --repeat=1 --timeout=20 --ltlfsynt=/nonexistent");
  EXPECT_NE(json.find("\"family\":\"hidden-counter\",\"n\":1,"),
            std::string::npos);
  EXPECT_NE(json.find("\"family\":\"cons-prunes\",\"n\":2,"),
            std::string::npos);
  EXPECT_EQ(json.find("\"family\":\"cons-prunes\",\"n\":1,"),
            std::string::npos);
}

TEST(BenchSweep, DefaultNMinEmitsNEqualsOneOnlyForHiddenCounter) {
  const std::string json = RunSweep(
      "bench_sweep_default_n_min",
      "--families=all --subjects=dfa-product --n-max=1 --repeat=1 "
      "--timeout=20 --ltlfsynt=/nonexistent");
  EXPECT_NE(json.find("\"family\":\"hidden-counter\",\"n\":1,"),
            std::string::npos);
  const std::regex n1("\"family\":\"([a-z0-9-]+)\",\"n\":1,");
  for (auto it = std::sregex_iterator(json.begin(), json.end(), n1);
       it != std::sregex_iterator(); ++it)
    EXPECT_EQ((*it)[1], "hidden-counter");
}

TEST(BenchSweep, LtlfsyntRowCarriesAMedianNotBelowItsMin) {
  if (std::system("command -v ltlfsynt >/dev/null 2>&1") != 0)
    GTEST_SKIP() << "no ltlfsynt on PATH";
  const std::string json = RunSweep(
      "bench_sweep_ltlfsynt",
      "--families=cons-prunes --subjects=dfa-product --n-min=2 --n-max=2 "
      "--repeat=3 --timeout=20");
  const std::regex row(
      "\\{\"family\":\"cons-prunes\",\"n\":2,[^}]*\"status\":\"ok\"[^}]*"
      "\"ltlfsynt_ns\":([0-9]+),\"ltlfsynt_median_ns\":([0-9]+),");
  std::size_t seen = 0;
  for (auto it = std::sregex_iterator(json.begin(), json.end(), row);
       it != std::sregex_iterator(); ++it, ++seen) {
    EXPECT_LE(std::stoull((*it)[1]), std::stoull((*it)[2]));
  }
  EXPECT_EQ(seen, 2u) << "one raced row per polarity (realizable 0/1)";
}

// slippery-onehot's enumerated psi_in passes 128 KiB (MAX_ARG_STRLEN) from N=5,
// so a formula handed over as one argv string fails the exec.
TEST(BenchSweep, LtlfsyntRacesAPsiInLargerThanOneArgvString) {
  if (std::system("command -v ltlfsynt >/dev/null 2>&1") != 0)
    GTEST_SKIP() << "no ltlfsynt on PATH";
  const std::string json = RunSweep(
      "bench_sweep_big_psi",
      "--families=slippery-onehot --subjects=dfa-product --n-min=5 --n-max=6 "
      "--repeat=1 --timeout=5");
  const std::size_t at = json.find("\"ltlfsynt\":[");
  ASSERT_NE(at, std::string::npos);
  const std::regex row("\"status\":\"(ok|timeout|partial_timeout)\"");
  std::size_t seen = 0;
  const std::string tail = json.substr(at);
  for (auto it = std::sregex_iterator(tail.begin(), tail.end(), row);
       it != std::sregex_iterator(); ++it)
    ++seen;
  EXPECT_EQ(seen, 4u) << "N=5 and N=6, both polarities raced, neither errored";
}

// Writes a stub ltlfsynt that answers --version and otherwise runs `body`.
std::string WriteStubLtlfsynt(const std::string& name, const std::string& body) {
  const std::string stub =
      std::string(LTLF_EK_REPO_ROOT) + "/build/benchout/" + name;
  std::ofstream f(stub);
  f << "#!/bin/sh\n[ \"$1\" = --version ] && exit 0\n" << body;
  f.close();
  EXPECT_EQ(std::system(("chmod +x '" + stub + "'").c_str()), 0);
  return stub;
}

// The ltlfsynt rows of a sweep, as JSON text, for one stub's body.
std::string LtlfsyntRowsWith(const std::string& tag, const std::string& body,
                             const std::string& timeout = "20") {
  const std::string stub = WriteStubLtlfsynt(tag + ".sh", body);
  const std::string json = RunSweep(
      "bench_sweep_" + tag,
      "--families=cons-prunes --subjects=dfa-product --n-min=2 --n-max=2 "
      "--repeat=1 --timeout=" + timeout + " --ltlfsynt=" + stub,
      /*tolerate_verdict_finding=*/true);
  std::remove(stub.c_str());
  const std::size_t at = json.find("\"ltlfsynt\":[");
  return at == std::string::npos ? "" : json.substr(at);
}

std::vector<std::uint64_t> ParseList(const std::string& text) {
  std::vector<std::uint64_t> out;
  const std::regex num("[0-9]+");
  for (auto it = std::sregex_iterator(text.begin(), text.end(), num);
       it != std::sregex_iterator(); ++it)
    out.push_back(std::stoull(it->str()));
  return out;
}

TEST(BenchSweep, WallTotalRowListsEveryRepetitionWithItsMax) {
  const std::string json = RunSweep(
      "bench_sweep_reps",
      "--families=cons-prunes --subjects=dfa-product,mtdfa-product --n-min=2 "
      "--n-max=2 --repeat=3 --timeout=20 --ltlfsynt=/nonexistent");
  const std::regex row(
      "\\{\"family\":\"cons-prunes\",\"n\":2,[^}]*\"stage\":\"wall_total\","
      "\"ns\":([0-9]+),\"median_ns\":([0-9]+),\"timed_out\":false,"
      "\"max_ns\":([0-9]+),\"repetition_ns\":\\[([0-9,]+)\\]");
  std::size_t seen = 0;
  for (auto it = std::sregex_iterator(json.begin(), json.end(), row);
       it != std::sregex_iterator(); ++it, ++seen) {
    const std::vector<std::uint64_t> reps = ParseList((*it)[4]);
    ASSERT_EQ(reps.size(), 3u);
    const std::uint64_t max = *std::max_element(reps.begin(), reps.end());
    EXPECT_EQ(std::stoull((*it)[3]), max);
    EXPECT_LE(std::stoull((*it)[2]), max);
  }
  EXPECT_EQ(seen, 4u) << "two subjects x both polarities";
}

TEST(BenchSweep, LtlfsyntRowListsEveryRepetitionWithItsMax) {
  const std::string stub = WriteStubLtlfsynt("reps_ltlfsynt.sh", "echo REALIZABLE\nexit 0\n");
  const std::string json = RunSweep(
      "bench_sweep_ltlfsynt_reps",
      "--families=cons-prunes --subjects=dfa-product --n-min=2 --n-max=2 "
      "--repeat=3 --timeout=20 --ltlfsynt=" + stub,
      /*tolerate_verdict_finding=*/true);
  std::remove(stub.c_str());
  const std::regex row(
      "\"status\":\"ok\"[^}]*\"ltlfsynt_ns\":[0-9]+,\"ltlfsynt_median_ns\":[0-9]+,"
      "[^}]*\"ltlfsynt_max_ns\":([0-9]+),\"ltlfsynt_repetition_ns\":\\[([0-9,]+)\\]");
  std::size_t seen = 0;
  for (auto it = std::sregex_iterator(json.begin(), json.end(), row);
       it != std::sregex_iterator(); ++it, ++seen) {
    const std::vector<std::uint64_t> reps = ParseList((*it)[2]);
    ASSERT_EQ(reps.size(), 3u);
    EXPECT_EQ(std::stoull((*it)[1]), *std::max_element(reps.begin(), reps.end()));
  }
  EXPECT_EQ(seen, 2u);
}

// A failing ltlfsynt leaves status "error" with the reason beside it.
TEST(BenchSweep, LtlfsyntFailureRecordsItsReason) {
  const std::string rows = LtlfsyntRowsWith(
      "failing_ltlfsynt", "echo 'stub: cannot parse formula' >&2\nexit 2\n");
  const std::regex row("\"status\":\"error\"[^}]*\"error\":"
                       "\"stub: cannot parse formula\"");
  EXPECT_TRUE(std::regex_search(rows, row));
}

// The --verbose lines ltlfsynt prints before failing are not its reason.
TEST(BenchSweep, LtlfsyntFailureReasonSkipsVerboseLines) {
  const std::string rows = LtlfsyntRowsWith(
      "failing_verbose_ltlfsynt",
      "echo 'using Mealy semantics' >&2\n"
      "echo 'formula simplified to a' >&2\n"
      "echo 'translation to MTDFA (1 roots, 0 APs) took 0.1 seconds' >&2\n"
      "echo 'stub: out of memory' >&2\nexit 2\n");
  const std::regex row("\"status\":\"error\"[^}]*\"error\":\"stub: out of memory\"");
  EXPECT_TRUE(std::regex_search(rows, row));
}

// Full synthesis adds "translation produced a strategy already" and
// "Mealy machine (N states) created in S seconds" to the --verbose lines.
TEST(BenchSweep, LtlfsyntFailureReasonSkipsSynthesisVerboseLines) {
  const std::string fixtures =
      std::string(LTLF_EK_REPO_ROOT) + "/tests/fixtures/ltlfsynt/";
  const std::string rows = LtlfsyntRowsWith(
      "failing_synthesis_ltlfsynt",
      "cat '" + fixtures + "synthesis-realizable-2.15.1.stderr.txt' >&2\n"
      "echo 'stub: out of memory' >&2\nexit 2\n");
  const std::regex row("\"status\":\"error\"[^}]*\"error\":\"stub: out of memory\"");
  EXPECT_TRUE(std::regex_search(rows, row));
}

TEST(BenchSweep, LtlfsyntRowRecordsInternalTimeFromVerbose) {
  const std::string rows = LtlfsyntRowsWith(
      "verbose_ok",
      "echo 'translation to MTDFA (5 roots, 0 APs) took 0.25 seconds' >&2\n"
      "echo 'simplification took 0.5 seconds' >&2\necho REALIZABLE\nexit 0\n");
  EXPECT_NE(rows.find("\"ltlfsynt_internal_ns\":750000000,"),
            std::string::npos);
}

TEST(BenchSweep, LtlfsyntRowListsTheStageSumOfEveryRepetition) {
  // Each call prints a different stage time, counted in a file beside the stub.
  const std::string counter = std::string(LTLF_EK_REPO_ROOT) + "/build/benchout/internal_reps.count";
  std::remove(counter.c_str());
  const std::string stub = WriteStubLtlfsynt(
      "internal_reps_ltlfsynt.sh",
      "c='" + counter + "'\n"
      "n=$(cat \"$c\" 2>/dev/null || echo 0)\n"
      "n=$((n + 1))\necho $n > \"$c\"\n"
      "case $n in 1) t=0.30;; 2) t=0.10;; *) t=0.20;; esac\n"
      "echo \"translation to MTDFA (5 roots, 0 APs) took $t seconds\" >&2\n"
      "echo REALIZABLE\nexit 0\n");
  const std::string json = RunSweep(
      "bench_sweep_ltlfsynt_internal_reps",
      "--families=cons-prunes --subjects=dfa-product --n-min=2 --n-max=2 "
      "--repeat=3 --timeout=20 --ltlfsynt=" + stub,
      /*tolerate_verdict_finding=*/true);
  std::remove(stub.c_str());
  std::remove(counter.c_str());
  EXPECT_NE(json.find("\"ltlfsynt_internal_ns\":200000000,"), std::string::npos);
  EXPECT_NE(json.find("\"ltlfsynt_internal_repetition_ns\":"
                      "[300000000,100000000,200000000]"),
            std::string::npos);
}

// One of two repeats times out: the median stays null, the finished repeat's
// stage sum is still listed.
TEST(BenchSweep, LtlfsyntPartialTimeoutListsTheFinishedRepetitionsStageSum) {
  const std::string counter =
      std::string(LTLF_EK_REPO_ROOT) + "/build/benchout/partial_reps.count";
  std::remove(counter.c_str());
  const std::string stub = WriteStubLtlfsynt(
      "partial_reps_ltlfsynt.sh",
      "c='" + counter + "'\n"
      "n=$(cat \"$c\" 2>/dev/null || echo 0)\n"
      "n=$((n + 1))\necho $n > \"$c\"\n"
      "echo 'translation to MTDFA (5 roots, 0 APs) took 0.25 seconds' >&2\n"
      "[ $n -ge 2 ] && sleep 30\n"
      "echo REALIZABLE\nexit 0\n");
  const std::string json = RunSweep(
      "bench_sweep_ltlfsynt_partial_reps",
      "--families=cons-prunes --subjects=dfa-product --n-min=2 --n-max=2 "
      "--repeat=2 --timeout=1 --ltlfsynt=" + stub,
      /*tolerate_verdict_finding=*/true);
  std::remove(stub.c_str());
  std::remove(counter.c_str());
  EXPECT_NE(json.find("\"status\":\"partial_timeout\""), std::string::npos);
  EXPECT_NE(json.find("\"ltlfsynt_internal_ns\":null,"), std::string::npos);
  EXPECT_NE(json.find("\"ltlfsynt_internal_repetition_ns\":[250000000]"),
            std::string::npos);
}

TEST(BenchSweep, LtlfsyntRowWithoutStageLinesHasNullInternalTimeNotZero) {
  const std::string rows =
      LtlfsyntRowsWith("verbose_absent", "echo REALIZABLE\nexit 0\n");
  EXPECT_NE(rows.find("\"status\":\"ok\""), std::string::npos);
  EXPECT_NE(rows.find("\"ltlfsynt_internal_ns\":null,"),
            std::string::npos);
  EXPECT_NE(rows.find("\"ltlfsynt_internal_repetition_ns\":[]"),
            std::string::npos);
}

TEST(BenchSweep, LtlfsyntTimeoutHasNullInternalTimeNotZero) {
  const std::string rows = LtlfsyntRowsWith(
      "verbose_timeout",
      "echo 'translation to MTDFA (5 roots, 0 APs) took 0.25 seconds' >&2\n"
      "sleep 30\n",
      "1");
  EXPECT_NE(rows.find("\"status\":\"timeout\""), std::string::npos);
  EXPECT_NE(rows.find("\"ltlfsynt_internal_ns\":null,"),
            std::string::npos);
  EXPECT_EQ(rows.find("\"ltlfsynt_internal_ns\":0"), std::string::npos);
  EXPECT_NE(rows.find("\"ltlfsynt_internal_repetition_ns\":[]"),
            std::string::npos);
}

// Provenance names the CPU model beside the hostname, as lscpu reports it.
TEST(BenchSweep, ProvenanceRecordsTheCpuModelBesideTheMachine) {
  const std::string json = RunSweep(
      "bench_sweep_cpu_model",
      "--families=cons-prunes --subjects=dfa-product --n-min=2 --n-max=2 "
      "--repeat=1 --timeout=20 --ltlfsynt=/nonexistent");
  const std::regex field("\"cpu_model\":\"([^\"]+)\"");
  std::smatch m;
  ASSERT_TRUE(std::regex_search(json, m, field));
  const std::string got = m[1].str();
  EXPECT_EQ(got.front() == ' ' || got.back() == ' ', false) << "unstripped: '" << got << "'";
  EXPECT_EQ(got.find("Model name"), std::string::npos) << "label leaked into the value: " << got;
  // Wherever the kernel reports a model name, the bench must have found one.
  std::ifstream cpuinfo("/proc/cpuinfo");
  std::string line;
  while (std::getline(cpuinfo, line)) {
    if (line.rfind("model name", 0) != 0) continue;
    EXPECT_NE(got, "unknown");
    EXPECT_NE(line.find(got), std::string::npos) << got << " vs " << line;
    break;
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Each subject's own verdict: recorded per cell, checked against the declared
// verdict, across methods and across repetitions. A finding does not stop the
// sweep; it is counted, reported on stderr, and turns the exit code to 3.
// ---------------------------------------------------------------------------
namespace {

struct SweepRun {
  std::string json;
  std::string stderr_text;
  int exit_code = -1;
};

// Runs the sweep with LTLF_EK_BENCH_* set to `env` ("NAME=value", or empty).
SweepRun RunSweepWithEnv(const std::string& tag, const std::string& env,
                         const std::string& flags,
                         const std::string& ltlfsynt = "/nonexistent") {
  const std::string base = std::string(LTLF_EK_REPO_ROOT) + "/build/benchout/" + tag;
  const std::string cmd = std::string("timeout 120s ") + LTLF_EK_BENCH_BINARY + " " +
                          flags + " --ltlfsynt=" + ltlfsynt + " --out=" + base +
                          ".json >/dev/null 2>" + base + ".err";
  const auto eq = env.find('=');
  if (eq != std::string::npos)
    ::setenv(env.substr(0, eq).c_str(), env.substr(eq + 1).c_str(), /*overwrite=*/1);
  const int rc = std::system(cmd.c_str());
  if (eq != std::string::npos) ::unsetenv(env.substr(0, eq).c_str());
  SweepRun run;
  run.exit_code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
  for (const char* ext : {".json", ".err"}) {
    std::ifstream in(base + ext);
    std::ostringstream ss;
    ss << in.rdbuf();
    (std::string(ext) == ".json" ? run.json : run.stderr_text) = ss.str();
    std::remove((base + ext).c_str());
  }
  return run;
}

std::size_t Count(const std::string& hay, const std::string& needle) {
  std::size_t n = 0;
  for (auto p = hay.find(needle); p != std::string::npos; p = hay.find(needle, p + 1)) ++n;
  return n;
}

const std::string kTwoPolarities =
    "--families=cons-prunes --n-min=2 --n-max=2 --timeout=20 ";

}  // namespace

TEST(BenchSweepVerdicts, EveryFinishedCellAgreesWithTheDeclaredVerdict) {
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_clean", "", kTwoPolarities + "--subjects=dfa-product --repeat=1");
  EXPECT_EQ(r.exit_code, 0) << r.stderr_text;
  // One verdict per polarity, equal to the declared verdict, none flagged.
  const std::regex cell(
      "\"realizable\":(true|false),\"subject\":\"dfa-product\",\"verdict\":"
      "\"([A-Z]+)\",\"declared_verdict\":\"([A-Z]+)\",\"declared_mismatch\":false,"
      "\"repetition_disagreement\":false");
  std::size_t seen = 0;
  for (auto it = std::sregex_iterator(r.json.begin(), r.json.end(), cell);
       it != std::sregex_iterator(); ++it, ++seen) {
    EXPECT_EQ((*it)[2], (*it)[3]);
    EXPECT_EQ((*it)[2], (*it)[1] == "true" ? "REALIZABLE" : "UNREALIZABLE");
  }
  EXPECT_EQ(seen, 2u);
}

TEST(BenchSweepVerdicts, ASubjectDisagreeingWithTheDeclaredVerdictIsFlaggedAndFailsTheRun) {
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_declared", "LTLF_EK_BENCH_FLIP_VERDICT=dfa-product",
      kTwoPolarities + "--subjects=dfa-product --repeat=1");
  EXPECT_EQ(r.exit_code, 3);
  EXPECT_EQ(Count(r.json, "\"declared_mismatch\":true"), 2u);
  EXPECT_NE(r.json.find("\"declared_verdict_mismatch_count\":2"), std::string::npos);
  EXPECT_NE(r.stderr_text.find("differs from the declared verdict"), std::string::npos);
  EXPECT_NE(r.json.find("\"timings\":[{"), std::string::npos)
      << "the sweep still ran and wrote its report";
}

TEST(BenchSweepVerdicts, TwoSubjectsThatDisagreeAreFlaggedAsACrossMethodDisagreement) {
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_cross", "LTLF_EK_BENCH_FLIP_VERDICT=mtdfa-product",
      kTwoPolarities + "--subjects=dfa-product,mtdfa-product --repeat=1");
  EXPECT_EQ(r.exit_code, 3);
  EXPECT_NE(r.json.find("\"cross_method_disagreement_count\":2"), std::string::npos);
  EXPECT_NE(r.stderr_text.find("cross-method verdict disagreement"), std::string::npos);
}

TEST(BenchSweepVerdicts, TheUnprunedBaselineIsNeverComparedAcrossMethods) {
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_unpruned", "LTLF_EK_BENCH_FLIP_VERDICT=dfa-product-unpruned",
      kTwoPolarities + "--subjects=dfa-product,dfa-product-unpruned --repeat=1");
  EXPECT_EQ(r.exit_code, 0) << r.stderr_text;
  EXPECT_NE(r.json.find("\"cross_method_disagreement_count\":0"), std::string::npos);
  EXPECT_NE(r.json.find("\"declared_verdict_mismatch_count\":0"), std::string::npos);
  EXPECT_NE(r.json.find("\"subject\":\"dfa-product-unpruned\",\"verdict\":"),
            std::string::npos)
      << "its verdict is still recorded";
}

TEST(BenchSweepVerdicts, TheUnprunedBaselineIsNotCheckedAgainstTheDeclaredVerdict) {
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_unpruned_declared", "LTLF_EK_BENCH_FLIP_VERDICT=dfa-product-unpruned",
      kTwoPolarities + "--subjects=dfa-product-unpruned --repeat=1");
  EXPECT_EQ(r.exit_code, 0) << r.stderr_text;
  EXPECT_NE(r.json.find("\"declared_verdict_mismatch_count\":0"), std::string::npos);
}

// A stub ltlfsynt that answers UNREALIZABLE (exit 1) for every instance.
TEST(BenchSweepVerdicts, LtlfsyntTakesPartInTheCrossMethodComparison) {
  const std::string stub = WriteStubLtlfsynt("verdict_unreal.sh", "echo UNREALIZABLE\nexit 1\n");
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_ltlfsynt_cross", "",
      kTwoPolarities + "--subjects=dfa-product --repeat=1", stub);
  std::remove(stub.c_str());
  EXPECT_EQ(r.exit_code, 3) << r.stderr_text;
  EXPECT_NE(r.json.find("\"cross_method_disagreement_count\":1"), std::string::npos);
  EXPECT_NE(r.stderr_text.find("ltlfsynt=UNREALIZABLE"), std::string::npos);
}

TEST(BenchSweepVerdicts, LtlfsyntDisagreeingWithTheDeclaredVerdictFailsTheRunAlone) {
  const std::string stub = WriteStubLtlfsynt("verdict_unreal_alone.sh", "echo UNREALIZABLE\nexit 1\n");
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_ltlfsynt_alone", "LTLF_EK_BENCH_FAULT_INJECT=exit1",
      kTwoPolarities + "--subjects=dfa-product --repeat=1", stub);
  std::remove(stub.c_str());
  EXPECT_EQ(r.exit_code, 3) << r.stderr_text;
  EXPECT_NE(r.json.find("\"verdicts\":[]"), std::string::npos);
  EXPECT_NE(r.json.find("\"verdict_mismatch_count\":1"), std::string::npos);
  // The verdict finding takes precedence over the failed cells, which the JSON still records.
  EXPECT_EQ(r.json.find("\"failed_fail_count\":0"), std::string::npos);
  EXPECT_NE(r.json.find("\"failed_fail_count\":"), std::string::npos);
}

TEST(BenchSweepVerdicts, RepetitionsOfOneCellThatDisagreeAreFlagged) {
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_reps", "LTLF_EK_BENCH_FLIP_VERDICT=dfa-product:odd",
      kTwoPolarities + "--subjects=dfa-product --repeat=2");
  EXPECT_EQ(r.exit_code, 3);
  EXPECT_NE(r.json.find("\"repetition_disagreement_count\":2"), std::string::npos);
  EXPECT_NE(r.json.find("\"verdict\":null"), std::string::npos);
}

TEST(BenchSweepVerdicts, AFailedCellCarriesNoVerdictAndIsNotAMismatch) {
  const SweepRun r = RunSweepWithEnv(
      "bench_verdict_failed", "LTLF_EK_BENCH_FAULT_INJECT=exit1",
      kTwoPolarities + "--subjects=dfa-product --repeat=1");
  EXPECT_EQ(r.exit_code, 4) << r.stderr_text;  // a finished sweep with a failed cell
  EXPECT_NE(r.json.find("\"verdicts\":[]"), std::string::npos);
  EXPECT_NE(r.stderr_text.find("FAILED_fail"), std::string::npos);
  EXPECT_NE(r.stderr_text.find("exit_1"), std::string::npos);
}

// Repetition i runs every subject once before repetition i+1 starts, so the
// second subprocess of a case is the second subject, not the first subject's
// second repetition: a fault scoped to that call lands on the second subject.
TEST(BenchSweepRepetitions, RepetitionRunsEverySubjectBeforeTheNextRepetition) {
  const SweepRun r = RunSweepWithEnv(
      "bench_reps_order", "LTLF_EK_BENCH_FAULT_INJECT=exit1:2",
      kTwoPolarities + "--subjects=dfa-product,mtdfa-product --repeat=3");
  EXPECT_NE(r.json.find("\"subject\":\"mtdfa-product\",\"stage\":\"PARTIAL_FAILED_1_of_3\""),
            std::string::npos);
  EXPECT_EQ(r.json.find("\"subject\":\"dfa-product\",\"stage\":\"PARTIAL_FAILED"),
            std::string::npos);
}

// The median, max and list cover the finished repetitions only: a subject that
// fails on repetition 2 of 3 lists two.
TEST(BenchSweepRepetitions, AFailedRepetitionIsLeftOutOfTheListAndTheMax) {
  const SweepRun r = RunSweepWithEnv(
      "bench_reps_partial_fail", "LTLF_EK_BENCH_FAULT_INJECT=exit1:2",
      kTwoPolarities + "--subjects=dfa-product --repeat=3");
  EXPECT_EQ(r.exit_code, 4) << r.stderr_text;  // a finished sweep with a failed repetition
  const std::regex row(
      "\"stage\":\"wall_total\",\"ns\":([0-9]+),\"median_ns\":([0-9]+),"
      "\"timed_out\":false,\"max_ns\":([0-9]+),\"repetition_ns\":\\[([0-9,]+)\\]");
  std::vector<std::size_t> sizes;
  for (auto it = std::sregex_iterator(r.json.begin(), r.json.end(), row);
       it != std::sregex_iterator(); ++it) {
    const std::vector<std::uint64_t> reps = ParseList((*it)[4]);
    sizes.push_back(reps.size());
    EXPECT_EQ(std::stoull((*it)[3]), *std::max_element(reps.begin(), reps.end()));
  }
  std::sort(sizes.begin(), sizes.end());
  EXPECT_EQ(sizes, (std::vector<std::size_t>{2, 3})) << "the faulted case lists two";
}

// A sweep whose budget has run out stops before any repetition and writes the
// report, rather than finishing the case it started.
TEST(BenchSweepRepetitions, AnExhaustedBudgetStopsBeforeTheFirstRepetition) {
  const SweepRun r = RunSweepWithEnv(
      "bench_reps_budget", "",
      kTwoPolarities + "--subjects=dfa-product --repeat=3 --budget=0");
  EXPECT_NE(r.json.find("\"stopped_early\":true"), std::string::npos);
  EXPECT_EQ(r.json.find("wall_total"), std::string::npos);
}

// An unknown cell of otf-mtdfa-agg-product is an outcome of its own: the sweep
// exits 0 (RunSweep asserts it), counts no failure and no verdict mismatch,
// and the verdicts row carries the reason and the conflict beside the timings.
TEST(BenchSweep, AnUnknownCellIsAnOutcomeNotAFailureOrAMismatch) {
  const std::string json = RunSweep(
      "bench_sweep_unknown",
      "--families=hidden-counter --subjects=otf-mtdfa-agg-product --n-min=1 "
      "--n-max=1 --repeat=1 --timeout=20 --ltlfsynt=/nonexistent");
  EXPECT_NE(json.find("\"outcome\":\"unknown\",\"unknown_reason\":\""),
            std::string::npos) << json;
  EXPECT_NE(json.find("\"had_conflict\":true"), std::string::npos) << json;
  EXPECT_NE(json.find("\"verdict\":null"), std::string::npos) << json;
  EXPECT_EQ(json.find("FAILED"), std::string::npos) << json;
  EXPECT_NE(json.find("\"failed_fail_count\":0"), std::string::npos) << json;
  EXPECT_NE(json.find("\"failed_mem_count\":0"), std::string::npos) << json;
  EXPECT_NE(json.find("\"declared_verdict_mismatch_count\":0"), std::string::npos) << json;
  EXPECT_NE(json.find("\"stage\":\"product_construction\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"stage\":\"game_solving\""), std::string::npos) << json;
}

// The verification stage is in the stage sum of a cell that ran it.
TEST(BenchSweep, WallTotalOfAnAggCellIncludesItsVerificationStage) {
  const std::string json = RunSweep(
      "bench_sweep_verification",
      "--families=hidden-counter --subjects=otf-mtdfa-agg-product --n-min=1 "
      "--n-max=1 --repeat=1 --timeout=20 --ltlfsynt=/nonexistent");
  const std::regex row("\"stage\":\"([a-z_]+)\",\"ns\":([0-9]+)");
  std::uint64_t sum = 0, total = 0;
  bool saw_verification = false;
  for (auto it = std::sregex_iterator(json.begin(), json.end(), row);
       it != std::sregex_iterator(); ++it) {
    const std::string stage = (*it)[1];
    const std::uint64_t ns = std::stoull((*it)[2]);
    if (stage == "wall_total") total += ns;
    else sum += ns;
    if (stage == "verification") saw_verification = true;
  }
  EXPECT_TRUE(saw_verification) << "hidden-counter's conflict runs the gate";
  EXPECT_EQ(total, sum) << json;
}
