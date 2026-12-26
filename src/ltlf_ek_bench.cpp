// ltlf-ek-bench --- the Phase 2 timing runner (docs/prd/benchmark-suite.md
// "Phase 2 (cont.) -- the timing runner", B6, "Edge cases").  Sweeps the
// Phase 2A registry (include/ltlf_ek/bench_suite.hpp: bench_families() /
// bench_subjects() / run_bench_case), races ltlfsynt on T1 families, and
// writes a committed JSON report plus (optionally) a 5-sheet workbook via
// scripts/bench_xlsx_export.py.  Thin orchestration only, same idiom as
// src/ltlf_ek_synth.cpp: parse argv, drive the frozen Phase 2A registry,
// format the result.  No synthesis semantics live here.
//
// Exit codes: 0 success (sweep completed or hit its own budget and stopped
// cleanly -- both are success, per B6 "a partial workbook beats no
// workbook"); 2 usage error; 1 internal error (e.g. --out could not be
// opened for writing after the sweep already ran -- the accumulated JSON
// text is still printed to stderr as a last resort so the measurements are
// not silently lost); 3 a finished sweep with a verdict finding; 4 a finished
// sweep with a `fail`-kind cell and no verdict finding (3 takes precedence).

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <climits>
#include <cxxabi.h>
#include <typeinfo>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <spot/misc/version.hh>
#include <spot/tl/formula.hh>
#include <spot/tl/print.hh>

#include "ltlf_ek/bench.hpp"
#include "ltlf_ek/bench_suite.hpp"
#include "ltlf_ek/detail/util.hpp"
#include "ltlf_ek/ltlfsynt_verbose.hpp"
#include "ltlf_ek/variables.hpp"

#ifndef LTLF_EK_REPO_ROOT
#error "LTLF_EK_REPO_ROOT must be defined by CMake (see CMakeLists.txt)"
#endif
#ifndef LTLF_EK_BENCH_XLSX_SCRIPT
#error "LTLF_EK_BENCH_XLSX_SCRIPT must be defined by CMake (see CMakeLists.txt)"
#endif
#ifndef LTLF_EK_BUILD_TYPE
#define LTLF_EK_BUILD_TYPE "unknown"
#endif

namespace {

namespace fs = std::filesystem;

using ltlf_ek::BenchCase;
using ltlf_ek::BenchFamily;
using ltlf_ek::BenchParams;
using ltlf_ek::BenchRow;
using ltlf_ek::BenchSubject;
using ltlf_ek::ComparabilityTier;
using ltlf_ek::bench_families;
using ltlf_ek::bench_subjects;
using ltlf_ek::comparability_tier_name;
using ltlf_ek::run_bench_case;
using ltlf_ek::size_metric_name;
using ltlf_ek::SizeMetric;
using ltlf_ek::stage_name;
using ltlf_ek::Stage;

// A usage mistake --- unknown flag, unknown family/subject name, an --out
// that would resolve outside the repository.  Exit code 2, same convention
// as src/ltlf_ek_synth.cpp's UsageError.
class UsageError : public std::runtime_error {
 public:
  explicit UsageError(const std::string& msg) : std::runtime_error(msg) {}
};

// ---------------------------------------------------------------------------
// argv parsing (PRD "Phase 2 (cont.) -- the timing runner"):
//   ltlf-ek-bench --families=<csv|all> --subjects=<csv|all> --n-min=N
//                 --n-max=N --repeat=K --timeout=SECONDS --out=FILE
//                 [--ltlfsynt=PATH] [--xlsx=FILE] [--budget=SECONDS]
// --n-min is raised, per family, to that family's own floor
// (BenchFamily::n_floor()). --budget is this developer's naming of the "stated wall-clock ceiling,
// default 2h, overridable by a flag" B6 asks for without pinning a flag
// name; recorded in the PRD's Developer comments.
// ---------------------------------------------------------------------------

// Exit status when the sweep finished but a subject's verdict disagreed with the
// declared one, with another method's, or with itself across repetitions
// (1 is an internal error, 2 a usage error, 4 is kExitFailCell).
constexpr int kExitVerdictFinding = 3;

// Exit status when the sweep finished, its JSON is written and a cell is `fail`-kind,
// with no verdict finding (which takes precedence); the JSON's failed_fail_count
// records the cells either way.
constexpr int kExitFailCell = 4;

struct CliArgs {
  std::string families = "all";
  std::string subjects = "all";
  std::int64_t n_min = 1;  // each family starts at max(n_min, its floor)
  std::int64_t n_max = 6;
  int repeat = 3;                 // PRD default
  unsigned timeout_seconds = 20;  // PRD default
  std::optional<std::string> out;
  std::optional<std::string> ltlfsynt;
  std::optional<std::string> xlsx;
  unsigned budget_seconds = 7200;  // 2h, PRD B6 default
};

struct Flag {
  std::string name;
  std::optional<std::string> value;
};

Flag SplitFlag(const std::string& arg) {
  if (arg.size() < 3 || arg[0] != '-' || arg[1] != '-')
    throw UsageError("unrecognised argument (expected --flag): " + arg);
  const std::string body = arg.substr(2);
  const std::size_t eq = body.find('=');
  if (eq == std::string::npos) return {body, std::nullopt};
  return {body.substr(0, eq), body.substr(eq + 1)};
}

std::int64_t ParseInt(const std::string& s, const std::string& flag) {
  try {
    std::size_t pos = 0;
    const long long v = std::stoll(s, &pos);
    if (pos != s.size()) throw std::invalid_argument("trailing garbage");
    return v;
  } catch (const std::exception&) {
    throw UsageError("--" + flag + " expects an integer, got '" + s + "'");
  }
}

CliArgs ParseArgs(int argc, char** argv) {
  CliArgs args;
  const std::vector<std::string> raw(argv + 1, argv + argc);
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const Flag f = SplitFlag(raw[i]);
    auto need_value = [&]() -> std::string {
      if (f.value) return *f.value;
      if (i + 1 >= raw.size())
        throw UsageError("--" + f.name + " requires a value");
      return raw[++i];
    };
    if (f.name == "families") {
      args.families = need_value();
    } else if (f.name == "subjects") {
      args.subjects = need_value();
    } else if (f.name == "n-min") {
      args.n_min = ParseInt(need_value(), "n-min");
    } else if (f.name == "n-max") {
      args.n_max = ParseInt(need_value(), "n-max");
    } else if (f.name == "repeat") {
      args.repeat = static_cast<int>(ParseInt(need_value(), "repeat"));
    } else if (f.name == "timeout") {
      args.timeout_seconds =
          static_cast<unsigned>(ParseInt(need_value(), "timeout"));
    } else if (f.name == "out") {
      args.out = need_value();
    } else if (f.name == "ltlfsynt") {
      args.ltlfsynt = need_value();
    } else if (f.name == "xlsx") {
      args.xlsx = need_value();
    } else if (f.name == "budget") {
      args.budget_seconds =
          static_cast<unsigned>(ParseInt(need_value(), "budget"));
    } else {
      throw UsageError("unrecognised flag: --" + f.name);
    }
  }
  if (args.n_min > args.n_max)
    throw UsageError("--n-min must be <= --n-max");
  if (args.repeat < 1) throw UsageError("--repeat must be >= 1");
  return args;
}

std::set<std::string> SplitCsv(const std::string& csv) {
  std::set<std::string> out;
  std::istringstream ss(csv);
  std::string tok;
  while (std::getline(ss, tok, ',')) {
    const std::string trimmed = ltlf_ek::detail::trim(tok);
    if (!trimmed.empty()) out.insert(trimmed);
  }
  return out;
}

// ---------------------------------------------------------------------------
// --out / --xlsx path safety (PRD "Phase 2 (cont.)": "Never /tmp, never
// $TMPDIR: verified 2026-08-09, the sandbox mounts /tmp ... read-only, so a
// run that measures for two hours and then writes to /tmp loses everything
// at the last step").  Resolved against the compile-time repo root so the
// check does not depend on the binary's cwd.
// ---------------------------------------------------------------------------

bool PathStartsWith(const fs::path& full, const fs::path& prefix) {
  auto fit = full.begin();
  auto pit = prefix.begin();
  for (; pit != prefix.end(); ++fit, ++pit) {
    if (fit == full.end() || *fit != *pit) return false;
  }
  return true;
}

fs::path ResolveAndValidateOutPath(const std::string& raw,
                                   const std::string& what) {
  const fs::path repo_root = fs::weakly_canonical(fs::path(LTLF_EK_REPO_ROOT));
  const fs::path requested(raw);
  const fs::path abs =
      requested.is_absolute() ? requested : fs::current_path() / requested;
  const fs::path normalized = fs::weakly_canonical(abs);

  if (!PathStartsWith(normalized, repo_root))
    throw UsageError(what + " must resolve inside the repository (" +
                     repo_root.string() + "), got " + normalized.string());
  if (PathStartsWith(normalized, fs::path("/tmp")))
    throw UsageError(what +
                     " must not resolve under /tmp (mounted read-only under "
                     "the sandbox): " +
                     normalized.string());
  if (const char* tmpdir = std::getenv("TMPDIR"); tmpdir && *tmpdir) {
    const fs::path tmpdir_norm = fs::weakly_canonical(fs::path(tmpdir));
    if (PathStartsWith(normalized, tmpdir_norm))
      throw UsageError(what +
                       " must not resolve under $TMPDIR (mounted read-only "
                       "under the sandbox): " +
                       normalized.string());
  }
  return normalized;
}

// ---------------------------------------------------------------------------
// Registry selection.
// ---------------------------------------------------------------------------

std::vector<const BenchFamily*> SelectFamilies(const std::string& csv) {
  const auto& all = bench_families();
  std::vector<const BenchFamily*> out;
  if (csv == "all") {
    for (const auto& f : all) out.push_back(f.get());
    return out;
  }
  const std::set<std::string> want = SplitCsv(csv);
  std::set<std::string> found;
  for (const auto& f : all) {
    if (want.count(f->name())) {
      out.push_back(f.get());
      found.insert(f->name());
    }
  }
  for (const auto& name : want)
    if (!found.count(name))
      throw UsageError("unknown --families entry: '" + name + "'");
  return out;
}

