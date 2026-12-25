#include "ltlf_ek/bounded_trace_check.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

#include <bddx.h>
#include <spot/twa/bdddict.hh>
#include <spot/twa/twagraph.hh>

namespace ltlf_ek {
namespace {

using Trace = std::vector<std::set<std::string>>;

bool eval(const spot::formula& f, const Trace& tr, std::size_t i);

// g holds at some j >= i and f holds at every k in [i, j).
bool until(const spot::formula& f, const spot::formula& g, const Trace& tr,
           std::size_t i) {
  for (std::size_t j = i; j < tr.size(); ++j) {
    if (eval(g, tr, j)) return true;
    if (!eval(f, tr, j)) return false;
  }
  return false;
}

// g holds at every j >= i, or f & g holds at some j with g on [i, j].
bool release(const spot::formula& f, const spot::formula& g, const Trace& tr,
             std::size_t i) {
  for (std::size_t j = i; j < tr.size(); ++j) {
    if (!eval(g, tr, j)) return false;
    if (eval(f, tr, j)) return true;
  }
  return true;
}

bool globally(const spot::formula& f, const Trace& tr, std::size_t i) {
  for (std::size_t j = i; j < tr.size(); ++j)
    if (!eval(f, tr, j)) return false;
  return true;
}

bool eval(const spot::formula& f, const Trace& tr, std::size_t i) {
  const std::size_t last = tr.size() - 1;
  switch (f.kind()) {
    case spot::op::tt: return true;
    case spot::op::ff: return false;
    case spot::op::ap: return tr[i].count(f.ap_name()) > 0;
    case spot::op::Not: return !eval(f[0], tr, i);
    case spot::op::And:
      for (const spot::formula& c : f)
        if (!eval(c, tr, i)) return false;
      return true;
    case spot::op::Or:
      for (const spot::formula& c : f)
        if (eval(c, tr, i)) return true;
      return false;
    case spot::op::Implies: return !eval(f[0], tr, i) || eval(f[1], tr, i);
    case spot::op::Equiv: return eval(f[0], tr, i) == eval(f[1], tr, i);
    case spot::op::Xor: return eval(f[0], tr, i) != eval(f[1], tr, i);
    case spot::op::X: return i == last || eval(f[0], tr, i + 1);
    case spot::op::strong_X: return i < last && eval(f[0], tr, i + 1);
    case spot::op::F:
      return until(spot::formula::tt(), f[0], tr, i);
    case spot::op::G: return globally(f[0], tr, i);
    case spot::op::U: return until(f[0], f[1], tr, i);
    case spot::op::R: return release(f[0], f[1], tr, i);
    case spot::op::W: return until(f[0], f[1], tr, i) || globally(f[0], tr, i);
    case spot::op::M: return until(f[1], spot::formula::And({f[0], f[1]}), tr, i);
    default:
      throw std::invalid_argument(
          std::string("holds_on_trace: unsupported operator ") + f.kindstr());
  }
}

}  // namespace

bool holds_on_trace(const spot::formula& phi, const Trace& trace) {
  if (trace.empty())
    throw std::invalid_argument("holds_on_trace: empty trace");
  return eval(phi, trace, 0);
}

// ---------------------------------------------------------------------------
// The play enumeration.  Written against the Transducer's delta / lambda and
// the strategy's edges only; nothing from product.hpp, ltlf_to_dfa.hpp or
// controller_as_transducer is used.
// ---------------------------------------------------------------------------
namespace {

// A letter is a bitmask over the sorted universe I∪O.
using Mask = std::uint64_t;

// The universe I∪O, indexed in sorted order, with the BDD variable of each
// atom and the index lists of the slices the check steps through.
struct Universe {
  std::vector<std::string> atoms;
  std::vector<int> var;
  std::vector<std::size_t> ifree, iknown, ofree, oknown;

  Universe(const VariablePartition& vars, const spot::twa_graph_ptr& registrar) {
    const std::set<std::string> all = vars.universe();
    if (all.size() > 63)
      throw std::invalid_argument(
          "bounded_trace_check: more than 63 variables in I∪O");
    atoms.assign(all.begin(), all.end());
    for (const std::string& a : atoms) var.push_back(registrar->register_ap(a));
    ifree = indices(vars.input_free);
    iknown = indices(vars.input_known);
    ofree = indices(vars.output_free);
    oknown = indices(vars.output_known);
  }

