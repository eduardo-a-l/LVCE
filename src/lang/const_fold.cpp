#include "const_fold.hpp"

#include <cmath>
#include <limits>
#include <numeric>

namespace lvce::lang::detail {
namespace {

using K = TokenKind;
constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

std::optional<std::int64_t> add_ck(std::int64_t a, std::int64_t b) {
  if ((b > 0 && a > kMax - b) || (b < 0 && a < kMin - b)) return std::nullopt;
  return a + b;
}
std::optional<std::int64_t> sub_ck(std::int64_t a, std::int64_t b) {
  if ((b < 0 && a > kMax + b) || (b > 0 && a < kMin + b)) return std::nullopt;
  return a - b;
}
std::optional<std::int64_t> mul_ck(std::int64_t a, std::int64_t b) {
  // Decide whether a * b fits BEFORE multiplying: signed overflow is undefined behavior.
  if (a == 0 || b == 0) return 0;
  if (a > 0) {
    if (b > 0 ? a > kMax / b : b < kMin / a) return std::nullopt;
  } else {
    if (b > 0 ? a < kMin / b : a < kMax / b) return std::nullopt;
  }
  return a * b;
}

std::optional<Rational> rat_add(const Rational& a, const Rational& b) {
  const auto l = mul_ck(a.num, b.den);
  const auto r = mul_ck(b.num, a.den);
  const auto d = mul_ck(a.den, b.den);
  if (!l || !r || !d) return std::nullopt;
  const auto n = add_ck(*l, *r);
  return n ? make_ratio(*n, *d) : std::nullopt;
}
std::optional<Rational> rat_neg(const Rational& a) {
  if (a.num == kMin) return std::nullopt;
  return Rational{-a.num, a.den};
}
std::optional<Rational> rat_mul(const Rational& a, const Rational& b) {
  const auto n = mul_ck(a.num, b.num);
  const auto d = mul_ck(a.den, b.den);
  return (n && d) ? make_ratio(*n, *d) : std::nullopt;
}
std::optional<Rational> rat_div(const Rational& a, const Rational& b) {
  if (b.num == 0) return std::nullopt;
  const auto n = mul_ck(a.num, b.den);
  const auto d = mul_ck(a.den, b.num);
  return (n && d) ? make_ratio(*n, *d) : std::nullopt;
}
// Exponentiation by squaring; negative exponents invert the base.
std::optional<Rational> rat_pow(Rational base, std::int64_t exp) {
  if (exp < 0) {
    if (base.num == 0 || exp == kMin) return std::nullopt;
    const auto inv = make_ratio(base.den, base.num);
    if (!inv) return std::nullopt;
    base = *inv;
    exp = -exp;
  }
  Rational result{1, 1};
  while (exp > 0) {
    if (exp & 1) {
      const auto r = rat_mul(result, base);
      if (!r) return std::nullopt;
      result = *r;
    }
    exp >>= 1;
    if (exp > 0) {
      const auto b = rat_mul(base, base);
      if (!b) return std::nullopt;
      base = *b;
    }
  }
  return result;
}

std::optional<ConstValue> finite(double d) {
  if (!std::isfinite(d)) return std::nullopt;
  return ConstValue{d};
}

}  // namespace

std::optional<Rational> make_ratio(std::int64_t num, std::int64_t den) {
  if (den == 0 || num == kMin || den == kMin) return std::nullopt;
  if (den < 0) {
    num = -num;
    den = -den;
  }
  const std::int64_t g = std::gcd(num, den);
  return Rational{num / g, den / g};
}

int compare_ratio(const Rational& a, const Rational& b) {
  const auto l = mul_ck(a.num, b.den);
  const auto r = mul_ck(b.num, a.den);
  if (l && r) return *l < *r ? -1 : (*l > *r ? 1 : 0);
  const long double x = static_cast<long double>(a.num) / static_cast<long double>(a.den);
  const long double y = static_cast<long double>(b.num) / static_cast<long double>(b.den);
  return x < y ? -1 : (x > y ? 1 : 0);
}

std::optional<double> as_double(const ConstValue& v) {
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<double>(*i);
  if (const auto* r = std::get_if<Rational>(&v)) return static_cast<double>(r->num) / static_cast<double>(r->den);
  if (const auto* d = std::get_if<double>(&v)) return *d;
  return std::nullopt;
}

std::optional<Rational> as_ratio(const ConstValue& v) {
  if (const auto* i = std::get_if<std::int64_t>(&v)) return Rational{*i, 1};
  if (const auto* r = std::get_if<Rational>(&v)) return *r;
  return std::nullopt;
}

std::optional<ConstValue> fold_unary(K op, const ConstValue& v) {
  if (op == K::Bang) {
    if (const auto* b = std::get_if<bool>(&v)) return ConstValue{!*b};
    return std::nullopt;
  }
  if (op != K::Minus) return std::nullopt;
  if (const auto* i = std::get_if<std::int64_t>(&v)) {
    if (*i == kMin) return std::nullopt;
    return ConstValue{-*i};
  }
  if (const auto* r = std::get_if<Rational>(&v)) {
    const auto n = rat_neg(*r);
    return n ? std::optional<ConstValue>{*n} : std::nullopt;
  }
  if (const auto* d = std::get_if<double>(&v)) return ConstValue{-*d};
  return std::nullopt;
}

std::optional<ConstValue> fold_binary(K op, const ConstValue& a, const ConstValue& b) {
  // Pitch arithmetic: note +- int, int + note, note - note.
  const auto* pa = std::get_if<PitchValue>(&a);
  const auto* pb = std::get_if<PitchValue>(&b);
  const auto* ia = std::get_if<std::int64_t>(&a);
  const auto* ib = std::get_if<std::int64_t>(&b);
  if (pa || pb) {
    std::optional<std::int64_t> r;
    if (pa && ib && op == K::Plus) r = add_ck(pa->midi, *ib);
    else if (ia && pb && op == K::Plus) r = add_ck(*ia, pb->midi);
    else if (pa && ib && op == K::Minus) r = sub_ck(pa->midi, *ib);
    else if (pa && pb && op == K::Minus) {
      const auto diff = sub_ck(pa->midi, pb->midi);
      return diff ? std::optional<ConstValue>{*diff} : std::nullopt;
    } else return std::nullopt;
    return r ? std::optional<ConstValue>{PitchValue{*r}} : std::nullopt;
  }
  if (const auto* sa = std::get_if<std::string>(&a)) {
    const auto* sb = std::get_if<std::string>(&b);
    if (sb && op == K::Plus) return ConstValue{*sa + *sb};
    return std::nullopt;
  }
  if (std::holds_alternative<bool>(a) || std::holds_alternative<bool>(b) || std::holds_alternative<std::string>(b)) {
    return std::nullopt;
  }

  // Numeric: any float makes the result a float.
  if (std::holds_alternative<double>(a) || std::holds_alternative<double>(b)) {
    const double x = *as_double(a);
    const double y = *as_double(b);
    switch (op) {
      case K::Plus: return finite(x + y);
      case K::Minus: return finite(x - y);
      case K::Star: return finite(x * y);
      case K::Slash: return y == 0.0 ? std::nullopt : finite(x / y);
      case K::Percent: return y == 0.0 ? std::nullopt : finite(std::fmod(x, y));
      case K::StarStar: return finite(std::pow(x, y));
      default: return std::nullopt;
    }
  }
  if (ia && ib) {  // int op int
    switch (op) {
      case K::Plus: { const auto r = add_ck(*ia, *ib); return r ? std::optional<ConstValue>{*r} : std::nullopt; }
      case K::Minus: { const auto r = sub_ck(*ia, *ib); return r ? std::optional<ConstValue>{*r} : std::nullopt; }
      case K::Star: { const auto r = mul_ck(*ia, *ib); return r ? std::optional<ConstValue>{*r} : std::nullopt; }
      case K::Slash: {
        const auto r = make_ratio(*ia, *ib);  // exact: 1/4 is a ratio, not 0
        return r ? std::optional<ConstValue>{*r} : std::nullopt;
      }
      case K::Percent:
        if (*ib == 0 || (*ia == kMin && *ib == -1)) return std::nullopt;
        return ConstValue{*ia % *ib};
      case K::StarStar: {
        if (*ib < 0) return std::nullopt;
        const auto r = rat_pow(Rational{*ia, 1}, *ib);
        return r ? std::optional<ConstValue>{r->num} : std::nullopt;
      }
      default: return std::nullopt;
    }
  }
  // At least one ratio; the other is an int or ratio.
  const auto ra = as_ratio(a);
  const auto rb = as_ratio(b);
  if (!ra || !rb) return std::nullopt;
  std::optional<Rational> r;
  switch (op) {
    case K::Plus: r = rat_add(*ra, *rb); break;
    case K::Minus: { const auto nb = rat_neg(*rb); if (nb) r = rat_add(*ra, *nb); break; }
    case K::Star: r = rat_mul(*ra, *rb); break;
    case K::Slash: r = rat_div(*ra, *rb); break;
    case K::StarStar:
      if (!ib) return std::nullopt;  // the exponent must be an int
      r = rat_pow(*ra, *ib);
      break;
    default: return std::nullopt;
  }
  return r ? std::optional<ConstValue>{*r} : std::nullopt;
}

}  // namespace lvce::lang::detail
