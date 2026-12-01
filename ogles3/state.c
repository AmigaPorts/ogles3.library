/*
 * Fixed-function GL state that is pure bookkeeping until M1 draws with it:
 * capabilities, write masks, clear values, line width, depth range, polygon
 * offset, sample coverage, current vertex attributes, and the glGet*
 * queries for them (GLES 2.0 sections 6.1.1-6.1.2).
 *
 * They also carry every awkward argument type of the ABI: GLboolean
 * arguments and returns, and float arguments, which tests/abi_probe checks
 * from both GCC and vbcc programs (plan section 6.3).
 */
#include <string.h>
#include "ogles3_internal.h"


static ULONG cap_bit(const struct OGLES3Context *ctx, GLenum cap)
{
    switch (cap) {
    case GL_CULL_FACE:                return OGLES3_CAP_CULL_FACE;
    case GL_BLEND:                    return OGLES3_CAP_BLEND;
    case GL_DITHER:                   return OGLES3_CAP_DITHER;
    case GL_STENCIL_TEST:             return OGLES3_CAP_STENCIL_TEST;
    case GL_DEPTH_TEST:               return OGLES3_CAP_DEPTH_TEST;
    case GL_SCISSOR_TEST:             return OGLES3_CAP_SCISSOR_TEST;
    case GL_POLYGON_OFFSET_FILL:      return OGLES3_CAP_POLYGON_OFFSET_FILL;
    case GL_SAMPLE_ALPHA_TO_COVERAGE: return OGLES3_CAP_SAMPLE_ALPHA_TO_COVERAGE;
    case GL_SAMPLE_COVERAGE:          return OGLES3_CAP_SAMPLE_COVERAGE;
    /* ES 3.0: an index of the type's largest value restarts the primitive */
    case GL_PRIMITIVE_RESTART_FIXED_INDEX: return ogles2_es3(ctx) ? OGLES3_CAP_PRIMITIVE_RESTART : 0;
    /* ES 3.0: no fragments (draws and clears produce nothing; draw.c, frame.c) */
    case GL_RASTERIZER_DISCARD: return ogles2_es3(ctx) ? OGLES3_CAP_RASTERIZER_DISCARD : 0;
    /* ES 3.1: glSampleMaski's mask on the samples covered (draw.c) */
    case GL_SAMPLE_MASK: return ogles2_es31(ctx) ? OGLES3_CAP_SAMPLE_MASK : 0;
    default:                          return 0;
    }
}

static GLfloat clamp01(GLfloat v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

void ogles2_state_init(struct OGLES3Context *ctx)
{
    struct OGLES3State *s = &ctx->state;
    int i;

    s->caps = OGLES3_CAP_DITHER; /* the only capability enabled initially */
    s->depth_mask = GL_TRUE;
    for (i = 0; i < 4; i++) {
        s->color_mask[i] = GL_TRUE;
        s->clear_color[i] = 0.0f;
    }
    s->clear_depth = 1.0f;
    s->line_width = 1.0f;
    s->generate_mipmap_hint = GL_DONT_CARE;
    s->derivative_hint = GL_DONT_CARE;
    s->polygon_mode = GL_FILL;
    s->provoking_vertex = GL_LAST_VERTEX_CONVENTION;
    s->depth_range[0] = 0.0f;
    s->depth_range[1] = 1.0f;
    s->clip_origin = GL_LOWER_LEFT_EXT;
    s->clip_depth = GL_NEGATIVE_ONE_TO_ONE_EXT;
    s->polygon_offset_factor = s->polygon_offset_units = 0.0f;
    s->sample_coverage_value = 1.0f;
    s->sample_coverage_invert = GL_FALSE;
    s->sample_mask = ~0U;
    for (i = 0; i < OGLES3_MAX_VERTEX_ATTRIBS; i++) {
        s->attrib[i][0] = s->attrib[i][1] = s->attrib[i][2] = 0.0f;
        s->attrib[i][3] = 1.0f;
        ctx->array[i].size = 4;
        ctx->array[i].type = GL_FLOAT;
        ctx->array[i].binding = (UBYTE)i; /* ES 3.1: its own binding, of stride 16 */
        ctx->array[i].bstride = 16;
    }
    s->cull_face_mode = GL_BACK;
    s->front_face = GL_CCW;
    s->depth_func = GL_LESS;
    s->blend_src_rgb = s->blend_src_alpha = GL_ONE;
    s->blend_dst_rgb = s->blend_dst_alpha = GL_ZERO;
    s->blend_eq_rgb = s->blend_eq_alpha = GL_FUNC_ADD;
    for (i = 0; i < 4; i++)
        s->blend_color[i] = 0.0f;
    for (i = 0; i < 8; i++)
        s->bounding_box[i] = i == 3 || i >= 4 ? 1.0f : -1.0f; /* (-1, -1, -1, 1), (1, 1, 1, 1) */
    for (i = 0; i < 2; i++) {
        s->stencil_func[i] = GL_ALWAYS;
        s->stencil_fail[i] = s->stencil_zfail[i] = s->stencil_zpass[i] = GL_KEEP;
        s->stencil_ref[i] = 0;
        s->stencil_value_mask[i] = s->stencil_write_mask[i] = ~0U;
    }
    s->clear_stencil = 0;
    memset(&ctx->unpack, 0, sizeof(ctx->unpack));
    memset(&ctx->pack, 0, sizeof(ctx->pack));
    ctx->unpack.alignment = ctx->pack.alignment = 4;
}

BOOL ogles2_state_dither(struct OGLES3Context *ctx)
{
    return (ctx->state.caps & OGLES3_CAP_DITHER) ? TRUE : FALSE;
}

/* ---- capabilities ---- */

/* The parts of the state (OGLES3_SG_*, draw.c's emit_state) a capability
 * changes; ALL for one emit_state does not read itself. */
static ULONG cap_group(GLenum cap)
{
    switch (cap) {
    case GL_CULL_FACE:
    case GL_DEPTH_TEST:
    case GL_RASTERIZER_DISCARD:      return OGLES3_SG_CFG;
    case GL_BLEND:                   return OGLES3_SG_CFG | OGLES3_SG_BLEND;
    case GL_STENCIL_TEST:            return OGLES3_SG_CFG | OGLES3_SG_STENCIL;
    case GL_SCISSOR_TEST:            return OGLES3_SG_WIN;
    case GL_POLYGON_OFFSET_FILL:     return OGLES3_SG_CFG | OGLES3_SG_OFFSET;
    case GL_SAMPLE_COVERAGE:
    case GL_SAMPLE_MASK:             return OGLES3_SG_CFG | OGLES3_SG_SAMPLE;
    default:                         return OGLES3_SG_ALL;
    }
}

/* cap_bit's and cap_group's answers in one table, by a perfect hash of the
 * capabilities' enums (CAP_SLOT: no two of them share a slot): glEnable and
 * glDisable look once instead of through two switches' chains of compares
 * (tests/perf/drawbench). es: the version a capability needs. A capability
 * added to cap_bit needs a slot of its own here (else set_cap's slow path
 * takes it). Shifts, no multiplication (Emu68's muls.l then lsr.l: draw.c,
 * IC_SLOT). */
#define CAP_SLOT(c) ((((ULONG)(c)) ^ ((ULONG)(c) >> 3) ^ ((ULONG)(c) >> 9)) & 15)
static const struct cap_ent
{
    UWORD cap;
    UBYTE es;
    ULONG bit, group;
} cap_tab[16] = {
    [CAP_SLOT(GL_CULL_FACE)] = { GL_CULL_FACE, 0, OGLES3_CAP_CULL_FACE, OGLES3_SG_CFG },
    [CAP_SLOT(GL_BLEND)] = { GL_BLEND, 0, OGLES3_CAP_BLEND, OGLES3_SG_CFG | OGLES3_SG_BLEND },
    [CAP_SLOT(GL_DITHER)] = { GL_DITHER, 0, OGLES3_CAP_DITHER, OGLES3_SG_ALL },
    [CAP_SLOT(GL_STENCIL_TEST)] = { GL_STENCIL_TEST, 0, OGLES3_CAP_STENCIL_TEST, OGLES3_SG_CFG | OGLES3_SG_STENCIL },
    [CAP_SLOT(GL_DEPTH_TEST)] = { GL_DEPTH_TEST, 0, OGLES3_CAP_DEPTH_TEST, OGLES3_SG_CFG },
    [CAP_SLOT(GL_SCISSOR_TEST)] = { GL_SCISSOR_TEST, 0, OGLES3_CAP_SCISSOR_TEST, OGLES3_SG_WIN },
    [CAP_SLOT(GL_POLYGON_OFFSET_FILL)] = { GL_POLYGON_OFFSET_FILL, 0, OGLES3_CAP_POLYGON_OFFSET_FILL,
                                           OGLES3_SG_CFG | OGLES3_SG_OFFSET },
    [CAP_SLOT(GL_SAMPLE_ALPHA_TO_COVERAGE)] = { GL_SAMPLE_ALPHA_TO_COVERAGE, 0, OGLES3_CAP_SAMPLE_ALPHA_TO_COVERAGE,
                                                OGLES3_SG_ALL },
    [CAP_SLOT(GL_SAMPLE_COVERAGE)] = { GL_SAMPLE_COVERAGE, 0, OGLES3_CAP_SAMPLE_COVERAGE,
                                       OGLES3_SG_CFG | OGLES3_SG_SAMPLE },
    [CAP_SLOT(GL_PRIMITIVE_RESTART_FIXED_INDEX)] = { GL_PRIMITIVE_RESTART_FIXED_INDEX, 30,
                                                     OGLES3_CAP_PRIMITIVE_RESTART, OGLES3_SG_ALL },
    [CAP_SLOT(GL_RASTERIZER_DISCARD)] = { GL_RASTERIZER_DISCARD, 30, OGLES3_CAP_RASTERIZER_DISCARD, OGLES3_SG_CFG },
    [CAP_SLOT(GL_SAMPLE_MASK)] = { GL_SAMPLE_MASK, 31, OGLES3_CAP_SAMPLE_MASK, OGLES3_SG_CFG | OGLES3_SG_SAMPLE },
};

static __attribute__((noinline)) void set_cap_slow(struct OGLES3Context *ctx, GLenum cap, int on)
{
    ULONG bit = cap_bit(ctx, cap);
    if (!bit) {
        if (!ogles2_debug_cap(ctx, cap, on, 0)) /* KHR_debug's two: asked only for a cap not above */
            ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!(ctx->state.caps & bit) == !on)
        return;
    if (on)
        ctx->state.caps |= bit;
    else
        ctx->state.caps &= ~bit;
    OGLES3_STATE_CHANGED(ctx, cap_group(cap));
}

static void set_cap(struct OGLES3Context *ctx, GLenum cap, int on)
{
    const struct cap_ent *e = &cap_tab[CAP_SLOT(cap)];
    if (!ogles2_context_valid(ctx))
        return;
    if (e->cap != cap || !e->bit || ctx->es_version < e->es) { /* !bit: an empty slot (cap 0) */
        set_cap_slow(ctx, cap, on);
        return;
    }
    if (!(ctx->state.caps & e->bit) == !on)
        return; /* unchanged: gl4es disables what is off on every draw */
    ctx->state.caps ^= e->bit;
    OGLES3_STATE_CHANGED(ctx, e->group);
}

void ogles2_glEnable(struct OGLES3Context *ctx, GLenum cap)
{
    set_cap(ctx, cap, 1);
}

void ogles2_glDisable(struct OGLES3Context *ctx, GLenum cap)
{
    set_cap(ctx, cap, 0);
}

GLboolean ogles2_glIsEnabled(struct OGLES3Context *ctx, GLenum cap)
{
    ULONG bit;
    GLboolean dbg;
    if (!ogles2_context_valid(ctx))
        return GL_FALSE;
    if (ogles2_debug_cap(ctx, cap, -1, &dbg))
        return dbg;
    bit = cap_bit(ctx, cap);
    if (!bit) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return GL_FALSE;
    }
    return (ctx->state.caps & bit) ? GL_TRUE : GL_FALSE;
}

