#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"

#include <algorithm>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include <bddx.h>
#include <spot/tl/apcollect.hh>

#include "ltlf_ek/detail/mona_dfa.hpp"

namespace ltlf_ek::detail {

namespace {

// Reserved prefix for the encoder's own bound position variables (the fresh
// "j"/"k"/"__last" MONA quantifier names introduced per temporal operator).
// Must never collide with an AP name declared in `var2 ...;` -- checked in
// encode_mirror before emitting any source.
constexpr char kFreshPrefix[] = "_ekpos";

// Reserved prefix for the encoder's MONA set variables, one per temporal
// subformula that has a set.
constexpr char kSetPrefix[] = "_ekset";

// Names MONA 1.4-18 refuses as a `var2` declaration, derived by feeding each
// candidate word to `mona` as `m2l-str; var2 <name>; ex1 k: k in <name>;`
// and keeping the ones that give a syntax error.  Words that read like
// keywords but MONA accepts as variable names (and, else, if, inf, init, is,
// mod, not, pconst, sup, then, ...) are deliberately absent.  The m2l-str /
// m2l-tree keywords are omitted because IsMonaIdentifier already rejects the
// '-'.  tests/encode_mirror_ap_names_test.cpp re-probes this list against the
// installed `mona`.
bool IsMonaKeyword(const std::string& name) {
  static const char* const kKeywords[] = {
      "all0",    "all1",   "all2",    "allpos",        "assert",
      "const",   "defaultwhere1",     "defaultwhere2", "empty",
      "ex0",     "ex1",    "ex2",     "execute",       "export",
      "false",   "guide",  "import",  "in",            "include",
      "inter",   "lastpos","macro",   "max",           "min",
      "notin",   "pred",   "prefix",  "restrict",      "root",
      "sub",     "succ",   "tree",    "true",          "type",
      "union",   "universe","var0",   "var1",          "var2",
      "where",   "ws1s",   "ws2s"};
  return std::find_if(std::begin(kKeywords), std::end(kKeywords),
                      [&](const char* k) { return name == k; }) !=
         std::end(kKeywords);
}

// MONA identifier: a letter or underscore, then letters, digits, underscores
// or apostrophes.
bool IsMonaIdentifier(const std::string& name) {
  if (name.empty()) return false;
  auto alpha = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
  };
  if (!alpha(name[0])) return false;
  return std::all_of(name.begin() + 1, name.end(), [&](char c) {
    return alpha(c) || (c >= '0' && c <= '9') || c == '\'';
  });
}

bool IsBoolean(const spot::formula& f) {
  switch (f.kind()) {
    case spot::op::ap:
    case spot::op::tt:
    case spot::op::ff:
      return true;
    case spot::op::Not:
    case spot::op::And:
    case spot::op::Or:
    case spot::op::Xor:
    case spot::op::Implies:
    case spot::op::Equiv:
      for (const spot::formula& child : f)
        if (!IsBoolean(child)) return false;
      return true;
    default:
      return false;
  }
}

[[noreturn]] void ThrowUncovered(const spot::formula& f) {
  throw std::runtime_error(
      "encode_mirror: LTLf operator '" + f.kindstr() +
      "' has no M2L-Str clause (past_ltlf_to_dfa.hpp's table covers "
      "ap/tt/ff/boolean/X/strong_X/F/G/U/R/W/M only)");
}

// The set-variable encoding of one formula (see past_ltlf_to_dfa.hpp's
// doc-comment for the rules and why they are exact).  CountUses(phi) first
// counts the use sites of every temporal subformula; At(f, pos) then reads f
// at a position variable, with each temporal subformula replaced by
// membership in its set: bound at its use site when used once, listed for the
// top `ex2` when used more than once.  X over a boolean operand gets no set.
class SetEncoder {
 public:
  // Counts, for every temporal subformula of f that gets a set, its use
  // sites in f's DAG.  Boolean structure is inlined at each use, so it is
  // walked again at each occurrence; a temporal subformula's operands are
  // walked once, when its rule is first emitted.
  void CountUses(const spot::formula& f) {
    if (IsBoolean(f)) return;
    switch (f.kind()) {
      case spot::op::Not:
      case spot::op::And:
      case spot::op::Or:
      case spot::op::Xor:
      case spot::op::Implies:
      case spot::op::Equiv:
        for (const spot::formula& child : f) CountUses(child);
        return;
      case spot::op::W: {
        const auto [since, historically] = WeakUntilParts(f);
        CountUses(since);
        CountUses(historically);
        return;
      }
      default:
        break;
    }
    if (!HasSet(f)) {  // X over a boolean operand, or an uncovered operator
      if (!IsTemporal(f)) ThrowUncovered(f);
      return;
    }
    if (++uses_[f] > 1) return;
    for (const spot::formula& child : f) CountUses(child);
  }

