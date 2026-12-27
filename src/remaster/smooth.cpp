#include "smooth.h"
#include "menu.h"
#include "preview.h"
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_stdinc.h>
#include <math.h>
#include <string.h>
#include <unordered_map>
#include <vector>

u32 view_model;
bool view_hidden;
float view_heading, view_tilt, view_eye[3];
static float now_, tick_;
static const float TICK = 1 / 15.f;
void f_536040_game(Ctx *c);
void sim_step(Ctx *c) {
    u32 world = c->r[ECX];
    f_536040_game(c); // once per frame
    // The game counts whole milliseconds, too coarse for a fast screen: run a finer clock and keep it close to the
    // game's.
    static u64 last;
    static float was;
    u64 t = SDL_GetTicksNS();
    float dt = SDL_min((t - last) / 1e9f, .1f), sim = F32(world + 0x48);
    last = t;
    float next = now_ + (refresh > 0 ? SDL_max(1, roundf(dt / refresh)) * refresh : dt),
          off = sim - next; // in whole pictures, as they will be seen
    if (snapping) {
        now_ = was = sim;
        return;
    } // taking previews: exactly the game's own moment
    static float still;
    still = sim == was ? still + dt : 0;
    now_ = still > .03f || fabsf(off) > .02f ? sim : next + off * .05f;
    was = sim; // stopped, or somewhere else
}
void on_tick(u32 event) { tick_ = F32(event + 12); }

// --- between two transforms: rotations turn, lengths and positions change evenly ---
struct Q {
    float w, x, y, z;
};
static Q quat(const float *m) {
    float t = m[0] + m[4] + m[8];
    Q q;
    if (t > 0) {
        float s = sqrtf(t + 1) * 2;
        q = {s / 4, (m[5] - m[7]) / s, (m[6] - m[2]) / s, (m[1] - m[3]) / s};
    } else if (m[0] > m[4] && m[0] > m[8]) {
        float s = sqrtf(1 + m[0] - m[4] - m[8]) * 2;
        q = {(m[5] - m[7]) / s, s / 4, (m[1] + m[3]) / s, (m[6] + m[2]) / s};
    } else if (m[4] > m[8]) {
        float s = sqrtf(1 + m[4] - m[0] - m[8]) * 2;
        q = {(m[6] - m[2]) / s, (m[1] + m[3]) / s, s / 4, (m[5] + m[7]) / s};
    } else {
        float s = sqrtf(1 + m[8] - m[0] - m[4]) * 2;
        q = {(m[1] - m[3]) / s, (m[6] + m[2]) / s, (m[5] + m[7]) / s, s / 4};
    }
    return q;
}
static void matrix(Q q, float *m) {
    auto [w, x, y, z] = q;
    float r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z),     2 * (x * z - w * y),
                  2 * (x * y - w * z),     1 - 2 * (x * x + z * z), 2 * (y * z + w * x),
                  2 * (x * z + w * y),     2 * (y * z - w * x),     1 - 2 * (x * x + y * y)};
    memcpy(m, r, sizeof r);
}
static float det(const float *m) {
    return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
}
static void tidy(Xf &x) {
    if (!(x.flags & 5))
        for (int i = 0; i < 9; i++) x.m[i] = i % 4 == 0;
    if (!(x.flags & 2)) memset(x.p, 0, sizeof x.p);
} // parts that are not in use may hold anything
static Xf mix(Xf a, Xf b, float k) {
    if (k == 1) return b;
    tidy(a);
    tidy(b);
    Xf r = b;
    r.flags = a.flags | b.flags | 3;
    for (int i = 0; i < 3; i++) r.p[i] = a.p[i] + (b.p[i] - a.p[i]) * k;
    if (!memcmp(a.m, b.m, sizeof a.m)) return r;
    if (det(a.m) <= 1e-6f || det(b.m) <= 1e-6f) {
        for (int i = 0; i < 9; i++) r.m[i] = a.m[i] + (b.m[i] - a.m[i]) * k;
        return r;
    } // mirrored
    float size[3];
    for (int i = 0; i < 3; i++) {
        float la = 0, lb = 0;
        for (int j = i * 3; j < i * 3 + 3; j++) la += a.m[j] * a.m[j], lb += b.m[j] * b.m[j];
        la = sqrtf(la), lb = sqrtf(lb);
        for (int j = i * 3; j < i * 3 + 3; j++) a.m[j] /= la, b.m[j] /= lb;
        size[i] = la + (lb - la) * k;
    }
    Q p = quat(a.m), q = quat(b.m);
    float d = p.w * q.w + p.x * q.x + p.y * q.y + p.z * q.z, s = d < 0 ? -1 : 1;
    d = fabsf(d);
    float u = 1 - k, v = k;
    if (d < .9995f) {
        float t = acosf(d);
        u = sinf(u * t) / sinf(t), v = sinf(v * t) / sinf(t);
    }
    v *= s;
    Q o{p.w * u + q.w * v, p.x * u + q.x * v, p.y * u + q.y * v, p.z * u + q.z * v};
    float l = sqrtf(o.w * o.w + o.x * o.x + o.y * o.y + o.z * o.z);
    matrix({o.w / l, o.x / l, o.y / l, o.z / l}, r.m);
    for (int i = 0; i < 9; i++) r.m[i] *= size[i / 3];
    return r;
}

