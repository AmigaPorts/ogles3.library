/*
 * m8_updates: buffers changed at random between the draws of a frame, each
 * draw compared with a model. The program keeps what every buffer
 * holds; a frame is 256 cells of 8x8 pixels, a draw each, and between them
 * the data change in every way GL has (glBufferSubData, mappings,
 * glCopyBufferSubData, glBufferData, buffers deleted, flushes). A draw that
 * reads data from before or after its place in the frame shows as a cell
 * of another colour. For the library's in-place changes, ranges copied into
 * the job and static buffers that act as dynamic ones (docs/GLES3_PLAN.md,
 * "What else was slow"). `tex` does the same with textures of every kind of
 * format, sizes and boxes at random: sub-images between draws (in either
 * type a format takes), clears with colour masks, levels made
 * by glGenerateMipmap and drawn into, copies, read-backs of boxes; a sampled
 * texel, or one read through a framebuffer, must be the model's. `mesh`:
 * static buffers larger than the strips the library makes their GPU copies
 * in (buffer.c, convert_copies), in layouts of every kind, drawn, prepared
 * (OGLES3_CCT_PISTORM_PREPARE_VERTEX_ARRAY), changed across a strip's end;
 * transform feedback gives every vertex back, compared to the bit. `fmt`:
 * the sized formats given in each type ES 3.0's table 3.2 allows, a type of
 * its own for every level and face (an image is stored in its internal
 * format, whatever type its texels came in: until 2026-12-27 in the type's,
 * so that such levels made the texture incomplete).
 *   usage: m8_updates [TEST=ubo|vbo|tex|mesh|fmt] [SEED=n] [FRAMES=n]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/memory.h>
#include <graphics/gfx.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/ogles3.h>
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>

#define W 128
#define H 128
#define CELL 8
#define CELLS (W / CELL * (H / CELL))

struct GfxBase *GfxBase;
static int failures, checks;
static ULONG seed = 1;
static GLubyte px[W * H * 4];
static struct { GLubyte c[4]; char what[90]; } want[CELLS];

static ULONG rnd(ULONG n) /* 0 .. n - 1 */
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (seed >> 4) % n;
}

static void check(int ok, const char *what)
{
    checks++;
    if (!ok)
        failures++;
    printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
}

static GLuint link2(const char *vs, const char *fs)
{
    GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER), p = glCreateProgram();
    GLint ok = 0;
    char log[512];
    glShaderSource(v, 1, &vs, 0);
    glShaderSource(f, 1, &fs, 0);
    glCompileShader(v);
    glCompileShader(f);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok)
        return p;
    log[0] = 0;
    glGetProgramInfoLog(p, sizeof(log), 0, log);
    printf("link: %s\n", log);
    return 0;
}

static void cell(int i)
{
    glScissor(i % (W / CELL) * CELL, i / (W / CELL) * CELL, CELL, CELL);
}

/* The frame's cells against want[]; the first few that differ printed */
static int frame_right(int frame, int tol)
{
    int i, k, x, y, bad = 0;
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (i = 0; i < CELLS; i++) {
        int wrong = 0;
        const GLubyte *p = px;
        for (y = 0; y < CELL && !wrong; y++)
            for (x = 0; x < CELL && !wrong; x++) {
                p = px + ((i / (W / CELL) * CELL + y) * W + i % (W / CELL) * CELL + x) * 4;
                for (k = 0; k < 4; k++)
                    if (abs((int)p[k] - (int)want[i].c[k]) > tol)
                        wrong = 1;
            }
        if (wrong && bad++ < 3)
            printf("     frame %d cell %d (%s): %d %d %d %d, not %d %d %d %d\n", frame, i, want[i].what, p[0], p[1], p[2],
                   p[3], want[i].c[0], want[i].c[1], want[i].c[2], want[i].c[3]);
    }
    return bad;
}

/* ---- a buffer and what it must hold */
struct mirror
{
    GLuint b;
    GLenum usage;
    ULONG size;
    GLubyte *data;
};

static void fill_floats(GLubyte *d, ULONG n) /* n bytes of floats k / 255 */
{
    GLfloat *f = (GLfloat *)d;
    for (n /= 4; n; n--)
        *f++ = (GLfloat)rnd(256) / 255.0f;
}

/* A random change of `m` at target tg (bound there) or of its copy source;
 * unit: what a change must begin and end at; fill makes its bytes. */
static GLubyte tmp[65536];
static const char *change(struct mirror *m, struct mirror *from, GLenum tg, ULONG unit, void (*fill)(GLubyte *, ULONG))
{
    ULONG n = m->size / unit, a, len;
    const char *s = "";
    void *p;
    a = rnd(n);
    len = rnd(4) ? 1 + rnd(8) : 1 + rnd(n);
    if (a + len > n)
        len = n - a;
    a *= unit;
    len *= unit;
    glBindBuffer(tg, m->b);
    switch (rnd(12)) {
    default:
        fill(tmp, len);
        glBufferSubData(tg, (GLintptr)a, (GLsizeiptr)len, tmp);
        memcpy(m->data + a, tmp, len);
        s = "sub";
        break;
    case 0: /* mapped, written whole */
        fill(tmp, len);
        if ((p = glMapBufferRange(tg, (GLintptr)a, (GLsizeiptr)len, GL_MAP_WRITE_BIT | (rnd(2) ? GL_MAP_INVALIDATE_RANGE_BIT : 0)))) {
            memcpy(p, tmp, len);
            memcpy(m->data + a, tmp, len);
        }
        glUnmapBuffer(tg);
        s = "map";
        break;
    case 1: /* mapped whole, a part flushed */
        fill(tmp, len);
        if ((p = glMapBufferRange(tg, 0, (GLsizeiptr)m->size, GL_MAP_WRITE_BIT | GL_MAP_FLUSH_EXPLICIT_BIT))) {
            memcpy((GLubyte *)p + a, tmp, len);
            memcpy(m->data + a, tmp, len);
        }
        glFlushMappedBufferRange(tg, (GLintptr)a, (GLsizeiptr)len);
        glUnmapBuffer(tg);
        s = "flushed map";
        break;
    case 2: /* from another buffer */
        if (from && from != m) {
            ULONG b = rnd(from->size / unit) * unit;
            if (len > from->size - b)
                len = from->size - b;
            glBindBuffer(GL_COPY_READ_BUFFER, from->b);
            glCopyBufferSubData(GL_COPY_READ_BUFFER, tg, (GLintptr)b, (GLintptr)a, (GLsizeiptr)len);
            memcpy(m->data + a, from->data + b, len);
            s = "copy";
        }
        break;
    case 3:
        if (!rnd(6)) { /* all of it given again, perhaps with another usage */
            static const GLenum us[3] = {GL_STATIC_DRAW, GL_DYNAMIC_DRAW, GL_STREAM_DRAW};
            fill(m->data, m->size);
            if (!rnd(3))
                m->usage = us[rnd(3)];
            glBufferData(tg, (GLsizeiptr)m->size, m->data, m->usage);
            s = "data";
        }
        break;
    case 4:
        if (!rnd(12)) { /* another buffer in its place */
            glDeleteBuffers(1, &m->b);
            glGenBuffers(1, &m->b);
            glBindBuffer(tg, m->b);
            glBufferData(tg, (GLsizeiptr)m->size, m->data, m->usage);
            s = "new";
        }
        break;
    }
    return s;
}

static void make(struct mirror *m, GLenum tg, ULONG size, GLenum usage, void (*fill)(GLubyte *, ULONG))
{
    m->size = size;
    m->usage = usage;
    m->data = AllocVec(size, MEMF_ANY);
    fill(m->data, size);
    glGenBuffers(1, &m->b);
    glBindBuffer(tg, m->b);
    glBufferData(tg, (GLsizeiptr)size, m->data, usage);
}

static void done(struct mirror *m)
{
    glDeleteBuffers(1, &m->b);
    FreeVec(m->data);
}

static void maybe_flush(void)
{
    if (!rnd(100))
        rnd(2) ? glFlush() : glFinish();
}

static GLubyte byte_of(GLfloat f)
{
    return (GLubyte)(int)(f * 255.0f + 0.25f); /* k / 255; the C library here rounds or cuts off */
}

/* ---- uniform buffers: a block in each stage, ranges of three buffers */
static const char *cover_vs = "#version 300 es\nin vec4 p; layout(std140) uniform A { vec4 a[16]; }; uniform int i; flat out vec4 v;\n"
                              "void main() { v = a[i]; gl_Position = p; }\n";
static const char *cover_fs = "#version 300 es\nprecision highp float; layout(std140) uniform B { vec4 b[16]; }; uniform int j; flat in vec4 v;\n"
                              "out vec4 o; void main() { o = vec4(b[j].xy, v.zw); }\n";