  // f's clause at position variable `pos`.
  std::string At(const spot::formula& f, const std::string& pos) {
    switch (f.kind()) {
      case spot::op::ap:
        return "(" + pos + " in " + f.ap_name() + ")";
      case spot::op::tt:
        return "(true)";
      case spot::op::ff:
        return "(false)";
      case spot::op::Not:
        return "(~" + At(f[0], pos) + ")";
      case spot::op::And: {
        std::string s = "(true";
        for (const spot::formula& child : f) s += " & " + At(child, pos);
        return s + ")";
      }
      case spot::op::Or: {
        std::string s = "(false";
        for (const spot::formula& child : f) s += " | " + At(child, pos);
        return s + ")";
      }
      case spot::op::Xor:
        return "(~(" + At(f[0], pos) + " <=> " + At(f[1], pos) + "))";
      case spot::op::Implies:
        return "(" + At(f[0], pos) + " => " + At(f[1], pos) + ")";
      case spot::op::Equiv:
        return "(" + At(f[0], pos) + " <=> " + At(f[1], pos) + ")";
      case spot::op::W: {
        const auto [since, historically] = WeakUntilParts(f);
        return "(" + At(since, pos) + " | " + At(historically, pos) + ")";
      }
      default:
        break;
    }
    if (!IsTemporal(f)) ThrowUncovered(f);
    if (!HasSet(f)) return FirstOrderPrevious(f, pos);
    if (uses_.at(f) == 1) {
      // Used once: bind the set here, so MONA projects it at once.
      const std::string set = NewSetName();
      return "(ex2 " + set + ": " + Pin(f, set) + " & (" + pos + " in " + set +
             "))";
    }
    auto it = shared_.find(f);
    if (it == shared_.end()) {
      const std::string set = NewSetName();
      it = shared_.emplace(f, set).first;
      const std::size_t slot = shared_names_.size();
      shared_names_.push_back(set);
      shared_pins_.emplace_back();
      shared_pins_[slot] = Pin(f, set);
    }
    return "(" + pos + " in " + it->second + ")";
  }

  std::string Fresh() { return kFreshPrefix + std::to_string(next_++); }

  // The `ex2 S...: pin & pin & ` prefix for the shared sets (empty if none).
  std::string SharedPrefix() const {
    if (shared_names_.empty()) return "";
    std::string s = "ex2 ";
    for (std::size_t i = 0; i < shared_names_.size(); ++i)
      s += (i ? ", " : "") + shared_names_[i];
    s += ": ";
    for (const std::string& pin : shared_pins_) s += pin + " & ";
    return s;
  }

 private:
  static bool IsTemporal(const spot::formula& f) {
    switch (f.kind()) {
      case spot::op::X:
      case spot::op::strong_X:
      case spot::op::F:
      case spot::op::G:
      case spot::op::U:
      case spot::op::R:
      case spot::op::M:
        return true;
      default:
        return false;
    }
  }

  // Every temporal operator gets a set, except X / X[!] over a boolean
  // operand, which stays first-order.
  static bool HasSet(const spot::formula& f) {
    if (!IsTemporal(f)) return false;
    const bool next = f.kind() == spot::op::X || f.kind() == spot::op::strong_X;
    return !(next && IsBoolean(f[0]));
  }

