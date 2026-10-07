/**
 * @file det_math.cpp
 * @brief Ядро движка: математика, одинаковая бит в бит на любой
 * платформе (см. det_math.h).
 *
 * Только сложение, вычитание, умножение и деление в double, точный
 * floor и разбор числа на биты: их результат IEEE 754 задаёт
 * однозначно. Коэффициенты рядов — 1/n! и 1/n, константы — π и ln 2,
 * разложенные на две части для точной редукции аргумента.
 */
#include "det_math.h"
STRICT_FP_BEGIN
#include <cmath>
#include <cstring>
#include <limits>

namespace dmath {

namespace {

constexpr f64 PI      = 3.141592653589793;
constexpr f64 HALF_PI = 1.5707963267948966;
constexpr f64 PI_6    = 0.5235987755982988;
constexpr f64 SQRT3   = 1.7320508075688772;
/// 2 − √3 = tg(π/12): выше него атан сводится к π/6 + атан малого.
constexpr f64 TAN_PI_12 = 0.2679491924311227;
constexpr f64 TWO_OVER_PI = 0.6366197723675814;
/// π/2 двумя частями: старшая — 33 значащих бита, произведение на
/// номер четверти до 2^20 точно; младшая — остаток.
constexpr f64 PIO2_HI = 1.5707963267341256;
constexpr f64 PIO2_LO = 6.077100506506192e-11;
/// ln 2 так же: старшая — 32 бита.
constexpr f64 LN2_HI = 6.931471803691238e-01;
constexpr f64 LN2_LO = 1.9082149292705877e-10;
constexpr f64 INV_LN2 = 1.4426950408889634;

f64 nan() { return std::numeric_limits<f64>::quiet_NaN(); }
f64 inf() { return std::numeric_limits<f64>::infinity(); }

bool isNan(f64 x) { return x != x; }

/// Целое ближайшее к x как double: floor(x + 0.5) — точный.
f64 nearest(f64 x) { return std::floor(x + 0.5); }

/// 2^k как double, k в [−1022, 1023]: собирается по битам, без ldexp
/// платформы.
f64 pow2(i32 k) {
    const u64 bits = (u64)(k + 1023) << 52;
    f64 d;
    std::memcpy(&d, &bits, sizeof(d));
    return d;
}

/// sin r для |r| <= π/4 с запасом: ряд до r^17, хвост меньше 1e-19.
f64 sinKernel(f64 r) {
    const f64 z = r * r;
    const f64 p = -1.0 / 6.0 + z * (1.0 / 120.0 + z * (-1.0 / 5040.0 + z * (1.0 / 362880.0 +
                  z * (-1.0 / 39916800.0 + z * (1.0 / 6227020800.0 + z * (-1.0 / 1307674368000.0 +
                  z * (1.0 / 355687428096000.0)))))));
    return r + r * z * p;
}

/// cos r для |r| <= π/4 с запасом: ряд до r^18.
f64 cosKernel(f64 r) {
    const f64 z = r * r;
    const f64 p = 1.0 / 24.0 + z * (-1.0 / 720.0 + z * (1.0 / 40320.0 + z * (-1.0 / 3628800.0 +
                  z * (1.0 / 479001600.0 + z * (-1.0 / 87178291200.0 + z * (1.0 / 20922789888000.0 +
                  z * (-1.0 / 6402373705728000.0)))))));
    return 1.0 - 0.5 * z + z * z * p;
}

/// Четверть и остаток: x = k·π/2 + r. Точность — для |x| до ~10^6;
/// дальше она падает, но однозначность остаётся: те же операции дают
/// те же биты везде. Больше 10^9 угол сперва сводится к одному обороту
/// точным fmod (его результат IEEE задаёт однозначно): иначе номер
/// четверти не влез бы в i64, а приведение — неопределённое поведение,
/// и x86 с ARM64 разошлись бы.
f64 reduce(f64 x, i64& quadrant) {
    constexpr f64 TWO_PI = 6.283185307179586;
    if (!(x < 1e9 && x > -1e9)) x = std::fmod(x, TWO_PI);
    const f64 k = nearest(x * TWO_OVER_PI);
    quadrant = (i64)k;
    return (x - k * PIO2_HI) - k * PIO2_LO;
}

/// атан для |t| <= tg(π/12): ряд до t^33.
f64 atanSeries(f64 t) {
    const f64 z = t * t;
    f64 s = 0.0;
    // Горнер с конца: −1/3, 1/5, −1/7, … , 1/33 (нечётные знаменатели).
    for (i32 n = 33; n >= 3; n -= 2) {
        const f64 c = ((n / 2) % 2 == 1) ? -1.0 / (f64)n : 1.0 / (f64)n;
        s = c + z * s;
    }
    return t + t * z * s;
}

/// атан для 0 <= t <= 1.
f64 atan01(f64 t) {
    if (t > TAN_PI_12) return PI_6 + atanSeries((t * SQRT3 - 1.0) / (t + SQRT3));
    return atanSeries(t);
}

} // namespace

// ------------------------------------------------------------
// double
// ------------------------------------------------------------

f64 sinD(f64 x) {
    if (isNan(x) || x == inf() || x == -inf()) return nan();
    if (x == 0.0) return x;   // ±0 — со своим знаком, как у libm
    i64 q;
    const f64 r = reduce(x, q);
    switch (q & 3) {
        case 0:  return sinKernel(r);
        case 1:  return cosKernel(r);
        case 2:  return -sinKernel(r);
        default: return -cosKernel(r);
    }
}

f64 cosD(f64 x) {
    if (isNan(x) || x == inf() || x == -inf()) return nan();
    i64 q;
    const f64 r = reduce(x, q);
    switch (q & 3) {
        case 0:  return cosKernel(r);
        case 1:  return -sinKernel(r);
        case 2:  return -cosKernel(r);
        default: return sinKernel(r);
    }
}

f64 expD(f64 x) {
    if (isNan(x)) return nan();
    // Границы double: выше — бесконечность, ниже — меньше половины
    // наименьшего подстрочного, то есть ноль.
    if (x > 709.782712893384) return inf();
    if (x < -745.1332191019412) return 0.0;
    const f64 k = nearest(x * INV_LN2);
    const f64 r = (x - k * LN2_HI) - k * LN2_LO;   // |r| <= ln2/2
    // e^r рядом до r^13: хвост меньше 1e-17.
    const f64 p = 1.0 + r * (1.0 + r * (1.0 / 2.0 + r * (1.0 / 6.0 + r * (1.0 / 24.0 +
                  r * (1.0 / 120.0 + r * (1.0 / 720.0 + r * (1.0 / 5040.0 + r * (1.0 / 40320.0 +
                  r * (1.0 / 362880.0 + r * (1.0 / 3628800.0 + r * (1.0 / 39916800.0 +
                  r * (1.0 / 479001600.0 + r * (1.0 / 6227020800.0)))))))))))));
    const i32 ki = (i32)k;
    // 2^k множителем: у края диапазона — в два приёма, чтобы каждый
    // множитель оставался нормальным числом; в подстрочные результат
    // уходит последним умножением, одним округлением.
    if (ki > 1023) return p * pow2(1023) * pow2(ki - 1023);
    if (ki < -1022) return (p * pow2(ki + 1022)) * pow2(-1022);
    return p * pow2(ki);
}

f64 logD(f64 x) {
    if (isNan(x) || x < 0.0) return nan();
    if (x == 0.0) return -inf();
    if (x == inf()) return inf();
    // Подстрочные — сперва в нормальные.
    i32 bias = 0;
    if (x < 2.2250738585072014e-308) { x *= pow2(54); bias = -54; }
    u64 bits;
    std::memcpy(&bits, &x, sizeof(bits));
    i32 e = (i32)((bits >> 52) & 0x7FF) - 1023 + bias;
    // Мантисса в [1, 2), затем в [√½, √2).
    bits = (bits & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull;
    f64 m;
    std::memcpy(&m, &bits, sizeof(m));
    if (m > 1.4142135623730951) { m *= 0.5; e += 1; }
    // ln m = 2·artanh s, s = (m−1)/(m+1), |s| <= 0.1716: ряд до s^27.
    const f64 s = (m - 1.0) / (m + 1.0);
    const f64 z = s * s;
    f64 t = 0.0;
    for (i32 n = 27; n >= 3; n -= 2) t = 1.0 / (f64)n + z * t;
    const f64 lnm = 2.0 * (s + s * z * t);
    const f64 fe = (f64)e;
    return fe * LN2_HI + (fe * LN2_LO + lnm);
}

f64 atan2D(f64 y, f64 x) {
    if (isNan(x) || isNan(y)) return nan();
    // Знак — по битам, а не сравнением: −0 отличается от +0 так же, как
    // у libm (atan2(+0, −0) = π, atan2(−0, 1) = −0).
    const bool xNeg = std::signbit(x), yNeg = std::signbit(y);
    const f64 ax = xNeg ? -x : x;
    const f64 ay = yNeg ? -y : y;
    f64 a;
    if (ay == 0.0) {
        a = xNeg ? PI : 0.0;
    } else if (ax == inf() || ay == inf()) {
        // Бесконечности: направление по знакам, как у libm.
        a = (ax == inf() && ay == inf()) ? PI / 4.0 : (ay == inf() ? HALF_PI : 0.0);
        if (xNeg) a = PI - a;
    } else {
        const bool steep = ay > ax;
        a = steep ? atan01(ax / ay) : atan01(ay / ax);
        if (steep) a = HALF_PI - a;
        if (xNeg) a = PI - a;
    }
    return yNeg ? -a : a;
}

// ------------------------------------------------------------
// float
// ------------------------------------------------------------

f32 sin(f32 x) { return (f32)sinD((f64)x); }
f32 cos(f32 x) { return (f32)cosD((f64)x); }
f32 exp(f32 x) { return (f32)expD((f64)x); }
f32 log(f32 x) { return (f32)logD((f64)x); }
f32 atan2(f32 y, f32 x) { return (f32)atan2D((f64)y, (f64)x); }

f32 pow(f32 x, f32 y) {
    const f64 dx = (f64)x, dy = (f64)y;
    // Как у libm: x^0 = 1 и 1^y = 1 даже для не числа.
    if (dy == 0.0 || dx == 1.0) return 1.f;
    if (isNan(dx) || isNan(dy)) return (f32)nan();
    if (dx == 0.0) return dy > 0.0 ? 0.f : (f32)inf();
    if (dx < 0.0) {
        // Отрицательное основание — только в целой степени; знак — по
        // чётности показателя.
        if (std::floor(dy) != dy) return (f32)nan();
        const f64 r = expD(dy * logD(-dx));
        const bool odd = std::fmod(dy, 2.0) != 0.0;
        return (f32)(odd ? -r : r);
    }
    return (f32)expD(dy * logD(dx));
}

} // namespace dmath