static void test_ubo(int frames)
{
    static const GLfloat cover[6] = {-1, -1, 3, -1, -1, 3};
    GLuint p = link2(cover_vs, cover_fs);
    GLint li, lj, align = 256;
    struct mirror m[4];
    int f, c, bad = 0, k;
    if (!p) {
        check(0, "ubo: links");
        return;
    }
    glUseProgram(p);
    li = glGetUniformLocation(p, "i");
    lj = glGetUniformLocation(p, "j");
    glUniformBlockBinding(p, glGetUniformBlockIndex(p, "A"), 0);
    glUniformBlockBinding(p, glGetUniformBlockIndex(p, "B"), 5);
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, cover);
    glEnableVertexAttribArray(0);
    make(&m[0], GL_UNIFORM_BUFFER, 256, GL_STATIC_DRAW, fill_floats);
    make(&m[1], GL_UNIFORM_BUFFER, 4096 + 16, GL_DYNAMIC_DRAW, fill_floats);
    make(&m[2], GL_UNIFORM_BUFFER, 65536, GL_STREAM_DRAW, fill_floats);
    make(&m[3], GL_UNIFORM_BUFFER, 16384, GL_STATIC_DRAW, fill_floats);
    for (f = 0; f < frames; f++) {
        glClear(GL_COLOR_BUFFER_BIT);
        for (c = 0; c < CELLS; c++) {
            const char *s = "none";
            const GLfloat *v;
            int which[2];
            ULONG off[2], e[2];
            for (k = (int)rnd(4); k > 0; k--)
                s = change(&m[rnd(4)], &m[rnd(4)], GL_UNIFORM_BUFFER, 16, fill_floats);
            for (k = 0; k < 2; k++) {
                which[k] = (int)rnd(4);
                off[k] = rnd((m[which[k]].size - 256) / (ULONG)align + 1) * (ULONG)align;
                e[k] = rnd(16);
                if (rnd(3)) {
                    glBindBufferRange(GL_UNIFORM_BUFFER, k ? 5 : 0, m[which[k]].b, (GLintptr)off[k],
                                      rnd(2) ? 256 : (GLsizeiptr)(m[which[k]].size - off[k]));
                } else {
                    off[k] = 0;
                    glBindBufferBase(GL_UNIFORM_BUFFER, k ? 5 : 0, m[which[k]].b);
                }
            }
            glUniform1i(li, (GLint)e[0]);
            glUniform1i(lj, (GLint)e[1]);
            cell(c);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            v = (const GLfloat *)(m[which[1]].data + off[1] + e[1] * 16);
            want[c].c[0] = byte_of(v[0]);
            want[c].c[1] = byte_of(v[1]);
            v = (const GLfloat *)(m[which[0]].data + off[0] + e[0] * 16);
            want[c].c[2] = byte_of(v[2]);
            want[c].c[3] = byte_of(v[3]);
            sprintf(want[c].what, "%s, buffers %d %d, at %lu %lu", s, which[0], which[1], (unsigned long)off[0], (unsigned long)off[1]);
            maybe_flush();
        }
        bad += frame_right(f, 1);
    }
    check(!bad && glGetError() == GL_NO_ERROR, "ubo: every draw read the uniform buffers as they were at its place");
    for (k = 0; k < 4; k++)
        done(&m[k]);
    glDisableVertexAttribArray(0);
    glDeleteProgram(p);
}

/* ---- vertices and indices from static and dynamic buffers */
struct vert { GLfloat pos[2]; GLubyte rg[4]; GLfloat ba[2]; };
static const char *vbo_vs = "#version 300 es\nlayout(location = 0) in vec4 p; layout(location = 1) in vec4 rg; layout(location = 2) in vec4 ba;\n"
                            "flat out vec4 v; void main() { v = vec4(rg.xy, ba.xy); gl_Position = p; }\n";
static const char *vbo_fs = "#version 300 es\nprecision highp float; flat in vec4 v; out vec4 o; void main() { o = v; }\n";
static void fill_verts(GLubyte *d, ULONG n) /* whole triangles that cover the picture, of one colour each */
{
    static const GLfloat cover[6] = {-1, -1, 3, -1, -1, 3};
    struct vert *v = (struct vert *)d;
    int k;
    for (n /= 3 * sizeof(*v); n; n--) {
        ULONG c = rnd(0x1000000);
        GLfloat b = (GLfloat)rnd(256) / 255.0f, a = (GLfloat)rnd(256) / 255.0f;
        for (k = 0; k < 3; k++, v++) {
            v->pos[0] = cover[2 * k];
            v->pos[1] = cover[2 * k + 1];
            v->rg[0] = (GLubyte)(c >> 16);
            v->rg[1] = (GLubyte)(c >> 8);
            v->rg[2] = v->rg[3] = (GLubyte)c;
            v->ba[0] = b;
            v->ba[1] = a;
        }
    }
}
static void fill_indices(GLubyte *d, ULONG n) /* a triangle of the first 60 each */
{
    GLushort *s = (GLushort *)d;
    for (n /= 6; n; n--, s += 3) {
        s[0] = (GLushort)(rnd(60) * 3);
        s[1] = (GLushort)(s[0] + 1);
        s[2] = (GLushort)(s[0] + 2);
    }
}
static void test_vbo(int frames)
{
    GLuint p = link2(vbo_vs, vbo_fs);
    struct mirror m[3], ix[2];
    int f, c, bad = 0, k;
    if (!p) {
        check(0, "vbo: links");
        return;
    }
    glUseProgram(p);
    make(&m[0], GL_ARRAY_BUFFER, 60 * 3 * sizeof(struct vert), GL_STATIC_DRAW, fill_verts);
    make(&m[1], GL_ARRAY_BUFFER, 700 * 3 * sizeof(struct vert), GL_STATIC_DRAW, fill_verts);
    make(&m[2], GL_ARRAY_BUFFER, 200 * 3 * sizeof(struct vert), GL_DYNAMIC_DRAW, fill_verts);
    make(&ix[0], GL_ELEMENT_ARRAY_BUFFER, 300 * 6, GL_STATIC_DRAW, fill_indices);
    make(&ix[1], GL_ELEMENT_ARRAY_BUFFER, 40 * 6, GL_DYNAMIC_DRAW, fill_indices);
    for (k = 0; k < 3; k++)
        glEnableVertexAttribArray(k);
    for (f = 0; f < frames; f++) {
        /* some frames change nothing for a while (static again), some much */
        int busy = f % 12 < 3 ? 0 : f % 12 < 6 ? 8 : 2;
        glClear(GL_COLOR_BUFFER_BIT);
        for (c = 0; c < CELLS; c++) {
            const char *s = "none";
            const struct vert *v;
            int which = (int)rnd(3), i = (int)rnd(2);
            ULONG tri, first = 0, st = sizeof(struct vert);
            if (busy && !rnd(8 / busy))
                s = change(&m[rnd(3)], &m[rnd(3)], GL_ARRAY_BUFFER, 3 * sizeof(struct vert), fill_verts);
            if (busy && !rnd(16 / busy))
                s = change(&ix[i], &ix[!i], GL_ELEMENT_ARRAY_BUFFER, 6, fill_indices);
            glBindBuffer(GL_ARRAY_BUFFER, m[which].b);
            if (rnd(2)) /* the arrays from a later triangle on */
                first = rnd(m[which].size / (3 * st) - 59);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, (GLsizei)st, (const void *)(first * 3 * st));
            glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)st, (const void *)(first * 3 * st + 8));
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, (GLsizei)st, (const void *)(first * 3 * st + 12));
            cell(c);
            if (rnd(2)) {
                tri = rnd(m[which].size / (3 * st) - first);
                glDrawArrays(GL_TRIANGLES, (GLint)(tri * 3), 3);
                i = -1;
            } else {
                ULONG at = rnd(ix[i].size / 6);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ix[i].b);
                glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, (const void *)(at * 6));
                tri = ((const GLushort *)ix[i].data)[at * 3] / 3;
            }
            v = (const struct vert *)m[which].data + (first + tri) * 3;
            want[c].c[0] = v->rg[0];
            want[c].c[1] = v->rg[1];
            want[c].c[2] = byte_of(v->ba[0]);
            want[c].c[3] = byte_of(v->ba[1]);
            sprintf(want[c].what, "%s, buffer %d, indices %d, triangle %lu + %lu", s, which, i, (unsigned long)first, (unsigned long)tri);
            maybe_flush();
        }
        bad += frame_right(f, 1);
    }
    {
        GLint u = 0;
        glBindBuffer(GL_ARRAY_BUFFER, m[1].b);
        glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_USAGE, &u);
        check((GLenum)u == m[1].usage, "vbo: GL_BUFFER_USAGE is what glBufferData gave");
    }
    check(!bad && glGetError() == GL_NO_ERROR, "vbo: every draw read its vertices and indices as they were at its place");
    for (k = 0; k < 3; k++) {
        glDisableVertexAttribArray(k);
        done(&m[k]);
    }
    done(&ix[0]);
    done(&ix[1]);
    glDeleteProgram(p);
}