  // f1 W f2 == (f1 U f2) | G f1, so its mirror is Since or Historically.
  static std::pair<spot::formula, spot::formula> WeakUntilParts(
      const spot::formula& w) {
    return {spot::formula::U(w[0], w[1]), spot::formula::G(w[0])};
  }

  std::string NewSetName() { return kSetPrefix + std::to_string(nsets_++); }

  // X / X[!] over a boolean operand, first-order: one fresh variable per
  // occurrence.  Weak Yesterday holds at pos=0; strong does not.
  std::string FirstOrderPrevious(const spot::formula& f,
                                 const std::string& pos) {
    const std::string j = Fresh();
    const std::string head = f.kind() == spot::op::X
                                 ? "(" + pos + "=0)"
                                 : "(~(" + pos + "=0))";
    const std::string connective = f.kind() == spot::op::X ? " | " : " & ";
    return "(" + head + connective + "(ex1 " + j + ": " + j + "=" + pos +
           "-1 & " + At(f[0], j) + "))";
  }

  // "all1 p: (p in set) <=> rule(p)": the one-step rule pinning f's set.
  std::string Pin(const spot::formula& f, const std::string& set) {
    const std::string p = Fresh();
    return "(all1 " + p + ": (" + p + " in " + set + ") <=> " +
           Rule(f, set, p) + ")";
  }

  // "the predecessor of pos is in `set`" -- false at pos=0.
  std::string SelfBefore(const std::string& set, const std::string& pos) {
    const std::string q = Fresh();
    return "(ex1 " + q + ": " + q + "=" + pos + "-1 & (" + q + " in " + set +
           "))";
  }

  // f's mirror dual at p, from its operands at p and f's own set at p-1.
  std::string Rule(const spot::formula& f, const std::string& set,
                   const std::string& p) {
    const std::string first = "(" + p + "=0)";
    const std::string later = "(~" + first + ")";
    switch (f.kind()) {
      case spot::op::X: {  // weak Yesterday
        const std::string q = Fresh();
        return "(" + first + " | (ex1 " + q + ": " + q + "=" + p + "-1 & " +
               At(f[0], q) + "))";
      }
      case spot::op::strong_X: {  // strong Yesterday
        const std::string q = Fresh();
        return "(" + later + " & (ex1 " + q + ": " + q + "=" + p + "-1 & " +
               At(f[0], q) + "))";
      }
      case spot::op::F:  // Once
        return "(" + At(f[0], p) + " | (" + later + " & " +
               SelfBefore(set, p) + "))";
      case spot::op::G:  // Historically
        return "(" + At(f[0], p) + " & (" + first + " | " +
               SelfBefore(set, p) + "))";
      case spot::op::U:  // Since
        return "(" + At(f[1], p) + " | (" + At(f[0], p) + " & " + later +
               " & " + SelfBefore(set, p) + "))";
      case spot::op::R:  // Trigger
        return "(" + At(f[1], p) + " & (" + At(f[0], p) + " | " + first +
               " | " + SelfBefore(set, p) + "))";
      case spot::op::M:  // strong Trigger
        return "(" + At(f[1], p) + " & (" + At(f[0], p) + " | (" + later +
               " & " + SelfBefore(set, p) + ")))";
      default:
        ThrowUncovered(f);
    }
  }

  std::unordered_map<spot::formula, unsigned> uses_;
  std::unordered_map<spot::formula, std::string> shared_;
  std::vector<std::string> shared_names_;
  std::vector<std::string> shared_pins_;
  unsigned next_ = 0;
  unsigned nsets_ = 0;
};

}  // namespace

