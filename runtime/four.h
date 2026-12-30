/*
 * Four points at a time.
 *
 * A stage the port draws itself (Zio's fog, the Hydrofoil's sea: depth.c) is the same sum at every point of its
 * picture, some 400,000 of them a frame: more than a small machine's cores can do in a frame's time when the points
 * are taken one by one. Here are the steps of such a sum for four points at once, by the processor's own
 * instructions: SSE2, which every 64-bit PC has, or NEON, which every 64-bit ARM has. Any other processor takes the
 * four in turn: the same picture, only slower.
 *
 * And four pixels at a time (P4, at the end): the few things that are done to colours everywhere, on all four channels
 * of all four at once; with W8, eight small numbers (0 to 65535), for how much of it each pixel gets.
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
static inline F4 f4_abs(F4 a) { return _mm_and_ps(a, _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); }
static inline I4 i4_bits(F4 a) { return _mm_castps_si128(a); }                /* its bits as whole numbers */
static inline I4 f4_less(F4 a, F4 b) { return _mm_castps_si128(_mm_cmplt_ps(a, b)); }
static inline F4 f4_twice(const float *p) { __m128 v = _mm_castsi128_ps(_mm_loadl_epi64((const __m128i *)(const void *)p)); return _mm_unpacklo_ps(v, v); }   /* p[0], p[0], p[1], p[1] */
/* four rows of four turned into four columns */
static inline void f4_turn(F4 *a, F4 *b, F4 *c, F4 *d) { _MM_TRANSPOSE4_PS(*a, *b, *c, *d); }
/* the four 16-bit numbers in v (the lowest first), and the four bytes at p */
static inline I4 i4_words(uint64_t v) { return _mm_unpacklo_epi16(_mm_cvtsi64_si128((long long)v), _mm_setzero_si128()); }
static inline I4 i4_bytes(const uint8_t *p) {
    int v;
    memcpy(&v, p, 4);
    return _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(v), _mm_setzero_si128()), _mm_setzero_si128());
}

typedef __m128i P4;                      /* four 0xAARRGGBB pixels */
static inline P4 p4(uint32_t c) { return _mm_set1_epi32((int)c); }
static inline P4 p4_of(I4 a) { return a; }                                    /* four whole numbers as four pixels */
static inline P4 p4_load(const uint32_t *p) { return _mm_loadu_si128((const __m128i *)(const void *)p); }
static inline void p4_store(uint32_t *p, P4 a) { _mm_storeu_si128((__m128i *)(void *)p, a); }
static inline P4 p4_or(P4 a, P4 b) { return _mm_or_si128(a, b); }
static inline P4 p4_add(P4 a, P4 b) { return _mm_adds_epu8(a, b); }           /* each channel at most 255 */
static inline P4 p4_keep(P4 a, I4 m) { return _mm_and_si128(a, m); }          /* those where m is all ones, else 0 */
static inline P4 p4_mix(P4 a, P4 b, I4 k) {
    __m128i z = _mm_setzero_si128(), w = _mm_or_si128(k, _mm_slli_epi32(k, 16)), n = _mm_sub_epi16(_mm_set1_epi16(256), w);
    __m128i lo = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(a, z), _mm_unpacklo_epi32(n, n)), _mm_mullo_epi16(_mm_unpacklo_epi8(b, z), _mm_unpacklo_epi32(w, w)));
    __m128i hi = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(a, z), _mm_unpackhi_epi32(n, n)), _mm_mullo_epi16(_mm_unpackhi_epi8(b, z), _mm_unpackhi_epi32(w, w)));
    return _mm_packus_epi16(_mm_srli_epi16(lo, 8), _mm_srli_epi16(hi, 8));
}
static inline P4 p4_toward2(P4 a, P4 b, __m128i w) {                            /* w: each k twice, times 16 */
    __m128i z = _mm_setzero_si128();
    __m128i al = _mm_unpacklo_epi8(a, z), ah = _mm_unpackhi_epi8(a, z);
    __m128i dl = _mm_slli_epi16(_mm_sub_epi16(_mm_unpacklo_epi8(b, z), al), 4), dh = _mm_slli_epi16(_mm_sub_epi16(_mm_unpackhi_epi8(b, z), ah), 4);
    return _mm_packus_epi16(_mm_add_epi16(al, _mm_mulhi_epi16(dl, _mm_unpacklo_epi32(w, w))), _mm_add_epi16(ah, _mm_mulhi_epi16(dh, _mm_unpackhi_epi32(w, w))));
}
static inline P4 p4_toward(P4 a, P4 b, I4 k) { return p4_toward2(a, b, _mm_slli_epi16(_mm_or_si128(k, _mm_slli_epi32(k, 16)), 4)); }

