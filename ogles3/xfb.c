/*
 * Transform feedback (ES 3.0 2.15; docs/GLES3_PLAN.md stage C item 1): the
 * objects (glGenTransformFeedbacks and friends), glBeginTransformFeedback,
 * pause, resume and end, and the packets around a draw that feeds back.
 * Objects are a context's own, not shared (ES 3.0 appendix D); each holds
 * the indexed GL_TRANSFORM_FEEDBACK_BUFFER bindings (buffer.c binds them
 * through ogles2_xfb_bindings).
 *
 * The binning (coordinate) shader writes the varyings: the program's file
 * has its specs (TRANSFORM_FEEDBACK_OUTPUT_DATA_SPECs) and its binning
 * variants output them (v3dp/FORMAT.md, TRANSFORM_FEEDBACK). A draw that
 * feeds back gets the specs and each buffer's address and room, as Mesa's
 * v3dx_emit.c gives them, and TRANSFORM_FEEDBACK_FLUSH_AND_COUNT after its
 * primitives (Mesa v3dx_draw.c: else the GPU may hang); the job's binning
 * list ends with PRIMITIVE_COUNTS_FEEDBACK and the specs turned off (Mesa's
 * v3dx_job.c, SWVC5-718). ES 3.0 lets no draw feed back an indexed draw, a
 * primitive mode other than the one begun with, or more vertices than the
 * buffers hold (GL_INVALID_OPERATION), so the CPU knows what each draw
 * writes: the next draw's offsets and the primitives-written query count
 * it, without reading the GPU's counts back. The buffers' GPU copies are
 * their 32-bit words (buffer.c), which the CPU waits for and takes back at
 * its next access (ogles2_buffer_cpu). A geometry shader's draw
 * (EXT_geometry_shader) writes what the CPU cannot know: its job is its
 * own and is flushed after it, and the binner's counts read back
 * (ogles2_xfb_gpu_counts, as Mesa's
 * v3d_read_and_accumulate_primitive_counters).
 */
#include <exec/memory.h>
#include <proto/exec.h>
#include <string.h>
#include "ogles3_internal.h"
#include "v3d_context.h"
#include "v3d_commands.h"
#include "v3d_clbuf.h"
#include "v3d_hw.h"

struct OGLES3Xfb
{
    GLuint name;
    BOOL bound_once;                  /* it exists once bound (glIsTransformFeedback) */
    BOOL active, paused;
    GLenum mode;                      /* glBeginTransformFeedback's primitive mode */
    struct OGLES3Program *program;    /* the program it began with (active only) */
    ULONG written[OGLES3_MAX_XFB_BUFFERS]; /* vertices written into each buffer since it began */
    struct OGLES3XfbBinding bind[OGLES3_MAX_XFB_BUFFERS];
};

struct OGLES3XfbState
{
    struct OGLES3Xfb **tab;           /* by name (glGenTransformFeedbacks'), slot 0 unused */
    GLuint ntab;
    struct OGLES3Xfb zero;            /* object 0, the default */
    struct OGLES3Xfb *bound;          /* never NULL once made: &zero or a named one */
    v3d_mem counts;                   /* PRIMITIVE_COUNTS_FEEDBACK's words (read after a geometry
                                       * shader's draw only) */
    BOOL specs_on;                    /* the open job's last specs packet enabled feedback */
};

static struct OGLES3XfbState *xs_get(struct OGLES3Context *ctx)
{
    if (!ctx->xfb && (ctx->xfb = AllocVec(sizeof(struct OGLES3XfbState), MEMF_ANY | MEMF_CLEAR)))
        ctx->xfb->bound = &ctx->xfb->zero;
    return ctx->xfb;
}

static struct OGLES3Xfb *by_name(struct OGLES3XfbState *xs, GLuint name)
{
    return name && name < xs->ntab ? xs->tab[name] : 0;
}

/* The bound object, or NULL if none was ever made (object 0, inactive). */
static const struct OGLES3Xfb *cur(const struct OGLES3Context *ctx)
{
    return ctx->xfb ? ctx->xfb->bound : 0;
}

struct OGLES3XfbBinding *ogles2_xfb_bindings(struct OGLES3Context *ctx)
{
    struct OGLES3XfbState *xs = xs_get(ctx);
    return xs ? xs->bound->bind : 0;
}