  std::vector<std::size_t> indices(const std::set<std::string>& names) const {
    std::vector<std::size_t> out;
    for (const std::string& n : names)
      out.push_back(static_cast<std::size_t>(
          std::lower_bound(atoms.begin(), atoms.end(), n) - atoms.begin()));
    return out;
  }

  // The full letter (minterm over I∪O) of `m`.
  bdd letter(Mask m) const {
    bdd b = bddtrue;
    for (std::size_t i = 0; i < atoms.size(); ++i)
      b &= ((m >> i) & 1) ? bdd_ithvar(var[i]) : bdd_nithvar(var[i]);
    return b;
  }

  // The mask whose bits at `slice` are the bits of `k` (bit j of k <-> j-th
  // member of the slice).
  static Mask spread(const std::vector<std::size_t>& slice, std::uint64_t k) {
    Mask m = 0;
    for (std::size_t j = 0; j < slice.size(); ++j)
      if ((k >> j) & 1) m |= Mask{1} << slice[j];
    return m;
  }

  std::set<std::string> atoms_of(Mask m) const {
    std::set<std::string> out;
    for (std::size_t i = 0; i < atoms.size(); ++i)
      if ((m >> i) & 1) out.insert(atoms[i]);
    return out;
  }
};

// The values a lambda cube commits on `produced`; nullopt when the cube leaves
// one of them undetermined (a non-functional lambda).
std::optional<Mask> read_cube(const Universe& u,
                              const std::vector<std::size_t>& produced,
                              bdd cube) {
  Mask m = 0;
  for (const std::size_t i : produced) {
    const bool can_true = (cube & bdd_ithvar(u.var[i])) != bddfalse;
    const bool can_false = (cube & bdd_nithvar(u.var[i])) != bddfalse;
    if (can_true == can_false) return std::nullopt;
    if (can_true) m |= Mask{1} << i;
  }
  return m;
}

// Rejects a partial or non-functional knowledge transducer: on every state
// reachable by delta, delta and lambda are defined on every letter and lambda
// determines every variable `produced`.
void require_total_functional(const Universe& u, const Transducer& t,
                              const std::vector<std::size_t>& produced,
                              const char* name) {
  const std::string who = std::string("bounded_trace_check: ") + name;
  std::set<unsigned> seen{t.initial_state()};
  std::vector<unsigned> todo{t.initial_state()};
  while (!todo.empty()) {
    const unsigned q = todo.back();
    todo.pop_back();
    for (Mask m = 0; m < (Mask{1} << u.atoms.size()); ++m) {
      const bdd v = u.letter(m);
      const std::optional<unsigned> d = t.delta(q, v);
      if (!d)
        throw std::invalid_argument(who + " is partial: delta is undefined at state " +
                                    std::to_string(q));
      const std::optional<bdd> l = t.lambda(q, v);
      if (!l)
        throw std::invalid_argument(who + " is partial: lambda is undefined at state " +
                                    std::to_string(q));
      if (!read_cube(u, produced, *l))
        throw std::invalid_argument(who +
                                    " is non-functional: lambda leaves an output "
                                    "undetermined at state " +
                                    std::to_string(q));
      if (seen.insert(*d).second) todo.push_back(*d);
    }
  }
}

// The controller's strategy graph, read as a Mealy machine of either shape:
// unsplit (one edge per step, guarded by inputs and free outputs together) or
// split (the state-player property present: an environment-player edge
// guarded by inputs leads to a system-player node whose edges are guarded by
// free outputs).  A nondeterministic strategy yields several successors.
class Strategy {
 public:
  explicit Strategy(const spot::twa_graph_ptr& g)
      : g_(g), player_(g->get_named_prop<std::vector<bool>>("state-player")) {
    if (player_ && (*player_)[g_->get_init_state_number()])
      throw std::invalid_argument(
          "bounded_trace_check: a split strategy must start at an "
          "environment-player state");
  }

  unsigned initial_state() const { return g_->get_init_state_number(); }