// --- what each model looked like at the last two ticks ---
struct Bone {
    std::string name;
    Xf x;
    u32 part, detail, mesh, shot;
}; // shot: which of the mesh's own poses
struct Pose {
    Xf at;
    std::vector<Bone> bones;
    u32 seq, frame, shape;
};
struct Track {
    Pose a, b;
    float t = -9, seen = -9;
};
static std::unordered_map<u32, Track> tracks;
static Track *drawing;
static float drawing_k;
static float progress(
    float t) { // 0 to 1, or a little beyond when the next tick is a moment late or early: keep going the same way
    float k = (now_ - t) / TICK;
    return set.original || k < -1 || t != tick_ ? 1 : SDL_clamp(k, -.25f, 1.25f);
}
static bool jumped(const float *a, const float *b) {
    return fabsf(a[0] - b[0]) + fabsf(a[1] - b[1]) + fabsf(a[2] - b[2]) > 1500;
}                                 // moved by a script, not on foot
static void read_bones(Pose &p) { // every level of detail of the model, at this frame
    u32 s = p.shape, q = p.seq;
    if (!s || !q) return;
    u32 first = M16(M32(s + 0x54) + (M16(q + 0xa) + p.frame) * 56 + 0x34);
    if (first == 0xffff) return;
    for (u32 d = 0; d < M16(q + 8); d++)
        for (u32 l = M32(s + 0x44) + (first + M16(q + 6) + d) * 4, e = M32(s + 0x34) + M16(l) * 60, n = M16(l + 2); n--;
             e += 60) {
            Bone b{S(M32(s + 0x84) + M16(e + 0x3a) * 24),  {},           e, d,
                   M32(M32(s + 0x24) + M16(e + 0x34) * 4), M16(e + 0x36)};
            memcpy(&b.x, &M8(e), 52);
            p.bones.push_back(b);
        }
}
static Track &track(u32 image, u32 at, bool model) {
    if (tracks.size() > 4000) tracks.clear(); // ponytail: other worlds' models are forgotten all at once
    Track &t = tracks[image];
    Pose n{};
    memcpy(&n.at, &M8(at), 52);
    if (u32 i = model ? M32(image + 0x354) : 0) n.shape = M32(i + 0x28), n.seq = M32(i + 4), n.frame = M32(i + 8);
    bool same = !memcmp(&n.at, &t.b.at, 52) && n.shape == t.b.shape && n.seq == t.b.seq && n.frame == t.b.frame,
         fresh = now_ < t.seen - .05f || now_ - t.seen > .15f;
    if (!same || fresh) {
        read_bones(n);
        t.a = fresh || jumped(t.b.at.p, n.at.p) ? n : std::move(t.b);
        t.b = std::move(n);
        t.t = tick_;
    }
    t.seen = now_;
    return t;
}
static Xf place(u32 image, Track &t, float k) {
    Xf r = mix(t.a.at, t.b.at, k);
    if (image == view_model) { // as if held out in front of the eyes, wherever they look
        float s = sinf(view_heading), c = cosf(view_heading), st = sinf(view_tilt), ct = cosf(view_tilt),
              z = r.p[2] - view_eye[2];
        float m[9] = {-c, -s, 0, s * ct, -c * ct, -st, s * st, -c * st, ct};
        memcpy(r.m, m, sizeof m);
        r.flags |= 3;
        for (int i = 0; i < 3; i++)
            r.p[i] = view_eye[i] + m[6 + i] * z; // straight below the eyes, in the view's own sense
    }
    return r;
}
Xf smooth_model(u32 image) {
    Track &t = track(image, image + 0x90, true);
    return place(image, t, progress(t.t));
}
Xf smooth_camera(u32 at) { // the game's own camera: some of its modes move with the ticks, others already glide
    static float changed;
    u32 key = at;
    Track &t = tracks[key];
    bool again = memcmp(&t.b.at, &M8(at), 52) && t.t == tick_;
    if (again) changed = now_;
    track(key, at, false);
    return now_ >= changed && now_ - changed < .5f ? t.b.at : mix(t.a.at, t.b.at, progress(t.t));
}
void smooth_point(int slot, float *p) {
    static struct {
        float a[3], b[3], t = -9, seen = -9;
    } s[4];
    auto &t = s[slot];
    bool fresh = now_ < t.seen - .05f || now_ - t.seen > .15f;
    t.seen = now_;
    if (fresh || memcmp(t.b, p, 12)) {
        memcpy(t.a, fresh || jumped(t.b, p) ? p : t.b, 12);
        memcpy(t.b, p, 12);
        t.t = tick_;
    }
    float k = progress(t.t);
    for (int i = 0; i < 3; i++) p[i] = t.a[i] + (t.b[i] - t.a[i]) * k;
}
// Bodies are not only moved but reshaped by every frame: each has its own set of packed points, whose origin moves with
// the part. Both have to glide together, or the body shakes against its own movement.
static struct {
    u32 now, was, shot, count;
    float k;
} morph; // the points being drawn, the same ones a tick ago
static u32 shot_at(u32 mesh, u32 i) { return M32(mesh + 0x48) + i * 28; } // first point, scale, origin
static std::vector<u32> twin; // for each of the points being drawn, the one it was a tick ago; empty: the same
static bool match(u32 now,
                  u32 was) { // two poses of one body may number their points differently: its faces tell which is which
    twin.clear();
    if (now == was) return true;
    u32 n = M32(now + 4), f = M32(now + 0x2c);
    if (M32(was + 4) != n || M32(was + 0x2c) != f) return false;
    twin.resize(n);
    for (u32 i = 0; i < n; i++) twin[i] = i;
    std::vector<int> votes(n);
    u32 odd = 0; // a few faces are listed differently: most of those around a point decide
    for (int pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < f * 7; i++)
            if (i % 7 < 6 && i % 7 % 2 == 0) {
                u32 a = M32(M32(now + 0x38) + i * 4), b = M32(M32(was + 0x38) + i * 4);
                if (a >= n || b >= n) return false;
                if (pass)
                    odd += twin[a] != b;
                else if (!votes[a])
                    twin[a] = b, votes[a] = 1;
                else
                    votes[a] += twin[a] == b ? 1 : -1;
            }
    if (odd > f * 3 / 10) return false; // not the same body
    return true;
}
void smooth_vertex(u32 packed, u32 at, u32 normal) {
    if (!morph.count) return;
    u32 i = packed - morph.now;
    if (i >= morph.count * 4) return;
    u32 f = morph.shot, v = morph.was + (twin.empty() ? i : twin[i / 4] * 4);
    float u = 1 - morph.k, *n = &F32(0x8a2b08 + M8(v + 3) * 12);
    for (int j = 0; j < 3; j++)
        F32(at + j * 4) = F32(at + j * 4) * morph.k + (M8(v + j) * F32(f + 4 + j * 4) + F32(f + 16 + j * 4)) * u,
                     F32(normal + j * 4) = F32(normal + j * 4) * morph.k + n[j] * u;
}
int parts_seen, parts_mixed; // for KQ_VIEW
u32 smooth_bone(u32 part) {
    morph.count = 0;
    if (!drawing || drawing_k == 1) return part;
    parts_seen++;
    const Bone *is = nullptr;
    for (auto &b : drawing->b.bones)
        if (b.part == part) is = &b;
    if (!is) return part;
    static u32 buf = gmalloc(52);
    Xf x;
    memcpy(&x, &M8(part), 52);
    for (auto &b : drawing->a.bones)
        if (b.detail == is->detail && b.name == is->name) {
            if (b.mesh != is->mesh || b.shot != is->shot) {
                if (!match(is->mesh, b.mesh)) return part;
                u32 now = shot_at(is->mesh, is->shot), was = shot_at(b.mesh, b.shot);
                auto points = [](u32 m, u32 f) { return M32(m + 0x18) + M32(f) * 4; };
                morph = {points(is->mesh, now), points(b.mesh, was), was, M32(is->mesh + 4), drawing_k};
            }
            parts_mixed++;
            x = mix(b.x, x, drawing_k);
            memcpy(&M8(buf), &x, 52);
            return buf;
        }
    return part;
}