MirrorEncoding encode_mirror(const spot::formula& phi) {
  // phi's AP support (as ltlf_to_dfa), sorted by name for a deterministic
  // "var2 ...;" declaration order shared with mona_output_to_dfa's
  // var_order.
  std::unique_ptr<spot::atomic_prop_set> aps(spot::atomic_prop_collect(phi));
  std::vector<std::string> var_order;
  for (const spot::formula& ap : *aps) var_order.push_back(ap.ap_name());
  std::sort(var_order.begin(), var_order.end());

  for (const std::string& name : var_order) {
    for (const char* prefix : {kFreshPrefix, kSetPrefix})
      if (name.rfind(prefix, 0) == 0)
        throw std::runtime_error(
            "encode_mirror: AP name '" + name +
            "' collides with the encoder's reserved variable prefix '" +
            std::string(prefix) + "'");
    if (!IsMonaIdentifier(name) || IsMonaKeyword(name))
      throw std::runtime_error(
          "encode_mirror: AP name '" + name +
          "' is not usable as a MONA variable (it is a MONA keyword or not "
          "a MONA identifier: a letter or '_' followed by letters, digits, "
          "'_' or apostrophes)");
  }

  SetEncoder encoder;
  encoder.CountUses(phi);
  // The mirror's evaluation point is rev(w)'s *last* position (def:mirror:
  // "rev(w), |w|-1 |= mirror(phi)").  "ex1 last: (all1 q: q<=last) & ..."
  // both selects that unique position and has no witness on the empty
  // string, so the non-empty-trace exclusion is a consequence of the
  // encoding, not a special case.
  const std::string last = encoder.Fresh();
  const std::string q = encoder.Fresh();
  const std::string root = encoder.At(phi, last);
  const std::string formula_line = encoder.SharedPrefix() + "(ex1 " + last +
                                   ": (all1 " + q + ": " + q + "<=" + last +
                                   ") & " + root + ");\n";

  std::string source = "m2l-str;\n";
  if (!var_order.empty()) {
    source += "var2 ";
    for (std::size_t i = 0; i < var_order.size(); ++i) {
      if (i) source += ", ";
      source += var_order[i];
    }
    source += ";\n";
  }
  source += formula_line;

  return MirrorEncoding{std::move(source), std::move(var_order)};
}

namespace {

// MONA compiles every M2L-Str formula with one extra leading state (see
// past_ltlf_to_dfa.hpp's doc-comment): the reported "Initial state" has
// exactly one out-edge, unconditional (guard=true), to the automaton's real
// initial state.  Re-points `d`'s init at that successor and purges the now-
// unreachable original init.  Throws if the assumed shape doesn't hold.
void StripMonaPreludeState(const spot::twa_graph_ptr& d) {
  const unsigned s0 = d->get_init_state_number();
  unsigned dst = 0;
  unsigned edge_count = 0;
  for (const auto& e : d->out(s0)) {
    ++edge_count;
    dst = e.dst;
    if (e.cond != bddtrue)
      throw std::runtime_error(
          "past_ltlf_to_dfa: MONA's leading state (the reported \"Initial "
          "state\") has a guard != true; the assumed MONA M2L-Str "
          "unconditional-prelude-edge artifact does not hold for this DFA");
  }
  if (edge_count != 1)
    throw std::runtime_error(
        "past_ltlf_to_dfa: MONA's leading state (the reported \"Initial "
        "state\") has " + std::to_string(edge_count) +
        " outgoing edge(s), expected exactly 1; the assumed MONA M2L-Str "
        "unconditional-prelude-edge artifact does not hold for this DFA");
  d->set_init_state(dst);
  d->purge_unreachable_states();
}

}  // namespace

spot::twa_graph_ptr past_ltlf_to_dfa(const spot::formula& phi,
                                     const spot::bdd_dict_ptr& dict) {
  const MirrorEncoding encoding = encode_mirror(phi);
  const std::string mona_out = run_mona(encoding.source);
  spot::twa_graph_ptr d =
      mona_output_to_dfa(mona_out, encoding.var_order, dict);
  StripMonaPreludeState(d);
  return d;
}

}  // namespace ltlf_ek::detail