  // The states reached from `c` on the full letter `v`; empty when the
  // strategy allows no move there.
  std::vector<unsigned> step(unsigned c, bdd v) const {
    std::set<unsigned> next;
    for (const auto& e : g_->out(c)) {
      if ((e.cond & v) == bddfalse) continue;
      if (player_ && (*player_)[e.dst]) {
        for (const auto& e2 : g_->out(e.dst))
          if ((e2.cond & v) != bddfalse) next.insert(e2.dst);
      } else {
        next.insert(e.dst);
      }
    }
    return std::vector<unsigned>(next.begin(), next.end());
  }

 private:
  spot::twa_graph_ptr g_;
  const std::vector<bool>* player_;
};

// A play in the search tree: its last letter, the product state after it and
// its parent (kNoParent for the empty play).
struct Node {
  std::size_t parent;
  Mask letter;
  unsigned q_in, q_out, c;
};

constexpr std::size_t kNoParent = static_cast<std::size_t>(-1);

}  // namespace

BoundedTraceResult bounded_trace_check(const spot::formula& phi,
                                       const VariablePartition& vars,
                                       const Transducer& t_in,
                                       const Transducer& t_out,
                                       const Controller& controller,
                                       std::size_t budget) {
  const spot::bdd_dict_ptr dict = t_in.dict();
  if (controller.strategy->get_dict() != dict)
    throw std::invalid_argument(
        "bounded_trace_check: the controller is on another bdd_dict than T_in");
  const spot::twa_graph_ptr registrar = spot::make_twa_graph(dict);
  const Universe u(vars, registrar);
  require_total_functional(u, t_in, u.iknown, "T_in");
  require_total_functional(u, t_out, u.oknown, "T_out");
  const Strategy strategy(controller.strategy);

  std::vector<Node> nodes{{kNoParent, 0, t_in.initial_state(),
                           t_out.initial_state(), strategy.initial_state()}};
  const auto trace_of = [&](std::size_t id) {
    std::vector<std::set<std::string>> trace;
    for (; nodes[id].parent != kNoParent; id = nodes[id].parent)
      trace.push_back(u.atoms_of(nodes[id].letter));
    std::reverse(trace.begin(), trace.end());
    return trace;
  };

  std::vector<std::size_t> layer{0};
  std::size_t depth = 0;  // length of the plays in `layer`.
  std::size_t steps = 0;
  while (!layer.empty()) {
    std::vector<std::size_t> next;
    for (const std::size_t id : layer) {
      const Node play = nodes[id];
      const std::vector<std::set<std::string>> trace = trace_of(id);
      for (std::uint64_t f = 0; f < (std::uint64_t{1} << u.ifree.size()); ++f) {
        Mask in = Universe::spread(u.ifree, f);
        in |= *read_cube(u, u.iknown, *t_in.lambda(play.q_in, u.letter(in)));
        bool moved = false;
        for (std::uint64_t o = 0; o < (std::uint64_t{1} << u.ofree.size()); ++o) {
          const Mask io = in | Universe::spread(u.ofree, o);
          const Mask full =
              io | *read_cube(u, u.oknown, *t_out.lambda(play.q_out, u.letter(io)));
          const bdd v = u.letter(full);
          const std::vector<unsigned> dests = strategy.step(play.c, v);
          if (dests.empty()) continue;
          moved = true;
          const unsigned q_in = *t_in.delta(play.q_in, v);
          const unsigned q_out = *t_out.delta(play.q_out, v);
          for (const unsigned c : dests) {
            if (++steps > budget)
              return {BoundedOutcome::inconclusive, depth + 1, std::nullopt};
            nodes.push_back({id, full, q_in, q_out, c});
            std::vector<std::set<std::string>> extended = trace;
            extended.push_back(u.atoms_of(full));
            if (!holds_on_trace(phi, extended)) next.push_back(nodes.size() - 1);
          }
        }
        if (!moved) return {BoundedOutcome::fail, depth, trace};
      }
    }
    layer = std::move(next);
    ++depth;
  }
  return {BoundedOutcome::pass, depth, std::nullopt};
}

ReplayOutcome replay_witness(const spot::formula& phi,
                             const VariablePartition& vars,
                             const Transducer& t_in, const Transducer& t_out,
                             const Controller& controller,
                             const Witness& witness, std::size_t budget) {
  const spot::bdd_dict_ptr dict = t_in.dict();
  if (controller.strategy->get_dict() != dict)
    throw std::invalid_argument(
        "replay_witness: the controller is on another bdd_dict than T_in");
  const spot::twa_graph_ptr registrar = spot::make_twa_graph(dict);
  const Universe u(vars, registrar);
  require_total_functional(u, t_in, u.iknown, "T_in");
  require_total_functional(u, t_out, u.oknown, "T_out");
  const Strategy strategy(controller.strategy);

  const auto slice_bits = [](const std::vector<std::size_t>& slice) {
    Mask m = 0;
    for (const std::size_t i : slice) m |= Mask{1} << i;
    return m;
  };
  const Mask iknown_bits = slice_bits(u.iknown);
  const Mask oknown_bits = slice_bits(u.oknown);

  // The mask of a witness letter; nullopt when it is not a full letter over
  // I∪O (some variable can be both true and false in it).
  const auto mask_of = [&](bdd letter) -> std::optional<Mask> {
    Mask m = 0;
    for (std::size_t i = 0; i < u.atoms.size(); ++i) {
      const bool can_true = (letter & bdd_ithvar(u.var[i])) != bddfalse;
      const bool can_false = (letter & bdd_nithvar(u.var[i])) != bddfalse;
      if (can_true == can_false) return std::nullopt;
      if (can_true) m |= Mask{1} << i;
    }
    return m;
  };

  const std::size_t lasso = witness.prefix.size() + witness.cycle.size();
  const std::size_t unroll = witness.cycle.empty() ? lasso : kReplayUnrollMultiple * lasso;

  unsigned q_in = t_in.initial_state();
  unsigned q_out = t_out.initial_state();
  std::set<unsigned> cs{strategy.initial_state()};
  std::vector<std::set<std::string>> trace;
  std::size_t done = 0;
  for (; done < unroll && done < budget; ++done) {
    const bdd letter = done < witness.prefix.size()
                           ? witness.prefix[done]
                           : witness.cycle[(done - witness.prefix.size()) %
                                           witness.cycle.size()];
    const std::optional<Mask> m = mask_of(letter);
    if (!m) return ReplayOutcome::refuted;
    const bdd v = u.letter(*m);
    if ((*m & iknown_bits) !=
        *read_cube(u, u.iknown, *t_in.lambda(q_in, v)))
      return ReplayOutcome::refuted;
    if ((*m & oknown_bits) !=
        *read_cube(u, u.oknown, *t_out.lambda(q_out, v)))
      return ReplayOutcome::refuted;
    std::set<unsigned> next;
    for (const unsigned c : cs)
      for (const unsigned d : strategy.step(c, v)) next.insert(d);
    if (next.empty()) return ReplayOutcome::refuted;
    cs = std::move(next);
    q_in = *t_in.delta(q_in, v);
    q_out = *t_out.delta(q_out, v);
    trace.push_back(u.atoms_of(*m));
    if (holds_on_trace(phi, trace)) return ReplayOutcome::refuted;
  }
  if (done < lasso) return ReplayOutcome::inconclusive;

  if (witness.cycle.empty()) {
    // A dead end: some free-input valuation leaves a controller state with no
    // allowed output.
    for (std::uint64_t f = 0; f < (std::uint64_t{1} << u.ifree.size()); ++f) {
      Mask in = Universe::spread(u.ifree, f);
      in |= *read_cube(u, u.iknown, *t_in.lambda(q_in, u.letter(in)));
      for (const unsigned c : cs) {
        bool has_move = false;
        for (std::uint64_t o = 0;
             o < (std::uint64_t{1} << u.ofree.size()) && !has_move; ++o) {
          const Mask io = in | Universe::spread(u.ofree, o);
          const Mask full =
              io | *read_cube(u, u.oknown, *t_out.lambda(q_out, u.letter(io)));
          has_move = !strategy.step(c, u.letter(full)).empty();
        }
        if (!has_move) return ReplayOutcome::confirmed;
      }
    }
    return ReplayOutcome::refuted;
  }
  return ReplayOutcome::confirmed;
}

}  // namespace ltlf_ek
