/*
 * Four points at a time.
 *
 * A stage the port draws itself (Zio's fog, the Hydrofoil's sea: depth.c) is the same sum at every point of its
 * picture, some 400,000 of them a frame: more than a small machine's cores can do in a frame's time when the points
 * are taken one by one. Here are the steps of such a sum for four points at once, by the processor's own
 * instructions: SSE2, which every 64-bit PC has, or NEON, which every 64-bit ARM has. Any other processor takes the
 * four in turn: the same picture, only slower.
 */
#ifndef PSIV_FOUR_H
#define PSIV_FOUR_H

#include <stdint.h>
#include <string.h>

#if defined(__x86_64__) || defined(_M_X64)

#include <emmintrin.h>
typedef __m128  F4;                      /* four floats */
typedef __m128i I4;                      /* four 32-bit whole numbers */
static inline F4 f4(float v) { return _mm_set1_ps(v); }
static inline F4 f4_load(const float *p) { return _mm_loadu_ps(p); }
static inline void f4_store(float *p, F4 a) { _mm_storeu_ps(p, a); }
static inline F4 f4_add(F4 a, F4 b) { return _mm_add_ps(a, b); }
static inline F4 f4_sub(F4 a, F4 b) { return _mm_sub_ps(a, b); }
static inline F4 f4_mul(F4 a, F4 b) { return _mm_mul_ps(a, b); }
static inline F4 f4_div(F4 a, F4 b) { return _mm_div_ps(a, b); }
static inline F4 f4_sqrt(F4 a) { return _mm_sqrt_ps(a); }
static inline F4 f4_min(F4 a, F4 b) { return _mm_min_ps(a, b); }
static inline F4 f4_max(F4 a, F4 b) { return _mm_max_ps(a, b); }
static inline F4 f4_of(I4 a) { return _mm_cvtepi32_ps(a); }
static inline I4 f4_int(F4 a) { return _mm_cvttps_epi32(a); }                /* toward zero, as (int) does */
static inline F4 f4_bits(I4 a) { return _mm_castsi128_ps(a); }                /* the floats whose bits these are */
static inline I4 i4(int32_t v) { return _mm_set1_epi32(v); }
static inline I4 i4_load(const void *p) { return _mm_loadu_si128((const __m128i *)p); }
static inline void i4_store(void *p, I4 a) { _mm_storeu_si128((__m128i *)p, a); }
static inline I4 i4_add(I4 a, I4 b) { return _mm_add_epi32(a, b); }
static inline I4 i4_sub(I4 a, I4 b) { return _mm_sub_epi32(a, b); }
static inline I4 i4_and(I4 a, I4 b) { return _mm_and_si128(a, b); }
static inline I4 i4_or(I4 a, I4 b) { return _mm_or_si128(a, b); }
#define i4_shl(a, n) _mm_slli_epi32(a, n)
#define i4_shr(a, n) _mm_srli_epi32(a, n)                                    /* (zeros come in at the top) */
/* each of the four as two 16-bit numbers: the two products, added */
static inline I4 i4_pairs(I4 a, I4 b) { return _mm_madd_epi16(a, b); }
/* all ones where it is so, else 0; a where m is all ones, b where it is 0; the four of m as bits 0 to 3 */
static inline I4 i4_same(I4 a, I4 b) { return _mm_cmpeq_epi32(a, b); }
static inline I4 i4_less(I4 a, I4 b) { return _mm_cmplt_epi32(a, b); }
static inline I4 i4_pick(I4 m, I4 a, I4 b) { return _mm_or_si128(_mm_and_si128(m, a), _mm_andnot_si128(m, b)); }
static inline int i4_which(I4 m) { return _mm_movemask_ps(_mm_castsi128_ps(m)); }
/* the lowest byte of each */
static inline void i4_store_bytes(uint8_t *p, I4 a) {
    a = _mm_packs_epi32(a, a);
    int v = _mm_cvtsi128_si32(_mm_packus_epi16(a, a));
    memcpy(p, &v, 4);
}
/* t[] at four places */
static inline I4 i4_look(const uint32_t *t, I4 at) {
    uint64_t lo = (uint64_t)_mm_cvtsi128_si64(at), hi = (uint64_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(at, at));
    return _mm_unpacklo_epi64(_mm_unpacklo_epi32(_mm_cvtsi32_si128((int)t[(uint32_t)lo]), _mm_cvtsi32_si128((int)t[lo >> 32])),
                              _mm_unpacklo_epi32(_mm_cvtsi32_si128((int)t[(uint32_t)hi]), _mm_cvtsi32_si128((int)t[hi >> 32])));
}

