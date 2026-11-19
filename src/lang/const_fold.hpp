#pragma once
// Compile-time constant values and exact arithmetic on them (internal to the language layer).
// Integers and rationals use overflow-checked 64-bit arithmetic; anything that overflows or is
// undefined (division by zero) folds to nullopt rather than a wrong value.
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

#include <lvce/lang/token.hpp>

namespace lvce::lang::detail {

struct Rational {
  std::int64_t num = 0;
  std::int64_t den = 1;  // always > 0, gcd(num, den) == 1
  bool operator==(const Rational&) const = default;
};
struct PitchValue {  // a MIDI note number (not range-checked: C4 + 100 folds fine)
  std::int64_t midi = 0;
  bool operator==(const PitchValue&) const = default;
};

using ConstValue = std::variant<std::int64_t, Rational, double, bool, std::string, PitchValue>;

[[nodiscard]] std::optional<Rational> make_ratio(std::int64_t num, std::int64_t den);
[[nodiscard]] std::optional<ConstValue> fold_unary(TokenKind op, const ConstValue& v);
[[nodiscard]] std::optional<ConstValue> fold_binary(TokenKind op, const ConstValue& a, const ConstValue& b);

// Three-way comparison of two ratios: exact when the cross products fit in 64 bits, otherwise
// by floating point (only reachable for absurdly large numerators and denominators).
[[nodiscard]] int compare_ratio(const Rational& a, const Rational& b);

// Numeric view of a constant (int, ratio or float); nullopt for other kinds.
[[nodiscard]] std::optional<double> as_double(const ConstValue& v);
[[nodiscard]] std::optional<Rational> as_ratio(const ConstValue& v);  // int or ratio only

}  // namespace lvce::lang::detail