void f_418750_game(Ctx *c);
void f_478fa0_game(Ctx *c);
static void draw(Ctx *c, u32 at, bool model, void (*game)(Ctx *)) { // ecx: the image
    u32 i = c->r[ECX];
    if (i == view_model && view_hidden) {
        c->r[ESP] += 4;
        return;
    }
    Track &t = track(i, at, model);
    u8 keep[52];
    memcpy(keep, &M8(at), 52);
    float k = progress(t.t);
    Xf x = place(i, t, k);
    if (k != 1 || i == view_model) memcpy(&M8(at), &x, 52);
    Track *outer = drawing;
    float ok = drawing_k;
    drawing = model ? &t : nullptr;
    drawing_k = k;
    game(c);
    drawing = outer;
    drawing_k = ok;
    morph.count = 0;
    memcpy(&M8(at), keep, 52);
}
void draw_model(Ctx *c) { draw(c, c->r[ECX] + 0x90, true, f_418750_game); }
void draw_thing(Ctx *c) { draw(c, c->r[ECX] + 0xc, false, f_478fa0_game); }
void f_44d9f0_game(Ctx *c);
void f_404730_game(Ctx *c);
void draw_building(Ctx *c) { draw(c, c->r[ECX] + 0x84, false, f_404730_game); }
void draw_particle(Ctx *c) { // leaves, sparks, smoke; 80: how long it has lived. When it starts again elsewhere it must
                             // not glide there
    static std::unordered_map<u32, u32> lived;
    u32 p = c->r[ECX], &age = lived[p];
    if (M32(p + 0x80) < age) tracks.erase(p);
    age = M32(p + 0x80);
    draw(c, p + 0xc, false, f_44d9f0_game);
}