BOOL ogles2_xfb_active(const struct OGLES3Context *ctx)
{
    const struct OGLES3Xfb *o = cur(ctx);
    return o && o->active;
}

BOOL ogles2_xfb_drawing(const struct OGLES3Context *ctx)
{
    const struct OGLES3Xfb *o = cur(ctx);
    return o && o->active && !o->paused;
}

BOOL ogles2_xfb_program_busy(const struct OGLES3Context *ctx, const struct OGLES3Program *p)
{
    const struct OGLES3XfbState *xs = ctx->xfb;
    GLuint i;
    if (!xs)
        return FALSE;
    if (xs->zero.active && xs->zero.program == p)
        return TRUE;
    for (i = 1; i < xs->ntab; i++)
        if (xs->tab[i] && xs->tab[i]->active && xs->tab[i]->program == p)
            return TRUE;
    return FALSE;
}

static BOOL holds(const struct OGLES3Xfb *o, const struct OGLES3Buffer *b)
{
    int k;
    for (k = 0; k < OGLES3_MAX_XFB_BUFFERS; k++)
        if (o->bind[k].b == b)
            return TRUE;
    return FALSE;
}

BOOL ogles2_xfb_uses_buffer(const struct OGLES3Context *ctx, const struct OGLES3Buffer *b)
{
    const struct OGLES3XfbState *xs = ctx->xfb;
    GLuint i;
    if (!xs)
        return FALSE;
    if (holds(&xs->zero, b))
        return TRUE;
    for (i = 1; i < xs->ntab; i++)
        if (xs->tab[i] && holds(xs->tab[i], b))
            return TRUE;
    return FALSE;
}

/* An object's references go (deleted, or the context freed). */
static void drop_refs(struct OGLES3Context *ctx, struct OGLES3Xfb *o)
{
    struct OGLES3Program *p = o->program;
    int k;
    o->active = o->paused = FALSE;
    o->program = 0;
    ogles2_program_unref(ctx, p);
    /* each buffer once, after every reference went: one bound at two
     * indices was freed twice (as draw.c's vab_refresh) */
    for (k = 0; k < OGLES3_MAX_XFB_BUFFERS; k++) {
        struct OGLES3Buffer *b = o->bind[k].b;
        int j;
        if (!b)
            continue;
        for (j = k; j < OGLES3_MAX_XFB_BUFFERS; j++)
            if (o->bind[j].b == b)
                o->bind[j].b = 0;
        ogles2_buffer_release(ctx, b);
    }
}

void ogles2_xfbs_free(struct OGLES3Context *ctx)
{
    struct OGLES3XfbState *xs = ctx->xfb;
    GLuint i;
    if (!xs)
        return;
    for (i = 1; i < xs->ntab; i++)
        if (xs->tab[i]) {
            drop_refs(ctx, xs->tab[i]);
            FreeVec(xs->tab[i]);
        }
    drop_refs(ctx, &xs->zero);
    if (xs->tab)
        FreeVec(xs->tab);
    if (xs->counts.hostptr)
        v3d_mem_free(ogles2_device(), &xs->counts);
    FreeVec(xs);
    ctx->xfb = 0;
}

/* ---- the objects ---- */

