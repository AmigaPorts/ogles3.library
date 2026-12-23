/*
 * m8_blit: glBlitFramebuffer drawn by the GPU against the CPU's own blits.
 * The same random blits run in two contexts, the second made with
 * ENV:OGLES3/Probe "K" (blits and glCopyTex* through the CPU), and what
 * each left in the draw framebuffer is compared: formats, textures, their
 * mip levels, renderbuffers, layers, the default framebuffer, two draw
 * buffers, flips, scales, rectangles beyond the framebuffers, scissor
 * boxes, 4x renderbuffers resolved, depth and stencil.
 *   usage: m8_blit [SEED=n] [N=n] [CASE=n]
 * CASE prints one case's pixels that differ.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/memory.h>
#include <dos/var.h>
#include <graphics/gfx.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/ogles3.h>
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>

#define W 100
#define H 90
#define MAXN 400

struct GfxBase *GfxBase;
static ULONG seed0 = 1, seed;

static ULONG rnd(ULONG n) /* 0 .. n - 1 */
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (seed >> 4) % n;
}
static int range(int a, int b) /* a .. b */
{
    return a + (int)rnd((ULONG)(b - a + 1));
}

/* tol: what a channel may differ by, of 255 (filtered: twice; floats: 1/1000 of it) */
static const struct fmt { GLenum f; const char *name; UBYTE flt, tol; } fmts[] = {
    {GL_RGBA8, "RGBA8", 0, 1}, {GL_RGB8, "RGB8", 0, 1}, {GL_RGB565, "RGB565", 0, 9}, {GL_RGBA4, "RGBA4", 0, 17},
    {GL_RGB5_A1, "RGB5_A1", 0, 9}, {GL_RGB10_A2, "RGB10_A2", 0, 1}, {GL_SRGB8_ALPHA8, "SRGB8_ALPHA8", 0, 2},
    {GL_R8, "R8", 0, 1}, {GL_RG8, "RG8", 0, 1}, {GL_RGBA16F, "RGBA16F", 1, 2}, {GL_R11F_G11F_B10F, "R11F", 1, 8},
    {GL_R16F, "R16F", 1, 2}, {GL_RGBA32F, "RGBA32F", 1, 2},
};
#define NFMT ((int)(sizeof(fmts) / sizeof(fmts[0])))
static const char *kinds[] = {"texture", "level 1", "renderbuffer", "layer", "4x", "default"};
enum { TEX, LEVEL1, RB, LAYER, MS, DEF };

struct result { char what[170]; UBYTE *px; ULONG bytes; int w, h, flt, filt; GLenum f; int tol; GLint q[8]; };
static struct result res[2][MAXN];

static const char *vs = "#version 300 es\nlayout(location = 0) in vec4 p; void main() { gl_Position = p; }\n";
static const char *fs = "#version 300 es\nprecision highp float; precision highp int; uniform int s; layout(location = 0) out vec4 o;\n"
                        "layout(location = 1) out vec4 o1; void main() {\n"
                        "uint h = uint(gl_FragCoord.x) * 73856093u ^ uint(gl_FragCoord.y) * 19349663u ^ uint(s);\n"
                        "h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;\n"
                        "o = vec4(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u, h >> 24) / 255.0; o1 = o.wzyx; }\n";
static GLuint prog;
static GLint loc_s;

static int program(void)
{
    GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER);
    GLint ok = 0;
    prog = glCreateProgram();
    glShaderSource(v, 1, &vs, 0);
    glShaderSource(f, 1, &fs, 0);
    glCompileShader(v);
    glCompileShader(f);
    glAttachShader(prog, v);
    glAttachShader(prog, f);
    glLinkProgram(prog);
    glDeleteShader(v);
    glDeleteShader(f);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    loc_s = glGetUniformLocation(prog, "s");
    return ok;
}

struct img { GLuint fb, tex[2], rb[2], zs; int kind, fmt, w, h, two; };