/* ---- masks, clear values, rasterisation parameters ---- */

void ogles2_glDepthMask(struct OGLES3Context *ctx, GLboolean flag)
{
    if (ogles2_context_valid(ctx)) {
        ctx->state.depth_mask = flag ? GL_TRUE : GL_FALSE;
        OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG);
    }
}

void ogles2_glColorMask(struct OGLES3Context *ctx, GLboolean red, GLboolean green,
                        GLboolean blue, GLboolean alpha)
{
    if (!ogles2_context_valid(ctx))
        return;
    ctx->state.color_mask[0] = red ? GL_TRUE : GL_FALSE;
    ctx->state.color_mask[1] = green ? GL_TRUE : GL_FALSE;
    ctx->state.color_mask[2] = blue ? GL_TRUE : GL_FALSE;
    ctx->state.color_mask[3] = alpha ? GL_TRUE : GL_FALSE;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_MASK);
}

void ogles2_glClearColor(struct OGLES3Context *ctx, GLfloat red, GLfloat green, GLfloat blue,
                         GLfloat alpha)
{
    if (!ogles2_context_valid(ctx))
        return;
    /* ES 3.0 keeps it unclamped (float targets), clamped for fixed-point
     * ones when a clear packs it (job.c), as Mesa does */
    if (ogles2_es3(ctx)) {
        ctx->state.clear_color[0] = red;
        ctx->state.clear_color[1] = green;
        ctx->state.clear_color[2] = blue;
        ctx->state.clear_color[3] = alpha;
        return;
    }
    ctx->state.clear_color[0] = clamp01(red);
    ctx->state.clear_color[1] = clamp01(green);
    ctx->state.clear_color[2] = clamp01(blue);
    ctx->state.clear_color[3] = clamp01(alpha);
}

void ogles2_glClearDepthf(struct OGLES3Context *ctx, GLfloat d)
{
    if (ogles2_context_valid(ctx))
        ctx->state.clear_depth = clamp01(d);
}

void ogles2_glLineWidth(struct OGLES3Context *ctx, GLfloat width)
{
    if (!ogles2_context_valid(ctx))
        return;
    if (!(width > 0.0f)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    ctx->state.line_width = width;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_LINE);
}

void ogles2_glDepthRangef(struct OGLES3Context *ctx, GLfloat n, GLfloat f)
{
    if (!ogles2_context_valid(ctx))
        return;
    ctx->state.depth_range[0] = clamp01(n);
    ctx->state.depth_range[1] = clamp01(f);
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_VIEW);
}

/* EXT_clip_control (M7, docs/M7_EXTENSIONS_PLAN.md step 4): the window
 * origin (an upper-left one turns the picture upside down) and clip-space
 * z's range, -w..w or 0..w. draw.c applies them to the viewport. */
