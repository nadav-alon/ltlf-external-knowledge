#pragma once

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include <gtest/gtest.h>
#include <spot/tl/formula.hh>

#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"
#include "ltlf_ek/detail/util.hpp"

// The reference for encode_mirror: the first-order M2L-Str encoding of phi's
// mirror, one fresh MONA position variable per past-operator occurrence, read
// straight off each operator's semantics.  It is the oracle the set-variable
// encoding is checked against, and lives in the tests only: on large formulas
// it exceeds MONA's fixed variable-index limit, which is why encode_mirror
// does not emit it.
namespace ltlf_ek::test_support {

class FirstOrderMirror {
 public:
  // The clause holding at mirror position `pos` iff f holds at the
  // corresponding original position.
  std::string Trans(const spot::formula& f, const std::string& pos) {
    switch (f.kind()) {
      case spot::op::ap:
        return "(" + pos + " in " + f.ap_name() + ")";
      case spot::op::tt:
        return "(true)";
      case spot::op::ff:
        return "(false)";
      case spot::op::Not:
        return "(~" + Trans(f[0], pos) + ")";
      case spot::op::And: {
        std::string s = "(true";
        for (const spot::formula& child : f) s += " & " + Trans(child, pos);
        return s + ")";
      }
      case spot::op::Or: {
        std::string s = "(false";
        for (const spot::formula& child : f) s += " | " + Trans(child, pos);
        return s + ")";
      }
      case spot::op::Xor:
        return "(~(" + Trans(f[0], pos) + " <=> " + Trans(f[1], pos) + "))";
      case spot::op::Implies:
        return "(" + Trans(f[0], pos) + " => " + Trans(f[1], pos) + ")";
      case spot::op::Equiv:
        return "(" + Trans(f[0], pos) + " <=> " + Trans(f[1], pos) + ")";
      case spot::op::X: {  // weak Yesterday
        const std::string j = Fresh();
        return "((" + pos + "=0) | (ex1 " + j + ": " + j + "=" + pos +
               "-1 & " + Trans(f[0], j) + "))";
      }
      case spot::op::strong_X: {  // strong Yesterday
        const std::string j = Fresh();
        return "(~(" + pos + "=0) & (ex1 " + j + ": " + j + "=" + pos +
               "-1 & " + Trans(f[0], j) + "))";
      }
      case spot::op::F: {  // Once
        const std::string j = Fresh();
        return "(ex1 " + j + ": " + j + "<=" + pos + " & " + Trans(f[0], j) +
               ")";
      }
      case spot::op::G:  // Historically
        return Historically(f[0], pos);
      case spot::op::U:
        return Since(f[0], f[1], pos);
      case spot::op::R: {  // Trigger
        const std::string j = Fresh();
        const std::string k = Fresh();
        return "(all1 " + j + ": " + j + "<=" + pos + " => (" +
               Trans(f[1], j) + " | (ex1 " + k + ": (" + k + ">" + j + " & " +
               k + "<=" + pos + ") & " + Trans(f[0], k) + ")))";
      }
      case spot::op::W:
        return "(" + Since(f[0], f[1], pos) + " | " + Historically(f[0], pos) +
               ")";
      case spot::op::M: {  // some j<=pos has f1, f2 on [j, pos]
        const std::string j = Fresh();
        const std::string k = Fresh();
        return "(ex1 " + j + ": " + j + "<=" + pos + " & " + Trans(f[0], j) +
               " & (all1 " + k + ": (" + k + ">=" + j + " & " + k + "<=" +
               pos + ") => " + Trans(f[1], k) + "))";
      }
      default:
        throw std::runtime_error("FirstOrderMirror: no clause for '" +
                                 f.kindstr() + "'");
    }
  }

  // The whole mirror: phi at the last position of a non-empty string.
  std::string Formula(const spot::formula& phi) {
    const std::string last = Fresh();
    const std::string q = Fresh();
    return "ex1 " + last + ": (all1 " + q + ": " + q + "<=" + last + ") & " +
           Trans(phi, last);
  }

 private:
  // Distinct from encode_mirror's prefixes, so the two encodings can sit in
  // one MONA formula without one's names shadowing the other's.
  std::string Fresh() { return "_ekfo" + std::to_string(next_++); }

  std::string Historically(const spot::formula& f, const std::string& pos) {
    const std::string j = Fresh();
    return "(all1 " + j + ": " + j + "<=" + pos + " => " + Trans(f, j) + ")";
  }

  // Some j<=pos has f2, and f1 holds on (j, pos].
  std::string Since(const spot::formula& f1, const spot::formula& f2,
                    const std::string& pos) {
    const std::string j = Fresh();
    const std::string k = Fresh();
    return "(ex1 " + j + ": " + j + "<=" + pos + " & " + Trans(f2, j) +
           " & (all1 " + k + ": (" + k + ">" + j + " & " + k + "<=" + pos +
           ") => " + Trans(f1, k) + "))";
  }

  unsigned next_ = 0;
};

// Runs `mona -q` (with its analysis section, unlike detail::run_mona) on
// `source` and returns stdout and stderr together.
inline std::string RunMonaWithAnalysis(const std::string& source) {
  std::string in_path = detail::temp_template("ltlf_ek_fo_mirror");
  const int fd = mkstemp(in_path.data());
  if (fd < 0) throw std::runtime_error("mkstemp failed for " + in_path);
  close(fd);
  std::ofstream(in_path) << source;
  const std::string out_path = in_path + ".out";
  const std::string cmd =
      "mona -q '" + in_path + "' > '" + out_path + "' 2>&1";
  std::system(cmd.c_str());
  std::ifstream in(out_path);
  std::ostringstream out;
  out << in.rdbuf();
  std::remove(in_path.c_str());
  std::remove(out_path.c_str());
  return out.str();
}

// MONA decides "reference(reference_phi) <=> encode_mirror(encoded_phi)" over
// encoded_phi's APs: success iff it reports the equivalence valid.  The two
// formulas differ only in a test's negative control.
inline ::testing::AssertionResult MonaFindsEncodingsEquivalent(
    const spot::formula& reference_phi, const spot::formula& encoded_phi) {
  const detail::MirrorEncoding encoding = detail::encode_mirror(encoded_phi);
  const std::string& source = encoding.source;
  // encode_mirror's source is the header lines, then one formula line.
  const std::size_t body = source.rfind('\n', source.size() - 2) + 1;
  std::string set_formula = source.substr(body);
  set_formula = set_formula.substr(0, set_formula.rfind(';'));
  const std::string equivalence = source.substr(0, body) + "(" +
                                  FirstOrderMirror().Formula(reference_phi) +
                                  ") <=> (" + set_formula + ");\n";
  const std::string verdict = RunMonaWithAnalysis(equivalence);
  if (verdict.find("Formula is valid") != std::string::npos)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure()
         << "MONA did not find the first-order and set-variable encodings "
            "equivalent; its output:\n"
         << verdict;
}

inline ::testing::AssertionResult MonaFindsEncodingsEquivalent(
    const spot::formula& phi) {
  return MonaFindsEncodingsEquivalent(phi, phi);
}

}  // namespace ltlf_ek::test_support