static void one(struct img *m, int k, GLenum f)
{
    GLenum at = GL_COLOR_ATTACHMENT0 + k;
    if (m->kind == RB || m->kind == MS) {
        glGenRenderbuffers(1, &m->rb[k]);
        glBindRenderbuffer(GL_RENDERBUFFER, m->rb[k]);
        if (m->kind == MS)
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, f, m->w, m->h);
        else
            glRenderbufferStorage(GL_RENDERBUFFER, f, m->w, m->h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, at, GL_RENDERBUFFER, m->rb[k]);
        return;
    }
    glGenTextures(1, &m->tex[k]);
    if (m->kind == LAYER) {
        glBindTexture(GL_TEXTURE_2D_ARRAY, m->tex[k]);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, f, m->w, m->h, 3);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, at, m->tex[k], 0, 2);
    } else {
        int l = m->kind == LEVEL1;
        glBindTexture(GL_TEXTURE_2D, m->tex[k]);
        glTexStorage2D(GL_TEXTURE_2D, 1 + l, f, m->w << l, m->h << l);
        /* parameters a blit must not follow */
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glFramebufferTexture2D(GL_FRAMEBUFFER, at, GL_TEXTURE_2D, m->tex[k], l);
    }
}

static int make(struct img *m, int kind, int fmt, int two, GLenum zs)
{
    static const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    memset(m, 0, sizeof(*m));
    m->kind = kind;
    m->fmt = fmt;
    m->two = two;
    m->w = kind == DEF ? W : range(1, 90);
    m->h = kind == DEF ? H : range(1, 90);
    if (kind == DEF)
        return 1;
    glGenFramebuffers(1, &m->fb);
    glBindFramebuffer(GL_FRAMEBUFFER, m->fb);
    one(m, 0, fmts[fmt].f);
    if (two)
        one(m, 1, GL_RGBA8);
    if (zs) {
        glGenRenderbuffers(1, &m->zs);
        glBindRenderbuffer(GL_RENDERBUFFER, m->zs);
        if (kind == MS)
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, zs, m->w, m->h);
        else
            glRenderbufferStorage(GL_RENDERBUFFER, zs, m->w, m->h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, zs == GL_DEPTH24_STENCIL8 || zs == GL_DEPTH32F_STENCIL8 ? GL_DEPTH_STENCIL_ATTACHMENT
                                                  : GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m->zs);
    }
    glDrawBuffers(two ? 2 : 1, both);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

static void gone(struct img *m)
{
    glDeleteFramebuffers(1, &m->fb);
    glDeleteTextures(2, m->tex);
    glDeleteRenderbuffers(2, m->rb);
    glDeleteRenderbuffers(1, &m->zs);
}

/* Noise over all of m, then some triangles of other noise (4x: with edges) */
static void noise(struct img *m, int zs)
{
    static GLfloat v[18];
    int k, i;
    glBindFramebuffer(GL_FRAMEBUFFER, m->fb);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, m->w, m->h);
    glClearDepthf((GLfloat)rnd(1024) / 1024.0f);
    glClearStencil((GLint)rnd(256));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (zs) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_ALWAYS);
        glEnable(GL_STENCIL_TEST);
    }
    for (k = 0; k < (zs || m->kind == MS ? 6 : 2); k++) {
        for (i = 0; i < 9; i++)
            v[i] = i % 3 == 2 && !zs ? 0.0f : (GLfloat)((int)rnd(2001) - 1000) / 1000.0f;
        if (!k) {
            v[0] = v[1] = v[4] = v[6] = -1.0f;
            v[3] = v[7] = 3.0f;
        }
        glStencilFunc(GL_ALWAYS, (GLint)rnd(256), 255);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        glUniform1i(loc_s, (GLint)rnd(0x7fffffff));
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, v);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
}

static void keep(int run, int i, struct img *m, int fmt, int filt)
{
    struct result *r = &res[run][i];
    r->w = m->w;
    r->h = m->h;
    r->flt = fmts[fmt].flt;
    r->tol = fmts[fmt].tol;
    r->filt = filt;
    r->f = fmts[fmt].f;
    r->bytes = (ULONG)m->w * m->h * (r->flt ? 16 : 4);
    if (!(r->px = AllocVec(r->bytes, MEMF_ANY | MEMF_CLEAR)))
        return;
    glReadPixels(0, 0, m->w, m->h, GL_RGBA, r->flt ? GL_FLOAT : GL_UNSIGNED_BYTE, r->px);
}

/* Depth and stencil made visible: a slope of depths drawn where it is
 * nearer, then a colour for each stencil bit */