void ogles2_glClipControlEXT(struct OGLES3Context *ctx, GLenum origin, GLenum depth)
{
    if (!ogles2_context_valid(ctx))
        return;
    if ((origin != GL_LOWER_LEFT_EXT && origin != GL_UPPER_LEFT_EXT) ||
        (depth != GL_NEGATIVE_ONE_TO_ONE_EXT && depth != GL_ZERO_TO_ONE_EXT)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    ctx->state.clip_origin = origin;
    ctx->state.clip_depth = depth;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_VIEW | OGLES3_SG_CFG);
}

void ogles2_glPolygonOffset(struct OGLES3Context *ctx, GLfloat factor, GLfloat units)
{
    if (!ogles2_context_valid(ctx))
        return;
    ctx->state.polygon_offset_factor = factor;
    ctx->state.polygon_offset_units = units;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_OFFSET);
}

void ogles2_glSampleCoverage(struct OGLES3Context *ctx, GLfloat value, GLboolean invert)
{
    if (!ogles2_context_valid(ctx))
        return;
    ctx->state.sample_coverage_value = clamp01(value);
    ctx->state.sample_coverage_invert = invert ? GL_TRUE : GL_FALSE;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG | OGLES3_SG_SAMPLE); /* the sample mask with 4x MSAA (draw.c) */
}

/* ES 3.1: the sample mask's word maskNumber (one word: 4 samples). */
void ogles2_glSampleMaski(struct OGLES3Context *ctx, GLuint maskNumber, GLbitfield mask)
{
    if (!ogles2_es31_entry(ctx))
        return;
    if (maskNumber >= 1) { /* GL_MAX_SAMPLE_MASK_WORDS */
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    ctx->state.sample_mask = mask;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG | OGLES3_SG_SAMPLE);
}

/* ES 3.1: sample i's position in the pixel, in the draw framebuffer (Mesa's
 * _mesa_GetMultisamplefv: one sample's index 0 without samples, the
 * centre); 4x MSAA's are Mesa's V3D ones (v3d_context.c). */
void ogles2_glGetMultisamplefv(struct OGLES3Context *ctx, GLenum pname, GLuint index, GLfloat *val)
{
    static const GLfloat pos4[4][2] = { { 0.375f, 0.125f }, { 0.875f, 0.375f }, { 0.125f, 0.625f },
                                        { 0.625f, 0.875f } };
    UBYTE n;
    if (!ogles2_es31_entry(ctx))
        return;
    if (pname != GL_SAMPLE_POSITION) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    n = ctx->draw_fb ? ogles2_fbo_samples(ctx->draw_fb) : ctx->msaa ? 4 : 0;
    if (index >= (n ? n : 1U)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!val)
        return;
    val[0] = n ? pos4[index][0] : 0.5f;
    val[1] = n ? pos4[index][1] : 0.5f;
}

/* glGetIntegeri_v's and glGetBooleani_v's indexed state other than the
 * buffer bindings (buffer.c): ES 3.1's sample mask word, compute limits and
 * image units (texture.c). -1: no such query (GL_INVALID_ENUM, set here);
 * 0: an error set; 1: *v. */
int ogles2_indexed_query(struct OGLES3Context *ctx, GLenum pname, GLuint index, GLint64 *v)
{
    int r;
    if (ogles2_es31(ctx)) {
        switch (pname) {
        case GL_SAMPLE_MASK_VALUE:
            if (index >= 1) {
                ogles2_error(ctx, GL_INVALID_VALUE);
                return 0;
            }
            *v = (GLint64)(LONG)ctx->state.sample_mask; /* as an int, as Mesa's 64-bit query answers it */
            return 1;
        case GL_MAX_COMPUTE_WORK_GROUP_COUNT:
        case GL_MAX_COMPUTE_WORK_GROUP_SIZE:
            if (index >= 3) {
                ogles2_error(ctx, GL_INVALID_VALUE);
                return 0;
            }
            *v = pname == GL_MAX_COMPUTE_WORK_GROUP_COUNT ? 65535 : 256; /* v3dglslc -L */
            return 1;
        }
        if ((r = ogles2_image_query(ctx, pname, index, v)) >= 0 || (r = ogles2_vab_query(ctx, pname, index, v)) >= 0)
            return r;
    }
    ogles2_error(ctx, GL_INVALID_ENUM);
    return -1;
}

/* ---- current vertex attributes ---- */

static void set_attrib(struct OGLES3Context *ctx, GLuint index, GLfloat x, GLfloat y, GLfloat z,
                       GLfloat w)
{
    GLfloat *a;
    if (!ogles2_context_valid(ctx))
        return;
    if (index >= OGLES3_MAX_VERTEX_ATTRIBS) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    a = ctx->state.attrib[index];
    a[0] = x;
    a[1] = y;
    a[2] = z;
    a[3] = w;
    ctx->state.attrib_kind[index] = 0;
}

/* ES 3.0's glVertexAttribI4*: an integer current value (kind 1 int, 2 unsigned). */
static void set_attrib_int(struct OGLES3Context *ctx, GLuint index, UBYTE kind, const ULONG *v)
{
    int k;
    if (!ogles2_es3_entry(ctx))
        return;
    if (index >= OGLES3_MAX_VERTEX_ATTRIBS) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    for (k = 0; k < 4; k++) {
        ctx->state.attrib_word[index][k] = v[k];
        ctx->state.attrib[index][k] = kind == 1 ? (GLfloat)(LONG)v[k] : (GLfloat)v[k];
    }
    ctx->state.attrib_kind[index] = kind;
}

void ogles2_glVertexAttribI4i(struct OGLES3Context *ctx, GLuint index, GLint x, GLint y, GLint z, GLint w)
{
    ULONG v[4];
    v[0] = (ULONG)x; v[1] = (ULONG)y; v[2] = (ULONG)z; v[3] = (ULONG)w;
    set_attrib_int(ctx, index, 1, v);
}

void ogles2_glVertexAttribI4ui(struct OGLES3Context *ctx, GLuint index, GLuint x, GLuint y, GLuint z, GLuint w)
{
    ULONG v[4];
    v[0] = x; v[1] = y; v[2] = z; v[3] = w;
    set_attrib_int(ctx, index, 2, v);
}

void ogles2_glVertexAttribI4iv(struct OGLES3Context *ctx, GLuint index, const GLint *v)
{
    if (v)
        ogles2_glVertexAttribI4i(ctx, index, v[0], v[1], v[2], v[3]);
}

void ogles2_glVertexAttribI4uiv(struct OGLES3Context *ctx, GLuint index, const GLuint *v)
{
    if (v)
        ogles2_glVertexAttribI4ui(ctx, index, v[0], v[1], v[2], v[3]);
}

void ogles2_glVertexAttrib1f(struct OGLES3Context *ctx, GLuint index, GLfloat x)
{
    set_attrib(ctx, index, x, 0.0f, 0.0f, 1.0f);
}

void ogles2_glVertexAttrib2f(struct OGLES3Context *ctx, GLuint index, GLfloat x, GLfloat y)
{
    set_attrib(ctx, index, x, y, 0.0f, 1.0f);
}

void ogles2_glVertexAttrib3f(struct OGLES3Context *ctx, GLuint index, GLfloat x, GLfloat y,
                             GLfloat z)
{
    set_attrib(ctx, index, x, y, z, 1.0f);
}

void ogles2_glVertexAttrib4f(struct OGLES3Context *ctx, GLuint index, GLfloat x, GLfloat y,
                             GLfloat z, GLfloat w)
{
    set_attrib(ctx, index, x, y, z, w);
}

