#include "ltlf_ek/otf_mtdfa_product.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <deque>
#include <map>
#include <memory>
#include <memory_resource>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <spot/misc/bddlt.hh>
#include <spot/tl/ltlf.hh>
#include <spot/twaalgos/backprop.hh>

#include "ltlf_ek/bench.hpp"
#include "ltlf_ek/product.hpp"
#include "ltlf_ek/progression.hpp"
#include "ltlf_ek/solve_mtdfa.hpp"
#include "ltlf_ek/turn_order.hpp"

namespace ltlf_ek {

namespace {

// The fused-BFS state (docs/prd/otf-mtdfa-product.md "The BFS, pinned"):
// row = fp.progress_row([psi]), the WHOLE-alphabet row of the goal formula
// [psi] a product state carries; q one transducer state per element of
// `taus`, in `taus` order.  Interned in a std::map ordered on (row.id(), q)
// --- the same subset_index/pending idiom mtnfa_product_to_mtdfa
// (src/mtnfa_product.cpp) uses, with the goal half of the key widened from a
// state subset R to a row BDD.
//
// Keying on the bdd OBJECT (not a bare int id) is essential twice over:
// it is the fuse of I7.3 (Spot's fuse_same_bdds, applied componentwise
// here), and holding the handle is what stops BuDDy recycling the id ---
// the docs/prd/mtnfa.md F4 hazard, and the same reason Spot's own
// bdd_to_state is unordered_map<bdd, int, bdd_hash>.  `bdd` has no usable
// operator< of its own (its operator< is a BDD-implication operator, not a
// total order), so the comparator below orders on .id() explicitly.
//
// `q` is an inline fixed-capacity array, not a heap vector, and the index and
// the queue live on a monotonic arena (StateIndex, Pending): the build
// returns a few large blocks instead of freeing one small chunk per state,
// which would fragment the heap for the game solve that follows
// (docs/runs/2026-10-17-otf-game-solving-gap.md).
constexpr std::size_t kMaxTaus = 4;

struct Key {
  bdd row;
  std::size_t size = 0;
  std::array<unsigned, kMaxTaus> q{};

