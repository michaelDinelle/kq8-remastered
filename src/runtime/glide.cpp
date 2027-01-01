// 3dfx Glide 2.x on OpenGL. Draws the game's own triangles at the display's resolution.
#include "video.h"
#include "modern.h"
#include "menu.h"
#include "preview.h"
#include "touch.h"
#include <SDL3/SDL.h>
#include "gl.h"
#include <algorithm>
#include <deque>
#include <map>
#include <unordered_map>
#include <vector>

extern SDL_Window *win;
void update_wide();
bool skip_frame();
#define TMEM (4u << 20)
static u8 tmem[2][TMEM + 1024];
static std::string shot;
void request_shot(const char *f) { shot = f; }

struct Combine {
    u32 f, k, local, other, inv;
};
struct TexInfo {
    u32 small_, large, aspect, fmt, addr = ~0u;
}; // addr ~0: no texture set
static struct State {
    Combine cc{4, 8, 0, 1, 0}, ac{4, 8, 0, 1, 0};
    u32 tc[2][6]{{1}, {1}}; // rgb func, rgb factor, alpha func, alpha factor, rgb invert, alpha invert
    TexInfo tex[2]{};
    u32 clamp_s[2]{}, clamp_t[2]{}, minf[2]{}, magf[2]{}, mip[2]{};
    float bias[2]{};
    u32 blend[4]{4, 0, 4, 0};
    u32 atest = 7, aref = 0, dmode = 0, dfunc = 1, dmask = 0, cmask = 1, amask = 1, cull = 0, chroma = 0, ckey = 0,
        constant = ~0u, fog = 0, fogc = 0;
    s32 dbias = 0;
    bool stw_w0 = true, stw_w1 = true;
    u32 clip[4]{0, 0, 640, 480};
} st;
// Widescreen: the frame buffer is as wide as the window. The 3D world, whose lens the game itself widens (recomp.py
// PATCHES), is spread over all of it; everything flat keeps its 4:3 shape in the middle.
extern int bar_top, bar_bottom;
extern float cx, cy, cursor_x, cursor_y;
static bool world, world_seen, covered;
static float lfb_dx, lfb_dy;
static float side() { return (float)(320 * (wide_ratio - 1)); }
static u32 pal[256], pal_hash = 1;
static float fogt[64];
static u32 colfmt;
static bool lower_left;
static int W = 640, H = 480;
static bool dirty = true;
struct V {
    float x, y, z, q, r, g, b, a, s0, t0, q0, s1, t1, q1;
};
static std::vector<V> vb;
static GLuint prog, vao, vbo, fbo, ctex, dtex, blitp, lfbtex, white;
static int RW, RH;
static std::map<std::string, GLint> un;
u32 frames;
static int shadow_mark = 1;
static u32 lfb, lfb_mode;
static const u16 MARK = 0xF81E;
static bool lfb_pending;
static void resolve_lfb();

static const char *VS = GLSL
    R"(layout(location=0) in vec4 p; layout(location=1) in vec4 col; layout(location=2) in vec3 t0; layout(location=3) in vec3 t1;
uniform vec2 size; uniform int dmode; uniform float dbias;
out vec4 c; out vec3 v0; out vec3 v1; out float ow;
void main(){ float d = dmode==0 ? 0.0 : (dmode&1)==1 ? p.z/65535.0 : 1.0-p.w; d = clamp(d + dbias, 0.0, 1.0);
  gl_Position = vec4(p.x/size.x*2.0-1.0, p.y/size.y*2.0-1.0, d*2.0-1.0, 1.0); c = col/255.0; v0=t0; v1=t1; ow=p.w; })";
static const char *FS = GLSL R"(in vec4 c; in vec3 v0; in vec3 v1; in float ow; out vec4 o;
uniform sampler2D T0, T1; uniform vec2 ts0, ts1; uniform ivec4 cc, ac; uniform ivec2 inv; uniform ivec4 tc0, tc1; uniform ivec4 tinv; uniform bool use1;
uniform vec4 K; uniform int atest; uniform float aref; uniform bool chroma; uniform vec3 ckey; uniform int fog; uniform vec3 fogc; uniform float fogt[64]; uniform vec4 bar;
vec3 comb(int f, vec3 k, vec3 l, vec3 la, vec3 ot){
  if(f==0) return vec3(0); if(f==1) return l; if(f==2) return la; if(f==3) return ot*k; if(f==4) return ot*k+l; if(f==5) return ot*k+la;
  if(f==6) return (ot-l)*k; if(f==7) return (ot-l)*k+l; if(f==8) return (ot-l)*k+la; if(f==9) return l-l*k; return la-l*k; }
vec3 fact(int k, vec3 l, float oa, float la, float ta, vec3 trgb){
  int b=k&7; vec3 v = b==0?vec3(0): b==1?l: b==2?vec3(oa): b==3?vec3(la): b==4?vec3(ta): b==5?trgb: vec3(0); return k>=8 ? 1.0-v : v; }
vec4 tmu(ivec4 f, ivec2 iv, vec4 l, vec4 ot){
  vec3 r = clamp(comb(f.x, fact(f.y,l.rgb,ot.a,l.a,0.0,vec3(0)), l.rgb, vec3(l.a), ot.rgb),0.0,1.0);
  float a = clamp(comb(f.z, fact(f.w,vec3(l.a),ot.a,l.a,0.0,vec3(0)), vec3(l.a), vec3(l.a), vec3(ot.a)).x,0.0,1.0);
  return vec4(iv.x!=0?1.0-r:r, iv.y!=0?1.0-a:a); }
void main(){
  if((gl_FragCoord.y >= bar.z || gl_FragCoord.y < bar.w) && gl_FragCoord.x >= bar.x && gl_FragCoord.x < bar.y) discard;
  vec4 t = vec4(0); if(use1) t = tmu(tc1, tinv.zw, texture(T1, v1.xy/v1.z*ts1), vec4(0));
  t = tmu(tc0, tinv.xy, texture(T0, v0.xy/v0.z*ts0), t);
  float al = ac.z==0?c.a: ac.z==1?K.a: c.a; float ao = ac.w==0?c.a: ac.w==1?t.a: K.a;
  vec3 cl = cc.z==0?c.rgb:K.rgb; vec3 co = cc.w==0?c.rgb: cc.w==1?t.rgb: K.rgb;
  if(chroma && all(lessThan(abs(co-ckey), vec3(0.004)))) discard;
  vec3 rgb = clamp(comb(cc.x, fact(cc.y,cl,ao,al,t.a,t.rgb), cl, vec3(al), co),0.0,1.0);
  float a = clamp(comb(ac.x, fact(ac.y,vec3(al),ao,al,t.a,vec3(t.a)), vec3(al), vec3(al), vec3(ao)).x,0.0,1.0);
  if(inv.x!=0) rgb=1.0-rgb; if(inv.y!=0) a=1.0-a;
  float x=floor(a*255.0+0.5), y=aref; bool ok = atest==7||(atest==1&&x<y)||(atest==2&&x==y)||(atest==3&&x<=y)||(atest==4&&x>y)||(atest==5&&x!=y)||(atest==6&&x>=y); if(!ok) discard;
  if(fog!=0){ float f = c.a; if((fog&255)==2){ float w=1.0/max(ow,1e-6); float e=clamp(log2(clamp(w,1.0,65535.0)),0.0,15.999); float b=floor(e); float m=w/exp2(b); float i=clamp(b*4.0+(8.0-8.0/m),0.0,62.999); f=mix(fogt[int(i)],fogt[int(i)+1],fract(i)); }
    rgb = (fog&512)!=0 ? fogc*f : (fog&256)!=0 ? rgb*(1.0-f) : mix(rgb,fogc,f); }
  o=vec4(rgb,a); })";