void ogles2_glVertexAttrib1fv(struct OGLES3Context *ctx, GLuint index, const GLfloat *v)
{
    if (v)
        set_attrib(ctx, index, v[0], 0.0f, 0.0f, 1.0f);
}

void ogles2_glVertexAttrib2fv(struct OGLES3Context *ctx, GLuint index, const GLfloat *v)
{
    if (v)
        set_attrib(ctx, index, v[0], v[1], 0.0f, 1.0f);
}

void ogles2_glVertexAttrib3fv(struct OGLES3Context *ctx, GLuint index, const GLfloat *v)
{
    if (v)
        set_attrib(ctx, index, v[0], v[1], v[2], 1.0f);
}

void ogles2_glVertexAttrib4fv(struct OGLES3Context *ctx, GLuint index, const GLfloat *v)
{
    if (v)
        set_attrib(ctx, index, v[0], v[1], v[2], v[3]);
}

/* ---- culling, depth function, blending ---- */

void ogles2_glCullFace(struct OGLES3Context *ctx, GLenum mode)
{
    if (!ogles2_context_valid(ctx))
        return;
    if (mode != GL_FRONT && mode != GL_BACK && mode != GL_FRONT_AND_BACK) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    ctx->state.cull_face_mode = mode;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG);
}

void ogles2_glFrontFace(struct OGLES3Context *ctx, GLenum mode)
{
    if (!ogles2_context_valid(ctx))
        return;
    if (mode != GL_CW && mode != GL_CCW) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    ctx->state.front_face = mode;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG);
}

/* AmigaOS 4's glPolygonMode: triangles drawn as their edges or corners
 * (CFG_BITS' Direct3D wireframe and point-fill modes, as Mesa's
 * v3dx_emit.c). The hardware has one mode for both faces, so only
 * GL_FRONT_AND_BACK is taken (desktop GL 3.2 core's rule too). */
void ogles2_glPolygonMode(struct OGLES3Context *ctx, GLenum face, GLenum mode)
{
    if (!ogles2_context_valid(ctx))
        return;
    if ((face != GL_FRONT_AND_BACK && face != GL_FRONT && face != GL_BACK) ||
        (mode != GL_POINT && mode != GL_LINE && mode != GL_FILL)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (face != GL_FRONT_AND_BACK) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    ctx->state.polygon_mode = mode;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG);
}

/* AmigaOS 4's glProvokingVertex (EXT_provoking_vertex): the vertex a flat
 * varying takes its value from. GLSL ES 1.00 has no flat varyings, so it is
 * only state and CFG_BITS' Direct3D provoking-vertex bit. */
void ogles2_glProvokingVertex(struct OGLES3Context *ctx, GLenum mode)
{
    if (!ogles2_context_valid(ctx))
        return;
    if (mode != GL_FIRST_VERTEX_CONVENTION && mode != GL_LAST_VERTEX_CONVENTION) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    ctx->state.provoking_vertex = mode;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG);
}

void ogles2_glDepthFunc(struct OGLES3Context *ctx, GLenum func)
{
    if (!ogles2_context_valid(ctx))
        return;
    if (func < GL_NEVER || func > GL_ALWAYS) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    ctx->state.depth_func = func;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_CFG);
}

static int blend_factor_ok(GLenum f, int is_dst, BOOL es3)
{
    switch (f) {
    case GL_ZERO: case GL_ONE:
    case GL_SRC_COLOR: case GL_ONE_MINUS_SRC_COLOR: case GL_DST_COLOR: case GL_ONE_MINUS_DST_COLOR:
    case GL_SRC_ALPHA: case GL_ONE_MINUS_SRC_ALPHA: case GL_DST_ALPHA: case GL_ONE_MINUS_DST_ALPHA:
    case GL_CONSTANT_COLOR: case GL_ONE_MINUS_CONSTANT_COLOR:
    case GL_CONSTANT_ALPHA: case GL_ONE_MINUS_CONSTANT_ALPHA:
        return 1;
    case GL_SRC_ALPHA_SATURATE: /* source only in GLES 2.0; either in ES 3.0 (table 4.2) */
        return !is_dst || es3;
    default:
        return 0;
    }
}

void ogles2_glBlendFuncSeparate(struct OGLES3Context *ctx, GLenum srcRGB, GLenum dstRGB,
                                GLenum srcAlpha, GLenum dstAlpha)
{
    struct OGLES3State *s;
    if (!ogles2_context_valid(ctx))
        return;
    if (!blend_factor_ok(srcRGB, 0, FALSE) || !blend_factor_ok(dstRGB, 1, ogles2_es3(ctx)) ||
        !blend_factor_ok(srcAlpha, 0, FALSE) || !blend_factor_ok(dstAlpha, 1, ogles2_es3(ctx))) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    s = &ctx->state;
    s->blend_src_rgb = srcRGB;
    s->blend_dst_rgb = dstRGB;
    s->blend_src_alpha = srcAlpha;
    s->blend_dst_alpha = dstAlpha;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_BLEND);
}

void ogles2_glBlendFunc(struct OGLES3Context *ctx, GLenum sfactor, GLenum dfactor)
{
    ogles2_glBlendFuncSeparate(ctx, sfactor, dfactor, sfactor, dfactor);
}

static int blend_eq_ok(GLenum e)
{
    return e == GL_FUNC_ADD || e == GL_FUNC_SUBTRACT || e == GL_FUNC_REVERSE_SUBTRACT ||
           e == GL_MIN_EXT || e == GL_MAX_EXT; /* EXT_blend_minmax */
}

void ogles2_glBlendEquationSeparate(struct OGLES3Context *ctx, GLenum modeRGB, GLenum modeAlpha)
{
    if (!ogles2_context_valid(ctx))
        return;
    if (!blend_eq_ok(modeRGB) || !blend_eq_ok(modeAlpha)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    ctx->state.blend_eq_rgb = modeRGB;
    ctx->state.blend_eq_alpha = modeAlpha;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_BLEND);
}

void ogles2_glBlendEquation(struct OGLES3Context *ctx, GLenum mode)
{
    ogles2_glBlendEquationSeparate(ctx, mode, mode);
}

/* OES_ and EXT_primitive_bounding_box (ES 3.1 contexts): the box a
 * tessellation or geometry stage would bound its primitives by, a hint for
 * tiled GPUs; V3D bins what it is given, so it is kept for the queries. */
void ogles2_glPrimitiveBoundingBoxOES(struct OGLES3Context *ctx, GLfloat minX, GLfloat minY, GLfloat minZ,
                                      GLfloat minW, GLfloat maxX, GLfloat maxY, GLfloat maxZ, GLfloat maxW)
{
    GLfloat *b;
    if (!ogles2_es31_entry(ctx))
        return;
    b = ctx->state.bounding_box;
    b[0] = minX; b[1] = minY; b[2] = minZ; b[3] = minW;
    b[4] = maxX; b[5] = maxY; b[6] = maxZ; b[7] = maxW;
}

void ogles2_glPrimitiveBoundingBoxEXT(struct OGLES3Context *ctx, GLfloat minX, GLfloat minY, GLfloat minZ,
                                      GLfloat minW, GLfloat maxX, GLfloat maxY, GLfloat maxZ, GLfloat maxW)
{
    ogles2_glPrimitiveBoundingBoxOES(ctx, minX, minY, minZ, minW, maxX, maxY, maxZ, maxW);
}