typedef __m128i W8;                      /* eight numbers of 16 bits */
static inline W8 w8(int v) { return _mm_set1_epi16((short)v); }
static inline W8 w8_bytes(const uint8_t *p) { return _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)(const void *)p), _mm_setzero_si128()); }
static inline W8 w8_add(W8 a, W8 b) { return _mm_add_epi16(a, b); }
static inline W8 w8_less(W8 a, W8 b) { return _mm_subs_epu16(a, b); }         /* a - b, never under 0 */
static inline W8 w8_most(W8 a, int b) { return _mm_min_epi16(a, w8(b)); }     /* the smaller one (both under 32768) */
static inline W8 w8_mul(W8 a, W8 b) { return _mm_mullo_epi16(a, b); }         /* (the product's lower 16 bits) */
static inline W8 w8_keep(W8 a, I4 lo, I4 hi) { return _mm_and_si128(a, _mm_packs_epi32(lo, hi)); }   /* those where lo, then hi, is all ones, else 0 */
#define w8_shl(a, n) _mm_slli_epi16(a, n)
#define w8_shr(a, n) _mm_srli_epi16(a, n)
static inline W8 w8_part(W8 a) { return _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(a, w8(1)), _mm_srli_epi16(a, 8)), 8); }   /* a / 255 (a up to 255 * 255) */
/* p4_toward by the first four of k, by the last four */
static inline P4 p4_toward_lo(P4 a, P4 b, W8 k) { k = _mm_slli_epi16(k, 4); return p4_toward2(a, b, _mm_unpacklo_epi16(k, k)); }
static inline P4 p4_toward_hi(P4 a, P4 b, W8 k) { k = _mm_slli_epi16(k, 4); return p4_toward2(a, b, _mm_unpackhi_epi16(k, k)); }
static inline P4 p4_over2(P4 a, P4 b, __m128i w) {                              /* w: each k twice */
    __m128i z = _mm_setzero_si128(), up = _mm_subs_epu8(b, a), apart = _mm_or_si128(up, _mm_subs_epu8(a, b)), down = _mm_cmpeq_epi8(up, z);
    __m128i lo = _mm_mullo_epi16(_mm_unpacklo_epi8(apart, z), _mm_unpacklo_epi32(w, w)), hi = _mm_mullo_epi16(_mm_unpackhi_epi8(apart, z), _mm_unpackhi_epi32(w, w));
    __m128i by = _mm_packus_epi16(w8_part(lo), w8_part(hi));
    return _mm_sub_epi8(_mm_add_epi8(a, _mm_andnot_si128(down, by)), _mm_and_si128(down, by));
}
static inline P4 p4_over_lo(P4 a, P4 b, W8 k) { return p4_over2(a, b, _mm_unpacklo_epi16(k, k)); }
static inline P4 p4_over_hi(P4 a, P4 b, W8 k) { return p4_over2(a, b, _mm_unpackhi_epi16(k, k)); }
static inline W8 p4_tops(P4 a, P4 b) { return _mm_packs_epi32(_mm_srli_epi32(a, 24), _mm_srli_epi32(b, 24)); }   /* their highest bytes */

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
static inline F4 f4_abs(F4 a) { return vabsq_f32(a); }
static inline I4 i4_bits(F4 a) { return vreinterpretq_s32_f32(a); }
static inline I4 f4_less(F4 a, F4 b) { return vreinterpretq_s32_u32(vcltq_f32(a, b)); }
static inline F4 f4_twice(const float *p) { float32x4_t v = vcombine_f32(vld1_f32(p), vdup_n_f32(0.0f)); return vzip1q_f32(v, v); }
static inline void f4_turn(F4 *a, F4 *b, F4 *c, F4 *d) {
    float32x4x2_t p = vtrnq_f32(*a, *b), q = vtrnq_f32(*c, *d);
    *a = vcombine_f32(vget_low_f32(p.val[0]), vget_low_f32(q.val[0]));
    *b = vcombine_f32(vget_low_f32(p.val[1]), vget_low_f32(q.val[1]));
    *c = vcombine_f32(vget_high_f32(p.val[0]), vget_high_f32(q.val[0]));
    *d = vcombine_f32(vget_high_f32(p.val[1]), vget_high_f32(q.val[1]));
}
static inline I4 i4_words(uint64_t v) { return vreinterpretq_s32_u32(vmovl_u16(vcreate_u16(v))); }
static inline I4 i4_bytes(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(v))))));
}