std::vector<const BenchSubject*> SelectSubjects(const std::string& csv) {
  const auto& all = bench_subjects();
  std::vector<const BenchSubject*> out;
  if (csv == "all") {
    for (const auto& s : all) out.push_back(s.get());
    return out;
  }
  const std::set<std::string> want = SplitCsv(csv);
  std::set<std::string> found;
  for (const auto& s : all) {
    if (want.count(s->name())) {
      out.push_back(s.get());
      found.insert(s->name());
    }
  }
  for (const auto& name : want)
    if (!found.count(name))
      throw UsageError("unknown --subjects entry: '" + name + "'");
  return out;
}

// ---------------------------------------------------------------------------
// Per-case timeout enforcement (PRD "Edge cases" "Timeout (Phase 2)" and
// "Phase 2 (cont. II) -- per-case process isolation": a case exceeding
// --timeout records a timeout marker and must not abort the remaining
// sweep).  run_bench_case (bench_suite.hpp) is a single blocking call with no
// cancellation hook, and a blocking Spot/MONA call cannot be cancelled
// in-thread, so the deadline has to be enforced on something the OS can
// kill: a **forked child per case**.  The child runs run_bench_case and
// reports its (key, value) rows back over a pipe; the parent reconstructs
// full BenchRows using case_ptr/subject_ptr (already in hand -- only the
// measurement needs to cross the fork).  The parent poll()s the read end
// for the remaining deadline, reads until EOF, and always reaps: a clean
// exit is waited on directly, a deadline miss gets SIGKILL then a blocking
// waitpid.  Never leaves a zombie, and the parent never touches Spot/BDD
// state on the child's behalf -- that separation is automatic given
// fork()+_exit() (no shared address space, no atexit/static-destructor
// bleed).  `case_ptr`/`subject_ptr` only need to outlive this call (the
// child reads through them before writing its reply, and the parent is done
// with them once it returns) -- no longer the process-lifetime requirement
// the detach-based strategy imposed; callers still keep every instantiated
// BenchCase in a std::deque, but that is no longer required by this
// function.  A case that dies is reported as a failure of kind `mem` (a
// bad_alloc / length_error, or a SIGKILL the bench did not send) or `fail`
// (everything else), recorded as FAILED_mem / FAILED_fail with the detail in
// failure_message.  Test-only: the child's `fail`/`mem` paths can be forced
// via LTLF_EK_BENCH_FAULT_INJECT (see MaybeInjectFault, below) without any
// production code path being able to trigger it.
// ---------------------------------------------------------------------------

enum class RunOutcome { kSuccess, kTimedOut, kFailed };

// `mem` iff the child threw std::bad_alloc / std::length_error or was killed
// by a SIGKILL the bench did not send; `fail` for everything else.
enum class FailureKind { kMem, kFail };

const char* FailureKindName(FailureKind k) {
  return k == FailureKind::kMem ? "mem" : "fail";
}

struct TimedRunResult {
  RunOutcome outcome = RunOutcome::kSuccess;
  std::vector<BenchRow> rows;
  // Meaningful only when outcome == kFailed: the exception's dynamic type
  // plus what(), or signal_N / exit_N / a pipe-or-fork detail string.
  std::string failure_detail;
  FailureKind failure_kind = FailureKind::kFail;
  std::uint64_t failure_ns = 0;  // elapsed time until the failure was seen
};

// A child that caught an exception exits with this code after writing
// "<kind byte><type: what()>" to the pipe (kind byte 'm' = mem, 'f' = fail).
constexpr int kChildExceptionExit = 3;

std::string DemangledTypeName(const std::type_info& ti) {
  int st = 0;
  char* d = abi::__cxa_demangle(ti.name(), nullptr, nullptr, &st);
  std::string out = (st == 0 && d) ? d : ti.name();
  std::free(d);
  return out;
}

// Wire format for the child->parent pipe: just the (key, value) pairs
// (PRD: "the repeated run only consumes row.key and row.value; family/
// params/subject are already known to the parent"). uint32 count, then per
// row a uint32 key length + key bytes + uint64 value -- fixed-width, no
// endianness concern since parent and child share an architecture (fork).
std::string SerializeRows(const std::vector<BenchRow>& rows) {
  std::string buf;
  auto append_u32 = [&](std::uint32_t v) {
    buf.append(reinterpret_cast<const char*>(&v), sizeof v);
  };
  auto append_u64 = [&](std::uint64_t v) {
    buf.append(reinterpret_cast<const char*>(&v), sizeof v);
  };
  append_u32(static_cast<std::uint32_t>(rows.size()));
  for (const BenchRow& row : rows) {
    append_u32(static_cast<std::uint32_t>(row.key.size()));
    buf.append(row.key);
    append_u64(row.value);
  }
  return buf;
}

std::optional<std::vector<std::pair<std::string, std::uint64_t>>>
DeserializeRows(const std::vector<char>& buf) {
  std::size_t pos = 0;
  auto read_u32 = [&](std::uint32_t& out) {
    if (pos + sizeof(std::uint32_t) > buf.size()) return false;
    std::memcpy(&out, buf.data() + pos, sizeof(std::uint32_t));
    pos += sizeof(std::uint32_t);
    return true;
  };
  auto read_u64 = [&](std::uint64_t& out) {
    if (pos + sizeof(std::uint64_t) > buf.size()) return false;
    std::memcpy(&out, buf.data() + pos, sizeof(std::uint64_t));
    pos += sizeof(std::uint64_t);
    return true;
  };
  std::uint32_t count = 0;
  if (!read_u32(count)) return std::nullopt;
  std::vector<std::pair<std::string, std::uint64_t>> out;
  out.reserve(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    std::uint32_t klen = 0;
    if (!read_u32(klen)) return std::nullopt;
    if (pos + klen > buf.size()) return std::nullopt;
    std::string key(buf.data() + pos, klen);
    pos += klen;
    std::uint64_t value = 0;
    if (!read_u64(value)) return std::nullopt;
    out.emplace_back(std::move(key), value);
  }
  if (pos != buf.size()) return std::nullopt;  // trailing bytes: corrupt/truncated
  return out;
}