void ogles2_glBlendColor(struct OGLES3Context *ctx, GLfloat red, GLfloat green, GLfloat blue,
                         GLfloat alpha)
{
    GLfloat *c;
    if (!ogles2_context_valid(ctx))
        return;
    c = ctx->state.blend_color;
    c[0] = clamp01(red);
    c[1] = clamp01(green);
    c[2] = clamp01(blue);
    c[3] = clamp01(alpha);
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_BLEND);
}

/* ---- stencil ---- */

/* Faces a GL_FRONT/GL_BACK/GL_FRONT_AND_BACK argument selects, as bits
 * (1 front, 2 back); 0 for anything else. */
static int faces(GLenum face)
{
    return face == GL_FRONT ? 1 : face == GL_BACK ? 2 : face == GL_FRONT_AND_BACK ? 3 : 0;
}

void ogles2_glStencilFuncSeparate(struct OGLES3Context *ctx, GLenum face, GLenum func, GLint ref,
                                  GLuint mask)
{
    int f, i;
    if (!ogles2_context_valid(ctx))
        return;
    if (!(f = faces(face)) || func < GL_NEVER || func > GL_ALWAYS) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    for (i = 0; i < 2; i++)
        if (f & (1 << i)) {
            ctx->state.stencil_func[i] = func;
            ctx->state.stencil_ref[i] = ref;
            ctx->state.stencil_value_mask[i] = mask;
        }
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_STENCIL | OGLES3_SG_CFG);
}

void ogles2_glStencilFunc(struct OGLES3Context *ctx, GLenum func, GLint ref, GLuint mask)
{
    ogles2_glStencilFuncSeparate(ctx, GL_FRONT_AND_BACK, func, ref, mask);
}

void ogles2_glStencilMaskSeparate(struct OGLES3Context *ctx, GLenum face, GLuint mask)
{
    int f, i;
    if (!ogles2_context_valid(ctx))
        return;
    if (!(f = faces(face))) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    for (i = 0; i < 2; i++)
        if (f & (1 << i))
            ctx->state.stencil_write_mask[i] = mask;
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_STENCIL | OGLES3_SG_CFG);
}

void ogles2_glStencilMask(struct OGLES3Context *ctx, GLuint mask)
{
    ogles2_glStencilMaskSeparate(ctx, GL_FRONT_AND_BACK, mask);
}

static int stencil_op_ok(GLenum op)
{
    switch (op) {
    case GL_ZERO: case GL_KEEP: case GL_REPLACE: case GL_INCR: case GL_DECR:
    case GL_INVERT: case GL_INCR_WRAP: case GL_DECR_WRAP:
        return 1;
    default:
        return 0;
    }
}

