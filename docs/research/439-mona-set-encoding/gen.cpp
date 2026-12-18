// Dump encode_mirror's source for random LTLf formulas (W, M, R, X[!] included).
#include <fstream>
#include <spot/tl/randomltl.hh>
#include <spot/tl/defaultenv.hh>
#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"
int main() {
  spot::atomic_prop_set aps;
  for (const char* n : {"a", "b", "c"}) aps.insert(spot::formula::ap(n));
  spot::random_ltl r(&aps);
  { char o[] = "strongX=2,X=2,F=1,G=1,U=1,R=1,W=1,M=1,xor=1,implies=1,equiv=1"; if (r.parse_options(o)) return 1; }
  for (int i = 0; i < 300; ++i) {
    spot::formula f = r.generate(4 + i % 10);
    std::ofstream(std::string("rnd/") + std::to_string(i) + ".mona") << ltlf_ek::detail::encode_mirror(f).source;
  }
}
