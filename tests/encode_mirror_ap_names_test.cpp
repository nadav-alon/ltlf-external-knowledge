#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <spot/tl/formula.hh>
#include <spot/twa/bdddict.hh>

#include "ltlf_ek/detail/mona_dfa.hpp"
#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"
#include "ltlf_ek/ltlf_to_nfa.hpp"
#include "ltlf_ek/mtnfa.hpp"

// encode_mirror emits AP names raw into MONA source, so it must reject a name
// MONA cannot take as a variable instead of emitting broken source.  MONA
// itself is the oracle for which names those are.
namespace {

using ltlf_ek::detail::encode_mirror;
using ltlf_ek::detail::run_mona;

spot::formula Ap(const std::string& name) { return spot::formula::ap(name); }

// Does the installed `mona` take `name` as a `var2` variable?
bool MonaAccepts(const std::string& name) {
  try {
    run_mona("m2l-str;\nvar2 " + name + ";\nex1 k: k in " + name + ";\n");
    return true;
  } catch (const std::runtime_error&) {
    return false;
  }
}

// Every word that is, or reads like, a MONA keyword.
const std::vector<std::string>& Candidates() {
  static const std::vector<std::string> words = {
      "all0", "all1", "all2", "allpos", "and", "assert", "const",
      "defaultwhere1", "defaultwhere2", "else", "empty", "ex0", "ex1", "ex2",
      "execute", "export", "false", "guide", "if", "import", "in", "include",
      "inf", "init", "inter", "is", "lastpos", "macro", "max", "min", "mod",
      "not", "notin", "pconst", "pred", "prefix", "restrict", "root", "sub",
      "succ", "sup", "then", "tree", "true", "type", "union", "universe",
      "var0", "var1", "var2", "where", "ws1s", "ws2s"};
  return words;
}

TEST(EncodeMirrorApNames, RejectsExactlyTheKeywordsMonaRefuses) {
  for (const std::string& w : Candidates()) {
    if (MonaAccepts(w))
      EXPECT_NO_THROW(encode_mirror(Ap(w))) << w;
    else
      EXPECT_THROW(encode_mirror(Ap(w)), std::runtime_error) << w;
  }
}

TEST(EncodeMirrorApNames, RejectsRootWhichMonaRefuses) {
  EXPECT_THROW(encode_mirror(Ap("root")), std::runtime_error);
}

TEST(EncodeMirrorApNames, RejectsSuccWhichMonaRefuses) {
  EXPECT_THROW(encode_mirror(Ap("succ")), std::runtime_error);
}

TEST(EncodeMirrorApNames, AcceptsAndWhichMonaAccepts) {
  EXPECT_NO_THROW(encode_mirror(Ap("and")));
}

TEST(EncodeMirrorApNames, RejectsNameWithSpace) {
  EXPECT_THROW(encode_mirror(Ap("a b")), std::runtime_error);
}

TEST(EncodeMirrorApNames, RejectsNameStartingWithDigit) {
  EXPECT_THROW(encode_mirror(Ap("1a")), std::runtime_error);
}

TEST(EncodeMirrorApNames, RejectsNameWithDot) {
  EXPECT_THROW(encode_mirror(Ap("a.b")), std::runtime_error);
}

TEST(EncodeMirrorApNames, RejectsEmptyName) {
  EXPECT_THROW(encode_mirror(Ap("")), std::runtime_error);
}

TEST(EncodeMirrorApNames, StillRejectsReservedFreshPrefix) {
  EXPECT_THROW(encode_mirror(Ap("_ekpos1")), std::runtime_error);
}

TEST(EncodeMirrorApNames, MonaAcceptsEdgeIdentifiersTheCheckAccepts) {
  for (const char* name : {"_a", "A1", "a'", "p_1"}) {
    EXPECT_NO_THROW(encode_mirror(Ap(name))) << name;
    EXPECT_TRUE(MonaAccepts(name)) << name;
  }
}

TEST(EncodeMirrorApNames, LtlfToNfaRejectsMonaKeywordName) {
  EXPECT_THROW(ltlf_ek::ltlf_to_nfa(Ap("in"), spot::make_bdd_dict()),
               std::runtime_error);
}

TEST(EncodeMirrorApNames, LtlfToMtnfaRejectsMonaKeywordName) {
  EXPECT_THROW(ltlf_ek::ltlf_to_mtnfa(Ap("in"), spot::make_bdd_dict()),
               std::runtime_error);
}

}  // namespace