typedef uint8x16_t P4;
static inline P4 p4(uint32_t c) { return vreinterpretq_u8_u32(vdupq_n_u32(c)); }
static inline P4 p4_of(I4 a) { return vreinterpretq_u8_s32(a); }
static inline P4 p4_load(const uint32_t *p) { return vld1q_u8((const uint8_t *)p); }
static inline void p4_store(uint32_t *p, P4 a) { vst1q_u8((uint8_t *)p, a); }
static inline P4 p4_or(P4 a, P4 b) { return vorrq_u8(a, b); }
static inline P4 p4_add(P4 a, P4 b) { return vqaddq_u8(a, b); }
static inline P4 p4_keep(P4 a, I4 m) { return vandq_u8(a, vreinterpretq_u8_s32(m)); }
static inline P4 p4_mix(P4 a, P4 b, I4 k) {
    uint32x4_t m = vreinterpretq_u32_s32(vorrq_s32(k, vshlq_n_s32(k, 16)));
    uint16x8_t w0 = vreinterpretq_u16_u32(vzip1q_u32(m, m)), w1 = vreinterpretq_u16_u32(vzip2q_u32(m, m)), one = vdupq_n_u16(256);
    uint16x8_t lo = vmlaq_u16(vmulq_u16(vmovl_u8(vget_low_u8(a)), vsubq_u16(one, w0)), vmovl_u8(vget_low_u8(b)), w0);
    uint16x8_t hi = vmlaq_u16(vmulq_u16(vmovl_high_u8(a), vsubq_u16(one, w1)), vmovl_high_u8(b), w1);
    return vcombine_u8(vshrn_n_u16(lo, 8), vshrn_n_u16(hi, 8));
}
static inline P4 p4_toward2(P4 a, P4 b, int32x4_t m) {                          /* m: each k twice */
    int16x8_t w0 = vshlq_n_s16(vreinterpretq_s16_s32(vzip1q_s32(m, m)), 3), w1 = vshlq_n_s16(vreinterpretq_s16_s32(vzip2q_s32(m, m)), 3);
    int16x8_t al = vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(a))), ah = vreinterpretq_s16_u16(vmovl_high_u8(a));
    int16x8_t dl = vshlq_n_s16(vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(b))), al), 4), dh = vshlq_n_s16(vsubq_s16(vreinterpretq_s16_u16(vmovl_high_u8(b)), ah), 4);
    return vcombine_u8(vqmovun_s16(vaddq_s16(al, vqdmulhq_s16(dl, w0))), vqmovun_s16(vaddq_s16(ah, vqdmulhq_s16(dh, w1))));   /* (twice the product, its upper half) */
}
static inline P4 p4_toward(P4 a, P4 b, I4 k) { return p4_toward2(a, b, vorrq_s32(k, vshlq_n_s32(k, 16))); }