void ogles2_glGenTransformFeedbacks(struct OGLES3Context *ctx, GLsizei n, GLuint *ids)
{
    struct OGLES3XfbState *xs;
    GLsizei k;
    GLuint i = 1, nn, j;
    if (!ogles2_es3_entry(ctx))
        return;
    if (n < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(xs = xs_get(ctx))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (k = 0; k < n; k++) {
        struct OGLES3Xfb *o, **tab;
        while (i < xs->ntab && xs->tab[i])
            i++;
        if (i >= xs->ntab) { /* the table grows */
            nn = xs->ntab ? xs->ntab * 2 : 32;
            if (i >= OGLES3_NEAR_NAMES || !(tab = AllocVec(nn * sizeof(*tab), MEMF_ANY | MEMF_CLEAR))) {
                ogles2_error(ctx, GL_OUT_OF_MEMORY);
                return;
            }
            for (j = 0; j < xs->ntab; j++)
                tab[j] = xs->tab[j];
            if (xs->tab)
                FreeVec(xs->tab);
            xs->tab = tab;
            xs->ntab = nn;
        }
        if (!(o = AllocVec(sizeof(*o), MEMF_ANY | MEMF_CLEAR))) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
        o->name = i;
        xs->tab[i] = o;
        if (ids)
            ids[k] = i;
    }
}

void ogles2_glDeleteTransformFeedbacks(struct OGLES3Context *ctx, GLsizei n, const GLuint *ids)
{
    ogles2_labels_forget(ctx, GL_TRANSFORM_FEEDBACK, n, ids); /* KHR_debug's labels of the names */
    struct OGLES3XfbState *xs;
    GLsizei k;
    if (!ogles2_es3_entry(ctx))
        return;
    if (n < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!ids || !(xs = ctx->xfb))
        return;
    /* ES 3.0 2.15.1: an active object is not deleted (none of them is) */
    for (k = 0; k < n; k++) {
        struct OGLES3Xfb *o = by_name(xs, ids[k]);
        if (o && o->active) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
    }
    for (k = 0; k < n; k++) {
        struct OGLES3Xfb *o = by_name(xs, ids[k]);
        if (!o)
            continue;
        if (xs->bound == o)
            xs->bound = &xs->zero;
        xs->tab[o->name] = 0;
        drop_refs(ctx, o);
        FreeVec(o);
    }
}

GLboolean ogles2_glIsTransformFeedback(struct OGLES3Context *ctx, GLuint id)
{
    struct OGLES3Xfb *o;
    if (!ogles2_es3_entry(ctx) || !ctx->xfb)
        return GL_FALSE;
    o = by_name(ctx->xfb, id);
    return o && o->bound_once ? GL_TRUE : GL_FALSE;
}

void ogles2_glBindTransformFeedback(struct OGLES3Context *ctx, GLenum target, GLuint id)
{
    struct OGLES3XfbState *xs;
    struct OGLES3Xfb *o;
    if (!ogles2_es3_entry(ctx))
        return;
    if (target != GL_TRANSFORM_FEEDBACK) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!(xs = xs_get(ctx))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    o = id ? by_name(xs, id) : &xs->zero;
    /* a name glGenTransformFeedbacks did not give; or the bound object is
     * active and not paused (ES 3.0 2.15.1) */
    if (!o || (xs->bound->active && !xs->bound->paused)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    o->bound_once = TRUE;
    xs->bound = o;
}

/* ---- feedback begun, paused, resumed, ended ---- */

/* The buffers program p's varyings go to: bit k for buffer k. */
static ULONG used_buffers(const struct OGLES3Program *p)
{
    const struct OGLES3ImageXfb *x = p && p->image ? p->image->xfb : 0;
    ULONG m = 0;
    int k;
    for (k = 0; x && k < OGLES3_MAX_XFB_BUFFERS; k++)
        if (x->stride[k])
            m |= 1UL << k;
    return m;
}

void ogles2_glBeginTransformFeedback(struct OGLES3Context *ctx, GLenum primitiveMode)
{
    struct OGLES3XfbState *xs;
    struct OGLES3Xfb *o;
    ULONG m;
    int k;
    if (!ogles2_es3_entry(ctx))
        return;
    if (primitiveMode != GL_POINTS && primitiveMode != GL_LINES && primitiveMode != GL_TRIANGLES) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!(xs = xs_get(ctx))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    o = xs->bound;
    /* ES 3.0 2.15.2: not active already; a program with varyings to feed
     * back; a buffer bound to each binding they go to */
    m = used_buffers(ctx->program);
    if (o->active || !m) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    for (k = 0; k < OGLES3_MAX_XFB_BUFFERS; k++)
        if ((m & (1UL << k)) && !o->bind[k].b) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
    o->active = TRUE;
    ctx->xfb_begun = TRUE;
    ogles2_draw_rare = 1;
    o->paused = FALSE;
    o->mode = primitiveMode;
    o->program = ctx->program;
    memset(o->written, 0, sizeof(o->written));
}

void ogles2_glEndTransformFeedback(struct OGLES3Context *ctx)
{
    struct OGLES3Xfb *o;
    struct OGLES3Program *p;
    if (!ogles2_es3_entry(ctx))
        return;
    if (!ctx->xfb || !(o = ctx->xfb->bound)->active) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    p = o->program;
    o->active = o->paused = FALSE;
    o->program = 0;
    ogles2_program_unref(ctx, p); /* deleted while feedback ran */
}

void ogles2_glPauseTransformFeedback(struct OGLES3Context *ctx)
{
    struct OGLES3Xfb *o;
    if (!ogles2_es3_entry(ctx))
        return;
    if (!ctx->xfb || !(o = ctx->xfb->bound)->active || o->paused) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    o->paused = TRUE;
}

void ogles2_glResumeTransformFeedback(struct OGLES3Context *ctx)
{
    struct OGLES3Xfb *o;
    if (!ogles2_es3_entry(ctx))
        return;
    /* ES 3.0 2.15.2: and with the program it began with in use */
    if (!ctx->xfb || !(o = ctx->xfb->bound)->active || !o->paused || ctx->program != o->program) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    o->paused = FALSE;
}

/* GL_TRANSFORM_FEEDBACK_BINDING, _ACTIVE, _PAUSED (state.c) */
GLuint ogles2_xfb_bound_name(const struct OGLES3Context *ctx)
{
    const struct OGLES3Xfb *o = cur(ctx);
    return o ? o->name : 0;
}

BOOL ogles2_xfb_paused(const struct OGLES3Context *ctx)
{
    const struct OGLES3Xfb *o = cur(ctx);
    return o && o->active && o->paused;
}

/* ---- draws ---- */

/* The vertices feedback writes for `count` of `mode`: each primitive's own
 * (Mesa's u_stream_outputs_for_vertices; the strips, loops and fans only
 * with EXT_geometry_shader). Keep this separate from the instance multiply:
 * GCC 16 otherwise emits muls.l followed by a register shift for line
 * strips, the sequence tools/check_mulshift.py rejects on Emu68. */
static __attribute__((noinline)) ULONG verts(GLenum mode, GLsizei count)
{
    ULONG n = (ULONG)count;
    switch (mode) {
    case GL_TRIANGLES:      return n - n % 3;
    case GL_LINES:          return n & ~1UL;
    case GL_LINE_STRIP:     return n >= 2 ? 2 * (n - 1) : 0;
    case GL_LINE_LOOP:      return n >= 2 ? 2 * n : 0;
    case GL_TRIANGLE_STRIP:
    case GL_TRIANGLE_FAN:   return n >= 3 ? 3 * (n - 2) : 0;
    default:                return n;
    }
}

/* The mode feedback begins with that a draw mode's primitives are. */
static GLenum xfb_class(GLenum mode)
{
    return mode == GL_POINTS ? GL_POINTS : mode <= GL_LINE_STRIP ? GL_LINES : GL_TRIANGLES;
}

/* Binding k's room in bytes. */
static ULONG room(const struct OGLES3XfbBinding *r)
{
    ULONG size = r->b ? ogles2_buffer_size(r->b) : 0; /* deleted since it began: none */
    if (r->offset >= size)
        return 0;
    return r->size && r->size < size - r->offset ? r->size : size - r->offset;
}

/* Room in every buffer for what `count` of `mode` (non-indexed, with no
 * geometry shader) writes `instances` times. */
BOOL ogles2_xfb_fits(struct OGLES3Context *ctx, GLenum mode, GLsizei count, GLsizei instances)
{
    struct OGLES3Xfb *o = ctx->xfb->bound;
    const struct OGLES3ImageXfb *x = o->program && o->program->image ? o->program->image->xfb : 0;
    ULONG n = verts(mode, count) * (ULONG)(instances > 0 ? instances : 0);
    int k;
    if (!x)
        return FALSE;
    for (k = 0; k < OGLES3_MAX_XFB_BUFFERS; k++)
        if (x->stride[k] && (o->written[k] + n) * x->stride[k] * 4 > room(&o->bind[k]))
            return FALSE;
    return TRUE;
}

BOOL ogles2_xfb_draw_ok(struct OGLES3Context *ctx, GLenum mode, GLsizei count, GLsizei instances)
{
    struct OGLES3Xfb *o;
    const struct OGLES3ImageXfb *x;
    if (!ogles2_xfb_drawing(ctx))
        return TRUE;
    o = ctx->xfb->bound;
    x = o->program && o->program->image ? o->program->image->xfb : 0;
    /* EXT_geometry_shader: the geometry shader's output the mode begun
     * with; no room checked (what it writes is not known: the binner
     * stops at each buffer's end, ES 3.2 12.1.2) */
    if (x && o->program->image->geometry) {
        GLenum go = o->program->image->gs_out;
        if ((go == GL_POINTS ? GL_POINTS : go == GL_LINE_STRIP ? GL_LINES : GL_TRIANGLES) != o->mode) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return FALSE;
        }
        return TRUE;
    }
    /* ES 3.0 2.15.2: the mode begun with, and room for every vertex;
     * EXT_geometry_shader's relaxation (ES 3.1 contexts offer it): a strip,
     * loop or fan of the primitives begun with too */
    if (!x || (mode != o->mode && (!ogles2_es31(ctx) || xfb_class(mode) != o->mode))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return FALSE;
    }
    /* EXT_geometry_shader: no room is no error, the writes stop at a
     * buffer's end (ES 3.2 12.1.2; draw.c then reads the binner's counts) */
    if (!ogles2_es31(ctx) && !ogles2_xfb_fits(ctx, mode, count, instances)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return FALSE;
    }
    return TRUE;
}

static void put32(UBYTE *p, ULONG w)
{
    p[0] = (UBYTE)w;
    p[1] = (UBYTE)(w >> 8);
    p[2] = (UBYTE)(w >> 16);
    p[3] = (UBYTE)(w >> 24);
}

/* Before a draw's primitives, after its state (draw.c's emit_state): with
 * feedback on, its specs (those for points of a vertex shader that writes
 * gl_PointSize with `psiz`) and each buffer's address and room; else
 * feedback off again if a draw of the job turned it on. TRUE: it feeds back. */
BOOL ogles2_xfb_before_draw(struct OGLES3Context *ctx, GLenum mode, BOOL psiz)
{
    V3DContext *v = ctx->v3d;
    struct OGLES3XfbState *xs = ctx->xfb;
    struct OGLES3Xfb *o;
    const struct OGLES3ImageXfb *x;
    UBYTE *p;
    int k;
    if (!ogles2_xfb_drawing(ctx)) {
        if (xs && xs->specs_on && ctx->job_xfb) {
            TransformFeedbackSpecs(v, FALSE, 0);
            xs->specs_on = FALSE;
        }
        return FALSE;
    }
    o = xs->bound;
    x = o->program->image->xfb;
    if (!(p = v3d_buffer_claim_memory(v->current_buf, 2 + 2 * (ULONG)x->nspecs)))
        return FALSE;
    p[0] = v3d_OP_TRANSFORM_FEEDBACK_SPECS;
    p[1] = (UBYTE)(0x80 | x->nspecs); /* enable, then the count */
    for (k = 0; k < x->nspecs; k++) {
        UWORD s = psiz && mode == GL_POINTS ? x->specs_psiz[k] : x->specs[k];
        p[2 + 2 * k] = (UBYTE)s;
        p[3 + 2 * k] = (UBYTE)(s >> 8);
    }
    for (k = 0; k < OGLES3_MAX_XFB_BUFFERS; k++) {
        const struct OGLES3XfbBinding *r = &o->bind[k];
        ULONG done = o->written[k] * x->stride[k] * 4, words, addr;
        if (!x->stride[k])
            continue;
        if (!(addr = ogles2_buffer_xfb(ctx, r->b)) || !(p = v3d_buffer_claim_memory(v->current_buf, 9)))
            return FALSE;
        words = (room(r) - done) / 4;
        p[0] = v3d_OP_TRANSFORM_FEEDBACK_BUFFER;
        put32(p + 1, (ULONG)k | words << 2);
        put32(p + 5, addr + r->offset + done);
    }
    xs->specs_on = TRUE;
    ctx->job_xfb = TRUE;
    return TRUE;
}

/* After the primitives of a draw that fed back: the flush Mesa emits (else
 * the GPU may hang at the next specs), the vertices written counted. */
void ogles2_xfb_after_draw(struct OGLES3Context *ctx, GLenum mode, GLsizei count, GLsizei instances)
{
    struct OGLES3Xfb *o = ctx->xfb->bound;
    const struct OGLES3ImageXfb *x = o->program->image->xfb;
    ULONG n = verts(mode, count) * (ULONG)instances;
    int k;
    DoCommand(ctx->v3d, v3d_OP_TRANSFORM_FEEDBACK_FLUSH_AND_COUNT);
    ctx->xfb_draws++; /* a later draw of the job reading what it wrote waits (draw.c, xfb_wait) */
    for (k = 0; k < OGLES3_MAX_XFB_BUFFERS; k++)
        if (x->stride[k])
            o->written[k] += n;
    ogles2_query_xfb_add(ctx, n / (o->mode == GL_TRIANGLES ? 3 : o->mode == GL_LINES ? 2 : 1));
}

/* PRIMITIVE_COUNTS_FEEDBACK's seven words, at a 32-byte boundary (0-3 the
 * words written into each buffer, 4 the primitives generated, 5 those
 * written, 6 those that did not fit); NULL: no memory. */
static volatile ULONG *counts_words(struct OGLES3XfbState *xs)
{
    if (!xs->counts.hostptr && v3d_mem_alloc(ogles2_device(), &xs->counts, 96) < 0) {
        memset(&xs->counts, 0, sizeof(xs->counts));
        return 0;
    }
    return (volatile ULONG *)(((ULONG)xs->counts.hostptr + 31) & ~31UL);
}

/* The end of the open job's binning list, before its FLUSH (job.c): after
 * feedback, the primitive counts stored (and zeroed: each job's its own;
 * read after a geometry shader's draw) and the specs off, so the feedback
 * block finishes before the next job begins (Mesa's v3dx_job.c,
 * SWVC5-718). */
void ogles2_xfb_job_end(struct OGLES3Context *ctx)
{
    struct OGLES3XfbState *xs = ctx->xfb;
    volatile ULONG *w;
    UBYTE *p;
    BOOL fed = ctx->job_xfb;
    if (!fed && !ctx->job_counts) /* a draw counted by the GPU (ogles2_xfb_gpu_counts) stores them too */
        return;
    ctx->job_xfb = FALSE;
    ctx->job_counts = FALSE;
    if (!xs)
        return;
    if ((w = counts_words(xs)) != 0 && (p = v3d_buffer_claim_memory(ctx->v3d->current_buf, 5))) {
        p[0] = v3d_OP_PRIMITIVE_COUNTS_FEEDBACK;
        put32(p + 1, (ULONG)w | v3d_STORE_PRIMITIVE_COUNTS_AND_ZERO);
    }
    if (fed) {
        xs->specs_on = FALSE;
        TransformFeedbackSpecs(ctx->v3d, FALSE, 0);
    }
}

/* After the primitives of a draw whose counts only the binner knows (its
 * job its own: draw.c flushed the open one before it): a geometry shader's
 * that fed back (`fed`), or one GL_PRIMITIVES_GENERATED counts (a
 * geometry shader's, a restarted or GPU-read command's). The job is
 * flushed (its binning waited for) and the counts it stored at its end
 * (ogles2_xfb_job_end) read: the primitives generated (word 4) for that
 * query; with `fed`, those written (word 5) advance each buffer by their
 * vertices, a primitive the begun mode's, and count in its query (Mesa's
 * v3d_read_and_accumulate_primitive_counters). A job that did not bin
 * leaves the words as set here: none. */
void ogles2_xfb_gpu_counts(struct OGLES3Context *ctx, BOOL fed)
{
    struct OGLES3XfbState *xs = xs_get(ctx);
    volatile ULONG *w = xs ? counts_words(xs) : 0;
    ULONG gen = 0, written = 0, n, len = 32;
    int k;
    if (fed) {
        DoCommand(ctx->v3d, v3d_OP_TRANSFORM_FEEDBACK_FLUSH_AND_COUNT);
        ctx->xfb_draws++;
    }
    if (w) {
        w[4] = w[5] = 0xFFFFFFFFUL; /* cleaned with the whole cache at the submission (job.c) */
        ctx->job_counts = TRUE;
    }
    ogles2_job_flush(ctx, FALSE);
    if (w) {
        CachePostDMA((APTR)w, &len, 0);
        if ((n = LE32(w[4])) != 0xFFFFFFFFUL)
            gen = n;
        if ((n = LE32(w[5])) != 0xFFFFFFFFUL)
            written = n;
    }
    ogles2_query_gen_add(ctx, gen);
    if (fed) {
        struct OGLES3Xfb *o = xs->bound;
        const struct OGLES3ImageXfb *x = o->program->image->xfb;
        n = written * (o->mode == GL_TRIANGLES ? 3 : o->mode == GL_LINES ? 2 : 1);
        for (k = 0; k < OGLES3_MAX_XFB_BUFFERS; k++)
            if (x->stride[k])
                o->written[k] += n;
        ogles2_query_xfb_add(ctx, written);
    }
}
