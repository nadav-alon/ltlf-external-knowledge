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

// Encodes phi's mirror as M2L-Str source (PRD "Novel mechanisms (a)"): each
// *future* operator becomes the rule of its *past* dual (Y/O/H/S/Trigger)
// evaluated against *decreasing* positions.  A temporal subformula psi has a
// MONA set S_psi, "the positions where psi holds" (Spot hash-conses, so the
// key is the spot::formula), pinned by its one-step rule
// `all1 p: (p in S_psi) <=> rule` -- f(p) is f's boolean structure over APs
// and `p in S_chi`:
//   X  f (weak): p=0 | f(p-1)         strong_X f: p>0 & f(p-1)
//   F f  (Once)         : f(p) | (p>0 & S(p-1))
//   G f  (Historically) : f(p) & (p=0 | S(p-1))
//   f1 U f2 (Since)     : f2(p) | (f1(p) & p>0 & S(p-1))
//   f1 R f2 (Trigger)   : f2(p) & (f1(p) | p=0 | S(p-1))
//   f1 M f2             : f2(p) & (f1(p) | (p>0 & S(p-1)))
//   f1 W f2             : (f1 U f2) | G f1
// Placement: psi used once has its set bound at the use site,
// `(ex2 S: pin & (p in S))`, so MONA projects it at once; psi used more than
// once has its set and rule under one top `ex2` (a shared psi's rule is
// emitted once; use sites are counted in the formula DAG).  X / X[!] over a
// purely boolean operand gets no set: it stays first-order, one fresh
// variable per occurrence.  The whole formula is
// `ex2 shared...: pins & (ex1 last: (all1 q: q<=last) & root(last))`, which
// has no witness on the empty string -- the non-empty-trace exclusion falls
// out of the encoding (def:mirror: "rev(w), |w|-1 |= mirror(phi)").
//
// Correctness: by induction on p each rule has exactly one solution (p = 0 is
// fixed; p depends only on p-1), so no `ex2` adds a choice; each rule is its
// operator's standard unfolding law (e.g. f1 S f2 == f2 | (f1 & Y(f1 S f2))),
// so S_psi is exactly where psi holds and the language is that of the
// first-order encoding (one fresh variable per occurrence), which MONA cannot
// compile on large formulas for its 16-bit variable index.
// tests/encode_mirror_equivalence_test.cpp keeps that encoding as the
// reference and has MONA decide the equivalence.
// Throws std::runtime_error on an LTLf operator this table does not cover
// (e.g. Star/Concat -- PSL-only, never produced by an LTLf formula); on an AP
// name starting with the reserved variable prefixes "_ekpos"
// and "_ekset"; and on an AP
// name MONA cannot take as a `var2` variable (a MONA keyword, or not a letter
// or '_' followed by letters, digits, '_' or apostrophes), since AP names are
// emitted raw into the MONA source.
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