static void show_zs(struct img *m)
{
    static const GLfloat slope[9] = {-1, -1, -1, 3, -1, 3, -1, 3, 1};
    int k;
    glBindFramebuffer(GL_FRAMEBUFFER, m->fb);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, slope);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE);
    glUniform1i(loc_s, 12345);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_STENCIL_TEST);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_CONSTANT_COLOR, GL_ONE);
    for (k = 0; k < 8; k++) {
        GLfloat b = (GLfloat)(1 << (k & 3)) / 16.0f;
        glStencilFunc(GL_EQUAL, 255, 1 << k);
        glBlendColor(0, k < 4 ? b : 0, k < 4 ? 0 : b, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

static void blits(int run, int n)
{
    static const GLenum zsf[4] = {GL_DEPTH_COMPONENT16, GL_DEPTH24_STENCIL8, GL_DEPTH_COMPONENT32F, GL_DEPTH32F_STENCIL8};
    int i;
    for (i = 0; i < n; i++) {
        struct img s, d;
        struct result *r = &res[run][i];
        GLint q[8], t;
        GLenum err, zs = 0;
        GLbitfield mask = GL_COLOR_BUFFER_BIT;
        int sk, dk, sf, df, linear, two, k, same, sc[4] = {0, 0, 0, 0}, scis;
        seed = seed0 * 7919UL + (ULONG)i * 2654435UL + 1;
        for (k = 0; k < 5; k++)
            rnd(2);
        sk = (int)rnd(6);
        dk = (int)rnd(5);
        dk = dk == MS ? DEF : dk;
        sf = (int)rnd(NFMT);
        df = rnd(3) ? (int)rnd(NFMT) : sf;
        two = dk != DEF && !rnd(5);
        linear = !rnd(3);
        if (sk == MS || dk == DEF || sk == DEF) {
            if (sk == DEF)
                sf = 0;
            if (dk == DEF)
                df = 0;
            if (sk == MS) {
                df = sf = dk == DEF ? 0 : sf;
                two = 0;
            }
        }
        if (!rnd(4) && sk != DEF && dk != DEF) {
            zs = zsf[rnd(4)];
            mask = (rnd(2) ? GL_COLOR_BUFFER_BIT : 0) | GL_DEPTH_BUFFER_BIT |
                   (zs == GL_DEPTH24_STENCIL8 || zs == GL_DEPTH32F_STENCIL8 ? (rnd(3) ? GL_STENCIL_BUFFER_BIT : 0) : 0);
            linear = 0;
            df = sf = 0;
            two = 0;
        }
        if (!make(&s, sk, sf, 0, zs) || !make(&d, dk, df, two, zs)) {
            sprintf(r->what, "%d: %s %s to %s %s: incomplete", i, fmts[sf].name, kinds[sk], fmts[df].name, kinds[dk]);
            gone(&s);
            gone(&d);
            continue;
        }
        if (sk == DEF && dk == DEF) {
            noise(&s, 0);
        } else {
            noise(&s, zs != 0);
            noise(&d, zs != 0);
        }
        /* the rectangles: x0 y0 x1 y1 of the source, of the destination */
        same = (int)rnd(3);
        for (k = 0; k < 2; k++) {
            int sn = k ? s.h : s.w, dn = k ? d.h : d.w;
            if (linear) { /* all of the source: outside it both clamp alike */
                q[k] = 0;
                q[2 + k] = sn;
            } else {
                q[k] = range(-10, sn - 1);
                q[2 + k] = range(q[k] + 1, sn + 10);
                if (sk == DEF && dk == DEF) { /* halves that do not overlap */
                    q[0] = range(0, 40);
                    q[2] = range(q[0] + 1, W / 2);
                    if (k)
                        q[1] = range(0, 40), q[3] = range(q[1] + 1, H);
                }
            }
            q[4 + k] = range(-10, dn - 1);
            q[6 + k] = range(q[4 + k] + 1, dn + 30);
            if (same)
                q[6 + k] = q[4 + k] + (q[2 + k] - q[k]);
            if (sk == DEF && dk == DEF && !k) {
                q[4] = range(W / 2, W - 1);
                q[6] = range(q[4] + 1, W + 5);
            }
            if (!rnd(4) && sk != MS)
                t = q[k], q[k] = q[2 + k], q[2 + k] = t;
            if (!rnd(4) && sk != MS)
                t = q[4 + k], q[4 + k] = q[6 + k], q[6 + k] = t;
            if (sk == MS) {
                q[k] = q[4 + k] = range(-3, sn - 1);
                q[2 + k] = q[6 + k] = range(q[k] + 1, sn + 3);
            }
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, s.fb);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, d.fb);
        if ((scis = !rnd(3))) {
            sc[0] = range(0, d.w - 1);
            sc[1] = range(0, d.h - 1);
            sc[2] = range(1, d.w);
            sc[3] = range(1, d.h);
            glEnable(GL_SCISSOR_TEST);
            glScissor(sc[0], sc[1], sc[2], sc[3]);
        } else {
            glDisable(GL_SCISSOR_TEST);
        }
        while (glGetError() != GL_NO_ERROR)
            ;
        glBlitFramebuffer(q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], mask, linear ? GL_LINEAR : GL_NEAREST);
        err = glGetError();
        if (!rnd(3)) { /* a draw after it, in the same job */
            GLfloat v[6];
            for (k = 0; k < 6; k++)
                v[k] = (GLfloat)((int)rnd(2001) - 1000) / 1000.0f;
            glViewport(0, 0, d.w, d.h);
            glUniform1i(loc_s, (GLint)rnd(0x7fffffff));
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, v);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        sprintf(r->what, "%d: %s %s %dx%d to %s %s %dx%d%s%s, %d %d %d %d to %d %d %d %d%s, mask %lx zs %lx, error %lx", i,
                fmts[sf].name, kinds[sk], s.w, s.h, fmts[df].name, kinds[dk], d.w, d.h, two ? " and another" : "",
                linear ? " linear" : "", (int)q[0], (int)q[1], (int)q[2], (int)q[3], (int)q[4], (int)q[5], (int)q[6],
                (int)q[7], scis ? " scissored" : "", (unsigned long)mask, (unsigned long)zs, (unsigned long)err);
        if (zs && !(mask & GL_COLOR_BUFFER_BIT))
            show_zs(&d);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, d.fb);
        if (two && rnd(2)) {
            glReadBuffer(GL_COLOR_ATTACHMENT1);
            df = 0;
        }
        memcpy(r->q, q, sizeof(q));
        keep(run, i, &d, df, linear || sk == MS);
        gone(&s);
        gone(&d);
    }
}