static const char *BVS =
    GLSL "out vec2 u; uniform vec4 r; uniform bool flip; void main(){ vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1); "
         "u=flip?vec2(p.x,1.0-p.y):p; gl_Position=vec4(r.xy+p*r.zw,0,1);}";
static const char *BFS =
    GLSL "in vec2 u; out vec4 o; uniform sampler2D T; uniform float gamma; uniform bool flip; void main(){ vec4 "
         "c=texture(T,u); if(!flip && c.a==0.0) discard; o=vec4(pow(c.rgb,vec3(1.0/gamma)),1);}";
static float gammav = 1;

static GLuint link(const char *v, const char *f) {
    GLuint p = glCreateProgram();
    for (int i = 0; i < 2; i++) {
        GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(s, 1, i ? &f : &v, 0);
        glCompileShader(s);
        GLint ok;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char l[2000];
            glGetShaderInfoLog(s, 2000, 0, l);
            fatal("shader: %s", l);
        }
        glAttachShader(p, s);
    }
    glLinkProgram(p);
    return p;
}
static GLint U(const char *n) {
    auto i = un.find(n);
    return i != un.end() ? i->second : un[n] = glGetUniformLocation(prog, n);
}
static void target_size() {
    int w, h;
    SDL_GetWindowSizeInPixels(win, &w, &h);
    update_wide();
    float s = set.original ? 1
              : set.height ? set.height / (float)H
                           : std::max(1.f, std::min(w / (float)W, h / (float)H)) *
                                 (PAD ? 1.3f : 2); // drawn at twice the size and averaged down: 4x antialiasing. An
                                                   // iPad has finer pixels, and a battery
    int nw = (int)lround(W * wide_ratio * s), nh = (int)(H * s);
    if (nw == RW && nh == RH) return;
    GLuint of = fbo, oc = ctex, od = dtex;
    int ow = RW, oh = RH;
    RW = nw;
    RH = nh;
    glGenTextures(1, &ctex);
    glBindTexture(GL_TEXTURE_2D, ctex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, RW, RH, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenTextures(1, &dtex);
    glBindTexture(GL_TEXTURE_2D, dtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH32F_STENCIL8, RW, RH, 0, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV,
                 0);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ctex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, dtex, 0);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glDepthMask(1);
    glColorMask(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (of) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, of);
        glBlitFramebuffer(0, 0, ow, oh, 0, 0, RW, RH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glDeleteFramebuffers(1, &of);
        glDeleteTextures(1, &oc);
        glDeleteTextures(1, &od);
    }
    dirty = true;
}
static void gl_init() {
    if (prog) return;
    prog = link(VS, FS);
    blitp = link(BVS, BFS);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    int sz[] = {4, 4, 3, 3}, o = 0;
    for (int i = 0; i < 4; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, sz[i], GL_FLOAT, 0, sizeof(V), (void *)(size_t)(o * 4));
        o += sz[i];
    }
    glGenTextures(1, &white);
    glBindTexture(GL_TEXTURE_2D, white);
    u32 w = ~0u;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &w);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    target_size();
}

// --- textures ---
static u32 bpp(u32 f) { return f >= 8 ? 2 : 1; }
static void dims(u32 lod, u32 aspect, u32 &w, u32 &h) {
    w = h = 256 >> lod;
    if (aspect < 3)
        h = std::max(1u, h >> (3 - aspect));
    else
        w = std::max(1u, w >> (aspect - 3));
}
static u32 level_size(u32 lod, u32 a, u32 f) {
    u32 w, h;
    dims(lod, a, w, h);
    return w * h * bpp(f);
}
static u32 mip_size(u32 sm, u32 lg, u32 a, u32 f) {
    u32 n = 0;
    for (u32 l = lg; l <= sm; l++) n += level_size(l, a, f);
    return (n + 7) & ~7u;
}
static u32 expand(u32 f, const u8 *p) { // -> RGBA bytes
    auto mk = [](u32 r, u32 g, u32 b, u32 a) { return r | g << 8 | b << 16 | a << 24; };
    u32 v = bpp(f) == 2 ? p[0] | p[1] << 8 : p[0];
    auto x5 = [](u32 v) {
        v &= 31;
        return v << 3 | v >> 2;
    };
    auto x4 = [](u32 v) {
        v &= 15;
        return v * 17;
    };
    auto x3 = [](u32 v) {
        v &= 7;
        return v << 5 | v << 2 | v >> 1;
    };
    auto x2 = [](u32 v) { return (v & 3) * 85; };
    switch (f) {
    case 0: return mk(x3(v >> 5), x3(v >> 2), x2(v), 255);
    case 2: return mk(v, v, v, v);
    case 3: return mk(v, v, v, 255);
    case 4: return mk(x4(v), x4(v), x4(v), x4(v >> 4));
    case 5: {
        u32 c = pal[v];
        return mk(c >> 16 & 255, c >> 8 & 255, c & 255, 255);
    }
    case 8: return mk(x3(v >> 5), x3(v >> 2), x2(v), v >> 8);
    case 10: return mk(x5(v >> 11), (v >> 5 & 63) << 2 | (v >> 9 & 3), x5(v), 255);
    case 11: return mk(x5(v >> 10), x5(v >> 5), x5(v), v >> 15 ? 255 : 0);
    case 12: return mk(x4(v >> 8), x4(v >> 4), x4(v), x4(v >> 12));
    case 13: return mk(v & 255, v & 255, v & 255, v >> 8);
    case 14: {
        u32 c = pal[v & 255];
        return mk(c >> 16 & 255, c >> 8 & 255, c & 255, v >> 8);
    }
    }
    return ~0u;
}
struct Key {
    u32 addr, small_, large, aspect, fmt, pal, tmu;
    auto operator<=>(const Key &) const = default;
};
struct Pic {
    GLuint id;
    u32 used;
}; // by what it shows: the game sends the same pictures again and again, to other addresses
static std::unordered_map<u64, Pic> pics;
static std::map<std::pair<u32, u32>, std::deque<u64>> sized; // those of one level, by width and height, oldest first
struct Tex {
    u64 pic;
    u32 end, when;
};
static std::map<Key, Tex> texs;
static u32 wrote[2][(TMEM >> 9) + 2], writes = 1; // when each 512 bytes of texture memory last changed
static void invalidate(u32 tmu, u32 a, u32 e) {
    writes++;
    for (u32 p = a >> 9; p <= (e - 1) >> 9; p++) wrote[tmu][p] = writes;
}
static GLuint texture(int u) {
    TexInfo &i = st.tex[u];
    Key k{i.addr, i.small_, i.large, i.aspect, i.fmt, i.fmt == 5 || i.fmt == 14 ? pal_hash : 0, (u32)u};
    Tex &t = texs[k];
    bool same = t.end;
    for (u32 p = i.addr >> 9; same && p <= (t.end - 1) >> 9; p++) same = wrote[u][p] <= t.when;
    t.when = writes;
    if (same)
        if (auto p = pics.find(t.pic); p != pics.end()) {
            p->second.used = frames;
            return p->second.id;
        }
    u32 a = i.addr;
    t.end = a;
    for (u32 l = i.large; l <= i.small_; l++) t.end += level_size(l, i.aspect, i.fmt);
    u64 h = (u64)k.pal << 32 ^ i.small_ << 24 ^ i.large << 16 ^ i.aspect << 8 ^ i.fmt;
    for (u32 p = a; p < t.end; p += 8) {
        u64 v = 0;
        memcpy(&v, &tmem[u][p & (TMEM - 1)], SDL_min(8u, t.end - p));
        h = (h ^ v) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 32;
    }
    t.pic = h;
    if (auto p = pics.find(h); p != pics.end()) {
        p->second.used = frames;
        return p->second.id;
    }
    static u32 px[65536];
    GLuint id = 0;
    if (i.small_ == i.large) { // mostly the light on walls: a fire renews hundreds at every flicker, so take over old
                               // ones instead of making more
        u32 w, h_;
        dims(i.large, i.aspect, w, h_);
        auto &q = sized[{w, h_}];
        for (int tries = 0; !id && q.size() > 500 && tries < 8; tries++) {
            u64 o = q.front();
            q.pop_front();
            if (auto p = pics.find(o); p == pics.end())
                continue;
            else if (frames - p->second.used > 3)
                id = p->second.id, pics.erase(p);
            else
                q.push_back(o);
        }
        q.push_back(h);
        if (id) {
            u32 b = bpp(i.fmt);
            for (u32 n = 0; n < w * h_; n++) px[n] = expand(i.fmt, &tmem[u][(a + n * b) & (TMEM - 1)]);
            glBindTexture(GL_TEXTURE_2D, id);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h_, GL_RGBA, GL_UNSIGNED_BYTE, px);
            pics[h] = {id, frames};
            return id;
        }
    }
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    pics[h] = {id, frames};
    for (u32 l = i.large; l <= i.small_; l++) {
        u32 w, h;
        dims(l, i.aspect, w, h);
        u32 b = bpp(i.fmt);
        for (u32 n = 0; n < w * h; n++) px[n] = expand(i.fmt, &tmem[u][(a + n * b) & (TMEM - 1)]);
        a += w * h * b;
        glTexImage2D(GL_TEXTURE_2D, l - i.large, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, i.small_ - i.large);
    glTexParameterf(GL_TEXTURE_2D, 0x84FE /* max anisotropy */, 16);
    return id;
}
static void sweep() { // a few at a time: deleting waits for the graphics card
    if (texs.size() > 20000) texs.clear();
    if (int few = 100; pics.size() > 6000)
        std::erase_if(pics, [&](auto &p) {
            return frames - p.second.used > 600 && few-- > 0 && (glDeleteTextures(1, &p.second.id), true);
        });
}