/* ---- textures: sub-images, rendered and generated levels, read-backs */
static const struct tfmt { GLenum in, f, t; UBYTE bytes, n, bits[4]; const char *name; } tf[] = {
    {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, 4, {8, 8, 8, 8}, "RGBA8"},
    {GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, 2, 3, {5, 6, 5, 0}, "RGB565"},
    {GL_RGBA4, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, 2, 4, {4, 4, 4, 4}, "RGBA4"},
    {GL_RGB5_A1, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, 2, 4, {5, 5, 5, 1}, "RGB5_A1"},
    {GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1, 1, {8, 0, 0, 0}, "R8"},
    {GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 2, 2, {8, 8, 0, 0}, "RG8"},
    {GL_RGB8, GL_RGB, GL_UNSIGNED_BYTE, 3, 3, {8, 8, 8, 0}, "RGB8"},
    {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 8, 4, {8, 8, 8, 8}, "RGBA16F"},
    {GL_RG16F, GL_RG, GL_HALF_FLOAT, 4, 2, {8, 8, 0, 0}, "RG16F"},
    {GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, 4, 4, {8, 8, 8, 2}, "RGB10_A2"},
    {GL_RGBA32F, GL_RGBA, GL_FLOAT, 16, 4, {8, 8, 8, 8}, "RGBA32F"},
};
#define NTF ((int)(sizeof(tf) / sizeof(tf[0])))
#define NTEX 6
#define TLEV 3
/* A texture and, for its first levels, the texels it must hold: 0 to 255 a
 * channel as RGBA8 shows them, known[] FALSE for levels glGenerateMipmap
 * made (checked against their base loosely: not at all) */
static struct mtex { GLuint t, fb; const struct tfmt *f; int w[TLEV], h[TLEV], known[TLEV], levels, layers; GLubyte *px[TLEV]; } mt[NTEX];

static UWORD half_of(ULONG v) /* v / 256 of 0 to 255 as a half float: exact */
{
    int e = 0;
    if (!v)
        return 0;
    while (!(v & 128)) {
        v <<= 1;
        e++;
    }
    return (UWORD)(((14 - e) << 10) | ((v & 127) << 3));
}

/* The other type format f's texels may be given in (their bytes; 0: none):
 * floats for halves, bytes for the 16-bit packings */
static ULONG other_type(const struct tfmt *f, GLenum *t)
{
    *t = f->t == GL_HALF_FLOAT ? GL_FLOAT : GL_UNSIGNED_BYTE;
    return f->t == GL_HALF_FLOAT ? f->n * 4UL : f->bytes == 2 && f->n > 2 ? f->n : 0;
}

/* A random texel of format f into the application's row, in the other type
 * if so, its RGBA8 look */
static GLubyte *texel(const struct tfmt *f, int other, GLubyte *d, GLubyte *look)
{
    ULONG q[4], k;
    for (k = 0; k < 4; k++) {
        int b = f->bits[k];
        ULONG max = (1UL << b) - 1;
        q[k] = rnd(max + 1);
        look[k] = !b ? (k == 3 ? 255 : 0) : (GLubyte)(b == 8 ? q[k] : (q[k] * 510 + max) / (2 * max));
    }
    if (other && f->t != GL_HALF_FLOAT) {
        for (k = 0; k < f->n; k++)
            d[k] = look[k]; /* the nearest byte: back to the same value */
        return d + f->n;
    }
    if (other) {
        for (k = 0; k < f->n; k++) {
            ((GLfloat *)d)[k] = (GLfloat)q[k] / 256.0f;
            look[k] = (GLubyte)((q[k] * 510 + 256) / 512);
        }
        return d + f->n * 4;
    }
    switch (f->t) {
    case GL_UNSIGNED_SHORT_5_6_5:   *(UWORD *)d = (UWORD)(q[0] << 11 | q[1] << 5 | q[2]); break;
    case GL_UNSIGNED_SHORT_4_4_4_4: *(UWORD *)d = (UWORD)(q[0] << 12 | q[1] << 8 | q[2] << 4 | q[3]); break;
    case GL_UNSIGNED_SHORT_5_5_5_1: *(UWORD *)d = (UWORD)(q[0] << 11 | q[1] << 6 | q[2] << 1 | q[3]); break;
    case GL_UNSIGNED_INT_2_10_10_10_REV:
        for (k = 0; k < 3; k++) /* the nearest of 1023 to q / 255 */
            q[k] = (q[k] * 2046 + 255) / 510;
        *(ULONG *)d = q[0] | q[1] << 10 | q[2] << 20 | q[3] << 30;
        break;
    case GL_HALF_FLOAT:
        for (k = 0; k < f->n; k++) {
            ((UWORD *)d)[k] = half_of(q[k]);
            look[k] = (GLubyte)((q[k] * 510 + 256) / 512); /* v / 256 shown of 255 */
        }
        break;
    case GL_FLOAT:
        for (k = 0; k < f->n; k++)
            ((GLfloat *)d)[k] = (GLfloat)q[k] / 255.0f;
        break;
    default:
        for (k = 0; k < f->n; k++)
            d[k] = (GLubyte)q[k];
    }
    return d + f->bytes;
}

static void tbind(const struct mtex *m)
{
    glBindTexture(m->layers ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, m->t);
}

/* A box of texels: given from rows of tmp (row length and skips at random) */
static int box_given(struct mtex *m, int l, int x, int y, int w, int h, int whole)
{
    int skip = (int)rnd(3), len = w + skip + (int)rnd(3), i, j;
    const struct tfmt *f = m->f;
    GLenum t;
    ULONG bytes = other_type(f, &t);
    int other = bytes && !rnd(5);
    if (!other) {
        bytes = f->bytes;
        t = f->t;
    }
    if ((ULONG)len * h * bytes + 16 > sizeof(tmp))
        return 0;
    for (j = 0; j < h; j++) {
        GLubyte *d = tmp + ((ULONG)j * len + skip) * bytes;
        for (i = 0; i < w; i++)
            d = texel(f, other, d, m->px[l] + ((ULONG)(y + j) * m->w[l] + x + i) * 4);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, len);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, skip);
    if (m->layers)
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, l, x, y, 1, w, h, 1, f->f, t, tmp);
    else if (whole)
        glTexImage2D(GL_TEXTURE_2D, l, (GLint)f->in, w, h, 0, f->f, t, tmp);
    else
        glTexSubImage2D(GL_TEXTURE_2D, l, x, y, w, h, f->f, t, tmp);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    if (!x && !y && w == m->w[l] && h == m->h[l])
        m->known[l] = 1;
    return 1;
}

