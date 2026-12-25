// The simulation is written once, as templates over a "width".
//   Wide1: plain float, one universe.   Wide8: AVX2, eight universes.
// Only operations that IEEE 754 rounds exactly (+ - * / sqrt, compare, select)
// are exposed, so both widths, and every compiler, produce the same bits.
// Never add rcp/rsqrt approximations, FMA, or libm sin/cos/exp here.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__AVX2__)
#include <immintrin.h>
#define FP_HAS_WIDE8 1
#endif

namespace fp {

struct Wide1 {
    using F = float;
    using U = uint32_t;
    using M = bool;
    static constexpr int lanes = 1;
};
inline float sel(bool m, float a, float b) { return m ? a : b; }
inline float vmin(float a, float b) { return a < b ? a : b; }
inline float vmax(float a, float b) { return a > b ? a : b; }
inline float vabs(float a) { return std::fabs(a); }
inline float vsqrt(float a) { return std::sqrt(a); }
inline bool any(bool m) { return m; }
inline bool all(bool m) { return m; }
inline float unitFloat(uint32_t s) {  // random bits -> [0, 1)
    uint32_t b = (s >> 9) | 0x3f800000u;
    float f;
    std::memcpy(&f, &b, 4);
    return f - 1.0f;
}

#if FP_HAS_WIDE8
struct M8 {
    __m256 v;
    friend M8 operator&(M8 a, M8 b) { return {_mm256_and_ps(a.v, b.v)}; }
    friend M8 operator|(M8 a, M8 b) { return {_mm256_or_ps(a.v, b.v)}; }
    friend M8 operator!(M8 a) {
        return {_mm256_xor_ps(a.v, _mm256_castsi256_ps(_mm256_set1_epi32(-1)))};
    }
};
struct F8 {
    __m256 v;
    F8() = default;
    F8(__m256 x) : v(x) {}
    F8(float x) : v(_mm256_set1_ps(x)) {}
    friend F8 operator+(F8 a, F8 b) { return _mm256_add_ps(a.v, b.v); }
    friend F8 operator-(F8 a, F8 b) { return _mm256_sub_ps(a.v, b.v); }
    friend F8 operator*(F8 a, F8 b) { return _mm256_mul_ps(a.v, b.v); }
    friend F8 operator/(F8 a, F8 b) { return _mm256_div_ps(a.v, b.v); }
    friend F8 operator-(F8 a) { return _mm256_xor_ps(a.v, _mm256_set1_ps(-0.0f)); }
    friend M8 operator<(F8 a, F8 b) { return {_mm256_cmp_ps(a.v, b.v, _CMP_LT_OQ)}; }
    friend M8 operator>(F8 a, F8 b) { return {_mm256_cmp_ps(a.v, b.v, _CMP_GT_OQ)}; }
    friend M8 operator<=(F8 a, F8 b) { return {_mm256_cmp_ps(a.v, b.v, _CMP_LE_OQ)}; }
    friend M8 operator>=(F8 a, F8 b) { return {_mm256_cmp_ps(a.v, b.v, _CMP_GE_OQ)}; }
    friend M8 operator==(F8 a, F8 b) { return {_mm256_cmp_ps(a.v, b.v, _CMP_EQ_OQ)}; }
};
struct U8 {
    __m256i v;
    U8() = default;
    U8(__m256i x) : v(x) {}
    U8(uint32_t x) : v(_mm256_set1_epi32((int)x)) {}
    friend U8 operator^(U8 a, U8 b) { return _mm256_xor_si256(a.v, b.v); }
    friend U8 operator+(U8 a, U8 b) { return _mm256_add_epi32(a.v, b.v); }
    friend U8 operator<<(U8 a, int n) { return _mm256_slli_epi32(a.v, n); }
    friend U8 operator>>(U8 a, int n) { return _mm256_srli_epi32(a.v, n); }
};
struct Wide8 {
    using F = F8;
    using U = U8;
    using M = M8;
    static constexpr int lanes = 8;
};
inline F8 sel(M8 m, F8 a, F8 b) { return _mm256_blendv_ps(b.v, a.v, m.v); }
inline F8 vmin(F8 a, F8 b) { return _mm256_min_ps(a.v, b.v); }
inline F8 vmax(F8 a, F8 b) { return _mm256_max_ps(a.v, b.v); }
inline F8 vabs(F8 a) { return _mm256_andnot_ps(_mm256_set1_ps(-0.0f), a.v); }
inline F8 vsqrt(F8 a) { return _mm256_sqrt_ps(a.v); }
inline bool any(M8 m) { return _mm256_movemask_ps(m.v) != 0; }
inline bool all(M8 m) { return _mm256_movemask_ps(m.v) == 0xff; }
inline F8 unitFloat(U8 s) {
    __m256i b = _mm256_or_si256(_mm256_srli_epi32(s.v, 9), _mm256_set1_epi32(0x3f800000));
    return _mm256_sub_ps(_mm256_castsi256_ps(b), _mm256_set1_ps(1.0f));
}
#endif

template <class U>
inline auto rnd(U& s) {  // xorshift32; state must never be zero
    s = s ^ (s << 13);
    s = s ^ (s >> 17);
    s = s ^ (s << 5);
    return unitFloat(s);
}
}  // namespace fp