  Key() = default;
  Key(bdd r, const std::vector<unsigned>& states)
      : row(std::move(r)), size(states.size()) {
    assert(states.size() <= kMaxTaus);
    std::copy(states.begin(), states.end(), q.begin());
  }
};

bool operator<(const Key& a, const Key& b) {
  if (a.row.id() != b.row.id()) return a.row.id() < b.row.id();
  return std::lexicographical_compare(a.q.begin(), a.q.begin() + a.size,
                                      b.q.begin(), b.q.begin() + b.size);
}

using StateIndex = std::pmr::map<Key, unsigned>;
using Pending = std::pmr::deque<Key>;

// Relabel ("The BFS, pinned" step 5): a unary, memoized MTBDD map from a
// row (masked to one delta_edges combination's guard, from the enclosing
// state's [psi] row) to a spot::mtdfa row, parameterized by the successor
// transducer-state vector `d`.  Same skeleton as mtnfa_product.cpp's
// Relabel, widened with the two extra leaf kinds I5 introduces: `node` may
// be bddfalse, bddtrue, or a genuine terminal --- alg:otfdfa_product has no
// counterpart to this leaf triage; it is a deliberate DEVIATION (I5).
// `memo` MUST be allocated fresh per top-level call (one per combination):
// it is keyed on bdd::id(), and BuDDy recycles a node id once its last
// handle is released, so a memo hoisted to member/loop scope to "amortize
// across combinations" would be UNSOUND, not a perf tweak (F4 again).
//
// `aggregate` (Method 3.2, alg:otfdfa_agg_product): the index key is the row
// alone, so a second transducer-state vector reaching a known [psi] reuses its
// state; only the first vector to reach it is queued, and so is the only one
// expanded.  The queued Key still carries `d`.
bdd Relabel(const bdd& node, ForwardProgression& fp,
           const std::vector<unsigned>& d, StateIndex& state_index,
           Pending& pending, std::unordered_map<int, bdd>& memo,
           bool aggregate, std::vector<Key>& representatives,
           bool& had_conflict) {
  if (auto it = memo.find(node.id()); it != memo.end()) return it->second;

  bdd result;
  if (node == bddfalse) {
    // I5: phi irrevocably violated --- the rejecting sink.  Language-exact,
    // a dead product state is never accepting either way.
    result = bddfalse;
  } else if (node == bddtrue) {
    // I5: phi irrevocably satisfied --- collapse to the accepting sink and
    // stop exploring this branch.  The method's largest pruning win; see the
    // PRD's I5 for what this costs (no language-equality oracle on P).
    result = bddtrue;
  } else if (bdd_is_terminal(node)) {
    const auto [psi_prime, b] = fp.decode(bdd_get_terminal(node));
    Key key(fp.progress_row(psi_prime), d);
    const Key index_key = aggregate ? Key(key.row, {}) : key;
    unsigned j;
    if (auto found = state_index.find(index_key); found != state_index.end()) {
      j = found->second;
      // A conflict: a vector reaching a known [psi] that differs from its
      // representative (compared directly, no equivalence classes).
      if (aggregate) {
        const Key& rep = representatives[j];
        if (rep.size != key.size ||
            !std::equal(key.q.begin(), key.q.begin() + key.size, rep.q.begin()))
          had_conflict = true;
      }
    } else {
      j = static_cast<unsigned>(state_index.size());
      state_index.emplace(index_key, j);
      if (aggregate) representatives.push_back(key);
      pending.push_back(std::move(key));
    }
    result = bdd_terminalpp(static_cast<int>(2 * j + (b ? 1 : 0)));
  } else {
    const int v = bdd_var(node);
    // Sequenced: C++ leaves the order of a call's arguments unspecified, and
    // the order decides which vector reaches a new [psi] first.
    const bdd high = Relabel(bdd_high(node), fp, d, state_index, pending, memo,
                             aggregate, representatives, had_conflict);
    const bdd low = Relabel(bdd_low(node), fp, d, state_index, pending, memo,
                            aggregate, representatives, had_conflict);
    result = bdd_ite(bdd_ithvarpp(v), high, low);
  }
  memo.emplace(node.id(), result);
  return result;
}

// --project-dependent-outputs: leave the known outputs `dep` out of the game.
// A row masked to `cons` (every Tout emits_region) determines X_dep as
// lambda_Tout of the state, so at any assignment of the other variables at most one
// X_dep valuation leads anywhere non-false.  Substituting X_dep := lambda is
// then the existential quantification of `dep` over the MTBDD, merging two
// cofactors by taking the one that is not bddfalse.  Two different non-false
// leaves meeting means lambda does not determine X_dep (a non-functional
// Tout), and the substitution is undefined: it throws rather than pick one.
// Experimental, a negative result (no >=2x speedup over both the as-formula arm and ltlfsynt
// on the hard families).  TODO[#302]: a lemma that substituting
// X_dep := lambda_Tout preserves realizability (def:outdep,
// lem:outdep-diagonal and lem:outdep-transducer in main.tex do not state it).
class DependentOutputs {
 public:
  explicit DependentOutputs(std::unordered_set<int> dep)
      : dep_(std::move(dep)) {}

  bdd Substitute(const bdd& node) {
    if (is_leaf(node)) return node;
    if (auto it = subst_.find(node.id()); it != subst_.end())
      return it->second.result;
    const int v = bdd_var(node);
    const bdd lo = Substitute(bdd_low(node));
    const bdd hi = Substitute(bdd_high(node));
    const bdd result = dep_.count(v) ? Merge(lo, hi)
                                     : bdd_ite(bdd_ithvarpp(v), hi, lo);
    subst_.emplace(node.id(), Entry{node, result});
    return result;
  }

