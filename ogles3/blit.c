/*
 * glBlitFramebuffer (ES 3.0 4.3.3; docs/GLES3_PLAN.md stage B item 11).
 *
 * Colour on the GPU where it can (blit_gpu): the source, a 2D texture's
 * level, a colour renderbuffer or the default framebuffer's picture, as a
 * textured quad over the destination, as glCopyTexSubImage2D copies
 * (copy.c), in the job the draws before it opened; 640x480 took 106 ms on
 * the CPU. A multisampled renderbuffer is resolved so too: its image
 * holds each pixel's four samples as a 2x2 square, whose average the
 * linear filter gives at its centre.
 *
 * The rest (integers, 32-bit floats, cube faces and layers as the source,
 * an image blitted into itself) on the CPU, for every format and either
 * filter: the source rectangle of the read buffer is read back (the read framebuffer's
 * colour image, or the default framebuffer's bitmap) as RGBA floats or
 * integers, each destination pixel inside the scissor box takes its
 * sample (nearest, or the four texels around it for GL_LINEAR, clamped to
 * the read framebuffer), and every draw buffer's image is written again
 * (texture.c's RAM copy and GPU copy, or the bitmap). sRGB images are
 * decoded when read and encoded when written. Pixels whose sample lies
 * outside the read framebuffer are left as they are. The jobs that draw
 * into either framebuffer render first.
 *
 * Depth and stencil between renderbuffers of the same format, nearest, on
 * the CPU through their images (fbo.c, ogles2_fbo_blit_zs); the default
 * framebuffer's and depth textures are not blitted (logged once).
 */
#include <exec/memory.h>
#include <proto/exec.h>
#include <string.h>
#include "ogles3_internal.h"

/* An sRGB-encoded value in [0, 1] as linear (ES 3.0 3.8.16): x^2.4 is
 * x^2 times the fifth root of x^2, by Newton's method (no libm). */
static GLfloat srgb_linear(GLfloat c)
{
    GLfloat x, a, y = 1.0f;
    int n;
    if (c <= 0.04045f)
        return c / 12.92f;
    x = (c + 0.055f) / 1.055f;
    a = x * x;
    for (n = 0; n < 40; n++) {
        GLfloat y2 = y * y, y4 = y2 * y2;
        y -= (y4 * y - a) / (5.0f * y4);
    }
    return a * y;
}

/* The read buffer's box as 16-byte texels (floats, or with *ints 32-bit
 * integers): the read framebuffer's image, or the default framebuffer's
 * bitmap. FALSE: nothing to read. */
static BOOL read_raw(struct OGLES3Context *ctx, int x, int y, int w, int h, UBYTE *box, BOOL *ints)
{
    struct OGLES3RtFormat rf;
    ULONG row = (ULONG)w * 16;
    UBYTE *bytes;
    BOOL srgb = FALSE;
    int i, j;
    *ints = FALSE;
    if (ctx->draw_fb) {
        if (!ogles2_fbo_read_format(ctx, &rf))
            return FALSE;
        *ints = rf.kind == OGLES3_RT_INT || rf.kind == OGLES3_RT_UINT;
        srgb = rf.out == 0; /* V3D_OUTPUT_IMAGE_FORMAT_SRGB8ALPHA8 */
        if (ogles2_fbo_read_wide(ctx, x, y, w, h, box, row))
            return TRUE; /* floats or integers as stored */
    }
    /* RGBA bytes (an 8-bit image, the bitmap) at the box's end, turned into
     * floats in place from the start: float k covers bytes no later than
     * byte k, all read already */
    bytes = box + row * (ULONG)h - (ULONG)w * 4 * (ULONG)h;
    if (ctx->draw_fb) {
        if (!ogles2_fbo_read(ctx, x, y, w, h, bytes, (ULONG)w * 4))
            return FALSE;
    } else if (!ogles2_display_read(&ctx->display, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h, bytes, (ULONG)w * 4)) {
        return FALSE;
    }
    for (j = 0; j < h; j++)
        for (i = 0; i < w * 4; i++) {
            GLfloat v = (GLfloat)bytes[(ULONG)j * w * 4 + i] / 255.0f;
            if (srgb && (i & 3) != 3)
                v = srgb_linear(v);
            ((GLfloat *)box)[(ULONG)j * w * 4 + i] = v;
        }
    return TRUE;
}

