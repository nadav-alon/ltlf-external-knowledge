#include "ltlf_ek/detail/past_ltlf_to_dfa.hpp"

#include <algorithm>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>

#include <bddx.h>
#include <spot/tl/apcollect.hh>

#include "ltlf_ek/detail/mona_dfa.hpp"

namespace ltlf_ek::detail {

namespace {

// Reserved prefixes for the encoder's own MONA names: first-order position
// variables ("_ekpos<n>") and second-order set variables ("_ekset<n>", one per
// distinct temporal subformula).  Both are MONA identifiers and no MONA
// keyword, so every name built from them is a legal variable.  An AP name
// declared in `var2 ...;` must never start with either -- checked in
// encode_mirror before emitting any source.
constexpr char kFreshPrefix[] = "_ekpos";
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

bool IsTemporal(const spot::formula& f) {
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

[[noreturn]] void ThrowUncovered(const spot::formula& f) {
  throw std::runtime_error(
      "encode_mirror: LTLf operator '" + f.kindstr() +
      "' has no M2L-Str clause (past_ltlf_to_dfa.hpp's table covers "
      "ap/tt/ff/boolean/X/strong_X/F/G/U/R/W/M only)");
}

// The set-variable encoding of one formula (see past_ltlf_to_dfa.hpp's
// doc-comment for the rules and why they are exact).  Register(phi) first
// gives every distinct temporal subformula its set and its pinning rule,
// children before parents; At(f, pos) then reads f at a position variable,
// with every temporal subformula replaced by membership in its set.
class SetEncoder {
 public:
  // Gives each distinct temporal subformula of f a set and its rule.  Spot
  // formulas are hash-consed, so a subformula repeated in f is one key here.
  void Register(const spot::formula& f) {
    switch (f.kind()) {
      case spot::op::ap:
      case spot::op::tt:
      case spot::op::ff:
        return;
      case spot::op::Not:
      case spot::op::And:
      case spot::op::Or:
      case spot::op::Xor:
      case spot::op::Implies:
      case spot::op::Equiv:
        for (const spot::formula& child : f) Register(child);
        return;
      case spot::op::W: {
        const auto [since, historically] = WeakUntilParts(f);
        Register(since);
        Register(historically);
        return;
      }
      default:
        break;
    }
    if (!IsTemporal(f)) ThrowUncovered(f);
    if (sets_.count(f)) return;
    for (const spot::formula& child : f) Register(child);
    const std::string set = kSetPrefix + std::to_string(sets_.size());
    sets_.emplace(f, set);
    set_names_.push_back(set);
    const std::string p = Fresh();
    rules_.push_back("(all1 " + p + ": (" + p + " in " + set + ") <=> " +
                     Rule(f, set, p) + ")");
  }

  // f's clause at position variable `pos`: the boolean structure of f over
  // APs and, for each temporal subformula, membership of `pos` in its set.
  // f must have been Register()ed.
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
        return "(" + pos + " in " + sets_.at(f) + ")";
    }
  }

  std::string Fresh() { return kFreshPrefix + std::to_string(next_++); }

  const std::vector<std::string>& set_names() const { return set_names_; }
  const std::vector<std::string>& rules() const { return rules_; }

 private:
  // f1 W f2 == (f1 U f2) | G f1, so its mirror is Since or Historically.
  static std::pair<spot::formula, spot::formula> WeakUntilParts(
      const spot::formula& w) {
    return {spot::formula::U(w[0], w[1]), spot::formula::G(w[0])};
  }

  // "the predecessor q of pos satisfies `inner_at_q`" (`inner_at_q` reads q).
  // False at pos=0, so each rule pairs it with a "pos=0" alternative or guard.
  std::string AtPrevious(const std::string& inner_at_q, const std::string& q,
                         const std::string& pos) {
    return "(ex1 " + q + ": " + q + "=" + pos + "-1 & " + inner_at_q + ")";
  }

  // The one-step rule pinning `set` (f's set) at position variable p: f's
  // mirror dual at p, from its operands at p and f's own set at p-1.
  std::string Rule(const spot::formula& f, const std::string& set,
                   const std::string& p) {
    const std::string first = "(" + p + "=0)";
    const std::string later = "(~" + first + ")";
    const std::string q = Fresh();
    const std::string self_before =
        AtPrevious("(" + q + " in " + set + ")", q, p);
    switch (f.kind()) {
      case spot::op::X:  // weak Yesterday
        return "(" + first + " | " + AtPrevious(At(f[0], q), q, p) + ")";
      case spot::op::strong_X:  // strong Yesterday
        return "(" + later + " & " + AtPrevious(At(f[0], q), q, p) + ")";
      case spot::op::F:  // Once
        return "(" + At(f[0], p) + " | (" + later + " & " + self_before +
               "))";
      case spot::op::G:  // Historically
        return "(" + At(f[0], p) + " & (" + first + " | " + self_before +
               "))";
      case spot::op::U:  // Since
        return "(" + At(f[1], p) + " | (" + At(f[0], p) + " & " + later +
               " & " + self_before + "))";
      case spot::op::R:  // Trigger
        return "(" + At(f[1], p) + " & (" + At(f[0], p) + " | " + first +
               " | " + self_before + "))";
      case spot::op::M:  // strong Trigger
        return "(" + At(f[1], p) + " & (" + At(f[0], p) + " | (" + later +
               " & " + self_before + ")))";
      default:
        ThrowUncovered(f);
    }
  }

  std::unordered_map<spot::formula, std::string> sets_;
  std::vector<std::string> set_names_;
  std::vector<std::string> rules_;
  unsigned next_ = 0;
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
  encoder.Register(phi);
  // The mirror's evaluation point is rev(w)'s *last* position (def:mirror:
  // "rev(w), |w|-1 |= mirror(phi)").  "ex1 last: (all1 q: q<=last) & ..."
  // both selects that unique position and has no witness on the empty
  // string, so the non-empty-trace exclusion is a consequence of the
  // encoding, not a special case.
  const std::string last = encoder.Fresh();
  const std::string q = encoder.Fresh();
  std::string formula;
  if (!encoder.set_names().empty()) {
    formula = "ex2 ";
    for (std::size_t i = 0; i < encoder.set_names().size(); ++i)
      formula += (i ? ", " : "") + encoder.set_names()[i];
    formula += ": ";
    for (const std::string& rule : encoder.rules()) formula += rule + " & ";
  }
  formula += "(ex1 " + last + ": (all1 " + q + ": " + q + "<=" + last +
             ") & " + encoder.At(phi, last) + ")";
  const std::string formula_line = formula + ";\n";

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