 private:
  struct Entry {
    bdd held;  // keeps the memo key's id from being recycled
    bdd result;
  };

  static bool is_leaf(const bdd& n) {
    return n == bddfalse || n == bddtrue || bdd_is_terminal(n);
  }

  bdd Merge(const bdd& a, const bdd& b) {
    if (a == bddfalse) return b;
    if (b == bddfalse || a == b) return a;
    const std::pair<int, int> key{a.id(), b.id()};
    if (auto it = merge_.find(key); it != merge_.end())
      return it->second.result;
    bdd result;
    if (is_leaf(a) && is_leaf(b))
      throw std::runtime_error(
          "--project-dependent-outputs: a known output is not determined by "
          "Tout's lambda (two letters of one input agree with it)");
    const int la = is_leaf(a) ? bdd_varnum() : bdd_var2level(bdd_var(a));
    const int lb = is_leaf(b) ? bdd_varnum() : bdd_var2level(bdd_var(b));
    const int top = std::min(la, lb);
    const int v = bdd_level2var(top);
    const bdd a_lo = la == top ? bdd_low(a) : a;
    const bdd a_hi = la == top ? bdd_high(a) : a;
    const bdd b_lo = lb == top ? bdd_low(b) : b;
    const bdd b_hi = lb == top ? bdd_high(b) : b;
    const bdd lo = Merge(a_lo, b_lo);
    const bdd hi = Merge(a_hi, b_hi);
    result = bdd_ite(bdd_ithvarpp(v), hi, lo);  // a, b hold no dep node
    merge_.emplace(key, MergeEntry{a, b, result});
    return result;
  }

  struct MergeEntry {
    bdd a, b, result;
  };

  std::unordered_set<int> dep_;
  std::unordered_map<int, Entry> subst_;
  std::map<std::pair<int, int>, MergeEntry> merge_;
};

// Step 3's cartesian product of `taus[k]->delta_edges(q[k])`, recursive over
// k --- the same shape mtnfa_product.cpp's ForEachCombination uses (itself
// mirroring src/product.cpp's combine_taus for build_product_symbolic).
// `guard` is dropped as soon as it hits bddfalse (short-circuit, and the
// natural handling of a delta-undefined tau at this combination).  At a leaf
// (k == edges.size()), `visit(guard, dst)` fires with the fully-combined
// guard and destination vector.
template <typename Visit>
void ForEachCombination(
    const std::vector<std::vector<std::pair<bdd, unsigned>>>& edges,
    std::size_t k, bdd guard, std::vector<unsigned>& dst, const Visit& visit) {
  if (guard == bddfalse) return;
  if (k == edges.size()) {
    visit(guard, dst);
    return;
  }
  for (const auto& [g, d] : edges[k]) {
    dst[k] = d;
    ForEachCombination(edges, k + 1, guard & g, dst, visit);
  }
}

// The incremental game behind otf_solve_fused: a spot::backprop_graph fed one
// expanded row at a time, in the shape mtdfa_to_backprop gives a finished
// mtdfa (Spot's own fused loop, ltlf_to_mtdfa, does the same).
//   - one vertex per root, with a single edge to the vertex of its MTBDD root;
//   - one vertex per internal MTBDD node, keyed on the `bdd` handle (never a
//     raw id, which BuDDy recycles) and owned by the controllability of the
//     node's variable;
//   - bddtrue and bddfalse are pre-determined vertices; an accepting terminal
//     maps to the true vertex and a non-accepting terminal 2j to root j's.
// A root's vertex is left unfrozen until its row is fed, so an unexpanded
// state stays undetermined.
class OnlineGame {
 public:
  OnlineGame(const VariablePartition& vars, const spot::bdd_dict_ptr& dict) {
    // Same controllable set solve_mtdfa installs; computed from the
    // variables themselves, since bdd_mt_quantify_prepare's buffer is wiped
    // whenever a BDD variable is created.
    std::set<std::string> controllable = vars.output_free;
    const std::set<std::string> known = vars.known();
    controllable.insert(known.begin(), known.end());
    for (const std::string& name : controllable)
      controllable_.insert(dict->varnum(spot::formula::ap(name)));

    true_ = graph_.new_state(true);
    graph_.set_winner(true_, true);
    false_ = graph_.new_state(false);
    graph_.set_winner(false_, false);
    root_vertex(0);
  }

