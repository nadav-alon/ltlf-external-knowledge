#pragma once

#include <string>
#include <vector>

#include <spot/tl/formula.hh>
#include <spot/twa/bdddict.hh>
#include <spot/twa/twagraph.hh>

// P2 of docs/prd/ltlf-to-nfa.md ("Novel mechanisms (a)"): the folded
// mirror -> M2L-Str encoder and the PastLtlfToDfa black box it feeds
// (glossary: "Formula mirror", "Reverse-language DFA (PastLtlfToDfa)").
// Internal `detail` helpers, not the public ltlf_to_nfa contract (Phase 3) --
// exposed via this header, rather than kept file-local, only so P2's
// language-equivalence checkpoint tests can drive the encoder and
// past_ltlf_to_dfa directly.
namespace ltlf_ek::detail {

// The M2L-Str source for phi's *mirror* (def:mirror), folded directly from a
// future-operator walk over `phi` -- never materialising a past-LTLf formula
// (Spot's spot::op has no Y/S/O/H).  `var_order` is the free `var2`
// declaration order used in `source`'s "var2 ...;" line (phi's AP support on
// the caller's dict, sorted for determinism); pass the SAME var_order to
// mona_output_to_dfa so guard bit positions map onto the right APs.
struct MirrorEncoding {
  std::string source;
  std::vector<std::string> var_order;
};

// Encodes phi's mirror as M2L-Str source (PRD "Novel mechanisms (a)"), in the
// set-variable form: one existentially quantified MONA set S_psi per
// *distinct* temporal subformula psi of phi (Spot formulas are hash-consed, so
// a repeated subformula is one set), meaning "the positions of rev(w) where
// psi's past dual holds".  Each set is pinned by its operator's one-step rule,
//   all1 p: (p in S_psi) <=> rule_psi(p),
// whose right side reads psi's operands at p and S_psi at p-1; boolean
// structure is written out over APs and "p in S_chi".  The formula is
//   ex2 S...: rules & (ex1 last: (all1 q: q<=last) & phi(last)),
// evaluating phi at rev(w)'s *last* position (def:mirror: "rev(w), |w|-1 |=
// mirror(phi)"), which has no witness for the empty string -- the non-empty-
// trace exclusion falls out of the encoding rather than being special-cased.
//
// Rules (f(p): the operand's clause at p; S(p-1): p's predecessor is in this
// operator's own set; decreasing positions = earlier in phi's future reading):
//   ap a       : "p in a" (written inline, no set)
//   X  f       : weak Yesterday       p=0 | f(p-1)
//   strong_X f : strong Yesterday     p>0 & f(p-1)
//   F f        : Once                 f(p) | (p>0 & S(p-1))
//   G f        : Historically         f(p) & (p=0 | S(p-1))
//   f1 U f2    : Since                f2(p) | (f1(p) & p>0 & S(p-1))
//   f1 R f2    : Trigger              f2(p) & (f1(p) | p=0 | S(p-1))
//   f1 M f2    : strong Trigger       f2(p) & (f1(p) | (p>0 & S(p-1)))
//   f1 W f2    : (f1 U f2) | G f1, both sets of their own (no set for W)
//
// Why the encoding is exact.  By induction on p, each rule has exactly one
// solution: at p=0 it mentions no set at p-1, so S_psi's membership of 0 is
// fixed by its operands, and membership of p depends only on p-1.  So the ex2
// adds no choice.  Each rule is the standard one-step unfolding of its past
// operator, e.g. f1 S f2 == f2 | (f1 & Y(f1 S f2)).  So S_psi is exactly the
// set of positions where psi's mirror holds, and the source defines the same
// language as the first-order encoding that gives each operator occurrence
// its own position variables -- which MONA cannot compile on large formulas,
// since every occurrence costs a variable index and repeated subformulas are
// copied (tests/support/first_order_mirror.hpp keeps it as the test oracle).
//
// Throws std::runtime_error on an LTLf operator this table does not cover
// (e.g. Star/Concat -- PSL-only, never produced by an LTLf formula); on an AP
// name starting with a reserved encoder prefix ("_ekpos" for position
// variables, "_ekset" for sets); and on an AP name MONA cannot take as a
// `var2` variable (a MONA keyword, or not a letter or '_' followed by letters,
// digits, '_' or apostrophes), since AP names are emitted raw into the MONA
// source.
MirrorEncoding encode_mirror(const spot::formula& phi);

// PastLtlfToDfa(Mirror(phi)) folded into one black box (alg:ltlftonfa lines
// alg:ltlftonfa:mirror + alg:ltlftonfa:mona): encode_mirror -> run_mona ->
// mona_output_to_dfa, then correct for a MONA M2L-Str compilation artifact
// (verified empirically, not documented by MONA): every M2L-Str automaton has
// exactly one extra, formula-independent leading state whose single
// unconditional (guard=true) out-edge consumes one letter before the real
// per-position processing begins (mona's "Initial state" reads one dummy
// letter that has no counterpart in the represented string).  Left alone,
// this shifts D's accepted length by one; past_ltlf_to_dfa strips it by
// re-pointing D's initial state at that single successor and purging the
// now-unreachable original initial state.
//
// Result: D, deterministic + complete, over `dict`'s registration of phi's AP
// support, with L(D) = { rev(w) : w,0 |= phi } (main.tex "PastLtlfToDfa
// (S154-159)").  Throws std::runtime_error if `mona` fails/is unparseable, or
// if the leading-state artifact does not have the assumed shape (a single
// guard=true out-edge) -- a signal the MONA compilation assumption above no
// longer holds, not something to silently paper over.
spot::twa_graph_ptr past_ltlf_to_dfa(const spot::formula& phi,
                                     const spot::bdd_dict_ptr& dict);

}  // namespace ltlf_ek::detail
