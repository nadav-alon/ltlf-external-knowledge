// enc FILE OUTPREFIX : writes OUTPREFIX.{A,B,C,D,E}.mona for the LTLf formula in FILE.
// F = C, except X/X[!] over a purely boolean operand stays first-order per occurrence.
// enc --random N DIR SEED : N random formulas (all operators) as DIR/i.
// A = lib encode_mirror (master, first-order). B = all sets, one ex2.
// C = single-use sets inline at the use site: "p in S" -> (ex2 S: rule_S & p in S); multi-use under top ex2.
// D = X/X[!] first-order per occurrence, other temporal sets under top ex2.
// E = D + C: X/X[!] first-order, single-use F/G/U/R/M sets inline, multi-use at top.
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <spot/tl/parse.hh>
#include <spot/tl/print.hh>
#include <spot/tl/randomltl.hh>
#include <spot/misc/random.hh>
#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"
using F = spot::formula; using str = std::string; using spot::op;
struct Enc {
  bool inl, xfo; int nv = 0, ns = 0, top = 0;
  std::map<F, int> uses; std::map<F, str> set; std::vector<str> names, rules;
  Enc(bool i, bool x) : inl(i), xfo(x) {}
  str v() { return "_ekpos" + std::to_string(nv++); }
  static bool isX(F f) { return f.is(op::X, op::strong_X); }
  bool boolX = false;  // variant F: C, but X/X[!] with a purely boolean operand is first-order
  bool fox(F f) { return isX(f) && (xfo || (boolX && f[0].is_boolean())); }
  // Count textual use sites in the DAG (each distinct set's rule is emitted once
  // when shared; an X expanded first-order is re-walked per occurrence).
  void count(F f) {
    if (f.is(op::ap) || f.is_tt() || f.is_ff()) return;
    if (f.is(op::W)) { count(F::U(f[0], f[1])); count(F::G(f[0])); return; }
    if (f.is(op::Not, op::And, op::Or, op::Xor) || f.is(op::Implies, op::Equiv) || fox(f)) { for (F c : f) count(c); return; }
    if (uses[f]++) return;
    for (F c : f) count(c);
  }
  str prev(str p, str q, str in) { return "(ex1 " + q + ": " + q + "=" + p + "-1 & " + in + ")"; }
  str X(F f, str p) { str q = v(); str a = prev(p, q, at(f[0], q));
    return f.is(op::X) ? "((" + p + "=0) | " + a + ")" : "(~(" + p + "=0) & " + a + ")"; }
  str rule(F f, str S) {
    str p = v(), r;
    if (isX(f)) r = X(f, p);
    else {
      str q = v(), z = "(" + p + "=0)", s = prev(p, q, "(" + q + " in " + S + ")");
      if (f.is(op::F)) r = "(" + at(f[0], p) + " | (~" + z + " & " + s + "))";
      else if (f.is(op::G)) r = "(" + at(f[0], p) + " & (" + z + " | " + s + "))";
      else if (f.is(op::U)) { str b = at(f[1], p); r = "(" + b + " | (" + at(f[0], p) + " & ~" + z + " & " + s + "))"; }
      else if (f.is(op::R)) { str b = at(f[1], p); r = "(" + b + " & (" + at(f[0], p) + " | " + z + " | " + s + "))"; }
      else if (f.is(op::M)) { str b = at(f[1], p); r = "(" + b + " & (" + at(f[0], p) + " | (~" + z + " & " + s + ")))"; }
      else throw std::runtime_error("op " + f.kindstr());
    }
    return "(all1 " + p + ": (" + p + " in " + S + ") <=> " + r + ")";
  }
  str at(F f, str p) {
    if (f.is(op::ap)) return "(" + p + " in " + f.ap_name() + ")";
    if (f.is_tt()) return "(true)"; if (f.is_ff()) return "(false)";
    if (f.is(op::Not)) return "(~" + at(f[0], p) + ")";
    if (f.is(op::And, op::Or)) { bool a = f.is(op::And); str s = a ? "(true" : "(false"; for (F c : f) s += (a ? " & " : " | ") + at(c, p); return s + ")"; }
    if (f.is(op::Xor)) return "(~(" + at(f[0], p) + " <=> " + at(f[1], p) + "))";
    if (f.is(op::Implies)) return "(" + at(f[0], p) + " => " + at(f[1], p) + ")";
    if (f.is(op::Equiv)) return "(" + at(f[0], p) + " <=> " + at(f[1], p) + ")";
    if (f.is(op::W)) return "(" + at(F::U(f[0], f[1]), p) + " | " + at(F::G(f[0]), p) + ")";
    if (fox(f)) return X(f, p);
    if (inl && uses.at(f) == 1) { str S = "_ekset" + std::to_string(ns++); str r = rule(f, S); return "(ex2 " + S + ": " + r + " & (" + p + " in " + S + "))"; }
    auto it = set.find(f);
    if (it == set.end()) {
      str S = "_ekset" + std::to_string(ns++); it = set.emplace(f, S).first; top++;
      str r = rule(f, S); names.push_back(S); rules.push_back(r); // children first
    }
    return "(" + p + " in " + it->second + ")";
  }
  str run(F phi) {
    count(phi); str l = v(), q = v(), body = at(phi, l), s;
    if (!names.empty()) { s = "ex2 "; for (size_t i = 0; i < names.size(); ++i) s += (i ? ", " : "") + names[i]; s += ": "; for (auto& r : rules) s += r + " & "; }
    return s + "(ex1 " + l + ": (all1 " + q + ": " + q + "<=" + l + ") & " + body + ")";
  }
};
int main(int c, char** a) {
  if (str(a[1]) == "--random") {
    spot::atomic_prop_set aps; for (auto n : {"a", "b", "c"}) aps.insert(F::ap(n));
    spot::random_ltl r(&aps); char o[] = "strongX=2,X=2,F=1,G=1,U=1,R=1,W=1,M=1,xor=1,implies=1,equiv=1"; r.parse_options(o); spot::srand(atoi(a[4]));
    std::map<str,int> seen;
    for (int i = 0; i < atoi(a[2]); ++i) { F f = r.generate(4 + i % 10); std::ofstream(str(a[3]) + "/" + std::to_string(i)) << spot::str_psl(f, true) << "\n";
      f.traverse([&](F g) { seen[g.kindstr()]++; return false; }); }
    for (auto& [k, n] : seen) std::cout << k << "=" << n << " "; std::cout << "\n"; return 0;
  }
  std::ifstream in(a[1]); str line; std::getline(in, line); F f = spot::parse_formula(line);
  auto A = ltlf_ek::detail::encode_mirror(f).source; auto nl = A.rfind("\n", A.size() - 2); str hdr = A.substr(0, nl + 1), fo = A.substr(nl + 1); fo = fo.substr(0, fo.rfind(';'));
  auto w = [&](str e, str body) { std::ofstream(str(a[2]) + "." + e + ".mona") << hdr << body << ";\n"; };
  w("A", fo);
  const char* n[] = {"B", "C", "D", "E", "F"}; 
  for (int i = 0; i < 5; ++i) { Enc e(i & 1 || i == 4, i == 2 || i == 3); e.boolX = i == 4; str b = e.run(f); w(n[i], b); w(str("eq") + n[i], "(" + fo + ") <=> (" + b + ")");
    std::cout << n[i] << ": sets=" << e.ns << " top=" << e.top << " fo=" << e.nv << "  "; }
  std::cout << "\n";
}