  // Feed the expanded row of root `index`.
  void add_row(unsigned index, const bdd& row) {
    const unsigned src = root_vertex(index);
    const unsigned dst = node_vertex(row);
    graph_.new_edge(src, dst);
    graph_.freeze_state(src);
  }

  // new_edge reports a determined vertex 0 only when it is reached as a
  // predecessor, so a row that decides it directly (bddtrue / bddfalse) is
  // only visible through is_determined.
  bool decided() const { return graph_.is_determined(root_vertex_.at(0)); }
  bool system_wins() const { return graph_.winner(root_vertex_.at(0)); }

 private:
  unsigned root_vertex(unsigned index) {
    if (index >= root_vertex_.size()) root_vertex_.resize(index + 1, kNone);
    if (root_vertex_[index] == kNone)
      root_vertex_[index] = graph_.new_state(false);
    return root_vertex_[index];
  }

  unsigned node_vertex(const bdd& node) {
    if (node == bddtrue) return true_;
    if (node == bddfalse) return false_;
    if (bdd_is_terminal(node)) {
      const int t = bdd_get_terminal(node);
      return (t & 1) ? true_ : root_vertex(static_cast<unsigned>(t / 2));
    }
    if (auto it = node_vertex_.find(node); it != node_vertex_.end())
      return it->second;
    const unsigned v = graph_.new_state(controllable_.count(bdd_var(node)) > 0);
    // Children first: a vertex is only given edges once both are known.
    const unsigned lo = node_vertex(bdd_low(node));
    const unsigned hi = node_vertex(bdd_high(node));
    node_vertex_.emplace(node, v);
    graph_.new_edge(v, lo);
    if (!graph_.is_determined(v)) graph_.new_edge(v, hi);
    graph_.freeze_state(v);
    return v;
  }