void ogles2_glStencilOpSeparate(struct OGLES3Context *ctx, GLenum face, GLenum sfail, GLenum dpfail,
                                GLenum dppass)
{
    int f, i;
    if (!ogles2_context_valid(ctx))
        return;
    if (!(f = faces(face)) || !stencil_op_ok(sfail) || !stencil_op_ok(dpfail) ||
        !stencil_op_ok(dppass)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    for (i = 0; i < 2; i++)
        if (f & (1 << i)) {
            ctx->state.stencil_fail[i] = sfail;
            ctx->state.stencil_zfail[i] = dpfail;
            ctx->state.stencil_zpass[i] = dppass;
        }
    OGLES3_STATE_CHANGED(ctx, OGLES3_SG_STENCIL | OGLES3_SG_CFG);
}

void ogles2_glStencilOp(struct OGLES3Context *ctx, GLenum fail, GLenum zfail, GLenum zpass)
{
    ogles2_glStencilOpSeparate(ctx, GL_FRONT_AND_BACK, fail, zfail, zpass);
}

void ogles2_glClearStencil(struct OGLES3Context *ctx, GLint s)
{
    if (ogles2_context_valid(ctx))
        ctx->state.clear_stencil = s;
}

/* ---- queries ----
 * Each query yields up to 16 values of one kind; glGetBooleanv,
 * glGetIntegerv, glGetInteger64v and glGetFloatv convert them as GLES 2.0
 * section 6.1.2 (ES 3.0 6.1.2) says. "Normalised" floats (colours, depth
 * values) map linearly to the full integer range in glGetIntegerv; others
 * round to the nearest integer. */

enum kind { K_BOOL, K_INT, K_UINT, K_FLOAT, K_NFLOAT }; /* K_UINT: a mask, unsigned as a float */
struct value { enum kind kind; int n; GLint i[16]; GLfloat f[16]; };

/* ES 3.0's limits that GLES2 contexts lack, answered in ES3 contexts only
 * (docs/GLES3_PLAN.md stage A item 1). The values are those `v3dglslc -L`
 * lists (Mesa's, with v3dglslc's own limits): GLSL's gl_Max* constants and
 * the compiler's checks come from the same values. */
static const struct { GLenum pname; GLint value; } es3_limits[] = {
    {GL_MAX_3D_TEXTURE_SIZE, 4096},
    {GL_MAX_ARRAY_TEXTURE_LAYERS, 2048},
    {GL_MAX_SAMPLES, 4},
    {GL_MAX_ELEMENT_INDEX, 0xffffff},       /* ES 3.0's minimum: indices are rebased on the CPU */
    {GL_MAX_ELEMENTS_INDICES, 3000},        /* Mesa's recommendation (MAX_ARRAY_LOCK_SIZE) */
    {GL_MAX_ELEMENTS_VERTICES, 3000},
    {GL_MAX_SERVER_WAIT_TIMEOUT, 0},        /* glWaitSync has nothing to wait for on the GPU */
    {GL_MAX_VERTEX_UNIFORM_COMPONENTS, 16352},
    {GL_MAX_VERTEX_UNIFORM_BLOCKS, 15},     /* 16 constant buffers a stage, the default one included */
    {GL_MAX_VERTEX_OUTPUT_COMPONENTS, 64},
    {GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, 16380},
    {GL_MAX_FRAGMENT_UNIFORM_BLOCKS, 15},
    {GL_MAX_FRAGMENT_INPUT_COMPONENTS, 64},
    {GL_MIN_PROGRAM_TEXEL_OFFSET, -8},
    {GL_MAX_PROGRAM_TEXEL_OFFSET, 7},
    {GL_MAX_UNIFORM_BUFFER_BINDINGS, 108},
    {GL_MAX_UNIFORM_BLOCK_SIZE, 65536},
    {GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, 256},
    {GL_MAX_COMBINED_UNIFORM_BLOCKS, 69},
    {GL_MAX_COMBINED_VERTEX_UNIFORM_COMPONENTS, 262112},
    {GL_MAX_COMBINED_FRAGMENT_UNIFORM_COMPONENTS, 262140},
    {GL_MAX_VARYING_COMPONENTS, 64},
    {GL_MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS, 64},
    {GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_ATTRIBS, 4},
    {GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_COMPONENTS, 4},
};

/* ES 3.1's (stage D), in ES 3.1 contexts: `v3dglslc -L`'s as well. The
 * indexed ones (the compute work group's count and size) are
 * ogles2_indexed_query's. */
static const struct { GLenum pname; GLint value; } es31_limits[] = {
    {GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, 256},
    {GL_MAX_COMPUTE_UNIFORM_BLOCKS, 15},
    {GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS, 16},
    {GL_MAX_COMPUTE_SHARED_MEMORY_SIZE, 32768},
    {GL_MAX_COMPUTE_UNIFORM_COMPONENTS, 16384},
    {GL_MAX_COMPUTE_ATOMIC_COUNTER_BUFFERS, 16},
    {GL_MAX_COMPUTE_ATOMIC_COUNTERS, 4096},
    {GL_MAX_COMBINED_COMPUTE_UNIFORM_COMPONENTS, 262144},
    {GL_MAX_COMPUTE_IMAGE_UNIFORMS, 32},
    {GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS, 16},
    {GL_MAX_UNIFORM_LOCATIONS, 4096}, /* v3dglslc's too (UNIFORM_LOCATIONS, a location an entry) */
    {GL_MAX_FRAMEBUFFER_WIDTH, 4096},
    {GL_MAX_FRAMEBUFFER_HEIGHT, 4096},
    {GL_MAX_FRAMEBUFFER_SAMPLES, 4},
    {GL_MAX_VERTEX_ATOMIC_COUNTER_BUFFERS, 0},
    {GL_MAX_FRAGMENT_ATOMIC_COUNTER_BUFFERS, 16},
    {GL_MAX_COMBINED_ATOMIC_COUNTER_BUFFERS, 16},
    {GL_MAX_VERTEX_ATOMIC_COUNTERS, 0},
    {GL_MAX_FRAGMENT_ATOMIC_COUNTERS, 4096},
    {GL_MAX_COMBINED_ATOMIC_COUNTERS, 4096},
    {GL_MAX_ATOMIC_COUNTER_BUFFER_SIZE, 16384},
    {GL_MAX_ATOMIC_COUNTER_BUFFER_BINDINGS, 16},
    {GL_MAX_VERTEX_IMAGE_UNIFORMS, 32},
    {GL_MAX_FRAGMENT_IMAGE_UNIFORMS, 32},
    {GL_MAX_COMBINED_IMAGE_UNIFORMS, 96},
    {GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, 0},
    {GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, 16},
    {GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS, 32},
    {GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, 32},
    {GL_MAX_SHADER_STORAGE_BLOCK_SIZE, 134217728},
    {GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, 4},
    {GL_MAX_IMAGE_UNITS, 256},
    {GL_MAX_COMBINED_SHADER_OUTPUT_RESOURCES, 132},
    {GL_MIN_PROGRAM_TEXTURE_GATHER_OFFSET, -8},
    {GL_MAX_PROGRAM_TEXTURE_GATHER_OFFSET, 7},
    {GL_MAX_SAMPLE_MASK_WORDS, 1},
    {GL_MAX_COLOR_TEXTURE_SAMPLES, 4},
    {GL_MAX_DEPTH_TEXTURE_SAMPLES, 4},
    {GL_MAX_INTEGER_SAMPLES, 4},
    {GL_MAX_VERTEX_ATTRIB_RELATIVE_OFFSET, 2047},
    {GL_MAX_VERTEX_ATTRIB_BINDINGS, 16},
    {GL_MAX_VERTEX_ATTRIB_STRIDE, 2048},
};

static int lookup_es3(struct OGLES3Context *ctx, GLenum pname, struct value *v)
{
    ULONG k;
    v->kind = K_INT;
    v->n = 1;
    switch (pname) {
    case GL_MAJOR_VERSION:
        v->i[0] = ctx->es_version / 10;
        return 1;
    case GL_MINOR_VERSION:
        v->i[0] = ctx->es_version % 10;
        return 1;
    case GL_NUM_EXTENSIONS:
        v->i[0] = (GLint)ogles2_num_extensions(ctx);
        return 1;
    /* Transform feedback (xfb.c) */
    case GL_TRANSFORM_FEEDBACK_ACTIVE:
    case GL_TRANSFORM_FEEDBACK_PAUSED:
        v->kind = K_BOOL;
        v->i[0] = pname == GL_TRANSFORM_FEEDBACK_ACTIVE ? ogles2_xfb_active(ctx) : ogles2_xfb_paused(ctx);
        return 1;
    case GL_TRANSFORM_FEEDBACK_BINDING:
        v->i[0] = (GLint)ogles2_xfb_bound_name(ctx);
        return 1;
    case GL_PROGRAM_PIPELINE_BINDING: /* ES 3.1 (stage D item 5) */
        if (!ogles2_es31(ctx))
            return 0;
        v->i[0] = ctx->pipe ? (GLint)ctx->pipe->name : 0;
        return 1;
    }
    for (k = 0; k < sizeof(es3_limits) / sizeof(es3_limits[0]); k++)
        if (es3_limits[k].pname == pname) {
            v->i[0] = es3_limits[k].value;
            return 1;
        }
    for (k = 0; ogles2_es31(ctx) && k < sizeof(es31_limits) / sizeof(es31_limits[0]); k++)
        if (es31_limits[k].pname == pname) {
            v->i[0] = es31_limits[k].value;
            return 1;
        }
    return 0;
}

static int lookup(struct OGLES3Context *ctx, GLenum pname, struct value *v)
{
    const struct OGLES3State *s = &ctx->state;
    int k;
    ULONG bit = cap_bit(ctx, pname);

    if (bit) {
        v->kind = K_BOOL;
        v->n = 1;
        v->i[0] = (s->caps & bit) != 0;
        return 1;
    }
    switch (pname) {
    case GL_DEPTH_WRITEMASK:
        v->kind = K_BOOL; v->n = 1; v->i[0] = s->depth_mask;
        return 1;
    case GL_COLOR_WRITEMASK:
        v->kind = K_BOOL; v->n = 4;
        for (k = 0; k < 4; k++)
            v->i[k] = s->color_mask[k];
        return 1;
    case GL_SAMPLE_COVERAGE_INVERT:
        v->kind = K_BOOL; v->n = 1; v->i[0] = s->sample_coverage_invert;
        return 1;
    case GL_COLOR_CLEAR_VALUE:
        v->kind = K_NFLOAT; v->n = 4;
        for (k = 0; k < 4; k++)
            v->f[k] = s->clear_color[k];
        return 1;
    case GL_DEPTH_CLEAR_VALUE:
        v->kind = K_NFLOAT; v->n = 1; v->f[0] = s->clear_depth;
        return 1;
    case GL_DEPTH_RANGE:
        v->kind = K_NFLOAT; v->n = 2; v->f[0] = s->depth_range[0]; v->f[1] = s->depth_range[1];
        return 1;
    /* Mesa's V3D limits (v3d_limits.h): V3D_MAX_LINE_WIDTH, V3D_MAX_POINT_SIZE. */
    case GL_ALIASED_LINE_WIDTH_RANGE:
        v->kind = K_FLOAT; v->n = 2; v->f[0] = 1.0f; v->f[1] = 32.0f;
        return 1;
    case GL_ALIASED_POINT_SIZE_RANGE:
        v->kind = K_FLOAT; v->n = 2; v->f[0] = 1.0f; v->f[1] = 512.0f;
        return 1;
    case GL_LINE_WIDTH:
        v->kind = K_FLOAT; v->n = 1; v->f[0] = s->line_width;
        return 1;
    case GL_POLYGON_OFFSET_FACTOR:
        v->kind = K_FLOAT; v->n = 1; v->f[0] = s->polygon_offset_factor;
        return 1;
    case GL_POLYGON_OFFSET_UNITS:
        v->kind = K_FLOAT; v->n = 1; v->f[0] = s->polygon_offset_units;
        return 1;
    case GL_SAMPLE_COVERAGE_VALUE:
        v->kind = K_FLOAT; v->n = 1; v->f[0] = s->sample_coverage_value;
        return 1;
    case GL_MAX_VERTEX_ATTRIBS:
        v->kind = K_INT; v->n = 1; v->i[0] = OGLES3_MAX_VERTEX_ATTRIBS;
        return 1;
    /* GLES2's minimum, as Mesa's v3d driver reports on the same GPU (its
     * clipper works in 1/256 pixel, V3D_COORD_SHIFT is 6). dEQP's reference
     * context asks for it in every test that compares against it. */
    case GL_SUBPIXEL_BITS:
        v->kind = K_INT; v->n = 1; v->i[0] = 4;
        return 1;
    /* The compiler's, as its gl_MaxVertexUniformVectors and
     * gl_MaxFragmentUniformVectors say (they must match: dEQP-GLES2
     * builtin_variable): Mesa's v3d has a 64 KB constant buffer per stage,
     * 4096 vec4, less what Mesa keeps for itself. V3D_MAX_FS_INPUTS / 4
     * varyings. */
    case GL_MAX_VERTEX_UNIFORM_VECTORS:
        v->kind = K_INT; v->n = 1; v->i[0] = 4088;
        return 1;
    case GL_MAX_FRAGMENT_UNIFORM_VECTORS:
        v->kind = K_INT; v->n = 1; v->i[0] = 4095;
        return 1;
    case GL_MAX_VARYING_VECTORS:
        v->kind = K_INT; v->n = 1; v->i[0] = 16;
        return 1;
    case GL_VIEWPORT:
        v->kind = K_INT; v->n = 4;
        for (k = 0; k < 4; k++)
            v->i[k] = ctx->viewport[k];
        return 1;
    case GL_SCISSOR_BOX:
        v->kind = K_INT; v->n = 4;
        for (k = 0; k < 4; k++)
            v->i[k] = ctx->scissor[k];
        return 1;
    case GL_MAX_VIEWPORT_DIMS:
        v->kind = K_INT; v->n = 2; v->i[0] = v->i[1] = OGLES3_MAX_VIEWPORT;
        return 1;
    case GL_GENERATE_MIPMAP_HINT:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->generate_mipmap_hint;
        return 1;
    case GL_FRAGMENT_SHADER_DERIVATIVE_HINT_OES:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->derivative_hint;
        return 1;
    case GL_POLYGON_MODE: /* front and back: one mode for both (glPolygonMode) */
        v->kind = K_INT; v->n = 2; v->i[0] = v->i[1] = (GLint)s->polygon_mode;
        return 1;
    case GL_PROVOKING_VERTEX:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->provoking_vertex;
        return 1;
    case GL_QUADS_FOLLOW_PROVOKING_VERTEX_CONVENTION: /* no quads in GLES2 */
        v->kind = K_BOOL; v->n = 1; v->i[0] = 0;
        return 1;
    case GL_NUM_PROGRAM_BINARY_FORMATS_OES:
        v->kind = K_INT; v->n = 1; v->i[0] = 1;
        return 1;
    case GL_PROGRAM_BINARY_FORMATS_OES:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)GL_PROGRAM_BINARY_V3DP_PISTORM;
        return 1;
    case GL_IMPLEMENTATION_COLOR_READ_FORMAT: /* the read buffer's (frame.c) */
    case GL_IMPLEMENTATION_COLOR_READ_TYPE: {
        GLenum f, t;
        ogles2_read_format(ctx, &f, &t);
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)(pname == GL_IMPLEMENTATION_COLOR_READ_FORMAT ? f : t);
        return 1;
    }
    case GL_DRAW_BUFFER0_EXT: /* EXT_draw_buffers */
    case GL_DRAW_BUFFER1_EXT:
    case GL_DRAW_BUFFER2_EXT:
    case GL_DRAW_BUFFER3_EXT:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)ogles2_fbo_draw_buffer(ctx, (int)(pname - GL_DRAW_BUFFER0_EXT));
        return 1;
    case GL_CLIP_ORIGIN_EXT:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->clip_origin;
        return 1;
    case GL_CLIP_DEPTH_MODE_EXT:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->clip_depth;
        return 1;
    case GL_NUM_COMPRESSED_TEXTURE_FORMATS: /* OES_compressed_ETC1_RGB8_texture, S3TC (M7); ES 3.0's ETC2/EAC */
        v->kind = K_INT; v->n = 1; v->i[0] = ogles2_es3(ctx) ? 15 : 5;
        return 1;
    case GL_COMPRESSED_TEXTURE_FORMATS:
        /* ETC1 first: dEQP's negative cases take the first format listed. */
        v->kind = K_INT; v->n = ogles2_es3(ctx) ? 15 : 5;
        v->i[0] = 0x8D64; /* GL_ETC1_RGB8_OES */
        v->i[1] = 0x83F0; /* GL_COMPRESSED_RGB_S3TC_DXT1_EXT */
        v->i[2] = 0x83F1; /* GL_COMPRESSED_RGBA_S3TC_DXT1_EXT */
        v->i[3] = 0x83F2; /* GL_COMPRESSED_RGBA_S3TC_DXT3_EXT (ANGLE_texture_compression_dxt3) */
        v->i[4] = 0x83F3; /* GL_COMPRESSED_RGBA_S3TC_DXT5_EXT (ANGLE_texture_compression_dxt5) */
        if (ogles2_es3(ctx)) { /* ES 3.0's ten ETC2/EAC formats, 0x9270 to 0x9279 */
            int k;
            for (k = 0; k < 10; k++)
                v->i[5 + k] = 0x9270 + k;
        }
        return 1;
    case GL_SHADER_COMPILER: /* TRUE with offline binaries too (plan 7.8) */
        v->kind = K_BOOL; v->n = 1; v->i[0] = 1;
        return 1;
    case GL_NUM_SHADER_BINARY_FORMATS:
        v->kind = K_INT; v->n = 1; v->i[0] = 0;
        return 1;
    case GL_RED_BITS:
    case GL_GREEN_BITS:
    case GL_BLUE_BITS:
    case GL_ALPHA_BITS:
    case GL_DEPTH_BITS:
    case GL_STENCIL_BITS:
        v->kind = K_INT; v->n = 1;
        if (ctx->draw_fb) /* a framebuffer object's (fbo.c) */
            ogles2_fbo_query(ctx, pname, &v->i[0]);
        else if (pname == GL_DEPTH_BITS || pname == GL_STENCIL_BITS)
            v->i[0] = pname == GL_DEPTH_BITS ? ctx->depth_bits : ctx->stencil_bits;
        else if (ctx->nvidia.format == RGBFB_R5G6B5PC)
            v->i[0] = pname == GL_GREEN_BITS ? 6 : pname == GL_ALPHA_BITS ? 0 : 5;
        else
            v->i[0] = ctx->v3d || ctx->nvidia.board ? 8 : 0;
        return 1;
    case GL_SAMPLE_BUFFERS: /* 4x MSAA: the default framebuffer's (plan 7.2), an object's renderbuffers' */
    case GL_SAMPLES: {
        UBYTE n = ctx->draw_fb ? ogles2_fbo_samples(ctx->draw_fb) : ctx->msaa ? 4 : 0;
        v->kind = K_INT; v->n = 1;
        v->i[0] = !n ? 0 : pname == GL_SAMPLES ? n : 1;
        return 1;
    }
    case GL_CULL_FACE_MODE:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->cull_face_mode;
        return 1;
    case GL_FRONT_FACE:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->front_face;
        return 1;
    case GL_DEPTH_FUNC:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->depth_func;
        return 1;
    case GL_BLEND_SRC_RGB:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->blend_src_rgb;
        return 1;
    case GL_BLEND_DST_RGB:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->blend_dst_rgb;
        return 1;
    case GL_BLEND_SRC_ALPHA:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->blend_src_alpha;
        return 1;
    case GL_BLEND_DST_ALPHA:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->blend_dst_alpha;
        return 1;
    case GL_BLEND_EQUATION_RGB: /* = GL_BLEND_EQUATION */
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->blend_eq_rgb;
        return 1;
    case GL_BLEND_EQUATION_ALPHA:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->blend_eq_alpha;
        return 1;
    case GL_BLEND_COLOR:
        v->kind = K_NFLOAT; v->n = 4;
        for (k = 0; k < 4; k++)
            v->f[k] = s->blend_color[k];
        return 1;
    case GL_PRIMITIVE_BOUNDING_BOX_OES:
        if (!ogles2_es31(ctx))
            return 0;
        v->kind = K_FLOAT; v->n = 8;
        for (k = 0; k < 8; k++)
            v->f[k] = s->bounding_box[k];
        return 1;
    case GL_STENCIL_FUNC:
    case GL_STENCIL_BACK_FUNC:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->stencil_func[pname == GL_STENCIL_BACK_FUNC];
        return 1;
    case GL_STENCIL_REF:
    case GL_STENCIL_BACK_REF:
        v->kind = K_INT; v->n = 1; v->i[0] = s->stencil_ref[pname == GL_STENCIL_BACK_REF];
        return 1;
    case GL_STENCIL_VALUE_MASK:
    case GL_STENCIL_BACK_VALUE_MASK:
        v->kind = K_UINT; v->n = 1;
        v->i[0] = (GLint)s->stencil_value_mask[pname == GL_STENCIL_BACK_VALUE_MASK];
        return 1;
    case GL_STENCIL_WRITEMASK:
    case GL_STENCIL_BACK_WRITEMASK:
        v->kind = K_UINT; v->n = 1;
        v->i[0] = (GLint)s->stencil_write_mask[pname == GL_STENCIL_BACK_WRITEMASK];
        return 1;
    case GL_STENCIL_FAIL:
    case GL_STENCIL_BACK_FAIL:
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)s->stencil_fail[pname == GL_STENCIL_BACK_FAIL];
        return 1;
    case GL_STENCIL_PASS_DEPTH_FAIL:
    case GL_STENCIL_BACK_PASS_DEPTH_FAIL:
        v->kind = K_INT; v->n = 1;
        v->i[0] = (GLint)s->stencil_zfail[pname == GL_STENCIL_BACK_PASS_DEPTH_FAIL];
        return 1;
    case GL_STENCIL_PASS_DEPTH_PASS:
    case GL_STENCIL_BACK_PASS_DEPTH_PASS:
        v->kind = K_INT; v->n = 1;
        v->i[0] = (GLint)s->stencil_zpass[pname == GL_STENCIL_BACK_PASS_DEPTH_PASS];
        return 1;
    case GL_STENCIL_CLEAR_VALUE:
        v->kind = K_INT; v->n = 1; v->i[0] = s->clear_stencil;
        return 1;
    case GL_CURRENT_PROGRAM:
        v->kind = K_INT; v->n = 1; v->i[0] = ctx->program ? (GLint)ctx->program->name : 0;
        return 1;
    case GL_VERTEX_ARRAY_BINDING: /* also OES_vertex_array_object's */
        v->kind = K_INT; v->n = 1; v->i[0] = (GLint)ogles2_vao_bound(ctx);
        return 1;
    default:
        if (ogles2_texture_query(ctx, pname, &v->i[0]) || ogles2_buffer_query(ctx, pname, &v->i[0]) ||
            ogles2_fbo_query(ctx, pname, &v->i[0])) {
            v->kind = K_INT;
            v->n = 1;
            return 1;
        }
        {
            BOOL boolean;
            if (ogles2_debug_query(ctx, pname, &v->i[0], &boolean)) { /* KHR_debug */
                v->kind = boolean ? K_BOOL : K_INT;
                v->n = 1;
                return 1;
            }
        }
        return ogles2_es3(ctx) && lookup_es3(ctx, pname, v);
    }
}

