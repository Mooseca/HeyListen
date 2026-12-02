// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: Havok Cloth's collide step, second mode (hl/math/Collide1.h). Each line is one guest operation in
// the guest's order, operands in the guest's order; lanes the guest computes but never uses are left out.
#include "hl/math/Collide1.h"

#include <cmath>
#include <cstring>
#include <vector>

#include "hl/math/Exact.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

const M4 kL1 = lanes(1), kL2 = lanes(3), kL3 = lanes(7), kL4 = lanes(15);
constexpr uint32_t kIOC = 1u, kIXC = 0x10u;

struct Undo {
    uint32_t index;
    F4 old;
};
thread_local std::vector<Undo> undo_log;
thread_local std::vector<uint32_t> changed_idx;

inline uint32_t u16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }
inline float f32at(const uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
inline F4 ldp(const uint8_t* P, uint32_t i) { return _mm_loadu_ps(reinterpret_cast<const float*>(P + 16 * (size_t)i)); }

struct Run {
    Block b;
    const Collide1Args& a;
    F4 A, B, d;   // d = B - A: the guest recomputes it for each sample, from the same two values
    bool bad = false;   // a value the guest's flags or compares would treat differently: decline
    bool degenerate = false;
    uint32_t flags = 0;
    int32_t pushed = 0;
    Run(const Collide1Args& args) : b(args.fz, true), a(args) {}
};

// the guest's t: ((d . (x - A)) * one over the squared length) clamped to [0, 1] by two compare-and-selects
// (FCMP then FCSEL); a NaN or (under FZ) a subnormal is given up
inline float clamp_t(Run& r, F4 X) {
    Block& b = r.b;
    const F4 m = b.mul(r.d, b.sub(X, r.A, kL4), kL4);
    const F4 s01 = b.add(m, bcast<1>(m), kL1);
    const F4 dot = b.add(s01, bcast<2>(m), kL1);
    const F4 tv = b.mul(dot, splat(r.a.inv_l2), kL1);
    float t = lane0(tv);
    const uint32_t tb = bits(t);
    if (t != t || (r.a.fz && (tb & 0x7f800000u) == 0 && (tb & 0x007fffffu))) {
        r.bad = true;
        return 0.0f;
    }
    if (t > 1.0f) t = 1.0f;
    else if (t < 0.0f) t = 0.0f;
    return t;
}

// What both families do for a sample point X of particle p: its closest point C on the capsule's segment, g = X - C, the
// squared length l2 = (g0² + g1²) + g2²; inv = one over its root (0 when l2 is not above the largest subnormal) and the
// depth pen = ((l2 inv) - radius) - th. Returns true when pen < 0 (a push); g, inv, pen as the guest leaves them.
inline bool sample(Run& r, F4 X, F4 th, F4& g, float& inv, F4& pen) {
    Block& b = r.b;
    const float t = clamp_t(r, X);
    if (r.bad) return false;
    const F4 C = b.add(r.A, b.mul(r.d, splat(t), kL4), kL4);
    g = b.sub(X, C, kL4);
    const F4 g2 = b.mul(g, g, kL3);
    const F4 l2 = b.add(b.add(bcast<0>(g2), bcast<1>(g2), kL1), bcast<2>(g2), kL1);
    const M4 above = _mm_and_si128(b.above_subnormal(l2, kL1), kL1);
    F4 iv;
    if (!_mm_testz_si128(above, above)) {
        const F4 l2b = bcast<0>(l2);
        const F4 r0 = b.rsqrte_b(l2b, kL1);
        const F4 r1 = b.mul(r0, b.rsqrts(l2b, b.mul(r0, r0, kL1), kL1), kL1);
        iv = b.mul(r1, b.rsqrts(l2b, b.mul(r1, r1, kL1), kL1), kL1);
    } else {
        iv = _mm_setzero_ps();
    }
    const F4 dist = b.mul(l2, iv, kL1);
    pen = b.sub(b.sub(dist, splat(r.a.radius), kL1), th, kL1);
    inv = lane0(iv);
    return lane0(pen) < 0.0f;   // (a NaN is no push: FCMP then B.PL)
}

inline void store_particle(Run& r, uint32_t i, F4 p) {
    undo_log.push_back({i, ldp(r.a.P, i)});
    _mm_storeu_ps(reinterpret_cast<float*>(r.a.P + 16 * (size_t)i), p);
}

// the edge family for one candidate particle
void edge_particle(Run& r, uint32_t i) {
    const Collide1Args& a = r.a;
    Block& b = r.b;
    const uint32_t t0 = u16(a.t310 + 2 * (size_t)i);
    if (t0 == 0xffff) return;
    const uint8_t* rec = a.t2b0 + 6 * (size_t)t0;
    const uint32_t cnt = rec[4];
    if (!cnt) return;
    r.flags |= kIXC;
    const F4 th = b.mul(splat(a.margin_scale), splat(f32at(a.data + 16 * (size_t)i + 8)), kL1);
    F4 p = ldp(a.P, i);
    for (uint32_t j = 0; j < cnt; j++) {
        const uint32_t idx = (u16(rec + 2) + (j & 0xff)) & 0xffff;
        const uint8_t* e = a.t2a0 + 6 * (size_t)idx;
        const uint8_t* sp = a.t270 + 4 * (size_t)u16(e + 4);
        const uint32_t ns = sp[2];
        if (!ns) continue;
        const F4 u = b.sub(ldp(a.P, u16(e)), p, kL4);
        const F4 w = b.sub(ldp(a.P, u16(e + 2)), p, kL4);
        // the cross product u x w with its lanes rotated (cz, cx, cy), and the squares the guest keeps
        const F4 r16 = _mm_shuffle_ps(u, u, _MM_SHUFFLE(1, 0, 2, 1)), r17 = _mm_shuffle_ps(w, w, _MM_SHUFFLE(1, 0, 2, 1));
        const F4 cr = b.sub(b.mul(u, r17, kL3), b.mul(w, r16, kL3), kL3);
        const F4 sqA = b.mul(cr, cr, kL2);
        const F4 crx = _mm_shuffle_ps(cr, cr, _MM_SHUFFLE(0, 3, 2, 1));
        const F4 sqB = b.mul(crx, crx, kL2);
        const F4 nvec = _mm_setr_ps(lane<1>(cr), lane<2>(cr), lane0(cr), 0.0f);   // (cx, cy, cz, 0)
        bool have_inv = false;
        F4 inv_n = _mm_setzero_ps();
        const uint32_t start = u16(sp);
        for (uint32_t s = 0; s < ns; s++) {
            const uint8_t* wt = a.t260 + 8 * (size_t)((start + (s & 0xff)) & 0xffff);
            const F4 a0 = splat(f32at(wt)), a1 = splat(f32at(wt + 4));
            const F4 X = b.add(b.add(p, b.mul(u, a0, kL4), kL4), b.mul(w, a1, kL4), kL4);
            F4 g, pen;
            float inv;
            const bool push = sample(r, X, th, g, inv, pen);
            if (r.bad) return;
            if (!push) continue;
            if (!have_inv) {   // (the unit normal's scale: the same at every push of this edge)
                const F4 cxy2 = b.add(sqB, bcast<1>(sqB), kL1);
                const F4 nn2 = b.add(sqA, cxy2, kL1);
                const M4 above = _mm_and_si128(b.above_subnormal(nn2, kL1), kL1);
                if (_mm_testz_si128(above, above)) {
                    r.degenerate = true;
                    return;
                }
                const F4 nb = bcast<0>(nn2);
                const F4 r0 = b.rsqrte_b(nb, kL1);
                const F4 r1 = b.mul(r0, b.rsqrts(nb, b.mul(r0, r0, kL1), kL1), kL1);
                inv_n = b.mul(r1, b.rsqrts(nb, b.mul(r1, r1, kL1), kL1), kL1);
                have_inv = true;
            }
            const F4 gn = b.mul(g, splat(inv), kL4);
            const F4 nrm = b.mul(nvec, bcast<0>(inv_n), kL4);
            const F4 dv = b.mul(gn, nrm, kL4);
            const F4 s01 = b.add(dv, bcast<1>(dv), kL1);
            const F4 dot = b.add(s01, bcast<2>(dv), kL1);
            const F4 lane1 = b.add(s01, bcast<3>(dv), kL1);   // (the guest's second lane, compared as well)
            const float dv0 = lane0(dot), dv1 = lane0(lane1);
            if (dv0 != dv0) {
                r.bad = true;
                return;
            }
            if (dv1 != dv1) r.flags |= kIOC;   // (FCMGT of a NaN lane raises the invalid operation)
            const F4 neg = _mm_blend_ps(_mm_xor_ps(nrm, _mm_set1_ps(-0.0f)), nrm, 8);
            const F4 sel = (0.0f > dv0) ? neg : nrm;
            p = b.sub(p, b.mul(splat(lane0(pen)), sel, kL4), kL4);
            store_particle(r, i, p);
            r.pushed++;
        }
    }
}

// the segment family for one candidate particle
void segment_particle(Run& r, uint32_t i) {
    const Collide1Args& a = r.a;
    Block& b = r.b;
    const uint32_t t0 = u16(a.t300 + 2 * (size_t)i);
    if (t0 == 0xffff) return;
    const uint8_t* rec = a.t290 + 6 * (size_t)t0;
    const uint32_t cnt = rec[4];
    if (!cnt) return;
    r.flags |= kIXC;
    F4 p = ldp(a.P, i);
    const F4 th = b.mul(splat(a.margin_scale), splat(f32at(a.data + 16 * (size_t)i + 8)), kL1);
    for (uint32_t j = 0; j < cnt; j++) {
        const uint32_t idx = (u16(rec + 2) + (j & 0xff)) & 0xffff;
        const uint8_t* e = a.t280 + 4 * (size_t)idx;
        const uint8_t* sp = a.t250 + 4 * (size_t)u16(e + 2);
        const uint32_t ns = sp[2];
        if (!ns) continue;
        const F4 u = b.sub(ldp(a.P, u16(e)), p, kL4);
        const uint32_t start = u16(sp);
        for (uint32_t s = 0; s < ns; s++) {
            const F4 a0 = splat(f32at(a.t240 + 4 * (size_t)((start + (s & 0xff)) & 0xffff)));
            const F4 X = b.add(p, b.mul(u, a0, kL4), kL4);
            F4 g, pen;
            float inv;
            const bool push = sample(r, X, th, g, inv, pen);
            if (r.bad) return;
            if (!push) continue;
            p = b.sub(p, b.mul(b.mul(g, splat(inv), kL4), splat(lane0(pen)), kL4), kL4);
            store_particle(r, i, p);
            r.pushed++;
        }
    }
}

}   // namespace