/* the same for a t[] of pairs (2n and 2n + 1): the first of each in *a, the second in *b; and four pairs put down */
static inline void f4_look2(const float *t, I4 at, F4 *a, F4 *b) {
    uint64_t lo = (uint64_t)_mm_cvtsi128_si64(at), hi = (uint64_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(at, at));
#define FOUR_PAIR(n) _mm_loadl_epi64((const __m128i *)(const void *)&t[(size_t)(n) * 2])
    F4 p = _mm_castsi128_ps(_mm_unpacklo_epi64(FOUR_PAIR((uint32_t)lo), FOUR_PAIR(lo >> 32)));
    F4 q = _mm_castsi128_ps(_mm_unpacklo_epi64(FOUR_PAIR((uint32_t)hi), FOUR_PAIR(hi >> 32)));
#undef FOUR_PAIR
    *a = _mm_shuffle_ps(p, q, 0x88);
    *b = _mm_shuffle_ps(p, q, 0xDD);
}
static inline void f4_store2(float *p, F4 a, F4 b) { _mm_storeu_ps(p, _mm_unpacklo_ps(a, b)); _mm_storeu_ps(p + 4, _mm_unpackhi_ps(a, b)); }

#elif defined(__aarch64__) || defined(_M_ARM64)

#include <arm_neon.h>
typedef float32x4_t F4;
typedef int32x4_t   I4;
static inline F4 f4(float v) { return vdupq_n_f32(v); }
static inline F4 f4_load(const float *p) { return vld1q_f32(p); }
static inline void f4_store(float *p, F4 a) { vst1q_f32(p, a); }
static inline F4 f4_add(F4 a, F4 b) { return vaddq_f32(a, b); }
static inline F4 f4_sub(F4 a, F4 b) { return vsubq_f32(a, b); }
static inline F4 f4_mul(F4 a, F4 b) { return vmulq_f32(a, b); }
static inline F4 f4_div(F4 a, F4 b) { return vdivq_f32(a, b); }
static inline F4 f4_sqrt(F4 a) { return vsqrtq_f32(a); }
static inline F4 f4_min(F4 a, F4 b) { return vminq_f32(a, b); }
static inline F4 f4_max(F4 a, F4 b) { return vmaxq_f32(a, b); }
static inline F4 f4_of(I4 a) { return vcvtq_f32_s32(a); }
static inline I4 f4_int(F4 a) { return vcvtq_s32_f32(a); }
static inline F4 f4_bits(I4 a) { return vreinterpretq_f32_s32(a); }
static inline I4 i4(int32_t v) { return vdupq_n_s32(v); }
static inline I4 i4_load(const void *p) { return vreinterpretq_s32_u8(vld1q_u8((const uint8_t *)p)); }
static inline void i4_store(void *p, I4 a) { vst1q_u8((uint8_t *)p, vreinterpretq_u8_s32(a)); }
static inline I4 i4_add(I4 a, I4 b) { return vaddq_s32(a, b); }
static inline I4 i4_sub(I4 a, I4 b) { return vsubq_s32(a, b); }
static inline I4 i4_and(I4 a, I4 b) { return vandq_s32(a, b); }
static inline I4 i4_or(I4 a, I4 b) { return vorrq_s32(a, b); }
#define i4_shl(a, n) vshlq_n_s32(a, n)
#define i4_shr(a, n) vreinterpretq_s32_u32(vshrq_n_u32(vreinterpretq_u32_s32(a), n))
static inline I4 i4_pairs(I4 a, I4 b) {
    int16x8_t p = vreinterpretq_s16_s32(a), q = vreinterpretq_s16_s32(b);
    return vpaddq_s32(vmull_s16(vget_low_s16(p), vget_low_s16(q)), vmull_high_s16(p, q));
}
static inline I4 i4_same(I4 a, I4 b) { return vreinterpretq_s32_u32(vceqq_s32(a, b)); }
static inline I4 i4_less(I4 a, I4 b) { return vreinterpretq_s32_u32(vcltq_s32(a, b)); }
static inline I4 i4_pick(I4 m, I4 a, I4 b) { return vbslq_s32(vreinterpretq_u32_s32(m), a, b); }
static inline int i4_which(I4 m) {
    static const uint32_t BIT[4] = {1, 2, 4, 8};
    return (int)vaddvq_u32(vandq_u32(vreinterpretq_u32_s32(m), vld1q_u32(BIT)));
}
static inline void i4_store_bytes(uint8_t *p, I4 a) {
    uint16x4_t h = vmovn_u32(vreinterpretq_u32_s32(a));
    uint32_t v = vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(h, h))), 0);
    memcpy(p, &v, 4);
}
static inline I4 i4_look(const uint32_t *t, I4 at) {
    uint64_t lo = vgetq_lane_u64(vreinterpretq_u64_s32(at), 0), hi = vgetq_lane_u64(vreinterpretq_u64_s32(at), 1);
    uint32x4_t r = vdupq_n_u32(t[(uint32_t)lo]);
    r = vld1q_lane_u32(&t[lo >> 32], r, 1);
    r = vld1q_lane_u32(&t[(uint32_t)hi], r, 2);
    r = vld1q_lane_u32(&t[hi >> 32], r, 3);
    return vreinterpretq_s32_u32(r);
}