static void rgba(u32 c, float *o) {
    u32 b[4] = {c >> 24, c >> 16 & 255, c >> 8 & 255, c & 255};
    static const int m[4][4] = {{1, 2, 3, 0}, {3, 2, 1, 0}, {0, 1, 2, 3}, {2, 1, 0, 3}};
    for (int i = 0; i < 4; i++) o[i] = b[m[colfmt & 3][i]] / 255.f;
}
static void scissor() {
    float R = wide_ratio, sx = RW / (W * R), sy = RH / (float)H;
    float l = st.clip[0], r = st.clip[2];
    if (world || (l <= 0 && r >= W))
        l *= R, r *= R;
    else
        l += side(), r += side();
    glEnable(GL_SCISSOR_TEST);
    int x0 = lroundf(l * sx), x1 = lroundf(r * sx), y0 = lroundf(st.clip[1] * sy), y1 = lroundf(st.clip[3] * sy);
    glScissor(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
}
static void flush() {
    if (vb.empty()) return;
    if (!shot.empty() && getenv("KQ_DUMP")) {
        V &v = vb[0];
        TexInfo *t = st.tex;
        {
            u32 w, h, n = 0, sum[3]{}, ps[3]{};
            dims(t[0].large, t[0].aspect, w, h);
            u32 b = bpp(t[0].fmt);
            for (; n < w * h; n++) {
                u32 c = expand(t[0].fmt, &tmem[0][(t[0].addr + n * b) & (TMEM - 1)]);
                for (int k = 0; k < 3; k++) sum[k] += c >> (8 * k) & 255;
            }
            for (u32 c : pal)
                for (int k = 0; k < 3; k++) ps[k] += c >> (8 * k) & 255;
            logf_("avg %d %d %d pal %x avg %d %d %d first %x %x %x ", sum[0] / n, sum[1] / n, sum[2] / n, pal_hash,
                  ps[0] / 256, ps[1] / 256, ps[2] / 256, pal[1], pal[100], pal[200]);
        }
        logf_("draw %zu cc %d,%d,%d,%d,%d ac %d,%d,%d,%d tc0 %d,%d,%d,%d tc1 %d,%d,%d,%d tex0 %x f%d %d-%d a%d tex1 %x "
              "f%d %d-%d a%d blend %d,%d K %08x z %d/%d/%d at %d,%d fog %d ck %d w%d | xy %.1f %.1f rgba %.0f %.0f "
              "%.0f %.0f q %g st0 %g %g st1 %g %g q1 %g\n",
              vb.size(), st.cc.f, st.cc.k, st.cc.local, st.cc.other, st.cc.inv, st.ac.f, st.ac.k, st.ac.local,
              st.ac.other, st.tc[0][0], st.tc[0][1], st.tc[0][2], st.tc[0][3], st.tc[1][0], st.tc[1][1], st.tc[1][2],
              st.tc[1][3], t[0].addr, t[0].fmt, t[0].large, t[0].small_, t[0].aspect, t[1].addr, t[1].fmt, t[1].large,
              t[1].small_, t[1].aspect, st.blend[0], st.blend[1], st.constant, st.dmode, st.dfunc, st.dmask, st.atest,
              st.aref, st.fog, st.chroma, (int)world, v.x, v.y, v.r, v.g, v.b, v.a, v.q, v.s0, v.t0, v.s1, v.t1, v.q1);
    }
    if (dirty) {
        dirty = false;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, RW, RH);
        glUseProgram(prog);
        scissor();
        bool two = st.tc[0][0] >= 3 || st.tc[0][2] >= 3;
        float k[4];
        for (int u = 0; u < 2; u++) {
            glActiveTexture(GL_TEXTURE0 + u);
            bool on = st.tex[u].addr != ~0u && (u == 0 || two);
            u32 w = 1, h = 1;
            GLuint id = on ? texture(u) : white;
            if (on) dims(st.tex[u].large, st.tex[u].aspect, w, h);
            glBindTexture(GL_TEXTURE_2D, id);
            float m = 256.f / std::max(w, h);
            glUniform2f(U(u ? "ts1" : "ts0"), 1.f / (w * m), 1.f / (h * m));
            glUniform1i(U(u ? "T1" : "T0"), u);
            if (on) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, st.clamp_s[u] ? GL_CLAMP_TO_EDGE : GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, st.clamp_t[u] ? GL_CLAMP_TO_EDGE : GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, st.magf[u] ? GL_LINEAR : GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                                !st.mip[u] || st.tex[u].small_ == st.tex[u].large
                                    ? (st.minf[u] ? GL_LINEAR : GL_NEAREST)
                                : st.minf[u] ? GL_LINEAR_MIPMAP_LINEAR
                                             : GL_NEAREST_MIPMAP_NEAREST);
            }
            u32 *t = st.tc[u];
            glUniform4i(U(u ? "tc1" : "tc0"), t[0], t[1], t[2], t[3]);
        }
        glActiveTexture(GL_TEXTURE0);
        glUniform4i(U("tinv"), st.tc[0][4], st.tc[0][5], st.tc[1][4], st.tc[1][5]);
        glUniform1i(U("use1"), two);
        glUniform4i(U("cc"), st.cc.f, st.cc.k, st.cc.local, st.cc.other);
        glUniform4i(U("ac"), st.ac.f, st.ac.k, st.ac.local, st.ac.other);
        glUniform2i(U("inv"), st.cc.inv, st.ac.inv);
        rgba(st.constant, k);
        glUniform4fv(U("K"), 1, k);
        glUniform1i(U("atest"), st.atest);
        glUniform1f(U("aref"), st.aref);
        glUniform1i(U("chroma"), st.chroma);
        rgba(st.ckey, k);
        glUniform3fv(U("ckey"), 1, k);
        glUniform1i(U("fog"), st.fog);
        rgba(st.fogc, k);
        glUniform3fv(U("fogc"), 1, k);
        glUniform1fv(U("fogt"), 64, fogt);
        float px = RH / (float)H;
        glUniform4f(U("bar"), side() * px, RW - side() * px, world && bar_top < H && !snapping ? bar_top * px : 1e9f,
                    world && !snapping ? bar_bottom * px : 0);
        glUniform2f(U("size"), W * wide_ratio, H);
        glUniform1i(U("dmode"), st.dmode);
        glUniform1f(U("dbias"), st.dbias / 65535.f);
        if (st.dmode) {
            glEnable(GL_DEPTH_TEST);
            static const GLenum zf[] = {GL_NEVER,   GL_LESS,     GL_EQUAL,  GL_LEQUAL,
                                        GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
            glDepthFunc(zf[st.dfunc & 7]);
        } else
            glDisable(GL_DEPTH_TEST);
        // A shadow is the whole body laid flat in see-through black, so parts of it lie on top of each other and fought
        // over how dark to make the ground: darken every spot once. Spots carry the number of the picture they were
        // last darkened in; when the numbers start again the old ones have to go.
        if (world && st.dmode && st.blend[0] == 1 && st.blend[1] == 5 && !(st.constant & 0xffffff) &&
            st.cc.other == 2) {
            static int last;
            if (shadow_mark < last) glDisable(GL_SCISSOR_TEST), glClear(GL_STENCIL_BUFFER_BIT), scissor();
            last = shadow_mark;
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(GL_NOTEQUAL, shadow_mark, 255);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        } else
            glDisable(GL_STENCIL_TEST);
        glDepthMask(st.dmask != 0);
        glColorMask(st.cmask, st.cmask, st.cmask, st.amask);
        glDisable(GL_CULL_FACE);
        static const GLenum sf[] = {GL_ZERO, GL_SRC_ALPHA,           GL_DST_COLOR,           GL_DST_ALPHA,
                                    GL_ONE,  GL_ONE_MINUS_SRC_ALPHA, GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_DST_ALPHA},
                            df[] = {GL_ZERO, GL_SRC_ALPHA,           GL_SRC_COLOR,           GL_DST_ALPHA,
                                    GL_ONE,  GL_ONE_MINUS_SRC_ALPHA, GL_ONE_MINUS_SRC_COLOR, GL_ONE_MINUS_DST_ALPHA};
        auto S_ = [&](u32 v) { return v == 15 ? GL_SRC_ALPHA_SATURATE : sf[v & 7]; };
        auto D_ = [&](u32 v) { return v == 15 ? GL_ONE : df[v & 7]; };
        glEnable(GL_BLEND);
        glBlendFuncSeparate(S_(st.blend[0]), D_(st.blend[1]), S_(st.blend[2]), D_(st.blend[3]));
    }
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, vb.size() * sizeof(V), vb.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)vb.size());
    vb.clear();
}
#define SET(x, v)                                                                                                      \
    do {                                                                                                               \
        auto n_ = (v);                                                                                                 \
        if ((x) != n_) {                                                                                               \
            flush();                                                                                                   \
            (x) = n_;                                                                                                  \
            dirty = true;                                                                                              \
        }                                                                                                              \
    } while (0)