typedef uint16x8_t W8;
static inline W8 w8(int v) { return vdupq_n_u16((uint16_t)v); }
static inline W8 w8_bytes(const uint8_t *p) { return vmovl_u8(vld1_u8(p)); }
static inline W8 w8_add(W8 a, W8 b) { return vaddq_u16(a, b); }
static inline W8 w8_less(W8 a, W8 b) { return vqsubq_u16(a, b); }
static inline W8 w8_most(W8 a, int b) { return vminq_u16(a, w8(b)); }
static inline W8 w8_mul(W8 a, W8 b) { return vmulq_u16(a, b); }
static inline W8 w8_keep(W8 a, I4 lo, I4 hi) { return vandq_u16(a, vcombine_u16(vmovn_u32(vreinterpretq_u32_s32(lo)), vmovn_u32(vreinterpretq_u32_s32(hi)))); }
#define w8_shl(a, n) vshlq_n_u16(a, n)
#define w8_shr(a, n) vshrq_n_u16(a, n)
static inline P4 p4_toward_lo(P4 a, P4 b, W8 k) { return p4_toward2(a, b, vreinterpretq_s32_u16(vzip1q_u16(k, k))); }
static inline P4 p4_toward_hi(P4 a, P4 b, W8 k) { return p4_toward2(a, b, vreinterpretq_s32_u16(vzip2q_u16(k, k))); }
static inline W8 w8_part(W8 a) { return vshrq_n_u16(vaddq_u16(vaddq_u16(a, w8(1)), vshrq_n_u16(a, 8)), 8); }
static inline P4 p4_over2(P4 a, P4 b, uint32x4_t m) {
    uint8x16_t apart = vabdq_u8(a, b), down = vcgeq_u8(a, b);
    uint16x8_t lo = vmulq_u16(vmovl_u8(vget_low_u8(apart)), vreinterpretq_u16_u32(vzip1q_u32(m, m))), hi = vmulq_u16(vmovl_high_u8(apart), vreinterpretq_u16_u32(vzip2q_u32(m, m)));
    uint8x16_t by = vcombine_u8(vmovn_u16(w8_part(lo)), vmovn_u16(w8_part(hi)));
    return vbslq_u8(down, vsubq_u8(a, by), vaddq_u8(a, by));
}
static inline P4 p4_over_lo(P4 a, P4 b, W8 k) { return p4_over2(a, b, vreinterpretq_u32_u16(vzip1q_u16(k, k))); }
static inline P4 p4_over_hi(P4 a, P4 b, W8 k) { return p4_over2(a, b, vreinterpretq_u32_u16(vzip2q_u16(k, k))); }
static inline W8 p4_tops(P4 a, P4 b) { return vcombine_u16(vmovn_u32(vshrq_n_u32(vreinterpretq_u32_u8(a), 24)), vmovn_u32(vshrq_n_u32(vreinterpretq_u32_u8(b), 24))); }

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
static inline F4 f4_abs(F4 a) { FOUR_EACH(F4, fabsf(a.v[i])); }
static inline I4 i4_bits(F4 a) { I4 r; memcpy(&r, &a, sizeof r); return r; }
static inline I4 f4_less(F4 a, F4 b) { FOUR_EACH(I4, -(a.v[i] < b.v[i])); }
static inline F4 f4_twice(const float *p) { FOUR_EACH(F4, p[i >> 1]); }
static inline void f4_turn(F4 *a, F4 *b, F4 *c, F4 *d) {
    F4 m[4] = {*a, *b, *c, *d}, *t[4] = {a, b, c, d};
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) t[i]->v[j] = m[j].v[i];
}
static inline I4 i4_words(uint64_t v) { FOUR_EACH(I4, (int32_t)(v >> (16 * i) & 0xFFFF)); }
static inline I4 i4_bytes(const uint8_t *p) { FOUR_EACH(I4, p[i]); }

typedef struct { uint32_t v[4]; } P4;
#define P4_EACH(sum) do { P4 r; for (int i = 0; i < 4; i++) { r.v[i] = 0; for (int s = 0; s < 32; s += 8) { int x = (int)(a.v[i] >> s & 255), y = (int)(b.v[i] >> s & 255); r.v[i] |= (uint32_t)(sum) << s; } } return r; } while (0)
static inline P4 p4(uint32_t c) { FOUR_EACH(P4, c); }
static inline P4 p4_of(I4 a) { FOUR_EACH(P4, (uint32_t)a.v[i]); }
static inline P4 p4_load(const uint32_t *p) { FOUR_EACH(P4, p[i]); }
static inline void p4_store(uint32_t *p, P4 a) { for (int i = 0; i < 4; i++) p[i] = a.v[i]; }
static inline P4 p4_or(P4 a, P4 b) { FOUR_EACH(P4, a.v[i] | b.v[i]); }
static inline P4 p4_add(P4 a, P4 b) { P4_EACH(x + y > 255 ? 255 : x + y); }
static inline P4 p4_keep(P4 a, I4 m) { FOUR_EACH(P4, a.v[i] & (uint32_t)m.v[i]); }
static inline P4 p4_mix(P4 a, P4 b, I4 k) { P4_EACH((x * (256 - k.v[i]) + y * k.v[i]) >> 8); }
static inline P4 p4_toward(P4 a, P4 b, I4 k) { P4_EACH(x + (((y - x) * k.v[i]) >> 8)); }
static inline P4 p4_over(P4 a, P4 b, I4 k) { P4_EACH(x + (y - x) * k.v[i] / 255); }
#undef P4_EACH