  static constexpr unsigned kNone = static_cast<unsigned>(-1);
  spot::backprop_graph graph_;
  std::unordered_set<int> controllable_;
  std::unordered_map<bdd, unsigned, spot::bdd_hash> node_vertex_;
  std::vector<unsigned> root_vertex_;
  unsigned true_, false_;
};

// What the returned mtdfa_ptr keeps alive: the product and the
// ForwardProgression whose translator caches back its rows.  Members are
// destroyed in reverse declaration order, so `out` (declared last) unregisters
// from the dict before `fp` does.
struct ProductOwner {
  std::shared_ptr<ForwardProgression> fp;
  std::shared_ptr<spot::mtdfa> out;
};

struct ProductBuild {
  spot::mtdfa_ptr product;
  std::size_t expanded = 0;
  // Set only when `solve_online` decided the initial state before the
  // product was fully built: true = realizable.
  std::optional<bool> decided;
  // Aggregation only: a vector reached a known [psi] and differed from its
  // representative.
  bool had_conflict = false;
};

}  // namespace

// The on-the-fly product BFS; with `solve_online` it also feeds an OnlineGame row by row
// and stops as soon as the initial state is decided, leaving the discovered
// but unexpanded states padded with bddfalse.
static ProductBuild BuildProduct(const spot::formula& phi,
                                 const std::vector<const Transducer*>& taus,
                                 const VariablePartition& vars,
                                 const spot::bdd_dict_ptr& dict,
                                 bool solve_online,
                                 bool project_dependent_outputs,
                                 bool aggregate = false) {
  // Reject before any work: Key holds at most kMaxTaus transducer states.
  if (taus.size() > kMaxTaus)
    throw std::invalid_argument("otf_product_to_mtdfa: at most " +
                                std::to_string(kMaxTaus) + " transducers");
  ProductBuild build;
  auto out = std::make_shared<spot::mtdfa>(dict);

  // Step 0: out->aps = vars.universe() (NOT phi's bare support): a
  // transducer's emits_region/delta_edges may mention APs phi never uses,
  // and the Closed universe of APs commitment makes I u O an exact
  // superset of everything any row can reference.  Sorted by formula id,
  // mirroring spot::mtdfa's documented convention / mtnfa_product.cpp.
  const std::set<std::string> universe = vars.universe();
  out->aps.reserve(universe.size());
  for (const std::string& name : universe)
    out->aps.push_back(spot::formula::ap(name));
  std::sort(out->aps.begin(), out->aps.end());

  // AP ownership (step 0, "Dropped from the interview sketch" in the PRD):
  // register THIS mtdfa's own stake in every AP it references FIRST, before
  // any row is built, so it outlives the ForwardProgression below (whose own
  // translator unregisters ITS registrations when it is destroyed, which is
  // when the last copy of the returned product is dropped) without a later register_ap recycling the variable
  // numbers already baked into the rows below.
  for (const spot::formula& ap : out->aps)
    dict->register_proposition(ap, out.get());

  // Owned by the returned product (see the end of this function), not by
  // this frame.
  const auto fp_owner = std::make_shared<ForwardProgression>(dict);
  ForwardProgression& fp = *fp_owner;
  std::optional<OnlineGame> game;
  if (solve_online) game.emplace(vars, dict);
  std::optional<DependentOutputs> dependent;
  if (project_dependent_outputs) {
    std::unordered_set<int> dep;
    for (const std::string& name : vars.output_known)
      dep.insert(dict->varnum(spot::formula::ap(name)));
    dependent.emplace(std::move(dep));
  }

  // Step 1: seed index 0 with Key{fp.progress_row(phi), q0}, q0[k] =
  // taus[k]->initial_state().  Index 0 must be the initial state ---
  // solve_mtdfa and Spot both assume it.
  std::pmr::monotonic_buffer_resource arena(std::size_t{1} << 20);
  StateIndex state_index(&arena);
  Pending pending(&arena);
  std::vector<unsigned> q0;
  q0.reserve(taus.size());
  for (const Transducer* tau : taus) q0.push_back(tau->initial_state());
  const Key k0(fp.progress_row(phi), q0);
  state_index.emplace(aggregate ? Key(k0.row, {}) : k0, 0u);
  pending.push_back(k0);
  std::vector<Key> representatives;  // aggregation: the vector of state j
  if (aggregate) representatives.push_back(k0);

  while (!pending.empty()) {
    const Key key = std::move(pending.front());
    pending.pop_front();
    const bdd& row = key.row;
    const std::span<const unsigned> q(key.q.data(), key.size);

    // Step 2: cons = AND_k taus[k]->emits_region(q[k]).  If bddfalse, no
    // letter is consistent here (the partiality clause, not an error); push
    // bddfalse as this state's row and continue.
    bdd cons = bddtrue;
    for (std::size_t k = 0; k < taus.size(); ++k) cons &= taus[k]->emits_region(q[k]);

    bdd row_out = bddfalse;
    if (cons != bddfalse) {
      // Step 3: cartesian product of taus[k]->delta_edges(q[k]), seeded with
      // `cons`, short-circuiting on bddfalse.  Check per-tau guard
      // disjointness on the RAW guards and throw on overlap --- same check,
      // same wording as mtnfa_product_to_mtdfa / build_product_symbolic.
      std::vector<std::vector<std::pair<bdd, unsigned>>> edges(taus.size());
      for (std::size_t k = 0; k < taus.size(); ++k) {
        edges[k] = taus[k]->delta_edges(q[k]);
        bdd seen = bddfalse;
        for (const auto& [g, d] : edges[k]) {
          if ((g & seen) != bddfalse)
            throw std::runtime_error(
                "otf_product_to_mtdfa: non-deterministic transducer delta "
                "(overlapping delta_edges guards) at state " +
                std::to_string(q[k]));
          seen |= g;
        }
      }

      std::vector<unsigned> dst(taus.size());
      ForEachCombination(
          edges, 0, cons, dst,
          [&](bdd g, const std::vector<unsigned>& d) {
            // Step 4: mask before walking --- bdd_ite(g, row, bddfalse), NOT
            // `&` (not meaningful on multi-terminal BDDs).  Walking the
            // unmasked row would intern successor states for branches
            // occurring only OUTSIDE g, silently destroying reachability
            // pruning (pre-paid PRD-change event from
            // docs/prd/mtnfa-product.md, 2026-07-27).
            const bdd row_g = bdd_ite(g, row, bddfalse);
            std::unordered_map<int, bdd> memo;  // fresh per Relabel call (F4)
            const bdd relabeled =
                Relabel(row_g, fp, d, state_index, pending, memo, aggregate,
                        representatives, build.had_conflict);
            row_out = bdd_ite(g, relabeled, row_out);
          });
    }

    // --project-dependent-outputs: X_dep := lambda_Tout(state), so no row
    // mentions a known output and the game never offers it as a choice.
    if (dependent) row_out = dependent->Substitute(row_out);

    // Step 7: BFS discovery order assigns output indices 0,1,2,... in
    // dequeue order, so `key`'s index always equals out->states.size() here.
    // Inlined into the assert so the lookup vanishes entirely under NDEBUG.
    assert(state_index.at(aggregate ? Key(key.row, {}) : key) ==
           out->states.size());
    out->states.push_back(row_out);

    if (game) {
      game->add_row(static_cast<unsigned>(out->states.size() - 1), row_out);
      if (game->decided()) {
        build.decided = game->system_wins();
        break;
      }
    }
  }

  build.expanded = out->states.size();
  // Pad every interned index, up to the highest one, with a losing row.
  // Sound for a realizable verdict: the system already wins without them.
  out->states.resize(state_index.size(), bddfalse);
  // Tie fp's lifetime to the product's.  fp's translator caches millions of
  // small heap chunks on a big build; freeing them here, between the build and
  // the game solve, leaves a fragmented free list that makes the solve ~2x
  // slower (docs/runs/2026-10-17-otf-game-solving-gap.md).  Held until the
  // caller drops the product, they are freed after the solve instead.
  // The teardown is timed by the caller: solve_and_record drops the product
  // inside the game_solving stage.
  const auto owner = std::make_shared<ProductOwner>(ProductOwner{fp_owner, out});
  build.product = spot::mtdfa_ptr(owner, owner->out.get());
  return build;
}

// Charge table: OtfMtdfaProduct builds no Goal automaton --- no goal_*
// metric at all (B2, "Edge cases"). product_mtdfa_roots (the symbolic axis,
// NOT the explicit product_states) / product_bdd_nodes on the product handed
// to game solving; `roots` is the number of states whose row was expanded.
static void record_product_metrics(const spot::mtdfa_ptr& product,
                                   std::size_t roots) {
  record_size_metric(SizeMetric::product_mtdfa_roots, roots);
  // get_stats(nodes=true) is a full BDD-node traversal (linear in the
  // largest structure in the run) --- guard it so it never runs when no
  // BenchScope is active, matching bench.hpp's no-op contract.
  if (bench_scope_active())
    record_size_metric(SizeMetric::product_bdd_nodes,
                       product->get_stats(/*nodes=*/true, /*paths=*/false).nodes);
}

// Solves `product` under the game_solving stage; controller_states is
// absent (not zero) when unrealizable.
// Takes the product by value and drops it inside the stage: the teardown of
// the ForwardProgression it owns is charged to game_solving, not lost.
static std::optional<Controller> solve_and_record(spot::mtdfa_ptr product,
                                                  const VariablePartition& vars) {
  BenchTimer t(Stage::game_solving);
  std::optional<Controller> controller = solve_mtdfa(product, vars);
  if (controller)
    record_size_metric(SizeMetric::controller_states,
                       controller->strategy->num_states());
  product.reset();
  return controller;
}

spot::mtdfa_ptr otf_product_to_mtdfa(const spot::formula& phi,
                                     const std::vector<const Transducer*>& taus,
                                     const VariablePartition& vars,
                                     const spot::bdd_dict_ptr& dict,
                                     bool project_dependent_outputs) {
  return BuildProduct(phi, taus, vars, dict, /*solve_online=*/false,
                      project_dependent_outputs)
      .product;
}

spot::mtdfa_ptr otf_product_to_mtdfa_keyed(
    const spot::formula& phi, const std::vector<const Transducer*>& taus,
    const VariablePartition& vars, const spot::bdd_dict_ptr& dict,
    bool aggregate, bool* had_conflict) {
  ProductBuild build =
      BuildProduct(phi, taus, vars, dict, /*solve_online=*/false,
                   /*project_dependent_outputs=*/false, aggregate);
  if (had_conflict) *had_conflict = build.had_conflict;
  return build.product;
}

std::optional<Controller> otf_solve_fused(
    const spot::formula& phi, const std::vector<const Transducer*>& taus,
    const VariablePartition& vars, const spot::bdd_dict_ptr& dict,
    std::size_t* states_expanded, bool project_dependent_outputs) {
  require_turn_order_aps(vars, dict);
  ProductBuild build;
  {
    BenchTimer t(Stage::product_construction);
    build = BuildProduct(phi, taus, vars, dict, /*solve_online=*/true,
                         project_dependent_outputs);
  }
  if (states_expanded) *states_expanded = build.expanded;
  // Every expanded row has been fed, so every root and node vertex is frozen:
  // a still-undetermined initial state cannot reach `true`, which is a loss.
  record_product_metrics(build.product, build.expanded);
  if (!build.decided || !*build.decided) {
    BenchTimer t(Stage::game_solving);  // charge the product's teardown
    build.product.reset();
    return std::nullopt;
  }
  return solve_and_record(std::move(build.product), vars);
}

spot::formula simplify_ltlf_formula(const spot::formula& phi) {
  spot::ltlf_simplifier simplifier;
  return simplifier.simplify(phi);
}

std::optional<Controller> OtfMtdfaProduct::synthesize(const spot::formula& phi,
                                                       const VariablePartition& vars,
                                                       const Transducer& t_in,
                                                       const Transducer& t_out) {
  const std::vector<const Transducer*> taus{&t_in, &t_out};
  validate_product_inputs(phi, vars, taus);  // product.hpp preamble
  require_total_knowledge(vars, t_in, t_out);
  const spot::bdd_dict_ptr dict = t_in.dict();
  require_turn_order_aps(vars, dict);  // BEFORE any automaton is built
  // The simplification the -simp subjects benefit from counts against them.
  spot::formula goal = phi;
  if (simplify_formula_) {
    BenchTimer t(Stage::simplification);
    goal = simplify_ltlf_formula(phi);
  }

  if (otf_solve_) {
    std::size_t expanded = 0;
    auto controller = otf_solve_fused(goal, taus, vars, dict, &expanded,
                                      project_dependent_outputs_);
    record_size_metric(kStatesExpandedMetric, expanded);
    return controller;
  }

  spot::mtdfa_ptr product;
  {
    BenchTimer t(Stage::product_construction);
    product = otf_product_to_mtdfa(goal, taus, vars, dict,
                                   project_dependent_outputs_);
  }
  record_size_metric(kStatesExpandedMetric, product->num_roots());
  record_product_metrics(product, product->num_roots());
  return solve_and_record(std::move(product), vars);
}

}  // namespace ltlf_ek
