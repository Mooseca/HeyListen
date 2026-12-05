// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the frame builder of hl/math/Basis.h. Every operation is the guest's, in the guest's order, each tested
// by the scalar Guard (hl/math/Exact.h); the whole array is computed before the first store, so a call that gives up writes nothing.
#include "hl/math/Basis.h"

#include <cstring>
#include <vector>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

struct Row {
    uint8_t kind;   // 0: untouched, 1: the copies only, 2: everything
    float m[3][3];  // rows 0 to 2 (the fourth lane of each is zero)
};

inline float ld(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
inline uint32_t ldw(const uint8_t* p) {
    uint32_t w;
    std::memcpy(&w, p, 4);
    return w;
}
inline void stw(uint8_t* p, uint32_t w) { std::memcpy(p, &w, 4); }

inline bool overlap(uintptr_t a0, uintptr_t a1, uintptr_t b0, uintptr_t b1) { return a0 < b1 && b0 < a1; }

thread_local std::vector<Row> plan;

// FMLS: w - b c with one rounding, as Guard::fma does it (Guard's fma(w, a, b) = w + a b, here a = -b), except that an exact
// cancellation of two non-zero values is accepted too (the sum is +0 under round to nearest, on Arm and x86 alike)
inline float fmls(Guard& g, float w, float b, float c) {
    const double p = -((double)b * (double)c);
    if (p != 0.0 && w != 0.0f && p + (double)w == 0.0 && ordinary(w) && ordinary(b) && ordinary(c)) return 0.0f;
    return g.fma(w, f32(bits(b) ^ 0x80000000u), c);
}

void quat_rows(Guard& g, const uint8_t* r, Row& o) {
    const float x = g.in(ld(r + 0x20)), y = g.in(ld(r + 0x24)), z = g.in(ld(r + 0x28)), w = g.in(ld(r + 0x2c));
    // (y x, z y, x z) doubled, (y y, x x, x x) and (z z, z z, y y) doubled, summed: the squares' rows
    const float yx = g.mul(y, x), zy = g.mul(z, y), xz = g.mul(x, z);
    const float yy = g.mul(y, y), xx = g.mul(x, x), zz = g.mul(z, z);
    const float p0 = g.add(yx, yx), p1 = g.add(zy, zy), p2 = g.add(xz, xz);
    const float s0 = g.add(zz, zz), s1 = g.add(zz, zz), s2 = g.add(yy, yy);
    const float q0 = g.add(yy, yy), q1 = g.add(xx, xx), q2 = g.add(xx, xx);
    const float d0 = g.sub(1.0f, g.add(s0, q0)), d1 = g.sub(1.0f, g.add(s1, q1)), d2 = g.sub(1.0f, g.add(s2, q2));
    // (z w, x w, y w) doubled
    const float zw = g.mul(z, w), xw = g.mul(x, w), yw = g.mul(y, w);
    const float w0 = g.add(zw, zw), w1 = g.add(xw, xw), w2 = g.add(yw, yw);
    const float A0 = g.add(p0, w0), A1 = g.add(p1, w1), A2 = g.add(p2, w2);
    const float B0 = g.sub(p0, w0), B1 = g.sub(p1, w1), B2 = g.sub(p2, w2);
    o.m[0][0] = d0, o.m[0][1] = A0, o.m[0][2] = B2;
    o.m[1][0] = B0, o.m[1][1] = d1, o.m[1][2] = A1;
    o.m[2][0] = A2, o.m[2][1] = B1, o.m[2][2] = d2;
    o.kind = 2;
}

// the sum of the four squares as the guest adds them: (s2 + s0) + (s3 + s1)
inline float sumsq(Guard& g, const float v[4]) {
    const float s0 = g.mul(v[0], v[0]), s1 = g.mul(v[1], v[1]), s2 = g.mul(v[2], v[2]), s3 = g.mul(v[3], v[3]);
    return g.add(g.add(s2, s0), g.add(s3, s1));
}

void frame_rows(Guard& g, const uint8_t* r, Row& o) {
    float a[4], b[4];
    for (int k = 0; k < 4; k++) {
        a[k] = ld(r + 0x30 + 4 * k);
        b[k] = ld(r + 0x20 + 4 * k);
        g.in(a[k]);
        g.in(b[k]);
    }
    const float na = sumsq(g, a);
    if (is_zero(na)) {
        o.kind = 1;
        return;
    }
    // c = b x a lane by lane: (b1 a2, b2 a0, b0 a1, b3 a3) less the fused (a1 b2, a2 b0, a0 b1, a3 b3)
    float c[4];
    c[0] = fmls(g, g.mul(b[1], a[2]), a[1], b[2]);
    c[1] = fmls(g, g.mul(b[2], a[0]), a[2], b[0]);
    c[2] = fmls(g, g.mul(b[0], a[1]), a[0], b[1]);
    c[3] = fmls(g, g.mul(b[3], a[3]), a[3], b[3]);
    const float nc = sumsq(g, c);
    if (is_zero(nc)) {
        o.kind = 1;
        return;
    }
    const float ra = g.div(1.0f, g.sqrt(na));
    const float rc = g.div(1.0f, g.sqrt(nc));
    float u[4], w[4];
    for (int k = 0; k < 4; k++) {
        u[k] = g.mul(a[k], ra);
        w[k] = g.mul(c[k], rc);
    }
    // t = (u1 w2, u2 w0, u0 w1, u3 w3) less the fused (w1 u2, w2 u0, w0 u1, w3 u3); the fourth lane is not stored but is computed
    const float t0 = fmls(g, g.mul(u[1], w[2]), w[1], u[2]);
    const float t1 = fmls(g, g.mul(u[2], w[0]), w[2], u[0]);
    const float t2 = fmls(g, g.mul(u[0], w[1]), w[0], u[1]);
    (void)fmls(g, g.mul(u[3], w[3]), w[3], u[3]);
    o.m[0][0] = t0, o.m[0][1] = u[0], o.m[0][2] = w[0];
    o.m[1][0] = t1, o.m[1][1] = u[1], o.m[1][2] = w[1];
    o.m[2][0] = t2, o.m[2][1] = u[2], o.m[2][2] = w[2];
    o.kind = 2;
}

}   // namespace