typedef struct { uint16_t v[8]; } W8;
#define EIGHT_EACH(sum) do { W8 r; for (int i = 0; i < 8; i++) r.v[i] = (uint16_t)(sum); return r; } while (0)
static inline W8 w8(int v) { EIGHT_EACH(v); }
static inline W8 w8_bytes(const uint8_t *p) { EIGHT_EACH(p[i]); }
static inline W8 w8_add(W8 a, W8 b) { EIGHT_EACH(a.v[i] + b.v[i]); }
static inline W8 w8_less(W8 a, W8 b) { EIGHT_EACH(a.v[i] > b.v[i] ? a.v[i] - b.v[i] : 0); }
static inline W8 w8_most(W8 a, int b) { EIGHT_EACH(a.v[i] < b ? a.v[i] : b); }
static inline W8 w8_mul(W8 a, W8 b) { EIGHT_EACH((uint32_t)a.v[i] * b.v[i]); }
static inline W8 w8_keep(W8 a, I4 lo, I4 hi) { EIGHT_EACH(a.v[i] & (i < 4 ? lo.v[i] : hi.v[i - 4])); }
static inline W8 w8_shl_(W8 a, int n) { EIGHT_EACH(a.v[i] << n); }
static inline W8 w8_shr_(W8 a, int n) { EIGHT_EACH(a.v[i] >> n); }
#define w8_shl(a, n) w8_shl_(a, n)
#define w8_shr(a, n) w8_shr_(a, n)
static inline P4 p4_toward_lo(P4 a, P4 b, W8 k) { I4 n; for (int i = 0; i < 4; i++) n.v[i] = k.v[i]; return p4_toward(a, b, n); }
static inline P4 p4_toward_hi(P4 a, P4 b, W8 k) { I4 n; for (int i = 0; i < 4; i++) n.v[i] = k.v[i + 4]; return p4_toward(a, b, n); }
static inline W8 w8_part(W8 a) { EIGHT_EACH(a.v[i] / 255); }
static inline P4 p4_over_lo(P4 a, P4 b, W8 k) { I4 n; for (int i = 0; i < 4; i++) n.v[i] = k.v[i]; return p4_over(a, b, n); }
static inline P4 p4_over_hi(P4 a, P4 b, W8 k) { I4 n; for (int i = 0; i < 4; i++) n.v[i] = k.v[i + 4]; return p4_over(a, b, n); }
static inline W8 p4_tops(P4 a, P4 b) { EIGHT_EACH(i < 4 ? a.v[i] >> 24 : b.v[i - 4] >> 24); }
#undef EIGHT_EACH
#undef FOUR_EACH

#endif

/* The ways colours are mixed here, each pixel by its own k:
 *   p4_mix(a, b, k)     each channel (a * (256 - k) + b * k) / 256, the rest dropped (k at most 256)
 *   p4_toward(a, b, k)  each channel a + (b - a) * k / 256, rounded down (k at most 255)
 *   p4_over_lo, _hi     each channel a + (b - a) * k / 255, rounded toward a (k at most 255; the first four of k, the last)
 * They differ by one step here and there, so what was once drawn with the one stays with it. */

/* Rows of pixels under something see-through, in an opaque picture: ui_blend's results, eight at a time.
 *   row_run    n pixels toward one colour, all by a (1 to 255, of 255)
 *   row_cover  ... each by cover[] * a / 255
 *   row_over   ... each toward its own colour, by its top byte */
static inline void row_one(uint32_t *d, uint32_t c, int a) {
    int r = (int)(*d >> 16 & 255), g = (int)(*d >> 8 & 255), b = (int)(*d & 255);
    if (a <= 0) return;
    r += ((int)(c >> 16 & 255) - r) * a / 255; g += ((int)(c >> 8 & 255) - g) * a / 255; b += ((int)(c & 255) - b) * a / 255;
    *d = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}
static inline void row_run(uint32_t *d, int n, uint32_t c, int a) {
    const P4 to = p4(0xFF000000u | c);
    const W8 k = w8(a);
    int i = 0;
    for (; i + 4 <= n; i += 4) p4_store(d + i, p4_over_lo(p4_load(d + i), to, k));
    for (; i < n; i++) row_one(d + i, c, a);
}
static inline void row_cover(uint32_t *d, const uint8_t *cover, int n, uint32_t c, int a) {
    const P4 to = p4(0xFF000000u | c);
    const W8 most = w8(a);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t some;
        memcpy(&some, cover + i, 8);
        if (!some) continue;
        W8 k = w8_part(w8_mul(w8_bytes(cover + i), most));
        p4_store(d + i, p4_over_lo(p4_load(d + i), to, k));
        p4_store(d + i + 4, p4_over_hi(p4_load(d + i + 4), to, k));
    }
    for (; i < n; i++) row_one(d + i, c, cover[i] * a / 255);
}
static inline void row_over(uint32_t *d, const uint32_t *c, int n) {
    const P4 full = p4(0xFF000000u);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        P4 a = p4_load(c + i), b = p4_load(c + i + 4);
        W8 k = p4_tops(a, b);
        p4_store(d + i, p4_over_lo(p4_load(d + i), p4_or(a, full), k));
        p4_store(d + i + 4, p4_over_hi(p4_load(d + i + 4), p4_or(b, full), k));
    }
    for (; i < n; i++) row_one(d + i, c[i], (int)(c[i] >> 24));
}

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
