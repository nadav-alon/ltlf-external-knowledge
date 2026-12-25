#include "ltlf_ek/window_source.hpp"

#include <algorithm>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace ltlf_ek {

std::string free_input_name(int v) { return "a" + std::to_string(v); }

const char* WindowKindName(WindowKind kind) {
  switch (kind) {
    case WindowKind::kConst: return "const";
    case WindowKind::kCopy: return "copy";
    case WindowKind::kDelay: return "delay";
    case WindowKind::kWindow: return "window";
  }
  return "?";
}

std::string weak_next(int n, const std::string& inner) {
  std::string text = inner;
  for (int i = 0; i < n; ++i) text = "X(" + text + ")";
  return text;
}

namespace {

constexpr int kCoGenFreeInputsMax = 2;       // m in [1, kCoGenFreeInputsMax].
constexpr int kCoGenDepthMax = 2;            // d in [0, kCoGenDepthMax].
constexpr int kCoGenWindowBitsMax = 4;       // m * (d + 1) <= this.

// Conjunction of literals over `names` selected by the bits of `bits`.
std::string cube_text(const std::vector<std::string>& names, unsigned bits) {
  std::string text = "1";
  for (std::size_t i = 0; i < names.size(); ++i)
    text += std::string(" & ") + (((bits >> i) & 1u) ? "" : "!") + names[i];
  return "(" + text + ")";
}

// The names of the window signals of `src`, in bit order.
std::vector<std::string> source_names(const WindowSource& src) {
  if (!src.sources.empty()) return src.sources;
  std::vector<std::string> names;
  for (int v = 0; v < src.free_inputs; ++v) names.push_back(free_input_name(v));
  return names;
}

}  // namespace

WindowSource delay_window_source(int depth) {
  WindowSource src;
  src.kind = WindowKind::kDelay;
  src.free_inputs = 1;
  src.depth = depth;
  src.table.assign(1u << (depth + 1), false);
  for (unsigned idx = 0; idx < src.table.size(); ++idx)
    src.table[idx] = (idx >> depth) & 1u;
  return src;
}

WindowSource draw_window_source(std::mt19937& rng) {
  WindowSource src;
  const int kind = std::uniform_int_distribution<int>(0, 3)(rng);
  std::bernoulli_distribution coin(0.5);
  switch (kind) {
    case 0:  // const: ignores the window.
      src.kind = WindowKind::kConst;
      src.free_inputs = 1;
      src.depth = 0;
      src.table = {false, false};
      if (coin(rng)) src.table = {true, true};
      break;
    case 1:  // copy: k_t = a0_t.
      src.kind = WindowKind::kCopy;
      src.free_inputs = 1;
      src.depth = 0;
      src.table = {false, true};
      break;
    case 2:  // delay: k_t = a0_{t-d}.
      src = delay_window_source(
          std::uniform_int_distribution<int>(1, kCoGenDepthMax)(rng));
      break;
    default: {  // window: a random boolean function of the whole window.
      src.kind = WindowKind::kWindow;
      do {
        src.free_inputs =
            std::uniform_int_distribution<int>(1, kCoGenFreeInputsMax)(rng);
        src.depth =
            std::uniform_int_distribution<int>(0, kCoGenDepthMax)(rng);
      } while (src.free_inputs * (src.depth + 1) > kCoGenWindowBitsMax);
      src.table.assign(1u << (src.free_inputs * (src.depth + 1)), false);
      for (unsigned idx = 0; idx < src.table.size(); ++idx)
        src.table[idx] = coin(rng);
      break;
    }
  }
  return src;
}

// The table of a window source, over its `sources`: state = the last d
// window letters (initially all false), edge on the current letter shifts it
// in, lambda(q) sets `target` to f(current letter, q).
std::string window_tin_file(const WindowSource& src) {
  const int m = src.free_inputs;
  const unsigned letters = 1u << m;
  const unsigned states = 1u << (m * src.depth);
  const std::vector<std::string> in_names = source_names(src);

  std::ostringstream os;
  os << "HOA: v1\nStates: " << states << "\nStart: 0\nAP: " << (m + 1);
  for (const std::string& n : in_names) os << " \"" << n << "\"";
  os << " \"" << src.target << "\"\nacc-name: all\nAcceptance: 0 t\n--BODY--\n";
  for (unsigned q = 0; q < states; ++q) {
    os << "State: " << q << "\n";
    for (unsigned c = 0; c < letters; ++c) {
      std::string guard;
      for (int v = 0; v < m; ++v)
        guard += std::string(v ? "&" : "") + (((c >> v) & 1u) ? "" : "!") +
                 std::to_string(v);
      const unsigned next = ((q << m) | c) & (states - 1u);
      os << "  [" << guard << "] " << next << "\n";
    }
  }
  os << "--END--\n%%LAMBDA\n";
  for (unsigned q = 0; q < states; ++q) {
    os << "state " << q << ": ";
    for (unsigned c = 0; c < letters; ++c) {
      const bool k = src.table[c | (q << m)];
      os << (c ? " | " : "") << "(" << cube_text(in_names, c) << " & "
         << (k ? "" : "!") << src.target << ")";
    }
    os << "\n";
  }
  return os.str();
}

