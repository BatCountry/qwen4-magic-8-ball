#include "physics.h"
#include "scene.h"
#include <cmath>
#include <algorithm>

namespace {

constexpr float kMass = 1.0f;
constexpr float kInertia = 0.4f * kMass * m8b::kDieR * m8b::kDieR; // ~icosahedron

Vec3 vadd(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 vsub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 vmul(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float vdot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vcross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float vlen(const Vec3& a) { return sqrtf(vdot(a, a)); }
Vec3 vnorm(const Vec3& a) {
    float l = vlen(a);
    return l > 1e-8f ? vmul(a, 1.0f / l) : Vec3{0, 0, 0};
}


Quat qmul(const Quat& a, const Quat& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

Quat qnorm(const Quat& q) {
    float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (l < 1e-8f) return {0, 0, 0, 1};
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}

Quat qconj(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }

Quat qaxis(const Vec3& axis, float ang) {
    float h = ang * 0.5f, s = sinf(h);
    return {axis.x * s, axis.y * s, axis.z * s, cosf(h)};
}

Vec3 qrot(const Quat& q, const Vec3& v) {
    Vec3 u{q.x, q.y, q.z};
    Vec3 t = vmul(vcross(u, v), 2.0f);
    return vadd(vadd(v, vmul(t, q.w)), vcross(u, t));
}

// Shortest-arc rotation from a to b.
Quat qfromTo(const Vec3& a, const Vec3& b) {
    float d = vdot(a, b);
    if (d < -0.99999f) {
        Vec3 axis = fabsf(a.x) < 0.9f ? vcross(a, {1, 0, 0}) : vcross(a, {0, 1, 0});
        axis = vnorm(axis);
        return qaxis(axis, (float)M_PI);
    }
    Vec3 c = vcross(a, b);
    Quat q{c.x, c.y, c.z, 1.0f + d};
    return qnorm(q);
}

} // namespace

void DieBody::reset() {
    p = {0, -0.35f, 0};
    v = {0, 0, 0};
    wv = {0, 0, 0};
    q = {0, 0, 0, 1};
    wave = 0.0f;
    settledFace = -1;
}

void DieBody::shake() {
    auto r = [this]() {
        std::uniform_real_distribution<float> d(-1.0f, 1.0f);
        return d(rng);
    };
    v.x += r() * 1.7f;
    v.y += r() * 1.1f + 0.3f;
    v.z += r() * 1.7f;
    wv.x += r() * 10.0f;
    wv.y += r() * 6.0f;
    wv.z += r() * 10.0f;
    wave = 1.0f;
    settledFace = -1;
}

void DieBody::step(float dt, const Icosahedron& ico) {
    using namespace m8b;

    // --- forces: gravity vs. buoyancy (barely buoyant -> slow rise) ---
    float sub = (kFluidY - (p.y - kDieR)) / (2.0f * kDieR);
    sub = std::clamp(sub, 0.0f, 1.0f);
    Vec3 a{0, -kGravity + kBuoyancy * sub, 0};

    // Guiding force toward the capsule axis near the window.
    if (p.y > 0.0f) {
        a.x -= kCenterK * p.x;
        a.z -= kCenterK * p.z;
    }

    v = vadd(v, vmul(a, dt));

    // Viscous drag.
    float ld = expf(-kLinDrag * dt);
    float ad = expf(-kAngDrag * dt);
    v = vmul(v, ld);
    wv = vmul(wv, ad);

    // Agitation jitter while the fluid is sloshing.
    if (wave > 0.03f) {
        std::uniform_real_distribution<float> d(-1.0f, 1.0f);
        v.x += d(rng) * wave * 2.2f * dt;
        v.y += d(rng) * wave * 1.4f * dt;
        v.z += d(rng) * wave * 2.2f * dt;
        wv.x += d(rng) * wave * 9.0f * dt;
        wv.y += d(rng) * wave * 5.0f * dt;
        wv.z += d(rng) * wave * 9.0f * dt;
    }

    // --- integrate ---
    Quat qw{wv.x, wv.y, wv.z, 0.0f};
    Quat dq = qmul(qw, q);
    q = qnorm({q.x + dq.x * 0.5f * dt, q.y + dq.y * 0.5f * dt,
               q.z + dq.z * 0.5f * dt, q.w + dq.w * 0.5f * dt});
    p = vadd(p, vmul(v, dt));

    // --- vertex contacts: capsule wall, floor, window ---
    auto contact = [&](const Vec3& n, const Vec3& r) {
        Vec3 vrel = vadd(v, vcross(wv, r));
        float vn = vdot(vrel, n);
        if (vn >= 0) return;
        float rn2 = vdot(r, r) - vdot(r, n) * vdot(r, n);
        float denom = 1.0f / kMass + rn2 / kInertia;
        float j = -(1.0f + kRest) * vn / denom;
        v = vadd(v, vmul(n, j / kMass));
        wv = vadd(wv, vmul(vcross(r, n), j / kInertia));
        // Friction: bleed tangential velocity.
        Vec3 vt = vsub(vrel, vmul(n, vn));
        v = vsub(v, vmul(vt, kFric));
    };

    const float wallLim = kCapsuleInnerR - 0.004f;
    for (const Vec3& vl : ico.v) {
        Vec3 r = qrot(q, vl);
        Vec3 pw = vadd(p, r);

        float rho = sqrtf(pw.x * pw.x + pw.z * pw.z);
        if (rho > wallLim) {
            Vec3 n{-pw.x / rho, 0, -pw.z / rho};
            float pen = rho - wallLim;
            contact(n, r);
            p = vadd(p, vmul(n, pen));
            pw = vadd(p, r);
        }
        if (pw.y < kFloorY) {
            Vec3 n{0, 1, 0};
            float pen = kFloorY - pw.y;
            contact(n, r);
            p.y += pen;
        }
        if (pw.y > kWindowY) {
            Vec3 n{0, -1, 0};
            float pen = pw.y - kWindowY;
            contact(n, r);
            p.y -= pen;
        }
    }

    // --- face docking: align the best face against the window ---
    int best = 0;
    float bestDot = -2.0f;
    for (size_t i = 0; i < ico.f.size(); i++) {
        Vec3 nw = qrot(q, {ico.f[i].n[0], ico.f[i].n[1], ico.f[i].n[2]});
        if (nw.y > bestDot) { bestDot = nw.y; best = (int)i; }
    }

    float holdY = kWindowY - kDieIn;
    // Dock from any orientation near the window: always align the best face.
    dockAng = 1e9f;
    if (p.y > holdY - 0.15f && wave < 0.25f) {
        const auto& f = ico.f[best];
        Vec3 nw = qrot(q, {f.n[0], f.n[1], f.n[2]});
        Vec3 uw = qrot(q, {f.up[0], f.up[1], f.up[2]});
        // Rotate face normal onto +Y ...
        Quat q1 = qfromTo(nw, {0, 1, 0});
        // ... then yaw so the lettering's up-tangent points to -Z (away from
        // the default camera), making the inscription readable.
        Vec3 u1 = qrot(q1, uw);
        float theta = atan2f(u1.x, -u1.z);
        Quat q2 = qaxis({0, 1, 0}, theta);
        Quat qTarget = qmul(q2, qmul(q1, q));
        Quat qErr = qmul(qTarget, qconj(q));
        float s = sqrtf(qErr.x * qErr.x + qErr.y * qErr.y + qErr.z * qErr.z);
        dockAng = 2.0f * asinf(fminf(1.0f, s)); // angle to the aligned pose
        if (s > 1e-5f) {
            float angle = 2.0f * atan2f(s, std::max(qErr.w, -1.0f));
            angle = std::clamp(angle, -(float)M_PI, (float)M_PI);
            float k = kDockK * angle / s;
            wv.x += qErr.x * k * dt;
            wv.y += qErr.y * k * dt;
            wv.z += qErr.z * k * dt;
            wv = vmul(wv, expf(-kDockD * dt));
        }
        // Lateral damping near the window.
        v.x *= (1.0f - 2.0f * dt);
        v.z *= (1.0f - 2.0f * dt);
    }

    // --- settle detection ---
    bool calm = vlen(v) < 0.03f && vlen(wv) < 0.06f;
    // Settled only when fully docked: normal aligned AND yaw/roll aligned.
    // Without the angle term a die could print its answer while still visibly
    // tilted (bestDot > 0.99 permits ~8 deg of roll).
    if (bestDot > 0.99f && dockAng < 0.03f && p.y > holdY - 0.03f && calm)
        settledFace = best;
    else
        settledFace = -1;
}
void DieBody::forceDock(int face, const Icosahedron& ico) {
    if (face < 0 || face >= (int)ico.f.size()) return;
    const auto& f = ico.f[face];
    // Same target the docking torque aims for, applied directly:
    // face normal -> +Y, then yaw so the lettering up-tangent points to -Z.
    Vec3 nw{f.n[0], f.n[1], f.n[2]};
    Vec3 uw{f.up[0], f.up[1], f.up[2]};
    Quat q1 = qfromTo(nw, {0, 1, 0});
    Vec3 u1 = qrot(q1, uw);
    float theta = atan2f(u1.x, -u1.z);
    q = qmul(qaxis({0, 1, 0}, theta), q1);
    p = Vec3{0.0f, m8b::kWindowY - m8b::kDieIn, 0.0f};
    v = Vec3{0, 0, 0};
    wv = Vec3{0, 0, 0};
    wave = 0.0f;
}