static void tmake(struct mtex *m)
{
    int l;
    memset(m, 0, sizeof(*m));
    m->f = &tf[rnd(NTF)];
    m->w[0] = rnd(4) ? 1 + (int)rnd(100) : 1 << rnd(7);
    m->h[0] = rnd(4) ? 1 + (int)rnd(100) : 1 << rnd(7);
    m->layers = !rnd(5);
    glGenTextures(1, &m->t);
    glGenFramebuffers(1, &m->fb);
    tbind(m);
    m->levels = rnd(2) ? 1 : TLEV;
    for (l = 1; l < m->levels; l++) {
        m->w[l] = m->w[l - 1] > 1 ? m->w[l - 1] / 2 : 1;
        m->h[l] = m->h[l - 1] > 1 ? m->h[l - 1] / 2 : 1;
    }
    /* what a level smaller than the chain's end has */
    while (m->levels > 1 && m->w[m->levels - 2] == 1 && m->h[m->levels - 2] == 1)
        m->levels--;
    if (m->layers)
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, m->levels, m->f->in, m->w[0], m->h[0], 3);
    for (l = 0; l < m->levels; l++) {
        m->px[l] = AllocVec((ULONG)m->w[l] * m->h[l] * 4 + 4, MEMF_ANY | MEMF_CLEAR);
        if (!m->layers)
            glTexImage2D(GL_TEXTURE_2D, l, (GLint)m->f->in, m->w[l], m->h[l], 0, m->f->f, m->f->t, 0);
        box_given(m, l, 0, 0, m->w[l], m->h[l] > 60 ? 60 : m->h[l], 0);
        if (m->h[l] > 60)
            box_given(m, l, 0, 60, m->w[l], m->h[l] - 60, 0);
        m->known[l] = 1;
    }
    glTexParameteri(m->layers ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, m->levels - 1);
    glTexParameteri(m->layers ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(m->layers ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

static void tdone(struct mtex *m)
{
    int l;
    glDeleteFramebuffers(1, &m->fb);
    glDeleteTextures(1, &m->t);
    for (l = 0; l < m->levels; l++)
        FreeVec(m->px[l]);
}

static GLuint beside; /* a renderbuffer of 32-bit floats */
static int attach(struct mtex *m, int l)
{
    glBindFramebuffer(GL_FRAMEBUFFER, m->fb);
    if (m->layers)
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, m->t, l, 1);
    else
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m->t, l);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

static int near_px(const GLubyte *a, const GLubyte *b, int tol)
{
    int k;
    for (k = 0; k < 4; k++)
        if (abs((int)a[k] - (int)b[k]) > tol)
            return 0;
    return 1;
}

/* Bytes around a box read back: none may change (h rows of `row` bytes, the
 * first `used` of each the box's) */
#define GUARD 256
static int guarded(const GLubyte *p, ULONG row, ULONG used, int h, const char *when)
{
    ULONG i, n = row * (ULONG)h + GUARD;
    for (i = 0; i < n; i++)
        if ((i >= row * (ULONG)h || i % row >= used) && p[i] != 0xA5) {
            printf("     read %s: byte %lu written, outside its %lu of %lu a row, %d rows\n", when, (unsigned long)i,
                   (unsigned long)used, (unsigned long)row, h);
            return 0;
        }
    return 1;
}

/* A box read back through a framebuffer against the model */
static GLubyte back[256 * 256 * 4 + GUARD];
static int tread(struct mtex *m, int l, const char *when)
{
    int x = (int)rnd(m->w[l]), y = (int)rnd(m->h[l]), w = 1 + (int)rnd(m->w[l] - x), h = 1 + (int)rnd(m->h[l] - y), i, bad = 0;
    if (!m->known[l] || !attach(m, l))
        return 0;
    glPixelStorei(GL_PACK_ALIGNMENT, 1 << rnd(4));
    glPixelStorei(GL_PACK_ROW_LENGTH, w + 3);
    {
        GLint al;
        ULONG row;
        glGetIntegerv(GL_PACK_ALIGNMENT, &al);
        row = ((ULONG)(w + 3) * 4 + al - 1) / al * al;
        if (m->f->t == GL_HALF_FLOAT || m->f->t == GL_FLOAT) { /* read as floats, shown as bytes */
            static GLfloat fl[103 * 100 * 4 + GUARD / 4];
            memset(fl, 0xA5, sizeof(fl));
            glReadPixels(x, y, w, h, GL_RGBA, GL_FLOAT, fl);
            bad = !guarded((GLubyte *)fl, (ULONG)(w + 3) * 16, (ULONG)w * 16, h, when);
            for (i = 0; i < w * h * 4; i++)
                back[(ULONG)(i / 4 / w) * row + i % (w * 4)] =
                    (GLubyte)(int)(fl[(ULONG)(i / 4 / w) * (w + 3) * 4 + i % (w * 4)] * 255.0f + 0.25f);
        }
        if (row * h + GUARD <= sizeof(back)) {
            if (m->f->t != GL_HALF_FLOAT && m->f->t != GL_FLOAT) {
                memset(back, 0xA5, row * h + GUARD);
                glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, back);
                bad = !guarded(back, row, (ULONG)w * 4, h, when);
            }
            for (i = 0; i < w * h && !bad; i++)
                if (!near_px(back + (ULONG)(i / w) * row + (i % w) * 4, m->px[l] + ((ULONG)(y + i / w) * m->w[l] + x + i % w) * 4, 1)) {
                    const GLubyte *a = back + (ULONG)(i / w) * row + (i % w) * 4;
                    const GLubyte *b = m->px[l] + ((ULONG)(y + i / w) * m->w[l] + x + i % w) * 4;
                    printf("     read %s: %s %dx%d level %d at %d %d: %d %d %d %d, not %d %d %d %d\n", when, m->f->name, m->w[0],
                           m->h[0], l, x + i % w, y + i / w, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
                    bad = 1;
                }
        }
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return bad;
}

static const char *tchange(struct mtex *m)
{
    int l = (int)rnd(m->levels), w = m->w[l], h = m->h[l], x = (int)rnd(w), y = (int)rnd(h), i, j;
    int bw = rnd(4) ? 1 + (int)rnd(w - x < 20 ? w - x : 20) : 1 + (int)rnd(w - x);
    int bh = rnd(4) ? 1 + (int)rnd(h - y < 20 ? h - y : 20) : 1 + (int)rnd(h - y);
    tbind(m);
    switch (rnd(16)) {
    default:
        if (!rnd(6))
            x = y = 0, bw = w, bh = h;
        return box_given(m, l, x, y, bw, bh, 0) ? "sub-image" : "";
    case 0: /* a level given again */
        return !m->layers && box_given(m, l, 0, 0, w, h, 1) ? "image" : "";
    case 1:
        if (m->levels > 1 && m->f->t != GL_FLOAT) {
            glGenerateMipmap(m->layers ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D);
            for (i = 1; i < m->levels; i++)
                m->known[i] = 0;
            return "mipmap";
        }
        return "";
    case 2: /* cleared in a box: drawn by the GPU */
    case 3:
        if (attach(m, l)) {
            GLubyte c[4], on[4], *d;
            const GLenum one = GL_COLOR_ATTACHMENT0;
            int part = !rnd(3), k; /* some channels only */
            for (i = 0; i < 4; i++) {
                c[i] = m->f->bits[i] ? (rnd(2) ? 255 : 0) : i == 3 ? 255 : 0;
                on[i] = !part || rnd(2);
            }
            glColorMask(on[0], on[1], on[2], on[3]);
            if (!rnd(3)) { /* beside a 32-bit float target, which the CPU clears: it does both */
                static const GLenum two[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
                if (!beside) {
                    glGenRenderbuffers(1, &beside);
                    glBindRenderbuffer(GL_RENDERBUFFER, beside);
                    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA32F, 100, 100);
                }
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, beside);
                glDrawBuffers(2, two);
            }
            glScissor(x, y, bw, bh);
            glClearColor(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glClearColor(0, 0, 0, 0);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, 0);
            glDrawBuffers(1, &one);
            for (j = 0; j < bh; j++)
                for (i = 0; i < bw; i++)
                    for (d = m->px[l] + ((ULONG)(y + j) * w + x + i) * 4, k = 0; k < 4; k++)
                        if (on[k])
                            d[k] = c[k];
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return "clear";
    }
}

static const char *tex_fs = "#version 300 es\nprecision highp float; precision highp sampler2D; uniform sampler2D s; uniform ivec3 at; out vec4 o;\n"
                            "void main() { o = texelFetch(s, at.xy, at.z); }\n";
static const char *tex_as = "#version 300 es\nprecision highp float; precision highp sampler2DArray; uniform sampler2DArray s; uniform ivec3 at; out vec4 o;\n"
                            "void main() { o = texelFetch(s, ivec3(at.xy, 1), at.z); }\n";
static const char *tex_vs = "#version 300 es\nlayout(location = 0) in vec4 p; void main() { gl_Position = p; }\n";
static void test_tex(int frames)
{
    static const GLfloat cover[6] = {-1, -1, 3, -1, -1, 3};
    GLuint p[2];
    GLint at[2];
    int f, c, k, bad = 0, reads = 0;
    p[0] = link2(tex_vs, tex_fs);
    p[1] = link2(tex_vs, tex_as);
    if (!p[0] || !p[1]) {
        check(0, "tex: links");
        return;
    }
    for (k = 0; k < 2; k++)
        at[k] = glGetUniformLocation(p[k], "at");
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, cover);
    glEnableVertexAttribArray(0);
    for (k = 0; k < NTEX; k++)
        tmake(&mt[k]);
    for (f = 0; f < frames; f++) {
        int busy = (int)rnd(4); /* 0: a change or two a frame; 3: many */
        glClear(GL_COLOR_BUFFER_BIT);
        if (!rnd(4)) {
            k = (int)rnd(NTEX);
            tdone(&mt[k]);
            tmake(&mt[k]);
        }
        for (c = 0; c < CELLS; c++) {
            struct mtex *m = &mt[rnd(NTEX)];
            const char *s = "none";
            int l, x, y;
            if (!rnd(busy == 0 ? 150 : busy == 1 ? 40 : busy == 2 ? 10 : 3))
                s = tchange(rnd(2) ? m : &mt[rnd(NTEX)]);
            if (!rnd(200)) {
                reads++;
                k = (int)rnd(NTEX);
                bad += tread(&mt[k], (int)rnd(mt[k].levels), s);
            }
            l = (int)rnd(m->levels);
            if (!m->known[l])
                l = 0;
            x = (int)rnd(m->w[l]);
            y = (int)rnd(m->h[l]);
            tbind(m);
            k = m->layers != 0;
            glUseProgram(p[k]);
            glUniform3i(at[k], x, y, l);
            cell(c);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            memcpy(want[c].c, m->px[l] + ((ULONG)y * m->w[l] + x) * 4, 4);
            sprintf(want[c].what, "%s, %s %dx%d%s level %d at %d %d", s, m->f->name, m->w[0], m->h[0], m->layers ? " array" : "", l, x, y);
            maybe_flush();
        }
        bad += frame_right(f, 1);
        for (k = 0; k < NTEX; k++) /* each read whole or in part now and then */
            if (!rnd(6)) {
                reads++;
                bad += tread(&mt[k], (int)rnd(mt[k].levels), "after the frame");
            }
    }
    k = (int)glGetError();
    if (k)
        printf("     GL error %x\n", k);
    printf("     %d read-backs\n", reads);
    check(!bad && !k, "tex: every draw and read-back saw the textures as they were at its place");
    for (k = 0; k < NTEX; k++)
        tdone(&mt[k]);
    glDeleteRenderbuffers(1, &beside);
    beside = 0;
    glDisableVertexAttribArray(0);
    glDeleteProgram(p[0]);
    glDeleteProgram(p[1]);
}

/* ---- sized formats, each level in a type of its own */
#define FLEV 4 /* 8x8, 4x4, 2x2, 1x1 */
static const struct ffmt {
    GLenum in, f, t[3];
    UBYTE n, bits[4], kind;     /* kind: 0 normalized, 1 floats, 2 depth */
    UBYTE mip, fb;              /* glGenerateMipmap takes it; colour-renderable (2: not asked) */
    const char *name;
} ff[] = {
    {GL_RGB5_A1, GL_RGBA, {GL_UNSIGNED_SHORT_5_5_5_1, GL_UNSIGNED_BYTE, GL_UNSIGNED_INT_2_10_10_10_REV}, 4, {5, 5, 5, 1}, 0, 1, 1, "RGB5_A1"},
    {GL_RGBA4, GL_RGBA, {GL_UNSIGNED_SHORT_4_4_4_4, GL_UNSIGNED_BYTE, 0}, 4, {4, 4, 4, 4}, 0, 1, 1, "RGBA4"},
    {GL_RGB565, GL_RGB, {GL_UNSIGNED_SHORT_5_6_5, GL_UNSIGNED_BYTE, 0}, 3, {5, 6, 5, 0}, 0, 1, 1, "RGB565"},
    {GL_RGBA16F, GL_RGBA, {GL_HALF_FLOAT, GL_FLOAT, 0}, 4, {16, 16, 16, 16}, 1, 1, 1, "RGBA16F"},
    {GL_RGB16F, GL_RGB, {GL_HALF_FLOAT, GL_FLOAT, 0}, 3, {16, 16, 16, 0}, 1, 0, 2, "RGB16F"},
    {GL_RG16F, GL_RG, {GL_HALF_FLOAT, GL_FLOAT, 0}, 2, {16, 16, 0, 0}, 1, 1, 1, "RG16F"},
    {GL_R16F, GL_RED, {GL_HALF_FLOAT, GL_FLOAT, 0}, 1, {16, 0, 0, 0}, 1, 1, 1, "R16F"},
    {GL_R11F_G11F_B10F, GL_RGB, {GL_UNSIGNED_INT_10F_11F_11F_REV, GL_HALF_FLOAT, GL_FLOAT}, 3, {11, 11, 10, 0}, 1, 1, 1, "R11F_G11F_B10F"},
    {GL_RGB9_E5, GL_RGB, {GL_UNSIGNED_INT_5_9_9_9_REV, GL_HALF_FLOAT, GL_FLOAT}, 3, {9, 9, 9, 0}, 1, 0, 0, "RGB9_E5"},
    {GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, {GL_UNSIGNED_SHORT, GL_UNSIGNED_INT, 0}, 1, {16, 0, 0, 0}, 2, 0, 0, "DEPTH_COMPONENT16"},
};
static GLubyte flook[FLEV][8][64][4]; /* level, face or slice, texel */

static UWORD half32(ULONG q) /* q / 32 of 0 to 32 as a half float: exact */
{
    return q == 32 ? 0x3C00 : half_of(q * 8);
}

/* A random texel of format f in type t, exact in every type, and its look */
static GLubyte *ftexel(const struct ffmt *f, GLenum t, GLubyte *d, GLubyte *look)
{
    ULONG q[4], k, w = 0;
    for (k = 0; k < 4; k++) {
        ULONG max = f->kind == 1 ? 32 : (1UL << f->bits[k]) - 1;
        q[k] = f->bits[k] ? rnd(max + 1) : 0;
        look[k] = !f->bits[k] ? (k == 3 ? 255 : 0) : (GLubyte)((q[k] * 510 + max) / (2 * max));
    }
    switch (t) {
    case GL_UNSIGNED_BYTE:
        memcpy(d, look, f->n);
        return d + f->n;
    case GL_HALF_FLOAT:
        for (k = 0; k < f->n; k++)
            ((UWORD *)d)[k] = half32(q[k]);
        return d + f->n * 2;
    case GL_FLOAT:
        for (k = 0; k < f->n; k++)
            ((GLfloat *)d)[k] = (GLfloat)q[k] / 32.0f;
        return d + f->n * 4;
    case GL_UNSIGNED_SHORT_5_6_5:   w = q[0] << 11 | q[1] << 5 | q[2]; break;
    case GL_UNSIGNED_SHORT_4_4_4_4: w = q[0] << 12 | q[1] << 8 | q[2] << 4 | q[3]; break;
    case GL_UNSIGNED_SHORT_5_5_5_1: w = q[0] << 11 | q[1] << 6 | q[2] << 1 | q[3]; break;
    case GL_UNSIGNED_SHORT:         w = q[0]; break;
    case GL_UNSIGNED_INT:           *(ULONG *)d = q[0] << 16 | q[0]; return d + 4;
    case GL_UNSIGNED_INT_2_10_10_10_REV: /* 5 bits as the nearest of 10 */
        for (k = 0; k < 3; k++)
            w |= (q[k] * 2046 + 31) / 62 << (10 * k);
        *(ULONG *)d = w | (q[3] ? 3UL << 30 : 0);
        return d + 4;
    case GL_UNSIGNED_INT_10F_11F_11F_REV:
        *(ULONG *)d = (ULONG)(half32(q[0]) >> 4) | (ULONG)(half32(q[1]) >> 4) << 11 | (ULONG)(half32(q[2]) >> 5) << 22;
        return d + 4;
    case GL_UNSIGNED_INT_5_9_9_9_REV:
        *(ULONG *)d = q[0] * 8 | q[1] * 8 << 9 | q[2] * 8 << 18 | 16UL << 27;
        return d + 4;
    }
    *(UWORD *)d = (UWORD)w;
    return d + 2;
}

static const GLenum ftarget[4] = {GL_TEXTURE_2D, GL_TEXTURE_CUBE_MAP, GL_TEXTURE_2D_ARRAY, GL_TEXTURE_3D};
static const char *const ftname[4] = {"2D", "cube", "array", "3D"};
static int fslices(int g, int l) { return g == 0 ? 1 : g == 1 ? 6 : g == 2 ? 3 : 8 >> l; }

/* Level l of the bound texture: ta and tb the types of its faces in turn (an
 * array or 3D texture: ta alone). how 0: images; 1: empty images in ta, then
 * sub-images in tb; 2: sub-images only (glTexStorage made it) */
static void fgive(const struct ffmt *f, int g, int l, GLenum ta, GLenum tb, int how)
{
    int w = 8 >> l, n = fslices(g, l), k, i;
    if (g < 2) {
        for (k = 0; k < n; k++) {
            GLenum tg = g ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + k : GL_TEXTURE_2D, t = how || (k & 1) ? tb : ta;
            GLubyte *d = tmp;
            for (i = 0; i < w * w; i++)
                d = ftexel(f, t, d, flook[l][k][i]);
            if (how == 1)
                glTexImage2D(tg, l, (GLint)f->in, w, w, 0, f->f, ta, 0);
            if (how)
                glTexSubImage2D(tg, l, 0, 0, w, w, f->f, t, tmp);
            else
                glTexImage2D(tg, l, (GLint)f->in, w, w, 0, f->f, t, tmp);
        }
    } else {
        GLubyte *d = tmp;
        GLenum t = how ? tb : ta;
        for (k = 0; k < n; k++)
            for (i = 0; i < w * w; i++)
                d = ftexel(f, t, d, flook[l][k][i]);
        if (how == 1)
            glTexImage3D(ftarget[g], l, (GLint)f->in, w, w, n, 0, f->f, ta, 0);
        if (how)
            glTexSubImage3D(ftarget[g], l, 0, 0, 0, w, w, n, f->f, t, tmp);
        else
            glTexImage3D(ftarget[g], l, (GLint)f->in, w, w, n, 0, f->f, t, tmp);
    }
}

static const char *const fmt_fs[5] = {
    "#version 300 es\nprecision highp float; precision highp sampler2D; uniform sampler2D s; uniform ivec4 at; out vec4 o;\n"
    "void main() { o = texelFetch(s, ivec2(gl_FragCoord.xy) - at.xy, at.w); }\n",
    "#version 300 es\nprecision highp float; precision highp samplerCube; uniform samplerCube s; uniform ivec4 at; out vec4 o;\n"
    "void main() { vec2 p = (gl_FragCoord.xy - vec2(at.xy)) * 2.0 / float(8 >> at.w) - 1.0;\n"
    "vec3 d = at.z == 0 ? vec3(1.0, -p.y, -p.x) : at.z == 1 ? vec3(-1.0, -p.y, p.x) : at.z == 2 ? vec3(p.x, 1.0, p.y)\n"
    ": at.z == 3 ? vec3(p.x, -1.0, -p.y) : at.z == 4 ? vec3(p.x, -p.y, 1.0) : vec3(-p.x, -p.y, -1.0);\n"
    "o = textureLod(s, d, float(at.w)); }\n",
    "#version 300 es\nprecision highp float; precision highp sampler2DArray; uniform sampler2DArray s; uniform ivec4 at; out vec4 o;\n"
    "void main() { o = texelFetch(s, ivec3(ivec2(gl_FragCoord.xy) - at.xy, at.z), at.w); }\n",
    "#version 300 es\nprecision highp float; precision highp sampler3D; uniform sampler3D s; uniform ivec4 at; out vec4 o;\n"
    "void main() { o = texelFetch(s, ivec3(ivec2(gl_FragCoord.xy) - at.xy, at.z), at.w); }\n",
    /* between four texels, filtered */
    "#version 300 es\nprecision highp float; precision highp sampler2D; uniform sampler2D s; uniform ivec4 at; out vec4 o;\n"
    "void main() { o = textureLod(s, (gl_FragCoord.xy - vec2(at.xy) - 0.5) / 8.0, 0.0); }\n"};
static GLuint fprog[5];
static GLint fat[5];

static void fdraw(int prog, int x, int y, int z, int l, int w)
{
    glUseProgram(fprog[prog]);
    glUniform4i(fat[prog], x, y, z, l);
    glScissor(x, y, w, w);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

static int fsay; /* messages left for a format */
static int fwrong(const char *what, const char *tex, const GLubyte *a, const GLubyte *b)
{
    if (fsay-- > 0) {
        if (a)
            printf("     %s: %s: %d %d %d %d, not %d %d %d %d\n", tex, what, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
        else
            printf("     %s: %s\n", tex, what);
    }
    return 1;
}

/* The bound texture's levels against flook */
static int flevels(int g, const char *tex)
{
    int l, k, i, w, bad = 0;
    char what[60];
    glScissor(0, 0, W, H);
    glClear(GL_COLOR_BUFFER_BIT);
    for (l = 0; l < FLEV; l++)
        for (k = 0, w = 8 >> l; k < fslices(g, l); k++)
            fdraw(g, l * 8, k * 8, k, l, w);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (l = 0; l < FLEV; l++)
        for (k = 0, w = 8 >> l; k < fslices(g, l); k++)
            for (i = 0; i < w * w; i++) {
                const GLubyte *p = px + ((k * 8 + i / w) * W + l * 8 + i % w) * 4;
                if (!near_px(p, flook[l][k][i], 1)) {
                    sprintf(what, "level %d face %d texel %d %d", l, k, i % w, i / w);
                    return bad + fwrong(what, tex, p, flook[l][k][i]);
                }
            }
    return bad;
}

/* The rest of a 2D texture's: filtered between its texels, as a render
 * target, then its levels made by glGenerateMipmap */
static int f2d(const struct ffmt *f, const char *tex)
{
    int bad = 0, i, k;
    GLuint fb;
    GLint red = 0;
    if (f->kind != 2) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        fdraw(4, 64, 0, 0, 0, 8);
        glReadPixels(64, 0, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, px);
        for (i = 0; i < 64 && !bad; i++) {
            int x = i % 8, y = i / 8, x0 = x ? x - 1 : 0, y0 = y ? y - 1 : 0;
            GLubyte c[4];
            for (k = 0; k < 4; k++)
                c[k] = (GLubyte)((flook[0][0][y * 8 + x][k] + flook[0][0][y * 8 + x0][k] + flook[0][0][y0 * 8 + x][k] +
                                  flook[0][0][y0 * 8 + x0][k] + 2) / 4);
            if (!near_px(px + i * 4, c, 2))
                bad += fwrong("filtered", tex, px + i * 4, c);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    if (f->fb < 2 && f->kind != 2) {
        GLint name;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &name);
        glGenFramebuffers(1, &fb);
        glBindFramebuffer(GL_FRAMEBUFFER, fb);
        for (i = 0; i < 2; i++) {
            int ok;
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, (GLuint)name, i);
            ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            if (ok != f->fb)
                bad += fwrong(ok ? "a complete framebuffer" : "an incomplete framebuffer", tex, 0, 0);
            glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_RED_SIZE, &red);
            if (f->fb && red != f->bits[0])
                bad += fwrong("the framebuffer's bits", tex, 0, 0);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fb);
    }
    if (glGetError())
        bad += fwrong("an error before glGenerateMipmap", tex, 0, 0);
    glGenerateMipmap(GL_TEXTURE_2D);
    i = (int)glGetError();
    if (i != (f->mip ? GL_NO_ERROR : GL_INVALID_OPERATION))
        return bad + fwrong(i ? "glGenerateMipmap refused" : "glGenerateMipmap taken", tex, 0, 0);
    if (!f->mip)
        return bad;
    fdraw(0, 80, 0, 0, 1, 4);
    glReadPixels(80, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (i = 0; i < 16; i++) {
        const GLubyte (*q)[4] = (const GLubyte (*)[4])flook[0][0] + i / 4 * 16 + i % 4 * 2;
        GLubyte c[4];
        for (k = 0; k < 4; k++) { /* to a step of the format; one bit of alpha as it comes */
            int m = (q[0][k] + q[1][k] + q[8][k] + q[9][k] + 2) / 4, b = f->bits[k], tol = b > 9 && b < 12 ? 4 : f->kind || !b ? 2 : 255 / ((1 << b) - 1) + 1;
            c[k] = b == 1 || abs(m - (int)px[i * 4 + k]) <= tol ? px[i * 4 + k] : (GLubyte)m;
        }
        if (memcmp(c, px + i * 4, 4))
            return bad + fwrong("glGenerateMipmap's level 1", tex, px + i * 4, c);
    }
    return bad;
}

/* What the table does not allow is refused still, and glCopyTexImage2D's
 * levels in a sized format go with glTexImage2D's */
static void test_fmt_rest(void)
{
    static const GLenum no[][3] = {
        {GL_RGBA16F, GL_RGBA, GL_UNSIGNED_BYTE}, {GL_RGBA4, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1},
        {GL_RGB565, GL_RGB, GL_UNSIGNED_INT_2_10_10_10_REV}, {GL_RGBA8, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV},
        {GL_RGBA4, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV}, {GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_5_9_9_9_REV},
        {GL_RGBA32F, GL_RGBA, GL_HALF_FLOAT}, {GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT},
        {GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_FLOAT}, {GL_RGB5_A1, GL_RGB, GL_UNSIGNED_INT_2_10_10_10_REV}};
    GLuint t[2], fb;
    int i, l, bad = 0;
    glGenTextures(2, t);
    glBindTexture(GL_TEXTURE_2D, t[0]);
    for (i = 0; i < (int)(sizeof(no) / sizeof(no[0])); i++) {
        glTexImage2D(GL_TEXTURE_2D, 0, (GLint)no[i][0], 8, 8, 0, no[i][1], no[i][2], 0);
        if (glGetError() != GL_INVALID_OPERATION)
            printf("     pair %d taken\n", i), bad++;
    }
    check(!bad, "fmt: the types the table does not allow are refused");
    glDeleteTextures(2, t);
    fsay = 6;
    for (i = bad = 0; i < 3; i++) { /* RGB5_A1, RGBA4, RGB565 */
        const struct ffmt *f = &ff[i];
        char tex[60];
        sprintf(tex, "%s copied", f->name);
        glGenTextures(2, t);
        glGenFramebuffers(1, &fb);
        glBindTexture(GL_TEXTURE_2D, t[0]);
        fgive(f, 0, 0, f->t[0], f->t[0], 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, fb);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t[0], 0);
        glBindTexture(GL_TEXTURE_2D, t[1]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        for (l = 1; l < FLEV; l++) {
            int w = 8 >> l, k;
            glCopyTexImage2D(GL_TEXTURE_2D, l, f->in, 1, 0, w, w, 0);
            for (k = 0; k < w * w; k++)
                memcpy(flook[l][0][k], flook[0][0][k / w * 8 + k % w + 1], 4);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        fgive(f, 0, 0, f->t[1], f->t[1], 0);
        bad += flevels(0, tex);
        glDeleteFramebuffers(1, &fb);
        glDeleteTextures(2, t);
    }
    i = (int)glGetError();
    check(!bad && !i, "fmt: levels made by glCopyTexImage2D and glTexImage2D in one sized format go together");
}

static void test_fmt(void)
{
    static const GLfloat cover[6] = {-1, -1, 3, -1, -1, 3};
    static const char *const hows[4] = {"images", "images, the last first", "sub-images", "glTexStorage"};
    int i, g, how, a, b, l;
    for (i = 0; i < 5; i++) {
        if (!(fprog[i] = link2(tex_vs, fmt_fs[i]))) {
            check(0, "fmt: links");
            return;
        }
        fat[i] = glGetUniformLocation(fprog[i], "at");
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, cover);
    glEnableVertexAttribArray(0);
    for (i = 0; i < (int)(sizeof(ff) / sizeof(ff[0])); i++) {
        const struct ffmt *f = &ff[i];
        int n = 0, bad = 0;
        char msg[160], tex[100];
        fsay = 6;
        for (g = 0; g < (f->kind == 2 ? 3 : 4); g++)
            for (how = 0; how < 4; how++)
                for (a = 0; a < 3 && f->t[a]; a++)
                    for (b = 0; b < 3 && f->t[b]; b++) {
                        GLuint t;
                        int one = 0, e;
                        glGenTextures(1, &t);
                        glBindTexture(ftarget[g], t);
                        if (how == 3 && g < 2)
                            glTexStorage2D(ftarget[g], FLEV, f->in, 8, 8);
                        else if (how == 3)
                            glTexStorage3D(ftarget[g], FLEV, f->in, 8, 8, fslices(g, 0));
                        for (l = 0; l < FLEV; l++) {
                            int lv = how == 1 ? FLEV - 1 - l : l;
                            fgive(f, g, lv, f->t[lv & 1 ? b : a], f->t[lv & 1 ? a : b], how > 1 ? how - 1 : 0);
                        }
                        glTexParameteri(ftarget[g], GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
                        glTexParameteri(ftarget[g], GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                        glTexParameteri(ftarget[g], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(ftarget[g], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        sprintf(tex, "%s %s, types %d %d, %s", f->name, ftname[g], a, b, hows[how]);
                        if ((e = (int)glGetError()) != 0) {
                            sprintf(msg, "GL error %x", e);
                            one += fwrong(msg, tex, 0, 0);
                        }
                        one += flevels(g, tex);
                        if (!g && !one)
                            one += f2d(f, tex);
                        while (glGetError())
                            ;
                        glDeleteTextures(1, &t);
                        bad += one != 0;
                        n++;
                    }
        sprintf(msg, "fmt: %s: %d textures, their levels and faces in different types, %d wrong", f->name, n, bad);
        check(!bad, msg);
    }
    test_fmt_rest();
    check(glGetError() == GL_NO_ERROR, "fmt: no GL error left");
    for (i = 0; i < 5; i++)
        glDeleteProgram(fprog[i]);
    glDisableVertexAttribArray(0);
}

/* ---- large static meshes */
#define MESH_N 11003 /* a prime: no layout ends on a strip's end */
struct mesh_arr { int n; GLenum type; GLboolean norm; int stride, off, elems; }; /* off + elems * MESH_N */
static const struct { const char *name; int bytes; struct mesh_arr a[4]; } mesh_lay[] = {
    {"36 bytes: 3 floats, 3, 2, 4 colour bytes", 36, {{3, GL_FLOAT, 0, 36, 0, 0}, {3, GL_FLOAT, 0, 36, 12, 0},
        {2, GL_FLOAT, 0, 36, 24, 0}, {4, GL_UNSIGNED_BYTE, 1, 36, 32, 0}}},
    {"22 bytes: 3 halves, 3 shorts, 2 halves, 4 bytes", 22, {{3, GL_HALF_FLOAT, 0, 22, 0, 0}, {3, GL_SHORT, 1, 22, 6, 0},
        {2, GL_HALF_FLOAT, 0, 22, 12, 0}, {4, GL_BYTE, 1, 22, 16, 0}}},
    {"52 bytes, the arrays in another order", 52, {{3, GL_FLOAT, 0, 52, 40, 0}, {3, GL_FLOAT, 0, 52, 0, 0},
        {2, GL_UNSIGNED_SHORT, 1, 52, 12, 0}, {4, GL_FLOAT, 0, 52, 20, 0}}},
    {"one array after the other", 36, {{3, GL_FLOAT, 0, 0, 0, 0}, {3, GL_FLOAT, 0, 0, 0, 12},
        {2, GL_FLOAT, 0, 0, 0, 24}, {4, GL_UNSIGNED_BYTE, 1, 0, 0, 32}}},
    {"27 bytes, at odd places", 27, {{3, GL_FLOAT, 0, 27, 1, 0}, {3, GL_UNSIGNED_BYTE, 0, 27, 13, 0},
        {2, GL_INT, 0, 27, 16, 0}, {1, GL_UNSIGNED_BYTE, 1, 27, 25, 0}}}};
static const char *mesh_vs = "#version 300 es\nlayout(location = 0) in vec3 p; layout(location = 1) in vec3 n;\n"
                             "layout(location = 2) in vec2 t; layout(location = 3) in vec4 c;\n"
                             "out vec3 op; out vec3 on; out vec2 ot; out vec4 oc;\n"
                             "void main() { op = p; on = n; ot = t; oc = c; gl_Position = vec4(p, 1.0); }\n";
static const char *mesh_fs = "#version 300 es\nprecision highp float; out vec4 o; void main() { o = vec4(1.0); }\n";
static GLuint mesh_link(void)
{
    static const char *const out[4] = {"op", "on", "ot", "oc"};
    GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER), p = glCreateProgram();
    GLint ok = 0;
    glShaderSource(v, 1, &mesh_vs, 0);
    glShaderSource(f, 1, &mesh_fs, 0);
    glCompileShader(v);
    glCompileShader(f);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glTransformFeedbackVaryings(p, 4, out, GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}

/* n random bytes that are usual numbers in every type read */
static void mesh_fill(int lay, GLubyte *d, ULONG first, ULONG n)
{
    ULONG i, j;
    int k;
    for (i = first; i < first + n; i++)
        for (k = 0; k < 4; k++) {
            const struct mesh_arr *a = &mesh_lay[lay].a[k];
            int es = a->type == GL_FLOAT || a->type == GL_INT ? 4 : a->type == GL_BYTE || a->type == GL_UNSIGNED_BYTE ? 1 : 2;
            GLubyte *e = d + a->off + a->elems * MESH_N + i * (ULONG)(a->stride ? a->stride : a->n * es);
            for (j = 0; j < (ULONG)a->n; j++, e += es) {
                GLfloat f = ((GLfloat)(LONG)rnd(200001) - 100000.0f) / 256.0f;
                UWORD h = (UWORD)(rnd(2) << 15 | (rnd(28) + 1) << 10 | rnd(1024));
                LONG w = (LONG)rnd(2000001) - 1000000;
                if (es == 1)
                    *e = (GLubyte)w;
                else if (es == 2)
                    memcpy(e, a->type == GL_HALF_FLOAT ? (void *)&h : (void *)((UWORD *)&w + 1), 2);
                else
                    memcpy(e, a->type == GL_FLOAT ? (void *)&f : (void *)&w, 4);
            }
        }
}

/* Component j of an element as the shader reads it */
static GLfloat mesh_value(const struct mesh_arr *a, const GLubyte *e, int j)
{
    GLfloat f;
    UWORD h;
    LONG w;
    switch (a->type) {
    case GL_FLOAT:
        memcpy(&f, e + 4 * j, 4);
        return f;
    case GL_INT: {
        volatile GLfloat rounded; /* the FPU's registers keep more */
        memcpy(&w, e + 4 * j, 4);
        rounded = (GLfloat)w;
        return rounded;
    }
    case GL_HALF_FLOAT: {
        union { ULONG u; GLfloat f; } c;
        memcpy(&h, e + 2 * j, 2);
        c.u = (ULONG)(h & 0x8000) << 16 | (((ULONG)(h & 0x7fff) << 13) + 0x38000000UL);
        return c.f;
    }
    case GL_UNSIGNED_SHORT:
    case GL_SHORT:
        memcpy(&h, e + 2 * j, 2);
        f = a->type == GL_SHORT ? (GLfloat)(WORD)h : (GLfloat)h;
        return !a->norm ? f : a->type == GL_UNSIGNED_SHORT ? f / 65535.0f : f < -32767.0f ? -1.0f : f / 32767.0f;
    case GL_BYTE:
        f = (GLfloat)(BYTE)e[j];
        return !a->norm ? f : f < -127.0f ? -1.0f : f / 127.0f;
    default:
        return a->norm ? (GLfloat)e[j] / 255.0f : (GLfloat)e[j];
    }
}

static void mesh_arrays(int lay, const GLuint *b, ULONG first)
{
    int k;
    glBindBuffer(GL_ARRAY_BUFFER, b[0]);
    for (k = 0; k < 4; k++) {
        const struct mesh_arr *a = &mesh_lay[lay].a[k];
        int es = a->type == GL_FLOAT || a->type == GL_INT ? 4 : a->type == GL_BYTE || a->type == GL_UNSIGNED_BYTE ? 1 : 2;
        glVertexAttribPointer((GLuint)k, a->n, a->type, a->norm, a->stride,
                              (const void *)(a->off + a->elems * MESH_N + first * (ULONG)(a->stride ? a->stride : a->n * es)));
        glEnableVertexAttribArray((GLuint)k);
    }
}

/* The vertices from `first` of the arrays on, `n` of them, drawn and given back */
static int mesh_right(int lay, const GLubyte *d, ULONG first, ULONG n, const char *what)
{
    static const int comps[4] = {3, 3, 2, 4}, at[4] = {0, 3, 6, 8};
    const GLfloat *r;
    ULONG i, bad = 0;
    int k, j;
    glBeginTransformFeedback(GL_POINTS);
    glDrawArrays(GL_POINTS, 0, (GLsizei)n);
    glEndTransformFeedback();
    if (!(r = glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, (GLsizeiptr)(n * 48), GL_MAP_READ_BIT))) {
        printf("     no mapping\n");
        return 0;
    }
    for (i = 0; i < n; i++, r += 12)
        for (k = 0; k < 4; k++) {
            const struct mesh_arr *a = &mesh_lay[lay].a[k];
            int es = a->type == GL_FLOAT || a->type == GL_INT ? 4 : a->type == GL_BYTE || a->type == GL_UNSIGNED_BYTE ? 1 : 2;
            const GLubyte *e = d + a->off + a->elems * MESH_N + (first + i) * (ULONG)(a->stride ? a->stride : a->n * es);
            for (j = 0; j < comps[k]; j++) {
                GLfloat w = j < a->n ? mesh_value(a, e, j) : j == 3 ? 1.0f : 0.0f, g = r[at[k] + j], x = g - w;
                if ((a->norm ? x > 1e-6f || x < -1e-6f : x != 0.0f) && bad++ < 3)
                    printf("     %s, %s: vertex %lu array %d.%d: %ld, not %ld (millionths)\n", mesh_lay[lay].name, what,
                           (unsigned long)i, k, j, (long)(g * 1e6f), (long)(w * 1e6f));
            }
        }
    glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
    return !bad;
}

static void mesh_prepare(int on)
{
    if (on)
        aglSetParamsTags2(OGLES3_CCT_PISTORM_PREPARE_VERTEX_ARRAY, 0UL, TAG_DONE);
}

static void test_mesh(void)
{
    const ULONG strip = 128UL << 10;
    GLubyte *d = malloc(52UL * MESH_N + 64);
    GLuint p = mesh_link(), b, x;
    char msg[120];
    int lay, way, ok, k;
    if (!p || !d) {
        check(0, "mesh: links, memory");
        return;
    }
    glUseProgram(p);
    glGenBuffers(1, &x);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, x);
    glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 48UL * MESH_N, 0, GL_DYNAMIC_READ);
    glEnable(GL_RASTERIZER_DISCARD);
    for (lay = 0; lay < (int)(sizeof(mesh_lay) / sizeof(mesh_lay[0])); lay++)
        for (way = 0; way < 2; way++) {
            ULONG bytes = (ULONG)mesh_lay[lay].bytes, size = bytes * MESH_N + 5, v; /* 5 bytes that are no vertex */
            memset(d, 0x11, size);
            mesh_fill(lay, d, 0, MESH_N);
            glGenBuffers(1, &b);
            mesh_arrays(lay, &b, 0);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)size, d, GL_STATIC_DRAW);
            mesh_prepare(way);
            ok = mesh_right(lay, d, 0, MESH_N, "new");
            /* changed across the first strip's end, then a little at the last vertices */
            v = strip / bytes - 40;
            mesh_fill(lay, d, v, 200);
            glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)size, d);
            mesh_prepare(way);
            ok = ok && mesh_right(lay, d, 0, MESH_N, "changed");
            memset(d + strip - 77, 0x3f, 300);
            memset(d + size - 9, 0x3e, 9);
            glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)(strip - 77), 300, d + strip - 77);
            glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)(size - 9), 9, d + size - 9);
            ok = ok && mesh_right(lay, d, 0, MESH_N, "changed in place");
            /* given anew, the arrays from a later vertex on */
            mesh_fill(lay, d, 0, MESH_N);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)size, d, GL_STATIC_DRAW);
            mesh_arrays(lay, &b, 1234);
            mesh_prepare(way);
            ok = ok && mesh_right(lay, d, 1234, MESH_N - 1234, "from a later vertex on");
            sprintf(msg, "mesh: %s, %s", mesh_lay[lay].name, way ? "prepared" : "at the draw");
            check(ok && glGetError() == GL_NO_ERROR, msg);
            glDeleteBuffers(1, &b);
        }
    /* More layouts than a buffer keeps copies for (8): the first array's place moves */
    mesh_fill(0, d, 0, MESH_N);
    glGenBuffers(1, &b);
    mesh_arrays(0, &b, 0);
    glBufferData(GL_ARRAY_BUFFER, 36L * MESH_N, d, GL_STATIC_DRAW);
    for (ok = 1, k = 0; k < 14; k++) {
        int c = k * 5 % 33, i;
        glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, 36, (const void *)(ULONG)c);
        if (k & 1)
            mesh_prepare(1);
        glBeginTransformFeedback(GL_POINTS);
        glDrawArrays(GL_POINTS, 0, MESH_N);
        glEndTransformFeedback();
        {
            const GLfloat *r = glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 48L * MESH_N, GL_MAP_READ_BIT);
            for (i = 0; r && i < MESH_N && ok; i++)
                for (way = 0; way < 12 && ok; way++) {
                    GLfloat w;
                    if (way < 8)
                        memcpy(&w, d + i * 36 + way * 4, 4);
                    else
                        w = (GLfloat)d[i * 36 + c + way - 8] / 255.0f;
                    w -= r[i * 12 + way];
                    if (w > 1e-6f || w < -1e-6f) {
                        printf("     layout %d: vertex %d component %d\n", k, i, way);
                        ok = 0;
                    }
                }
            ok = ok && r;
            glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
        }
    }
    check(ok && glGetError() == GL_NO_ERROR, "mesh: more layouts than copies kept");
    glDeleteBuffers(1, &b);
    for (k = 0; k < 4; k++)
        glDisableVertexAttribArray((GLuint)k);
    glDisable(GL_RASTERIZER_DISCARD);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
    glDeleteBuffers(1, &x);
    glDeleteProgram(p);
    free(d);
}