// write() can return short; loop until the whole buffer is out or a real
// error occurs. The payload here is a handful of rows, far under the pipe
// buffer, so this never blocks in practice -- it exists for correctness,
// not because large writes are expected.
bool WriteAll(int fd, const char* data, std::size_t len) {
  std::size_t off = 0;
  while (off < len) {
    const ssize_t n = write(fd, data + off, len - off);
    if (n > 0) {
      off += static_cast<std::size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    return false;
  }
  return true;
}

// Test-only fault-injection hook for RunCaseWithTimeout's fork strategy
// (never triggered by default, and only read in the forked child): set
// LTLF_EK_BENCH_FAULT_INJECT="segv", "exit1", "kill" (SIGKILL self),
// "throw_runtime", "throw_bad_alloc" or "throw_length_error" to force that failure in the
// child before it runs the case, optionally suffixed ":<k>" (1-based) to
// scope the fault to just the k-th call to RunCaseWithTimeout in this
// process, e.g. LTLF_EK_BENCH_FAULT_INJECT="exit1:2" only faults the second
// case run and lets every other case run normally. Absent or empty: no-op.
void MaybeInjectFault(std::uint64_t case_index) {
  const char* spec = std::getenv("LTLF_EK_BENCH_FAULT_INJECT");
  if (!spec || !*spec) return;
  std::string mode(spec);
  const auto colon = mode.find(':');
  if (colon != std::string::npos) {
    const auto target = std::strtoull(mode.c_str() + colon + 1, nullptr, 10);
    if (target != case_index) return;
    mode.resize(colon);
  }
  if (mode == "segv") {
    volatile int* trigger = nullptr;
    *trigger = 0;  // SIGSEGV
  } else if (mode == "exit1") {
    _exit(1);
  } else if (mode == "kill") {
    raise(SIGKILL);  // a SIGKILL the bench did not send
  } else if (mode == "throw_runtime") {
    throw std::runtime_error("x");
  } else if (mode == "throw_bad_alloc") {
    throw std::bad_alloc();
  } else if (mode == "throw_length_error") {
    throw std::length_error("too long");
  }
}

// Test-only: LTLF_EK_BENCH_FLIP_VERDICT="<subject>[,<subject>...]" inverts the
// verdict the named subjects report, so a test can force a subject to disagree
// with the declared verdict, another subject, or (suffix ":odd") only on every
// second run (the process-wide fork counter, not a repetition index). Read only in the forked child; absent: no-op.
void MaybeFlipVerdict(const BenchSubject& subject, std::vector<BenchRow>& rows,
                      std::uint64_t case_index) {
  const char* spec = std::getenv("LTLF_EK_BENCH_FLIP_VERDICT");
  if (!spec || !*spec) return;
  std::string list(spec);
  bool odd_only = false;
  const std::string suffix = ":odd";
  if (list.size() >= suffix.size() &&
      list.compare(list.size() - suffix.size(), suffix.size(), suffix) == 0) {
    odd_only = true;
    list.resize(list.size() - suffix.size());
  }
  if (odd_only && case_index % 2 == 0) return;
  if (SplitCsv(list).count(subject.name()) == 0) return;
  for (BenchRow& row : rows)
    if (row.key == ltlf_ek::kVerdictMetric) row.value = row.value ? 0 : 1;
}

TimedRunResult RunCaseWithTimeout(const BenchCase* case_ptr,
                                  const BenchSubject* subject_ptr,
                                  std::chrono::seconds timeout) {
  // Flush the parent's buffered stdio before fork() -- otherwise the child
  // inherits the same unflushed buffers and the sweep's progress output
  // could be duplicated when the child's copy is later flushed/discarded.
  std::cout.flush();
  std::fflush(nullptr);

  // O_CLOEXEC: a MONA-backed subject execs a grandchild (sh -c ... mona
  // ...); without CLOEXEC that grandchild inherits the write end, so a
  // grandchild that outlives the direct child holds the pipe open, the
  // parent's read() never sees EOF, and a case that actually succeeded gets
  // reported as a TIMEOUT with its rows discarded. CLOEXEC only closes the
  // fd across exec (not across the exec-less fork below), so the child can
  // still write through it right up until it execs (it never does) or
  // _exit()s.
  int pipefd[2];
  if (pipe2(pipefd, O_CLOEXEC) != 0)
    return TimedRunResult{RunOutcome::kFailed, {}, "pipe() failed",
                          FailureKind::kFail, 1};

  // 1-based count of calls to RunCaseWithTimeout in this process, computed
  // before fork() so parent and child agree on it without any IPC (the
  // child is a copy of the parent's address space at fork time); used only
  // by MaybeInjectFault's optional ":<k>" scoping, above.
  static std::uint64_t call_counter = 0;
  const std::uint64_t case_index = ++call_counter;

  const auto started = std::chrono::steady_clock::now();
  const pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return TimedRunResult{RunOutcome::kFailed, {}, "fork() failed",
                          FailureKind::kFail, 1};
  }

  if (pid == 0) {
    // --- child: run the case, report rows over the pipe, never return to
    // the caller's stack.  No atexit handlers, no static destructors, no
    // Spot/BDD teardown -- _exit() only, per the PRD.
    //
    // Own process group, before anything else: a MONA-backed subject
    // (nfa-product/mtnfa-product) shells out via std::system (mona_dfa.cpp),
    // so this child has its own grandchild (sh -c ... mona ...). A deadline
    // miss must kill that whole tree, not just this direct child, or the
    // grandchild survives, gets reparented to init, and keeps running for as
    // long as the case would have taken. setpgid(0, 0) here races the
    // parent's mirroring setpgid(pid, pid) below; whichever runs first wins,
    // and both target the same group id (this child's own pid), so the
    // group exists regardless of which side wins the race.
    setpgid(0, 0);
    close(pipefd[0]);
    std::vector<BenchRow> local;
    // An exception is a genuine failure, distinct from run_bench_case's own
    // clean-skip contract (an empty vector, not a throw); its cause is sent
    // to the parent before exiting.
    auto report = [&](bool mem, const std::string& msg) {
      const std::string out = (mem ? "m" : "f") + msg;
      WriteAll(pipefd[1], out.data(), out.size());
      _exit(kChildExceptionExit);
    };
    try {
      MaybeInjectFault(case_index);  // test-only, see the hook's own comment
      local = run_bench_case(*case_ptr, *subject_ptr);
    } catch (const std::exception& e) {
      const bool mem = dynamic_cast<const std::bad_alloc*>(&e) ||
                       dynamic_cast<const std::length_error*>(&e);
      report(mem, DemangledTypeName(typeid(e)) + ": " + e.what());
    } catch (...) {
      report(false, "unknown exception");
    }
    MaybeFlipVerdict(*subject_ptr, local, case_index);  // test-only
    const std::string payload = SerializeRows(local);
    if (!WriteAll(pipefd[1], payload.data(), payload.size())) _exit(1);
    close(pipefd[1]);
    _exit(0);
  }

  // --- parent ---
  // Mirror the child's setpgid (see the child's comment above for the race
  // this resolves); EACCES (child already changed its own group) and ESRCH
  // (child already exited) both mean the group is already set up correctly,
  // so both are ignored rather than treated as this call's own failure.
  setpgid(pid, pid);
  close(pipefd[1]);  // so EOF shows up once the child exits or closes its end

  const auto deadline = std::chrono::steady_clock::now() + timeout;
  std::vector<char> buf;
  bool timed_out = false;
  bool poll_error = false;
  for (;;) {
    const auto remaining = deadline - std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count();
    if (ms < 0) ms = 0;

    // Clamp to INT_MAX: `ms` is a long long and `timeout_seconds` (hence
    // `timeout`) is unsigned, so a large --timeout can produce a millisecond
    // count that narrows to a negative int -- poll() would then read that
    // negative value as "block forever", silently reopening the unbounded
    // hang this whole fork/pipe rewrite exists to close.
    const int poll_ms = ms > static_cast<decltype(ms)>(INT_MAX)
                            ? INT_MAX
                            : static_cast<int>(ms);
    struct pollfd pfd{};
    pfd.fd = pipefd[0];
    pfd.events = POLLIN;
    const int rc = poll(&pfd, 1, poll_ms);
    if (rc == 0) {
      timed_out = true;
      break;
    }
    if (rc < 0) {
      if (errno == EINTR) continue;
      poll_error = true;
      break;
    }
    char chunk[4096];
    const ssize_t n = read(pipefd[0], chunk, sizeof(chunk));
    if (n > 0) {
      buf.insert(buf.end(), chunk, chunk + n);
      continue;
    }
    if (n == 0) break;  // EOF: child closed its write end
    if (errno == EINTR) continue;
    poll_error = true;
    break;
  }
  close(pipefd[0]);

  auto failed = [&](FailureKind kind, std::string detail) {
    TimedRunResult r;
    r.outcome = RunOutcome::kFailed;
    r.failure_detail = std::move(detail);
    r.failure_kind = kind;
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - started)
                        .count();
    r.failure_ns = ns > 0 ? static_cast<std::uint64_t>(ns) : 1;
    return r;
  };

  if (timed_out || poll_error) {
    // Kill the whole group (covers the direct child and any MONA
    // grandchild it shelled out to, see the child's setpgid comment above),
    // then always reap -- a poll()/read() error must not fall into an
    // unbounded blocking waitpid on a case that is still running: that
    // would hang the whole sweep for the case's full duration with no
    // deadline and no signal sent, reopening exactly the failure class this
    // phase exists to close. Both setpgid(0,0) (child) and setpgid(pid,pid)
    // (parent, above) are unchecked, so if both somehow failed the group
    // never formed and kill(-pid, ...) would return ESRCH and signal
    // nothing -- send SIGKILL to the direct child too, unconditionally, so
    // the blocking waitpid below is never left waiting on a process nothing
    // signalled.
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
    int status = 0;
    waitpid(pid, &status, 0);  // blocking reap -- never leave a zombie
    if (timed_out) return TimedRunResult{RunOutcome::kTimedOut, {}, ""};
    return failed(FailureKind::kFail, "pipe read error");
  }

  int status = 0;
  waitpid(pid, &status, 0);

  if (WIFSIGNALED(status)) {
    // The bench's own kill (timeout / poll error) returned above, so any
    // SIGKILL here came from elsewhere (typically the OOM killer).
    const int sig = WTERMSIG(status);
    return failed(sig == SIGKILL ? FailureKind::kMem : FailureKind::kFail,
                  "signal_" + std::to_string(sig));
  }
  if (WIFEXITED(status) && WEXITSTATUS(status) == kChildExceptionExit &&
      !buf.empty() && (buf[0] == 'm' || buf[0] == 'f')) {
    return failed(buf[0] == 'm' ? FailureKind::kMem : FailureKind::kFail,
                  std::string(buf.begin() + 1, buf.end()));
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return failed(FailureKind::kFail, "exit_" + std::to_string(code));
  }

  const auto parsed = DeserializeRows(buf);
  if (!parsed) return failed(FailureKind::kFail, "truncated payload");

  TimedRunResult result;
  result.outcome = RunOutcome::kSuccess;
  result.rows.reserve(parsed->size());
  for (const auto& [key, value] : *parsed) {
    result.rows.push_back(BenchRow{case_ptr->family, case_ptr->params,
                                   subject_ptr->name(), key, value});
  }
  return result;
}

// ---------------------------------------------------------------------------
// Canonical key classification (B2's charge table + Stage's values):
// used to bucket a BenchRow into the "timings" sheet (a Stage span, ns) or
// the "structural" sheet (a SizeMetric, a count) without needing a type tag
// on BenchRow itself (frozen interface, PRD "Interfaces & types").
// ---------------------------------------------------------------------------

const std::set<std::string>& CanonicalStageNames() {
  static const std::set<std::string> names = {
      std::string(stage_name(Stage::automaton_construction)),
      std::string(stage_name(Stage::product_construction)),
      std::string(stage_name(Stage::game_solving)),
      std::string(stage_name(Stage::aggregation)),
      std::string(stage_name(Stage::simplification)),
      std::string(stage_name(Stage::verification)),
  };
  return names;
}

const std::set<std::string>& CanonicalMetricNames() {
  static const std::set<std::string> names = {
      std::string(size_metric_name(SizeMetric::goal_dfa_states)),
      std::string(size_metric_name(SizeMetric::goal_nfa_states)),
      std::string(size_metric_name(SizeMetric::goal_mtdfa_roots)),
      std::string(size_metric_name(SizeMetric::nfa_product_states)),
      std::string(size_metric_name(SizeMetric::product_states)),
      std::string(size_metric_name(SizeMetric::product_states_min)),
      std::string(size_metric_name(SizeMetric::product_mtdfa_roots)),
      std::string(size_metric_name(SizeMetric::product_bdd_nodes)),
      std::string(size_metric_name(SizeMetric::controller_states)),
      ltlf_ek::kTInStatesMetric,
      ltlf_ek::kPsiInSizeMetric,
  };
  return names;
}

// ---------------------------------------------------------------------------
// Repeated runs: the minimum of K repetitions (PRD "Phase 2 (cont.)":
// "Reports the minimum of K repetitions"), plus the median, the max and every
// finished repetition's stage sum.
// ---------------------------------------------------------------------------

