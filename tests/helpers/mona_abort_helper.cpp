// Stands in for a `mona` that prints its diagnostic through stdio and then
// aborts (tests/mona_dfa_test.cpp). Unlike a shell `echo`, printf buffers when
// stdout is a file, so the line survives abort() only if stdout is unbuffered
// (run_mona's `stdbuf -o0`).
#include <cstdio>
#include <cstdlib>

int main() {
  std::printf("bdd.c:1283: failed invariant\n");
  std::fprintf(stderr, "to stderr\n");
  std::abort();
}