static V vert(u32 p) {
    const f32a *f = &F32(p);
    V v{f[0], f[1], f[6], f[8], f[3], f[4], f[5], f[7], f[9], f[10], f[11], f[12], f[13], f[14]};
    v.x = fmodf(v.x + 4096, 4096) > 2048 && v.x > 262144 ? v.x - 786432 : v.x;
    if (v.y > 262144) v.y -= 786432; // Glide "snap" bias
    if (st.stw_w0) v.q0 = v.q;
    if (st.stw_w1) v.q1 = v.q;
    if (lower_left) v.y = H - v.y;
    return v;
}
static void tri(const V &a, const V &b, const V &c) {
    if (lfb_pending) resolve_lfb();
    bool w3 = !(a.q == 1 && b.q == 1 && c.q == 1);
    if (snapping && !w3) return;
    if (w3 != world) {
        flush();
        world = w3;
        dirty = true;
    }
    world_seen |= w3; // flat panels are at depth 1
    if (st.cull) {
        float ar = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (lower_left) ar = -ar;
        if (st.cull == 1 ? ar < 0 : ar > 0) return;
    }
    float lo = std::min({a.x, b.x, c.x}), hi = std::max({a.x, b.x, c.x}), R = wide_ratio;
    bool full = world || (lo <= 0 && hi >= W - 1); // full-screen tints cover the sides too
    if (!full && lo < dot_x - 45 && hi > dot_x + 45 && std::min({a.y, b.y, c.y}) < dot_y &&
        std::max({a.y, b.y, c.y}) > dot_y)
        covered = true;
    V t[] = {a, b, c}; // A shadow is cut at every ground tile, which let dotted lines of light through: let its pieces
                       // overlap by half a pixel; no spot is darkened twice.
    if (world && st.dmode && st.blend[0] == 1 && st.blend[1] == 5 && !(st.constant & 0xffffff) && st.cc.other == 2) {
        float mx = (a.x + b.x + c.x) / 3, my = (a.y + b.y + c.y) / 3;
        for (V &v : t)
            if (float dx = v.x - mx, dy = v.y - my, l = hypotf(dx, dy); l > 0)
                v.x += dx / l * .25f, v.y += dy / l * .25f;
    }
    // ponytail: closed panels wait just off the game's own screen, so flat ones are clamped to it; clip properly if a
    // textured one ever slides
    for (V v : t) {
        v.x = full ? v.x * R : std::clamp(v.x, 0.f, (float)W) + side();
        vb.push_back(v);
    }
    if (vb.size() > 60000) flush();
}
static void line(V a, V b) {
    float dx = b.x - a.x, dy = b.y - a.y, l = hypotf(dx, dy);
    if (l < 1e-3f) {
        dx = 1;
        dy = 0;
        l = 1;
        b.x += 1;
    }
    float nx = -dy / l * .5f, ny = dx / l * .5f;
    V c = a, d = b;
    a.x += nx;
    a.y += ny;
    c.x -= nx;
    c.y -= ny;
    b.x += nx;
    b.y += ny;
    d.x -= nx;
    d.y -= ny;
    u32 s = st.cull;
    st.cull = 0;
    tri(a, b, c);
    tri(c, b, d);
    st.cull = s;
}
static void fan(u32 n, u32 list) {
    V a = vert(list), b = vert(list + 60);
    for (u32 i = 2; i < n; i++) {
        V c = vert(list + 60 * i);
        tri(a, b, c);
        b = c;
    }
}
static void blit(GLuint t, float x, float y, float w, float h, bool flip, float g) {
    glUseProgram(blitp);
    glUniform4f(glGetUniformLocation(blitp, "r"), x, y, w, h);
    glUniform1i(glGetUniformLocation(blitp, "flip"), flip);
    glUniform1f(glGetUniformLocation(blitp, "gamma"), g);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glDepthMask(0);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    dirty = true;
}
float refresh;     // seconds between two pictures on this screen
static u64 period; // the same in nanoseconds, a little short
#if !defined(__APPLE__)
#define X(type, name) PFNGL##type##PROC gl_##name;
GL_NEWER(X)
#undef X
bool load_gl() {
    bool all = true;
#define X(type, name) all &= (gl_##name = (PFNGL##type##PROC)SDL_GL_GetProcAddress("gl" #name)) != nullptr;
    GL_NEWER(X)
#undef X
    return all;
}
#else
bool load_gl() { return true; }
#endif
unsigned screen_fbo() {
#if TARGET_OS_IPHONE
    return (unsigned)SDL_GetNumberProperty(SDL_GetWindowProperties(win),
                                           SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER, 0);
#else
    static bool hidden = getenv("KQ_HIDDEN"); // tests are never seen, and an unseen window need not have a picture:
                                              // they get a canvas of their own
    if (!hidden) return 0;
    static GLuint f, t;
    static int w, h;
    int nw, nh;
    SDL_GetWindowSizeInPixels(win, &nw, &nh);
    if (!f) glGenFramebuffers(1, &f), glGenTextures(1, &t);
    if (nw != w || nh != h) {
        GLint was;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &was);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w = nw, h = nh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, was);
        glBindFramebuffer(GL_FRAMEBUFFER, f);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    }
    return f;