int collide1_apply(Collide1Args& a) {
    undo_log.clear();
    changed_idx.clear();
    Run r(a);
    r.A = _mm_loadu_ps(a.A);
    r.B = _mm_loadu_ps(a.B);
    r.d = r.b.sub(r.B, r.A, kL4);
    for (int32_t k = 0; k < a.count && !r.bad && !r.degenerate && r.b.ok(); k++) edge_particle(r, a.list[k]);
    if (a.segments)
        for (int32_t k = 0; k < a.count && !r.bad && !r.degenerate && r.b.ok(); k++) segment_particle(r, a.list[k]);
    if (r.bad || r.degenerate || !r.b.ok()) {
        for (size_t k = undo_log.size(); k-- > 0;)
            _mm_storeu_ps(reinterpret_cast<float*>(a.P + 16 * (size_t)undo_log[k].index), undo_log[k].old);
        return r.degenerate && !r.bad && r.b.ok() ? kCollide1Degenerate : kCollide1Value;
    }
    for (const Undo& u : undo_log) {
        bool seen = false;
        for (uint32_t c : changed_idx) seen |= c == u.index;
        if (!seen) changed_idx.push_back(u.index);
    }
    a.flags = r.flags;
    a.pushed = r.pushed;
    a.particles = (int32_t)changed_idx.size();
    return kCollide1Ok;
}

const uint32_t* collide1_changed(int32_t* n) {
    *n = (int32_t)changed_idx.size();
    return changed_idx.data();
}

}   // namespace hl::math
