#include <stdexcept>
#include <string>

#include <gtest/gtest.h>
#include <spot/tl/formula.hh>

#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"

// encode_mirror emits AP names raw into MONA source, so it must reject a name
// MONA cannot take as a variable instead of emitting broken source.
namespace {

using ltlf_ek::detail::encode_mirror;

TEST(EncodeMirrorApNames, RejectsMonaKeyword) {
  EXPECT_THROW(encode_mirror(spot::formula::ap("in")), std::runtime_error);
  EXPECT_THROW(encode_mirror(spot::formula::ap("all1")), std::runtime_error);
}

TEST(EncodeMirrorApNames, RejectsNonIdentifier) {
  EXPECT_THROW(encode_mirror(spot::formula::ap("a b")), std::runtime_error);
  EXPECT_THROW(encode_mirror(spot::formula::ap("1a")), std::runtime_error);
  EXPECT_THROW(encode_mirror(spot::formula::ap("a.b")), std::runtime_error);
}

TEST(EncodeMirrorApNames, AcceptsPlainIdentifier) {
  EXPECT_NO_THROW(encode_mirror(spot::formula::ap("p_1")));
}

}  // namespace