#endif
}
void read_picture(unsigned tex, int w, int h, void *rgba) {
    static GLuint f;
    if (!f) glGenFramebuffers(1, &f);
    GLint was;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &was);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, was);
}
// Saving and entering a world draw everything again after every small step, hundreds of times a second, and wait for the screen each time. That
// took longer than the work: now they do so 30 times a second, and wait for nothing.
static int at_work;
static void work(Ctx *c, void (*f)(Ctx *)) {
    if (!at_work++) SDL_GL_SetSwapInterval(0);
    f(c);
    if (!--at_work) SDL_GL_SetSwapInterval(!skipping);
}
void f_426ee0_game(Ctx *c);
void f_423f10_game(Ctx *c);
void f_423c50_game(Ctx *c);
void f_541780_game(Ctx *c);
void save_game(Ctx *c) { work(c, f_426ee0_game); }
void enter_world(Ctx *c) { work(c, f_423f10_game); }
void begin_world(Ctx *c) { work(c, f_423c50_game); }
void draw_all(Ctx *c) {
    static u64 last;
    if (at_work && SDL_GetTicks() - last < 30) {
        c->r[ESP] += 4;
        return;
    }
    f_541780_game(c);
    last = SDL_GetTicks();
}
static void present(GLuint t, float ratio, bool world = false) {
    int w, h;
    SDL_GetWindowSizeInPixels(win, &w, &h);
    glBindFramebuffer(GL_FRAMEBUFFER, screen_fbo());
    glViewport(0, 0, w, h);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    float a = w / (float)h, sx = a > ratio ? ratio / a : 1, sy = a > ratio ? 1 : a / ratio;
    blit(t, -sx, -sy, 2 * sx, 2 * sy, true, gammav);
    if (world)
        overlay(w, h), dirty = true;
    else if (film)
        film_overlay(w, h);
    if (!shot.empty()) {
        std::vector<u8> p(w * h * 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
        SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, p.data(), w * 4);
        SDL_FlipSurface(s, SDL_FLIP_VERTICAL);
        SDL_SaveBMP(s, shot.c_str());
        SDL_DestroySurface(s);
        logf_("shot %s\n", shot.c_str());
        shot.clear();
    }
    record_frame(w, h);
    {
        Unlocked u;
        SDL_GL_SwapWindow(win); // in a window macOS may not wait for the screen: keep to its rate, just short of it so
                                // as never to miss a beat
        static u64 next;
        static int n;
        refresh = period / .98e9f;
        if (!(n++ % 200)) {
            auto *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
            period = (u64)(.98e9 / SDL_clamp(m && m->refresh_rate > 0 ? m->refresh_rate : 60, 30, 240));
        }
        u64 period = set.original && playing
                         ? (u64)(1e9 / 30)
                         : ::period; // the world of 1998 moves 15 times a second: two pictures for each step
        u64 t = SDL_GetTicksNS();
        if (!skipping && !at_work && t < next && next - t <= period)
            SDL_DelayPrecise(next - t), next += period;
        else
            next = t + period;
    }
}
// While loading, the game redraws its progress bar after every small read in quick succession: show only some of those.
static int late;
static float worst; // for KQ_FPS
static bool loading() {
    static u32 last, quick;
    u32 n = ticks();
    quick = n - last < 12 ? quick + 1 : 0;
    if (quick < 4 || n - last >= 50) {
        last = n;
        return false;
    }
    return shot.empty();
}
void new_texture(GLuint &t);
void show_frame(const void *px, int w, int h, int stride) {
    gl_init();
    static GLuint t;
    new_texture(t);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, stride / 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    swap_red_blue();
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    present(t, w / (float)h);
}

// --- linear frame buffer: the game writes 16-bit pixels; only the ones it changed are drawn back ---

unsigned snapshot; // what the game last copied while playing: the picture for the page that saves
static void read_fb(u16 *d, u32 stride) {
    flush();
    resolve_lfb();
    static GLuint f2, t2;
    if (!f2) glGenFramebuffers(1, &f2);
    if (!t2) glGenTextures(1, &t2);
    glBindTexture(GL_TEXTURE_2D, t2);
    for (auto f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f2);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t2, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    int m = lround(side() * RH / H);
    glBlitFramebuffer(m, 0, RW - m, RH, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, f2);
    std::vector<u32> p(W * H);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
    if (playing) std::swap(t2, snapshot);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    dirty = true;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            u32 c = p[y * W + x];
            d[y * stride + x] = (c & 0xf8) << 8 | (c >> 5 & 0x7e0) | (c >> 19 & 31);
        }
}
// New pixels always go into a new texture. In the old one the whole game would wait until the graphics chip is done with it: loading a world
// did that at every step of its progress bar.
void new_texture(GLuint &t) {
    if (t) glDeleteTextures(1, &t);
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
}
static void draw_pixels(int x, int y, int w, int h, const std::vector<u32> &p) {
    flush();
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, RW, RH);
    new_texture(lfbtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    float fw = W * wide_ratio;
    blit(lfbtex, (x + lfb_dx + side()) * 2.f / fw - 1, (y + lfb_dy) * 2.f / H - 1, w * 2.f / fw, h * 2.f / H, false, 1);
}
static u32 px16(u32 mode, u16 v) {
    u8 b[2] = {(u8)v, (u8)(v >> 8)};
    return expand(mode == 0 ? 10 : 11, b) | 0xff000000;
}

// Write locks hand out a buffer filled with one marker colour; whatever differs was drawn by the game. Consecutive
// locks share the buffer, and it is copied to the screen once, before anything else is drawn or read.
static bool grab;
static float grab_x,
    grab_y; // the game's pointer is kept apart, and laid over the finished picture by overlay() in menu.cpp
static void resolve_lfb() {
    if (!lfb_pending) return;
    lfb_pending = false;
    if (snapping) return;
    const u16 *n = (u16 *)&M8(lfb);
    int x0 = W, x1 = 0, y0 = H, y1 = 0;
    for (int y = 0; y < H; y++) {
        const u16 *r = n + y * 1024;
        int a = 0, b = W;
        while (a < W && r[a] == MARK) a++;
        if (a == W) continue;
        while (r[b - 1] == MARK) b--;
        x0 = std::min(x0, a);
        x1 = std::max(x1, b);
        y0 = std::min(y0, y);
        y1 = y + 1;
    }
    if (x1 <= x0) return;
    int w = x1 - x0, h = y1 - y0;
    std::vector<u32> p(w * h);
    {
        const u16 *r = n + (int)dot_y * 1024 + (int)dot_x;
        if (r[-45] != MARK && r[0] != MARK && r[45] != MARK) covered = true;
    } // wider than the cursor
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            u16 v = n[(y + y0) * 1024 + x + x0];
            if (v != MARK) p[y * w + x] = px16(lfb_mode, v);
        }
    if (grab) return pointer_picture(p.data(), w, h, x0 - grab_x, y0 - grab_y);
    draw_pixels(x0, y0, w, h, p);
}