/* read_raw's box, resolved from a multisampled read buffer (stage C item
 * 2): each pixel's four samples, a 2x2 square of the image (fbo.c), read
 * as floats (sRGB decoded) and averaged, as the tile buffer resolves in
 * its 8-bit or 16F type; an integer format's (ES 3.1) its sample 0, the
 * one value ES 3.1 4.3.3 asks of a pixel. */
static BOOL read_box(struct OGLES3Context *ctx, int x, int y, int w, int h, UBYTE *box, BOOL *ints)
{
    GLfloat *all, *out = (GLfloat *)box;
    ULONG row = (ULONG)w * 8; /* floats in a row of samples */
    BOOL ok;
    int i, j, c;
    if (!ctx->draw_fb || !ogles2_fbo_samples(ctx->draw_fb))
        return read_raw(ctx, x, y, w, h, box, ints);
    if (!(all = AllocVec((ULONG)w * (ULONG)h * 64, MEMF_ANY)))
        return FALSE;
    ok = read_raw(ctx, 2 * x, 2 * y, 2 * w, 2 * h, (UBYTE *)all, ints);
    for (j = 0; ok && j < h; j++)
        for (i = 0; i < w; i++)
            for (c = 0; c < 4; c++) {
                const GLfloat *s = all + (ULONG)2 * j * row + (ULONG)i * 8 + c;
                out[((ULONG)j * w + i) * 4 + c] = *ints ? s[0] : (s[0] + s[4] + s[row] + s[row + 4]) * 0.25f;
            }
    FreeVec(all);
    return ok;
}

/* The colour blit: src a box of the read buffer (sx, sy, sw, sh in the
 * read framebuffer, clamped), the destination rectangle (dx0..dx1,
 * dy0..dy1, flips allowed) mapped onto the source rectangle (sx0..sx1,
 * sy0..sy1), written where the scissor box and the draw framebuffer allow. */