static int context(int run, int n)
{
    struct BitMap *bm = AllocBitMap(W, H, 32, BMF_MINPLANES | BMF_SPECIALFMT | SHIFT_PIXFMT(PIXFMT_BGRA32), 0);
    void *ctx;
    ULONG err = 0;
    char was[32];
    LONG had = GetVar((STRPTR) "OGLES3/Probe", (STRPTR)was, sizeof(was), GVF_GLOBAL_ONLY);
    if (!bm)
        return 0;
    if (run)
        SetVar((STRPTR) "OGLES3/Probe", (STRPTR) "K", -1, GVF_GLOBAL_ONLY);
    ctx = aglCreateContextTags2(&err, OGLES2_CCT_BITMAP, (ULONG)bm, OGLES2_CCT_DEPTH, 24, OGLES2_CCT_STENCIL, 8,
                                OGLES2_CCT_VSYNC, FALSE, TAG_DONE);
    if (run) {
        if (had > 0)
            SetVar((STRPTR) "OGLES3/Probe", (STRPTR)was, -1, GVF_GLOBAL_ONLY);
        else
            DeleteVar((STRPTR) "OGLES3/Probe", GVF_GLOBAL_ONLY);
    }
    if (ctx) {
        aglMakeCurrent(ctx);
        if (!run)
            printf("m8_blit %s\n", (const char *)glGetString(GL_VERSION));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        if (program()) {
            glUseProgram(prog);
            glEnableVertexAttribArray(0);
            blits(run, n);
        } else {
            printf("the program does not link\n");
            n = 0;
        }
        aglDestroyContext(ctx);
    } else {
        printf("aglCreateContext2 failed (%lu)\n", (unsigned long)err);
    }
    WaitBlit();
    FreeBitMap(bm);
    return ctx && n;
}

/* What channel c of a result may differ by, of 255: filtered, the two sides
 * weigh the texels with a little difference (the TMU's weights have 8
 * bits), which a format's coarse steps enlarge */