static LONG ms(void) /* by the clock, in steps of 20 */
{
    struct DateStamp d;
    DateStamp(&d);
    return d.ds_Minute * 60000 + d.ds_Tick * 20;
}

int main(int argc, char **argv)
{
    LONG t0 = ms(), t1;
    struct BitMap *bm = 0;
    void *ctx = 0;
    ULONG err = 0;
    const char *only = 0;
    int i, frames = 0, rc = 20;
    for (i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "TEST=", 5))
            only = argv[i] + 5;
        else if (!strncmp(argv[i], "SEED=", 5))
            seed = (ULONG)atol(argv[i] + 5) * 2654435UL + 1;
        else if (!strncmp(argv[i], "FRAMES=", 7))
            frames = atoi(argv[i] + 7);
    }
    if ((GfxBase = (struct GfxBase *)OpenLibrary((STRPTR) "graphics.library", 39)))
        bm = AllocBitMap(W, H, 32, BMF_MINPLANES | BMF_SPECIALFMT | SHIFT_PIXFMT(PIXFMT_BGRA32), 0);
    if (!bm || !OGLES3Open()) {
        printf("needs a 32-bit bitmap and ogles3.library\n");
        goto out;
    }
    ctx = aglCreateContextTags2(&err, OGLES2_CCT_BITMAP, (ULONG)bm, OGLES2_CCT_DEPTH, 24, OGLES2_CCT_STENCIL, 8,
                                OGLES2_CCT_VSYNC, FALSE, TAG_DONE);
    if (!ctx) {
        printf("aglCreateContext2 failed (%lu)\n", (unsigned long)err);
        goto out;
    }
    aglMakeCurrent(ctx);
    printf("m8_updates %s\n", (const char *)glGetString(GL_VERSION));
    t1 = ms();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glEnable(GL_SCISSOR_TEST);
    if (!only || !strcmp(only, "ubo"))
        test_ubo(frames ? frames : 40);
    if (!only || !strcmp(only, "vbo"))
        test_vbo(frames ? frames : 60);
    if (!only || !strcmp(only, "tex"))
        test_tex(frames ? frames : 60);
    if (!only || !strcmp(only, "mesh"))
        test_mesh();
    if (!only || !strcmp(only, "fmt"))
        test_fmt();
    printf("%d checks, %d failed (%ld ms to start, %ld ms)\n", checks, failures, (long)(t1 - t0), (long)(ms() - t1));
    rc = failures ? 10 : 0;
out:
    if (ctx)
        aglDestroyContext(ctx);
    OGLES3Close();
    if (bm) {
        WaitBlit();
        FreeBitMap(bm);
    }
    if (GfxBase)
        CloseLibrary((struct Library *)GfxBase);
    return rc;
}