static void blit_color(struct OGLES3Context *ctx, GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0,
                       GLint dx1, GLint dy1, BOOL linear)
{
    struct OGLES3Framebuffer *saved;
    LONG rx0, ry0, rx1, ry1, ox0, oy0, ox1, oy1, x, y;
    ULONG rw, rh, ow, oh;
    UBYTE *src = 0, *dst = 0, *mask = 0;
    BOOL ints = FALSE, ok;
    GLfloat scx = (GLfloat)(sx1 - sx0) / (GLfloat)(dx1 - dx0), scy = (GLfloat)(sy1 - sy0) / (GLfloat)(dy1 - dy0);
    int rt;

    /* the source: what the rectangle covers of the read framebuffer */
    saved = ogles2_fbo_read_begin(ctx);
    rx0 = sx0 < sx1 ? sx0 : sx1;
    rx1 = sx0 < sx1 ? sx1 : sx0;
    ry0 = sy0 < sy1 ? sy0 : sy1;
    ry1 = sy0 < sy1 ? sy1 : sy0;
    if (rx0 < 0) rx0 = 0;
    if (ry0 < 0) ry0 = 0;
    if (rx1 > (LONG)ctx->fb_w) rx1 = ctx->fb_w;
    if (ry1 > (LONG)ctx->fb_h) ry1 = ctx->fb_h;
    ok = rx0 < rx1 && ry0 < ry1;
    rw = ok ? (ULONG)(rx1 - rx0) : 0;
    rh = ok ? (ULONG)(ry1 - ry0) : 0;
    if (ok && !(src = AllocVec(rw * rh * 16, MEMF_ANY))) {
        ogles2_fbo_read_end(ctx, saved);
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    ok = ok && read_box(ctx, (int)rx0, (int)ry0, (int)rw, (int)rh, src, &ints);
    ogles2_fbo_read_end(ctx, saved);
    if (!ok) {
        if (src)
            FreeVec(src);
        return;
    }

    /* the destination: the rectangle within the draw framebuffer and the scissor box */
    ox0 = dx0 < dx1 ? dx0 : dx1;
    ox1 = dx0 < dx1 ? dx1 : dx0;
    oy0 = dy0 < dy1 ? dy0 : dy1;
    oy1 = dy0 < dy1 ? dy1 : dy0;
    if (ox0 < 0) ox0 = 0;
    if (oy0 < 0) oy0 = 0;
    if (ox1 > (LONG)ctx->fb_w) ox1 = ctx->fb_w;
    if (oy1 > (LONG)ctx->fb_h) oy1 = ctx->fb_h;
    if (ctx->state.caps & OGLES3_CAP_SCISSOR_TEST) {
        if (ctx->scissor[0] > ox0) ox0 = ctx->scissor[0];
        if (ctx->scissor[1] > oy0) oy0 = ctx->scissor[1];
        if (ctx->scissor[0] + ctx->scissor[2] < ox1) ox1 = ctx->scissor[0] + ctx->scissor[2];
        if (ctx->scissor[1] + ctx->scissor[3] < oy1) oy1 = ctx->scissor[1] + ctx->scissor[3];
    }
    if (ox0 >= ox1 || oy0 >= oy1) {
        FreeVec(src);
        return;
    }
    ow = (ULONG)(ox1 - ox0);
    oh = (ULONG)(oy1 - oy0);
    if (!(dst = AllocVec(ow * oh * 16, MEMF_ANY)) || !(mask = AllocVec(ow * oh, MEMF_ANY | MEMF_CLEAR))) {
        if (dst)
            FreeVec(dst);
        FreeVec(src);
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (y = oy0; y < oy1; y++)
        for (x = ox0; x < ox1; x++) {
            /* the pixel's centre in the source (ES 3.0 4.3.3) */
            GLfloat u = (GLfloat)sx0 + ((GLfloat)x + 0.5f - (GLfloat)dx0) * scx;
            GLfloat v = (GLfloat)sy0 + ((GLfloat)y + 0.5f - (GLfloat)dy0) * scy;
            ULONG o = (ULONG)(y - oy0) * ow + (ULONG)(x - ox0);
            ULONG *d = (ULONG *)(dst + o * 16);
            LONG iu = (LONG)(u < 0.0f ? u - 1.0f : u), iv = (LONG)(v < 0.0f ? v - 1.0f : v);
            int c;
            if (iu < rx0 || iu >= rx1 || iv < ry0 || iv >= ry1)
                continue; /* outside the read framebuffer: left as it is */
            mask[o] = 1;
            if (!linear || ints) {
                memcpy(d, src + ((ULONG)(iv - ry0) * rw + (ULONG)(iu - rx0)) * 16, 16);
                continue;
            }
            {
                /* bilinear between the four texels around (u, v), clamped to the source box */
                GLfloat fu = u - 0.5f, fv = v - 0.5f, au, av;
                LONG u0 = (LONG)(fu < 0.0f ? fu - 1.0f : fu), v0 = (LONG)(fv < 0.0f ? fv - 1.0f : fv);
                LONG u1 = u0 + 1, v1 = v0 + 1;
                const GLfloat *t00, *t10, *t01, *t11;
                au = fu - (GLfloat)u0;
                av = fv - (GLfloat)v0;
                if (u0 < rx0) u0 = rx0;
                if (u1 >= rx1) u1 = rx1 - 1;
                if (v0 < ry0) v0 = ry0;
                if (v1 >= ry1) v1 = ry1 - 1;
                if (u0 > u1) u0 = u1;
                if (v0 > v1) v0 = v1;
                t00 = (const GLfloat *)(src + ((ULONG)(v0 - ry0) * rw + (ULONG)(u0 - rx0)) * 16);
                t10 = (const GLfloat *)(src + ((ULONG)(v0 - ry0) * rw + (ULONG)(u1 - rx0)) * 16);
                t01 = (const GLfloat *)(src + ((ULONG)(v1 - ry0) * rw + (ULONG)(u0 - rx0)) * 16);
                t11 = (const GLfloat *)(src + ((ULONG)(v1 - ry0) * rw + (ULONG)(u1 - rx0)) * 16);
                for (c = 0; c < 4; c++)
                    ((GLfloat *)d)[c] = (t00[c] * (1.0f - au) + t10[c] * au) * (1.0f - av) +
                                        (t01[c] * (1.0f - au) + t11[c] * au) * av;
            }
        }
    FreeVec(src);
    /* every draw buffer (the default framebuffer: its one) */
    for (rt = 0; rt < OGLES3_MAX_DRAW_BUFFERS; rt++)
        if (ctx->fb_draw_mask & (1 << rt))
            ogles2_fbo_write(ctx, rt, (int)ox0, (int)oy0, (int)ow, (int)oh, dst, ow * 16, mask);
    FreeVec(mask);
    FreeVec(dst);
}

/* The destination box: the rectangle within the draw framebuffer and the
 * scissor box; FALSE: empty. */
static BOOL dst_box(struct OGLES3Context *ctx, GLint dx0, GLint dy0, GLint dx1, GLint dy1, LONG *b)
{
    b[0] = dx0 < dx1 ? dx0 : dx1;
    b[2] = dx0 < dx1 ? dx1 : dx0;
    b[1] = dy0 < dy1 ? dy0 : dy1;
    b[3] = dy0 < dy1 ? dy1 : dy0;
    if (b[0] < 0) b[0] = 0;
    if (b[1] < 0) b[1] = 0;
    if (b[2] > (LONG)ctx->fb_w) b[2] = ctx->fb_w;
    if (b[3] > (LONG)ctx->fb_h) b[3] = ctx->fb_h;
    if (ctx->state.caps & OGLES3_CAP_SCISSOR_TEST) {
        if (ctx->scissor[0] > b[0]) b[0] = ctx->scissor[0];
        if (ctx->scissor[1] > b[1]) b[1] = ctx->scissor[1];
        if (ctx->scissor[0] + ctx->scissor[2] < b[2]) b[2] = ctx->scissor[0] + ctx->scissor[2];
        if (ctx->scissor[1] + ctx->scissor[3] < b[3]) b[3] = ctx->scissor[1] + ctx->scissor[3];
    }
    return b[0] < b[2] && b[1] < b[3];
}

/* The pixels x of *lo..*hi - 1 whose centre's sample is one of the `n`
 * texels of the read framebuffer, by blit_color's own sum (the others are
 * left as they are); they are neighbours: the ends come in. */
static BOOL sampled(LONG *lo, LONG *hi, GLint s0, GLint d0, GLfloat sc, ULONG n)
{
    GLfloat f = (GLfloat)n;
    while (*lo < *hi) {
        GLfloat u = (GLfloat)s0 + ((GLfloat)*lo + 0.5f - (GLfloat)d0) * sc;
        if (u >= 0.0f && u < f)
            break;
        ++*lo;
    }
    while (*lo < *hi) {
        GLfloat u = (GLfloat)s0 + ((GLfloat)(*hi - 1) + 0.5f - (GLfloat)d0) * sc;
        if (u >= 0.0f && u < f)
            break;
        --*hi;
    }
    return *lo < *hi;
}

/* A sample on the edge between two texels is the upper one's (floor); the
 * coordinates interpolated over the quad may fall short by a rounding:
 * this much of a texel more for GL_NEAREST. */
#define NEAREST_BIAS (1.0f / 2048.0f)

/* The colour blit drawn by the GPU, in the draw framebuffer's job. FALSE:
 * nothing drawn, or not every draw buffer: the CPU blits (blit_color). The
 * framebuffers are complete, the formats checked. */
static BOOL blit_gpu(struct OGLES3Context *ctx, GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0,
                     GLint dx1, GLint dy1, BOOL linear)
{
    struct OGLES3Framebuffer *draw = ctx->draw_fb, *saved;
    struct OGLES3Texture *src = 0, *t[OGLES3_MAX_DRAW_BUFFERS];
    struct OGLES3TexParams params;
    struct OGLES3RtFormat rf;
    GLfloat scx = (GLfloat)(sx1 - sx0) / (GLfloat)(dx1 - dx0), scy = (GLfloat)(sy1 - sy0) / (GLfloat)(dy1 - dy0);
    GLfloat e[4], tc[4], bias;
    int face[OGLES3_MAX_DRAW_BUFFERS], level[OGLES3_MAX_DRAW_BUFFERS], sk = 0, sl = 0, comps = 4, rt, i;
    ULONG rw, rh;
    UBYTE mask = ctx->fb_draw_mask, samples = ogles2_fbo_samples(ctx->read_fb);
    BOOL direct, ok = TRUE;
    UWORD sw, sh;
    LONG b[4];

    if (!ctx->v3d || (ctx->probe & OGLES3_PROBE_CPU_COPY))
        return FALSE;
    /* the destination: what the copy's program can write (copy.c) */
    direct = !draw || (mask == 1 && ctx->fb_nrt == 1);
    for (rt = 0; rt < OGLES3_MAX_DRAW_BUFFERS; rt++) {
        if (!(mask & (1 << rt)))
            continue;
        if (ctx->fb_rt[rt].kind != OGLES3_RT_UNORM && ctx->fb_rt[rt].kind != OGLES3_RT_F16)
            return FALSE;
        if (draw && !ogles2_fbo_draw_image(ctx, rt, &t[rt], &face[rt], &level[rt]))
            return FALSE;
    }
    if (!mask || !dst_box(ctx, dx0, dy0, dx1, dy1, b))
        return TRUE;

    /* the source */
    saved = ogles2_fbo_read_begin(ctx);
    rw = ctx->fb_w;
    rh = ctx->fb_h;
    if (ctx->read_fb) {
        GLenum f, ty;
        ok = ogles2_fbo_read_format(ctx, &rf) && (rf.kind == OGLES3_RT_UNORM || rf.kind == OGLES3_RT_F16) &&
             ogles2_fbo_color_image(ctx, &src, &sk, &sl) && !sk && ogles2_texture_target(src) == GL_TEXTURE_2D &&
             ogles2_texture_image(src, 0, sl, &sw, &sh, &f, &ty);
        comps = ogles2_fbo_color_comps(ctx);
    }
    ogles2_fbo_read_end(ctx, saved);
    for (rt = 0; ok && draw && ctx->read_fb && rt < OGLES3_MAX_DRAW_BUFFERS; rt++)
        if ((mask & (1 << rt)) && t[rt] == src && level[rt] == sl)
            ok = FALSE; /* into itself */
    if (!ok)
        return FALSE;
    if (!sampled(&b[0], &b[2], sx0, dx0, scx, rw) || !sampled(&b[1], &b[3], sy0, dy0, scy, rh))
        return TRUE;

    /* the box's edges in the source, in pixels: left, bottom, right, top */
    bias = linear || samples ? 0.0f : NEAREST_BIAS;
    e[0] = (GLfloat)sx0 + (GLfloat)(b[0] - dx0) * scx + bias;
    e[1] = (GLfloat)sy0 + (GLfloat)(b[1] - dy0) * scy + bias;
    e[2] = (GLfloat)sx0 + (GLfloat)(b[2] - dx0) * scx + bias;
    e[3] = (GLfloat)sy0 + (GLfloat)(b[3] - dy0) * scy + bias;
    if (ctx->read_fb) {
        if (samples) {
            rw = sw / 2;
            rh = sh / 2;
        } else {
            rw = sw;
            rh = sh;
        }
        tc[0] = e[0] / (GLfloat)rw;
        tc[1] = e[1] / (GLfloat)rh;
        tc[2] = e[2] / (GLfloat)rw;
        tc[3] = e[3] / (GLfloat)rh;
    } else {
        /* The default framebuffer's picture, finished, through the scratch
         * texture: the part of it the box samples, its top row first. */
        struct OGLES3Display *d = &ctx->display;
        LONG r[4];
        if (!d->bitmap || d->bprow < (ULONG)d->width * 4 || (d->base & 3))
            return FALSE;
        for (i = 0; i < 2; i++) {
            GLfloat lo = e[i] < e[i + 2] ? e[i] : e[i + 2], hi = e[i] < e[i + 2] ? e[i + 2] : e[i];
            LONG n = (LONG)(i ? rh : rw);
            r[i] = lo < 1.0f ? 0 : (LONG)lo - 1; /* a texel more for the linear filter */
            r[i + 2] = hi + 2.0f > (GLfloat)n ? n : (LONG)hi + 2;
            if (r[i] >= r[i + 2])
                return FALSE;
        }
        ogles2_job_flush(ctx, FALSE);
        ogles2_job_finish(ctx);
        ogles2_display_ready(d, TRUE); /* screen buffers: the one drawn into, with its picture */
        if (!ogles2_display_lock(d))
            return FALSE;
        src = ogles2_texture_scratch(ctx, (UWORD)(r[2] - r[0]), (UWORD)(r[3] - r[1]),
                                     d->base + (ULONG)(d->height - r[3]) * d->bprow + (ULONG)r[0] * 4, d->bprow,
                                     d->rb_swap != 0);
        ogles2_display_unlock(d);
        if (!src)
            return FALSE;
        tc[0] = (e[0] - (GLfloat)r[0]) / (GLfloat)(r[2] - r[0]);
        tc[1] = ((GLfloat)r[3] - e[1]) / (GLfloat)(r[3] - r[1]);
        tc[2] = (e[2] - (GLfloat)r[0]) / (GLfloat)(r[2] - r[0]);
        tc[3] = ((GLfloat)r[3] - e[3]) / (GLfloat)(r[3] - r[1]);
    }

    ogles2_texture_params_copy(src, &params);
    ogles2_texture_params_blit(src, sl, linear || samples, comps);
    if (direct) {
        ok = ogles2_draw_copy(ctx, src, tc, b[0], b[1], b[2] - b[0], b[3] - b[1]);
    } else {
        /* each draw buffer's image in a job of its own */
        for (rt = 0; ok && rt < OGLES3_MAX_DRAW_BUFFERS; rt++) {
            struct OGLES3Surface surf;
            struct OGLES3Framebuffer *fb;
            if (!(mask & (1 << rt)))
                continue;
            if (!ogles2_texture_surface(ctx, t[rt], face[rt], level[rt], &surf) ||
                !(fb = ogles2_fbo_copy_target(ctx, t[rt], face[rt], level[rt]))) {
                ok = FALSE;
                break;
            }
            ctx->draw_fb = fb;
            ogles2_fb_update(ctx);
            ok = ogles2_draw_copy(ctx, src, tc, b[0], b[1], b[2] - b[0], b[3] - b[1]);
            ctx->draw_fb = draw;
            ogles2_fb_update(ctx);
        }
    }
    ogles2_texture_params_restore(src, &params);
    if (ok && !(ctx->copy_logged & 4)) {
        ctx->copy_logged |= 4;
        ogles2_log("glBlitFramebuffer: colour drawn by the GPU (the first: %ldx%ld)", (LONG)(b[2] - b[0]),
                   (LONG)(b[3] - b[1]));
    }
    return ok;
}

/* A colour image's kind for the format checks (integers against the
 * rest): the read buffer's, or draw buffer rt's. */
static UBYTE kind_of(struct OGLES3Context *ctx, int rt)
{
    if (rt < 0) {
        struct OGLES3RtFormat rf;
        struct OGLES3Framebuffer *saved = ogles2_fbo_read_begin(ctx);
        UBYTE k = !ctx->draw_fb ? OGLES3_RT_UNORM : ogles2_fbo_read_format(ctx, &rf) ? rf.kind : OGLES3_RT_NONE;
        ogles2_fbo_read_end(ctx, saved);
        return k;
    }
    return ctx->fb_rt[rt].kind;
}

void ogles2_glBlitFramebuffer(struct OGLES3Context *ctx, GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1,
                              GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter)
{
    struct OGLES3Framebuffer *saved;
    UBYTE rk;
    int rt;
    if (!ogles2_es3_entry(ctx))
        return;
    if (mask & ~(GLbitfield)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (filter != GL_NEAREST && filter != GL_LINEAR) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if ((mask & (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)) && filter == GL_LINEAR) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    /* both framebuffers complete (GL_INVALID_FRAMEBUFFER_OPERATION) */
    saved = ogles2_fbo_read_begin(ctx);
    if (!ogles2_fb_ready(ctx)) {
        ogles2_fbo_read_end(ctx, saved);
        return;
    }
    ogles2_fbo_read_end(ctx, saved);
    if (!ogles2_fb_ready(ctx))
        return;
    /* multisampled renderbuffers: never drawn into; read into the same
     * format and rectangle only (a resolve) */
    if (ogles2_fbo_samples(ctx->draw_fb) ||
        (ogles2_fbo_samples(ctx->read_fb) &&
         (srcX0 != dstX0 || srcY0 != dstY0 || srcX1 != dstX1 || srcY1 != dstY1 ||
          ((mask & GL_COLOR_BUFFER_BIT) && !ogles2_fbo_blit_same_format(ctx, ctx->fb_draw_mask))))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    /* colour: integers to integers only, and never filtered */
    if (mask & GL_COLOR_BUFFER_BIT) {
        rk = kind_of(ctx, -1);
        for (rt = 0; rt < OGLES3_MAX_DRAW_BUFFERS && rk != OGLES3_RT_NONE; rt++) {
            UBYTE dk;
            BOOL ri = rk == OGLES3_RT_INT || rk == OGLES3_RT_UINT, di;
            if (!(ctx->fb_draw_mask & (1 << rt)))
                continue;
            dk = kind_of(ctx, rt);
            di = dk == OGLES3_RT_INT || dk == OGLES3_RT_UINT;
            if (ri != di || (ri && dk != rk) || (ri && filter == GL_LINEAR)) {
                ogles2_error(ctx, GL_INVALID_OPERATION);
                return;
            }
        }
        if (rk == OGLES3_RT_NONE)
            mask &= ~(GLbitfield)GL_COLOR_BUFFER_BIT; /* no read buffer: nothing */
    }
    /* depth and stencil: the same format both sides (ES 3.0 4.3.3); a
     * side without one blits nothing */
    for (rt = 0; rt < 2; rt++) {
        GLbitfield bit = rt ? GL_STENCIL_BUFFER_BIT : GL_DEPTH_BUFFER_BIT;
        GLenum rf, df;
        if (!(mask & bit))
            continue;
        rf = ogles2_fbo_zs_format(ctx, ctx->read_fb, rt);
        df = ogles2_fbo_zs_format(ctx, ctx->draw_fb, rt);
        /* ...and not the same image (ES 3.0 4.3.3, Mesa's "source and
         * destination depth buffer cannot be the same"): one framebuffer
         * for both */
        if (rf && df && (rf != df || ctx->read_fb == ctx->draw_fb)) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
        if (!rf || !df)
            mask &= ~bit;
    }
    if (srcX0 == srcX1 || srcY0 == srcY1 || dstX0 == dstX1 || dstY0 == dstY1)
        return;
    /* depth and stencil first: the colour's quad opens a job */
    if (mask & (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)) {
        LONG b[4];
        /* the jobs that draw into either framebuffer render first */
        ogles2_job_flush(ctx, FALSE);
        ogles2_job_finish(ctx);
        if (dst_box(ctx, dstX0, dstY0, dstX1, dstY1, b)) {
            BOOL both = (mask & GL_DEPTH_BUFFER_BIT) && (mask & GL_STENCIL_BUFFER_BIT) &&
                        ogles2_fbo_zs_packed(ctx, ctx->read_fb) && ogles2_fbo_zs_packed(ctx, ctx->draw_fb);
            for (rt = 0; rt < 2; rt++)
                if ((mask & (rt ? GL_STENCIL_BUFFER_BIT : GL_DEPTH_BUFFER_BIT)) && !(both && rt))
                    ogles2_fbo_blit_zs(ctx, both ? 2 : rt, srcX0, srcY0, srcX1, srcY1, dstX0, dstY0, dstX1, dstY1,
                                       b[0], b[1], b[2], b[3]);
        }
    }
    if ((mask & GL_COLOR_BUFFER_BIT) &&
        !blit_gpu(ctx, srcX0, srcY0, srcX1, srcY1, dstX0, dstY0, dstX1, dstY1, filter == GL_LINEAR)) {
        ogles2_job_flush(ctx, FALSE);
        ogles2_job_finish(ctx);
        blit_color(ctx, srcX0, srcY0, srcX1, srcY1, dstX0, dstY0, dstX1, dstY1, filter == GL_LINEAR);
    }
}