static inline void f4_look2(const float *t, I4 at, F4 *a, F4 *b) {
    uint64_t lo = vgetq_lane_u64(vreinterpretq_u64_s32(at), 0), hi = vgetq_lane_u64(vreinterpretq_u64_s32(at), 1);
    float32x4_t p = vcombine_f32(vld1_f32(&t[(size_t)(uint32_t)lo * 2]), vld1_f32(&t[(size_t)(lo >> 32) * 2]));
    float32x4_t q = vcombine_f32(vld1_f32(&t[(size_t)(uint32_t)hi * 2]), vld1_f32(&t[(size_t)(hi >> 32) * 2]));
    *a = vuzp1q_f32(p, q);
    *b = vuzp2q_f32(p, q);
}
static inline void f4_store2(float *p, F4 a, F4 b) { vst1q_f32(p, vzip1q_f32(a, b)); vst1q_f32(p + 4, vzip2q_f32(a, b)); }

#else

#include <math.h>
typedef struct { float v[4]; } F4;
typedef struct { int32_t v[4]; } I4;
#define FOUR_EACH(T, sum) do { T r; for (int i = 0; i < 4; i++) r.v[i] = (sum); return r; } while (0)
static inline F4 f4(float v) { FOUR_EACH(F4, v); }
static inline F4 f4_load(const float *p) { FOUR_EACH(F4, p[i]); }
static inline void f4_store(float *p, F4 a) { for (int i = 0; i < 4; i++) p[i] = a.v[i]; }
static inline F4 f4_add(F4 a, F4 b) { FOUR_EACH(F4, a.v[i] + b.v[i]); }
static inline F4 f4_sub(F4 a, F4 b) { FOUR_EACH(F4, a.v[i] - b.v[i]); }
static inline F4 f4_mul(F4 a, F4 b) { FOUR_EACH(F4, a.v[i] * b.v[i]); }
static inline F4 f4_div(F4 a, F4 b) { FOUR_EACH(F4, a.v[i] / b.v[i]); }
static inline F4 f4_sqrt(F4 a) { FOUR_EACH(F4, sqrtf(a.v[i])); }
static inline F4 f4_min(F4 a, F4 b) { FOUR_EACH(F4, a.v[i] < b.v[i] ? a.v[i] : b.v[i]); }
static inline F4 f4_max(F4 a, F4 b) { FOUR_EACH(F4, a.v[i] > b.v[i] ? a.v[i] : b.v[i]); }
static inline F4 f4_of(I4 a) { FOUR_EACH(F4, (float)a.v[i]); }
static inline I4 f4_int(F4 a) { FOUR_EACH(I4, (int32_t)a.v[i]); }
static inline F4 f4_bits(I4 a) { F4 r; memcpy(&r, &a, sizeof r); return r; }
static inline I4 i4(int32_t v) { FOUR_EACH(I4, v); }
static inline I4 i4_load(const void *p) { I4 r; memcpy(&r, p, sizeof r); return r; }
static inline void i4_store(void *p, I4 a) { memcpy(p, &a, sizeof a); }
static inline I4 i4_add(I4 a, I4 b) { FOUR_EACH(I4, (int32_t)((uint32_t)a.v[i] + (uint32_t)b.v[i])); }
static inline I4 i4_sub(I4 a, I4 b) { FOUR_EACH(I4, (int32_t)((uint32_t)a.v[i] - (uint32_t)b.v[i])); }
static inline I4 i4_and(I4 a, I4 b) { FOUR_EACH(I4, a.v[i] & b.v[i]); }
static inline I4 i4_or(I4 a, I4 b) { FOUR_EACH(I4, a.v[i] | b.v[i]); }
static inline I4 i4_shl(I4 a, int n) { FOUR_EACH(I4, (int32_t)((uint32_t)a.v[i] << n)); }
static inline I4 i4_shr(I4 a, int n) { FOUR_EACH(I4, (int32_t)((uint32_t)a.v[i] >> n)); }
static inline I4 i4_pairs(I4 a, I4 b) {
    FOUR_EACH(I4, (int16_t)(a.v[i] & 0xFFFF) * (int16_t)(b.v[i] & 0xFFFF) + (int16_t)((uint32_t)a.v[i] >> 16) * (int16_t)((uint32_t)b.v[i] >> 16));
}
static inline I4 i4_same(I4 a, I4 b) { FOUR_EACH(I4, -(a.v[i] == b.v[i])); }
static inline I4 i4_less(I4 a, I4 b) { FOUR_EACH(I4, -(a.v[i] < b.v[i])); }
static inline I4 i4_pick(I4 m, I4 a, I4 b) { FOUR_EACH(I4, m.v[i] ? a.v[i] : b.v[i]); }
static inline int i4_which(I4 m) { return (m.v[0] & 1) | (m.v[1] & 2) | (m.v[2] & 4) | (m.v[3] & 8); }
static inline void i4_store_bytes(uint8_t *p, I4 a) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)a.v[i]; }
static inline I4 i4_look(const uint32_t *t, I4 at) { FOUR_EACH(I4, (int32_t)t[(uint32_t)at.v[i]]); }
static inline void f4_look2(const float *t, I4 at, F4 *a, F4 *b) {
    for (int i = 0; i < 4; i++) { a->v[i] = t[(size_t)(uint32_t)at.v[i] * 2]; b->v[i] = t[(size_t)(uint32_t)at.v[i] * 2 + 1]; }
}
static inline void f4_store2(float *p, F4 a, F4 b) { for (int i = 0; i < 4; i++) { p[i * 2] = a.v[i]; p[i * 2 + 1] = b.v[i]; } }
#undef FOUR_EACH

#endif

/* e to the a, for a of 0 and below: right to about 1 in 5,000 */
static inline F4 f4_exp(F4 a) {
    F4 x = f4_mul(f4_max(a, f4(-80.0f)), f4(1.4426950f));       /* 2 to the x: the whole of it by the bits, the rest by a series */
    I4 n = f4_int(x);
    F4 f = f4_sub(x, f4_of(n)), s = f4_add(f4_mul(f, f4(0.0013334f)), f4(0.0096181f));
    s = f4_add(f4_mul(f, s), f4(0.0555041f));
    s = f4_add(f4_mul(f, s), f4(0.2402265f));
    s = f4_add(f4_mul(f, s), f4(0.6931472f));
    s = f4_add(f4_mul(f, s), f4(1.0f));
    return f4_mul(s, f4_bits(i4_shl(i4_add(n, i4(127)), 23)));
}

#endif
