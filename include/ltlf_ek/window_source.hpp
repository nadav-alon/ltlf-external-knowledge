#pragma once

#include <random>
#include <string>
#include <vector>

namespace ltlf_ek {

// The co-generated (T_in, psi_in) family (docs/prd/generated-corpus-oracle.md):
// one bounded-memory source, Iknown_t a total boolean function f
// of the window of signals s_t .. s_{t-d} (s_{<0} = false), seen
// two ways.  window_tin_file is the table T_in whose state is the last d
// window letters; window_psi_in is the safety formula in the guarded
// weak-X shape: pure safety, each clause "the window seen so far
// -> weak X^i of the value f gives k", with the window cut short at the start
// (ifree_{<0} = false) and no strong X, so a total strategy imposes safety
// only (the delay member at d = 1 is (!k) & G(a -> X k) & G(!a -> X !k)).  The two denote the same language by
// construction, so an external psi_in is declared as data, never inferred
// from the transducer (comparability tier t1).
//
// Window signals are a0, a1, ... for T_in (the one known input is k); the
// T_out side (window_tout_file / window_psi_out) is the same shape over
// caller-named signals `sources` (Ifree, Ofree, or k) with the known output x
// as `target`, so the known output is a function of a window of signals the
// controller reads (T_out reads Sigma0 = I u Ofree).

// The four members of the bounded-memory family.
enum class WindowKind { kConst, kCopy, kDelay, kWindow };

// The lowercase name of `kind` ("const", "copy", "delay", "window").
const char* WindowKindName(WindowKind kind);

// The bounded-memory source: which Iknown, window depth, boolean function.
struct WindowSource {
  WindowKind kind = WindowKind::kConst;
  int free_inputs = 1;  // m, the number of window signals
  int depth = 0;        // d
  // Truth table of f, indexed by bit j*m + v = value of window signal v at
  // position t-j.
  std::vector<bool> table;
  // Window signals in bit order; empty = a0..a<free_inputs-1> (T_in).
  std::vector<std::string> sources;
  // The known atom f sets ("k" for T_in, "x" for T_out).
  std::string target = "k";
};

// The window source's free input number `v`: "a<v>".
std::string free_input_name(int v);

// X^n(inner) with weak X.
std::string weak_next(int n, const std::string& inner);

// The delay member (k_t = a0_{t-depth}) at `depth` >= 1: one free input.
WindowSource delay_window_source(int depth);

// A random member of the family, drawn from `rng`.
WindowSource draw_window_source(std::mt19937& rng);

// A random output-knowledge member: the known output x is a function of a
// window of `readable` signals (T_out reads Sigma0 = I u Ofree, so the caller
// passes Ifree u Ofree, plus k in both-transducer mode).  Same members and
// bounds as draw_window_source; copy/delay pick their one source uniformly
// from `readable`.  `target` is "x".  Precondition: `readable` is non-empty
// and its names are distinct; otherwise std::invalid_argument is thrown.
WindowSource draw_output_window_source(std::mt19937& rng,
                                       const std::vector<std::string>& readable);

// The HOA + %%LAMBDA text of the table of `src`, over `sources`, setting
// `target` (input file format of parse_transducer): state = the last d window
// letters.
std::string window_tin_file(const WindowSource& src);

// The LTLf safety formula of `src`, over `sources`, constraining `target`.
std::string window_psi_in(const WindowSource& src);

// The HOA + %%LAMBDA text of the table T_out of `src` (parse_transducer
// format, Role::t_out): state = the last d letters of the sources.
std::string window_tout_file(const WindowSource& src);

// The LTLf psi_out of `src`: window_psi_in's guarded weak-X shape with
// target x.  Weak X only, never X[!].
std::string window_psi_out(const WindowSource& src);

}  // namespace ltlf_ek