static int query(struct OGLES3Context *ctx, GLenum pname, struct value *v, const char *fn)
{
    if (!ogles2_context_valid(ctx))
        return 0;
    if (!lookup(ctx, pname, v)) {
        /* Not every query is answered yet (limits, bindings, ...): say which. */
        ogles2_log("%s: pname 0x%04lx not supported yet", (ULONG)fn, (ULONG)pname);
        ogles2_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
    return 1;
}

static GLint float_to_int(GLfloat f, int normalised)
{
    double d = normalised ? (double)f * 2147483647.0 : (double)f;
    d += d < 0 ? -0.5 : 0.5;
    if (d >= 2147483647.0)
        return 2147483647;
    if (d <= -2147483648.0)
        return (GLint)-2147483647 - 1;
    return (GLint)d;
}

void ogles2_glGetBooleanv(struct OGLES3Context *ctx, GLenum pname, GLboolean *data)
{
    struct value v;
    int k;
    if (!data || !query(ctx, pname, &v, "glGetBooleanv"))
        return;
    for (k = 0; k < v.n; k++)
        data[k] = (v.kind == K_FLOAT || v.kind == K_NFLOAT) ? (v.f[k] != 0.0f) : (v.i[k] != 0);
}

void ogles2_glGetIntegerv(struct OGLES3Context *ctx, GLenum pname, GLint *data)
{
    struct value v;
    int k;
    if (!data || !query(ctx, pname, &v, "glGetIntegerv"))
        return;
    for (k = 0; k < v.n; k++)
        data[k] = (v.kind == K_FLOAT || v.kind == K_NFLOAT) ? float_to_int(v.f[k], v.kind == K_NFLOAT)
                                                             : v.i[k];
}

void ogles2_glGetInteger64v(struct OGLES3Context *ctx, GLenum pname, GLint64 *data)
{
    struct value v;
    int k;
    if (!ogles2_es3_entry(ctx) || !data || !query(ctx, pname, &v, "glGetInteger64v"))
        return;
    for (k = 0; k < v.n; k++)
        data[k] = (v.kind == K_FLOAT || v.kind == K_NFLOAT) ? (GLint64)float_to_int(v.f[k], v.kind == K_NFLOAT)
                  : v.kind == K_UINT                         ? (GLint64)(GLuint)v.i[k]
                                                             : (GLint64)v.i[k];
}

void ogles2_glGetFloatv(struct OGLES3Context *ctx, GLenum pname, GLfloat *data)
{
    struct value v;
    int k;
    if (!data || !query(ctx, pname, &v, "glGetFloatv"))
        return;
    for (k = 0; k < v.n; k++)
        data[k] = (v.kind == K_FLOAT || v.kind == K_NFLOAT) ? v.f[k]
                  : v.kind == K_UINT                         ? (GLfloat)(GLuint)v.i[k]
                                                             : (GLfloat)v.i[k];
}

void ogles2_glGetVertexAttribfv(struct OGLES3Context *ctx, GLuint index, GLenum pname,
                                GLfloat *params)
{
    int k;
    if (!ogles2_context_valid(ctx) || !params)
        return;
    if (index >= OGLES3_MAX_VERTEX_ATTRIBS) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (pname != GL_CURRENT_VERTEX_ATTRIB) {
        /* The array state (enabled, size, stride...): glGetVertexAttribiv's
         * values, and its GL_INVALID_ENUM for another pname. */
        GLint i = 0;
        GLenum before = ctx->error;
        ogles2_glGetVertexAttribiv(ctx, index, pname, &i);
        if (ctx->error == before)
            params[0] = (GLfloat)i;
        return;
    }
    for (k = 0; k < 4; k++)
        params[k] = ctx->state.attrib[index][k];
}