static GLfloat allowed(const struct result *r, int c, GLfloat v /* the larger value */)
{
    if (!r->filt)
        return (GLfloat)r->tol + 0.01f;
    if (c == 3 && r->f == GL_RGB10_A2)
        return 85.5f;
    if (c == 3 && r->f == GL_RGB5_A1)
        return 255.5f;
    if (c < 3 && r->f == GL_SRGB8_ALPHA8)
        return v < 64.0f ? 27.0f : 14.0f; /* 12.92 a linear step near black, where the filter may be two off */
    return (GLfloat)r->tol * 2.0f + 1.01f;
}

/* Nearest: pixel x's sample lies exactly between two texels, and either is
 * right (s0..s1 mapped to d0..d1) */
static int tie(int x, GLint s0, GLint s1, GLint d0, GLint d1)
{
    return (2 * (x - d0) + 1) * (s1 - s0) % (2 * (d1 - d0)) == 0;
}

int main(int argc, char **argv)
{
    int i, ties = 0, n = 200, only = -1, bad = 0, compared = 0, rc = 20;
    ULONG k;
    for (i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "SEED=", 5))
            seed0 = (ULONG)atol(argv[i] + 5);
        else if (!strncmp(argv[i], "N=", 2))
            n = atoi(argv[i] + 2);
        else if (!strncmp(argv[i], "CASE=", 5))
            only = atoi(argv[i] + 5);
    }
    if (n > MAXN)
        n = MAXN;
    if (only >= n)
        n = only + 1;
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR) "graphics.library", 39);
    if (!GfxBase || !OGLES3Open() || !context(0, n) || !context(1, n)) {
        printf("needs a 32-bit bitmap and ogles3.library\n");
        goto out;
    }
    for (i = 0; i < n; i++) {
        struct result *a = &res[0][i], *b = &res[1][i];
        ULONG wrong = 0, worst = 0, at = 0;
        if (strcmp(a->what, b->what)) {
            printf("not the same: %s\n              %s\n", a->what, b->what);
            bad++;
            continue;
        }
        if (!a->px || !b->px)
            continue;
        compared++;
        for (k = 0; k < a->bytes / (a->flt ? 4 : 1); k++) {
            GLfloat x = a->flt ? ((GLfloat *)a->px)[k] * 255.0f : (GLfloat)a->px[k];
            GLfloat y = a->flt ? ((GLfloat *)b->px)[k] * 255.0f : (GLfloat)b->px[k];
            GLfloat e = x > y ? x - y : y - x;
            if (e > allowed(a, (int)(k & 3), x > y ? x : y) || e != e) {
                if (!a->filt && (tie((int)(k / 4 % a->w), a->q[0], a->q[2], a->q[4], a->q[6]) ||
                                 tie((int)(k / 4 / a->w), a->q[1], a->q[3], a->q[5], a->q[7]))) {
                    ties++;
                    continue;
                }
                if (!wrong++)
                    at = k;
                if (e > (GLfloat)worst)
                    worst = (ULONG)e;
                if (i == only && wrong < 40)
                    printf("  x %lu y %lu c %lu: GPU %d CPU %d\n", (unsigned long)(k / 4 % a->w), (unsigned long)(k / 4 / a->w),
                           (unsigned long)(k & 3), (int)x, (int)y);
            }
        }
        if (wrong) {
            if (bad++ < 12)
                printf("%s\n    %lu values of %lu differ, by up to %lu, first x %lu y %lu c %lu\n", a->what, (unsigned long)wrong,
                       (unsigned long)(a->bytes / (a->flt ? 4 : 1)), (unsigned long)worst, (unsigned long)(at / 4 % a->w),
                       (unsigned long)(at / 4 / a->w), (unsigned long)(at & 3));
        } else if (i == only) {
            printf("%s: the same\n", a->what);
        }
    }
    printf("%d values from the other of two texels a sample lay between\n", ties);
    printf("%s: glBlitFramebuffer on the GPU gives what the CPU's gives (%d blits compared, %d differ)\n",
           bad || !compared ? "FAIL" : "PASS", compared, bad);
    rc = bad || !compared ? 10 : 0;
out:
    for (i = 0; i < n; i++) {
        if (res[0][i].px)
            FreeVec(res[0][i].px);
        if (res[1][i].px)
            FreeVec(res[1][i].px);
    }
    OGLES3Close();
    if (GfxBase)
        CloseLibrary((struct Library *)GfxBase);
    return rc;
}