struct RepeatedResult {
  std::map<std::string, std::uint64_t> min_values;  // key -> min over successes
  std::map<std::string, std::uint64_t> median_values;  // key -> median over successes
  std::uint64_t median_wall_total = 0;  // median over successes of that run's stage sum
  std::uint64_t max_wall_total = 0;     // max over successes of that run's stage sum
  std::vector<std::uint64_t> wall_totals;  // every success's stage sum, in repetition order
  std::map<std::string, std::vector<std::uint64_t>> samples;  // key -> value per success
  std::vector<bool> verdicts;  // one per success that computed one: realizable?
  std::vector<std::uint64_t> unknown_reasons;  // one per success whose answer was unknown (kUnknownReasonMetric)
  std::vector<bool> conflicts;       // one per success that reported whether the build had a conflict
  int successes = 0;
  int timeouts = 0;
  int failures = 0;               // `fail` or `mem` failures: died by signal,
                                  // nonzero exit, or truncated payload
  std::string last_failure_detail;  // failure_message of the last failure
  FailureKind last_failure_kind = FailureKind::kFail;
  int mem_failures = 0;
  int fail_failures = 0;
  std::uint64_t min_failure_ns = 0;  // shortest time to failure; 0 = none
};

// Median of a non-empty sample; the mean of the two middle values (rounded
// down) when the count is even.
std::uint64_t Median(std::vector<std::uint64_t> v) {
  std::sort(v.begin(), v.end());
  const std::size_t mid = v.size() / 2;
  return v.size() % 2 ? v[mid] : (v[mid - 1] + v[mid]) / 2;
}

// Folds one repetition's outcome into `result`. The sweep runs repetition i of
// every subject before repetition i+1 of any, so a repetition is added alone.
void AddRepetition(RepeatedResult& result, const BenchCase* case_ptr,
                   const BenchSubject* subject_ptr, int i, int repeat,
                   const TimedRunResult& tr) {
  if (tr.outcome == RunOutcome::kTimedOut) {
    ++result.timeouts;
    return;
  }
  if (tr.outcome == RunOutcome::kFailed) {
    ++result.failures;
    const auto n_it = case_ptr->params.find("n");
    const auto r_it = case_ptr->params.find("realizable");
    std::cerr << "ltlf-ek-bench: FAILED_" << FailureKindName(tr.failure_kind)
              << " family=" << case_ptr->family << " n="
              << (n_it != case_ptr->params.end() ? n_it->second : 0)
              << " realizable="
              << (r_it != case_ptr->params.end() ? r_it->second : 0)
              << " subject=" << subject_ptr->name() << " repeat=" << i + 1
              << "/" << repeat << ": " << tr.failure_detail << "\n";
    result.last_failure_detail = tr.failure_detail;
    result.last_failure_kind = tr.failure_kind;
    (tr.failure_kind == FailureKind::kMem ? result.mem_failures
                                          : result.fail_failures)++;
    if (result.min_failure_ns == 0 || tr.failure_ns < result.min_failure_ns)
      result.min_failure_ns = tr.failure_ns;
    return;
  }
  ++result.successes;
  std::uint64_t wall_total = 0;
  for (const BenchRow& row : tr.rows) {
    if (row.key == ltlf_ek::kVerdictMetric) {
      result.verdicts.push_back(row.value != 0);  // a verdict, not a measurement
      continue;
    }
    if (row.key == ltlf_ek::kUnknownReasonMetric) {
      result.unknown_reasons.push_back(row.value);
      continue;
    }
    if (row.key == ltlf_ek::kHadConflictMetric) {
      result.conflicts.push_back(row.value != 0);
      continue;
    }
    result.samples[row.key].push_back(row.value);
    if (CanonicalStageNames().count(row.key)) wall_total += row.value;
    auto it = result.min_values.find(row.key);
    if (it == result.min_values.end() || row.value < it->second)
      result.min_values[row.key] = row.value;
  }
  result.wall_totals.push_back(wall_total);
}

// Computes the medians and the max once every repetition has been added.
void FinishRepeated(RepeatedResult& result) {
  for (const auto& [key, v] : result.samples)
    result.median_values[key] = Median(v);
  if (!result.wall_totals.empty()) {
    result.median_wall_total = Median(result.wall_totals);
    result.max_wall_total =
        *std::max_element(result.wall_totals.begin(), result.wall_totals.end());
  }
}

// ---------------------------------------------------------------------------
// Output row shapes (JSON + the 5-sheet workbook, B6).
// ---------------------------------------------------------------------------

struct TimingRow {
  std::string family;
  std::int64_t n;
  bool realizable;
  std::string subject;
  std::string stage;
  std::uint64_t ns;  // min over the repeats; on wall_total, the sum of the per-stage minima,
                     // so it can sit below min(repetition_ns)
  bool timed_out;
  std::optional<std::uint64_t> median_ns;  // absent on a marker row
  std::optional<std::string> failure_message;  // FAILED_* / PARTIAL_FAILED_* only
  // wall_total rows only: the stage sum's max, and every finished repeat's stage sum.
  std::optional<std::uint64_t> max_ns;
  std::vector<std::uint64_t> repetition_ns;
};

struct StructuralRow {
  std::string family;
  std::int64_t n;
  bool realizable;
  std::string subject;
  std::string metric;
  std::uint64_t value;
};

// What one finished cell's subject computed, beside its timings. `verdict` is
// absent iff the cell's repetitions disagreed among themselves.
struct VerdictRow {
  std::string family;
  std::int64_t n;
  bool realizable;
  std::string subject;
  std::optional<std::string> verdict;
  std::string declared_verdict;   // the family's expected_realizable
  bool declared_mismatch = false;       // some repetition differs from the declared verdict
  bool repetition_disagreement = false; // the repetitions differ from each other
  // Only the otf-mtdfa-agg-product subject sets these; other rows omit them.
  std::optional<std::string> outcome;         // "realizable" | "unrealizable" | "unknown"
  std::optional<std::string> unknown_reason;  // set iff outcome is "unknown"
  std::optional<bool> had_conflict;
};

// An instance on which finished methods computed different verdicts.
struct CrossMethodDisagreement {
  std::string family;
  std::int64_t n;
  bool realizable;
  std::vector<std::string> realizable_by;
  std::vector<std::string> unrealizable_by;
};

const char* VerdictWord(bool realizable) {
  return realizable ? "REALIZABLE" : "UNREALIZABLE";
}

// The one subject whose verdict is not the case's: it ignores the knowledge
// and so decides a different game (bench_suite.cpp). Recorded, never compared.
constexpr const char* kUnprunedSubject = "dfa-product-unpruned";

struct LtlfsyntRow {
  std::string family;
  std::int64_t n;
  bool realizable;
  std::string tier;
  std::optional<std::string> psi_in;
  std::string status;  // "ok" | "skipped" | "timeout" | "partial_timeout" | "n/a -- by expressibility" | "error"
  std::optional<std::string> ek_verdict;
  std::optional<std::string> ltlfsynt_verdict;
  std::optional<std::uint64_t> ltlfsynt_ns;         // min over the repeats
  std::optional<std::uint64_t> ltlfsynt_median_ns;  // median over the repeats
  bool verdict_mismatch = false;
  // Why status is "error": ltlfsynt's stderr without the --verbose lines, else its exit code.
  std::optional<std::string> error;
  // From --verbose: median over the repeats of the internal time. Missing when
  // any repeat lacks one, or a repeat timed out.
  std::optional<std::uint64_t> ltlfsynt_internal_ns;
  std::optional<std::uint64_t> ltlfsynt_max_ns;  // max over the finished repeats
  std::vector<std::uint64_t> ltlfsynt_repetition_ns;  // every finished repeat, in order
  // The --verbose stage sum of every finished repeat that printed stage lines,
  // in order. It can be shorter than ltlfsynt_repetition_ns (a repeat without
  // stage lines) and is empty when none had any; the median above stays
  // missing in those cases.
  std::vector<std::uint64_t> ltlfsynt_internal_repetition_ns;
};

// Per (family, subject) running summary state, folded into a SummaryRow at
// the end of the sweep (PRD item 4: "per (family, method), best time at the
// largest n that completed").
struct SubjectProgress {
  bool completed_any = false;
  std::int64_t largest_n = 0;
  std::uint64_t best_time_ns = 0;      // wall_total at largest_n
  std::uint64_t construction_ns = 0;   // automaton_construction + product_construction, same n
  std::optional<std::uint64_t> product_states;
  std::optional<std::uint64_t> product_mtdfa_roots;
};

struct SummaryRow {
  std::string family;
  std::string subject;
  std::string tier;
  std::optional<std::int64_t> largest_n_completed;
  std::optional<std::uint64_t> best_time_ns;
  std::optional<std::uint64_t> construction_ns;
  std::optional<double> speedup_vs_mtdfa_product;
  std::optional<std::uint64_t> product_states;
  std::optional<std::uint64_t> product_mtdfa_roots;
};

// ---------------------------------------------------------------------------
// The ltlfsynt T1 race (PRD "The ltlfsynt T1 race", Stop-list item 4).
// Subprocess idiom follows tests/ltlfsynt_oracle_test.cpp's RunSubprocess /
// ShellQuote (duplicated here rather than shared across translation units,
// this project's precedent for CLI-facing subprocess helpers).
// ---------------------------------------------------------------------------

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

struct SubprocessResult {
  int exit_code = -1;
  std::string stdout_text;
  std::string stderr_text;  // all of stderr (ltlfsynt --verbose reports there)
  bool timed_out = false;
};