// The game leaves out the strips under its inventory bars, which would leave holes beside them on a wide screen: draw
// the world from top to bottom, but not over the bars, which are only redrawn when they change. Where they are is asked
// of the game's own page: it tells the camera late, and at a hitch not at all.
static void bars() {
    int high = 0, low = H;
    bars_at(high, low);
    if (bar_top != low || bar_bottom != high) {
        flush();
        bar_top = low;
        bar_bottom = high;
        dirty = true;
    }
}
void camera_rect(u32 r) { // left, top, right, bottom, screen width, screen height
    bars();
    if ((!set.original || snapping) && M32(r) == 0) {
        M32(r + 4) = 0;
        M32(r + 12) = M32(r + 20);
    }
}
unsigned game_picture(float *s, int *w, int *h) {
    *s = side();
    if (w) *w = RW, *h = RH;
    return ctex;
}
static void clear_sides() { // menus: no leftovers of the world beside them
    int m = lround(side() * RH / H);
    if (!m) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glEnable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 1);
    glScissor(0, 0, m, RH);
    glClear(GL_COLOR_BUFFER_BIT);
    glScissor(RW - m, 0, m, RH);
    glClear(GL_COLOR_BUFFER_BIT);
    dirty = true;
}
// The game would clip its cursor at the edge of its own screen: beside it, let it draw the cursor in the middle and
// move the result.
void f_567430_game(Ctx *c);
static void draw_dot() { // a round dot in a dark ring, from cleared rows
    if (dot < 0 || touch) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glEnable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 0);
    static const float col[][3] = {{.75f, .75f, .72f}, {1, .82f, .3f}, {1, .25f, .2f}};
    float px = RH / 480.f, x = RW * .5f, y = RH - dot_y * px;
    for (int ring = 1; ring >= 0; ring--) {
        float r = (dot ? 4.5f : 3.f) * px / 2 + ring * px * .8f;
        glClearColor(ring ? 0 : col[dot][0], ring ? 0 : col[dot][1], ring ? 0 : col[dot][2], 1);
        for (int i = (int)-r; i <= (int)r; i++) {
            int w = (int)sqrtf(r * r - i * i);
            glScissor((int)x - w, (int)y + i, 2 * w + 1, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
    dirty = true;
}
extern bool filming;
void draw_cursor(Ctx *c) {
    u32 o = M32(c->r[ECX] + 0x78);
    if (filming) {
        u32 me = c->r[ECX], wait = M32(me + 0x80);
        M32(me + 0x78) = M32(me + 0x80) = 0;
        f_567430_game(c);
        M32(me + 0x78) = o;
        M32(me + 0x80) = wait;
        return;
    }
    u32 is = M32(c->r[ECX] + 0x7c);
    holding = playing && !M32(c->r[ECX] + 0x80) && is > 0x250 && is < 0x1000 &&
              is != 0x3fd; // 80: please wait; the number of its picture: 249 to 24c are the arrow and the weapons, 3fd
                           // the arrow of the menus
    bool own = (touch || (playing && !set.original)) && !snapping;
    if (!o || (!own && !looking && (int)cursor_x == (int)cx)) return f_567430_game(c);
    flush();
    resolve_lfb();
    u32 p = M32(o + 0x14), save[2][4];
    memcpy(save[0], S(o + 4), 16);
    memcpy(save[1], S(p + 0x38), 16); // its place as floats, and in pixels
    int dx = 300 - (s32)save[1][0], dy = 200 - (s32)save[1][1];
    for (int i = 0; i < 4; i++) {
        F32(o + 4 + 4 * i) += i & 1 ? dy : dx;
        M32(p + 0x38 + 4 * i) += i & 1 ? dy : dx;
    }
    f_567430_game(c);
    flush();
    lfb_dx = looking ? 9999 : cursor_x - cx - dx;
    lfb_dy = cursor_y - cy - dy;
    grab = own;
    grab_x = cx + dx;
    grab_y = cy + dy;
    resolve_lfb();
    grab = false;
    lfb_dx = lfb_dy = 0;
    memcpy(S(o + 4), save[0], 16);
    memcpy(S(p + 0x38), save[1], 16);
}
static void hwconfig(u32 p) {
    memset(S(p), 0, 40);
    M32(p) = 1;
    M32(p + 4) = 0;
    M32(p + 8) = 4;
    M32(p + 12) = 2;
    M32(p + 16) = 2;
    M32(p + 20) = 0;
    for (int i = 0; i < 2; i++) {
        M32(p + 24 + i * 8) = 1;
        M32(p + 28 + i * 8) = 4;
    }
}

template <class R, class... A> constexpr int argsize(R (*)(A...)) { return (0 + ... + (int)sizeof(A)); }
void init_glide() {
#define G(n, bytes, ...)                                                                                               \
    do {                                                                                                               \
        static_assert(argsize(+[] __VA_ARGS__) == bytes);                                                              \
        STD("_" n "@" #bytes, __VA_ARGS__);                                                                            \
    } while (0)
    G("grGlideInit", 0, (){});
    G("grGlideShutdown", 0, (){});
    G("grGlideGetVersion", 4, (u32 p) { strcpy(S(p), "Glide Version 2.43"); });
    G("grGlideShamelessPlug", 4, (u32){});
    G("grErrorSetCallback", 4, (u32){});
    G("grSplash", 20, (u32, u32, u32, u32, u32){});
    G(
        "grGlideGetState", 4, (u32 p) {
            static std::vector<State> v;
            v.push_back(st);
            M32(p) = 0;
            static_assert(sizeof(State) <= 312);
            memcpy(S(p), &st, sizeof st);
            v.clear();
        });
    G(
        "grGlideSetState", 4, (u32 p) {
            flush();
            memcpy(&st, S(p), sizeof st);
            dirty = true;
        });
    G(
        "grSstQueryBoards", 4, (u32 p)->u32 {
            M32(p) = 1;
            return 1;
        });
    G(
        "grSstQueryHardware", 4, (u32 p)->u32 {
            hwconfig(p);
            return 1;
        });
    G("grSstSelect", 4, (u32){});
    G("grSstControl", 4, (u32)->u32 { return 1; });
    G(
        "grSstWinOpen", 28, (u32 w, u32 res, u32 ref, u32 cf, u32 org, u32 nc, u32 na)->u32 {
            static const int r[][2] = {{320, 200},  {320, 240},   {400, 256},   {512, 384}, {640, 200}, {640, 350},
                                       {640, 400},  {640, 480},   {800, 600},   {960, 720}, {856, 480}, {512, 256},
                                       {1024, 768}, {1280, 1024}, {1600, 1200}, {400, 300}};
            logf_("Glide: open mode %d color format %d origin %d buffers %d/%d\n", res, cf, org, nc, na);
            if (res < 16) W = r[res][0], H = r[res][1];
            colfmt = cf;
            lower_left = org == 1;
            st = State();
            st.clip[2] = W;
            st.clip[3] = H;
            dirty = true;
            gl_init();
            target_size();
            return 1;
        });
    G("grSstWinClose", 0, () { vb.clear(); });
    G("grSstIdle", 0, (){});
    G("grSstIsBusy", 0, ()->u32 { return 0; });
    G(
        "grSstOrigin", 4, (u32 o) {
            flush();
            lower_left = o == 1;
        });
    G("grSstScreenWidth", 0, ()->u32 { return W; });
    G("grSstScreenHeight", 0, ()->u32 { return H; });
    G("grSstStatus", 0, ()->u32 { return 0x0FFFF03F; });
    G("grSstVRetraceOn", 0, ()->u32 { return 1; });
    G("grSstVideoLine", 0, ()->u32 { return 0; });
    G("grSstPerfStats", 4, (u32 p) { memset(S(p), 0, 20); });
    G("grSstResetPerfStats", 0, (){});
    G("grTriStats", 8, (u32 a, u32 b) { M32(a) = M32(b) = 0; });
    G("grResetTriStats", 0, (){});
    G("grBufferNumPending", 0, ()->u32 { return 0; });
    G("grCheckForRoom", 4, (u32){});
    G(
        "grHints", 8, (u32 t, u32 m) {
            if (t == 0) {
                SET(st.stw_w0, !(m & 2));
                SET(st.stw_w1, !(m & 8));
            }
        });
    G("grRenderBuffer", 4, (u32){});
    G(
        "grBufferSwap", 4, (u32) {
            flush();
            resolve_lfb();
            shadow_mark = shadow_mark % 255 + 1;
            dirty = true;
            if (!world_seen) clear_sides();
            playing = world_seen;
            world_seen = false;
            {
                static u64 was;
                u64 n = SDL_GetTicksNS();
                float ms = (n - was) / 1e6f;
                was = n;
                late += ms > 10;
                worst = SDL_max(worst, ms);
            }
            bars();
            box_open = covered;
            covered = false;
            modern_swap();
            touch_frame();
            bool snap = preview_step();
            if (snap)
                dirty = true;
            else
                draw_dot();
            static u64 shown, pause = 40;
            bool skip = skip_frame();
            menu_look();
            bool busy = loading_look();
            if (snap) {
            } else if (menu_open) {
                int w, h;
                SDL_GetWindowSizeInPixels(win, &w, &h);
                GLuint t = menu_draw(w, h);
                dirty = true;
                present(t, w / (float)h);
            } else if (skip || (busy && shot.empty()) ? SDL_GetTicks() - shown > pause : playing || !loading()) {
                u64 from = SDL_GetTicks();
                if (busy) {
                    int w, h;
                    SDL_GetWindowSizeInPixels(win, &w, &h);
                    GLuint t = menu_draw(w, h);
                    dirty = true;
                    present(t, w / (float)h);
                } else
                    present(ctex, RW / (float)RH, playing);
                shown = SDL_GetTicks();
                pause = SDL_max(40, 4 * (shown - from)); // where drawing is slow, loading should not wait for it
            }
            if (getenv("KQ_INPUT")) script_input();
            if (++frames % 16 == 0) sweep();
            target_size();
            if (preview_restore()) dirty = true;
            static u64 t0 = SDL_GetTicks(), f0;
            if (SDL_GetTicks() - t0 >= 5000) {
                if (getenv("KQ_FPS"))
                    logf_("%.1f fps, %d over 10 ms, worst %.1f\n", (frames - f0) * 1000.0 / (SDL_GetTicks() - t0), late,
                          worst);
                late = 0, worst = 0;
                t0 = SDL_GetTicks();
                f0 = frames;
            }
        });
    G(
        "grBufferClear", 12, (u32 c, u32 a, u32 d) {
            flush();
            resolve_lfb();
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            scissor();
            float k[4];
            rgba(c, k);
            glClearColor(k[0], k[1], k[2], (a & 255) / 255.f);
            glColorMask(st.cmask, st.cmask, st.cmask, st.amask);
            glDepthMask(st.dmask != 0);
            glClearDepth((d & 0xffff) / 65535.0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            dirty = true;
        });
    // state
    G(
        "grColorCombine", 20, (u32 f, u32 k, u32 l, u32 o, u32 i) {
            u32 v[] = {f, k, l, o, i};
            if (memcmp(v, &st.cc, 20)) {
                flush();
                memcpy(&st.cc, v, 20);
                dirty = true;
            }
        });
    G(
        "grAlphaCombine", 20, (u32 f, u32 k, u32 l, u32 o, u32 i) {
            u32 v[] = {f, k, l, o, i};
            if (memcmp(v, &st.ac, 20)) {
                flush();
                memcpy(&st.ac, v, 20);
                dirty = true;
            }
        });
    G(
        "grTexCombine", 28, (u32 t, u32 f, u32 k, u32 af, u32 ak, u32 i, u32 ai) {
            u32 v[] = {f, k, af, ak, i, ai};
            if (memcmp(v, st.tc[t & 1], 24)) {
                flush();
                memcpy(st.tc[t & 1], v, 24);
                dirty = true;
            }
        });
    static auto texfn = [](u32 t, u32 f) {
        static const u32 m[][2] = {{0, 0}, {1, 0}, {3, 8}, {4, 8}, {3, 1}, {6, 8}, {7, 4}, {7, 5}, {7, 5}};
        if (f > 8) return;
        u32 v[] = {m[f][0], m[f][1], m[f][0], m[f][1], 0, 0};
        if (memcmp(v, st.tc[t & 1], 24)) {
            flush();
            memcpy(st.tc[t & 1], v, 24);
            dirty = true;
        }
    };
    G("grTexCombineFunction", 8, (u32 t, u32 f) { texfn(t, f); });
    G("guTexCombineFunction", 8, (u32 t, u32 f) { texfn(t, f); });
    G(
        "grAlphaBlendFunction", 16, (u32 a, u32 b, u32 c, u32 d) {
            u32 v[] = {a, b, c, d};
            if (memcmp(v, st.blend, 16)) {
                flush();
                memcpy(st.blend, v, 16);
                dirty = true;
            }
        });
    G("grAlphaTestFunction", 4, (u32 f) { SET(st.atest, f); });
    G("grAlphaTestReferenceValue", 4, (u32 v) { SET(st.aref, v & 255); });
    G("grAlphaControlsITRGBLighting", 4, (u32){});
    G("grChromakeyMode", 4, (u32 m) { SET(st.chroma, m); });
    G("grChromakeyValue", 4, (u32 v) { SET(st.ckey, v); });
    G("grConstantColorValue", 4, (u32 v) { SET(st.constant, v); });
    G(
        "grConstantColorValue4", 16, (float a, float r, float g, float b) {
            u32 A = (u32)a & 255, R = (u32)r & 255, GG = (u32)g & 255, B = (u32)b & 255;
            u32 v = colfmt == 0   ? A << 24 | R << 16 | GG << 8 | B
                    : colfmt == 1 ? A << 24 | B << 16 | GG << 8 | R
                    : colfmt == 2 ? R << 24 | GG << 16 | B << 8 | A
                                  : B << 24 | GG << 16 | R << 8 | A;
            SET(st.constant, v);
        });
    G(
        "grClipWindow", 16, (u32 a, u32 b, u32 c, u32 d) {
            if (lower_left) {
                u32 t = H - d;
                d = H - b;
                b = t;
            }
            u32 v[] = {a, b, c, d};
            if (memcmp(v, st.clip, 16)) {
                flush();
                memcpy(st.clip, v, 16);
                dirty = true;
            }
        });
    G(
        "grColorMask", 8, (u32 c, u32 a) {
            SET(st.cmask, c);
            SET(st.amask, a);
        });
    G("grCullMode", 4, (u32 m) { st.cull = m; });
    G("grDepthBiasLevel", 4, (u32 v) { SET(st.dbias, (s32)(s16)v); });
    G("grDepthBufferFunction", 4, (u32 f) { SET(st.dfunc, f); });
    G("grDepthBufferMode", 4, (u32 m) { SET(st.dmode, m); });
    G("grDepthMask", 4, (u32 m) { SET(st.dmask, m); });
    G(
        "grDisableAllEffects", 0, () {
            SET(st.atest, 7u);
            SET(st.chroma, 0u);
            SET(st.dmode, 0u);
            SET(st.fog, 0u);
        });
    G("grDitherMode", 4, (u32){});
    G("grFogMode", 4, (u32 m) { SET(st.fog, m); });
    G("grFogColorValue", 4, (u32 v) { SET(st.fogc, v); });
    G(
        "grFogTable", 4, (u32 p) {
            flush();
            for (int i = 0; i < 64; i++) fogt[i] = M8(p + i) / 255.f;
            dirty = true;
        });
    G(
        "grGammaCorrectionValue", 4, (float g) {
            logf_("gamma %g\n", g);
            gammav = g > .1f ? g : 1;
        });
    // textures
    G("grTexMinAddress", 4, (u32)->u32 { return 0; });
    G("grTexMaxAddress", 4, (u32)->u32 { return TMEM - 8; });
    G("grTexCalcMemRequired", 16, (u32 s, u32 l, u32 a, u32 f)->u32 { return mip_size(s, l, a, f); });
    G(
        "grTexTextureMemRequired", 8,
        (u32, u32 i)->u32 { return mip_size(M32(i), M32(i + 4), M32(i + 8), M32(i + 12)); });
    G(
        "grTexClampMode", 12, (u32 t, u32 a, u32 b) {
            SET(st.clamp_s[t & 1], a);
            SET(st.clamp_t[t & 1], b);
        });
    G(
        "grTexFilterMode", 12, (u32 t, u32 a, u32 b) {
            SET(st.minf[t & 1], a);
            SET(st.magf[t & 1], b);
        });
    G("grTexMipMapMode", 12, (u32 t, u32 m, u32) { SET(st.mip[t & 1], m); });
    G("grTexLodBiasValue", 8, (u32 t, float b) { SET(st.bias[t & 1], b); });
    G("grTexDetailControl", 16, (u32, u32, u32, float){});
    G("grTexNCCTable", 8, (u32, u32){});
    G("grTexMultibase", 8, (u32, u32){});
    G(
        "grTexSource", 16, (u32 t, u32 a, u32, u32 i) {
            TexInfo n{M32(i), M32(i + 4), M32(i + 8), M32(i + 12), a};
            if (memcmp(&n, &st.tex[t & 1], sizeof n)) {
                flush();
                st.tex[t & 1] = n;
                dirty = true;
            }
        });
    static auto down = [](u32 t, u32 a, const u8 *d, u32 n) {
        t &= 1;
        if (a + n > TMEM || !memcmp(&tmem[t][a], d, n)) return;
        flush();
        memcpy(&tmem[t][a], d, n);
        invalidate(t, a, a + n);
        dirty = true;
    };
    G(
        "grTexDownloadMipMap", 16, (u32 t, u32 a, u32, u32 i) {
            u32 n = 0;
            for (u32 l = M32(i + 4); l <= M32(i); l++) n += level_size(l, M32(i + 8), M32(i + 12));
            down(t, a, &M8(M32(i + 16)), n);
        });
    G(
        "grTexDownloadMipMapLevel", 32, (u32 t, u32 a, u32 l, u32 lg, u32 as, u32 f, u32, u32 d) {
            for (u32 k = lg; k < l; k++) a += level_size(k, as, f);
            down(t, a, &M8(d), level_size(l, as, f));
        });
    G(
        "grTexDownloadMipMapLevelPartial", 40, (u32 t, u32 a, u32 l, u32 lg, u32 as, u32 f, u32, u32 d, u32 s, u32 e) {
            for (u32 k = lg; k < l; k++) a += level_size(k, as, f);
            u32 w, h;
            dims(l, as, w, h);
            w *= bpp(f);
            down(t, a + s * w, &M8(d), (e - s + 1) * w);
        });
    static auto table = [](u32 k, u32 d, u32 s, u32 e) {
        if (k != 2 || e > 255 || !memcmp(pal + s, &M8(d), (e - s + 1) * 4)) return;
        flush();
        memcpy(pal + s, &M8(d), (e - s + 1) * 4);
        u32 h = 2166136261u;
        for (u32 v : pal) h = (h ^ (v & 0xffffff)) * 16777619u, h ^= h >> 15;
        pal_hash = h | 1;
        dirty = true;
        if (getenv("KQ_DUMP")) {
            u32 t = 0;
            for (u32 v : pal) t += (v >> 16 & 255) + (v >> 8 & 255) + (v & 255);
            logf_("palette %x sum %u at %u from %x\n", pal_hash, t, ticks(), M32(cur->r[ESP]));
        }
    };
    G("grTexDownloadTable", 12, (u32, u32 k, u32 d) { table(k, d, 0, 255); });
    G("grTexDownloadTablePartial", 20, (u32, u32 k, u32 d, u32 s, u32 e) { table(k, d, s, e); });
    // drawing
    G("grDrawTriangle", 12, (u32 a, u32 b, u32 c) { tri(vert(a), vert(b), vert(c)); });
    G("grAADrawTriangle", 24, (u32 a, u32 b, u32 c, u32, u32, u32) { tri(vert(a), vert(b), vert(c)); });
    static auto poly = [](u32 n, u32 ix, u32 v) {
        if (n < 3) return;
        V a = vert(v + 60 * M32(ix)), b = vert(v + 60 * M32(ix + 4));
        for (u32 i = 2; i < n; i++) {
            V c = vert(v + 60 * M32(ix + 4 * i));
            tri(a, b, c);
            b = c;
        }
    };
    G("grDrawPolygon", 12, (u32 n, u32 i, u32 v) { poly(n, i, v); });
    G("grDrawPlanarPolygon", 12, (u32 n, u32 i, u32 v) { poly(n, i, v); });
    G("grAADrawPolygon", 12, (u32 n, u32 i, u32 v) { poly(n, i, v); });
    G(
        "grDrawPolygonVertexList", 8, (u32 n, u32 v) {
            if (n > 2) fan(n, v);
        });
    G(
        "grDrawPlanarPolygonVertexList", 8, (u32 n, u32 v) {
            if (n > 2) fan(n, v);
        });
    G(
        "grAADrawPolygonVertexList", 8, (u32 n, u32 v) {
            if (n > 2) fan(n, v);
        });
    G("grDrawLine", 8, (u32 a, u32 b) { line(vert(a), vert(b)); });
    G("grAADrawLine", 8, (u32 a, u32 b) { line(vert(a), vert(b)); });
    G(
        "grDrawPoint", 4, (u32 a) {
            V v = vert(a), w = v;
            w.x += 1;
            line(v, w);
        });
    G(
        "grAADrawPoint", 4, (u32 a) {
            V v = vert(a), w = v;
            w.x += 1;
            line(v, w);
        });
    // frame buffer access
    G("grLfbConstantAlpha", 4, (u32){});
    G("grLfbConstantDepth", 4, (u32){});
    G("grLfbWriteColorFormat", 4, (u32){});
    G("grLfbWriteColorSwizzle", 8, (u32, u32){});
    G(
        "grLfbLock", 24, (u32 type, u32, u32 mode, u32 org, u32, u32 info)->u32 {
            if (!lfb) lfb = gmalloc(2048 * 1200);
            mode = mode == 0xff ? 0 : mode;
            u16 *p = (u16 *)&M8(lfb);
            if (!(type & 1))
                read_fb(p, 1024);
            else {
                flush();
                if (lfb_pending && mode != lfb_mode) resolve_lfb();
                if (!lfb_pending) std::fill(p, p + 1024 * H, MARK);
                lfb_pending = true;
            }
            lfb_mode = mode;
            M32(info + 4) = lfb;
            M32(info + 8) = 2048;
            M32(info + 12) = lfb_mode;
            M32(info + 16) = org;
            return 1;
        });
    G("grLfbUnlock", 8, (u32, u32)->u32 { return 1; });
    G(
        "grLfbWriteRegion", 32, (u32, u32 x, u32 y, u32 f, u32 w, u32 h, u32 stride, u32 d)->u32 {
            std::vector<u32> p(w * h);
            for (u32 j = 0; j < h; j++)
                for (u32 i = 0; i < w; i++) p[j * w + i] = px16(f, M16(d + j * stride + i * 2));
            resolve_lfb();
            draw_pixels(x, y, w, h, p);
            return 1;
        });
    G(
        "grLfbReadRegion", 28, (u32, u32 x, u32 y, u32 w, u32 h, u32 stride, u32 d)->u32 {
            std::vector<u16> t(W * H);
            read_fb(t.data(), W);
            for (u32 j = 0; j < h && y + j < (u32)H; j++)
                for (u32 i = 0; i < w && x + i < (u32)W; i++) M16(d + j * stride + i * 2) = t[(y + j) * W + x + i];
            return 1;
        });
}