// The safety formula of a window source, in the guarded weak-X shape
// described in window_source.hpp.
// `h` assigns the window signals at positions 0..len-1 of a window starting at
// the current position (bit i*m + v = signal v at offset i); f at its last
// position reads s_{last-j} from offset last-j, and false beyond the start.
std::string window_psi_in(const WindowSource& src) {
  const int m = src.free_inputs;
  const int d = src.depth;
  const std::vector<std::string> names = source_names(src);
  auto clause = [&](int len) {
    const int last = len - 1;
    std::string conj = "1";
    for (unsigned h = 0; h < (1u << (m * len)); ++h) {
      std::string premise = "1";
      for (int i = 0; i < len; ++i)
        for (int v = 0; v < m; ++v)
          premise += std::string(" & ") +
                     (((h >> (i * m + v)) & 1u) ? "" : "!") +
                     weak_next(i, names[v]);
      unsigned idx = 0;
      for (int j = 0; j <= last; ++j)
        for (int v = 0; v < m; ++v)
          if ((h >> ((last - j) * m + v)) & 1u) idx |= 1u << (j * m + v);
      conj += " & ((" + premise + ") -> " +
              weak_next(last, (src.table[idx] ? "" : "!") + src.target) + ")";
    }
    return conj;
  };
  std::string psi = "1";
  for (int s = 0; s < d; ++s) psi += " & (" + clause(s + 1) + ")";
  psi += " & G(" + clause(d + 1) + ")";
  return psi;
}

WindowSource draw_output_window_source(
    std::mt19937& rng, const std::vector<std::string>& readable) {
  if (readable.empty())
    throw std::invalid_argument(
        "draw_output_window_source: readable must be non-empty");
  if (std::set<std::string>(readable.begin(), readable.end()).size() !=
      readable.size())
    throw std::invalid_argument(
        "draw_output_window_source: readable names must be distinct");
  WindowSource src;
  src.target = "x";
  auto pick = [&]() {
    return readable[std::uniform_int_distribution<std::size_t>(
        0, readable.size() - 1)(rng)];
  };
  std::bernoulli_distribution coin(0.5);
  switch (std::uniform_int_distribution<int>(0, 3)(rng)) {
    case 0:  // const.
      src.kind = WindowKind::kConst;
      src.free_inputs = 1;
      src.depth = 0;
      src.sources = {pick()};
      src.table = {false, false};
      if (coin(rng)) src.table = {true, true};
      break;
    case 1:  // copy: x_t = s_t.
      src.kind = WindowKind::kCopy;
      src.free_inputs = 1;
      src.depth = 0;
      src.sources = {pick()};
      src.table = {false, true};
      break;
    case 2:  // delay: x_t = s_{t-d}.
      src = delay_window_source(
          std::uniform_int_distribution<int>(1, kCoGenDepthMax)(rng));
      src.target = "x";
      src.sources = {pick()};
      break;
    default: {  // window: a random boolean function of the whole window.
      src.kind = WindowKind::kWindow;
      do {
        src.free_inputs =
            std::uniform_int_distribution<int>(1, kCoGenFreeInputsMax)(rng);
        src.depth =
            std::uniform_int_distribution<int>(0, kCoGenDepthMax)(rng);
      } while (src.free_inputs * (src.depth + 1) > kCoGenWindowBitsMax);
      // Distinct sources, as many as the readable list allows.
      std::vector<std::string> pool = readable;
      const int m = std::min<int>(src.free_inputs, (int)pool.size());
      src.free_inputs = m;
      for (int v = 0; v < m; ++v) {
        const std::size_t at = std::uniform_int_distribution<std::size_t>(
            0, pool.size() - 1)(rng);
        src.sources.push_back(pool[at]);
        pool.erase(pool.begin() + at);
      }
      src.table.assign(1u << (m * (src.depth + 1)), false);
      for (unsigned idx = 0; idx < src.table.size(); ++idx)
        src.table[idx] = coin(rng);
      break;
    }
  }
  return src;
}

// The table T_out of a window source: the same table as T_in's, over the
// source signals and the target x; lambda(q) sets x to f(current letter, q),
// where the current letter may carry an Ofree signal (the controller's
// same-step choice).
std::string window_tout_file(const WindowSource& src) {
  return window_tin_file(src);
}

std::string window_psi_out(const WindowSource& src) {
  return window_psi_in(src);
}

}  // namespace ltlf_ek