SubprocessResult RunSubprocessCaptured(const std::string& binary,
                                       const std::vector<std::string>& args,
                                       unsigned timeout_secs) {
  const std::string out_path =
      ltlf_ek::detail::temp_template("ltlf_ek_bench_ltlfsynt");
  char out_buf[4096];
  std::snprintf(out_buf, sizeof(out_buf), "%s", out_path.c_str());
  const int fd = mkstemp(out_buf);
  if (fd >= 0) close(fd);
  const std::string capture_path = out_buf;
  const std::string err_path = capture_path + ".err";

  std::ostringstream cmd;
  cmd << "timeout " << timeout_secs << "s " << ShellQuote(binary);
  for (const auto& a : args) cmd << " " << ShellQuote(a);
  cmd << " >" << ShellQuote(capture_path) << " 2>" << ShellQuote(err_path);
  const int rc = std::system(cmd.str().c_str());

  SubprocessResult result;
  result.exit_code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
  if ((WIFEXITED(rc) && WEXITSTATUS(rc) == 124) || WIFSIGNALED(rc))
    result.timed_out = true;
  std::ifstream in(capture_path);
  std::ostringstream ss;
  ss << in.rdbuf();
  result.stdout_text = ss.str();
  std::remove(capture_path.c_str());
  {
    std::ifstream err(err_path);
    std::ostringstream es;
    es << err.rdbuf();
    result.stderr_text = es.str();
  }
  std::remove(err_path.c_str());
  return result;
}

// The stderr lines that are not `ltlfsynt --verbose` stage or progress chatter:
// what ltlfsynt says when it fails, as it did before --verbose was added.
std::string StripLtlfsyntVerboseLines(const std::string& stderr_text) {
  static const char* const chatter[] = {
      "using ", "formula simplified to", "the following signals",
      "new formula:", "starting ", "translation to ", "translation produced ",
      "MTDFA game "};
  std::istringstream in(stderr_text);
  std::string line, kept;
  while (std::getline(in, line)) {
    bool is_chatter = line.rfind("  ", 0) == 0 ||
                      line.find(" took ") != std::string::npos ||
                      line.find(" created in ") != std::string::npos;
    for (const char* prefix : chatter)
      if (line.rfind(prefix, 0) == 0) is_chatter = true;
    if (!is_chatter) kept += line + "\n";
  }
  return kept;
}

// Bare "ltlfsynt --version" runnability probe, same idiom as the test suite.
bool IsRunnable(const std::string& binary) {
  if (binary.empty()) return false;
  std::ostringstream cmd;
  cmd << ShellQuote(binary) << " --version >/dev/null 2>&1";
  const int rc = std::system(cmd.str().c_str());
  return WIFEXITED(rc) && WEXITSTATUS(rc) == 0;
}

// PRD "ltlfsynt invocation": --ltlfsynt=<absolute path> first; if absent,
// this developer's addition is to also try the CMake-resolved
// LTLFSYNT_BINARY default (same find_program(ltlfsynt HINTS SPOT_ROOT/bin)
// tests/ltlfsynt_oracle_test.cpp already relies on); only then the bare
// name, matching the PRD's literal "if absent and the bare name does not
// resolve, skip the race" -- resolution order is a sharpening, not a
// contract change (PRD "Developer comments").
std::string ResolveLtlfsyntBinary(const std::optional<std::string>& flag) {
  if (flag && IsRunnable(*flag)) return *flag;
#ifdef LTLFSYNT_BINARY
  if (IsRunnable(LTLFSYNT_BINARY)) return LTLFSYNT_BINARY;
#endif
  if (IsRunnable("ltlfsynt")) return "ltlfsynt";
  return "";
}

// ---------------------------------------------------------------------------
// Provenance (PRD "Phase 2 (cont.)": machine, ldd-resolved Spot version,
// repo commit, timeout, repetition count, date, plus the CMake build type
// this developer added since the runner's own binary is a build artifact
// whose optimisation level affects every timing in the report).
// ---------------------------------------------------------------------------

std::string RunCaptureStdout(const std::string& cmd) {
  std::array<char, 4096> buf{};
  std::string out;
  FILE* pipe = popen(cmd.c_str(), "r");
  if (!pipe) return "";
  while (fgets(buf.data(), static_cast<int>(buf.size()), pipe))
    out += buf.data();
  pclose(pipe);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
    out.pop_back();
  return out;
}

// The actually-loaded libspot's path, resolved via ldd on this very binary
// -- NOT pkg-config's, which several shadowing Spot installs on this box
// (LD_LIBRARY_PATH) can silently disagree with (PRD "Phase 2 (cont.)").
std::string ResolveLoadedSpotPath() {
  char self_path[4096] = {0};
  const ssize_t n = readlink("/proc/self/exe", self_path, sizeof(self_path) - 1);
  if (n <= 0) return "";
  const std::string cmd = "ldd " + ShellQuote(std::string(self_path, n)) +
                          " 2>/dev/null | grep -i libspot";
  const std::string line = RunCaptureStdout(cmd);
  const std::size_t arrow = line.find("=>");
  if (arrow == std::string::npos) return line;  // best effort
  std::string path = line.substr(arrow + 2);
  const std::size_t paren = path.find('(');
  if (paren != std::string::npos) path = path.substr(0, paren);
  return ltlf_ek::detail::trim(path);
}

std::string IsoDateNow() {
  const std::time_t t = std::time(nullptr);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&t));
  return buf;
}

std::string Hostname() {
  char buf[256] = {0};
  if (gethostname(buf, sizeof(buf) - 1) != 0) return "unknown";
  return buf;
}

// The CPU model as lscpu's "Model name" reports it, else the first "model name"
// line of /proc/cpuinfo (lscpu is not guaranteed in the container image): the
// hardware class that decides whether timings from two hostnames are comparable.
std::string CpuModel() {
  std::string model = RunCaptureStdout(
      "lscpu 2>/dev/null | sed -n 's/^Model name:[[:space:]]*//p' | head -n 1");
  if (model.empty())
    model = RunCaptureStdout(
        "sed -n 's/^model name[[:space:]]*:[[:space:]]*//p' /proc/cpuinfo 2>/dev/null"
        " | head -n 1");
  return model.empty() ? "unknown" : model;
}

// ---------------------------------------------------------------------------
// JSON writing --- hand-rolled, same escaping discipline as bench.cpp's
// WriteJsonString (duplicated: that helper is anonymous-namespace-local to
// bench.cpp, and this project's precedent is per-translation-unit
// duplication over a shared infra header for small CLI-only helpers).
// ---------------------------------------------------------------------------

void WriteJsonString(std::ostream& os, std::string_view s) {
  os << '"';
  for (const char c : s) {
    switch (c) {
      case '"': os << "\\\""; break;
      case '\\': os << "\\\\"; break;
      case '\n': os << "\\n"; break;
      case '\r': os << "\\r"; break;
      case '\t': os << "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          os << buf;
        } else {
          os << c;
        }
    }
  }
  os << '"';
}

void WriteJsonOptStr(std::ostream& os, const std::optional<std::string>& v) {
  if (!v) {
    os << "null";
  } else {
    WriteJsonString(os, *v);
  }
}

void WriteJsonOptU64(std::ostream& os, const std::optional<std::uint64_t>& v) {
  if (!v) os << "null"; else os << *v;
}

// `,"key":[v0,v1,...]`
void WriteJsonU64List(std::ostream& os, const char* key,
                      const std::vector<std::uint64_t>& v) {
  os << ",\"" << key << "\":[";
  for (std::size_t i = 0; i < v.size(); ++i) os << (i ? "," : "") << v[i];
  os << "]";
}

void WriteJsonOptI64(std::ostream& os, const std::optional<std::int64_t>& v) {
  if (!v) os << "null"; else os << *v;
}

