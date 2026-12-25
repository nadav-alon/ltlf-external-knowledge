// Runs the nfa-product-nk subject per case with EK_DUMP_PHI/EK_DUMP_STOP set, so the
// patched past_ltlf_to_dfa records its exact input formula and stops before MONA.
#include <cstdlib>
#include <iostream>
#include "ltlf_ek/bench_suite.hpp"
using namespace ltlf_ek;
int main(int c, char** a) {
  setenv("EK_DUMP_STOP", "1", 1);
  for (int i = 1; i + 2 < c; i += 3)
    for (auto& f : bench_families()) if (f->name() == a[i])
      for (auto& p : f->sweep(atoi(a[i+1]), atoi(a[i+2]))) {
        std::string n = std::string("phi/") + a[i]; for (auto& [k, v] : p) n += "-" + k + std::to_string(v);
        setenv("EK_DUMP_PHI", n.c_str(), 1);
        for (auto& s : bench_subjects()) if (s->name() == "nfa-product-nk")
          try { run_bench_case(f->instantiate(p), *s); std::cout << n << " no stop (skipped?)\n"; } catch (std::exception& e) { std::cout << n << " " << e.what() << "\n"; }
      }
}