int basis_apply(const BasisArgs& a) {
    const uint32_t n = a.count;
    if (n == 0) return 1;
    const uintptr_t i0 = (uintptr_t)a.in, i1 = i0 + 0x50 * (uintptr_t)n, o0 = (uintptr_t)a.out, o1 = o0 + 0x60 * (uintptr_t)n;
    if (overlap(i0, i1, o0, o1)) return 1;
    if (plan.size() < n) plan.resize(n);
    Guard g;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* r = a.in + 0x50 * (size_t)i;
        Row& o = plan[i];
        o.kind = 0;
        const float f44 = g.in(ld(r + 0x44));
        if (fabs_bits(f44) < f32(0x3727c5acu)) continue;   // FCMP < : the record is skipped
        o.kind = 1;
        if (a.quat) quat_rows(g, r, o);
        else frame_rows(g, r, o);
        if (!g.ok) return 2;
    }
    if (!g.ok) return 2;
    constexpr uint32_t M = 0x0f800000u;
    for (uint32_t i = 0; i < n; i++) {
        const Row& o = plan[i];
        if (!o.kind) continue;
        const uint8_t* r = a.in + 0x50 * (size_t)i;
        uint8_t* d = a.out + 0x60 * (size_t)i;
        stw(d, (((ldw(d) & ~M) | ((ldw(r + 0x40) >> 23) << 23 & M)) ^ M));
        std::memcpy(d + 0x18, r + 8, 8);
        std::memcpy(d + 0x10, r, 8);
        std::memcpy(d + 0x50, r + 0x10, 16);
        if (o.kind == 1) continue;
        for (int k = 0; k < 3; k++) {
            float row[4] = {o.m[k][0], o.m[k][1], o.m[k][2], 0.0f};
            std::memcpy(d + 0x20 + 0x10 * k, row, 16);
        }
        if (!a.quat) stw(d + 0x5c, 0);
    }
    return 0;
}

}   // namespace hl::math