void WriteJsonOptDouble(std::ostream& os, const std::optional<double>& v) {
  if (!v) os << "null"; else os << *v;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const CliArgs args = ParseArgs(argc, argv);

    const std::string default_out =
        std::string(LTLF_EK_REPO_ROOT) + "/build/benchout/report.json";
    const fs::path out_path =
        ResolveAndValidateOutPath(args.out.value_or(default_out), "--out");
    std::optional<fs::path> xlsx_path;
    if (args.xlsx) xlsx_path = ResolveAndValidateOutPath(*args.xlsx, "--xlsx");

    const std::vector<const BenchFamily*> families = SelectFamilies(args.families);
    const std::vector<const BenchSubject*> subjects = SelectSubjects(args.subjects);
    if (families.empty()) throw UsageError("--families selected zero families");
    if (subjects.empty()) throw UsageError("--subjects selected zero subjects");

    const std::string ltlfsynt_binary = ResolveLtlfsyntBinary(args.ltlfsynt);

    // ---- provenance ----
    const std::string spot_version = spot::version();  // a real dynamic-link
        // call: resolved at runtime through whichever libspot.so the loader
        // actually picked, so this is already the "actually loaded" version,
        // not the headers this binary was compiled against.
    const std::string spot_resolved_path = ResolveLoadedSpotPath();
    const std::string repo_commit =
        RunCaptureStdout("git -C " + ShellQuote(LTLF_EK_REPO_ROOT) +
                         " rev-parse HEAD 2>/dev/null");
    const std::string date = IsoDateNow();
    const std::string hostname = Hostname();
    const std::string cpu_model = CpuModel();

    // ---- the sweep ----
    const auto sweep_start = std::chrono::steady_clock::now();
    const auto deadline =
        sweep_start + std::chrono::seconds(args.budget_seconds);
    bool stopped_early = false;
    int failed_mem_count = 0;   // failed repeats by kind, for provenance
    int failed_fail_count = 0;

    std::deque<BenchCase> case_store;  // never erased: stable references for
                                       // the whole process lifetime (see
                                       // RunCaseWithTimeout's doc comment).

    std::vector<TimingRow> timing_rows;
    std::vector<StructuralRow> structural_rows;
    std::vector<LtlfsyntRow> ltlfsynt_rows;
    std::vector<VerdictRow> verdict_rows;
    std::vector<CrossMethodDisagreement> disagreements;
    int declared_mismatch_count = 0, repetition_disagreement_count = 0;
    std::map<std::pair<std::string, std::string>, SubjectProgress> progress;  // (family, subject)

    auto stage_sum = [](const std::map<std::string, std::uint64_t>& mv,
                        std::initializer_list<Stage> stages) -> std::uint64_t {
      std::uint64_t total = 0;
      for (Stage s : stages) {
        const auto it = mv.find(std::string(stage_name(s)));
        if (it != mv.end()) total += it->second;
      }
      return total;
    };

    // Ordered (n, realizable) x family x subject: n ascending outer, so a
    // budget-exceeded stop still leaves broad low-n coverage across every
    // family/subject rather than exhausting the budget on one family (PRD
    // B6 "Sweep budget": "a partial workbook beats no workbook").
    for (std::int64_t n = args.n_min; n <= args.n_max && !stopped_early; ++n) {
      for (int realizable_i = 0; realizable_i <= 1 && !stopped_early; ++realizable_i) {
        const bool realizable = realizable_i != 0;
        const BenchParams params{{"n", n}, {"realizable", realizable_i}};

        for (const BenchFamily* family : families) {
          // A family starts at max(--n-min, its own floor).
          if (n < family->n_floor()) continue;
          if (std::chrono::steady_clock::now() >= deadline) {
            stopped_early = true;
            break;
          }

          case_store.push_back(family->instantiate(params));
          const BenchCase* c = &case_store.back();

          // Verdicts of this instance's finished cells, for the cross-method check.
          std::vector<std::pair<std::string, bool>> instance_verdicts;
          auto check_cross_method = [&] {
            CrossMethodDisagreement d{family->name(), n, realizable, {}, {}};
            for (const auto& [name, verdict] : instance_verdicts)
              (verdict ? d.realizable_by : d.unrealizable_by).push_back(name);
            if (d.realizable_by.empty() || d.unrealizable_by.empty()) return;
            std::string who;
            for (const auto& x : d.realizable_by) who += " " + x + "=REALIZABLE";
            for (const auto& x : d.unrealizable_by) who += " " + x + "=UNREALIZABLE";
            std::cerr << "*** cross-method verdict disagreement (Stop-list "
                         "item 4, theory finding): family=" << d.family
                      << " n=" << n << " realizable=" << realizable << who
                      << " ***\n";
            disagreements.push_back(std::move(d));
          };

          // The ltlfsynt race pairs with this case: its formula file is
          // written before the first repetition and removed after the last.
          const bool race = c->tier == ComparabilityTier::t1 && !ltlfsynt_binary.empty();
          std::optional<std::uint64_t> best_ns;
          std::vector<std::uint64_t> samples_ns, internal_samples_ns;
          bool internal_missing = false;
          std::optional<bool> synt_realizable;
          std::string failure_reason;
          bool any_success = false, any_timeout = false;
          std::string ins, outs, formula_path, write_error;
          char case_dir[4096] = "";
          bool formula_written = false;
          if (race) {
            const std::string phi_str = spot::str_psl(c->phi);
            const std::string reduced =
                "(" + c->psi_in.value_or("1") + ") -> (" + phi_str + ")";
            for (const auto& ap : c->vars.inputs()) ins += (ins.empty() ? "" : ",") + ap;
            for (const auto& ap : c->vars.outputs()) outs += (outs.empty() ? "" : ",") + ap;

            // The formula goes to ltlfsynt through a file: one argv string is
            // capped at MAX_ARG_STRLEN (128 KiB), and an enumerated psi_in passes that.
            std::snprintf(case_dir, sizeof(case_dir), "%s",
                          ltlf_ek::detail::temp_template("ltlf_ek_bench_case").c_str());
            if (!mkdtemp(case_dir)) {
              write_error = std::strerror(errno);
              case_dir[0] = '\0';
            }
            formula_path = std::string(case_dir) + "/reduced.ltlf";
            if (case_dir[0]) {
              std::ofstream f(formula_path);
              f << reduced << "\n";
              formula_written = static_cast<bool>(f);
              if (!formula_written) write_error = std::strerror(errno);
            }

          }
          auto run_ltlfsynt_once = [&] {
            const auto t0 = std::chrono::steady_clock::now();
            const SubprocessResult sr = RunSubprocessCaptured(
                ltlfsynt_binary,
                {"--ins=" + ins, "--outs=" + outs, "--semantics=Mealy",
                 "--verbose", "-F", formula_path},
                args.timeout_seconds);
            const auto t1 = std::chrono::steady_clock::now();
            if (sr.timed_out) {
              any_timeout = true;
              return;
            }
            any_success = true;
            const std::uint64_t ns = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0)
                    .count());
            samples_ns.push_back(ns);
            if (!best_ns || ns < *best_ns) best_ns = ns;
            synt_realizable =
                ltlf_ek::parse_ltlfsynt_verdict(sr.exit_code, sr.stdout_text);
            const ltlf_ek::LtlfsyntVerbose verbose =
                ltlf_ek::parse_ltlfsynt_verbose(sr.stderr_text);
            if (verbose.internal_ns)
              internal_samples_ns.push_back(*verbose.internal_ns);
            else
              internal_missing = true;
            if (!synt_realizable) {
              failure_reason = ltlf_ek::detail::trim(
                  StripLtlfsyntVerboseLines(sr.stderr_text).substr(0, 200));
              if (failure_reason.empty())
                failure_reason = "exit code " + std::to_string(sr.exit_code);
            }
          };

          // Repetition i runs every subject once, then the ltlfsynt race once,
          // before repetition i+1 starts: a load spike lands on all of them.
          std::vector<RepeatedResult> results(subjects.size());
          // The budget deadline is checked at the top of each repetition; a
          // case it interrupts is dropped whole, so a case overruns --budget
          // by at most one repetition.
          for (int rep = 0; rep < args.repeat; ++rep) {
            if (std::chrono::steady_clock::now() >= deadline) {
              stopped_early = true;
              break;
            }
            for (std::size_t si = 0; si < subjects.size(); ++si) {
              const TimedRunResult tr = RunCaseWithTimeout(
                  c, subjects[si], std::chrono::seconds(args.timeout_seconds));
              AddRepetition(results[si], c, subjects[si], rep, args.repeat, tr);
            }
            if (race && formula_written) run_ltlfsynt_once();
          }
          if (case_dir[0]) {
            std::remove(formula_path.c_str());
            rmdir(case_dir);
          }
          if (stopped_early) break;
          for (RepeatedResult& r : results) FinishRepeated(r);

          // --- the five-method subjects (or whichever --subjects picked) ---
          for (std::size_t si = 0; si < subjects.size(); ++si) {
            const BenchSubject* subject = subjects[si];
            const RepeatedResult& rr = results[si];

            failed_mem_count += rr.mem_failures;
            failed_fail_count += rr.fail_failures;
            if (rr.successes == 0) {
              // Every repeat timed out and/or crashed: a marker row (PRD
              // "Edge cases" "Timeout (Phase 2)" and "Phase 2 (cont. II)"),
              // never a silent absence and never an error that aborts the
              // sweep. Both can fire together (some repeats timed out,
              // others died) -- two marker rows, not a forced choice.
              if (rr.timeouts > 0) {
                timing_rows.push_back(TimingRow{
                    family->name(), n, realizable, subject->name(), "TIMEOUT",
                    static_cast<std::uint64_t>(args.timeout_seconds) * 1'000'000'000ull,
                    true});
              }
              if (rr.failures > 0) {
                // `fail` / `mem` failure: the child died by signal,
                // exited nonzero, or wrote a truncated payload. B2 rule 1 --
                // a failed cell yields a marker row, never a zero-valued
                // metric -- so this follows the "TIMEOUT" row's shape
                // exactly, just with a distinct key and the failure detail
                // folded into it.
                timing_rows.push_back(TimingRow{
                    family->name(), n, realizable, subject->name(),
                    std::string("FAILED_") +
                        FailureKindName(rr.last_failure_kind),
                    rr.min_failure_ns, false, std::nullopt,
                    rr.last_failure_detail});
              }
              // rr.successes == 0, rr.timeouts == 0, rr.failures == 0 means
              // the subject cleanly skipped every repeat (MONA absent, PRD
              // "Edge cases") -- absence, not a row (B2 rule 1).
              continue;
            }

            // The answers a subject can also give: unknown, an outcome of its
            // own (neither a failure nor a verdict mismatch).  The reason is
            // that of the first repetition; the repetitions are deterministic.
            // A cell is unknown only when no repetition answered; unknown beside
            // an answer is a repetition disagreement, like two different answers.
            const bool unknown_cell = !rr.unknown_reasons.empty() && rr.verdicts.empty();
            if (unknown_cell) {
              VerdictRow vr{family->name(), n, realizable, subject->name(),
                            std::nullopt, VerdictWord(c->expected_realizable)};
              vr.outcome = "unknown";
              vr.unknown_reason = ltlf_ek::unknown_reason_name(rr.unknown_reasons.front());
              vr.had_conflict = !rr.conflicts.empty() && rr.conflicts.front();
              verdict_rows.push_back(std::move(vr));
            } else if (!rr.verdicts.empty()) {
              VerdictRow vr{family->name(), n, realizable, subject->name(),
                            std::nullopt, VerdictWord(c->expected_realizable)};
              const bool first = rr.verdicts.front();
              if (!rr.unknown_reasons.empty()) vr.repetition_disagreement = true;
              // The unpruned baseline ignores knowledge and decides a different
              // game, so the declared (knowledge-game) verdict does not apply.
              const bool own_game = subject->name() != kUnprunedSubject;
              for (const bool v : rr.verdicts) {
                if (v != first) vr.repetition_disagreement = true;
                if (own_game && v != c->expected_realizable)
                  vr.declared_mismatch = true;
              }
              if (!vr.repetition_disagreement) vr.verdict = VerdictWord(first);
              if (!rr.conflicts.empty()) {
                if (!vr.repetition_disagreement)
                  vr.outcome = first ? "realizable" : "unrealizable";
                vr.had_conflict = rr.conflicts.front();
              }
              if (vr.repetition_disagreement) {
                ++repetition_disagreement_count;
                std::cerr << "*** repetition verdict disagreement (Stop-list "
                             "item 4, theory finding): family=" << family->name()
                          << " n=" << n << " realizable=" << realizable
                          << " subject=" << subject->name() << " ***\n";
              }
              if (vr.declared_mismatch) {
                ++declared_mismatch_count;
                std::cerr << "*** subject verdict differs from the declared "
                             "verdict (Stop-list item 4, theory finding): family="
                          << family->name() << " n=" << n
                          << " realizable=" << realizable
                          << " subject=" << subject->name()
                          << " declared=" << vr.declared_verdict
                          << " computed="
                          << (vr.verdict ? *vr.verdict : "INCONSISTENT") << " ***\n";
              }
              if (own_game && !vr.repetition_disagreement)
                instance_verdicts.emplace_back(subject->name(), first);
              verdict_rows.push_back(std::move(vr));
            }

            // Bucket the min-of-K values into timing (Stage) vs structural
            // (SizeMetric) rows.
            std::uint64_t wall_total = 0;
            bool any_timing = false;
            for (const auto& [key, value] : rr.min_values) {
              if (CanonicalMetricNames().count(key)) {
                structural_rows.push_back(
                    StructuralRow{family->name(), n, realizable, subject->name(),
                                 key, value});
              } else {
                timing_rows.push_back(TimingRow{family->name(), n, realizable,
                                                subject->name(), key, value,
                                                false,
                                                rr.median_values.at(key)});
                any_timing = true;
                if (CanonicalStageNames().count(key)) wall_total += value;
              }
            }
            // A subject that records only structural metrics (knowledge-sizes)
            // measured no time: no wall_total row rather than a zero one.
            if (any_timing) {
              timing_rows.push_back(TimingRow{family->name(), n, realizable,
                                              subject->name(), "wall_total",
                                              wall_total, false,
                                              rr.median_wall_total,
                                              std::nullopt, rr.max_wall_total,
                                              rr.wall_totals});
            }
            if (rr.timeouts > 0) {
              // Partial timeout: some repeats succeeded (used above for the
              // min), some did not -- flagged, not hidden, without
              // discarding the successful measurements (PRD "Edge cases":
              // "Structural rows already gathered for that case stay
              // valid").
              timing_rows.push_back(TimingRow{
                  family->name(), n, realizable, subject->name(),
                  "PARTIAL_TIMEOUT_" + std::to_string(rr.timeouts) + "_of_" +
                      std::to_string(args.repeat),
                  0, true});
            }
            if (rr.failures > 0) {
              // Partial failure: same shape as partial timeout, distinct
              // key, carrying the same rows-still-valid guarantee.
              timing_rows.push_back(TimingRow{
                  family->name(), n, realizable, subject->name(),
                  "PARTIAL_FAILED_" + std::to_string(rr.failures) + "_of_" +
                      std::to_string(args.repeat),
                  0, true, std::nullopt, rr.last_failure_detail});
            }

            // --- cross-method summary bookkeeping (only the historical
            // headline polarity, realizable=1; see this PRD's Developer
            // comments for the rationale) ---
            if (realizable && !rr.min_values.empty() && !unknown_cell) {
              SubjectProgress& p = progress[{family->name(), subject->name()}];
              if (n >= p.largest_n) {
                p.completed_any = true;
                p.largest_n = n;
                p.best_time_ns = wall_total;
                // OtfMtdfaProduct has no automaton_construction span (PRD
                // "Edge cases"): summed with 0 contribution rather than
                // compared bare, or the comparison flatters MtdfaProduct by
                // the spot::ltlf_to_mtdfa cost under test.
                p.construction_ns = stage_sum(
                    rr.min_values,
                    {Stage::automaton_construction, Stage::product_construction});
                const auto ps = rr.min_values.find(
                    std::string(size_metric_name(SizeMetric::product_states)));
                p.product_states = ps != rr.min_values.end()
                                       ? std::optional<std::uint64_t>(ps->second)
                                       : std::nullopt;
                const auto pmr = rr.min_values.find(std::string(
                    size_metric_name(SizeMetric::product_mtdfa_roots)));
                p.product_mtdfa_roots =
                    pmr != rr.min_values.end()
                        ? std::optional<std::uint64_t>(pmr->second)
                        : std::nullopt;
              }
            }
          }
          // --- the ltlfsynt T1 race (PRD "The ltlfsynt T1 race") ---
          if (c->tier != ComparabilityTier::t1) {
            ltlfsynt_rows.push_back(LtlfsyntRow{
                family->name(), n, realizable,
                std::string(comparability_tier_name(c->tier)), c->psi_in,
                "n/a -- by expressibility", std::nullopt, std::nullopt,
                std::nullopt, std::nullopt, false});
            check_cross_method();
            continue;
          }
          LtlfsyntRow row{family->name(),      n,  realizable,
                         std::string(comparability_tier_name(c->tier)),
                         c->psi_in,           "",  std::nullopt,
                         std::nullopt,         std::nullopt, std::nullopt, false};
          row.ek_verdict = c->expected_realizable ? "REALIZABLE" : "UNREALIZABLE";
          if (ltlfsynt_binary.empty()) {
            row.status = "skipped";
            ltlfsynt_rows.push_back(row);
            check_cross_method();
            continue;
          }
          if (!any_success) {
            row.status = any_timeout ? "timeout" : "error";
            if (!any_timeout)
              row.error = !formula_written
                              ? "could not write the formula file: " + write_error
                              : failure_reason;
          } else if (!synt_realizable) {
            row.status = "error";  // ltlfsynt ran but printed no verdict word
            row.error = failure_reason;
          } else {
            // Some repeats timed out: the samples are the fast survivors, so
            // the median is censored; the row says so rather than posing as ok.
            row.status = any_timeout ? "partial_timeout" : "ok";
            row.ltlfsynt_ns = best_ns;
            row.ltlfsynt_median_ns = Median(samples_ns);
            row.ltlfsynt_max_ns =
                *std::max_element(samples_ns.begin(), samples_ns.end());
            row.ltlfsynt_repetition_ns = samples_ns;
            row.ltlfsynt_internal_repetition_ns = internal_samples_ns;
            if (!any_timeout && !internal_missing)
              row.ltlfsynt_internal_ns = Median(internal_samples_ns);
            row.ltlfsynt_verdict = *synt_realizable ? "REALIZABLE" : "UNREALIZABLE";
            instance_verdicts.emplace_back("ltlfsynt", *synt_realizable);
            // Stop-list item 4: a verdict disagreement is an O5-class
            // theory finding, recorded prominently, never "fixed" here.
            if (*synt_realizable != c->expected_realizable) {
              row.verdict_mismatch = true;
              std::cerr << "*** ltlfsynt verdict disagreement (Stop-list "
                          "item 4, O5-class): family="
                       << family->name() << " n=" << n
                       << " realizable=" << realizable
                       << " ek=" << *row.ek_verdict
                       << " ltlfsynt=" << *row.ltlfsynt_verdict << " ***\n";
            }
          }
          ltlfsynt_rows.push_back(row);
          check_cross_method();
        }
      }
    }

    const auto sweep_end = std::chrono::steady_clock::now();
    const double sweep_wall_seconds =
        std::chrono::duration<double>(sweep_end - sweep_start).count();

    // ---- the cross-method summary table (PRD item 4) ----
    std::vector<SummaryRow> summary_rows;
    for (const BenchFamily* family : families) {
      for (const BenchSubject* subject : subjects) {
        const auto it = progress.find({family->name(), subject->name()});
        SummaryRow row;
        row.family = family->name();
        row.subject = subject->name();
        row.tier = "";  // filled below once a case for this family is known
        if (it == progress.end() || !it->second.completed_any) {
          summary_rows.push_back(row);
          continue;
        }
        const SubjectProgress& p = it->second;
        row.largest_n_completed = p.largest_n;
        row.best_time_ns = p.best_time_ns;
        row.construction_ns = p.construction_ns;
        row.product_states = p.product_states;
        row.product_mtdfa_roots = p.product_mtdfa_roots;
        const auto mtdfa_it = progress.find({family->name(), "mtdfa-product"});
        if (mtdfa_it != progress.end() && mtdfa_it->second.completed_any &&
            mtdfa_it->second.largest_n == p.largest_n &&
            p.best_time_ns > 0) {
          row.speedup_vs_mtdfa_product =
              static_cast<double>(mtdfa_it->second.best_time_ns) /
              static_cast<double>(p.best_time_ns);
        }
        summary_rows.push_back(row);
      }
    }
    // Fill each summary row's declared tier from the family (a family
    // declares one tier for every n/realizable it instantiates, B3).
    {
      std::map<std::string, std::string> tier_by_family;
      for (const auto& lr : ltlfsynt_rows) tier_by_family[lr.family] = lr.tier;
      for (auto& row : summary_rows) {
        const auto it = tier_by_family.find(row.family);
        if (it != tier_by_family.end()) row.tier = it->second;
      }
    }

    // ---- write the JSON report (always, even on a budget stop: "writes
    // what it has") ----
    fs::create_directories(out_path.parent_path());
    std::ostringstream json;
    json << "{\"provenance\":{";
    json << "\"machine\":"; WriteJsonString(json, hostname);
    json << ",\"cpu_model\":"; WriteJsonString(json, cpu_model);
    json << ",\"spot_version\":"; WriteJsonString(json, spot_version);
    json << ",\"spot_resolved_path\":"; WriteJsonString(json, spot_resolved_path);
    json << ",\"repo_commit\":"; WriteJsonString(json, repo_commit);
    json << ",\"cmake_build_type\":"; WriteJsonString(json, LTLF_EK_BUILD_TYPE);
    json << ",\"date\":"; WriteJsonString(json, date);
    json << ",\"timeout_seconds\":" << args.timeout_seconds;
    json << ",\"repeat\":" << args.repeat;
    json << ",\"budget_seconds\":" << args.budget_seconds;
    json << ",\"n_min\":" << args.n_min << ",\"n_max\":" << args.n_max;
    json << ",\"sweep_wall_seconds\":" << sweep_wall_seconds;
    json << ",\"stopped_early\":" << (stopped_early ? "true" : "false");
    json << ",\"families\":[";
    for (std::size_t i = 0; i < families.size(); ++i) {
      if (i) json << ",";
      WriteJsonString(json, families[i]->name());
    }
    json << "],\"subjects\":[";
    for (std::size_t i = 0; i < subjects.size(); ++i) {
      if (i) json << ",";
      WriteJsonString(json, subjects[i]->name());
    }
    json << "],\"ltlfsynt_binary\":"; WriteJsonString(json, ltlfsynt_binary);
    int mismatch_count = 0;
    for (const auto& lr : ltlfsynt_rows) if (lr.verdict_mismatch) ++mismatch_count;
    json << ",\"verdict_mismatch_count\":" << mismatch_count;
    json << ",\"failed_mem_count\":" << failed_mem_count;
    json << ",\"failed_fail_count\":" << failed_fail_count;
    json << ",\"declared_verdict_mismatch_count\":" << declared_mismatch_count;
    json << ",\"cross_method_disagreement_count\":" << disagreements.size();
    json << ",\"repetition_disagreement_count\":" << repetition_disagreement_count;
    json << "}";

    json << ",\"timings\":[";
    for (std::size_t i = 0; i < timing_rows.size(); ++i) {
      const TimingRow& r = timing_rows[i];
      if (i) json << ",";
      json << "{\"family\":"; WriteJsonString(json, r.family);
      json << ",\"n\":" << r.n << ",\"realizable\":" << (r.realizable ? "true" : "false");
      json << ",\"subject\":"; WriteJsonString(json, r.subject);
      json << ",\"stage\":"; WriteJsonString(json, r.stage);
      json << ",\"ns\":" << r.ns;
      json << ",\"median_ns\":"; WriteJsonOptU64(json, r.median_ns);
      json << ",\"timed_out\":" << (r.timed_out ? "true" : "false");
      if (r.max_ns) {
        json << ",\"max_ns\":" << *r.max_ns;
        WriteJsonU64List(json, "repetition_ns", r.repetition_ns);
      }
      if (r.failure_message) {
        json << ",\"failure_message\":";
        WriteJsonString(json, *r.failure_message);
      }
      json << "}";
    }
    json << "]";

    json << ",\"structural\":[";
    for (std::size_t i = 0; i < structural_rows.size(); ++i) {
      const StructuralRow& r = structural_rows[i];
      if (i) json << ",";
      json << "{\"family\":"; WriteJsonString(json, r.family);
      json << ",\"n\":" << r.n << ",\"realizable\":" << (r.realizable ? "true" : "false");
      json << ",\"subject\":"; WriteJsonString(json, r.subject);
      json << ",\"metric\":"; WriteJsonString(json, r.metric);
      json << ",\"value\":" << r.value << "}";
    }
    json << "]";

    json << ",\"verdicts\":[";
    for (std::size_t i = 0; i < verdict_rows.size(); ++i) {
      const VerdictRow& r = verdict_rows[i];
      if (i) json << ",";
      json << "{\"family\":"; WriteJsonString(json, r.family);
      json << ",\"n\":" << r.n << ",\"realizable\":" << (r.realizable ? "true" : "false");
      json << ",\"subject\":"; WriteJsonString(json, r.subject);
      json << ",\"verdict\":"; WriteJsonOptStr(json, r.verdict);
      json << ",\"declared_verdict\":"; WriteJsonString(json, r.declared_verdict);
      json << ",\"declared_mismatch\":" << (r.declared_mismatch ? "true" : "false");
      json << ",\"repetition_disagreement\":" << (r.repetition_disagreement ? "true" : "false");
      if (r.outcome) {
        json << ",\"outcome\":"; WriteJsonString(json, *r.outcome);
        json << ",\"unknown_reason\":"; WriteJsonOptStr(json, r.unknown_reason);
        json << ",\"had_conflict\":" << (*r.had_conflict ? "true" : "false");
      }
      json << "}";
    }
    json << "]";

    json << ",\"cross_method_disagreements\":[";
    for (std::size_t i = 0; i < disagreements.size(); ++i) {
      const CrossMethodDisagreement& d = disagreements[i];
      if (i) json << ",";
      json << "{\"family\":"; WriteJsonString(json, d.family);
      json << ",\"n\":" << d.n << ",\"realizable\":" << (d.realizable ? "true" : "false");
      json << ",\"realizable_by\":[";
      for (std::size_t j = 0; j < d.realizable_by.size(); ++j) {
        if (j) json << ",";
        WriteJsonString(json, d.realizable_by[j]);
      }
      json << "],\"unrealizable_by\":[";
      for (std::size_t j = 0; j < d.unrealizable_by.size(); ++j) {
        if (j) json << ",";
        WriteJsonString(json, d.unrealizable_by[j]);
      }
      json << "]}";
    }
    json << "]";

    json << ",\"ltlfsynt\":[";
    for (std::size_t i = 0; i < ltlfsynt_rows.size(); ++i) {
      const LtlfsyntRow& r = ltlfsynt_rows[i];
      if (i) json << ",";
      json << "{\"family\":"; WriteJsonString(json, r.family);
      json << ",\"n\":" << r.n << ",\"realizable\":" << (r.realizable ? "true" : "false");
      json << ",\"tier\":"; WriteJsonString(json, r.tier);
      json << ",\"psi_in\":"; WriteJsonOptStr(json, r.psi_in);
      json << ",\"status\":"; WriteJsonString(json, r.status);
      json << ",\"ek_verdict\":"; WriteJsonOptStr(json, r.ek_verdict);
      json << ",\"ltlfsynt_verdict\":"; WriteJsonOptStr(json, r.ltlfsynt_verdict);
      json << ",\"ltlfsynt_ns\":"; WriteJsonOptU64(json, r.ltlfsynt_ns);
      json << ",\"ltlfsynt_median_ns\":"; WriteJsonOptU64(json, r.ltlfsynt_median_ns);
      json << ",\"ltlfsynt_internal_ns\":"; WriteJsonOptU64(json, r.ltlfsynt_internal_ns);
      json << ",\"ltlfsynt_max_ns\":"; WriteJsonOptU64(json, r.ltlfsynt_max_ns);
      WriteJsonU64List(json, "ltlfsynt_repetition_ns", r.ltlfsynt_repetition_ns);
      WriteJsonU64List(json, "ltlfsynt_internal_repetition_ns",
                       r.ltlfsynt_internal_repetition_ns);
      json << ",\"verdict_mismatch\":" << (r.verdict_mismatch ? "true" : "false");
      json << ",\"error\":"; WriteJsonOptStr(json, r.error);
      json << "}";
    }
    json << "]";

    json << ",\"summary\":[";
    for (std::size_t i = 0; i < summary_rows.size(); ++i) {
      const SummaryRow& r = summary_rows[i];
      if (i) json << ",";
      json << "{\"family\":"; WriteJsonString(json, r.family);
      json << ",\"subject\":"; WriteJsonString(json, r.subject);
      json << ",\"tier\":"; WriteJsonString(json, r.tier);
      json << ",\"largest_n_completed\":"; WriteJsonOptI64(json, r.largest_n_completed);
      json << ",\"best_time_ns\":"; WriteJsonOptU64(json, r.best_time_ns);
      json << ",\"construction_ns\":"; WriteJsonOptU64(json, r.construction_ns);
      json << ",\"speedup_vs_mtdfa_product\":";
      WriteJsonOptDouble(json, r.speedup_vs_mtdfa_product);
      json << ",\"product_states\":"; WriteJsonOptU64(json, r.product_states);
      json << ",\"product_mtdfa_roots\":"; WriteJsonOptU64(json, r.product_mtdfa_roots);
      json << "}";
    }
    json << "]}";

    {
      std::ofstream out(out_path);
      if (!out) {
        std::cerr << "internal error: could not open --out for writing: "
                 << out_path << "\n";
        std::cerr << "--- accumulated report (last resort, not lost) ---\n"
                 << json.str() << "\n";
        return 1;
      }
      out << json.str();
    }
    std::cout << "ltlf-ek-bench: wrote " << out_path
             << (stopped_early ? " (sweep budget exceeded -- partial)" : "")
             << "\n";

    if (xlsx_path) {
      const std::string cmd = "python3 " + ShellQuote(LTLF_EK_BENCH_XLSX_SCRIPT) +
                              " " + ShellQuote(out_path.string()) + " " +
                              ShellQuote(xlsx_path->string());
      const int rc = std::system(cmd.c_str());
      const int code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
      if (code == 0) {
        std::cout << "ltlf-ek-bench: wrote " << *xlsx_path << "\n";
      } else if (code == 2) {
        std::cerr << "ltlf-ek-bench: WARNING -- openpyxl unavailable; "
                    "fell back to CSV next to "
                 << *xlsx_path
                 << " (the sweep itself is safe, see --out) \n";
      } else {
        std::cerr << "ltlf-ek-bench: WARNING -- xlsx export failed (exit "
                 << code << "); the sweep JSON at " << out_path
                 << " is unaffected\n";
      }
    }

    // A verdict finding is a theory finding, not a crash: the sweep above ran
    // to its end and the report is written; only the exit code says so.
    if (mismatch_count + declared_mismatch_count + repetition_disagreement_count > 0 ||
        !disagreements.empty()) {
      std::cerr << "ltlf-ek-bench: " << mismatch_count
                << " ltlfsynt verdict(s) differ from the declared verdict, "
                << declared_mismatch_count
                << " subject verdict(s) differ from the declared verdict, "
                << disagreements.size() << " cross-method disagreement(s), "
                << repetition_disagreement_count
                << " cell(s) with disagreeing repetitions\n";
      return kExitVerdictFinding;
    }
    // A `fail` (full or partial) is a finished sweep with a failed cell; `mem` alone is not.
    return failed_fail_count > 0 ? kExitFailCell : 0;
  } catch (const UsageError& e) {
    std::cerr << "usage error: " << e.what() << "\n";
    return 2;
  } catch (const std::exception& e) {
    std::cerr << "internal error: " << e.what() << "\n";
    return 1;
  }
}
