#include "ltlf_ek/bounded_trace_check.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>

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

}  // namespace ltlf_ek
