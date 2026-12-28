/*
 * Textures v1 (plan section 7.6): 2D and cube map texture objects, glTexImage2D and
 * glTexSubImage2D, parameters, glGenerateMipmap, glPixelStorei, and the
 * texture and sampler state the draw path hands to the TMU_CONFIG recipes.
 *
 * Each level keeps an RGBA8 copy in RAM, converted with GL's rules
 * (GL_LUMINANCE -> (L,L,L,1), GL_ALPHA -> (0,0,0,A), the 16-bit formats
 * expanded), for glGenerateMipmap and for re-uploads when the mip chain
 * grows. On the GPU the texture is stored in the hardware format level 0's
 * format and type map to (plan 7.6, Mesa's v3dx_format_table.c: RGB565,
 * RGBA4, RGB5_A1, R8 and RG8 with swizzles, else RGBA8), packed from those
 * copies at upload, with PiStorm3D's layout code (v3dcore's v3d_texture.c:
 * Mesa's level layout, UIF/UBLINEAR/LINEARTILE tiling).
 *
 * A texture changed after a draw of the open job used it is renamed (plan
 * 7.7 hazard 3): the job keeps the old GPU copy, the texture gets a new one.
 * Cube maps: six faces, each with its own levels; on the GPU six copies of
 * the 2D layout one after another (Mesa's cube_map_stride), sampled with
 * an image depth of 6 and that stride.
 *
 * Render to texture (plan 7.7, fbo.c): a level a framebuffer object's job
 * drew into is newer on the GPU than its RAM copy (OGLES3Face.rendered);
 * the copy is read back (sync) before anything works from it.
 *
 * Licence: this file adapts PiStorm3D's code, so it is under the Hyperion
 * MiniGL Open Source License (LICENSE, section 1).
 */
#include <exec/memory.h>
#include <proto/exec.h>
#include <string.h>
#include "ogles3_internal.h"
#include "rtg_draw.h"
#include "convert.h"
#include "texels.h"
#include "v3d_context.h"
#include "v3d_clbuf.h"
#include "v3d_hw.h"
#include "v3d_texture.h"
#include "v3d_tfu.h"
#include "v3d_gpu_lock.h"

extern v3d_u32 g_v3d_cl_generation; /* v3d_frame.c: bumped whenever a control list restarts */

#define MAX_LEVELS 13 /* 4096 = 2^12 */
#define MAX_SIZE   4096

/* DEPTH32F_STENCIL8's stencil: an S8 image per level beside the depth
 * (Mesa's separate stencil), as the renderbuffer's (fbo.c), a layer per
 * face (bytes apart); `stale`: levels to fill again from the faces' stencil
 * copies (given since). */
struct OGLES3S8
{
    v3d_mem mem[MAX_LEVELS];
    ULONG base[MAX_LEVELS], ub[MAX_LEVELS], bytes[MAX_LEVELS];
    UWORD w[MAX_LEVELS], h[MAX_LEVELS], n[MAX_LEVELS];
    ULONG stale;
};

/* A GPU copy a rename took from the texture, kept for a later one (a
 * texture changed again and again while jobs use it: a glyph atlas, a video
 * frame): once its job has rendered, only the boxes changed since are
 * stored into it again (a 512x512 texture's new copy: 0.7 ms and more). */
struct tex_spare
{
    struct tex_spare *next;
    V3DTexture *gpu;
    UBYTE *rec;
    ULONG serial;                   /* the job that last used it */
    ULONG behind;                   /* levels changed since */
    UWORD box[MAX_LEVELS][4];       /* where: x0, y0, x1, y1 */
};
#define SPARES_MAX       6
#define SPARES_BYTES     (4UL << 20) /* more than two of them only within this */
#define SPARES_ONE_BYTES (16UL << 20)
#define SPARES_JOBS      8          /* renamed again within so many jobs: worth keeping copies */
#define SPARES_IDLE      32         /* not renamed for so many: dropped (ogles2_textures_quiet) */

/* The images of one face (a 2D texture has one). */
struct OGLES3Face
{
    UWORD w[MAX_LEVELS], h[MAX_LEVELS];
    ULONG defined;                  /* levels given (bit per level) */
    GLenum format[MAX_LEVELS];      /* each level's internal format (glTexSubImage2D must match it) */
    GLenum type[MAX_LEVELS];        /* and the type it is kept in (picks the stored format): the one it was
                                     * given in, for a sized format in an ES 3 context that format's own
                                     * (stored_type) */
    UBYTE *shadow[MAX_LEVELS];      /* RGBA8 copy of each level */
    UBYTE *stencil[MAX_LEVELS];     /* DEPTH32F_STENCIL8: the stencil indices given, a byte a texel
                                     * (the RAM copy keeps the depth only); 0: none given */
    UBYTE *raw[MAX_LEVELS];         /* the texels in the GPU's encoding as given, where the float RAM
                                     * copy loses bits (raw_keep); 0: none */
    UBYTE raw_hw[MAX_LEVELS];       /* the stored format raw[] is in, */
    UBYTE raw_cpp[MAX_LEVELS];      /* and its bytes a texel */
    ULONG rendered;                /* levels the GPU drew into since: the copy is stale */
    ULONG stale;                    /* levels whose RAM copy is behind raw[] (a 16-bit level given in
                                     * its own packing): expanded from there when read (fresh_level) */
    ULONG blank;                    /* levels never given texels (glTexImage2D without pixels):
                                     * the copy is zeros, as a new GPU copy is (MEMF_CLEAR) */
    GLenum sized[MAX_LEVELS];       /* ES 3.0: the sized format where format and type do not say the
                                     * storage (sRGB; R11F_G11F_B10F and RGB9_E5 given as floats); else 0 */
    ULONG sized_given;              /* levels given a sized internal format (ES 3.0 4.4.4: only those of
                                     * ES 3.0's further formats are colour-renderable, rt_out) */
    GLenum ifmt[MAX_LEVELS];        /* the internal format as given (ES 3.1's GL_TEXTURE_INTERNAL_FORMAT) */
};

struct OGLES3RTGImage
{
    struct OGLES3RTGImage *nextTexture, *nextOwner;
    struct OGLES3Texture *texture;
    struct OGLES3RTGDraw *owner;
    RTG3DHandle handle;
    GLint first, last;
    BOOL gpuModified;
};

struct OGLES3Texture
{
    struct OGLES3RTGImage *rtgImages;
    struct OGLES3Share *nvidia_share;
    struct NvidiaSample *nvidia_sample;
    struct NvidiaMipSample nvidia_mip;
    struct NvidiaImage *nvidia_images;   /* lazily allocated for attached color levels */
    GLuint name;
    GLenum target;                  /* 0 until first bound */
    struct OGLES3SamplerParams s;   /* what a sampler object bound to its unit replaces */
    GLfloat lod_bias;               /* EXT_texture_lod_bias (a texture parameter, as AmigaOS 4's) */
    GLint base_level, max_level;
    ULONG pver;                     /* bumped by every parameter change: the records' check */
    struct OGLES3Face *f;           /* 2D: f[0]; a cube map: +X, -X, +Y, -Y, +Z, -Z (in f6); a 2D
                                     * array's layers, a 3D texture's slices (f6, or allocated) */
    V3DTexture *gpu;                /* NULL until level 0 exists (a cube map: of all faces) */
    UBYTE hw_type, cpp, swizzle[4]; /* the stored format (storage_of), set with gpu */
    ULONG face_stride;              /* a cube map: bytes from one face's levels to the next */
    ULONG used_serial;              /* the job that last drew with it */
    BOOL warned_incomplete;         /* sampled while incomplete: logged once */
    BOOL warned_filter;             /* sampled nearest though linear was asked for: logged once */
    /* The state records last made for a draw (ogles2_texture_state), reused
     * while what they hold is the same: by every later job when they are in
     * the texture's own block (rec), else by the job's later draws (in its
     * state buffer: a job still used the block when they changed). */
    ULONG st_gen;                   /* the control list they are in (g_v3d_cl_generation) */
    APTR st_mem;                    /* the GPU copy they point at */
    ULONG st_pver;                  /* the parameters they were made from */
    ULONG st_tex, st_smp;
    struct OGLES3Context *st_ctx;   /* whose job's state buffer they are in (not st_own) */
    BOOL st_own;                    /* they are in rec */
    UBYTE *rec;                     /* 64 bytes: texture state at 0, sampler state at 32; at the
                                     * end of the GPU copy's block (upload_all), gone with it */
    /* GLES 2.0 4.4.3: deleting a texture detaches it from the deleting
     * context's bound framebuffer only; attached to another, it lives on
     * without its name (orphan) until the last attachment goes. */
    UWORD fbo_refs;                 /* framebuffer attachment points that refer to it */
    BOOL orphan;                    /* deleted while attached: freed with the last of them */
    /* ES 3.0's texture swizzle (GL_TEXTURE_SWIZZLE_R..A: GL_RED..GL_ALPHA,
     * GL_ZERO, GL_ONE), composed with the format's own (swizzle above). */
    GLenum gl_swizzle[4];
    /* ES 3.1's glTexStorage2DMultisample: 0 none, else 4 (any count of 1 to
     * 4: Mesa's st asks 2 for 1 where there is real MSAA, and V3D stores 4);
     * every sample kept, a pixel a 2x2 square of them, so its level is
     * twice the size GL gives (MS_SHIFT). */
    UBYTE samples;
    GLboolean fixed_samples;
    GLenum ds_mode;                 /* ES 3.1's GL_DEPTH_STENCIL_TEXTURE_MODE: GL_DEPTH_COMPONENT or
                                     * GL_STENCIL_INDEX (stencil texturing, stage D item 4) */
    ULONG st_sver;                  /* the records' sampler object's version (0: none) */
    struct OGLES3Face f6[6];
    UWORD nf;                       /* faces f has room for */
    UWORD d[MAX_LEVELS];            /* a 2D array's layers, a 3D texture's depth, by level (ES 3.0;
                                     * a 3D level's slices are faces 0 to d - 1) */
    UBYTE immutable_levels;         /* ES 3.0's glTexStorage*: its levels (0: mutable) */
    BOOL es3_rules;                 /* its images were given in an ES3 context: ES 3.0's depth sampling */
    struct OGLES3S8 *s8;            /* DEPTH32F_STENCIL8: the stencil, made at its first use as a
                                     * job's (ogles2_texture_s8_surface); NULL: none */
    /* ES 3.0 3.8.13: a mutable texture complete from its base level but not
     * from level 0 is sampled through a texture of the library's own whose
     * level 0 is that base level (based_view; its RAM copies are this
     * texture's). Dropped at every change (before_change); NULL: none. */
    struct OGLES3Texture *view;
    GLint view_base;                /* the level the view's level 0 is */
    /* ES 3.1: the job whose draws store into it through an image unit, not
     * finished yet (0: none), a job of img_share's members. */
    ULONG img_serial;
    struct OGLES3Share *img_share;
    /* EXT_/OES_texture_buffer: a GL_TEXTURE_BUFFER texture's buffer (held:
     * ogles2_texture_uses_buffer keeps a deleted one), its format and range
     * (tbo_range FALSE: all of the buffer, glTexBuffer's). */
    struct OGLES3Buffer *tbo;
    GLenum tbo_format;
    ULONG tbo_offset, tbo_size;
    BOOL tbo_range;
    struct tex_spare *spares;       /* a texture of one face: earlier GPU copies of the same layout */
    UBYTE nspares;
    ULONG gpu_bytes;                /* the GPU copy's block (copy_memory's size) */
    ULONG renamed_job;              /* the job open at its last rename (0: none) */
    struct OGLES3Share *spare_share; /* whose list of such textures it is in (spares) */
};

/* Both records fit their halves of rec. */
typedef char ogles2_rec_fits[sizeof(v3d_texture_shader_state) <= 32 && sizeof(v3d_sampler_state) <= 32 ? 1 : -1];

/* A 4x multisample texture's level is twice its size: what GL sees, shifted. */
#define MS_SHIFT(t) ((t)->samples == 4 ? 1 : 0)

/* ---- the context's texture state ---- */

/* ES 3.1's image units (glBindImageTexture, stage D item 2): a texture's
 * level, all its layers or one, the access and the format shaders see. */
#define MAX_IMAGE_UNITS 256 /* GL_MAX_IMAGE_UNITS (v3dglslc -L) */
struct OGLES3ImageUnit
{
    struct OGLES3Texture *t;        /* NULL: none */
    GLint level, layer;
    GLboolean layered;
    GLenum access, format;
};

struct OGLES3TexState
{
    struct OGLES3Share *sh;         /* the named textures: sh->tex, sh->ntex (share.c) */
    struct OGLES3Texture default2d, defaultcube, defaultrect; /* name 0: the context's own */
    struct OGLES3Texture default3d, defaultarray; /* ES 3.0 */
    struct OGLES3Texture default2dms; /* ES 3.1 */
    struct OGLES3Texture defaultcubearray; /* EXT_/OES_texture_cube_map_array (ES 3.1 contexts) */
    struct OGLES3Texture defaultbuffer; /* EXT_/OES_texture_buffer (ES 3.1 contexts) */
    struct OGLES3Texture default2dmsarray; /* OES_texture_storage_multisample_2d_array */
    struct OGLES3Texture *unit2d[OGLES3_MAX_TEXTURE_UNITS], *unitcube[OGLES3_MAX_TEXTURE_UNITS];
    struct OGLES3Texture *unitrect[OGLES3_MAX_TEXTURE_UNITS]; /* ARB_texture_rectangle */
    struct OGLES3Texture *unit3d[OGLES3_MAX_TEXTURE_UNITS], *unitarray[OGLES3_MAX_TEXTURE_UNITS]; /* ES 3.0 */
    struct OGLES3Texture *unit2dms[OGLES3_MAX_TEXTURE_UNITS]; /* ES 3.1's GL_TEXTURE_2D_MULTISAMPLE */
    struct OGLES3Texture *unitcubearray[OGLES3_MAX_TEXTURE_UNITS];
    struct OGLES3Texture *unitbuffer[OGLES3_MAX_TEXTURE_UNITS];
    struct OGLES3Texture *unit2dmsarray[OGLES3_MAX_TEXTURE_UNITS];
    struct OGLES3ImageUnit *images; /* ES 3.1's glBindImageTexture units (NULL until first bound) */
    struct OGLES3Texture fallback, fallbackCube;  /* 1x1 (0,0,0,1): what an incomplete texture samples */
    struct OGLES3Texture fallback_int; /* the same in RGBA8UI, for an integer sampler (ES 3.0) */
    UBYTE active;
    BOOL warned_flush;
    BOOL logged_tfu;                /* glGenerateMipmap's first TFU job logged */
    struct OGLES3Texture *scratch;  /* glCopyTex* from the default framebuffer (copy.c) */
    struct OGLES3Sampler *unitsmp[OGLES3_MAX_TEXTURE_UNITS]; /* ES 3.0: glBindSampler's (NULL: none) */
    struct OGLES3Sampler *copy_smp; /* unit 0's, set aside while a copy draws (ogles2_texture_unit0) */
    BOOL copying;
};

/* ES 3.0's sampler objects (stage B item 7): bound to a unit, sampled with
 * instead of the unit's texture's parameters. */
struct OGLES3Sampler
{
    GLuint name;
    struct OGLES3SamplerParams s;
    ULONG ver;                      /* its parameters' version, unique across samplers (smp_serial):
                                     * the texture records' check (st_sver) */
};

static ULONG smp_serial; /* the sampler versions given out */

static void sync(struct OGLES3Texture *t);
static void sync_ex(struct OGLES3Texture *t, BOOL expand);
static void fresh_level(struct OGLES3Face *f, int l);
static BOOL sized_storage(GLenum ifmt, GLenum *format, GLenum *type);
static BOOL es3_sized(GLenum ifmt);
static void rect_defaults(struct OGLES3Texture *t);
static void put_level(struct OGLES3Face *f, int level, UBYTE *img, GLsizei width, GLsizei height, GLenum format,
                      GLenum type, BOOL given, GLenum sized, BOOL sized_given, GLenum ifmt);
static void drop_level(struct OGLES3Face *f, int level);
static BOOL face_target(GLenum target);
static int int_components(GLenum format);

/* A texture's and a new sampler object's sampling parameters. */
static void smp_defaults(struct OGLES3SamplerParams *sp)
{
    sp->min_filter = GL_NEAREST_MIPMAP_LINEAR;
    sp->mag_filter = GL_LINEAR;
    sp->wrap_s = sp->wrap_t = sp->wrap_r = GL_REPEAT;
    sp->max_aniso = 1.0f;
    sp->min_lod = -1000.0f;
    sp->max_lod = 1000.0f;
    sp->compare_mode = GL_NONE;
    sp->compare_func = GL_LEQUAL;
    sp->srgb_decode = GL_DECODE_EXT;
    sp->border[0] = sp->border[1] = sp->border[2] = sp->border[3] = 0; /* (0,0,0,0) */
}

static void init_object(struct OGLES3Texture *t, GLuint name, GLenum target)
{
    memset(t, 0, sizeof(*t));
    t->f = t->f6;
    t->nf = 6;
    t->name = name;
    t->target = target;
    smp_defaults(&t->s);
    t->max_level = 1000;
    t->gl_swizzle[0] = GL_RED;
    t->gl_swizzle[1] = GL_GREEN;
    t->gl_swizzle[2] = GL_BLUE;
    t->gl_swizzle[3] = GL_ALPHA;
    t->ds_mode = GL_DEPTH_COMPONENT;
    t->tbo_format = GL_R8; /* a buffer texture's initial format (Mesa's in ES) */
    rect_defaults(t);
}

/* ARB_texture_rectangle's defaults: a linear minification filter (no
 * mipmaps) and clamped wraps. Also when a new name is first bound there. */
static void rect_defaults(struct OGLES3Texture *t)
{
    if (t->target != GL_TEXTURE_RECTANGLE)
        return;
    t->s.min_filter = GL_LINEAR;
    t->s.wrap_s = t->s.wrap_t = GL_CLAMP_TO_EDGE;
}

static BOOL cpu_uploads; /* probe U of the context last seen here (a test switch): store_tfu */

static struct OGLES3TexState *ts_get(struct OGLES3Context *ctx)
{
    struct OGLES3TexState *ts = ctx->tex;
    int i;
    cpu_uploads = (ctx->probe & OGLES3_PROBE_CPU_UPLOAD) != 0;
    if (ts)
        return ts;
    if (!(ts = AllocVec(sizeof(*ts), MEMF_ANY | MEMF_CLEAR)))
        return 0;
    ts->sh = ctx->share;
    init_object(&ts->default2d, 0, GL_TEXTURE_2D);
    init_object(&ts->defaultcube, 0, GL_TEXTURE_CUBE_MAP);
    init_object(&ts->fallbackCube, 0, GL_TEXTURE_CUBE_MAP);
    init_object(&ts->defaultrect, 0, GL_TEXTURE_RECTANGLE);
    init_object(&ts->default3d, 0, GL_TEXTURE_3D);
    init_object(&ts->defaultarray, 0, GL_TEXTURE_2D_ARRAY);
    init_object(&ts->default2dms, 0, GL_TEXTURE_2D_MULTISAMPLE);
    init_object(&ts->defaultcubearray, 0, GL_TEXTURE_CUBE_MAP_ARRAY_OES);
    init_object(&ts->defaultbuffer, 0, GL_TEXTURE_BUFFER_OES);
    init_object(&ts->default2dmsarray, 0, GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES);
    for (i = 0; i < OGLES3_MAX_TEXTURE_UNITS; i++) {
        ts->unit2d[i] = &ts->default2d;
        ts->unitcube[i] = &ts->defaultcube;
        ts->unitrect[i] = &ts->defaultrect;
        ts->unit3d[i] = &ts->default3d;
        ts->unitarray[i] = &ts->defaultarray;
        ts->unit2dms[i] = &ts->default2dms;
        ts->unitcubearray[i] = &ts->defaultcubearray;
        ts->unitbuffer[i] = &ts->defaultbuffer;
        ts->unit2dmsarray[i] = &ts->default2dmsarray;
    }
    ctx->tex = ts;
    return ts;
}

/* No job uses the GPU copy any more (before_change renamed it or rendered
 * the job): the copy, the records with it. */
static void spares_drop(struct OGLES3Texture *t);
static void free_gpu(struct OGLES3Texture *t)
{
    spares_drop(t); /* a new copy's layout may differ */
    if (t->gpu) {
        if (t->gpu->texture_mem.hostptr)
            v3d_texture_free(ogles2_device(), t->gpu);
        FreeVec(t->gpu);
        t->gpu = 0;
    }
    t->rec = 0;
    t->st_own = FALSE;
}

/* Shared contexts submit immediately. A texture in a single-context group
 * may still be referenced by draws waiting for submission. */
static BOOL finishNvidiaTexture(struct OGLES3Texture *t)
{
    return !t->nvidia_share || ogles2_nvidia_finish_shared(t->nvidia_share->first);
}

static void free_levels(struct OGLES3Texture *t);

/* The base level's view (no job uses its GPU copy any more): its RAM
 * copies are the texture's, kept. */
static void free_view(struct OGLES3Texture *t)
{
    struct OGLES3Texture *v = t->view;
    int k, l;
    if (!v)
        return;
    t->view = 0;
    for (k = 0; k < v->nf; k++)
        for (l = 0; l < MAX_LEVELS; l++) {
            v->f[k].shadow[l] = 0;
            v->f[k].stencil[l] = 0;
            v->f[k].raw[l] = 0; /* t's too */
        }
    free_levels(v);
    FreeVec(v);
}

static void releaseRTGImage(struct OGLES3RTGImage *image)
{
    struct OGLES3RTGImage **texture = &image->texture->rtgImages;
    while (*texture != image)
        texture = &(*texture)->nextTexture;
    *texture = image->nextTexture;

    struct OGLES3RTGImage **owner = &image->owner->images;
    while (*owner != image)
        owner = &(*owner)->nextOwner;
    *owner = image->nextOwner;

    struct RTG3DBinding *bind = &image->owner->binding;
    ogles2_rtg_flush_resource(image->owner, image->handle, OGLES3_RTG_FLUSH_TEXTURE_RETIRE);
    bind->operations->destroyResource(bind->context, image->handle);
    FreeVec(image);
}

void ogles2_rtg_drop_images(struct OGLES3RTGDraw *owner)
{
    while (owner->images)
        releaseRTGImage(owner->images);
}

static void releaseRTGTexture(struct OGLES3Texture *t)
{
    while (t->rtgImages)
        releaseRTGImage(t->rtgImages);
}

static void free_levels(struct OGLES3Texture *t)
{
    releaseRTGTexture(t);
    finishNvidiaTexture(t);
    freeNvidiaSample(SysBase, &t->nvidia_sample);
    freeNvidiaMipSample(SysBase, &t->nvidia_mip);
    freeNvidiaImages(SysBase, &t->nvidia_images);
    int k, l;
    free_view(t);
    for (k = 0; k < t->nf; k++) {
        for (l = 0; l < MAX_LEVELS; l++) {
            if (t->f[k].shadow[l])
                FreeVec(t->f[k].shadow[l]);
            t->f[k].shadow[l] = 0;
            if (t->f[k].stencil[l])
                FreeVec(t->f[k].stencil[l]);
            t->f[k].stencil[l] = 0;
            if (t->f[k].raw[l])
                FreeVec(t->f[k].raw[l]);
            t->f[k].raw[l] = 0;
        }
        t->f[k].stale = 0;
        t->f[k].defined = 0;
        t->f[k].blank = 0;
    }
    if (t->f != t->f6)
        FreeVec(t->f);
    t->f = t->f6;
    t->nf = 6;
    memset(t->d, 0, sizeof(t->d));
    free_gpu(t);
    if (t->s8) {
        for (l = 0; l < MAX_LEVELS; l++)
            if (t->s8->mem[l].hostptr)
                v3d_mem_free(ogles2_device(), &t->s8->mem[l]);
        FreeVec(t->s8);
        t->s8 = 0;
    }
}

/* aglDestroyContext (its jobs finished): the context's own textures; the
 * named ones with the share group's last member. */
void ogles2_textures_free(struct OGLES3Context *ctx)
{
    struct OGLES3TexState *ts = ctx->tex;
    struct OGLES3Share *sh = ctx->share;
    GLuint i;
    if (sh && sh->members == 1) {
        for (i = 1; i < sh->ntex; i++)
            if (sh->tex[i]) {
                free_levels(sh->tex[i]);
                FreeVec(sh->tex[i]);
            }
        if (sh->tex)
            FreeVec(sh->tex);
        sh->tex = 0;
        sh->ntex = 0;
        ogles2_names_free(&sh->far_tex);
        for (i = 1; i < sh->nsmp; i++)
            if (sh->smp[i])
                FreeVec(sh->smp[i]);
        if (sh->smp)
            FreeVec(sh->smp);
        sh->smp = 0;
        sh->nsmp = 0;
    }
    if (!ts)
        return;
    free_levels(&ts->default2d);
    free_levels(&ts->defaultcube);
    free_levels(&ts->defaultrect);
    free_levels(&ts->default3d);
    free_levels(&ts->defaultarray);
    free_levels(&ts->default2dms);
    free_levels(&ts->defaultcubearray);
    free_levels(&ts->default2dmsarray);
    if (ts->images)
        FreeVec(ts->images);
    free_levels(&ts->fallback);
    free_levels(&ts->fallbackCube);
    free_levels(&ts->fallback_int);
    ogles2_texture_hidden_free(ctx, ts->scratch);
    FreeVec(ts);
    ctx->tex = 0;
}

/* CPU writers must preserve the untouched texels of every GPU image.
 * The old backing stays live if any readback fails. */
static BOOL syncRTGImage(struct OGLES3RTGImage *image)
{
    if (!image->gpuModified)
        return TRUE;

    struct OGLES3Face *face = &image->texture->f[0];
    struct RTG3DBinding *bind = &image->owner->binding;
    ULONG width = face->w[0], height = face->h[0];
    const struct RTG3DTransfer transfer = {.size = sizeof(transfer), .resource = image->handle,
        .width = width, .height = height, .rowBytes = width * 4, .byteCount = width * height * 4,
        .data = face->shadow[0]};
    if (!transfer.data || ogles2_rtg_enqueue(image->owner) != RTG3D_OK ||
        bind->operations->readback(bind->context, &transfer) != RTG3D_OK)
        return FALSE;

    face->blank &= ~1UL;
    image->gpuModified = FALSE;
    return TRUE;
}

static BOOL releaseRenderedImages(struct OGLES3Texture *t)
{
    for (struct OGLES3RTGImage *image = t->rtgImages; image; image = image->nextTexture) {
        if (!syncRTGImage(image))
            return FALSE;
    }
    releaseRTGTexture(t);
    if (!finishNvidiaTexture(t))
        return FALSE;
    freeNvidiaSample(SysBase, &t->nvidia_sample);
    freeNvidiaMipSample(SysBase, &t->nvidia_mip);
    for (struct NvidiaImage *image = t->nvidia_images; image; image = image->next) {
        struct OGLES3Face *f = &t->f[image->face];
        unsigned level = image->level;
        if (!readNvidiaImage(image, 0, 0, f->w[level], f->h[level], f->shadow[level],
                             (ULONG)f->w[level] * 4))
            return FALSE;
        f->blank &= ~(1UL << level);
    }
    freeNvidiaImages(SysBase, &t->nvidia_images);
    return TRUE;
}

/* ---- earlier GPU copies kept (struct tex_spare) ---- */

/* All of them go, each with its job; the texture leaves its share's list. */
static void spares_drop(struct OGLES3Texture *t)
{
    struct OGLES3Share *sh = t->spare_share;
    struct tex_spare *p;
    int k;
    while ((p = t->spares)) {
        t->spares = p->next;
        if (p->gpu->texture_mem.hostptr) {
            if (sh && sh->first)
                ogles2_share_defer_free(sh->first, p->serial, &p->gpu->texture_mem);
            else
                v3d_mem_free(ogles2_device(), &p->gpu->texture_mem);
        }
        FreeVec(p->gpu);
        FreeVec(p);
    }
    t->nspares = 0;
    if (sh) {
        for (k = 0; k < sh->nspared; k++)
            if (sh->spared[k] == t)
                sh->spared[k--] = sh->spared[--sh->nspared];
        t->spare_share = 0;
    }
}

/* A job begins (job.c): textures not renamed for a while give their earlier
 * copies back. */
void ogles2_textures_quiet(struct OGLES3Context *ctx)
{
    struct OGLES3Share *sh = ctx->share;
    int k;
    for (k = sh->nspared - 1; k >= 0; k--)
        if (ctx->job_serial - sh->spared[k]->renamed_job > SPARES_IDLE)
            spares_drop(sh->spared[k]);
}

/* A box of level l changes in the texture's copy: the earlier ones are
 * behind by it. */
static void spares_behind(struct OGLES3Texture *t, int l, int x, int y, int w, int h)
{
    struct tex_spare *p;
    for (p = t->spares; p; p = p->next) {
        UWORD *b = p->box[l];
        if (!(p->behind & (1UL << l))) {
            p->behind |= 1UL << l;
            b[0] = (UWORD)x;
            b[1] = (UWORD)y;
            b[2] = (UWORD)(x + w);
            b[3] = (UWORD)(y + h);
            continue;
        }
        if (x < b[0]) b[0] = (UWORD)x;
        if (y < b[1]) b[1] = (UWORD)y;
        if (x + w > b[2]) b[2] = (UWORD)(x + w);
        if (y + h > b[3]) b[3] = (UWORD)(y + h);
    }
}

/* A texture is about to change while a draw of the open job uses it (plan
 * 7.7 hazard 3): that draw must still read the old contents. Renaming, as
 * Mesa does: the GPU copy goes to the job (freed when the frame has
 * rendered, v3d_frame_defer_free), and the texture gets a new one, rebuilt
 * from the RAM copies at its next upload or draw. Only when the job's
 * retire list is nearly full is the job rendered first instead, which
 * costs a wait and the frame's depth and stencil (plan 7.2). */
static BOOL before_change_ex(struct OGLES3Context *ctx, struct OGLES3TexState *ts, struct OGLES3Texture *t,
                             BOOL expand)
{
    struct OGLES3Context *m, *user;
    V3DContext *v;

    if (!releaseRenderedImages(t)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return FALSE;
    }
    /* Its base level's view is made again at its next draw. */
    if (t->view) {
        if (!before_change_ex(ctx, ts, t->view, TRUE))
            return FALSE;
        free_view(t);
    }
    if (t->spares)
        spares_drop(t); /* what changes is not said */
    /* Its records are made again at the next draw: a new level can change
     * the level count without a new GPU copy. */
    t->st_own = FALSE;
    t->st_gen = 0;
    /* Attached somewhere: the framebuffers that hold it are checked again
     * at their next draw (fbo.c's fb_gen). */
    if (t->fbo_refs)
        ogles2_fbo_changed();
    /* An open job draws into it (a framebuffer object's colour image), any
     * member's of the share group: rendered first. Then the RAM copies are
     * made current. */
    for (m = ctx->share->first; m; m = m->share_next)
        ogles2_fbo_texture_changing(m, t);
    sync_ex(t, expand);
    /* A job not rendered yet uses it: an open one, or one submitted and
     * still running (M6 overlap), of any member: the old copy goes with
     * that job (share.c: serials are unique across contexts). */
    if (!t->used_serial || !(user = ogles2_job_user(ctx, t->used_serial)) || !(v = user->v3d))
        return TRUE;
    if (t->gpu && v->frame.retire_count < V3D_RETIRE_MAX - 8) {
        if (t->gpu->texture_mem.hostptr)
            v3d_frame_defer_free(&v->frame, &t->gpu->texture_mem);
        FreeVec(t->gpu);
        t->gpu = 0;
        t->rec = 0; /* the job's draws read their records there: in the same block */
        t->st_own = FALSE;
        t->used_serial = 0;
        ctx->n_renames++;
        if (!ts->warned_flush) {
            ts->warned_flush = TRUE;
            ogles2_log("texture %ld changed after a draw used it in the same frame: renamed "
                       "(logged once)", (ULONG)t->name);
        }
        return TRUE;
    }
    ogles2_log("texture %ld changed after a draw used it: the frame is rendered first "
               "(too many renamed blocks in this frame)", (ULONG)t->name);
    ogles2_job_flush(user, FALSE);
    ogles2_job_finish(user);
    return TRUE;
}

/* As before_change_ex, the RAM copies all made current (a caller that
 * reads them). */
static BOOL before_change(struct OGLES3Context *ctx, struct OGLES3TexState *ts, struct OGLES3Texture *t)
{
    return before_change_ex(ctx, ts, t, TRUE);
}

/* ---- names and binding ---- */

/* Makes `name` a valid index of the name table. */
static BOOL table_room(struct OGLES3TexState *ts, GLuint name)
{
    GLuint nn, j;
    struct OGLES3Texture **tab;
    if (name < ts->sh->ntex)
        return TRUE;
    nn = ts->sh->ntex ? ts->sh->ntex : 32;
    while (nn <= name)
        nn *= 2;
    if (!(tab = AllocVec(nn * sizeof(*tab), MEMF_ANY | MEMF_CLEAR)))
        return FALSE;
    for (j = 0; j < ts->sh->ntex; j++)
        tab[j] = ts->sh->tex[j];
    if (ts->sh->tex)
        FreeVec(ts->sh->tex);
    ts->sh->tex = tab;
    ts->sh->ntex = nn;
    return TRUE;
}

/* A new texture object named `name` (no object has it). */
static struct OGLES3Texture *create(struct OGLES3TexState *ts, GLuint name)
{
    struct OGLES3Texture *t;
    GLuint slot = ogles2_name_slot(&ts->sh->far_tex, name, TRUE);
    if (slot == OGLES3_NO_SLOT || !table_room(ts, slot) ||
        !(t = AllocVec(sizeof(*t), MEMF_ANY | MEMF_CLEAR))) {
        ogles2_name_forget(&ts->sh->far_tex, name);
        return 0;
    }
    init_object(t, name, 0);
    ts->sh->tex[slot] = t;
    return t;
}

void ogles2_glGenTextures(struct OGLES3Context *ctx, GLsizei n, GLuint *textures)
{
    struct OGLES3TexState *ts;
    GLsizei k;
    GLuint i = 1;
    if (!ogles2_context_valid(ctx))
        return;
    if (n < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(ts = ts_get(ctx))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (k = 0; k < n; k++) {
        while (i < ts->sh->ntex && ts->sh->tex[i])
            i++;
        if (i >= OGLES3_NEAR_NAMES || !create(ts, i)) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
        if (textures)
            textures[k] = i;
    }
}

static struct OGLES3Texture *by_name(struct OGLES3TexState *ts, GLuint name)
{
    GLuint slot = name ? ogles2_name_slot(&ts->sh->far_tex, name, FALSE) : OGLES3_NO_SLOT;
    return slot < ts->sh->ntex ? ts->sh->tex[slot] : 0;
}

/* A deleted texture's memory goes (its name already has). */
static void destroy(struct OGLES3Context *ctx, struct OGLES3TexState *ts, struct OGLES3Texture *t)
{
    struct OGLES3Buffer *b = t->tbo;
    int u;
    for (u = 0; u < t->nf; u++) {
        t->f[u].rendered = 0; /* going: nothing to read back (SDL's render targets: 38 ms) */
        t->f[u].stale = 0;    /* nor a 16-bit level's RAM copy to expand */
    }
    finishNvidiaTexture(t);
    freeNvidiaImages(SysBase, &t->nvidia_images);
    before_change(ctx, ts, t); /* a queued draw must not read it; a job drawing into it rendered */
    free_levels(t);
    FreeVec(t);
    ogles2_buffer_release(ctx, b); /* its buffer, deleted meanwhile: freed now if nothing else holds it */
}

/* ---- ES 3.1's image units ---- */

/* A deleted texture leaves the image units it was bound to (ES 3.1 8.22). */
static void image_units_forget(struct OGLES3TexState *ts, const struct OGLES3Texture *t)
{
    int u;
    for (u = 0; ts->images && u < MAX_IMAGE_UNITS; u++)
        if (ts->images[u].t == t)
            ts->images[u].t = 0;
}

/* ES 3.1 table 8.27, the formats an image unit takes. */
static BOOL image_format(GLenum f)
{
    switch (f) {
    case GL_RGBA32F: case GL_RGBA16F: case GL_R32F: case GL_RGBA32UI: case GL_RGBA16UI: case GL_RGBA8UI:
    case GL_R32UI: case GL_RGBA32I: case GL_RGBA16I: case GL_RGBA8I: case GL_R32I: case GL_RGBA8:
    case GL_RGBA8_SNORM:
        return TRUE;
    default:
        return FALSE;
    }
}

/* The units, made at the first use: each unbound, level 0, not layered,
 * GL_READ_ONLY and GL_R32UI (ES 3.1 table 20.34's initial values). */
static struct OGLES3ImageUnit *image_units(struct OGLES3TexState *ts)
{
    int u;
    if (!ts->images && (ts->images = AllocVec(MAX_IMAGE_UNITS * sizeof(*ts->images), MEMF_ANY | MEMF_CLEAR)))
        for (u = 0; u < MAX_IMAGE_UNITS; u++) {
            ts->images[u].access = GL_READ_ONLY;
            ts->images[u].format = GL_R32UI;
        }
    return ts->images;
}

void ogles2_glBindImageTexture(struct OGLES3Context *ctx, GLuint unit, GLuint texture, GLint level,
                               GLboolean layered, GLint layer, GLenum access, GLenum format)
{
    struct OGLES3TexState *ts;
    struct OGLES3ImageUnit *im;
    struct OGLES3Texture *t = 0;
    if (!ogles2_es31_entry(ctx) || !(ts = ts_get(ctx)))
        return;
    /* Mesa's order (shaderimage.c, validate_bind_image_texture) */
    if (unit >= MAX_IMAGE_UNITS || level < 0 || layer < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (access != GL_READ_ONLY && access != GL_WRITE_ONLY && access != GL_READ_WRITE) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!image_format(format)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (texture) {
        if (!(t = by_name(ts, texture))) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return;
        }
        if (!t->immutable_levels && t->target != GL_TEXTURE_BUFFER_OES) { /* ES 3.1: an immutable texture's
                                                                             * only; a buffer texture (EXT_texture_buffer) */
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
    }
    if (!(im = image_units(ts))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    im += unit;
    im->t = t;
    im->level = level;
    im->layered = layered ? GL_TRUE : GL_FALSE;
    im->layer = layer;
    im->access = access;
    im->format = format;
}

/* glGetIntegeri_v and glGetBooleani_v's GL_IMAGE_BINDING_* (state.c asks):
 * -1 another query, 0 an error set, 1 *v. */
int ogles2_image_query(struct OGLES3Context *ctx, GLenum pname, GLuint index, GLint64 *v)
{
    struct OGLES3TexState *ts;
    const struct OGLES3ImageUnit *im;
    if (pname != GL_IMAGE_BINDING_NAME && pname != GL_IMAGE_BINDING_LEVEL && pname != GL_IMAGE_BINDING_LAYERED &&
        pname != GL_IMAGE_BINDING_LAYER && pname != GL_IMAGE_BINDING_ACCESS && pname != GL_IMAGE_BINDING_FORMAT)
        return -1;
    if (index >= MAX_IMAGE_UNITS) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    if (!(ts = ts_get(ctx)) || !(im = image_units(ts))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return 0;
    }
    im += index;
    *v = pname == GL_IMAGE_BINDING_NAME    ? (GLint64)(im->t ? im->t->name : 0)
       : pname == GL_IMAGE_BINDING_LEVEL   ? (GLint64)im->level
       : pname == GL_IMAGE_BINDING_LAYERED ? (GLint64)im->layered
       : pname == GL_IMAGE_BINDING_LAYER   ? (GLint64)im->layer
       : pname == GL_IMAGE_BINDING_ACCESS  ? (GLint64)im->access
                                           : (GLint64)im->format;
    return 1;
}

void ogles2_glDeleteTextures(struct OGLES3Context *ctx, GLsizei n, const GLuint *textures)
{
    ogles2_labels_forget(ctx, GL_TEXTURE, n, textures); /* KHR_debug's labels of the names */
    struct OGLES3TexState *ts;
    struct OGLES3Context *m;
    GLsizei k;
    int u;
    if (!ogles2_context_valid(ctx))
        return;
    if (n < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(ts = ts_get(ctx)) || !textures)
        return;
    ogles2_trace(ctx, "glDeleteTextures", n, n ? textures[0] : 0);
    for (k = 0; k < n; k++) {
        struct OGLES3Texture *t = by_name(ts, textures[k]);
        if (!t)
            continue;
        /* Detached from this context's bound framebuffer (its job drawing
         * into it rendered first); other framebuffers keep it (GLES 2.0
         * 4.4.3). Every member of the share group unbinds it. */
        ogles2_fbo_texture_deleted(ctx, t);
        for (m = ctx->share->first; m; m = m->share_next) {
            struct OGLES3TexState *mts = m->tex;
            if (!mts)
                continue;
            for (u = 0; u < OGLES3_MAX_TEXTURE_UNITS; u++) { /* deleting unbinds (GLES 2.0 3.7.13) */
                if (mts->unit2d[u] == t)
                    mts->unit2d[u] = &mts->default2d;
                if (mts->unitcube[u] == t)
                    mts->unitcube[u] = &mts->defaultcube;
                if (mts->unitrect[u] == t)
                    mts->unitrect[u] = &mts->defaultrect;
                if (mts->unit3d[u] == t)
                    mts->unit3d[u] = &mts->default3d;
                if (mts->unitarray[u] == t)
                    mts->unitarray[u] = &mts->defaultarray;
                if (mts->unit2dms[u] == t)
                    mts->unit2dms[u] = &mts->default2dms;
                if (mts->unitcubearray[u] == t)
                    mts->unitcubearray[u] = &mts->defaultcubearray;
                if (mts->unitbuffer[u] == t)
                    mts->unitbuffer[u] = &mts->defaultbuffer;
                if (mts->unit2dmsarray[u] == t)
                    mts->unit2dmsarray[u] = &mts->default2dmsarray;
            }
            image_units_forget(mts, t); /* ES 3.1: the image units it was bound to */
        }
        ts->sh->tex[ogles2_name_slot(&ts->sh->far_tex, t->name, FALSE)] = 0;
        ogles2_name_forget(&ts->sh->far_tex, t->name);
        if (t->fbo_refs)
            t->orphan = TRUE; /* still attached: lives on, nameless */
        else
            destroy(ctx, ts, t);
    }
}

/* fbo.c: an attachment point refers to t, or no longer does. An orphan goes
 * with its last attachment; at aglDestroyContext (`now`: the jobs are
 * finished) without waiting for jobs. */
void ogles2_texture_attach(struct OGLES3Texture *t)
{
    t->fbo_refs++;
}

void ogles2_texture_detach(struct OGLES3Context *ctx, struct OGLES3Texture *t, BOOL now)
{
    struct OGLES3TexState *ts;
    if (t->fbo_refs)
        t->fbo_refs--;
    if (t->fbo_refs || !t->orphan)
        return;
    if (now || !(ts = ts_get(ctx))) {
        free_levels(t);
        FreeVec(t);
        return;
    }
    destroy(ctx, ts, t);
}

GLboolean ogles2_glIsTexture(struct OGLES3Context *ctx, GLuint texture)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return GL_FALSE;
    t = by_name(ts, texture);
    return t && t->target ? GL_TRUE : GL_FALSE;
}

void ogles2_glActiveTexture(struct OGLES3Context *ctx, GLenum texture)
{
    struct OGLES3TexState *ts;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    if (texture < GL_TEXTURE0 || texture >= GL_TEXTURE0 + OGLES3_MAX_TEXTURE_UNITS) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    ts->active = (UBYTE)(texture - GL_TEXTURE0);
}

void ogles2_glBindTexture(struct OGLES3Context *ctx, GLenum target, GLuint texture)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    if (!ogles2_entry_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP && target != GL_TEXTURE_RECTANGLE &&
        target != GL_TEXTURE_3D && /* GLES2 contexts too: OES_texture_3D */
        !(ogles2_es3(ctx) && target == GL_TEXTURE_2D_ARRAY) &&
        !(ogles2_es31(ctx) && (target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ||
                               target == GL_TEXTURE_BUFFER_OES || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES))) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!texture) {
        t = target == GL_TEXTURE_2D ? &ts->default2d
          : target == GL_TEXTURE_CUBE_MAP ? &ts->defaultcube
          : target == GL_TEXTURE_3D ? &ts->default3d
          : target == GL_TEXTURE_2D_ARRAY ? &ts->defaultarray
          : target == GL_TEXTURE_2D_MULTISAMPLE ? &ts->default2dms
          : target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ? &ts->defaultcubearray
          : target == GL_TEXTURE_BUFFER_OES ? &ts->defaultbuffer
          : target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES ? &ts->default2dmsarray : &ts->defaultrect;
    } else {
        t = by_name(ts, texture);
        /* GLES2 lets a program bind a name glGenTextures did not return. */
        if (!t && !(t = create(ts, texture))) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
        if (t->target && t->target != target) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
        if (!t->target) {
            t->target = target;
            rect_defaults(t);
        }
    }
    if (target == GL_TEXTURE_2D)
        ts->unit2d[ts->active] = t;
    else if (target == GL_TEXTURE_CUBE_MAP)
        ts->unitcube[ts->active] = t;
    else if (target == GL_TEXTURE_3D)
        ts->unit3d[ts->active] = t;
    else if (target == GL_TEXTURE_2D_ARRAY)
        ts->unitarray[ts->active] = t;
    else if (target == GL_TEXTURE_2D_MULTISAMPLE)
        ts->unit2dms[ts->active] = t;
    else if (target == GL_TEXTURE_CUBE_MAP_ARRAY_OES)
        ts->unitcubearray[ts->active] = t;
    else if (target == GL_TEXTURE_BUFFER_OES)
        ts->unitbuffer[ts->active] = t;
    else if (target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES)
        ts->unit2dmsarray[ts->active] = t;
    else
        ts->unitrect[ts->active] = t;
}

/* ---- parameters ---- */

static struct OGLES3Texture *bound(struct OGLES3Context *ctx, struct OGLES3TexState *ts, GLenum target)
{
    if (target == GL_TEXTURE_2D)
        return ts->unit2d[ts->active];
    if (target == GL_TEXTURE_CUBE_MAP)
        return ts->unitcube[ts->active];
    if (target == GL_TEXTURE_RECTANGLE)
        return ts->unitrect[ts->active];
    if (target == GL_TEXTURE_3D) /* GLES2 contexts too: OES_texture_3D */
        return ts->unit3d[ts->active];
    if (ogles2_es3(ctx) && target == GL_TEXTURE_2D_ARRAY)
        return ts->unitarray[ts->active];
    if (ogles2_es31(ctx) && target == GL_TEXTURE_2D_MULTISAMPLE)
        return ts->unit2dms[ts->active];
    if (ogles2_es31(ctx) && target == GL_TEXTURE_CUBE_MAP_ARRAY_OES)
        return ts->unitcubearray[ts->active];
    if (ogles2_es31(ctx) && target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES)
        return ts->unit2dmsarray[ts->active];
    ogles2_error(ctx, GL_INVALID_ENUM);
    return 0;
}

/* Unit `unit`'s texture of a sampler kind (OGLES3_TEX_*, not NONE). */
static struct OGLES3Texture *unit_texture(struct OGLES3TexState *ts, int kind, int unit)
{
    kind &= ~OGLES3_TEX_INT;
    return kind == OGLES3_TEX_CUBE    ? ts->unitcube[unit]
         : kind == OGLES3_TEX_RECT    ? ts->unitrect[unit]
         : kind == OGLES3_TEX_3D      ? ts->unit3d[unit]
         : kind == OGLES3_TEX_ARRAY   ? ts->unitarray[unit]
         : kind == OGLES3_TEX_2DMS    ? ts->unit2dms[unit]
         : kind == OGLES3_TEX_CUBEARRAY ? ts->unitcubearray[unit]
         : kind == OGLES3_TEX_BUFFER  ? ts->unitbuffer[unit]
         : kind == OGLES3_TEX_2DMSARRAY ? ts->unit2dmsarray[unit] : ts->unit2d[unit];
}

/* The largest anisotropy (the sampler's 2, 4, 8 or 16) and LOD bias (its
 * s8.8 field holds more; Mesa's v3d screen offers 15). */
#define MAX_ANISOTROPY 16.0f
#define MAX_LOD_BIAS   15.0f

/* A sampler parameter (ES 3.0 3.8.2: a texture's and a sampler object's)
 * given as `i` (gl*Parameteri*) or `f` (gl*Parameterf*): enums read i, the
 * float parameters f (GL converts either way). GL_NO_ERROR, or the error
 * (GL_INVALID_ENUM for a pname that is none). */
static GLenum smp_param(struct OGLES3Context *ctx, struct OGLES3SamplerParams *sp, GLenum pname, GLint i,
                        GLfloat f)
{
    GLenum e = (GLenum)i;
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER:
        if (e != GL_NEAREST && e != GL_LINEAR && e != GL_NEAREST_MIPMAP_NEAREST &&
            e != GL_LINEAR_MIPMAP_NEAREST && e != GL_NEAREST_MIPMAP_LINEAR && e != GL_LINEAR_MIPMAP_LINEAR)
            return GL_INVALID_ENUM;
        sp->min_filter = e;
        return GL_NO_ERROR;
    case GL_TEXTURE_MAG_FILTER:
        if (e != GL_NEAREST && e != GL_LINEAR)
            return GL_INVALID_ENUM;
        sp->mag_filter = e;
        return GL_NO_ERROR;
    case GL_TEXTURE_WRAP_R: /* ES 3.0; OES_texture_3D's GL_TEXTURE_WRAP_R_OES in GLES2 contexts */
        /* fall through */
    case GL_TEXTURE_WRAP_S:
    case GL_TEXTURE_WRAP_T:
        if (e != GL_REPEAT && e != GL_CLAMP_TO_EDGE && e != GL_MIRRORED_REPEAT && e != GL_MIRROR_CLAMP_TO_EDGE &&
            e != GL_CLAMP_TO_BORDER_EXT) /* EXT_texture_border_clamp, every context */
            return GL_INVALID_ENUM;
        if (pname == GL_TEXTURE_WRAP_S)
            sp->wrap_s = e;
        else if (pname == GL_TEXTURE_WRAP_T)
            sp->wrap_t = e;
        else
            sp->wrap_r = e;
        return GL_NO_ERROR;
    case GL_TEXTURE_MAX_ANISOTROPY_EXT:
        if (!(f >= 1.0f)) /* EXT_texture_filter_anisotropic: below 1 (or NaN) */
            return GL_INVALID_VALUE;
        sp->max_aniso = f > MAX_ANISOTROPY ? MAX_ANISOTROPY : f;
        return GL_NO_ERROR;
    case GL_TEXTURE_MIN_LOD:
        sp->min_lod = f;
        return GL_NO_ERROR;
    case GL_TEXTURE_MAX_LOD:
        sp->max_lod = f;
        return GL_NO_ERROR;
    /* ES 3.0's depth comparison (stage B item 8); EXT_shadow_samplers'
     * in GLES2 contexts (the same enums) */
    case GL_TEXTURE_COMPARE_MODE:
        if (e != GL_NONE && e != GL_COMPARE_REF_TO_TEXTURE)
            return GL_INVALID_ENUM;
        sp->compare_mode = e;
        return GL_NO_ERROR;
    case GL_TEXTURE_COMPARE_FUNC:
        if (e < GL_NEVER || e > GL_ALWAYS)
            return GL_INVALID_ENUM;
        sp->compare_func = e;
        return GL_NO_ERROR;
    case GL_TEXTURE_SRGB_DECODE_EXT: /* ES3 contexts (the sRGB formats are theirs) */
        if (!ogles2_es3(ctx))
            return GL_INVALID_ENUM;
        if (e != GL_DECODE_EXT && e != GL_SKIP_DECODE_EXT)
            return GL_INVALID_ENUM;
        sp->srgb_decode = e;
        return GL_NO_ERROR;
    default:
        return GL_INVALID_ENUM;
    }
}

/* A sampler parameter's value, as a float; FALSE if pname is none. */
static BOOL smp_get(struct OGLES3Context *ctx, const struct OGLES3SamplerParams *sp, GLenum pname, GLfloat *v)
{
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER:          *v = (GLfloat)sp->min_filter; return TRUE;
    case GL_TEXTURE_MAG_FILTER:          *v = (GLfloat)sp->mag_filter; return TRUE;
    case GL_TEXTURE_WRAP_S:              *v = (GLfloat)sp->wrap_s; return TRUE;
    case GL_TEXTURE_WRAP_T:              *v = (GLfloat)sp->wrap_t; return TRUE;
    case GL_TEXTURE_MAX_ANISOTROPY_EXT:  *v = sp->max_aniso; return TRUE;
    case GL_TEXTURE_MIN_LOD:             *v = sp->min_lod; return TRUE;
    case GL_TEXTURE_MAX_LOD:             *v = sp->max_lod; return TRUE;
    case GL_TEXTURE_WRAP_R:       /* OES_texture_3D's in GLES2 contexts */
    case GL_TEXTURE_COMPARE_MODE: /* EXT_shadow_samplers' in GLES2 contexts */
    case GL_TEXTURE_COMPARE_FUNC:
        *v = (GLfloat)(pname == GL_TEXTURE_WRAP_R ? sp->wrap_r
                       : pname == GL_TEXTURE_COMPARE_MODE ? sp->compare_mode : sp->compare_func);
        return TRUE;
    case GL_TEXTURE_SRGB_DECODE_EXT:
        if (!ogles2_es3(ctx))
            return FALSE;
        *v = (GLfloat)sp->srgb_decode;
        return TRUE;
    default:
        return FALSE;
    }
}

/* glGet*Parameteriv: enums and levels exact, the float parameters rounded. */
static BOOL exact_param(GLenum pname)
{
    return pname != GL_TEXTURE_MAX_ANISOTROPY_EXT && pname != GL_TEXTURE_LOD_BIAS &&
           pname != GL_TEXTURE_MIN_LOD && pname != GL_TEXTURE_MAX_LOD;
}

/* A texture parameter given as `i` or `f` (as smp_param's). */
static void tex_param(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLint i, GLfloat f)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    GLenum e = (GLenum)i, err;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)) || !(t = bound(ctx, ts, target)))
        return;
    /* ARB_texture_rectangle: no mipmapping, clamped coordinates only (of
     * desktop GL's three, the one GLES2 has), base level 0. */
    if (target == GL_TEXTURE_RECTANGLE) {
        if ((pname == GL_TEXTURE_MIN_FILTER && e != GL_NEAREST && e != GL_LINEAR) ||
            ((pname == GL_TEXTURE_WRAP_S || pname == GL_TEXTURE_WRAP_T) && e != GL_CLAMP_TO_EDGE)) {
            ogles2_error(ctx, GL_INVALID_ENUM);
            return;
        }
        if (pname == GL_TEXTURE_BASE_LEVEL && i != 0) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
    }
    /* ES 3.1 8.10: a multisample texture has no sampler state, and its one
     * level is the base level (an array's too) */
    if (target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES) {
        if (pname != GL_TEXTURE_BASE_LEVEL && pname != GL_TEXTURE_MAX_LEVEL && pname != GL_DEPTH_STENCIL_TEXTURE_MODE &&
            (pname < GL_TEXTURE_SWIZZLE_R || pname > GL_TEXTURE_SWIZZLE_A)) {
            ogles2_error(ctx, GL_INVALID_ENUM);
            return;
        }
        if (pname == GL_TEXTURE_BASE_LEVEL && i != 0) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
    }
    switch (pname) {
    case GL_DEPTH_STENCIL_TEXTURE_MODE: /* ES 3.1 */
        if (!ogles2_es31(ctx) || (e != GL_DEPTH_COMPONENT && e != GL_STENCIL_INDEX))
            break;
        t->ds_mode = e;
        t->pver++;
        return;
    case GL_TEXTURE_LOD_BIAS:
        t->lod_bias = f; /* clamped where it is used (GL keeps the value) */
        t->pver++;
        return;
    case GL_TEXTURE_BASE_LEVEL:
    case GL_TEXTURE_MAX_LEVEL:
        if (i < 0) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return;
        }
        if (pname == GL_TEXTURE_BASE_LEVEL)
            t->base_level = i;
        else
            t->max_level = i;
        t->pver++;
        return;
    /* ES 3.0's swizzle (stage B item 8) */
    case GL_TEXTURE_SWIZZLE_R:
    case GL_TEXTURE_SWIZZLE_G:
    case GL_TEXTURE_SWIZZLE_B:
    case GL_TEXTURE_SWIZZLE_A:
        if (!ogles2_es3(ctx) ||
            (e != GL_RED && e != GL_GREEN && e != GL_BLUE && e != GL_ALPHA && e != GL_ZERO && e != GL_ONE))
            break;
        t->gl_swizzle[pname - GL_TEXTURE_SWIZZLE_R] = e;
        t->pver++;
        return;
    default:
        if ((err = smp_param(ctx, &t->s, pname, i, f)) != GL_NO_ERROR) {
            ogles2_error(ctx, err);
            return;
        }
        t->pver++;
        return;
    }
    ogles2_error(ctx, GL_INVALID_ENUM);
}

/* GL's conversion of a float to an integer parameter: the nearest. */
static GLint round_param(GLfloat f)
{
    return f < 0.0f ? -(GLint)(0.5f - f) : (GLint)(f + 0.5f);
}

void ogles2_glTexParameteri(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLint param)
{
    tex_param(ctx, target, pname, param, (GLfloat)param);
}

void ogles2_glTexParameterf(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLfloat param)
{
    tex_param(ctx, target, pname, round_param(param), param);
}

/* EXT_texture_border_clamp's colour (ES 3.2 8.10, Mesa's
 * _mesa_TexParameter*): given as floats (BORDER_F), as glTexParameteriv's
 * integers, normalized (BORDER_N), or as glTexParameterI*'s integers, kept
 * as they are for an integer texture (BORDER_I, BORDER_UI). The words are
 * stored as given; the sampler record converts them for the format. */
enum { BORDER_F, BORDER_N, BORDER_I, BORDER_UI };

static ULONG f2u(GLfloat f);
static GLfloat u2f(ULONG u);

static void border_set(struct OGLES3SamplerParams *sp, const void *v, int how)
{
    int k;
    for (k = 0; k < 4; k++) {
        if (how == BORDER_F) {
            sp->border[k] = f2u(((const GLfloat *)v)[k]);
        } else if (how == BORDER_N) {
            GLfloat f = (GLfloat)((double)((const GLint *)v)[k] / 2147483647.0);
            sp->border[k] = f2u(f < -1.0f ? -1.0f : f);
        } else {
            sp->border[k] = ((const ULONG *)v)[k];
        }
    }
}

/* The colour read back as glGet*Parameterfv's floats, glGet*Parameteriv's
 * normalized integers (Mesa: clamped to [0,1], FLOAT_TO_INT) or
 * glGet*ParameterI*'s words. */
static void border_get(const struct OGLES3SamplerParams *sp, void *v, int how)
{
    int k;
    for (k = 0; k < 4; k++) {
        if (how == BORDER_F) {
            ((GLfloat *)v)[k] = u2f(sp->border[k]);
        } else if (how == BORDER_N) {
            GLfloat f = u2f(sp->border[k]);
            ((GLint *)v)[k] = !(f > 0.0f) ? 0 : f >= 1.0f ? 0x7FFFFFFF : (GLint)((double)f * 2147483647.0);
        } else {
            ((ULONG *)v)[k] = sp->border[k];
        }
    }
}

/* The bound texture whose border colour is set or read; 0 (the error set) if none. */
static struct OGLES3Texture *border_texture(struct OGLES3Context *ctx, GLenum target)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)) || !(t = bound(ctx, ts, target)))
        return 0;
    if (target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES) { /* no sampler state (ES 3.1 8.10) */
        ogles2_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
    return t;
}

static void tex_border(struct OGLES3Context *ctx, GLenum target, const void *v, int how)
{
    struct OGLES3Texture *t = border_texture(ctx, target);
    if (!t)
        return;
    border_set(&t->s, v, how);
    t->pver++;
}

void ogles2_glTexParameteriv(struct OGLES3Context *ctx, GLenum target, GLenum pname,
                             const GLint *params)
{
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        tex_border(ctx, target, params, BORDER_N);
    else if (params)
        tex_param(ctx, target, pname, params[0], (GLfloat)params[0]);
}

void ogles2_glTexParameterfv(struct OGLES3Context *ctx, GLenum target, GLenum pname,
                             const GLfloat *params)
{
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        tex_border(ctx, target, params, BORDER_F);
    else if (params)
        tex_param(ctx, target, pname, round_param(params[0]), params[0]);
}

/* EXT_/OES_texture_border_clamp's glTexParameterI*: the border colour's
 * integers as they are; any other parameter as glTexParameteriv's. */
void ogles2_glTexParameterIivEXT(struct OGLES3Context *ctx, GLenum target, GLenum pname, const GLint *params)
{
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        tex_border(ctx, target, params, BORDER_I);
    else if (params)
        tex_param(ctx, target, pname, params[0], (GLfloat)params[0]);
}

void ogles2_glTexParameterIuivEXT(struct OGLES3Context *ctx, GLenum target, GLenum pname, const GLuint *params)
{
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        tex_border(ctx, target, params, BORDER_UI);
    else if (params)
        tex_param(ctx, target, pname, (GLint)params[0], (GLfloat)params[0]);
}

void ogles2_glTexParameterIivOES(struct OGLES3Context *ctx, GLenum target, GLenum pname, const GLint *params)
{
    ogles2_glTexParameterIivEXT(ctx, target, pname, params);
}

void ogles2_glTexParameterIuivOES(struct OGLES3Context *ctx, GLenum target, GLenum pname, const GLuint *params)
{
    ogles2_glTexParameterIuivEXT(ctx, target, pname, params);
}

/* A parameter's value, as a float; FALSE (GL_INVALID_ENUM set) if pname is none. */
static BOOL get_param(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLfloat *v)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)) || !(t = bound(ctx, ts, target)))
        return FALSE;
    if ((target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES) && smp_get(ctx, &t->s, pname, v))
        pname = GL_NONE; /* no sampler state (ES 3.1 8.10): GL_INVALID_ENUM below */
    switch (pname) {
    case GL_DEPTH_STENCIL_TEXTURE_MODE:
        if (!ogles2_es31(ctx))
            break;
        *v = (GLfloat)t->ds_mode;
        return TRUE;
    case GL_TEXTURE_LOD_BIAS:            *v = t->lod_bias; return TRUE;
    case GL_TEXTURE_IMMUTABLE_FORMAT: /* EXT_texture_storage's in GLES2 contexts */
    case GL_TEXTURE_IMMUTABLE_LEVELS:
        if (!ogles2_es3(ctx) && pname == GL_TEXTURE_IMMUTABLE_LEVELS)
            break;
        *v = pname == GL_TEXTURE_IMMUTABLE_LEVELS ? (GLfloat)t->immutable_levels
                                                  : (t->immutable_levels ? 1.0f : 0.0f);
        return TRUE;
    case GL_TEXTURE_BASE_LEVEL:          *v = (GLfloat)t->base_level; return TRUE;
    case GL_TEXTURE_MAX_LEVEL:           *v = (GLfloat)t->max_level; return TRUE;
    case GL_TEXTURE_SWIZZLE_R:
    case GL_TEXTURE_SWIZZLE_G:
    case GL_TEXTURE_SWIZZLE_B:
    case GL_TEXTURE_SWIZZLE_A:
        if (!ogles2_es3(ctx))
            break;
        *v = (GLfloat)t->gl_swizzle[pname - GL_TEXTURE_SWIZZLE_R];
        return TRUE;
    default:
        if (smp_get(ctx, &t->s, pname, v))
            return TRUE;
        break;
    }
    ogles2_error(ctx, GL_INVALID_ENUM);
    return FALSE;
}

void ogles2_glGetTexParameteriv(struct OGLES3Context *ctx, GLenum target, GLenum pname,
                                GLint *params)
{
    GLfloat v;
    struct OGLES3Texture *t;
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT) {
        if ((t = border_texture(ctx, target)))
            border_get(&t->s, params, BORDER_N);
    } else if (params && get_param(ctx, target, pname, &v))
        *params = exact_param(pname) ? (GLint)(ULONG)v : round_param(v);
}

/* glGetTexParameterI*: the border colour's words, else glGetTexParameteriv's. */
static void get_tex_param_i(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLint *params, int how)
{
    struct OGLES3Texture *t;
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT) {
        if ((t = border_texture(ctx, target)))
            border_get(&t->s, params, how);
    } else
        ogles2_glGetTexParameteriv(ctx, target, pname, params);
}

void ogles2_glGetTexParameterIivEXT(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLint *params)
{
    get_tex_param_i(ctx, target, pname, params, BORDER_I);
}

void ogles2_glGetTexParameterIuivEXT(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLuint *params)
{
    get_tex_param_i(ctx, target, pname, (GLint *)params, BORDER_UI);
}

void ogles2_glGetTexParameterIivOES(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLint *params)
{
    get_tex_param_i(ctx, target, pname, params, BORDER_I);
}

void ogles2_glGetTexParameterIuivOES(struct OGLES3Context *ctx, GLenum target, GLenum pname, GLuint *params)
{
    get_tex_param_i(ctx, target, pname, (GLint *)params, BORDER_UI);
}

void ogles2_glGetTexParameterfv(struct OGLES3Context *ctx, GLenum target, GLenum pname,
                                GLfloat *params)
{
    GLfloat v;
    struct OGLES3Texture *t;
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT) {
        if ((t = border_texture(ctx, target)))
            border_get(&t->s, params, BORDER_F);
    } else if (params && get_param(ctx, target, pname, &v))
        *params = v;
}

/* ---- ES 3.1's glGetTexLevelParameter* (stage D item 4) ---- */

/* A sized internal format's components: red, green, blue, alpha, depth
 * and stencil bits, the shared exponent's, the colour's and depth's
 * component types (GL_UNSIGNED_NORMALIZED, ...; 0 none), and whether it is
 * compressed (its sizes those it decodes to). */
struct level_fmt
{
    GLenum f;
    UBYTE r, g, b, a, d, s, shared;
    GLenum ctype, dtype;
    BOOL compressed;
};

#define UN GL_UNSIGNED_NORMALIZED
#define SN GL_SIGNED_NORMALIZED
static const struct level_fmt level_fmts[] = {
    {GL_R8, 8, 0, 0, 0, 0, 0, 0, UN, 0, 0}, {GL_R8_SNORM, 8, 0, 0, 0, 0, 0, 0, SN, 0, 0},
    {GL_RG8, 8, 8, 0, 0, 0, 0, 0, UN, 0, 0}, {GL_RG8_SNORM, 8, 8, 0, 0, 0, 0, 0, SN, 0, 0},
    {GL_RGB8, 8, 8, 8, 0, 0, 0, 0, UN, 0, 0}, {GL_RGB8_SNORM, 8, 8, 8, 0, 0, 0, 0, SN, 0, 0},
    {GL_RGB565, 5, 6, 5, 0, 0, 0, 0, UN, 0, 0}, {GL_RGBA4, 4, 4, 4, 4, 0, 0, 0, UN, 0, 0},
    {GL_RGB5_A1, 5, 5, 5, 1, 0, 0, 0, UN, 0, 0}, {GL_RGBA8, 8, 8, 8, 8, 0, 0, 0, UN, 0, 0},
    {GL_RGBA8_SNORM, 8, 8, 8, 8, 0, 0, 0, SN, 0, 0}, {GL_RGB10_A2, 10, 10, 10, 2, 0, 0, 0, UN, 0, 0},
    {GL_RGB10_A2UI, 10, 10, 10, 2, 0, 0, 0, GL_UNSIGNED_INT, 0, 0}, {GL_SRGB8, 8, 8, 8, 0, 0, 0, 0, UN, 0, 0},
    {GL_SRGB8_ALPHA8, 8, 8, 8, 8, 0, 0, 0, UN, 0, 0}, {GL_R16F, 16, 0, 0, 0, 0, 0, 0, GL_FLOAT, 0, 0},
    {GL_RG16F, 16, 16, 0, 0, 0, 0, 0, GL_FLOAT, 0, 0}, {GL_RGB16F, 16, 16, 16, 0, 0, 0, 0, GL_FLOAT, 0, 0},
    {GL_RGBA16F, 16, 16, 16, 16, 0, 0, 0, GL_FLOAT, 0, 0}, {GL_R32F, 32, 0, 0, 0, 0, 0, 0, GL_FLOAT, 0, 0},
    {GL_RG32F, 32, 32, 0, 0, 0, 0, 0, GL_FLOAT, 0, 0}, {GL_RGB32F, 32, 32, 32, 0, 0, 0, 0, GL_FLOAT, 0, 0},
    {GL_RGBA32F, 32, 32, 32, 32, 0, 0, 0, GL_FLOAT, 0, 0},
    {GL_R11F_G11F_B10F, 11, 11, 10, 0, 0, 0, 0, GL_FLOAT, 0, 0}, {GL_RGB9_E5, 9, 9, 9, 0, 0, 0, 5, GL_FLOAT, 0, 0},
    {GL_R8I, 8, 0, 0, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_R8UI, 8, 0, 0, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_R16I, 16, 0, 0, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_R16UI, 16, 0, 0, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_R32I, 32, 0, 0, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_R32UI, 32, 0, 0, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RG8I, 8, 8, 0, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_RG8UI, 8, 8, 0, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RG16I, 16, 16, 0, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_RG16UI, 16, 16, 0, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RG32I, 32, 32, 0, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_RG32UI, 32, 32, 0, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RGB8I, 8, 8, 8, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_RGB8UI, 8, 8, 8, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RGB16I, 16, 16, 16, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_RGB16UI, 16, 16, 16, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RGB32I, 32, 32, 32, 0, 0, 0, 0, GL_INT, 0, 0}, {GL_RGB32UI, 32, 32, 32, 0, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RGBA8I, 8, 8, 8, 8, 0, 0, 0, GL_INT, 0, 0}, {GL_RGBA8UI, 8, 8, 8, 8, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RGBA16I, 16, 16, 16, 16, 0, 0, 0, GL_INT, 0, 0}, {GL_RGBA16UI, 16, 16, 16, 16, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_RGBA32I, 32, 32, 32, 32, 0, 0, 0, GL_INT, 0, 0}, {GL_RGBA32UI, 32, 32, 32, 32, 0, 0, 0, GL_UNSIGNED_INT, 0, 0},
    {GL_DEPTH_COMPONENT16, 0, 0, 0, 0, 16, 0, 0, 0, UN, 0}, {GL_DEPTH_COMPONENT24, 0, 0, 0, 0, 24, 0, 0, 0, UN, 0},
    {GL_DEPTH_COMPONENT32F, 0, 0, 0, 0, 32, 0, 0, 0, GL_FLOAT, 0},
    {GL_DEPTH24_STENCIL8, 0, 0, 0, 0, 24, 8, 0, 0, UN, 0}, {GL_DEPTH32F_STENCIL8, 0, 0, 0, 0, 32, 8, 0, 0, GL_FLOAT, 0},
    {GL_STENCIL_INDEX8, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0},
    /* compressed: ETC2/EAC (ES 3.0), ETC1, S3TC */
    {GL_COMPRESSED_R11_EAC, 11, 0, 0, 0, 0, 0, 0, UN, 0, 1}, {GL_COMPRESSED_SIGNED_R11_EAC, 11, 0, 0, 0, 0, 0, 0, SN, 0, 1},
    {GL_COMPRESSED_RG11_EAC, 11, 11, 0, 0, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_SIGNED_RG11_EAC, 11, 11, 0, 0, 0, 0, 0, SN, 0, 1},
    {GL_COMPRESSED_RGB8_ETC2, 8, 8, 8, 0, 0, 0, 0, UN, 0, 1}, {GL_COMPRESSED_SRGB8_ETC2, 8, 8, 8, 0, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2, 8, 8, 8, 1, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2, 8, 8, 8, 1, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_RGBA8_ETC2_EAC, 8, 8, 8, 8, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC, 8, 8, 8, 8, 0, 0, 0, UN, 0, 1},
    {GL_ETC1_RGB8_OES, 8, 8, 8, 0, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 5, 6, 5, 0, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 5, 5, 5, 1, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 5, 6, 5, 4, 0, 0, 0, UN, 0, 1},
    {GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 5, 6, 5, 8, 0, 0, 0, UN, 0, 1},
};
#undef UN
#undef SN

/* An unsized format and type as the sized format they store (ES 3.0 table
 * 3.2's pairs, OES_texture_float's and the luminance and alpha ones as
 * their nearest); 0 for none. */
static GLenum unsized_as_sized(GLenum format, GLenum type)
{
    BOOL half = type == GL_HALF_FLOAT || type == GL_HALF_FLOAT_OES, fl = type == GL_FLOAT;
    switch (format) {
    case GL_RGBA:
    case GL_BGRA_EXT:
        return type == GL_UNSIGNED_SHORT_4_4_4_4 ? GL_RGBA4 : type == GL_UNSIGNED_SHORT_5_5_5_1 ? GL_RGB5_A1
             : fl ? GL_RGBA32F : half ? GL_RGBA16F : GL_RGBA8;
    case GL_RGB:
        return type == GL_UNSIGNED_SHORT_5_6_5 ? GL_RGB565 : fl ? GL_RGB32F : half ? GL_RGB16F : GL_RGB8;
    case GL_LUMINANCE_ALPHA:
        return fl ? GL_RG32F : half ? GL_RG16F : GL_RG8;
    case GL_LUMINANCE:
    case GL_ALPHA:
        return fl ? GL_R32F : half ? GL_R16F : GL_R8;
    case GL_DEPTH_COMPONENT:
        return type == GL_UNSIGNED_SHORT ? GL_DEPTH_COMPONENT16 : fl ? GL_DEPTH_COMPONENT32F : GL_DEPTH_COMPONENT24;
    case GL_DEPTH_STENCIL:
        return type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV ? GL_DEPTH32F_STENCIL8 : GL_DEPTH24_STENCIL8;
    default:
        return 0;
    }
}

/* ---- EXT_/OES_texture_buffer (ES 3.2 plan item 4) ----
 * A GL_TEXTURE_BUFFER texture reads a buffer's texels with texelFetch: the
 * TMU's 1D raster texture at the buffer's GPU copy (Mesa's
 * v3d_setup_texture_shader_state_from_buffer), the copy in the GPU's byte
 * order for its components (ogles2_buffer_texels: the words for 32-bit
 * ones, the bytes, or 16-bit values). EXT_texture_buffer's RGB32 formats
 * (V3D has no RGB32 textures, Mesa's v3d leaves the extension off for
 * them): GL_INVALID_ENUM, logged; image units do not take buffer
 * textures (an imageBuffer reads the fallback). */
struct tbo_fmt
{
    GLenum f;
    UBYTE hw, cs, bytes, nc;        /* TMU format, component and texel bytes, components */
};

static const struct tbo_fmt tbo_fmts[] = {
    {GL_R8, V3D_TEXTURE_DATA_FORMAT_R8, 1, 1, 1},
    {GL_R16F, V3D_TEXTURE_DATA_FORMAT_R16F, 2, 2, 1},
    {GL_R32F, V3D_TEXTURE_DATA_FORMAT_R32F, 4, 4, 1},
    {GL_R8I, V3D_TEXTURE_DATA_FORMAT_R8I, 1, 1, 1},
    {GL_R16I, V3D_TEXTURE_DATA_FORMAT_R16I, 2, 2, 1},
    {GL_R32I, V3D_TEXTURE_DATA_FORMAT_R32I, 4, 4, 1},
    {GL_R8UI, V3D_TEXTURE_DATA_FORMAT_R8UI, 1, 1, 1},
    {GL_R16UI, V3D_TEXTURE_DATA_FORMAT_R16UI, 2, 2, 1},
    {GL_R32UI, V3D_TEXTURE_DATA_FORMAT_R32UI, 4, 4, 1},
    {GL_RG8, V3D_TEXTURE_DATA_FORMAT_RG8, 1, 2, 2},
    {GL_RG16F, V3D_TEXTURE_DATA_FORMAT_RG16F, 2, 4, 2},
    {GL_RG32F, V3D_TEXTURE_DATA_FORMAT_RG32F, 4, 8, 2},
    {GL_RG8I, V3D_TEXTURE_DATA_FORMAT_RG8I, 1, 2, 2},
    {GL_RG16I, V3D_TEXTURE_DATA_FORMAT_RG16I, 2, 4, 2},
    {GL_RG32I, V3D_TEXTURE_DATA_FORMAT_RG32I, 4, 8, 2},
    {GL_RG8UI, V3D_TEXTURE_DATA_FORMAT_RG8UI, 1, 2, 2},
    {GL_RG16UI, V3D_TEXTURE_DATA_FORMAT_RG16UI, 2, 4, 2},
    {GL_RG32UI, V3D_TEXTURE_DATA_FORMAT_RG32UI, 4, 8, 2},
    {GL_RGBA8, V3D_TEXTURE_DATA_FORMAT_RGBA8, 1, 4, 4},
    {GL_RGBA16F, V3D_TEXTURE_DATA_FORMAT_RGBA16F, 2, 8, 4},
    {GL_RGBA32F, V3D_TEXTURE_DATA_FORMAT_RGBA32F, 4, 16, 4},
    {GL_RGBA8I, V3D_TEXTURE_DATA_FORMAT_RGBA8I, 1, 4, 4},
    {GL_RGBA16I, V3D_TEXTURE_DATA_FORMAT_RGBA16I, 2, 8, 4},
    {GL_RGBA32I, V3D_TEXTURE_DATA_FORMAT_RGBA32I, 4, 16, 4},
    {GL_RGBA8UI, V3D_TEXTURE_DATA_FORMAT_RGBA8UI, 1, 4, 4},
    {GL_RGBA16UI, V3D_TEXTURE_DATA_FORMAT_RGBA16UI, 2, 8, 4},
    {GL_RGBA32UI, V3D_TEXTURE_DATA_FORMAT_RGBA32UI, 4, 16, 4},
};

static BOOL int_type(UBYTE hw);
static void *claim32(V3DContext *v, ULONG size);

static const struct tbo_fmt *tbo_fmt_of(GLenum f)
{
    ULONG k;
    for (k = 0; k < sizeof(tbo_fmts) / sizeof(tbo_fmts[0]); k++)
        if (tbo_fmts[k].f == f)
            return &tbo_fmts[k];
    return 0;
}

/* The bytes of t's buffer it reads (0: none, an empty range). */
static ULONG tbo_bytes(const struct OGLES3Texture *t)
{
    ULONG size;
    if (!t->tbo || t->tbo_offset >= ogles2_buffer_size(t->tbo))
        return 0;
    size = ogles2_buffer_size(t->tbo) - t->tbo_offset;
    return t->tbo_range && t->tbo_size < size ? t->tbo_size : size;
}

static ULONG tbo_texels(const struct OGLES3Texture *t)
{
    const struct tbo_fmt *tf = tbo_fmt_of(t->tbo_format);
    return tf ? tbo_bytes(t) / tf->bytes : 0;
}

static void tex_buffer(struct OGLES3Context *ctx, GLenum target, GLenum ifmt, GLuint buffer, GLintptr offset,
                       GLsizeiptr size, BOOL range)
{
    static BOOL warned;
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    struct OGLES3Buffer *b = 0, *old;
    if (!ogles2_es31_entry(ctx) || !(ts = ts_get(ctx)))
        return;
    if (target != GL_TEXTURE_BUFFER_OES) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!tbo_fmt_of(ifmt)) {
        if ((ifmt == GL_RGB32F || ifmt == GL_RGB32I || ifmt == GL_RGB32UI) && !warned) {
            warned = TRUE;
            ogles2_log("glTexBuffer: the RGB32 formats are not offered (GL_INVALID_ENUM; logged once)");
        }
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (buffer && !(b = ogles2_buffer_get(ctx, buffer))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    /* Mesa's texture_buffer_range: a range of the buffer, on the offset
     * alignment (GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT, state.c) */
    if (range && b && (offset < 0 || size <= 0 || (ULONG)offset + (ULONG)size > ogles2_buffer_size(b) || (offset & 63))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    t = ts->unitbuffer[ts->active];
    old = t->tbo;
    t->tbo = b;
    t->tbo_format = ifmt;
    if (b && tbo_fmt_of(ifmt)->cs != 4) /* texels beside the words (ogles2_buffers_settle) */
        ogles2_buffer_mixed_seen();
    t->tbo_range = range && b;
    t->tbo_offset = t->tbo_range ? (ULONG)offset : 0;
    t->tbo_size = t->tbo_range ? (ULONG)size : 0;
    t->pver++;
    if (old && old != b)
        ogles2_buffer_release(ctx, old);
}

void ogles2_glTexBufferEXT(struct OGLES3Context *ctx, GLenum target, GLenum internalformat, GLuint buffer)
{
    tex_buffer(ctx, target, internalformat, buffer, 0, 0, FALSE);
}

void ogles2_glTexBufferOES(struct OGLES3Context *ctx, GLenum target, GLenum internalformat, GLuint buffer)
{
    tex_buffer(ctx, target, internalformat, buffer, 0, 0, FALSE);
}

void ogles2_glTexBufferRangeEXT(struct OGLES3Context *ctx, GLenum target, GLenum internalformat, GLuint buffer,
                                GLintptr offset, GLsizeiptr size)
{
    tex_buffer(ctx, target, internalformat, buffer, offset, size, TRUE);
}

void ogles2_glTexBufferRangeOES(struct OGLES3Context *ctx, GLenum target, GLenum internalformat, GLuint buffer,
                                GLintptr offset, GLsizeiptr size)
{
    tex_buffer(ctx, target, internalformat, buffer, offset, size, TRUE);
}

/* buffer.c: a texture of the share group reads b (a deleted buffer stays). */
/* Unit `unit`'s buffer texture's buffer and its texels' component bytes
 * (ogles2_buffers_settle); NULL without one. */
struct OGLES3Buffer *ogles2_texture_unit_buffer(struct OGLES3Context *ctx, int unit, int *cs)
{
    struct OGLES3TexState *ts = ctx->tex;
    const struct OGLES3Texture *t;
    const struct tbo_fmt *tf;
    if (!ts || unit < 0 || unit >= OGLES3_MAX_TEXTURE_UNITS || !(t = ts->unitbuffer[unit]) || !t->tbo ||
        !(tf = tbo_fmt_of(t->tbo_format)))
        return 0;
    *cs = tf->cs;
    return t->tbo;
}

BOOL ogles2_texture_uses_buffer(struct OGLES3Context *ctx, const struct OGLES3Buffer *b)
{
    struct OGLES3Share *sh = ctx->share;
    struct OGLES3Context *m;
    GLuint i;
    for (i = 0; i < sh->ntex; i++)
        if (sh->tex[i] && sh->tex[i]->tbo == b)
            return TRUE;
    for (m = sh->first; m; m = m->share_next)
        if (m->tex && m->tex->defaultbuffer.tbo == b)
            return TRUE;
    return FALSE;
}

/* glGetTexLevelParameter* of GL_TEXTURE_BUFFER (Mesa's
 * get_tex_level_parameter_buffer): level 0 only. */
static BOOL buffer_level_param(struct OGLES3Context *ctx, const struct OGLES3Texture *t, GLint level, GLenum pname,
                               GLint *v)
{
    const struct tbo_fmt *tf = tbo_fmt_of(t->tbo_format);
    if (level != 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return FALSE;
    }
    switch (pname) {
    case GL_TEXTURE_BUFFER_DATA_STORE_BINDING_OES: *v = t->tbo ? (GLint)ogles2_buffer_name(t->tbo) : 0; break;
    case GL_TEXTURE_BUFFER_OFFSET_OES: *v = (GLint)t->tbo_offset; break;
    case GL_TEXTURE_BUFFER_SIZE_OES:
        *v = !t->tbo ? 0 : t->tbo_range ? (GLint)t->tbo_size : (GLint)ogles2_buffer_size(t->tbo);
        break;
    case GL_TEXTURE_WIDTH: *v = (GLint)tbo_texels(t); break;
    case GL_TEXTURE_HEIGHT:
    case GL_TEXTURE_DEPTH: *v = t->tbo ? 1 : 0; break;
    case GL_TEXTURE_INTERNAL_FORMAT: *v = (GLint)t->tbo_format; break;
    case GL_TEXTURE_SAMPLES: *v = 0; break;
    case GL_TEXTURE_FIXED_SAMPLE_LOCATIONS: *v = GL_TRUE; break;
    case GL_TEXTURE_COMPRESSED: *v = GL_FALSE; break;
    case GL_TEXTURE_RED_SIZE: case GL_TEXTURE_GREEN_SIZE: case GL_TEXTURE_BLUE_SIZE: case GL_TEXTURE_ALPHA_SIZE:
        *v = t->tbo && tf && (int)(pname - GL_TEXTURE_RED_SIZE) < tf->nc ? tf->cs * 8 : 0;
        break;
    case GL_TEXTURE_RED_TYPE: case GL_TEXTURE_GREEN_TYPE: case GL_TEXTURE_BLUE_TYPE: case GL_TEXTURE_ALPHA_TYPE:
        if (!t->tbo || !tf || (int)(pname - GL_TEXTURE_RED_TYPE) >= tf->nc)
            *v = GL_NONE;
        else if (int_type(tf->hw))
            *v = (tf->hw - V3D_TEXTURE_DATA_FORMAT_R8I) & 1 ? GL_UNSIGNED_INT : GL_INT;
        else
            *v = tf->cs == 1 ? GL_UNSIGNED_NORMALIZED : GL_FLOAT;
        break;
    case GL_TEXTURE_DEPTH_SIZE: case GL_TEXTURE_STENCIL_SIZE: case GL_TEXTURE_SHARED_SIZE:
        *v = 0;
        break;
    case GL_TEXTURE_DEPTH_TYPE:
        *v = GL_NONE;
        break;
    default:
        ogles2_error(ctx, GL_INVALID_ENUM);
        return FALSE;
    }
    return TRUE;
}

/* The records of a draw's buffer texture, in the job's state buffer
 * (made at every draw: a buffer's copy may move); FALSE without a buffer,
 * texels or memory (the fallback is sampled then). */
static BOOL buffer_state(struct OGLES3Context *ctx, struct OGLES3Texture *t, ULONG *tex_state, ULONG *sampler_state)
{
    const struct tbo_fmt *tf = tbo_fmt_of(t->tbo_format);
    v3d_texture_shader_state *tsr;
    v3d_sampler_state *ss;
    ULONG texels = tbo_texels(t), addr, *w;
    int k;
    if (!tf || !texels || !(addr = ogles2_buffer_texels(ctx, t->tbo, tf->cs)))
        return FALSE;
    if (!(tsr = claim32(ctx->v3d, sizeof(*tsr))) || !(ss = claim32(ctx->v3d, sizeof(*ss))))
        return FALSE;
    memset(tsr, 0, sizeof(*tsr));
    tsr->texture_base_pointer_rshift_6 = (addr + t->tbo_offset) >> 6;
    /* V3D 4.x: a 1D texture's height is its width's upper 14 bits (texelFetch only) */
    tsr->image_width_lo = texels & 0x3f;
    tsr->image_width_hi = (texels >> 6) & 0xff;
    tsr->image_height = (texels >> 14) & 0x3fff;
    tsr->image_depth_lo = 1;
    tsr->texture_type = tf->hw;
    tsr->swizzle_r = v3d_SWIZZLE_RED;
    tsr->swizzle_g = tf->nc >= 2 ? v3d_SWIZZLE_GREEN : v3d_SWIZZLE_ZERO;
    tsr->swizzle_b = tf->nc >= 4 ? v3d_SWIZZLE_BLUE : v3d_SWIZZLE_ZERO;
    tsr->swizzle_a = tf->nc >= 4 ? v3d_SWIZZLE_ALPHA : v3d_SWIZZLE_ONE;
    w = (ULONG *)tsr;
    for (k = 0; k < 5; k++)
        w[k] = LE32(w[k]);
    /* No sampling state (Mesa writes none for buffers): nearest, as a
     * texelFetch reads. Its LOD and wrap fields zero, so it needs no swap. */
    memset(ss, 0, sizeof(*ss));
    ss->mag_filter_nearest = ss->min_filter_nearest = ss->mip_filter_nearest = TRUE;
    t->used_serial = ctx->job_serial;
    *tex_state = (ULONG)tsr;
    *sampler_state = (ULONG)ss;
    return TRUE;
}

/* glGetTexLevelParameteriv and fv: target's (a face's for a cube map)
 * level's size, format and components (ES 3.1 8.10.3); a level not
 * defined answers the initial values (0, GL_NONE, internal format
 * GL_RGBA, fixed sample locations TRUE). FALSE: an error set. */
static BOOL level_param(struct OGLES3Context *ctx, GLenum target, GLint level, GLenum pname, GLint *v)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    const struct OGLES3Face *f;
    const struct level_fmt *lf = 0;
    GLenum bind = face_target(target) ? GL_TEXTURE_CUBE_MAP : target, ifmt;
    BOOL defined;
    int k = face_target(target) ? (int)(target - GL_TEXTURE_CUBE_MAP_POSITIVE_X) : 0;
    ULONG n;
    if (!ogles2_es31_entry(ctx) || !(ts = ts_get(ctx)))
        return FALSE;
    if (bind == GL_TEXTURE_BUFFER_OES)
        return buffer_level_param(ctx, ts->unitbuffer[ts->active], level, pname, v);
    if (bind != GL_TEXTURE_2D && bind != GL_TEXTURE_3D && bind != GL_TEXTURE_2D_ARRAY &&
        bind != GL_TEXTURE_2D_MULTISAMPLE && bind != GL_TEXTURE_CUBE_MAP_ARRAY_OES &&
        bind != GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES && !face_target(target)) {
        ogles2_error(ctx, GL_INVALID_ENUM); /* GL_TEXTURE_CUBE_MAP itself too */
        return FALSE;
    }
    if (level < 0 || level >= (bind == GL_TEXTURE_2D_MULTISAMPLE || bind == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES ? 1 : MAX_LEVELS)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return FALSE;
    }
    if (!(t = bound(ctx, ts, bind)))
        return FALSE;
    f = &t->f[k];
    defined = (f->defined & (1UL << level)) != 0;
    ifmt = !defined ? 0 : f->ifmt[level] ? f->ifmt[level] : f->format[level];
    if (defined) {
        GLenum sized = f->sized[level] ? f->sized[level] : ifmt;
        for (n = 0; n < sizeof(level_fmts) / sizeof(level_fmts[0]) && !lf; n++)
            if (level_fmts[n].f == sized)
                lf = &level_fmts[n];
        if (!lf && (sized = unsized_as_sized(f->format[level], f->type[level])) != 0)
            for (n = 0; n < sizeof(level_fmts) / sizeof(level_fmts[0]) && !lf; n++)
                if (level_fmts[n].f == sized)
                    lf = &level_fmts[n];
    }
    switch (pname) {
    case GL_TEXTURE_WIDTH:  *v = defined ? (GLint)f->w[level] >> MS_SHIFT(t) : 0; break;
    case GL_TEXTURE_HEIGHT: *v = defined ? (GLint)f->h[level] >> MS_SHIFT(t) : 0; break;
    case GL_TEXTURE_DEPTH:
        *v = !defined ? 0 : (bind == GL_TEXTURE_3D || bind == GL_TEXTURE_2D_ARRAY || bind == GL_TEXTURE_CUBE_MAP_ARRAY_OES ||
                             bind == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES)
                                ? (GLint)t->d[level] : 1;
        break;
    case GL_TEXTURE_SAMPLES: *v = defined ? t->samples : 0; break;
    case GL_TEXTURE_FIXED_SAMPLE_LOCATIONS: *v = defined && t->samples ? t->fixed_samples : GL_TRUE; break;
    case GL_TEXTURE_INTERNAL_FORMAT: *v = defined ? (GLint)ifmt : GL_RGBA; break;
    case GL_TEXTURE_RED_SIZE:     *v = lf ? lf->r : 0; break;
    case GL_TEXTURE_GREEN_SIZE:   *v = lf ? lf->g : 0; break;
    case GL_TEXTURE_BLUE_SIZE:    *v = lf ? lf->b : 0; break;
    case GL_TEXTURE_ALPHA_SIZE:   *v = lf ? lf->a : 0; break;
    case GL_TEXTURE_DEPTH_SIZE:   *v = lf ? lf->d : 0; break;
    case GL_TEXTURE_STENCIL_SIZE: *v = lf ? lf->s : 0; break;
    case GL_TEXTURE_SHARED_SIZE:  *v = lf ? lf->shared : 0; break;
    case GL_TEXTURE_RED_TYPE:     *v = lf && lf->r ? (GLint)lf->ctype : GL_NONE; break;
    case GL_TEXTURE_GREEN_TYPE:   *v = lf && lf->g ? (GLint)lf->ctype : GL_NONE; break;
    case GL_TEXTURE_BLUE_TYPE:    *v = lf && lf->b ? (GLint)lf->ctype : GL_NONE; break;
    case GL_TEXTURE_ALPHA_TYPE:   *v = lf && lf->a ? (GLint)lf->ctype : GL_NONE; break;
    case GL_TEXTURE_DEPTH_TYPE:   *v = lf && lf->d ? (GLint)lf->dtype : GL_NONE; break;
    case GL_TEXTURE_COMPRESSED:   *v = lf && lf->compressed ? GL_TRUE : GL_FALSE; break;
    case GL_TEXTURE_BUFFER_DATA_STORE_BINDING_OES: /* EXT_texture_buffer (ES 3.1 contexts): 0 of */
    case GL_TEXTURE_BUFFER_OFFSET_OES:             /* other targets (Mesa's */
    case GL_TEXTURE_BUFFER_SIZE_OES:               /* get_tex_level_parameter_image) */
        if (!ogles2_es31(ctx)) {
            ogles2_error(ctx, GL_INVALID_ENUM);
            return FALSE;
        }
        *v = 0;
        break;
    default:
        ogles2_error(ctx, GL_INVALID_ENUM);
        return FALSE;
    }
    return TRUE;
}

void ogles2_glGetTexLevelParameteriv(struct OGLES3Context *ctx, GLenum target, GLint level, GLenum pname,
                                     GLint *params)
{
    GLint v;
    if (params && level_param(ctx, target, level, pname, &v))
        *params = v;
}

void ogles2_glGetTexLevelParameterfv(struct OGLES3Context *ctx, GLenum target, GLint level, GLenum pname,
                                     GLfloat *params)
{
    GLint v;
    if (params && level_param(ctx, target, level, pname, &v))
        *params = (GLfloat)v;
}

void ogles2_glPixelStorei(struct OGLES3Context *ctx, GLenum pname, GLint param)
{
    GLint *v;
    if (!ogles2_context_valid(ctx))
        return;
    switch (pname) {
    case GL_UNPACK_ALIGNMENT:
    case GL_PACK_ALIGNMENT:
        if (param != 1 && param != 2 && param != 4 && param != 8) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return;
        }
        (pname == GL_UNPACK_ALIGNMENT ? &ctx->unpack : &ctx->pack)->alignment = param;
        return;
    /* ES 3.0's (3.7.1, 4.3.1) */
    case GL_UNPACK_ROW_LENGTH:   v = &ctx->unpack.row_length; break;
    case GL_UNPACK_IMAGE_HEIGHT: v = &ctx->unpack.image_height; break;
    case GL_UNPACK_SKIP_PIXELS:  v = &ctx->unpack.skip_pixels; break;
    case GL_UNPACK_SKIP_ROWS:    v = &ctx->unpack.skip_rows; break;
    case GL_UNPACK_SKIP_IMAGES:  v = &ctx->unpack.skip_images; break;
    case GL_PACK_ROW_LENGTH:     v = &ctx->pack.row_length; break;
    case GL_PACK_SKIP_PIXELS:    v = &ctx->pack.skip_pixels; break;
    case GL_PACK_SKIP_ROWS:      v = &ctx->pack.skip_rows; break;
    default:                     v = 0; break;
    }
    /* GLES2 contexts: EXT_unpack_subimage's three */
    if (!v || (!ogles2_es3(ctx) && pname != GL_UNPACK_ROW_LENGTH && pname != GL_UNPACK_SKIP_PIXELS &&
               pname != GL_UNPACK_SKIP_ROWS)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (param < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    *v = param;
}

/* glGet* for the texture state (state.c asks). */
BOOL ogles2_texture_query(struct OGLES3Context *ctx, GLenum pname, GLint *v)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    switch (pname) {
    case GL_ACTIVE_TEXTURE:       *v = (GLint)(GL_TEXTURE0 + (ts ? ts->active : 0)); return TRUE;
    case GL_TEXTURE_BINDING_2D:   *v = ts ? (GLint)ts->unit2d[ts->active]->name : 0; return TRUE;
    case GL_TEXTURE_BINDING_CUBE_MAP: *v = ts ? (GLint)ts->unitcube[ts->active]->name : 0; return TRUE;
    case GL_TEXTURE_BINDING_RECTANGLE: *v = ts ? (GLint)ts->unitrect[ts->active]->name : 0; return TRUE;
    case GL_TEXTURE_BINDING_2D_MULTISAMPLE:
        if (!ogles2_es31(ctx))
            return FALSE;
        *v = ts ? (GLint)ts->unit2dms[ts->active]->name : 0;
        return TRUE;
    case GL_TEXTURE_BINDING_2D_MULTISAMPLE_ARRAY_OES:
        if (!ogles2_es31(ctx))
            return FALSE;
        *v = ts ? (GLint)ts->unit2dmsarray[ts->active]->name : 0;
        return TRUE;
    case GL_TEXTURE_BINDING_BUFFER_OES:
        if (!ogles2_es31(ctx))
            return FALSE;
        *v = ts ? (GLint)ts->unitbuffer[ts->active]->name : 0;
        return TRUE;
    case GL_TEXTURE_BINDING_CUBE_MAP_ARRAY_OES:
        if (!ogles2_es31(ctx))
            return FALSE;
        *v = ts ? (GLint)ts->unitcubearray[ts->active]->name : 0;
        return TRUE;
    case GL_TEXTURE_BINDING_3D: /* OES_texture_3D's in GLES2 contexts */
    case GL_TEXTURE_BINDING_2D_ARRAY:
        if (!ogles2_es3(ctx) && pname != GL_TEXTURE_BINDING_3D)
            return FALSE;
        *v = !ts ? 0 : (GLint)(pname == GL_TEXTURE_BINDING_3D ? ts->unit3d : ts->unitarray)[ts->active]->name;
        return TRUE;
    case GL_SAMPLER_BINDING:
        if (!ogles2_es3(ctx))
            return FALSE;
        *v = ts && ts->unitsmp[ts->active] ? (GLint)ts->unitsmp[ts->active]->name : 0;
        return TRUE;
    case GL_MAX_RECTANGLE_TEXTURE_SIZE: *v = MAX_SIZE; return TRUE;
    case GL_MAX_3D_TEXTURE_SIZE: *v = MAX_SIZE; return TRUE; /* also OES_texture_3D's in GLES2 contexts */
    case GL_UNPACK_ALIGNMENT:     *v = ctx->unpack.alignment; return TRUE;
    case GL_PACK_ALIGNMENT:       *v = ctx->pack.alignment; return TRUE;
    case GL_UNPACK_ROW_LENGTH:
    case GL_UNPACK_IMAGE_HEIGHT:
    case GL_UNPACK_SKIP_PIXELS:
    case GL_UNPACK_SKIP_ROWS:
    case GL_UNPACK_SKIP_IMAGES:
    case GL_PACK_ROW_LENGTH:
    case GL_PACK_SKIP_PIXELS:
    case GL_PACK_SKIP_ROWS:
        if (!ogles2_es3(ctx) && pname != GL_UNPACK_ROW_LENGTH && pname != GL_UNPACK_SKIP_PIXELS &&
            pname != GL_UNPACK_SKIP_ROWS) /* EXT_unpack_subimage's in GLES2 contexts */
            return FALSE;
        *v = pname == GL_UNPACK_ROW_LENGTH     ? ctx->unpack.row_length
           : pname == GL_UNPACK_IMAGE_HEIGHT   ? ctx->unpack.image_height
           : pname == GL_UNPACK_SKIP_PIXELS    ? ctx->unpack.skip_pixels
           : pname == GL_UNPACK_SKIP_ROWS      ? ctx->unpack.skip_rows
           : pname == GL_UNPACK_SKIP_IMAGES    ? ctx->unpack.skip_images
           : pname == GL_PACK_ROW_LENGTH       ? ctx->pack.row_length
           : pname == GL_PACK_SKIP_PIXELS      ? ctx->pack.skip_pixels : ctx->pack.skip_rows;
        return TRUE;
    case GL_MAX_TEXTURE_SIZE:
    case GL_MAX_CUBE_MAP_TEXTURE_SIZE: *v = MAX_SIZE; return TRUE;
    case GL_MAX_TEXTURE_IMAGE_UNITS: *v = OGLES3_MAX_STAGE_SAMPLERS; return TRUE;
    case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: *v = OGLES3_MAX_TEXTURE_UNITS; return TRUE;
    /* Vertex texture fetch: the draws bind the units of both stages' samplers
     * (draw.c texture_states); dEQP-GLES2's texture.vertex tests sample in
     * the vertex shader (M7). Units are shared between the stages. */
    case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS: *v = OGLES3_MAX_STAGE_SAMPLERS; return TRUE;
    case GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT: *v = (GLint)MAX_ANISOTROPY; return TRUE;
    case GL_MAX_TEXTURE_LOD_BIAS: *v = (GLint)MAX_LOD_BIAS; return TRUE;
    default:                      return FALSE;
    }
}

/* ---- images ---- */

/* What a level's RAM copy holds, by its format and type:
 *  - RGBA8: RGBA bytes, GL's conversions (the 16-bit packings expanded);
 *  - FLOAT: RGBA floats, the 68k's own (OES_texture_float, _half_float);
 *  - DEPTH16, DEPTH24: the stored depth word as a ULONG (OES_depth_texture:
 *    16 bits; or 24 bits << 8 with the stencil in the low byte, which is
 *    also OES_packed_depth_stencil's UNSIGNED_INT_24_8 layout);
 *  - BLOCKS: S3TC's 4x4 blocks as given, rows of ceil(w/4) blocks (M7,
 *    docs/M7_EXTENSIONS_PLAN.md step 3), stored as they are: the TMU
 *    decodes them.
 * The levels of a texture must be of level 0's class to be sampled. */
#define CLASS_RGBA8   0
#define CLASS_FLOAT   1
#define CLASS_DEPTH16 2
#define CLASS_DEPTH24 3
#define CLASS_BLOCKS  4

/* EXT_texture_compression_dxt1, EXT_texture_compression_s3tc and ANGLE's
 * dxt3/dxt5 (the same enums): a block's bytes, 0 for another format. */
/* The bytes of a 4x4 block of a format the TMU samples compressed: S3TC,
 * ETC1 and ES 3.0's ETC2/EAC (docs/GLES3_PLAN.md §5 item 9); 0 for another. */
#ifndef GL_ETC1_RGB8_OES
#define GL_ETC1_RGB8_OES 0x8D64
#endif
/* KHR_texture_compression_astc_ldr (ES 3.2 plan item 4): the 2D formats,
 * linear and sRGB, in V3D's order (V3D_TEXTURE_DATA_FORMAT_ASTC4X4 on);
 * 16-byte blocks the TMU decodes, kept and stored as they are. */
static BOOL astc_format(GLenum format)
{
    return (format >= GL_COMPRESSED_RGBA_ASTC_4x4_KHR && format <= GL_COMPRESSED_RGBA_ASTC_12x12_KHR) ||
           (format >= GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR && format <= GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x12_KHR);
}

static int astc_index(GLenum format)
{
    return (int)(format >= GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR ? format - GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR
                                                                  : format - GL_COMPRESSED_RGBA_ASTC_4x4_KHR);
}

/* A compressed format's block in texels: 4x4, ASTC's its own. */
static ULONG blk_w(GLenum format)
{
    static const UBYTE w[14] = {4, 5, 5, 6, 6, 8, 8, 8, 10, 10, 10, 10, 12, 12};
    return astc_format(format) ? w[astc_index(format)] : 4;
}

static ULONG blk_h(GLenum format)
{
    static const UBYTE h[14] = {4, 4, 5, 5, 6, 5, 6, 8, 5, 6, 8, 10, 10, 12};
    return astc_format(format) ? h[astc_index(format)] : 4;
}

/* Texels in blocks of b, rounded up. */
static ULONG bdiv(ULONG texels, ULONG b)
{
    return (texels + b - 1) / b;
}

static ULONG dxt_block_bytes(GLenum format)
{
    if (astc_format(format))
        return 16;
    switch (format) {
    case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
    case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
    case GL_ETC1_RGB8_OES:
    case GL_COMPRESSED_RGB8_ETC2:
    case GL_COMPRESSED_SRGB8_ETC2:
    case GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2:
    case GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2:
    case GL_COMPRESSED_R11_EAC:
    case GL_COMPRESSED_SIGNED_R11_EAC:
        return 8;
    case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
    case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
    case GL_COMPRESSED_RGBA8_ETC2_EAC:
    case GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC:
    case GL_COMPRESSED_RG11_EAC:
    case GL_COMPRESSED_SIGNED_RG11_EAC:
        return 16;
    default:
        return 0;
    }
}

/* ES 3.0's ETC2/EAC formats (GLES2 contexts: GL_INVALID_ENUM). */
static BOOL etc2_format(GLenum format)
{
    return format >= GL_COMPRESSED_R11_EAC && format <= GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC;
}

static BOOL srgb_etc2(GLenum format)
{
    return format == GL_COMPRESSED_SRGB8_ETC2 || format == GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2 ||
           format == GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC ||
           (format >= GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR && format <= GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x12_KHR);
}


static int class_of(GLenum format, GLenum type)
{
    if (dxt_block_bytes(format))
        return CLASS_BLOCKS;
    if (int_components(format))
        return CLASS_FLOAT; /* four 32-bit integers a texel (convert_int) */
    if (format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES)
        return type == GL_UNSIGNED_SHORT ? CLASS_DEPTH16 : CLASS_DEPTH24; /* 32F depth: its float's bits */
    /* ES 3.0's signed bytes and packed words: floats, encoded when stored */
    if (type == GL_FLOAT || type == GL_HALF_FLOAT_OES || type == GL_BYTE || type == GL_UNSIGNED_INT_2_10_10_10_REV ||
        type == GL_UNSIGNED_INT_10F_11F_11F_REV || type == GL_UNSIGNED_INT_5_9_9_9_REV)
        return CLASS_FLOAT;
    if (format == GL_DEPTH_COMPONENT && type == GL_UNSIGNED_SHORT)
        return CLASS_DEPTH16;
    if (format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES)
        return CLASS_DEPTH24;
    return CLASS_RGBA8;
}

/* Bytes per texel of a RAM copy of that class (BLOCKS is never asked: its
 * copies are only stored and replaced, never converted, filtered or read). */
static ULONG copy_bytes(int cls)
{
    return cls == CLASS_FLOAT ? 16 : 4;
}

static int level_class(const struct OGLES3Face *f, int l)
{
    return class_of(f->format[l], f->type[l]);
}

/* Set once an image whose texture the TMU returns 32 bits for (32-bit
 * floats, depth) was given: from then on draws look at their samplers'
 * textures to pick the program's 32-bit variants (draw.c). */
ULONG ogles2_wide_seen;

static ULONG wide_class(GLenum format, GLenum type)
{
    if (int_components(format)) /* 32-bit integers return 32 bits, the others 16 (Mesa's table) */
        return type == GL_INT || type == GL_UNSIGNED_INT;
    return type == GL_FLOAT || format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES;
}

/* The texels of a level so kept return 32 bits (wide_class), but for the
 * packed floats kept as floats (16-bit returns, Mesa's table). */
static BOOL wide_kept(GLenum format, GLenum type, GLenum sized)
{
    return wide_class(format, type) && sized != GL_R11F_G11F_B10F && sized != GL_RGB9_E5;
}

static BOOL level_wide(const struct OGLES3Face *f, int l)
{
    return wide_kept(f->format[l], f->type[l], f->sized[l]);
}

/* Bytes per pixel of a valid format/type pair; 0 and the error to set if not. */
#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1 /* EXT_texture_format_BGRA8888 */
#endif
#ifndef GL_BGRA8_EXT
#define GL_BGRA8_EXT 0x93A1
#endif

static int components(GLenum format)
{
    switch (format) {
    case GL_RGBA:            return 4;
    case GL_RGB:             return 3;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_LUMINANCE:
    case GL_ALPHA:           return 1;
    case GL_RG:              return 2; /* ES 3.0's (stage B item 8), in ES3 contexts only (rg_refused) */
    case GL_RED:             return 1;
    default:                 return 0;
    }
}

/* ES 3.0's formats and types in a GLES2 context: signed bytes, the packed
 * 32-bit types, float depth; GL_RED and GL_RG but EXT_texture_rg's (bytes,
 * half floats, floats), and GL_UNSIGNED_INT_2_10_10_10_REV but
 * EXT_texture_type_2_10_10_10_REV's (RGBA and RGB). */
static BOOL rg_refused(struct OGLES3Context *ctx, GLenum format, GLenum type)
{
    BOOL rg_ext = (format == GL_RED || format == GL_RG) &&
                  (type == GL_UNSIGNED_BYTE || type == GL_HALF_FLOAT_OES || type == GL_FLOAT);
    BOOL rev_ext = type == GL_UNSIGNED_INT_2_10_10_10_REV && (format == GL_RGBA || format == GL_RGB);
    if (!ogles2_es3(ctx) && !rg_ext && !rev_ext &&
        (format == GL_RED || format == GL_RG || int_components(format) || type == GL_BYTE ||
         type == GL_UNSIGNED_INT_2_10_10_10_REV ||
         type == GL_UNSIGNED_INT_10F_11F_11F_REV || type == GL_UNSIGNED_INT_5_9_9_9_REV ||
         type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV || (format == GL_DEPTH_COMPONENT && type == GL_FLOAT))) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return TRUE;
    }
    return FALSE;
}

/* ES 3.0's integer formats (*_INTEGER): their components; 0 for another. */
static int int_components(GLenum format)
{
    switch (format) {
    case GL_RED_INTEGER:  return 1;
    case GL_RG_INTEGER:   return 2;
    case GL_RGB_INTEGER:  return 3;
    case GL_RGBA_INTEGER: return 4;
    default:              return 0;
    }
}

/* An integer sized format's format and type (ES 3.0 table 3.2). */
static BOOL int_sized(GLenum ifmt, GLenum *format, GLenum *type)
{
    static const GLenum tab[][3] = {
        { GL_R8I, GL_RED_INTEGER, GL_BYTE }, { GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE },
        { GL_R16I, GL_RED_INTEGER, GL_SHORT }, { GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT },
        { GL_R32I, GL_RED_INTEGER, GL_INT }, { GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT },
        { GL_RG8I, GL_RG_INTEGER, GL_BYTE }, { GL_RG8UI, GL_RG_INTEGER, GL_UNSIGNED_BYTE },
        { GL_RG16I, GL_RG_INTEGER, GL_SHORT }, { GL_RG16UI, GL_RG_INTEGER, GL_UNSIGNED_SHORT },
        { GL_RG32I, GL_RG_INTEGER, GL_INT }, { GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT },
        { GL_RGB8I, GL_RGB_INTEGER, GL_BYTE }, { GL_RGB8UI, GL_RGB_INTEGER, GL_UNSIGNED_BYTE },
        { GL_RGB16I, GL_RGB_INTEGER, GL_SHORT }, { GL_RGB16UI, GL_RGB_INTEGER, GL_UNSIGNED_SHORT },
        { GL_RGB32I, GL_RGB_INTEGER, GL_INT }, { GL_RGB32UI, GL_RGB_INTEGER, GL_UNSIGNED_INT },
        { GL_RGBA8I, GL_RGBA_INTEGER, GL_BYTE }, { GL_RGBA8UI, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE },
        { GL_RGBA16I, GL_RGBA_INTEGER, GL_SHORT }, { GL_RGBA16UI, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT },
        { GL_RGBA32I, GL_RGBA_INTEGER, GL_INT }, { GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT },
        { GL_RGB10_A2UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT_2_10_10_10_REV },
    };
    ULONG k;
    for (k = 0; k < sizeof(tab) / sizeof(tab[0]); k++)
        if (tab[k][0] == ifmt) {
            *format = tab[k][1];
            *type = tab[k][2];
            return TRUE;
        }
    return FALSE;
}

/* The sized formats whose storage format and type do not say: sRGB, and
 * the packed floats given as floats. */
static GLenum keep_sized(GLenum ifmt)
{
    return ifmt == GL_SRGB8 || ifmt == GL_SRGB8_ALPHA8 || ifmt == GL_R11F_G11F_B10F || ifmt == GL_RGB9_E5 ? ifmt
                                                                                                          : 0;
}

static int pixel_size(GLenum format, GLenum type, GLenum *err)
{
    *err = GL_NO_ERROR;
    if (format == GL_STENCIL_INDEX) { /* OES_texture_stencil8: bytes */
        if (type == GL_UNSIGNED_BYTE)
            return 1;
        *err = GL_INVALID_OPERATION;
        return 0;
    }
    if (int_components(format)) { /* ES 3.0's integer formats */
        int n = int_components(format);
        switch (type) {
        case GL_BYTE: case GL_UNSIGNED_BYTE:   return n;
        case GL_SHORT: case GL_UNSIGNED_SHORT: return n * 2;
        case GL_INT: case GL_UNSIGNED_INT:     return n * 4;
        case GL_UNSIGNED_INT_2_10_10_10_REV:
            if (format == GL_RGBA_INTEGER)
                return 4;
            *err = GL_INVALID_OPERATION;
            return 0;
        case GL_FLOAT: case GL_HALF_FLOAT_OES: case GL_UNSIGNED_SHORT_5_6_5: case GL_UNSIGNED_SHORT_4_4_4_4:
        case GL_UNSIGNED_SHORT_5_5_5_1:
            *err = GL_INVALID_OPERATION;
            return 0;
        default:
            *err = GL_INVALID_ENUM;
            return 0;
        }
    }
    /* OES_depth_texture and OES_packed_depth_stencil's texture formats take
     * their types only, and their types no other format. */
    if (format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES ||
        type == GL_UNSIGNED_SHORT || type == GL_UNSIGNED_INT || type == GL_UNSIGNED_INT_24_8_OES) {
        if (format == GL_DEPTH_COMPONENT && type == GL_UNSIGNED_SHORT) return 2;
        if (format == GL_DEPTH_COMPONENT && type == GL_UNSIGNED_INT) return 4;
        if (format == GL_DEPTH_COMPONENT && type == GL_FLOAT) return 4; /* ES 3.0's */
        if (format == GL_DEPTH_STENCIL_OES && type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV) return 8;
        if (format == GL_DEPTH_STENCIL_OES && type == GL_UNSIGNED_INT_24_8_OES) return 4;
        *err = (format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES || components(format) ||
                format == GL_BGRA_EXT) &&
               (type == GL_UNSIGNED_SHORT || type == GL_UNSIGNED_INT || type == GL_UNSIGNED_INT_24_8_OES ||
                type == GL_UNSIGNED_BYTE || type == GL_FLOAT || type == GL_HALF_FLOAT_OES ||
                type == GL_UNSIGNED_SHORT_5_6_5 || type == GL_UNSIGNED_SHORT_4_4_4_4 ||
                type == GL_UNSIGNED_SHORT_5_5_5_1)
                   ? GL_INVALID_OPERATION : GL_INVALID_ENUM;
        return 0;
    }
    switch (type) {
    case GL_FLOAT:          /* OES_texture_float */
    case GL_HALF_FLOAT_OES: /* OES_texture_half_float */
        if (components(format))
            return components(format) * (type == GL_FLOAT ? 4 : 2);
        *err = format == GL_BGRA_EXT ? GL_INVALID_OPERATION : GL_INVALID_ENUM;
        return 0;
    /* ES 3.0's: signed bytes of the RGBA formats, the packed words */
    case GL_BYTE:
        if (format == GL_RED || format == GL_RG || format == GL_RGB || format == GL_RGBA)
            return components(format);
        *err = components(format) ? GL_INVALID_OPERATION : GL_INVALID_ENUM;
        return 0;
    case GL_UNSIGNED_INT_2_10_10_10_REV: /* RGB: EXT_texture_type_2_10_10_10_REV's (offered to ES 3 contexts too, as Mesa) */
        if (format == GL_RGBA || format == GL_RGB)
            return 4;
        *err = components(format) ? GL_INVALID_OPERATION : GL_INVALID_ENUM;
        return 0;
    case GL_UNSIGNED_INT_10F_11F_11F_REV:
    case GL_UNSIGNED_INT_5_9_9_9_REV:
        if (format == GL_RGB)
            return 4;
        *err = components(format) ? GL_INVALID_OPERATION : GL_INVALID_ENUM;
        return 0;
    }
    switch (type) {
    case GL_UNSIGNED_BYTE:
        switch (format) {
        case GL_RGBA:
        case GL_BGRA_EXT:        return 4;
        case GL_RGB:             return 3;
        case GL_LUMINANCE_ALPHA: return 2;
        case GL_LUMINANCE:
        case GL_ALPHA:
        case GL_RED:             return 1;
        case GL_RG:              return 2;
        default:                 *err = GL_INVALID_ENUM; return 0;
        }
    case GL_UNSIGNED_SHORT_5_6_5:
        if (format == GL_RGB) return 2;
        *err = format == GL_RGBA || format == GL_LUMINANCE || format == GL_ALPHA ||
               format == GL_LUMINANCE_ALPHA ? GL_INVALID_OPERATION : GL_INVALID_ENUM;
        return 0;
    case GL_UNSIGNED_SHORT_4_4_4_4:
    case GL_UNSIGNED_SHORT_5_5_5_1:
        if (format == GL_RGBA) return 2;
        *err = format == GL_RGB || format == GL_LUMINANCE || format == GL_ALPHA ||
               format == GL_LUMINANCE_ALPHA ? GL_INVALID_OPERATION : GL_INVALID_ENUM;
        return 0;
    default:
        *err = GL_INVALID_ENUM;
        return 0;
    }
}

static UBYTE x5(UWORD v) { return (UBYTE)((v << 3) | (v >> 2)); }
static UBYTE x6(UWORD v) { return (UBYTE)((v << 2) | (v >> 4)); }
static UBYTE x4(UWORD v) { return (UBYTE)((v << 4) | v); }

/* A float's bits and back. */
static ULONG f2u(GLfloat f)
{
    union { GLfloat f; ULONG u; } x;
    x.f = f;
    return x.u;
}

static GLfloat u2f(ULONG u)
{
    union { GLfloat f; ULONG u; } x;
    x.u = u;
    return x.f;
}

/* A float to IEEE half precision (OES_texture_half_float) by its bits
 * (nearest, ties away from zero). */
UWORD ogles2_float_to_half(GLfloat f)
{
    ULONG u = f2u(f), s = (u >> 16) & 0x8000, m = u & 0x7fffff;
    LONG e = (LONG)((u >> 23) & 255) - 127 + 15;
    if (((u >> 23) & 255) == 255)
        return (UWORD)(s | 0x7c00 | (m ? 0x200 : 0));
    if (e >= 31)
        return (UWORD)(s | 0x7c00); /* too large: infinity */
    if (e <= 0) {                   /* a subnormal half, or zero */
        ULONG shift, h;
        if (e < -10)
            return (UWORD)s;
        m |= 0x800000;
        shift = (ULONG)(14 - e);
        h = (m >> shift) + ((m >> (shift - 1)) & 1);
        return (UWORD)(s | h);
    }
    return (UWORD)((s | ((ULONG)e << 10) | (m >> 13)) + ((m >> 12) & 1)); /* a carry rounds the exponent up */
}

/* Floats, half floats, signed bytes or ES 3.0's packed words of the
 * application's format into RGBA floats (the conventions of the RGBA8 copy:
 * LUMINANCE (L,L,L,1), ALPHA (0,0,0,A)). */
static void convert_float(UBYTE *dst, ULONG dst_stride, const UBYTE *src, GLenum format, GLenum type,
                          int w, int h, ULONG src_stride)
{
    for (; h > 0; h--, src += src_stride, dst += dst_stride)
        ogles2_texels_float((ULONG *)dst, src, format, type, (ULONG)w);
}

/* Depth values into the stored depth word (CLASS_DEPTH16/24): 24 bits of a
 * long kept; UNSIGNED_INT_24_8's low byte is the stencil; ES 3.0's floats
 * kept as their bits, clamped to [0, 1] as every depth component is when
 * given (ES 3.0 3.7.2; NaN to 0), the stencil word after
 * FLOAT_32_UNSIGNED_INT_24_8_REV's depth dropped. */
static void convert_depth(UBYTE *dst, ULONG dst_stride, const UBYTE *src, GLenum type, int w, int h,
                          ULONG src_stride)
{
    int x, y;
    for (y = 0; y < h; y++, src += src_stride, dst += dst_stride) {
        const ULONG *s = (const ULONG *)src;
        ULONG *d = (ULONG *)dst, v;
        switch (type) {
        case GL_UNSIGNED_SHORT:
            for (x = 0; x < w; x++)
                d[x] = ((const UWORD *)s)[x];
            break;
        case GL_UNSIGNED_INT:
            for (x = 0; x < w; x++)
                d[x] = s[x] & 0xffffff00UL;
            break;
        case GL_FLOAT:
        case GL_FLOAT_32_UNSIGNED_INT_24_8_REV: { /* by the bits: up to 1.0's as they are */
            int step = type == GL_FLOAT ? 1 : 2;
            for (x = 0; x < w; x++, s += step) {
                v = *s;
                if (v > 0x3f800000UL)
                    v = v > 0x7f800000UL ? 0 : 0x3f800000UL; /* negative or NaN; above 1 */
                d[x] = v;
            }
            break;
        }
        default:
            memcpy(d, s, (ULONG)w * 4);
            break;
        }
    }
}

/* DEPTH32F_STENCIL8 given as FLOAT_32_UNSIGNED_INT_24_8_REV: the stencil
 * indices (each texel's second word's low byte, which convert_depth drops)
 * of a w x h box at (x, y) of face f's level l, `row` bytes a source row,
 * into the face's stencil copy; the level's S8 image is filled from the
 * copies at its next use (ogles2_texture_s8_surface). FALSE: no memory. */
static BOOL keep_stencil(struct OGLES3Texture *t, struct OGLES3Face *f, int l, const UBYTE *src, ULONG row,
                         int x, int y, int w, int h)
{
    int i, j;
    if (!w || !h)
        return TRUE;
    if (!f->stencil[l] && !(f->stencil[l] = ogles2_alloc_clear((ULONG)f->w[l] * f->h[l])))
        return FALSE;
    for (j = 0; j < h; j++, src += row) {
        UBYTE *d = f->stencil[l] + (ULONG)(y + j) * f->w[l] + x;
        if (f->format[l] == GL_STENCIL_INDEX) { /* OES_texture_stencil8: the bytes */
            CopyMem((APTR)src, d, (ULONG)w);
            continue;
        }
        for (i = 0; i < w; i++) {
            ULONG v;
            memcpy(&v, src + (ULONG)i * 8 + 4, 4);
            d[i] = (UBYTE)v;
        }
    }
    if (t->s8)
        t->s8->stale |= 1UL << l;
    return TRUE;
}

/* The 16-bit packed types into an RGBA8 texel (R in the top byte: the copy's
 * byte order on the 68k) as two table lookups, one per byte, ORed: each
 * channel's expansion (x5, x6, x4) splits into bits from the high byte and
 * bits from the low byte that never overlap. [0] by the high byte, [1] by
 * the low. Made once, 6 KB. */
static ULONG t565[2][256], t4444[2][256], t5551[2][256];
static BOOL packed_tables;

static void make_packed_tables(void)
{
    int b;
    for (b = 0; b < 256; b++) {
        ULONG h = (ULONG)b, l = (ULONG)b;
        /* 5-6-5: R = h>>3; G = (h&7)<<3 | l>>5; B = l&31 */
        t565[0][b] = ((ULONG)x5((UWORD)(h >> 3)) << 24) | ((((h & 7) << 5) | ((h & 7) >> 1)) << 16) | 0xFF;
        t565[1][b] = (((l >> 5) << 2) << 16) | ((ULONG)x5((UWORD)(l & 31)) << 8);
        /* 4-4-4-4: R = h>>4; G = h&15; B = l>>4; A = l&15 */
        t4444[0][b] = ((ULONG)x4((UWORD)(h >> 4)) << 24) | ((ULONG)x4((UWORD)(h & 15)) << 16);
        t4444[1][b] = ((ULONG)x4((UWORD)(l >> 4)) << 8) | x4((UWORD)(l & 15));
        /* 5-5-5-1: R = h>>3; G = (h&7)<<2 | l>>6; B = (l>>1)&31; A = l&1 */
        t5551[0][b] = ((ULONG)x5((UWORD)(h >> 3)) << 24) | ((((h & 7) << 5) | (h & 7)) << 16);
        t5551[1][b] = (((l >> 6) << 3) << 16) | ((ULONG)x5((UWORD)((l >> 1) & 31)) << 8) | ((l & 1) ? 0xFF : 0);
    }
    packed_tables = TRUE;
}

/* One row of RGBA8-class texels from the application's (format, type), the
 * common cases each in a loop of its own (a switch per texel cost 50 ms a
 * megapixel on the A1200). FALSE for one convert's general loop does. */
static BOOL convert_row(ULONG *d, const UBYTE *s, GLenum format, GLenum type, int w)
{
    const ULONG (*tab)[256];
    int x;
    switch (type) {
    case GL_UNSIGNED_SHORT_5_6_5:   tab = (const ULONG (*)[256])t565; break;
    case GL_UNSIGNED_SHORT_4_4_4_4: tab = (const ULONG (*)[256])t4444; break;
    case GL_UNSIGNED_SHORT_5_5_5_1: tab = (const ULONG (*)[256])t5551; break;
    case GL_UNSIGNED_BYTE:          tab = 0; break;
    default:                        return FALSE;
    }
    if (tab) {
        if (!packed_tables)
            make_packed_tables();
        for (x = 0; x < w; x++, s += 2) /* big-endian: the 68k's own order */
            d[x] = tab[0][s[0]] | tab[1][s[1]];
        return TRUE;
    }
    switch (format) {
    case GL_RGBA:
        memcpy(d, s, (ULONG)w * 4);
        return TRUE;
    case GL_BGRA_EXT:
        for (x = 0; x < w; x++, s += 4) {
            ULONG v = *(const ULONG *)s;
            d[x] = (v & 0x00ff00ffUL) | (v >> 16 & 0xff00) | (v & 0xff00) << 16;
        }
        return TRUE;
    case GL_RGB:
        for (x = 0; x < w - 1; x++, s += 3) /* the next one's red with it */
            d[x] = *(const ULONG *)s | 0xFF;
        if (x < w)
            d[x] = ((ULONG)s[0] << 24) | ((ULONG)s[1] << 16) | ((ULONG)s[2] << 8) | 0xFF;
        return TRUE;
    case GL_LUMINANCE_ALPHA:
        for (x = 0; x < w; x++, s += 2)
        {
            ULONG v = *(const UWORD *)s;
            d[x] = (v & 0xff00) << 16 | (v & 0xff00) << 8 | v;
        }
        return TRUE;
    case GL_LUMINANCE:
        for (x = 0; x < w; x++)
            d[x] = ((ULONG)s[x] * 0x01010100UL) | 0xFF;
        return TRUE;
    case GL_ALPHA:
        for (x = 0; x < w; x++)
            d[x] = s[x];
        return TRUE;
    case GL_RED:
        for (x = 0; x < w; x++)
            d[x] = ((ULONG)s[x] << 24) | 0xFF;
        return TRUE;
    case GL_RG:
        for (x = 0; x < w; x++, s += 2)
            d[x] = (ULONG)*(const UWORD *)s << 16 | 0xFF;
        return TRUE;
    }
    return FALSE;
}

/* ES 3.0's integer formats into four 32-bit words a texel, signed types
 * sign-extended; missing components 0, alpha 1. */
static void convert_int(UBYTE *dst, ULONG dst_stride, const UBYTE *src, GLenum format, GLenum type, int w, int h,
                        ULONG src_stride)
{
    int nc = int_components(format);
    for (; h > 0; h--, src += src_stride, dst += dst_stride)
        ogles2_texels_int((ULONG *)dst, src, nc, type, (ULONG)w);
}

/* w x h pixels of the application's (format, type) at src, src_stride
 * bytes a row (unpack_image), into the RAM copy at dst (dst_stride bytes
 * per row) in the class of (format, type). */
static void convert(UBYTE *dst, ULONG dst_stride, const UBYTE *src, GLenum format, GLenum type,
                    int w, int h, ULONG src_stride)
{
    int x, y;
    if (format == GL_STENCIL_INDEX) /* OES_texture_stencil8: its bytes as red (the S8 image is what is read) */
        format = GL_RED;
    if (int_components(format)) {
        convert_int(dst, dst_stride, src, format, type, w, h, src_stride);
        return;
    }
    switch (class_of(format, type)) {
    case CLASS_FLOAT:
        convert_float(dst, dst_stride, src, format, type, w, h, src_stride);
        return;
    case CLASS_DEPTH16:
    case CLASS_DEPTH24:
        convert_depth(dst, dst_stride, src, type, w, h, src_stride);
        return;
    }
    if (!((ULONG)dst & 3) && !(dst_stride & 3) && convert_row((ULONG *)dst, src, format, type, 0)) {
        for (y = 0; y < h; y++, src += src_stride, dst += dst_stride)
            convert_row((ULONG *)dst, src, format, type, w);
        return;
    }
    for (y = 0; y < h; y++, src += src_stride, dst += dst_stride) {
        const UBYTE *s = src;
        UBYTE *d = dst;
        for (x = 0; x < w; x++, d += 4) {
            UWORD v;
            switch (type) {
            case GL_UNSIGNED_SHORT_5_6_5:
                v = (UWORD)((s[0] << 8) | s[1]); /* big-endian: the 68k's own order */
                s += 2;
                d[0] = x5((UWORD)(v >> 11)); d[1] = x6((UWORD)((v >> 5) & 63)); d[2] = x5((UWORD)(v & 31)); d[3] = 255;
                continue;
            case GL_UNSIGNED_SHORT_4_4_4_4:
                v = (UWORD)((s[0] << 8) | s[1]);
                s += 2;
                d[0] = x4((UWORD)(v >> 12)); d[1] = x4((UWORD)((v >> 8) & 15));
                d[2] = x4((UWORD)((v >> 4) & 15)); d[3] = x4((UWORD)(v & 15));
                continue;
            case GL_UNSIGNED_SHORT_5_5_5_1:
                v = (UWORD)((s[0] << 8) | s[1]);
                s += 2;
                d[0] = x5((UWORD)(v >> 11)); d[1] = x5((UWORD)((v >> 6) & 31));
                d[2] = x5((UWORD)((v >> 1) & 31)); d[3] = (v & 1) ? 255 : 0;
                continue;
            }
            switch (format) {
            case GL_RGBA:            d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; s += 4; break;
            case GL_BGRA_EXT:        d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; s += 4; break;
            case GL_RGB:             d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; s += 3; break;
            case GL_LUMINANCE_ALPHA: d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; s += 2; break;
            case GL_LUMINANCE:       d[0] = d[1] = d[2] = s[0]; d[3] = 255; s += 1; break;
            case GL_RED:             d[0] = s[0]; d[1] = d[2] = 0; d[3] = 255; s += 1; break;
            case GL_RG:              d[0] = s[0]; d[1] = s[1]; d[2] = 0; d[3] = 255; s += 2; break;
            default: /* GL_ALPHA */  d[0] = d[1] = d[2] = 0; d[3] = s[0]; s += 1; break;
            }
        }
    }
}

/* The same into a RAM copy of class `cls`, where a sized format may be given
 * in a type of another (ES 3.0 table 3.2): DEPTH_COMPONENT16 as 32-bit
 * depth (and the other way round, into a level a GLES2 context made of
 * such), RGB5_A1 as 2_10_10_10, each value the nearest of 5 bits. */
static void convert_as(UBYTE *dst, ULONG dst_stride, const UBYTE *src, GLenum format, GLenum type, int w, int h,
                       ULONG src_stride, int cls)
{
    int x;
    if (class_of(format, type) == cls) {
        convert(dst, dst_stride, src, format, type, w, h, src_stride);
        return;
    }
    for (; h > 0; h--, src += src_stride, dst += dst_stride) {
        const ULONG *s = (const ULONG *)src;
        ULONG *d = (ULONG *)dst;
        for (x = 0; x < w; x++) {
            ULONG v;
            if (cls == CLASS_DEPTH16) {
                d[x] = s[x] >> 16;
            } else if (cls == CLASS_DEPTH24) {
                v = ((const UWORD *)src)[x];
                d[x] = v << 16 | (v & 0xff00);
            } else {
                v = s[x];
                d[x] = (ULONG)x5((UWORD)(((v & 1023) * 31 + 511) / 1023)) << 24 |
                       (ULONG)x5((UWORD)(((v >> 10 & 1023) * 31 + 511) / 1023)) << 16 |
                       (ULONG)x5((UWORD)(((v >> 20 & 1023) * 31 + 511) / 1023)) << 8 | (v >> 31 ? 0xff : 0);
            }
        }
    }
}

/* The application's image as glPixelStorei's unpack state reads it (ES
 * 3.0 3.7.1): its first texel, and its row and image strides. */
static const UBYTE *unpack_image(struct OGLES3Context *ctx, const void *pixels, GLenum format, GLenum type, int w,
                                 int h, ULONG *row, ULONG *image)
{
    GLenum err;
    const struct OGLES3PixelStore *u = &ctx->unpack;
    ULONG bpp = (ULONG)pixel_size(format, type, &err), a = (ULONG)u->alignment;
    *row = ((ULONG)(u->row_length ? u->row_length : w) * bpp + a - 1) / a * a;
    *image = *row * (ULONG)(u->image_height ? u->image_height : h);
    return (const UBYTE *)pixels + (ULONG)u->skip_images * *image + (ULONG)u->skip_rows * *row +
           (ULONG)u->skip_pixels * bpp;
}

/* Tight images (the library's own: copies, decoded ETC1) through
 * glTexImage2D: the application's unpack state (and pixel buffer) set
 * aside, saved in *s. */
static void unpack_tight(struct OGLES3Context *ctx, struct OGLES3PixelStore *s)
{
    *s = ctx->unpack;
    memset(&ctx->unpack, 0, sizeof(ctx->unpack));
    ctx->unpack.alignment = 1;
    ctx->unpack.own = TRUE;
}

/* The bytes of one datum of `type` (unpack_source's alignment). */
static ULONG datum_bytes(GLenum type)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: case GL_BYTE:
        return 1;
    case GL_UNSIGNED_SHORT: case GL_SHORT: case GL_HALF_FLOAT: case GL_HALF_FLOAT_OES:
    case GL_UNSIGNED_SHORT_5_6_5: case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_5_5_5_1:
        return 2;
    default:
        return 4;
    }
}

/* ES 3.0's pixel unpack buffer: with one bound, *pixels is an offset into
 * it, the image `bytes` long from there, a multiple of `align` (ES 3.0
 * 3.7.1: the type's datum). FALSE: GL_INVALID_OPERATION set (past its end,
 * mapped, or not aligned). */
static BOOL unpack_source(struct OGLES3Context *ctx, const void **pixels, ULONG bytes, ULONG align)
{
    BOOL bad;
    const UBYTE *p = ogles2_buffer_pixels(ctx, FALSE, (ULONG)*pixels, bytes, &bad);
    if (bad || (p && (ULONG)*pixels % align)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return FALSE;
    }
    if (p)
        *pixels = p;
    return TRUE;
}

/* The bytes an application's w x h x d image takes from its start, as the
 * unpack state reads it (unpack_image). */
static ULONG unpack_bytes(struct OGLES3Context *ctx, GLenum format, GLenum type, int w, int h, int d)
{
    ULONG row, image, start;
    GLenum err;
    if (w <= 0 || h <= 0 || d <= 0)
        return 0;
    start = (ULONG)(unpack_image(ctx, (const void *)0x1000, format, type, w, h, &row, &image) -
                    (const UBYTE *)0x1000);
    return start + (ULONG)(d - 1) * image + (ULONG)(h - 1) * row + (ULONG)w * (ULONG)pixel_size(format, type, &err);
}

/* ES 3.0's GL_HALF_FLOAT (0x140B) as OES_texture_half_float's
 * GL_HALF_FLOAT_OES (0x8D61), which the library keeps the levels in. */
static GLenum half_type(struct OGLES3Context *ctx, GLenum type)
{
    return type == GL_HALF_FLOAT && ogles2_es3(ctx) ? GL_HALF_FLOAT_OES : type;
}

/* 2^e as a float (no libm: built from its bits; e from -126 to 127). */
static GLfloat pow2f(int e)
{
    union { ULONG u; GLfloat f; } v;
    if (e < -126)
        return 0.0f;
    v.u = (ULONG)(e + 127) << 23;
    return v.f;
}

/* floor(log2(x)) of a positive normal float, from its exponent bits. */
static int ilog2f(GLfloat x)
{
    union { ULONG u; GLfloat f; } v;
    v.f = x;
    return (int)((v.u >> 23) & 0xff) - 127;
}

/* RGB9_E5 of three floats (ES 3.0 3.7.3's equations 3.4 to 3.7). */
static ULONG rgb9e5(const GLfloat *s)
{
    const GLfloat maxv = 65408.0f; /* (2^9 - 1) / 2^9 x 2^(31 - 15) */
    GLfloat c[3], m = 0.0f, scale;
    ULONG w = 0;
    int k, e, ms;
    for (k = 0; k < 3; k++) {
        c[k] = s[k] > 0.0f ? (s[k] < maxv ? s[k] : maxv) : 0.0f;
        if (c[k] > m)
            m = c[k];
    }
    e = (m > 0.0f ? (ilog2f(m) > -16 ? ilog2f(m) : -16) : -16) + 1 + 15;
    ms = (int)(m / pow2f(e - 15 - 9) + 0.5f);
    if (ms == 512)
        e++;
    scale = pow2f(e - 15 - 9);
    for (k = 0; k < 3; k++)
        w |= (ULONG)(int)(c[k] / scale + 0.5f) << (9 * k);
    return w | ((ULONG)e << 27);
}

static int level_count(int w, int h)
{
    int n = 1;
    while (w > 1 || h > 1) {
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        n++;
    }
    return n;
}

/* Level `l` of a face has the size the mip chain of its level 0 gives it,
 * and its RAM copy is of level 0's class (the stored format is level 0's). */
static BOOL consistent(const struct OGLES3Face *f, int l)
{
    int w = f->w[0] >> l, h = f->h[0] >> l;
    /* The same format and type as level 0 (GLES 2.0 3.7.10), not just the
     * same storage: RGB and RGBA levels are both kept as RGBA8. */
    if (!(f->defined & (1UL << l)) || !(f->defined & 1) || level_class(f, l) != level_class(f, 0) ||
        f->format[l] != f->format[0] || f->type[l] != f->type[0] || f->sized[l] != f->sized[0])
        return FALSE;
    return f->w[l] == (w ? w : 1) && f->h[l] == (h ? h : 1);
}

/* A 2D array or a 3D texture (ES 3.0): its faces are layers, or slices.
 * A cube map array (EXT_texture_cube_map_array) too: its layer-faces (the
 * six of cube i are layers 6i to 6i + 5), laid out as a 2D array's. */
static BOOL layered(const struct OGLES3Texture *t)
{
    return t->target == GL_TEXTURE_2D_ARRAY || t->target == GL_TEXTURE_3D || t->target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ||
           t->target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES;
}

/* The faces of level 0: a cube map's six, an array's layers, a 3D
 * texture's slices. */
static int faces(const struct OGLES3Texture *t)
{
    return t->target == GL_TEXTURE_CUBE_MAP ? 6 : layered(t) ? t->d[0] : 1;
}

/* The faces level l has: a 3D texture's slices halve with its levels, a 2D
 * array's layers are each level's own (complete: those of level 0). */
static int faces_at(const struct OGLES3Texture *t, int l)
{
    return layered(t) ? t->d[l] : faces(t);
}

/* Level l has the depth (an array: the layers) the chain from level 0 gives it. */
static BOOL depth_ok(const struct OGLES3Texture *t, int l)
{
    int d;
    if (!layered(t))
        return TRUE;
    d = t->target == GL_TEXTURE_3D ? t->d[0] >> l : t->d[0];
    return t->d[l] == (d ? d : 1);
}

/* The levels of a full chain from level 0 (a 3D texture's depth halves too). */
static int chain_levels(const struct OGLES3Texture *t)
{
    int n = level_count(t->f[0].w[0], t->f[0].h[0]), d = t->d[0], m = 1;
    if (t->target != GL_TEXTURE_3D)
        return n;
    while (d > 1) {
        d /= 2;
        m++;
    }
    return m > n ? m : n;
}

/* Level b exists; a cube map's on all six faces, square and of one size
 * (GLES 2.0 3.7.10, "cube complete"; ES 3.0's at the base level). */
static BOOL level_ok(const struct OGLES3Texture *t, int b)
{
    const struct OGLES3Face *f0 = &t->f[0];
    ULONG bit = 1UL << b;
    int k;
    if (!(f0->defined & bit) || !f0->w[b] || !f0->h[b])
        return FALSE;
    for (k = 1; k < faces_at(t, b); k++)
        if (!(t->f[k].defined & bit) || t->f[k].w[b] != f0->w[b] || t->f[k].h[b] != f0->h[b] ||
            level_class(&t->f[k], b) != level_class(f0, b) || t->f[k].format[b] != f0->format[b] ||
            t->f[k].type[b] != f0->type[b])
            return FALSE;
    return t->target != GL_TEXTURE_CUBE_MAP || f0->w[b] == f0->h[b];
}

static BOOL base_ok(const struct OGLES3Texture *t)
{
    return level_ok(t, 0);
}

static BOOL mipmapped(GLenum min_filter)
{
    return min_filter != GL_NEAREST && min_filter != GL_LINEAR;
}

/* GLES 2.0 3.7.10 with SGIS_texture_lod's levels: level 0 (a cube map's
 * cube complete; the GPU copy is laid out from it, so it must exist even
 * when a later base level is sampled), and the levels sampled, base_level
 * up to max_level or the 1x1 level (a mipmapping filter) or base_level
 * alone, consistent on every face and in the GPU copy: *first and *last. */
static BOOL complete(const struct OGLES3Texture *t, GLenum min_filter, GLenum mag_filter, int *first, int *last)
{
    int n, l, k, b = t->base_level, e;
    if (!t->gpu || !base_ok(t))
        return FALSE;
    /* ES 3.0 3.8.13: an integer texture filtered linearly is incomplete */
    if (int_components(t->f[0].format[0]) &&
        (mag_filter != GL_NEAREST || (min_filter != GL_NEAREST && min_filter != GL_NEAREST_MIPMAP_NEAREST)))
        return FALSE;
    n = chain_levels(t);
    /* ES 3.0 3.8.10: an immutable texture's levels, base and max clamped to them */
    if (t->immutable_levels) {
        n = t->immutable_levels;
        if (b > n - 1)
            b = n - 1;
    }
    if (b >= n)
        return FALSE;
    e = !mipmapped(min_filter) ? b : t->max_level < n - 1 ? t->max_level : n - 1;
    if (t->immutable_levels && e < b)
        e = b; /* ES 3.0: max level clamped to [base, levels - 1] */
    if (e < b || e >= t->gpu->num_levels)
        return FALSE;
    for (l = b; l <= e; l++) {
        if (!depth_ok(t, l))
            return FALSE;
        for (k = 0; k < faces_at(t, l); k++)
            if (l && !consistent(&t->f[k], l))
                return FALSE;
    }
    *first = b;
    *last = e;
    return TRUE;
}

/* ES 3.0 3.8.13 measures a mutable texture's mip chain from its base level,
 * which need not be of level 0's chain (nor level 0 exist). The level such
 * a texture is sampled from as its level 0 (based_view): its base level
 * when level 0's chain does not hold it, else 0. */
static int chain_base(const struct OGLES3Texture *t)
{
    int b = t->base_level, k;
    if (!t->es3_rules || t->immutable_levels || b <= 0 || b >= MAX_LEVELS || !level_ok(t, b))
        return 0;
    if (base_ok(t) && b < chain_levels(t) && depth_ok(t, b)) { /* 1x1 past the chain's end: not of it */
        for (k = 0; k < faces_at(t, b) && consistent(&t->f[k], b); k++)
            ;
        if (k == faces_at(t, b))
            return 0;
    }
    return b;
}

/* A face's view of the GPU texture: face 0 is the texture itself; face k
 * the same layout `k` face strides further on (the upload functions only
 * write through texture_mem). */
static V3DTexture *face_gpu(struct OGLES3Texture *t, int k, int l, V3DTexture *tmp)
{
    if (!k)
        return t->gpu;
    *tmp = *t->gpu;
    if (t->target == GL_TEXTURE_3D) { /* slice k: k of the level's slice sizes on (volume_memory) */
        tmp->levels[l].offset += (ULONG)k * tmp->levels[l].padded_h * tmp->levels[l].stride;
        return tmp;
    }
    tmp->texture_mem.hostptr =
        (void *)(V3D_ALIGN_UP((v3d_uintptr)t->gpu->texture_mem.hostptr, 256) + (ULONG)k * t->face_stride);
    tmp->texture_mem.size = t->face_stride;
    return tmp;
}

/* The hardware format for level 0's format and type (Mesa's
 * v3dx_format_table.c, the formats GLES2's state tracker picks). */
static void storage_of(struct OGLES3Texture *t)
{
    GLenum f = t->f[0].format[0], ty = t->f[0].type[0], sz = t->f[0].sized[0];
    UBYTE R = v3d_SWIZZLE_RED, G = v3d_SWIZZLE_GREEN, B = v3d_SWIZZLE_BLUE, A = v3d_SWIZZLE_ALPHA;
    UBYTE O = v3d_SWIZZLE_ONE, Z = v3d_SWIZZLE_ZERO;
    UBYTE type = V3D_TEXTURE_DATA_FORMAT_RGBA8, cpp = 4, sw[4];
    sw[0] = R; sw[1] = G; sw[2] = B; sw[3] = A;
    if (f == GL_RGB)
        sw[3] = O; /* rendered into, the stored alpha is the shader's */
    if (f == GL_STENCIL_INDEX) { /* OES_texture_stencil8: R8 (sampled and rendered: its S8 image) */
        type = V3D_TEXTURE_DATA_FORMAT_R8; cpp = 1; sw[1] = sw[2] = Z; sw[3] = O;
    } else if (int_components(f)) { /* ES 3.0's integers: the TMU's integer types, RGB as RGBA (alpha 1) */
        int n = int_components(f), bits = ty == GL_BYTE || ty == GL_UNSIGNED_BYTE ? 8
                                         : ty == GL_SHORT || ty == GL_UNSIGNED_SHORT ? 16 : 32;
        BOOL s = ty == GL_BYTE || ty == GL_SHORT || ty == GL_INT;
        int k = n == 1 ? 0 : n == 2 ? 1 : 2; /* R, RG, RGBA */
        static const UBYTE types[3][3][2] = { /* [k][bits][unsigned, signed] */
            { { V3D_TEXTURE_DATA_FORMAT_R8UI, V3D_TEXTURE_DATA_FORMAT_R8I },
              { V3D_TEXTURE_DATA_FORMAT_R16UI, V3D_TEXTURE_DATA_FORMAT_R16I },
              { V3D_TEXTURE_DATA_FORMAT_R32UI, V3D_TEXTURE_DATA_FORMAT_R32I } },
            { { V3D_TEXTURE_DATA_FORMAT_RG8UI, V3D_TEXTURE_DATA_FORMAT_RG8I },
              { V3D_TEXTURE_DATA_FORMAT_RG16UI, V3D_TEXTURE_DATA_FORMAT_RG16I },
              { V3D_TEXTURE_DATA_FORMAT_RG32UI, V3D_TEXTURE_DATA_FORMAT_RG32I } },
            { { V3D_TEXTURE_DATA_FORMAT_RGBA8UI, V3D_TEXTURE_DATA_FORMAT_RGBA8I },
              { V3D_TEXTURE_DATA_FORMAT_RGBA16UI, V3D_TEXTURE_DATA_FORMAT_RGBA16I },
              { V3D_TEXTURE_DATA_FORMAT_RGBA32UI, V3D_TEXTURE_DATA_FORMAT_RGBA32I } } };
        if (ty == GL_UNSIGNED_INT_2_10_10_10_REV) {
            type = V3D_TEXTURE_DATA_FORMAT_RGB10A2UI;
            cpp = 4;
        } else {
            type = types[k][bits == 8 ? 0 : bits == 16 ? 1 : 2][s ? 1 : 0];
            cpp = (UBYTE)((k == 2 ? 4 : k + 1) * (bits / 8));
        }
        if (n < 4)
            sw[3] = O;
        if (n < 3)
            sw[2] = Z;
        if (n < 2)
            sw[1] = Z;
    } else if (sz == GL_R11F_G11F_B10F || ty == GL_UNSIGNED_INT_10F_11F_11F_REV) { /* ES 3.0's packed floats */
        type = V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F; cpp = 4; sw[3] = O;
    } else if (sz == GL_RGB9_E5 || ty == GL_UNSIGNED_INT_5_9_9_9_REV) {
        type = V3D_TEXTURE_DATA_FORMAT_RGB9E5; cpp = 4; sw[3] = O;
    } else if (ty == GL_UNSIGNED_INT_2_10_10_10_REV) {
        type = V3D_TEXTURE_DATA_FORMAT_RGB10A2; cpp = 4;
        if (f == GL_RGB)
            sw[3] = O;
    } else if (ty == GL_BYTE) { /* signed normalized */
        type = f == GL_RED ? V3D_TEXTURE_DATA_FORMAT_R8_SNORM
             : f == GL_RG ? V3D_TEXTURE_DATA_FORMAT_RG8_SNORM : V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM;
        cpp = f == GL_RED ? 1 : f == GL_RG ? 2 : 4;
        if (f != GL_RGBA)
            sw[3] = O;
        if (f == GL_RED || f == GL_RG)
            sw[2] = Z;
        if (f == GL_RED)
            sw[1] = Z;
    } else if ((f == GL_DEPTH_COMPONENT && ty == GL_FLOAT) || ty == GL_FLOAT_32_UNSIGNED_INT_24_8_REV) {
        type = V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP32F; cpp = 4; /* the depth only, as sampled */
        sw[1] = sw[2] = t->es3_rules ? Z : R;
        sw[3] = O;
    } else if (dxt_block_bytes(f)) {
        /* S3TC: BC1-BC3, a block a "texel" (Mesa's table: DXT1 RGB is XYZ1);
         * ETC1 and ETC2/EAC the same way, ETC1 as RGB8_ETC2 (a subset), the
         * sRGB ones by the texture state's bit */
        switch (f) {
        case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT: type = V3D_TEXTURE_DATA_FORMAT_BC2; break;
        case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT: type = V3D_TEXTURE_DATA_FORMAT_BC3; break;
        case GL_ETC1_RGB8_OES:
        case GL_COMPRESSED_RGB8_ETC2:
        case GL_COMPRESSED_SRGB8_ETC2:         type = V3D_TEXTURE_DATA_FORMAT_RGB8ETC2; sw[3] = O; break;
        case GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2:
        case GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2:
                                               type = V3D_TEXTURE_DATA_FORMAT_RGB8PUNCHTHROUGHALPHA1; break;
        case GL_COMPRESSED_RGBA8_ETC2_EAC:
        case GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC: type = V3D_TEXTURE_DATA_FORMAT_RGBA8ETC2EAC; break;
        case GL_COMPRESSED_R11_EAC:            type = V3D_TEXTURE_DATA_FORMAT_R11EAC; break;
        case GL_COMPRESSED_SIGNED_R11_EAC:     type = V3D_TEXTURE_DATA_FORMAT_SIGNEDR11EAC; break;
        case GL_COMPRESSED_RG11_EAC:           type = V3D_TEXTURE_DATA_FORMAT_RG11EAC; break;
        case GL_COMPRESSED_SIGNED_RG11_EAC:    type = V3D_TEXTURE_DATA_FORMAT_SIGNEDRG11EAC; break;
        default: /* BC1, or KHR_texture_compression_astc_ldr's */
            type = astc_format(f) ? (UBYTE)(V3D_TEXTURE_DATA_FORMAT_ASTC4X4 + astc_index(f)) : V3D_TEXTURE_DATA_FORMAT_BC1;
            break;
        }
        if (f == GL_COMPRESSED_R11_EAC || f == GL_COMPRESSED_SIGNED_R11_EAC) {
            sw[1] = sw[2] = Z; sw[3] = O;
        } else if (f == GL_COMPRESSED_RG11_EAC || f == GL_COMPRESSED_SIGNED_RG11_EAC) {
            sw[2] = Z; sw[3] = O;
        }
        cpp = (UBYTE)dxt_block_bytes(f);
        if (f == GL_COMPRESSED_RGB_S3TC_DXT1_EXT)
            sw[3] = O;
    } else if (ty == GL_FLOAT || ty == GL_HALF_FLOAT_OES) {
        /* OES_texture_float (32-bit returns: the .v3dw variants) and
         * OES_texture_half_float (16-bit, filterable); RGB as RGBA. */
        BOOL h = ty == GL_HALF_FLOAT_OES;
        if (f == GL_LUMINANCE || f == GL_ALPHA || f == GL_RED) {
            type = h ? V3D_TEXTURE_DATA_FORMAT_R16F : V3D_TEXTURE_DATA_FORMAT_R32F;
            cpp = h ? 2 : 4;
            if (f == GL_LUMINANCE) {
                sw[0] = sw[1] = sw[2] = R; sw[3] = O;
            } else if (f == GL_RED) {
                sw[1] = sw[2] = Z; sw[3] = O;
            } else {
                sw[0] = sw[1] = sw[2] = Z; sw[3] = R;
            }
        } else if (f == GL_LUMINANCE_ALPHA || f == GL_RG) {
            type = h ? V3D_TEXTURE_DATA_FORMAT_RG16F : V3D_TEXTURE_DATA_FORMAT_RG32F;
            cpp = h ? 4 : 8;
            if (f == GL_RG) {
                sw[2] = Z; sw[3] = O;
            } else {
                sw[0] = sw[1] = sw[2] = R; sw[3] = G;
            }
        } else {
            type = h ? V3D_TEXTURE_DATA_FORMAT_RGBA16F : V3D_TEXTURE_DATA_FORMAT_RGBA32F;
            cpp = h ? 8 : 16;
        }
    } else if (f == GL_DEPTH_COMPONENT || f == GL_DEPTH_STENCIL_OES) {
        /* OES_depth_texture: sampled as luminance, (d, d, d, 1); ES 3.0 as
         * (d, 0, 0, 1) (its table 3.24); 32-bit returns */
        type = ty == GL_UNSIGNED_SHORT ? V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP16 : V3D_TEXTURE_DATA_FORMAT_DEPTH24X8;
        cpp = ty == GL_UNSIGNED_SHORT ? 2 : 4;
        sw[0] = R;
        sw[1] = sw[2] = t->es3_rules ? Z : R;
        sw[3] = O;
    } else if (f == GL_RGB && ty == GL_UNSIGNED_SHORT_5_6_5) {
        type = V3D_TEXTURE_DATA_FORMAT_RGB565; cpp = 2; sw[3] = O;
    } else if (f == GL_RGBA && ty == GL_UNSIGNED_SHORT_4_4_4_4) {
        type = V3D_TEXTURE_DATA_FORMAT_RGBA4; cpp = 2;
    } else if (f == GL_RGBA && ty == GL_UNSIGNED_SHORT_5_5_5_1) {
        type = V3D_TEXTURE_DATA_FORMAT_RGB5A1; cpp = 2;
    } else if (f == GL_LUMINANCE) {
        type = V3D_TEXTURE_DATA_FORMAT_R8; cpp = 1; sw[0] = sw[1] = sw[2] = R; sw[3] = O;
    } else if (f == GL_ALPHA) {
        type = V3D_TEXTURE_DATA_FORMAT_R8; cpp = 1; sw[0] = sw[1] = sw[2] = Z; sw[3] = R;
    } else if (f == GL_LUMINANCE_ALPHA) {
        type = V3D_TEXTURE_DATA_FORMAT_RG8; cpp = 2; sw[0] = sw[1] = sw[2] = R; sw[3] = G;
    } else if (f == GL_RED) { /* ES 3.0's: (r, 0, 0, 1) */
        type = V3D_TEXTURE_DATA_FORMAT_R8; cpp = 1; sw[1] = sw[2] = Z; sw[3] = O;
    } else if (f == GL_RG) { /* (r, g, 0, 1) */
        type = V3D_TEXTURE_DATA_FORMAT_RG8; cpp = 2; sw[2] = Z; sw[3] = O;
    }
    t->hw_type = type;
    t->cpp = cpp;
    memcpy(t->swizzle, sw, 4);
}

/* A 16-bit texel stored little-endian (the GPU's order) from the 68k. */
#define LE16_STORE(p, v) (*(UWORD *)(p) = (UWORD)(((v) << 8) | ((v) >> 8)))

/* The three 16-bit packings of an RGBA8 texel read as one long (R in the
 * top byte): the GL packing, red in the top bits. */
#define PK565(c) (((c) >> 16 & 0xF800) | ((c) >> 13 & 0x07E0) | ((c) >> 11 & 0x001F))
#define PK4444(c) (((c) >> 16 & 0xF000) | ((c) >> 12 & 0x0F00) | ((c) >> 8 & 0x00F0) | ((c) >> 4 & 0x000F))
#define PK5551(c) (((c) >> 16 & 0xF800) | ((c) >> 13 & 0x07C0) | ((c) >> 10 & 0x003E) | ((c) >> 7 & 1))
/* Two 16-bit texels (the first in the top half) little-endian each: as the
 * GPU's bytes in one long. */
#define LE16X2(v) (((v) >> 8 & 0x00FF00FFUL) | ((v) << 8 & 0xFF00FF00UL))

/* n 16-bit words from the 68k's order into the GPU's, two a long where
 * both ends allow. */
static void swap16_row(const UBYTE *s, UBYTE *d, ULONG n)
{
    if (!(((ULONG)s | (ULONG)d) & 3)) {
        const ULONG *p = (const ULONG *)s;
        ULONG *q = (ULONG *)d, v;
        for (; n >= 2; n -= 2) {
            v = *p++;
#ifdef __m68k__ /* four instructions, not LE16X2's seven (64 glTexImage2D of 256x256 RGB565: 40 -> 36 ms) */
            __asm__("ror.w #8,%0\n\tswap %0\n\tror.w #8,%0\n\tswap %0" : "+d"(v));
            *q++ = v;
#else
            *q++ = LE16X2(v);
#endif
        }
        s = (const UBYTE *)p;
        d = (UBYTE *)q;
    }
    for (; n; n--, s += 2, d += 2) {
        d[0] = s[1];
        d[1] = s[0];
    }
}
/* n texels of one 16-bit packing, two a long store where `d` allows (a
 * texel a store cost a third of the 16-bit uploads' time: the 2026-11-19
 * report, tests/a1200/upload). */
#define PACK16(PK)                                              \
    do {                                                        \
        i = 0;                                                  \
        if (!((ULONG)d & 3))                                    \
            for (; i + 1 < n; i += 2, d += 4) {                 \
                c = ((ULONG)PK(p[i]) << 16) | PK(p[i + 1]);     \
                *(ULONG *)d = LE16X2(c);                        \
            }                                                   \
        for (; i < n; i++, d += 2) {                            \
            UWORD v = (UWORD)PK(p[i]);                          \
            LE16_STORE(d, v);                                   \
        }                                                       \
    } while (0)

/* n RGBA8 texels into the stored format, in the GPU's byte order (16-bit
 * texels little-endian, the GL packing: red in the top bits). Each format
 * in a loop of its own, a texel read as one long (R in the top byte): a
 * switch per texel cost 50 ms a megapixel on the A1200. The copy's rows and
 * `d` are word aligned (AllocVec, widths in whole texels). */
static void pack(UBYTE hw, int mode, const UBYTE *s, UBYTE *d, ULONG n)
{
    const ULONG *p = (const ULONG *)s;
    ULONG i, c;
    switch (hw) {
    case V3D_TEXTURE_DATA_FORMAT_RGB565:
        PACK16(PK565);
        return;
    case V3D_TEXTURE_DATA_FORMAT_RGBA4:
        PACK16(PK4444);
        return;
    case V3D_TEXTURE_DATA_FORMAT_RGB5A1:
        PACK16(PK5551);
        return;
    case V3D_TEXTURE_DATA_FORMAT_R8: /* luminance (red of the copy) or alpha */
        if (mode & TEXELS_ALPHA)
            for (i = 0; i < n; i++)
                d[i] = (UBYTE)p[i];
        else
            for (i = 0; i < n; i++)
                d[i] = (UBYTE)(p[i] >> 24);
        return;
    case V3D_TEXTURE_DATA_FORMAT_RG8: /* luminance, alpha; red, green (GL_RG: green swizzled from green) */
        for (i = 0; i < n; i++, d += 2) {
            c = p[i];
            d[0] = (UBYTE)(c >> 24);
            d[1] = (UBYTE)(mode & TEXELS_GREY ? c : c >> 16);
        }
        return;
    default:
        memcpy(d, s, n * 4);
        return;
    }
}

static BOOL float_type(UBYTE hw)
{
    return hw == V3D_TEXTURE_DATA_FORMAT_R32F || hw == V3D_TEXTURE_DATA_FORMAT_RG32F ||
           hw == V3D_TEXTURE_DATA_FORMAT_RGBA32F || hw == V3D_TEXTURE_DATA_FORMAT_R16F ||
           hw == V3D_TEXTURE_DATA_FORMAT_RG16F || hw == V3D_TEXTURE_DATA_FORMAT_RGBA16F;
}

static BOOL depth_type(UBYTE hw)
{
    return hw == V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP16 || hw == V3D_TEXTURE_DATA_FORMAT_DEPTH24X8 ||
           hw == V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP32F;
}

/* ES 3.0's integer types (their copies 32-bit words, pack_wide narrows them). */
static BOOL int_type(UBYTE hw)
{
    return (hw >= V3D_TEXTURE_DATA_FORMAT_R8I && hw <= V3D_TEXTURE_DATA_FORMAT_RGB10A2UI);
}

/* ES 3.0's formats the CPU encodes from a float copy (pack_wide). */
static BOOL encoded_type(UBYTE hw)
{
    return hw == V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F || hw == V3D_TEXTURE_DATA_FORMAT_RGB9E5 ||
           hw == V3D_TEXTURE_DATA_FORMAT_RGB10A2 || hw == V3D_TEXTURE_DATA_FORMAT_R8_SNORM ||
           hw == V3D_TEXTURE_DATA_FORMAT_RG8_SNORM || hw == V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM;
}

/* Formats the TMU returns 32 bits a channel for (Mesa's v3dx_format_table.c):
 * a draw sampling one needs the program's .v3dp's 32-bit variants. */
static BOOL wide_type(UBYTE hw)
{
    return hw == V3D_TEXTURE_DATA_FORMAT_R32F || hw == V3D_TEXTURE_DATA_FORMAT_RG32F ||
           hw == V3D_TEXTURE_DATA_FORMAT_RGBA32F || depth_type(hw);
}

/* Formats the TMU cannot filter (Mesa's table): sampled nearest whatever the
 * filters say (OES_texture_float_linear is not offered; OES_depth_texture
 * leaves filtering to the implementation). */
static BOOL unfilterable_type(UBYTE hw)
{
    return wide_type(hw) || int_type(hw);
}

/* What t's one or two channels stand for (texels.h), by its format's
 * swizzle (storage_of). */
static int texel_mode(const struct OGLES3Texture *t)
{
    return t->swizzle[3] == v3d_SWIZZLE_RED ? TEXELS_ALPHA : t->swizzle[1] == v3d_SWIZZLE_RED ? TEXELS_GREY
         : t->swizzle[3] == v3d_SWIZZLE_ONE ? TEXELS_ONE : 0;
}

/* Does the RAM copy of the stored format hold more than RGBA8? */
static BOOL wide_copy(UBYTE hw)
{
    return float_type(hw) || depth_type(hw) || encoded_type(hw) || int_type(hw);
}

/* n texels of a FLOAT or DEPTH RAM copy into the stored format, little-endian.
 * Luminance and alpha formats store red or alpha, as pack does. */
static void pack_wide(UBYTE hw, int mode, const UBYTE *src, UBYTE *d, ULONG n)
{
    const GLfloat *s = (const GLfloat *)src;
    int c, nc = hw == V3D_TEXTURE_DATA_FORMAT_R8_SNORM ? 1 : hw == V3D_TEXTURE_DATA_FORMAT_RG8_SNORM ? 2 : 4;
    if (ogles2_texels_pack(hw, mode, (const ULONG *)src, d, n))
        return;
    /* what is left: RGB9_E5's word, or 1 to 4 signed bytes */
    for (; n; n--, s += 4) {
        if (hw == V3D_TEXTURE_DATA_FORMAT_RGB9E5) {
            ULONG wd = rgb9e5(s);
            ogles2_swap_longs((ULONG *)d, &wd, 1);
            d += 4;
            continue;
        }
        for (c = 0; c < nc; c++) { /* signed normalized bytes */
            GLfloat f = s[c] < -1.0f ? -1.0f : s[c] > 1.0f ? 1.0f : s[c];
            *d++ = (UBYTE)(BYTE)(f < 0.0f ? (int)(f * 127.0f - 0.5f) : (int)(f * 127.0f + 0.5f));
        }
    }
}

/* n texels of t's RAM copy into its stored format, and back */
static void pack_texels(const struct OGLES3Texture *t, const UBYTE *s, UBYTE *d, ULONG n)
{
    if (wide_copy(t->hw_type))
        pack_wide(t->hw_type, texel_mode(t), s, d, n);
    else
        pack(t->hw_type, texel_mode(t), s, d, n);
}

static void unpack_texels(const struct OGLES3Texture *t, const UBYTE *s, UBYTE *d, ULONG n)
{
    if (!wide_copy(t->hw_type))
        ogles2_texels_rgba8(t->hw_type, texel_mode(t), s, (ULONG *)d, n);
    else
        ogles2_texels_unpack(t->hw_type, texel_mode(t), s, (ULONG *)d, n);
}

/* A box of face k, level l from the GPU's copy, as the RAM copy holds it:
 * RGBA8 rows, depth words (a depth texture a job drew into), or the FLOAT
 * class's floats or integer words. A stored texel as large as the copy's
 * is loaded where it goes and turned there; the others go through a strip
 * of rows that stays in the CPU's cache (whole blocks: at most 16 rows). */
#define LOAD_STRIP 32768UL
static BOOL load_box(struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h, UBYTE *rgba,
                     ULONG stride)
{
    V3DTexture tmp, *g;
    ULONG row = (ULONG)w * t->cpp;
    UBYTE *packed;
    int j, i, rows;
    if (!t->gpu || l >= t->gpu->num_levels || w <= 0 || h <= 0 || t->hw_type == V3D_TEXTURE_DATA_FORMAT_RGB9E5 ||
        dxt_block_bytes(t->f[0].format[0]))
        return FALSE;
    g = face_gpu(t, k, l, &tmp);
    if (t->cpp == (depth_type(t->hw_type) || !wide_copy(t->hw_type) ? 4 : 16)) {
        v3d_texture_load(ogles2_device(), g, (v3d_u8)l, rgba, stride, x, y, w, h);
        if (t->hw_type != V3D_TEXTURE_DATA_FORMAT_RGBA8 || texel_mode(t) == TEXELS_ONE)
            for (j = 0; j < h; j++, rgba += stride)
                unpack_texels(t, rgba, rgba, (ULONG)w);
        return TRUE;
    }
    rows = row * 16 < LOAD_STRIP ? (int)(LOAD_STRIP / row) & ~15 : 16;
    if (rows > h + 15)
        rows = h + 15;
    if (!(packed = AllocVec(row * (ULONG)rows + 4, MEMF_ANY)))
        return FALSE;
    for (; h > 0; h -= i, y += i) {
        i = rows > 16 ? (rows & ~15) - (y & 15) : 16 - (y & 15);
        if (i > h)
            i = h;
        v3d_texture_load(ogles2_device(), g, (v3d_u8)l, packed, row, x, y, w, i);
        for (j = 0; j < i; j++, rgba += stride)
            unpack_texels(t, packed + (ULONG)j * row, rgba, (ULONG)w);
    }
    FreeVec(packed);
    return TRUE;
}

/* The job whose draws store into t through an image (ES 3.1) rendered and
 * finished: what it wrote is in the GPU copy. */
static void image_writes_done(struct OGLES3Texture *t)
{
    struct OGLES3Context *m;
    ULONG s = t->img_serial;
    t->img_serial = 0;
    for (m = t->img_share ? t->img_share->first : 0; s && m; m = m->share_next) {
        if (m->v3d && m->v3d->frame_active && m->job_serial == s)
            ogles2_job_flush(m, FALSE);
        if (m->pend && (m->pend_serial == s || (m->pp_active && m->pp_serial == s)))
            ogles2_job_finish(m);
    }
}

/* The RAM copies of every level the GPU drew into, read back; with
 * `expand`, those behind their exact texels (stale) made current too: not
 * for a caller that stores from the exact texels (upload_all) or writes
 * the level without reading it (the uploads), for which raw[] stays what
 * the level holds. */
static void sync_ex(struct OGLES3Texture *t, BOOL expand)
{
    int k, l;
    if (t->img_serial)
        image_writes_done(t);
    for (k = 0; k < t->nf; k++) {
        struct OGLES3Face *f = &t->f[k];
        if (expand)
            for (l = 0; f->stale && l < MAX_LEVELS; l++)
                fresh_level(f, l);
        if (!f->rendered)
            continue;
        for (l = 0; l < MAX_LEVELS; l++)
            if ((f->rendered & (1UL << l)) && f->shadow[l]) {
                load_box(t, k, l, 0, 0, f->w[l], f->h[l], f->shadow[l],
                         (ULONG)f->w[l] * copy_bytes(level_class(f, l)));
                f->blank &= ~(1UL << l);
            }
        f->rendered = 0;
    }
}

static void sync(struct OGLES3Texture *t)
{
    sync_ex(t, TRUE);
}

/* A whole level stored by the TFU from a raster copy in the stored format
 * (`row` bytes a row), where it beats the CPU's tiling (v3d_texture_store),
 * the copy in memory the GPU reaches, a format the TFU takes. The job's
 * fixed cost is a cache clean, the lock and a few bridge writes, 0.3-0.5 ms
 * on the A1200, then about 1.9 ms a megapixel; the CPU tiles RGBA8 into UIF
 * directly at 5.6 ms a megapixel, other formats at about 40: so 512x512 and
 * up for RGBA8, 128x128 for the rest. The caller has dealt with the jobs
 * that use the texture (before_change), as for the CPU's store. Probe U
 * keeps the CPU's. FALSE: the CPU stores it. */
#define TFU_UPLOAD_MIN_TEXELS       (128UL * 128UL)
#define TFU_UPLOAD_MIN_TEXELS_RGBA8 (512UL * 512UL)
#define TFU_LOCK_TIMEOUT_MS 5000 /* job.c's GPU_LOCK_TIMEOUT_MS */
static BOOL store_tfu(struct OGLES3Texture *t, int k, int l, const UBYTE *raster, ULONG row, int w, int h)
{
    V3DTexture tmp, *g;
    ULONG len;
    int r;
    if (cpu_uploads ||
        (ULONG)w * (ULONG)h < (t->hw_type == V3D_TEXTURE_DATA_FORMAT_RGBA8 ? TFU_UPLOAD_MIN_TEXELS_RGBA8
                                                                          : TFU_UPLOAD_MIN_TEXELS) ||
        !v3d_tfu_supports_mipmaps(t->hw_type) || !ogles2_device_gpu_reachable((ULONG)raster, row * (ULONG)h) ||
        t->target == GL_TEXTURE_3D)
        return FALSE;
    g = face_gpu(t, k, l, &tmp);
    CacheClearE(0, ~0UL, CACRF_ClearD); /* the copy in memory, and no dirty line over the level */
    if (!v3d_gpu_lock(ogles2_device_gpu_lock(), TFU_LOCK_TIMEOUT_MS))
        return FALSE;
    r = v3d_tfu_store_raster(ogles2_device(), g, (v3d_u8)l, t->hw_type, (v3d_u16)w, (v3d_u16)h, raster, row);
    v3d_gpu_unlock(ogles2_device_gpu_lock());
    if (r == -2)
        ogles2_log("texture %ld: the TFU did not finish an upload (%ldx%ld): the CPU stores it",
                   (ULONG)t->name, (ULONG)w, (ULONG)h);
    if (r)
        return FALSE;
    /* The level's memory as the TFU left it: no CPU cache line from before
     * (a later glTexSubImage2D's partial store reads them). */
    len = g->texture_mem.size;
    CachePostDMA(g->texture_mem.hostptr, &len, 0);
    return TRUE;
}

/* A box of level l of face k, from the RAM copy `src` (`w` texels a row, of
 * level 0's class: complete() saw to it). S3TC: the box on block bounds,
 * `src` its blocks, stored as they are (the TFU takes no BC format). */
/* ---- exact texels (glCopyImageSubData's bits; docs/GLES3_PLAN.md item 5) ----
 * The RAM copy keeps these formats as floats, which cannot give every
 * encoding back: signed normalized bytes (0x80 reads -1.0 and is stored
 * 0x81), half floats and R11F_G11F_B10F (NaN payloads), RGB9_E5 (its
 * non-canonical encodings). A level given in its own type keeps the texels
 * as the GPU stores them too (raw[], in the stored format raw_hw[]), and the
 * GPU's copy (store_box) and glCopyImageSubData (copy_read, copy_write) take
 * them from there; the level's other changes keep it current from the RAM
 * copy (raw_pack_box), a new level or a render drops it. */

/* The stored format and bytes a texel of (format, type) as given are, when
 * that type is the encoding itself; FALSE for the others. */
static BOOL raw_fmt(GLenum format, GLenum type, UBYTE *hw, UBYTE *cpp)
{
    BOOL half = type == GL_HALF_FLOAT || type == GL_HALF_FLOAT_OES;
    if (format != GL_RED && format != GL_RG && format != GL_RGB && format != GL_RGBA)
        return FALSE;
    if (type == GL_BYTE) {
        *hw = format == GL_RED ? V3D_TEXTURE_DATA_FORMAT_R8_SNORM
            : format == GL_RG  ? V3D_TEXTURE_DATA_FORMAT_RG8_SNORM : V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM;
        *cpp = format == GL_RED ? 1 : format == GL_RG ? 2 : 4;
        return TRUE;
    }
    if (half) {
        *hw = format == GL_RED ? V3D_TEXTURE_DATA_FORMAT_R16F
            : format == GL_RG  ? V3D_TEXTURE_DATA_FORMAT_RG16F : V3D_TEXTURE_DATA_FORMAT_RGBA16F;
        *cpp = format == GL_RED ? 2 : format == GL_RG ? 4 : 8;
        return TRUE;
    }
    /* The 16-bit packings: kept so that the RAM copy's RGBA8 expansion
     * waits until something reads it (fresh_level; 2026-11-19, a user's
     * report: 16-bit uploads cost more a byte than RGBA8's). */
    if ((format == GL_RGB && type == GL_UNSIGNED_SHORT_5_6_5) ||
        (format == GL_RGBA && (type == GL_UNSIGNED_SHORT_4_4_4_4 || type == GL_UNSIGNED_SHORT_5_5_5_1))) {
        *hw = type == GL_UNSIGNED_SHORT_5_6_5   ? V3D_TEXTURE_DATA_FORMAT_RGB565
            : type == GL_UNSIGNED_SHORT_4_4_4_4 ? V3D_TEXTURE_DATA_FORMAT_RGBA4 : V3D_TEXTURE_DATA_FORMAT_RGB5A1;
        *cpp = 2;
        return TRUE;
    }
    if ((format == GL_RGB && (type == GL_UNSIGNED_INT_10F_11F_11F_REV || type == GL_UNSIGNED_INT_5_9_9_9_REV)) ||
        (format == GL_RGBA && type == GL_UNSIGNED_INT_2_10_10_10_REV)) {
        *hw = type == GL_UNSIGNED_INT_5_9_9_9_REV    ? V3D_TEXTURE_DATA_FORMAT_RGB9E5
            : type == GL_UNSIGNED_INT_2_10_10_10_REV ? V3D_TEXTURE_DATA_FORMAT_RGB10A2
                                                     : V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F;
        *cpp = 4;
        return TRUE;
    }
    return FALSE;
}

/* n texels of (format, type) as given (the CPU's byte order) into the
 * stored format's bytes (raw_fmt's): bytes as they are, an RGB's alpha
 * byte 127; halves and words little-endian, an RGB's alpha half 1.0. */
static void raw_texels(GLenum format, GLenum type, const UBYTE *s, UBYTE *d, ULONG n)
{
    ULONG nc = format == GL_RED ? 1 : format == GL_RG ? 2 : format == GL_RGB ? 3 : 4;
    switch (type) {
    case GL_UNSIGNED_SHORT_5_6_5:
    case GL_UNSIGNED_SHORT_4_4_4_4:
    case GL_UNSIGNED_SHORT_5_5_5_1:
        swap16_row(s, d, n);
        return;
    case GL_BYTE:
        if (nc != 3) {
            memcpy(d, s, n * nc);
            return;
        }
        for (; n; n--, s += 3, d += 4) {
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
            d[3] = 0x7F;
        }
        return;
    case GL_HALF_FLOAT:
    case GL_HALF_FLOAT_OES:
        if (nc != 3) {
            swap16_row(s, d, n * nc);
            return;
        }
        for (; n; n--, s += 6, d += 8) {
            ULONG v = *(const ULONG *)s, u = (ULONG)((const UWORD *)s)[2] << 16 | 0x3C00;
            ((ULONG *)d)[0] = LE16X2(v);
            ((ULONG *)d)[1] = LE16X2(u);
        }
        return;
    default:
        ogles2_swap_longs((ULONG *)d, (const ULONG *)s, n);
        return;
    }
}

/* Face f's level l's exact texels, if it has them in t's stored format. */
static UBYTE *raw_of(const struct OGLES3Texture *t, const struct OGLES3Face *f, int l)
{
    return f->raw[l] && f->raw_hw[l] == t->hw_type ? f->raw[l] : 0;
}

/* A box of the level's RAM copy changed otherwise: its exact texels, if it
 * keeps them, packed from there (as store_box would), in the format they
 * were given in, level 0's or not at the moment. */
static void raw_pack_box(struct OGLES3Face *f, int l, int x, int y, int w, int h)
{
    ULONG cb = copy_bytes(level_class(f, l)), cpp = f->raw_cpp[l];
    int j;
    if (!f->raw[l] || !f->shadow[l])
        return;
    for (j = 0; j < h; j++) {
        const UBYTE *s = f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * cb;
        UBYTE *d = f->raw[l] + ((ULONG)(y + j) * f->w[l] + x) * cpp;
        if (cb == 4) /* a 16-bit packing's (RGBA8 class) */
            pack(f->raw_hw[l], 0, s, d, (ULONG)w);
        else
            pack_wide(f->raw_hw[l], 0, s, d, (ULONG)w);
    }
}

/* Face f's level l's RAM copy made current from its exact texels, if it
 * is behind them (stale: a level given in its own encoding). It then holds
 * what converting the application's texels would have given: the 16-bit
 * packings by convert's tables (make_packed_tables), the wide ones by
 * texels.c, whose rows give a value the same bits either way. */
static void fresh_level(struct OGLES3Face *f, int l)
{
    const ULONG (*tab)[256];
    const UBYTE *s;
    ULONG *d, i, n;
    if (!(f->stale & (1UL << l)))
        return;
    f->stale &= ~(1UL << l);
    if (!f->raw[l] || !f->shadow[l])
        return;
    s = f->raw[l];
    d = (ULONG *)f->shadow[l];
    n = (ULONG)f->w[l] * f->h[l];
    switch (f->raw_hw[l]) {
    case V3D_TEXTURE_DATA_FORMAT_RGB565: tab = (const ULONG (*)[256])t565; break;
    case V3D_TEXTURE_DATA_FORMAT_RGBA4:  tab = (const ULONG (*)[256])t4444; break;
    case V3D_TEXTURE_DATA_FORMAT_RGB5A1: tab = (const ULONG (*)[256])t5551; break;
    default:
        ogles2_texels_unpack(f->raw_hw[l], 0, s, d, n);
        return;
    }
    if (!packed_tables)
        make_packed_tables();
    for (i = 0; i < n; i++, s += 2) /* little-endian: the high byte second */
        d[i] = tab[0][s[1]] | tab[1][s[0]];
}

/* (format, type) an encoding that a texture stored in it keeps as given
 * (raw_keep), its RAM copy expanded only when read (fresh_level): where a
 * GPU copy is made from them. */
static BOOL own_encoding(const struct OGLES3Context *ctx, GLenum format, GLenum type)
{
    UBYTE hw, cpp;
    return ctx->v3d && raw_fmt(format, type, &hw, &cpp);
}

/* A box of face f's level l given (`src`, `row` bytes a row) in (format,
 * type), its RAM copy already updated: its exact texels kept when that type
 * is the stored format's own encoding (the rest of a new set of them packed
 * from the RAM copy), else those it keeps updated from the RAM copy. TRUE:
 * exact texels written (the caller's GPU copy needs them, store_box). */
static BOOL raw_keep(struct OGLES3Texture *t, struct OGLES3Face *f, int l, GLenum format, GLenum type,
                     const UBYTE *src, ULONG row, int x, int y, int w, int h)
{
    UBYTE hw, cpp, *r;
    int j;
    if (!t->gpu) {
        if (!(t->f[0].defined & 1))
            return FALSE;
        storage_of(t);
    }
    if (!src || !raw_fmt(format, type, &hw, &cpp) || hw != t->hw_type || cpp != t->cpp || !f->shadow[l] ||
        !consistent(f, l)) {
        raw_pack_box(f, l, x, y, w, h);
        return FALSE;
    }
    if (!(r = raw_of(t, f, l))) {
        BOOL part = x || y || w != f->w[l] || h != f->h[l], blank = (f->blank & (1UL << l)) != 0;
        /* a blank level's packed texels are zeros, as its RAM copy's */
        if (!(r = AllocVec((ULONG)f->w[l] * f->h[l] * cpp + 4, MEMF_ANY | (part && blank ? MEMF_CLEAR : 0))))
            return FALSE;
        fresh_level(f, l); /* the copy current before the texels it is behind go */
        if (f->raw[l])
            FreeVec(f->raw[l]);
        f->raw[l] = r;
        f->raw_hw[l] = hw;
        f->raw_cpp[l] = cpp;
        if (part && !blank)
            raw_pack_box(f, l, 0, 0, f->w[l], f->h[l]); /* the rest as the RAM copy has it */
    }
    for (j = 0; j < h; j++)
        raw_texels(format, type, src + (ULONG)j * row, r + ((ULONG)(y + j) * f->w[l] + x) * cpp, (ULONG)w);
    return TRUE;
}

/* A box of face k's level l into the GPU's copy: its exact texels if it
 * keeps them (raw_keep), else from the RAM copy's texels at `src`, `in`
 * bytes a row. */
static void store_box_from(struct OGLES3Texture *t, int k, int l, const UBYTE *src, ULONG in, int x, int y, int w,
                           int h)
{
    V3DTexture tmp;
    ULONG row = (ULONG)w * t->cpp;
    UBYTE *packed;
    BOOL whole = x == 0 && y == 0 && w == t->f[k].w[l] && h == t->f[k].h[l];
    int j;
    if (class_of(t->f[0].format[0], t->f[0].type[0]) == CLASS_BLOCKS) {
        ULONG kw = blk_w(t->f[0].format[0]), kh = blk_h(t->f[0].format[0]);
        v3d_texture_store(ogles2_device(), face_gpu(t, k, l, &tmp), (v3d_u8)l, src, bdiv((ULONG)w, kw) * t->cpp,
                          x / (int)kw, y / (int)kh, (int)bdiv((ULONG)w, kw), (int)bdiv((ULONG)h, kh));
        return;
    }
    /* The level's exact texels (raw_keep), as they are */
    {
        const UBYTE *r = raw_of(t, &t->f[k], l);
        if (r && t->f[k].w[l]) {
            ULONG fr = (ULONG)t->f[k].w[l] * t->cpp;
            r += (ULONG)y * fr + (ULONG)x * t->cpp;
            if (!whole || !store_tfu(t, k, l, r, fr, w, h))
                v3d_texture_store(ogles2_device(), face_gpu(t, k, l, &tmp), (v3d_u8)l, r, fr, x, y, w, h);
            return;
        }
    }
    /* RGBA8 is stored as the RAM copy holds it: straight from there. */
    if (t->hw_type == V3D_TEXTURE_DATA_FORMAT_RGBA8) {
        if (whole && store_tfu(t, k, l, src, in, w, h))
            return;
        v3d_texture_store(ogles2_device(), face_gpu(t, k, l, &tmp), (v3d_u8)l, src, in, x, y, w, h);
        return;
    }
    if (!(packed = AllocVec(row * h + 4, MEMF_ANY)))
        return;
    for (j = 0; j < h; j++)
        pack_texels(t, src + (ULONG)j * in, packed + (ULONG)j * row, (ULONG)w);
    if (!whole || !store_tfu(t, k, l, packed, row, w, h))
        v3d_texture_store(ogles2_device(), face_gpu(t, k, l, &tmp), (v3d_u8)l, packed, row, x, y, w, h);
    FreeVec(packed);
}

/* The RAM copy's texels at `src` (w texels a row) into the GPU's copy. */
static void store_box(struct OGLES3Texture *t, int k, int l, const UBYTE *src, int x, int y, int w, int h)
{
    store_box_from(t, k, l, src, (ULONG)w * copy_bytes(class_of(t->f[0].format[0], t->f[0].type[0])), x, y, w, h);
}

static void upload_level(struct OGLES3Texture *t, int k, int l)
{
    store_box(t, k, l, t->f[k].shadow[l], 0, 0, t->f[k].w[l], t->f[k].h[l]);
}

/* The GPU copy's one block, `size` bytes for its levels (from hostptr
 * aligned up to 256) and 256 more: that alignment's (hostptr is on 64, so 192
 * at most) and, last, the records' 64 (rec). One block a texture: exec walks
 * its whole free list for each AllocMem from the top (MEMF_REVERSE) and each
 * FreeMem up there, 0.9 ms with 10,000 free pieces (tests/perf/texfirst.c;
 * there were three and a free: level 0, the chain, the records). `clear`:
 * some of the levels' texels are not stored (upload_all). */
static BOOL copy_memory(struct OGLES3Texture *t, ULONG size, BOOL clear)
{
    v3d_mem *m = &t->gpu->texture_mem;
    if ((clear ? v3d_mem_alloc(ogles2_device(), m, size + 256) : v3d_mem_alloc_dirty(ogles2_device(), m, size + 256)) < 0)
        return FALSE;
    t->gpu_bytes = size;
    t->rec = (UBYTE *)V3D_ALIGN_UP((v3d_uintptr)m->hostptr, 256) + size;
    return TRUE;
}

/* A cube map's or 2D array's memory: its faces (layers) each of the 2D
 * layout v3d_texture_layout_blocks_wh made, `face_stride` apart (Mesa: the
 * tree's end aligned to 64 bytes; a page here, so each face's level 0 keeps
 * the alignment UIF XOR needs). */
static BOOL cube_memory(struct OGLES3Texture *t, BOOL clear)
{
    V3DTexture *g = t->gpu;
    ULONG tree = g->levels[0].offset + (ULONG)g->levels[0].padded_h * g->levels[0].stride;
    t->face_stride = (tree + 4095) & ~4095UL;
    return copy_memory(t, t->face_stride * (ULONG)faces(t), clear);
}

/* A 3D texture's memory, Mesa's v3d_setup_slices: each level's slices one
 * after another, smallest level first, a level's slice size times its
 * depth (from level 1 on the depth of the power-of-two padded chain), with
 * level 1's page alignment and level 0 on a page (v3dcore's 2D rules, its
 * v3d_texture.c); the widths, heights and tilings are the 2D layout's.
 * face_stride is level 0's slice size: the texture state's array stride. */
#define UIF_PAGE 4096 /* v3d_texture.c's V3D_UIFCFG_PAGE_SIZE */
#define PAGE_CACHE_MINUS_1_5_UB_ROWS 26 /* and V3D_PAGE_CACHE_MINUS_1_5_UB_ROWS */
static BOOL volume_memory(struct OGLES3Texture *t)
{
    V3DTexture *g = t->gpu;
    ULONG offset = 0, pad, sz, total, utile_w = v3d_utile_width((int)t->cpp), mb_h = 2 * v3d_utile_height((int)t->cpp);
    ULONG d1 = t->d[0] > 1 ? (ULONG)t->d[0] / 2 : 1, pot_d = 1, dl;
    int i;
    while (pot_d < d1)
        pot_d *= 2;
    pot_d *= 2;
    for (i = (int)g->num_levels - 1; i >= 0; i--) {
        sz = (ULONG)g->levels[i].padded_h * g->levels[i].stride;
        dl = i < 1 ? t->d[0] : pot_d >> i;
        total = sz * (dl ? dl : 1);
        if (i == 1 && g->levels[i].padded_w > 4 * (utile_w * 2) &&
            g->levels[i].padded_h > PAGE_CACHE_MINUS_1_5_UB_ROWS * mb_h)
            total = (total + UIF_PAGE - 1) & ~(ULONG)(UIF_PAGE - 1);
        g->levels[i].offset = offset;
        offset += total;
    }
    pad = ((g->levels[0].offset + UIF_PAGE - 1) & ~(ULONG)(UIF_PAGE - 1)) - g->levels[0].offset;
    for (i = 0; i < (int)g->num_levels; i++)
        g->levels[i].offset += pad;
    t->face_stride = (ULONG)g->levels[0].padded_h * g->levels[0].stride;
    return copy_memory(t, offset + pad, TRUE); /* its levels' slices end at different faces */
}

/* (Re)creates the GPU texture for the levels given and uploads them. */
static BOOL upload_all(struct OGLES3Texture *t)
{
    const struct OGLES3Face *f0 = &t->f[0];
    BOOL blocks, clear = FALSE;
    ULONG size;
    int l, k, n = 1;
    sync_ex(t, FALSE); /* store_box takes a stale level's exact texels */
    free_gpu(t);
    if (!base_ok(t))
        return TRUE; /* nothing to sample yet (a cube map: until all faces agree) */
    for (l = 1; l < MAX_LEVELS; l++)
        if (consistent(f0, l) && depth_ok(t, l))
            n = l + 1;
    if (!(t->gpu = AllocVec(sizeof(*t->gpu), MEMF_ANY | MEMF_CLEAR)))
        return FALSE;
    storage_of(t);
    blocks = level_class(f0, 0) == CLASS_BLOCKS;
    size = v3d_texture_layout_blocks_wh(t->gpu, f0->w[0], f0->h[0], t->cpp, blocks ? (v3d_u8)blk_w(f0->format[0]) : 1,
                                        blocks ? (v3d_u8)blk_h(f0->format[0]) : 1, (v3d_u8)n);
    /* Zeros only where a level below is not stored (a blank one, or one
     * that does not fit the chain): the loop's condition. */
    for (k = 0; k < faces(t) && !clear; k++)
        for (l = 0; l < n; l++)
            if ((l && !consistent(&t->f[k], l)) || (t->f[k].blank & (1UL << l)))
                clear = TRUE;
    if (!(t->target == GL_TEXTURE_3D ? volume_memory(t)
          : faces(t) > 1             ? cube_memory(t, clear)
                                     : copy_memory(t, size, clear))) {
        free_gpu(t);
        return FALSE;
    }
    {
        extern int g_v3d_uif_fast; /* v3dcore's direct UIF store, checked at its first use */
        static BOOL told;
        if (g_v3d_uif_fast == 2 && !told) {
            told = TRUE;
            ogles2_log("texture: v3dcore's direct UIF store differed from its general one: not used");
        }
    }
    /* A blank level is in the new copy already: its memory starts cleared
     * (SDL's testrendercopyex makes a render target a frame: 1.2 MB of
     * zeros stored at 640x480). */
    for (k = 0; k < faces(t); k++)
        for (l = 0; l < n; l++)
            if ((l == 0 || consistent(&t->f[k], l)) && !(t->f[k].blank & (1UL << l)))
                upload_level(t, k, l);
    return TRUE;
}

/* A level's memory from GPU copy `from` into the texture's, of the same
 * layout: one the GPU drew, which the RAM copy does not have. */
static void copy_level(struct OGLES3Texture *t, V3DTexture *from, int l)
{
    ULONG len = (ULONG)from->levels[l].stride * from->levels[l].padded_h;
    UBYTE *s = (UBYTE *)V3D_ALIGN_UP((v3d_uintptr)from->texture_mem.hostptr, 256) + from->levels[l].offset;
    ULONG n = len;
    CachePostDMA(s, &n, 0);
    memcpy((UBYTE *)V3D_ALIGN_UP((v3d_uintptr)t->gpu->texture_mem.hostptr, 256) + t->gpu->levels[l].offset, s, len);
}

/* The texture's GPU copy, which `user`'s job uses, exchanged for another
 * with the same texels: an earlier one whose job is done, brought up to
 * date, or a new one of the same layout. The old copy is kept as an earlier
 * one if this happens often, else goes with the job. FALSE: not done (more
 * than one face, no memory, the job's retire list full). */
static BOOL rename_copy(struct OGLES3Context *ctx, struct OGLES3TexState *ts, struct OGLES3Texture *t,
                        struct OGLES3Context *user)
{
    const struct OGLES3Face *f = &t->f[0];
    struct OGLES3Share *sh = ctx->share;
    struct tex_spare *p, **at, *best = 0, **bat = 0, fresh;
    V3DTexture *old = t->gpu;
    UBYTE *oldrec = t->rec;
    ULONG area, least = ~0UL, now = ctx->job_serial;
    int l, n = old->num_levels;
    BOOL keep;
    if (faces(t) != 1 || layered(t) || t->nf > 6 || t->samples || t->s8 || user->v3d->frame.retire_count >= V3D_RETIRE_MAX - 8)
        return FALSE;
    for (at = &t->spares; (p = *at); at = &p->next) {
        if (ogles2_job_user(ctx, p->serial))
            continue;
        for (l = 0, area = 0; l < n; l++)
            if (p->behind & (1UL << l))
                area += (ULONG)(p->box[l][2] - p->box[l][0]) * (ULONG)(p->box[l][3] - p->box[l][1]);
        if (area < least) {
            least = area;
            best = p;
            bat = at;
        }
    }
    keep = t->renamed_job && now - t->renamed_job <= SPARES_JOBS && t->gpu_bytes <= SPARES_ONE_BYTES && sh &&
           (t->spare_share || sh->nspared < OGLES3_SPARED_MAX) &&
           (t->nspares - (best != 0) < 2 ||
            (t->nspares - (best != 0) < SPARES_MAX && t->gpu_bytes * (ULONG)(t->nspares + 1) <= SPARES_BYTES));
    if (best) {
        *bat = best->next;
        t->nspares--;
        t->gpu = best->gpu;
        t->rec = best->rec;
        p = best;
    } else {
        BOOL clear = FALSE;
        p = &fresh;
        p->behind = 0;
        for (l = 0; l < n; l++) {
            if ((l && !consistent(f, l)) || (f->blank & (1UL << l))) {
                clear = TRUE;
                continue;
            }
            p->behind |= 1UL << l;
            p->box[l][0] = p->box[l][1] = 0;
            p->box[l][2] = f->w[l];
            p->box[l][3] = f->h[l];
        }
        if (!(t->gpu = AllocVec(sizeof(*t->gpu), MEMF_ANY))) {
            t->gpu = old;
            return FALSE;
        }
        *t->gpu = *old; /* the layout */
        memset(&t->gpu->texture_mem, 0, sizeof(t->gpu->texture_mem));
        if (!copy_memory(t, t->gpu_bytes, clear)) {
            FreeVec(t->gpu);
            t->gpu = old;
            t->rec = oldrec;
            return FALSE;
        }
    }
    for (l = 0; l < n; l++) {
        const UWORD *b = p->box[l];
        ULONG cb;
        if (!(p->behind & (1UL << l)) || (l && !consistent(f, l)))
            continue;
        if (f->rendered & (1UL << l)) {
            copy_level(t, old, l);
        } else if (!b[0] && !b[1] && b[2] == f->w[l] && b[3] == f->h[l]) {
            upload_level(t, 0, l);
        } else {
            cb = copy_bytes(level_class(f, l));
            store_box_from(t, 0, l, f->shadow[l] + ((ULONG)b[1] * f->w[l] + b[0]) * cb, (ULONG)f->w[l] * cb, b[0], b[1],
                           b[2] - b[0], b[3] - b[1]);
        }
    }
    /* the old one */
    if (keep && !best)
        best = AllocVec(sizeof(*best), MEMF_ANY);
    if (keep && best) {
        best->gpu = old;
        best->rec = oldrec;
        best->serial = t->used_serial;
        best->behind = 0;
        best->next = t->spares;
        t->spares = best;
        t->nspares++;
        if (!t->spare_share) {
            t->spare_share = sh;
            sh->spared[sh->nspared++] = t;
        }
    } else {
        if (best)
            FreeVec(best);
        if (old->texture_mem.hostptr)
            v3d_frame_defer_free(&user->v3d->frame, &old->texture_mem);
        FreeVec(old);
    }
    t->renamed_job = now;
    t->st_own = FALSE; /* its records: in the other copy's block */
    t->st_gen = 0;
    t->used_serial = 0;
    if (t->fbo_refs)
        ogles2_fbo_changed(); /* another address */
    ctx->n_renames++;
    if (!ts->warned_flush) {
        ts->warned_flush = TRUE;
        ogles2_log("texture %ld changed after a draw used it in the same frame: renamed "
                   "(logged once)", (ULONG)t->name);
    }
    return TRUE;
}

/* Before a box of face k's level l is written, by the CPU, into the RAM
 * copy and the GPU's (glTexSubImage*), nothing read. As before_change_ex,
 * but levels only the GPU has current stay so (its copy takes the box as
 * they are: no read-back; the caller leaves such a level's exact texels
 * alone), the records stay when the copy does, and a copy in use is renamed
 * from the texture's earlier ones where it can. */
static BOOL before_box(struct OGLES3Context *ctx, struct OGLES3TexState *ts, struct OGLES3Texture *t, int k, int l)
{
    struct OGLES3Context *m, *user;
    int cls = level_class(&t->f[k], l);
    if (!t->gpu || l >= t->gpu->num_levels || !consistent(&t->f[k], l) || (cls != CLASS_RGBA8 && cls != CLASS_FLOAT)) {
        return before_change_ex(ctx, ts, t, FALSE);
    }
    for (m = ctx->share->first; m; m = m->share_next)
        ogles2_fbo_texture_changing(m, t); /* a job drawing into it first */
    if (t->img_serial)
        image_writes_done(t);
    if (t->used_serial && (user = ogles2_job_user(ctx, t->used_serial)) != 0 && user->v3d &&
        !rename_copy(ctx, ts, t, user)) {
        return before_change_ex(ctx, ts, t, FALSE);
    }
    if (t->view) { /* the base level's, made again at its next draw */
        if (!before_change_ex(ctx, ts, t->view, TRUE)) {
            return FALSE;
        }
        free_view(t);
    }
    return TRUE;
}

static BOOL face_target(GLenum target)
{
    return target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z;
}

/* The bound texture an image call's target names, and the face (*k);
 * 0 with GL_INVALID_ENUM set for another target. A rectangle texture
 * (ARB_texture_rectangle) has level 0 only: GL_INVALID_VALUE otherwise. */
static struct OGLES3Texture *image_texture(struct OGLES3Context *ctx, struct OGLES3TexState *ts, GLenum target,
                                           GLint level, int *k)
{
    *k = 0;
    if (face_target(target)) {
        *k = (int)(target - GL_TEXTURE_CUBE_MAP_POSITIVE_X);
        return ts->unitcube[ts->active];
    }
    if (target == GL_TEXTURE_2D)
        return ts->unit2d[ts->active];
    if (target == GL_TEXTURE_RECTANGLE) {
        if (level != 0) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return 0;
        }
        return ts->unitrect[ts->active];
    }
    ogles2_error(ctx, GL_INVALID_ENUM);
    return 0;
}

/* ---- for framebuffer objects (fbo.c) ---- */

struct OGLES3Texture *ogles2_texture_get(struct OGLES3Context *ctx, GLuint name)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    return ts ? by_name(ts, name) : 0;
}

GLuint ogles2_texture_name(const struct OGLES3Texture *t)
{
    return t->name;
}

GLenum ogles2_texture_target(const struct OGLES3Texture *t)
{
    return t->target;
}

BOOL ogles2_texture_image(const struct OGLES3Texture *t, int k, int l, UWORD *w, UWORD *h,
                          GLenum *format, GLenum *type)
{
    const struct OGLES3Face *f;
    if (k < 0 || k >= t->nf || l < 0 || l >= MAX_LEVELS || !(t->f[k].defined & (1UL << l)))
        return FALSE; /* faces: a cube map's, a 2D array's layers, a 3D texture's slices */
    f = &t->f[k];
    *w = (UWORD)(f->w[l] >> MS_SHIFT(t)); /* a multisample texture's: its size as GL gives it */
    *h = (UWORD)(f->h[l] >> MS_SHIFT(t));
    *format = f->format[l];
    *type = f->type[l];
    return TRUE;
}

/* ---- colour render targets (docs/GLES3_PLAN.md stage B item 10) ----
 * Each output image format the tile buffer stores: its internal type and
 * bpp (Mesa's v3dX(get_internal_type_bpp_for_output_format): sRGB,
 * RGB10_A2 and the small floats are 16F in the tile buffer, R16F and RG16F
 * 64 bits), the kind of values it takes, its channels and bits, and the
 * pipe format and swizzle Mesa's fragment key names it by (this Mesa's
 * u_formats.h values; the swizzles of its v3dx_format_table.c). */
#define SWZ_XYZW 0
#define SWZ_XYZ1 1
#define SWZ_XY01 2
#define SWZ_X001 3
static const struct rt_desc {
    UBYTE type, bpp, kind, comps, swz, bits;
    UWORD pipe;
} rt_table[37] = {
    /* SRGB8ALPHA8 */ { V3D_INTERNAL_TYPE_16F, V3D_INTERNAL_BPP_64, OGLES3_RT_UNORM, 4, SWZ_XYZW, 8, 346 },
    /* SRGB */        { 0, 0, OGLES3_RT_NONE, 0, 0, 0, 0 },
    /* RGB10A2UI */   { V3D_INTERNAL_TYPE_16UI, V3D_INTERNAL_BPP_64, OGLES3_RT_UINT, 4, SWZ_XYZW, 10, 112 },
    /* RGB10A2 */     { V3D_INTERNAL_TYPE_16F, V3D_INTERNAL_BPP_64, OGLES3_RT_UNORM, 4, SWZ_XYZW, 10, 114 },
    /* ABGR1555 */    { V3D_INTERNAL_TYPE_8, V3D_INTERNAL_BPP_32, OGLES3_RT_UNORM, 4, SWZ_XYZW, 5, 301 },
    /* (masked) */    { 0, 0, OGLES3_RT_NONE, 0, 0, 0, 0 },
    /* ABGR4444 */    { V3D_INTERNAL_TYPE_8, V3D_INTERNAL_BPP_32, OGLES3_RT_UNORM, 4, SWZ_XYZW, 4, 307 },
    /* BGR565 */      { V3D_INTERNAL_TYPE_8, V3D_INTERNAL_BPP_32, OGLES3_RT_UNORM, 3, SWZ_XYZ1, 5, 309 },
    /* R11FG11FB10F */ { V3D_INTERNAL_TYPE_16F, V3D_INTERNAL_BPP_64, OGLES3_RT_F16, 3, SWZ_XYZ1, 11, 124 },
    /* RGBA32F */     { V3D_INTERNAL_TYPE_32F, V3D_INTERNAL_BPP_128, OGLES3_RT_F32, 4, SWZ_XYZW, 32, 24 },
    /* RG32F */       { V3D_INTERNAL_TYPE_32F, V3D_INTERNAL_BPP_64, OGLES3_RT_F32, 2, SWZ_XY01, 32, 22 },
    /* R32F */        { V3D_INTERNAL_TYPE_32F, V3D_INTERNAL_BPP_32, OGLES3_RT_F32, 1, SWZ_X001, 32, 21 },
    /* RGBA32I */     { V3D_INTERNAL_TYPE_32I, V3D_INTERNAL_BPP_128, OGLES3_RT_INT, 4, SWZ_XYZW, 32, 20 },
    /* RG32I */       { V3D_INTERNAL_TYPE_32I, V3D_INTERNAL_BPP_64, OGLES3_RT_INT, 2, SWZ_XY01, 32, 18 },
    /* R32I */        { V3D_INTERNAL_TYPE_32I, V3D_INTERNAL_BPP_32, OGLES3_RT_INT, 1, SWZ_X001, 32, 17 },
    /* RGBA32UI */    { V3D_INTERNAL_TYPE_32UI, V3D_INTERNAL_BPP_128, OGLES3_RT_UINT, 4, SWZ_XYZW, 32, 16 },
    /* RG32UI */      { V3D_INTERNAL_TYPE_32UI, V3D_INTERNAL_BPP_64, OGLES3_RT_UINT, 2, SWZ_XY01, 32, 14 },
    /* R32UI */       { V3D_INTERNAL_TYPE_32UI, V3D_INTERNAL_BPP_32, OGLES3_RT_UINT, 1, SWZ_X001, 32, 13 },
    /* RGBA16F */     { V3D_INTERNAL_TYPE_16F, V3D_INTERNAL_BPP_64, OGLES3_RT_F16, 4, SWZ_XYZW, 16, 56 },
    /* RG16F */       { V3D_INTERNAL_TYPE_16F, V3D_INTERNAL_BPP_64, OGLES3_RT_F16, 2, SWZ_XY01, 16, 54 },
    /* R16F */        { V3D_INTERNAL_TYPE_16F, V3D_INTERNAL_BPP_64, OGLES3_RT_F16, 1, SWZ_X001, 16, 53 },
    /* RGBA16I */     { V3D_INTERNAL_TYPE_16I, V3D_INTERNAL_BPP_64, OGLES3_RT_INT, 4, SWZ_XYZW, 16, 52 },
    /* RG16I */       { V3D_INTERNAL_TYPE_16I, V3D_INTERNAL_BPP_32, OGLES3_RT_INT, 2, SWZ_XY01, 16, 50 },
    /* R16I */        { V3D_INTERNAL_TYPE_16I, V3D_INTERNAL_BPP_32, OGLES3_RT_INT, 1, SWZ_X001, 16, 49 },
    /* RGBA16UI */    { V3D_INTERNAL_TYPE_16UI, V3D_INTERNAL_BPP_64, OGLES3_RT_UINT, 4, SWZ_XYZW, 16, 48 },
    /* RG16UI */      { V3D_INTERNAL_TYPE_16UI, V3D_INTERNAL_BPP_32, OGLES3_RT_UINT, 2, SWZ_XY01, 16, 46 },
    /* R16UI */       { V3D_INTERNAL_TYPE_16UI, V3D_INTERNAL_BPP_32, OGLES3_RT_UINT, 1, SWZ_X001, 16, 45 },
    /* RGBA8 */       { V3D_INTERNAL_TYPE_8, V3D_INTERNAL_BPP_32, OGLES3_RT_UNORM, 4, SWZ_XYZW, 8, 84 },
    /* RGB8 */        { 0, 0, OGLES3_RT_NONE, 0, 0, 0, 0 },
    /* RG8 */         { V3D_INTERNAL_TYPE_8, V3D_INTERNAL_BPP_32, OGLES3_RT_UNORM, 2, SWZ_XY01, 8, 82 },
    /* R8 */          { V3D_INTERNAL_TYPE_8, V3D_INTERNAL_BPP_32, OGLES3_RT_UNORM, 1, SWZ_X001, 8, 81 },
    /* RGBA8I */      { V3D_INTERNAL_TYPE_8I, V3D_INTERNAL_BPP_32, OGLES3_RT_INT, 4, SWZ_XYZW, 8, 80 },
    /* RG8I */        { V3D_INTERNAL_TYPE_8I, V3D_INTERNAL_BPP_32, OGLES3_RT_INT, 2, SWZ_XY01, 8, 78 },
    /* R8I */         { V3D_INTERNAL_TYPE_8I, V3D_INTERNAL_BPP_32, OGLES3_RT_INT, 1, SWZ_X001, 8, 77 },
    /* RGBA8UI */     { V3D_INTERNAL_TYPE_8UI, V3D_INTERNAL_BPP_32, OGLES3_RT_UINT, 4, SWZ_XYZW, 8, 76 },
    /* RG8UI */       { V3D_INTERNAL_TYPE_8UI, V3D_INTERNAL_BPP_32, OGLES3_RT_UINT, 2, SWZ_XY01, 8, 74 },
    /* R8UI */        { V3D_INTERNAL_TYPE_8UI, V3D_INTERNAL_BPP_32, OGLES3_RT_UINT, 1, SWZ_X001, 8, 73 },
};

/* The integer texture types' output formats (V3D_TEXTURE_DATA_FORMAT_R8I
 * to RGB10A2UI, in their order). */
static const UBYTE int_out[19] = {
    V3D_OUTPUT_IMAGE_FORMAT_R8I, V3D_OUTPUT_IMAGE_FORMAT_R8UI, V3D_OUTPUT_IMAGE_FORMAT_RG8I,
    V3D_OUTPUT_IMAGE_FORMAT_RG8UI, V3D_OUTPUT_IMAGE_FORMAT_RGBA8I, V3D_OUTPUT_IMAGE_FORMAT_RGBA8UI,
    V3D_OUTPUT_IMAGE_FORMAT_R16I, V3D_OUTPUT_IMAGE_FORMAT_R16UI, V3D_OUTPUT_IMAGE_FORMAT_RG16I,
    V3D_OUTPUT_IMAGE_FORMAT_RG16UI, V3D_OUTPUT_IMAGE_FORMAT_RGBA16I, V3D_OUTPUT_IMAGE_FORMAT_RGBA16UI,
    V3D_OUTPUT_IMAGE_FORMAT_R32I, V3D_OUTPUT_IMAGE_FORMAT_R32UI, V3D_OUTPUT_IMAGE_FORMAT_RG32I,
    V3D_OUTPUT_IMAGE_FORMAT_RG32UI, V3D_OUTPUT_IMAGE_FORMAT_RGBA32I, V3D_OUTPUT_IMAGE_FORMAT_RGBA32UI,
    V3D_OUTPUT_IMAGE_FORMAT_RGB10A2UI,
};

/* The output format the tile buffer stores level l of t in, or -1 if it is
 * not colour-renderable. GLES2's: RGB and RGBA bytes (BGRA_EXT is kept as
 * RGBA8, only its uploads swap: EXT_texture_format_BGRA8888), the 16-bit
 * packed ones and RGBA half floats (EXT_color_buffer_half_float names RGBA
 * only for textures, as dEQP checks). ES 3.0's (a texture given its images
 * in an ES3 context): R8, RG8, RGB10_A2, SRGB8_ALPHA8, the integer formats
 * but RGB, and with EXT_color_buffer_float the R, RG and RGBA half and
 * single floats and R11F_G11F_B10F. */
static int rt_out(const struct OGLES3Texture *t, const struct OGLES3Face *f, int l)
{
    GLenum fm = f->format[l], ty = f->type[l];
    BOOL es3 = t->es3_rules && (f->sized_given & (1UL << l)); /* ES 3.0 4.4.4: sized formats only */
    BOOL rg_ext = es3 || !t->es3_rules; /* GLES2: EXT_texture_rg's RED and RG bytes, sized or not */
    switch (t->hw_type) {
    case V3D_TEXTURE_DATA_FORMAT_RGBA8:
        if (ty != GL_UNSIGNED_BYTE || f->sized[l] == GL_SRGB8)
            return -1;
        if (f->sized[l] == GL_SRGB8_ALPHA8)
            return V3D_OUTPUT_IMAGE_FORMAT_SRGB8ALPHA8;
        return fm == GL_RGB || fm == GL_RGBA || fm == GL_BGRA_EXT ? V3D_OUTPUT_IMAGE_FORMAT_RGBA8 : -1;
    case V3D_TEXTURE_DATA_FORMAT_RGB565:
        return ty == GL_UNSIGNED_SHORT_5_6_5 && fm == GL_RGB ? V3D_OUTPUT_IMAGE_FORMAT_BGR565 : -1;
    case V3D_TEXTURE_DATA_FORMAT_RGBA4:
        return ty == GL_UNSIGNED_SHORT_4_4_4_4 ? V3D_OUTPUT_IMAGE_FORMAT_ABGR4444 : -1;
    case V3D_TEXTURE_DATA_FORMAT_RGB5A1:
        return ty == GL_UNSIGNED_SHORT_5_5_5_1 ? V3D_OUTPUT_IMAGE_FORMAT_ABGR1555 : -1;
    case V3D_TEXTURE_DATA_FORMAT_R8:
        return rg_ext && fm == GL_RED && ty == GL_UNSIGNED_BYTE ? V3D_OUTPUT_IMAGE_FORMAT_R8 : -1;
    case V3D_TEXTURE_DATA_FORMAT_RG8:
        return rg_ext && fm == GL_RG && ty == GL_UNSIGNED_BYTE ? V3D_OUTPUT_IMAGE_FORMAT_RG8 : -1;
    case V3D_TEXTURE_DATA_FORMAT_RGB10A2:
        return es3 ? V3D_OUTPUT_IMAGE_FORMAT_RGB10A2 : -1;
    case V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F:
        return es3 ? V3D_OUTPUT_IMAGE_FORMAT_R11FG11FB10F : -1;
    case V3D_TEXTURE_DATA_FORMAT_RGBA16F: /* RGB16F too, sized (EXT_color_buffer_half_float) */
        return fm == GL_RGBA || (es3 && fm == GL_RGB) ? V3D_OUTPUT_IMAGE_FORMAT_RGBA16F : -1;
    case V3D_TEXTURE_DATA_FORMAT_RG16F:
        return es3 && fm == GL_RG ? V3D_OUTPUT_IMAGE_FORMAT_RG16F : -1;
    case V3D_TEXTURE_DATA_FORMAT_R16F:
        return es3 && fm == GL_RED ? V3D_OUTPUT_IMAGE_FORMAT_R16F : -1;
    case V3D_TEXTURE_DATA_FORMAT_RGBA32F:
        return es3 && fm == GL_RGBA ? V3D_OUTPUT_IMAGE_FORMAT_RGBA32F : -1;
    case V3D_TEXTURE_DATA_FORMAT_RG32F:
        return es3 && fm == GL_RG ? V3D_OUTPUT_IMAGE_FORMAT_RG32F : -1;
    case V3D_TEXTURE_DATA_FORMAT_R32F:
        return es3 && fm == GL_RED ? V3D_OUTPUT_IMAGE_FORMAT_R32F : -1;
    default:
        if (int_type(t->hw_type) && fm != GL_RGB_INTEGER)
            return int_out[t->hw_type - V3D_TEXTURE_DATA_FORMAT_R8I];
        return -1;
    }
}

/* Level l of face k as a colour render target: its format as the tile
 * buffer, the store and the fragment key need it. The GPU copy is in level
 * 0's format, so the level must have level 0's format and type. FALSE: not
 * colour-renderable. */
BOOL ogles2_texture_rt(struct OGLES3Texture *t, int k, int l, struct OGLES3RtFormat *rf)
{
    static const UBYTE swz[4][4] = { { 0, 1, 2, 3 }, { 0, 1, 2, 5 }, { 0, 1, 4, 5 }, { 0, 4, 4, 5 } };
    const struct OGLES3Face *f, *f0 = &t->f[0];
    const struct rt_desc *e;
    int out;
    if (k < 0 || k >= t->nf)
        return FALSE;
    f = &t->f[k];
    if (l < 0 || l >= MAX_LEVELS || !(f->defined & (1UL << l)) || !(f0->defined & 1) ||
        f->format[l] != f0->format[0] || f->type[l] != f0->type[0] || f->sized[l] != f0->sized[0])
        return FALSE;
    if (!t->gpu)
        storage_of(t); /* the stored format, before its first upload (the GPU copy's is level 0's) */
    if ((out = rt_out(t, f, l)) < 0)
        return FALSE;
    e = &rt_table[out];
    rf->out = (UBYTE)out;
    rf->type = e->type;
    rf->bpp = e->bpp;
    rf->kind = e->kind;
    rf->clamp = e->kind == OGLES3_RT_INT || e->kind == OGLES3_RT_UINT ? V3D_RENDER_TARGET_CLAMP_INT
              : out == V3D_OUTPUT_IMAGE_FORMAT_SRGB8ALPHA8         ? V3D_RENDER_TARGET_CLAMP_NORM
                                                                   : V3D_RENDER_TARGET_CLAMP_NONE;
    rf->comps = e->comps;
    rf->bits = e->bits;
    rf->pipe = e->pipe;
    memcpy(rf->swz, swz[e->swz], 4);
    if (out == V3D_OUTPUT_IMAGE_FORMAT_RGBA8 && f->format[l] == GL_RGB) { /* Mesa's R8G8B8X8_UNORM */
        rf->comps = 3;
        rf->pipe = 293;
        memcpy(rf->swz, swz[SWZ_XYZ1], 4);
    }
    if (out == V3D_OUTPUT_IMAGE_FORMAT_RGBA16F && f->format[l] == GL_RGB) { /* Mesa's R16G16B16X16_FLOAT */
        rf->comps = 3;
        rf->pipe = 451;
        memcpy(rf->swz, swz[SWZ_XYZ1], 4);
    }
    rf->no_alpha = rf->comps < 4;
    return TRUE;
}

BOOL ogles2_texture_renderable(struct OGLES3Texture *t, int k, int l)
{
    struct OGLES3RtFormat rf;
    return ogles2_texture_rt(t, k, l, &rf);
}

/* EXT_geometry_shader: level l of t as a layered attachment (fbo.c): its
 * layers (a cube map's six faces, an array's layers, a cube map array's
 * layer-faces, a 3D texture's slices at l) and, with a GPU copy, the bytes
 * from one layer's image to the next in it (face_gpu's steps); 0: not a
 * layered target. */
int ogles2_texture_layers(const struct OGLES3Texture *t, int l, ULONG *stride)
{
    if (stride)
        *stride = 0;
    if ((t->target != GL_TEXTURE_CUBE_MAP && !layered(t)) || l < 0 || l >= MAX_LEVELS)
        return 0;
    if (stride && t->gpu && l < t->gpu->num_levels)
        *stride = t->target == GL_TEXTURE_3D ? (ULONG)t->gpu->levels[l].padded_h * t->gpu->levels[l].stride
                                              : t->face_stride;
    return faces_at(t, l);
}

BOOL ogles2_texture_surface(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, int l,
                            struct OGLES3Surface *s)
{
    const V3DTexture *g;
    struct OGLES3RtFormat rf;
    ULONG cpp;
    if (!ogles2_texture_rt(t, k, l, &rf))
        return FALSE;
    if ((!t->gpu || l >= t->gpu->num_levels) && !upload_all(t))
        return FALSE;
    if (!(g = t->gpu) || l >= g->num_levels)
        return FALSE; /* not in the chain (a level of another size), or a cube map not complete */
    cpp = t->cpp;
    {
        /* face k: a cube map's face or a 2D array's layer a face stride on,
         * a 3D texture's slice within its level (face_gpu) */
        V3DTexture tmp;
        const V3DTexture *gk = face_gpu(t, k, l, &tmp);
        s->addr = V3D_ALIGN_UP((v3d_uintptr)gk->texture_mem.hostptr, 256) + gk->levels[l].offset;
    }
    s->bytes = g->levels[l].stride * g->levels[l].padded_h;
    s->mem_format = g->levels[l].tiling_format;
    s->format = rf.out;
    s->cpp = (UBYTE)cpp;
    s->force_alpha1 = t->f[k].format[l] == GL_RGB;
    s->ub = s->mem_format == V3D_MEMORY_FORMAT_UIF_NO_XOR || s->mem_format == V3D_MEMORY_FORMAT_UIF_XOR
                ? g->levels[l].padded_h / (2 * v3d_utile_height((int)cpp))
                : 0;
    (void)ctx;
    return TRUE;
}

/* OES_depth_texture: level l of a 2D texture is a depth image (ES 3.0's
 * cube maps and 2D arrays, ES 3.1's multisample textures and the cube map
 * and multisample arrays too: each face or layer one, fbo.c); its depth
 * bits (16, 24, or ES 3.0's 32 of a float) and whether it holds stencil
 * too (DEPTH_STENCIL_OES; DEPTH32F_STENCIL8's in an image of its own,
 * ogles2_texture_s8_surface). Face 0's format: a cube map's others are
 * checked where one is attached. */
BOOL ogles2_texture_depth(const struct OGLES3Texture *t, int l, UBYTE *bits, BOOL *stencil)
{
    const struct OGLES3Face *f = &t->f[0];
    int c;
    if ((t->target != GL_TEXTURE_2D && t->target != GL_TEXTURE_2D_MULTISAMPLE && t->target != GL_TEXTURE_CUBE_MAP &&
         !layered(t)) ||
        t->target == GL_TEXTURE_3D || l < 0 || l >= MAX_LEVELS || !(f->defined & (1UL << l)))
        return FALSE;
    c = level_class(f, l);
    if (c != CLASS_DEPTH16 && c != CLASS_DEPTH24)
        return FALSE;
    *bits = c == CLASS_DEPTH16 ? 16 : f->type[l] == GL_FLOAT || f->type[l] == GL_FLOAT_32_UNSIGNED_INT_24_8_REV ? 32 : 24;
    *stencil = f->format[l] == GL_DEPTH_STENCIL_OES;
    return TRUE;
}

/* A depth texture's level as a job's depth (and stencil) image, its GPU
 * storage made first: the tile buffer stores into the level's own layout
 * as D16 or D24S8, which the TMU then samples as DEPTH_COMP16 or
 * DEPTH24_X8 (Mesa's depth textures). FALSE: none. */
BOOL ogles2_texture_zs_surface(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, int l,
                               struct OGLES3Surface *s)
{
    const V3DTexture *g;
    UBYTE bits;
    BOOL st;
    (void)ctx;
    /* face or layer k (a cube map's face defined as face 0, in level 0's
     * format: the GPU copy is in it) */
    if (!ogles2_texture_depth(t, l, &bits, &st) || !consistent(&t->f[0], l) || k < 0 || k >= faces_at(t, l) ||
        (t->target == GL_TEXTURE_CUBE_MAP &&
         (!(t->f[k].defined & (1UL << l)) || t->f[k].format[l] != t->f[0].format[l] ||
          t->f[k].type[l] != t->f[0].type[l])))
        return FALSE;
    if ((!t->gpu || l >= t->gpu->num_levels) && !upload_all(t))
        return FALSE;
    if (!(g = t->gpu) || l >= g->num_levels)
        return FALSE;
    {
        V3DTexture tmp;
        const V3DTexture *gk = face_gpu(t, k, l, &tmp); /* a face stride on (fbo.c's layered images: the same) */
        s->addr = V3D_ALIGN_UP((v3d_uintptr)gk->texture_mem.hostptr, 256) + gk->levels[l].offset;
    }
    s->bytes = g->levels[l].stride * g->levels[l].padded_h;
    s->mem_format = g->levels[l].tiling_format;
    s->format = bits == 16 ? V3D_OUTPUT_IMAGE_FORMAT_D16 : bits == 32 ? V3D_OUTPUT_IMAGE_FORMAT_D32F
                                                         : V3D_OUTPUT_IMAGE_FORMAT_D24S8;
    s->cpp = t->cpp;
    s->force_alpha1 = FALSE;
    s->ub = s->mem_format == V3D_MEMORY_FORMAT_UIF_NO_XOR || s->mem_format == V3D_MEMORY_FORMAT_UIF_XOR
                ? g->levels[l].padded_h / (2 * v3d_utile_height((int)t->cpp))
                : 0;
    return TRUE;
}

/* DEPTH32F_STENCIL8's level l: its stencil as a job's S8 image (face or
 * layer k, p->bytes[l] apart: a layered attachment steps by them; the TMU
 * samples every face's, a layer each), made at the first use and
 * again when the level's size changed, and filled from the faces' stencil
 * copies (zeros without one) when made and when given since (the
 * callers of keep_stencil dealt with the jobs that use the texture first).
 * FALSE: none, or no memory. */
BOOL ogles2_texture_s8_surface(struct OGLES3Context *ctx, struct OGLES3Texture *t, int kk, int l,
                               struct OGLES3Surface *s)
{
    const struct OGLES3Face *f = &t->f[0];
    struct OGLES3S8 *p;
    int n, k;
    if (l < 0 || l >= MAX_LEVELS || !(f->defined & (1UL << l)) ||
        !((f->format[l] == GL_DEPTH_STENCIL_OES && f->type[l] == GL_FLOAT_32_UNSIGNED_INT_24_8_REV) ||
          f->format[l] == GL_STENCIL_INDEX)) /* OES_texture_stencil8's: its texels */
        return FALSE;
    n = faces_at(t, l);
    if (kk < 0 || kk >= n)
        return FALSE;
    if (!t->s8 && !(t->s8 = AllocVec(sizeof(*t->s8), MEMF_ANY | MEMF_CLEAR)))
        return FALSE;
    p = t->s8;
    if (p->mem[l].hostptr && (p->w[l] != f->w[l] || p->h[l] != f->h[l] || p->n[l] != n)) {
        ogles2_job_finish(ctx); /* a running render may still use it */
        v3d_mem_free(ogles2_device(), &p->mem[l]);
        memset(&p->mem[l], 0, sizeof(p->mem[l]));
    }
    if (!p->mem[l].hostptr) {
        if (!ogles2_fbo_zs_alloc(f->w[l], f->h[l], 1, (ULONG)n, &p->mem[l], &p->base[l], &p->ub[l], &p->bytes[l]))
            return FALSE;
        p->w[l] = f->w[l];
        p->h[l] = f->h[l];
        p->n[l] = (UWORD)n;
        p->stale |= 1UL << l;
    }
    if (p->stale & (1UL << l)) {
        ULONG ph = p->ub[l] * 2 * v3d_utile_height(1); /* ogles2_fbo_zs_alloc's padding */
        v3d_texture_box box;
        box.x = box.y = box.z = 0;
        box.width = f->w[l];
        box.height = f->h[l];
        box.depth = 1;
        for (k = 0; k < n; k++) {
            UBYTE *layer = (UBYTE *)p->base[l] + (ULONG)k * p->bytes[l];
            if (t->f[k].stencil[l])
                v3d_store_tiled_image(layer, p->bytes[l] / ph, t->f[k].stencil[l], f->w[l],
                                      V3D_MEMORY_FORMAT_UIF_NO_XOR, 1, ph, &box);
            else
                memset(layer, 0, p->bytes[l]);
        }
        p->stale &= ~(1UL << l);
    }
    s->addr = p->base[l] + (ULONG)kk * p->bytes[l];
    s->ub = p->ub[l];
    s->bytes = p->bytes[l];
    s->cpp = 1;
    s->mem_format = V3D_MEMORY_FORMAT_UIF_NO_XOR;
    s->format = V3D_OUTPUT_IMAGE_FORMAT_S8;
    s->force_alpha1 = FALSE;
    return TRUE;
}

/* ES 3.1's stencil texturing: a depth and stencil texture sampled with
 * GL_DEPTH_STENCIL_TEXTURE_MODE GL_STENCIL_INDEX reads its stencil indices
 * as unsigned integers (s, 0, 0, 1), nearest. */
static BOOL stencil_sampled(const struct OGLES3Texture *t)
{
    return (t->ds_mode == GL_STENCIL_INDEX && t->f[0].format[0] == GL_DEPTH_STENCIL_OES) ||
           t->f[0].format[0] == GL_STENCIL_INDEX; /* OES_texture_stencil8: always */
}

/* OES_texture_stencil8: level l of t is a stencil image (fbo.c: a
 * stencil attachment of its own, its S8 image; of a cube map or an array
 * each face or layer one). */
BOOL ogles2_texture_stencil8(const struct OGLES3Texture *t, int l)
{
    return (t->target == GL_TEXTURE_2D || t->target == GL_TEXTURE_CUBE_MAP ||
            (layered(t) && t->target != GL_TEXTURE_3D)) &&
           l >= 0 && l < MAX_LEVELS && (t->f[0].defined & (1UL << l)) && t->f[0].format[l] == GL_STENCIL_INDEX;
}

/* draw.c: unit `unit`'s texture of that kind returns 32 bits (by its level
 * 0's format; an incomplete one samples the RGBA8 fallback, which the
 * 32-bit variants read correctly too). */
BOOL ogles2_texture_wide(struct OGLES3Context *ctx, int unit, int kind)
{
    struct OGLES3TexState *ts = ctx->tex;
    const struct OGLES3Texture *t;
    int b;
    if (!ts || kind == OGLES3_TEX_NONE)
        return FALSE;
    t = unit_texture(ts, kind, unit);
    if (t->target == GL_TEXTURE_BUFFER_OES) { /* 32-bit components return 32 bits */
        const struct tbo_fmt *tf = tbo_fmt_of(t->tbo_format);
        return tf && tf->cs == 4 && tbo_texels(t);
    }
    /* A depth comparison returns 16 bits (Mesa's v3d_get_tex_return_size). */
    if ((ts->unitsmp[unit] ? &ts->unitsmp[unit]->s : &t->s)->compare_mode == GL_COMPARE_REF_TO_TEXTURE)
        return FALSE;
    if (stencil_sampled(t)) /* 8-bit integers (Mesa's S8X24_UINT: 16-bit returns) */
        return FALSE;
    b = chain_base(t); /* its view's level 0 */
    return (t->f[0].defined & (1UL << b)) && level_wide(&t->f[0], b);
}

void ogles2_texture_rendered(struct OGLES3Texture *t, int k, int l)
{
    if (k >= t->nf)
        return;
    if (t->f[k].raw[l]) { /* the GPU's copy holds the texels now (its base level's view shared them) */
        if (t->view && l >= t->view_base && k < t->view->nf)
            t->view->f[k].raw[l - t->view_base] = 0;
        FreeVec(t->f[k].raw[l]);
        t->f[k].raw[l] = 0;
    }
    t->f[k].stale &= ~(1UL << l); /* read back whole from the GPU's (sync) */
    t->f[k].rendered |= 1UL << l;
    if (t->spares)
        spares_behind(t, l, 0, 0, t->f[k].w[l], t->f[k].h[l]);
    t->f[k].blank &= ~(1UL << l);
}

/* A half-float level read as RGBA bytes (glReadPixels' RGBA/UNSIGNED_BYTE):
 * each value clamped to [0,1] and rounded, as GLES 2.0 4.3.1 converts a
 * colour for an unsigned normalized type. */
static UBYTE float_byte(GLfloat v)
{
    return v <= 0.0f ? 0 : v >= 1.0f ? 255 : (UBYTE)(v * 255.0f + 0.5f);
}

/* A box of a FLOAT-class level as its 16-byte texels (floats, or ES 3.0's
 * integer words), `stride` bytes a row: from the GPU's copy, else (a
 * state-only context) the RAM copy. */
static BOOL read_box16(struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h, UBYTE *box,
                       ULONG stride)
{
    const struct OGLES3Face *f = &t->f[k];
    int j;
    if (level_class(f, l) != CLASS_FLOAT)
        return FALSE;
    if (load_box(t, k, l, x, y, w, h, box, stride))
        return TRUE;
    if (!f->shadow[l])
        return FALSE;
    fresh_level(&t->f[k], l);
    for (j = 0; j < h; j++)
        memcpy(box + (ULONG)j * stride, f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * 16, (ULONG)w * 16);
    return TRUE;
}

/* A float level read as RGBA bytes (glReadPixels' RGBA/UNSIGNED_BYTE of a
 * half-float, RGB10_A2 or sRGB target): each value clamped to [0,1] and
 * rounded, as GLES 2.0 4.3.1 converts a colour for an unsigned normalized
 * type. */
static BOOL read_float(struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h, UBYTE *rgba,
                       ULONG stride)
{
    const struct OGLES3Face *f = &t->f[k];
    ULONG row = (ULONG)w * 16, i;
    GLfloat *box = AllocVec(row * h + 4, MEMF_ANY);
    int j;
    if (!box)
        return FALSE;
    if (!read_box16(t, k, l, x, y, w, h, (UBYTE *)box, row)) {
        FreeVec(box);
        return FALSE;
    }
    for (j = 0; j < h; j++) {
        const GLfloat *s = (const GLfloat *)((UBYTE *)box + (ULONG)j * row);
        UBYTE *d = rgba + (ULONG)j * stride;
        for (i = 0; i < (ULONG)w * 4; i++)
            d[i] = float_byte(s[i]);
        if (f->format[l] == GL_RGB) /* the stored alpha is the shader's: an RGB image reads 1 */
            for (i = 3; i < (ULONG)w * 4; i += 4)
                d[i] = 255;
    }
    FreeVec(box);
    return TRUE;
}

/* Keep the tiled image across draws. A single pitch-linear staging allocation
 * serves every pending level; the card completes each upload before reuse. */
static GLenum mipSampler(struct OGLES3Context *ctx, struct OGLES3Texture *t, int first, int last,
                         struct NvidiaSampler2D *sampler)
{
    struct OGLES3Face *f = &t->f[0];
    struct NvidiaMipSample *mip = &t->nvidia_mip;
    if (!nvidiaHasMipInterface(ctx->nvidia.card))
        return GL_INVALID_OPERATION;
    if (mip->image && (mip->board != ctx->nvidia.board || mip->first != first || mip->last != last) &&
        !finishNvidiaTexture(t))
        return GL_INVALID_OPERATION;
    if (!prepareNvidiaMipSample(SysBase, &ctx->nvidia, mip, f->w[first], f->h[first], first, last))
        return GL_OUT_OF_MEMORY;

    sampler->rgba = mip->image->rgba;
    sampler->pitch = mip->image->pitch;
    if (!t->nvidia_images && mip->uploaded == (1UL << (last - first + 1)) - 1)
        return GL_NO_ERROR;

    APTR allocation = NULL, stage = NULL;
    GLenum result = GL_NO_ERROR;
    for (int l = first; l <= last; ++l) {
        ULONG bit = 1UL << (l - first);
        struct NvidiaImage *image = findNvidiaImage(t->nvidia_images, 0, l);
        if ((mip->uploaded & bit) && (!image || image->target.mip_current))
            continue;
        UWORD w = f->w[l], h = f->h[l];
        ULONG pitch = ((ULONG)w * 4 + 63) & ~63UL;
        if (!stage && !allocateNvidiaPlane(&ctx->nvidia, w, h, 4, &allocation, &stage)) {
            result = GL_OUT_OF_MEMORY;
            break;
        }
        if (image) {
            if (!readNvidiaImage(image, 0, 0, w, h, stage, pitch)) {
                result = GL_INVALID_OPERATION;
                break;
            }
        } else if (f->shadow[l]) {
            for (unsigned y = 0; y < h; ++y)
                CopyMem(f->shadow[l] + (ULONG)y * w * 4, (UBYTE *)stage + (ULONG)y * pitch, (ULONG)w * 4);
        } else {
            result = GL_INVALID_OPERATION;
            break;
        }
        if (!finishNvidiaTexture(t) || !nvidiaUploadMipLevel(mip->card, mip->image, l - first, stage, pitch)) {
            result = GL_INVALID_OPERATION;
            break;
        }
        mip->uploaded |= bit;
        if (image)
            image->target.mip_current = TRUE;
    }
    if (allocation)
        freeNvidiaPlane(&ctx->nvidia, allocation);
    return result;
}

static BOOL isS3TC(GLenum format)
{
    return format >= GL_COMPRESSED_RGB_S3TC_DXT1_EXT && format <= GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
}

static LONG createRTGImage(struct OGLES3RTGDraw *owner, struct OGLES3Texture *t, int first, int last,
    struct OGLES3RTGImage **result)
{
    static const UBYTE black[] = {0, 0, 0, 255};
    const struct OGLES3Face *face = &t->f[0];
    ULONG w = first < 0 ? 1 : face->w[first];
    ULONG h = first < 0 ? 1 : face->h[first];
    unsigned count = faces(t);
    GLenum format = first >= 0 && isS3TC(face->format[first]) ? face->format[first] : GL_RGBA8_OES;
    if (first >= 0 && level_class(face, first) == CLASS_DEPTH16) {
        if (!(owner->caps.features & RTG3D_CAP_DEPTH16_IMAGE) || t->target != GL_TEXTURE_2D || first || last) {
            return RTG3D_UNSUPPORTED;
        }
        format = GL_DEPTH_COMPONENT16;
    }

    ULONG block = dxt_block_bytes(format);
    if (block && !(owner->caps.features & RTG3D_CAP_S3TC)) {
        return RTG3D_UNSUPPORTED;
    }

    struct RTG3DResourceInfo info = {.size = sizeof(info), .kind = count == 6 ? RTG3D_CUBE_MAP : RTG3D_IMAGE,
        .format = format, .levels = last - first + 1, .width = w, .height = h,
        .byteSize = block ? bdiv(w, 4) * bdiv(h, 4) * block : w * h * 4};
    struct OGLES3RTGImage *image = AllocVec(sizeof(*image), MEMF_ANY);
    if (!image)
        return RTG3D_NO_MEMORY;

    struct RTG3DBinding *bind = &owner->binding;
    LONG rc;
    if (format == GL_DEPTH_COMPONENT16 && t->es3_rules) {
        struct RTG3DDepthImageInfo depth = {.image = info, .redOnly = TRUE};
        depth.image.size = sizeof(depth);
        rc = bind->operations->createResource(bind->context, &depth.image, &image->handle);
    } else {
        rc = bind->operations->createResource(bind->context, &info, &image->handle);
    }
    if (rc != RTG3D_OK) {
        FreeVec(image);
        return rc;
    }

    for (unsigned k = 0; k < count && rc == RTG3D_OK; ++k) {
        face = &t->f[k];
        for (int l = first; l <= last && rc == RTG3D_OK; ++l) {
            w = l < 0 ? 1 : face->w[l];
            h = l < 0 ? 1 : face->h[l];
            ULONG pitch = block ? bdiv(w, 4) * block : w * 4;
            struct RTG3DTransfer transfer = {.size = sizeof(transfer), .resource = image->handle,
                .offset = k, .level = l - first, .width = w, .height = h,
                .rowBytes = pitch, .byteCount = pitch * (block ? bdiv(h, 4) : h),
                .data = l < 0 ? (APTR)black : face->shadow[l]};
            rc = bind->operations->upload(bind->context, &transfer);
        }
    }
    if (rc != RTG3D_OK) {
        bind->operations->destroyResource(bind->context, image->handle);
        FreeVec(image);
        return rc;
    }

    image->texture = t;
    image->owner = owner;
    image->first = first;
    image->last = last;
    image->gpuModified = FALSE;
    image->nextTexture = t->rtgImages;
    image->nextOwner = owner->images;
    t->rtgImages = image;
    owner->images = image;
    *result = image;
    return RTG3D_OK;
}

BOOL ogles2_rtg_renderable_texture(const struct OGLES3Texture *t)
{
    const struct OGLES3Face *face = &t->f[0];
    GLenum format = face->ifmt[0] ? face->ifmt[0] : face->format[0];
    return t->target == GL_TEXTURE_2D && (face->defined & 1) && face->w[0] && face->h[0] &&
        face->shadow[0] && face->format[0] == GL_RGBA && face->type[0] == GL_UNSIGNED_BYTE &&
        (format == GL_RGBA8 || format == GL_RGBA);
}

static struct OGLES3RTGImage *findRTGImage(struct OGLES3Texture *texture, struct OGLES3RTGDraw *owner)
{
    struct OGLES3RTGImage *image = texture->rtgImages;
    while (image && image->owner != owner)
        image = image->nextTexture;
    return image;
}

LONG ogles2_rtg_attachment_image(struct OGLES3RTGDraw *owner, struct OGLES3Texture *texture, RTG3DHandle *handle)
{
    struct OGLES3RTGImage *image = findRTGImage(texture, owner);
    if (image && (image->first != 0 || image->last != 0)) {
        if (!syncRTGImage(image))
            return RTG3D_DEVICE_LOST;
        releaseRTGImage(image);
        image = NULL;
    }
    if (!image) {
        LONG status = createRTGImage(owner, texture, 0, 0, &image);
        if (status != RTG3D_OK)
            return status;
    }
    *handle = image->handle;
    return RTG3D_OK;
}

void ogles2_rtg_attachment_written(struct OGLES3RTGDraw *owner, struct OGLES3Texture *texture)
{
    struct OGLES3RTGImage *image = findRTGImage(texture, owner);
    image->gpuModified = TRUE;
    texture->f[0].blank &= ~1UL;
}

static BOOL completeCube(const struct OGLES3Texture *t, int first, int last)
{
    const struct OGLES3Face *base = &t->f[0];
    if (base->w[first] != base->h[first]) {
        return FALSE;
    }

    for (unsigned k = 1; k < 6; ++k) {
        const struct OGLES3Face *f = &t->f[k];
        for (int l = first; l <= last; ++l) {
            if (!(f->defined & (1UL << l)) || f->w[l] != base->w[l] || f->h[l] != base->h[l] ||
                f->format[l] != base->format[l] || level_class(f, l) != level_class(base, l) ||
                f->sized[l] != base->sized[l]) {
                return FALSE;
            }
        }
    }
    return TRUE;
}

LONG ogles2_rtg_sampler(struct OGLES3Context *ctx, unsigned unit, BOOL cube, struct RTG3DTextureBinding *sampler)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    if (!ts)
        return RTG3D_NO_MEMORY;
    if (unit >= OGLES3_MAX_TEXTURE_UNITS)
        return RTG3D_INVALID;

    if (cube && !(ctx->rtg_draw->caps.features & RTG3D_CAP_CUBE_MAP)) {
        return RTG3D_UNSUPPORTED;
    }

    struct OGLES3Texture *t = cube ? ts->unitcube[unit] : ts->unit2d[unit];
    const struct OGLES3SamplerParams *sp = ts->unitsmp[unit] ? &ts->unitsmp[unit]->s : &t->s;
    GLenum min = sp->min_filter, mag = sp->mag_filter;
    GLenum wrap_s = sp->wrap_s, wrap_t = sp->wrap_t;
    struct OGLES3Face *f = &t->f[0];
    int b = t->base_level;
    if (t->immutable_levels && b >= t->immutable_levels)
        b = t->immutable_levels - 1;
    BOOL valid = b >= 0 && b < MAX_LEVELS && (f->defined & (1UL << b)) && f->w[b] && f->h[b];
    int e = b;
    if (valid && mipmapped(min)) {
        e = b + level_count(f->w[b], f->h[b]) - 1;
        if (e > t->max_level)
            e = t->max_level;
        if (t->immutable_levels && e >= t->immutable_levels)
            e = t->immutable_levels - 1;
        if (t->immutable_levels && e < b)
            e = b;
        valid = e >= b;
        unsigned w = f->w[b], h = f->h[b];
        for (int l = b + 1; valid && l <= e; ++l) {
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
            valid = l < MAX_LEVELS && (f->defined & (1UL << l)) && f->w[l] == w && f->h[l] == h &&
                f->format[l] == f->format[b] && level_class(f, l) == level_class(f, b) && f->sized[l] == f->sized[b];
        }
    }

    if (!valid || (cube && !completeCube(t, b, e))) {
        t = cube ? &ts->fallbackCube : &ts->fallback;
        b = e = -1;
        min = mag = GL_NEAREST;
        wrap_s = wrap_t = GL_CLAMP_TO_EDGE;
    } else {
        BOOL depth = !cube && !b && !e && level_class(f, b) == CLASS_DEPTH16;
        if ((!depth && level_class(f, b) != CLASS_RGBA8 && !isS3TC(f->format[b])) || !f->shadow[b] ||
            (wrap_s != GL_REPEAT && wrap_s != GL_MIRRORED_REPEAT && wrap_s != GL_CLAMP_TO_EDGE) ||
            (wrap_t != GL_REPEAT && wrap_t != GL_MIRRORED_REPEAT && wrap_t != GL_CLAMP_TO_EDGE) ||
            sp->max_aniso > 1.0f || t->lod_bias != 0.0f || sp->compare_mode != GL_NONE ||
            sp->min_lod != -1000.0f || sp->max_lod != 1000.0f ||
            t->gl_swizzle[0] != GL_RED || t->gl_swizzle[1] != GL_GREEN ||
            t->gl_swizzle[2] != GL_BLUE || t->gl_swizzle[3] != GL_ALPHA ||
            f->sized[b] == GL_SRGB8 || f->sized[b] == GL_SRGB8_ALPHA8 || int_components(f->format[b]))
            return RTG3D_UNSUPPORTED;
        for (int k = 0; k < faces(t); ++k) {
            const struct OGLES3Face *face = &t->f[k];
            for (int level = b; level <= e; ++level) {
                if (!face->shadow[level] || (face->rendered & (1UL << level))) {
                    return RTG3D_UNSUPPORTED;
                }
            }
        }
        if (b == e && mipmapped(min)) {
            min = min == GL_NEAREST_MIPMAP_NEAREST || min == GL_NEAREST_MIPMAP_LINEAR ? GL_NEAREST : GL_LINEAR;
        }
    }

    struct OGLES3RTGDraw *owner = ctx->rtg_draw;
    struct OGLES3RTGImage *image = findRTGImage(t, owner);
    if (image && (image->first != b || image->last != e)) {
        if (!syncRTGImage(image))
            return RTG3D_DEVICE_LOST;
        releaseRTGImage(image);
        image = NULL;
    }
    if (!image) {
        LONG rc = createRTGImage(owner, t, b, e, &image);
        if (rc != RTG3D_OK) {
            return rc;
        }
    }

    *sampler = (struct RTG3DTextureBinding){image->handle, unit, min, mag, wrap_s, wrap_t};
    return RTG3D_OK;
}

/* A pitch-linear RGBA8 sampler in board memory. Ordinary texture images
 * remain there until redefinition. A rendered attachment refreshes the
 * snapshot only after its color changes. */
GLenum ogles2_nvidia_sampler(struct OGLES3Context *ctx, unsigned unit, struct NvidiaSampler2D *sampler)
{
    static const UBYTE black[4] = {0, 0, 0, 255};
    struct OGLES3TexState *ts = ts_get(ctx);
    if (!ts)
        return GL_OUT_OF_MEMORY;
    if (unit >= OGLES3_MAX_TEXTURE_UNITS)
        return GL_INVALID_OPERATION;

    struct OGLES3Texture *t = ts->unit2d[unit];
    const struct OGLES3SamplerParams *sp = ts->unitsmp[unit] ? &ts->unitsmp[unit]->s : &t->s;
    GLenum min = sp->min_filter, mag = sp->mag_filter;
    GLenum wrap_s = sp->wrap_s, wrap_t = sp->wrap_t;
    struct OGLES3Face *f = &t->f[0];
    int b = t->base_level;
    if (t->immutable_levels && b >= t->immutable_levels)
        b = t->immutable_levels - 1;
    BOOL valid = b >= 0 && b < MAX_LEVELS && (f->defined & (1UL << b)) && f->w[b] && f->h[b];
    int e = b;
    if (valid && mipmapped(min)) {
        e = b + level_count(f->w[b], f->h[b]) - 1;
        if (e > t->max_level)
            e = t->max_level;
        if (t->immutable_levels && e >= t->immutable_levels)
            e = t->immutable_levels - 1;
        if (t->immutable_levels && e < b)
            e = b;
        valid = e >= b;
        unsigned w = f->w[b], h = f->h[b];
        for (int l = b + 1; valid && l <= e; ++l) {
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
            valid = l < MAX_LEVELS && (f->defined & (1UL << l)) && f->w[l] == w && f->h[l] == h &&
                f->format[l] == f->format[b] && level_class(f, l) == level_class(f, b) && f->sized[l] == f->sized[b];
        }
    }

    UWORD w = 1, h = 1;
    struct NvidiaImage *image = NULL;
    const UBYTE *pixels = black;
    if (!valid) {
        t = &ts->fallback;
        b = 0;
        min = mag = GL_NEAREST;
        wrap_s = wrap_t = GL_CLAMP_TO_EDGE;
    } else {
        if (level_class(f, b) != CLASS_RGBA8 || !f->shadow[b] ||
            (wrap_s != GL_REPEAT && wrap_s != GL_MIRRORED_REPEAT && wrap_s != GL_CLAMP_TO_EDGE) ||
            (wrap_t != GL_REPEAT && wrap_t != GL_MIRRORED_REPEAT && wrap_t != GL_CLAMP_TO_EDGE) ||
            sp->max_aniso > 1.0f || t->lod_bias != 0.0f || sp->compare_mode != GL_NONE ||
            sp->min_lod != -1000.0f || sp->max_lod != 1000.0f ||
            t->gl_swizzle[0] != GL_RED || t->gl_swizzle[1] != GL_GREEN ||
            t->gl_swizzle[2] != GL_BLUE || t->gl_swizzle[3] != GL_ALPHA ||
            f->sized[b] == GL_SRGB8 || f->sized[b] == GL_SRGB8_ALPHA8 || int_components(f->format[b]))
            return GL_INVALID_OPERATION;
        if (b != e) {
            *sampler = (struct NvidiaSampler2D){.width = f->w[b], .height = f->h[b],
                .wrap_s = wrap_s, .wrap_t = wrap_t, .min_filter = min, .mag_filter = mag};
            t->nvidia_share = ctx->share;
            return mipSampler(ctx, t, b, e, sampler);
        }
        if (mipmapped(min))
            min = min == GL_NEAREST_MIPMAP_NEAREST || min == GL_NEAREST_MIPMAP_LINEAR ? GL_NEAREST : GL_LINEAR;
        w = f->w[b];
        h = f->h[b];
        pixels = f->shadow[b];
        image = findNvidiaImage(t->nvidia_images, 0, b);
    }

    if (t->nvidia_sample && (t->nvidia_sample->level != b || t->nvidia_sample->owner.board != ctx->nvidia.board)) {
        if (!finishNvidiaTexture(t))
            return GL_INVALID_OPERATION;
        freeNvidiaSample(SysBase, &t->nvidia_sample);
    }

    BOOL upload = !t->nvidia_sample;
    if (upload && !(t->nvidia_sample = newNvidiaSample(SysBase, &ctx->nvidia, w, h, b)))
        return GL_OUT_OF_MEMORY;

    ULONG pitch = ((ULONG)w * 4 + 63) & ~63UL;
    UBYTE *dst = t->nvidia_sample->pixels;
    if (image && (upload || !image->target.sample_current)) {
        if (!finishNvidiaTexture(t) || !readNvidiaImage(image, 0, 0, w, h, dst, pitch))
            return GL_INVALID_OPERATION;
        image->target.sample_current = TRUE;
    } else if (upload) {
        for (unsigned y = 0; y < h; ++y)
            CopyMem((APTR)(pixels + (ULONG)y * w * 4), dst + y * pitch, (ULONG)w * 4);
    }

    t->nvidia_share = ctx->share;
    *sampler = (struct NvidiaSampler2D){.rgba = dst, .pitch = pitch, .width = w, .height = h,
        .wrap_s = wrap_s, .wrap_t = wrap_t, .min_filter = min, .mag_filter = mag};
    return GL_NO_ERROR;
}

BOOL ogles2_texture_nvidia_renderable(struct OGLES3Texture *t, unsigned face, unsigned level)
{
    if (face >= t->nf || level >= MAX_LEVELS)
        return FALSE;
    struct OGLES3Face *f = &t->f[face];
    if (!(f->defined & (1UL << level)) || f->format[level] != GL_RGBA ||
        f->type[level] != GL_UNSIGNED_BYTE || !f->shadow[level] || t->samples ||
        (f->sized[level] && f->sized[level] != GL_RGBA8))
        return FALSE;
    return TRUE;
}

struct NvidiaTarget *ogles2_nvidia_texture_target(struct OGLES3Context *ctx, struct OGLES3Texture *t,
                                                   unsigned face, unsigned level)
{
    struct NvidiaImage *image = findNvidiaImage(t->nvidia_images, face, level);
    if (image)
        return image->target.board == ctx->nvidia.board ? &image->target : NULL;

    if (!ogles2_texture_nvidia_renderable(t, face, level))
        return NULL;
    struct OGLES3Face *f = &t->f[face];
    image = newNvidiaImage(SysBase, &ctx->nvidia, face, level, f->w[level], f->h[level], f->shadow[level]);
    if (!image)
        return NULL;
    image->next = t->nvidia_images;
    t->nvidia_images = image;
    return &image->target;
}

BOOL ogles2_texture_read(struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h,
                         UBYTE *rgba, ULONG stride)
{
    struct OGLES3Face *f = &t->f[k];
    int j;
    struct NvidiaImage *image = findNvidiaImage(t->nvidia_images, k, l);
    if (image)
        return readNvidiaImage(image, x, y, w, h, rgba, stride);
    if (level_class(f, l) == CLASS_FLOAT)
        return !int_components(f->format[l]) && read_float(t, k, l, x, y, w, h, rgba, stride);
    if (level_class(f, l) != CLASS_RGBA8)
        return FALSE;
    if (load_box(t, k, l, x, y, w, h, rgba, stride))
        return TRUE;
    if (!k && !l) {
        for (struct OGLES3RTGImage *image = t->rtgImages; image; image = image->nextTexture) {
            if (!syncRTGImage(image))
                return FALSE;
        }
    }
    if (!f->shadow[l]) /* no GPU copy (a state-only context): the RAM copy */
        return FALSE;
    fresh_level(f, l);
    for (j = 0; j < h; j++)
        memcpy(rgba + (ULONG)j * stride, f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * 4, (ULONG)w * 4);
    return TRUE;
}

BOOL ogles2_texture_read_wide(struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h, UBYTE *out,
                              ULONG stride)
{
    return read_box16(t, k, l, x, y, w, h, out, stride);
}

/* A clear of a box of a 32-bit float or integer level (frame.c; the
 * built-in clear writes 16-bit floats): the RAM copy read back, the box
 * set to v (floats' bits, or with is_int integers, each converted to the
 * level's kind) in the channels `mask` lets through, stored again. The
 * jobs that draw into it have rendered. */
/* A linear value as an sRGB byte (ES 3.0 4.1.8's encoding, the inverse of
 * the TMU's decoding), v^(5/12) by Newton's method (no libm). */
static UBYTE srgb_byte(GLfloat v)
{
    GLfloat a, y = 1.0f, e;
    int n;
    if (v <= 0.0031308f)
        return (UBYTE)((v <= 0.0f ? 0.0f : v * 12.92f) * 255.0f + 0.5f);
    if (v >= 1.0f)
        return 255;
    a = v * v * v * v * v; /* y^12 = v^5 */
    for (n = 0; n < 40; n++) {
        GLfloat y2 = y * y, y4 = y2 * y2, y8 = y4 * y4, y11 = y8 * y2 * y;
        y -= (y11 * y - a) / (12.0f * y11);
    }
    e = 1.055f * y - 0.055f;
    return (UBYTE)(e * 255.0f + 0.5f);
}

/* The same for an RGBA8-class level (its copy RGBA bytes; an sRGB one
 * encoded from the linear value). */
static BOOL fill_bytes(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h, const ULONG *v,
                       BOOL is_int, const GLboolean *mask)
{
    struct OGLES3Face *f = &t->f[k];
    BOOL srgb = f->sized[l] == GL_SRGB8_ALPHA8;
    ULONG row = (ULONG)w * 4;
    UBYTE b[4], *box;
    int i, j, c;
    for (c = 0; c < 4; c++) {
        GLfloat fv = is_int ? (GLfloat)(LONG)v[c] : u2f(v[c]);
        fv = fv < 0.0f ? 0.0f : fv > 1.0f ? 1.0f : fv;
        b[c] = srgb && c < 3 ? srgb_byte(fv) : (UBYTE)(fv * 255.0f + 0.5f);
    }
    if (!releaseRenderedImages(t))
        return FALSE;
    sync(t);
    if (!(box = AllocVec(row * (ULONG)h, MEMF_ANY)))
        return FALSE;
    for (j = 0; j < h; j++) {
        UBYTE *d = f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * 4;
        for (i = 0; i < w; i++, d += 4)
            for (c = 0; c < 4; c++)
                if (mask[c])
                    d[c] = b[c];
        memcpy(box + (ULONG)j * row, f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * 4, row);
    }
    f->blank &= ~(1UL << l);
    raw_pack_box(&t->f[k], l, x, y, w, h); /* exact texels kept current (raw_keep) */
    if (t->spares)
        spares_behind(t, l, x, y, w, h);
    if (t->gpu && l < t->gpu->num_levels && consistent(f, l))
        store_box(t, k, l, box, x, y, w, h);
    else if (ctx->v3d)
        upload_all(t);
    FreeVec(box);
    return TRUE;
}

/* glBlitFramebuffer's write (blit.c): a box of level l of face k from
 * 16-byte texels `stride` bytes a row (RGBA floats, or 32-bit integers for
 * an integer level), those `mask` marks (0: all), into the RAM copy (an
 * 8-bit one clamped and rounded, sRGB encoded), stored again. */
BOOL ogles2_texture_write(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h, const UBYTE *src,
                          ULONG stride, const UBYTE *mask)
{
    struct OGLES3Face *f;
    BOOL srgb;
    ULONG cb;
    UBYTE *box;
    int cls, i, j, c;
    if (k < 0 || k >= t->nf || w <= 0 || h <= 0)
        return FALSE;
    f = &t->f[k];
    cls = level_class(f, l);
    if (!f->shadow[l] || (cls != CLASS_FLOAT && cls != CLASS_RGBA8))
        return FALSE;
    srgb = f->sized[l] == GL_SRGB8_ALPHA8;
    cb = copy_bytes(cls);
    if (!releaseRenderedImages(t))
        return FALSE;
    sync(t);
    if (!(box = AllocVec((ULONG)w * h * cb, MEMF_ANY)))
        return FALSE;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            const UBYTE *s = src + (ULONG)j * stride + (ULONG)i * 16;
            UBYTE *d = f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x + i) * cb;
            if (!mask || mask[(ULONG)j * w + i]) {
                if (cls == CLASS_FLOAT) {
                    memcpy(d, s, 16);
                } else {
                    for (c = 0; c < 4; c++) {
                        GLfloat fv = ((const GLfloat *)s)[c];
                        fv = fv < 0.0f ? 0.0f : fv > 1.0f ? 1.0f : fv;
                        d[c] = srgb && c < 3 ? srgb_byte(fv) : (UBYTE)(fv * 255.0f + 0.5f);
                    }
                }
            }
            memcpy(box + ((ULONG)j * w + i) * cb, d, cb);
        }
    f->blank &= ~(1UL << l);
    raw_pack_box(&t->f[k], l, x, y, w, h); /* exact texels kept current (raw_keep) */
    if (t->spares)
        spares_behind(t, l, x, y, w, h);
    if (t->gpu && l < t->gpu->num_levels && consistent(f, l))
        store_box(t, k, l, box, x, y, w, h);
    else if (ctx->v3d)
        upload_all(t);
    FreeVec(box);
    return TRUE;
}

BOOL ogles2_texture_fill(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, int l, int x, int y, int w, int h, const ULONG *v,
                         BOOL is_int, const GLboolean *mask)
{
    struct OGLES3Face *f = &t->f[k];
    BOOL ints = int_components(f->format[l]) != 0;
    ULONG word[4], row = (ULONG)w * 16;
    UBYTE *box;
    int i, j, c;
    if (level_class(f, l) == CLASS_RGBA8 && f->shadow[l] && w > 0 && h > 0)
        return fill_bytes(ctx, t, k, l, x, y, w, h, v, is_int, mask);
    if (level_class(f, l) != CLASS_FLOAT || !f->shadow[l] || w <= 0 || h <= 0)
        return FALSE;
    for (c = 0; c < 4; c++)
        word[c] = ints == is_int ? v[c] : ints ? (ULONG)(LONG)u2f(v[c]) : f2u((GLfloat)(LONG)v[c]);
    sync(t);
    if (!(box = AllocVec(row * (ULONG)h, MEMF_ANY)))
        return FALSE;
    for (j = 0; j < h; j++) {
        ULONG *d = (ULONG *)(f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * 16);
        for (i = 0; i < w; i++, d += 4)
            for (c = 0; c < 4; c++)
                if (mask[c])
                    d[c] = word[c];
        memcpy(box + (ULONG)j * row, f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * 16, row);
    }
    f->blank &= ~(1UL << l);
    raw_pack_box(&t->f[k], l, x, y, w, h); /* exact texels kept current (raw_keep) */
    if (t->spares)
        spares_behind(t, l, x, y, w, h);
    if (t->gpu && l < t->gpu->num_levels && consistent(f, l))
        store_box(t, k, l, box, x, y, w, h);
    else if (ctx->v3d)
        upload_all(t);
    FreeVec(box);
    return TRUE;
}

/* A texture of the library's own (a colour renderbuffer's storage, a
 * scratch copy): one w x h level in format and type, `sized` kept
 * (keep_sized), sampled nearest; `es3`: ES 3.0's rules (its formats are
 * colour-renderable). */
static struct OGLES3Texture *hidden(struct OGLES3Context *ctx, UWORD w, UWORD h, GLenum format, GLenum type,
                                    GLenum sized, BOOL es3)
{
    struct OGLES3Texture *t = AllocVec(sizeof(*t), MEMF_ANY | MEMF_CLEAR);
    if (!t)
        return 0;
    init_object(t, 0, GL_TEXTURE_2D);
    t->s.min_filter = GL_NEAREST;
    t->es3_rules = es3;
    t->f[0].shadow[0] = ogles2_alloc_clear((ULONG)w * h * copy_bytes(class_of(format, type)) + 4);
    t->f[0].w[0] = w;
    t->f[0].h[0] = h;
    t->f[0].format[0] = format;
    t->f[0].type[0] = type;
    t->f[0].sized[0] = sized;
    t->f[0].sized_given = es3; /* an ES 3.0 renderbuffer's sized format */
    t->f[0].defined = 1;
    t->f[0].blank = 1;
    if (class_of(format, type) != CLASS_RGBA8)
        ogles2_wide_seen |= wide_class(format, type);
    if (!t->f[0].shadow[0] || (ctx->v3d && (!upload_all(t) || !t->gpu))) {
        ogles2_texture_hidden_free(ctx, t);
        return 0;
    }
    return t;
}

struct OGLES3Texture *ogles2_texture_hidden(struct OGLES3Context *ctx, UWORD w, UWORD h, GLenum format,
                                            GLenum type)
{
    return hidden(ctx, w, h, format, type, 0, FALSE);
}

/* A colour renderbuffer's storage in an ES 3.0 sized format (fbo.c checks
 * it is colour-renderable), stored as glTexStorage2D stores it. */
struct OGLES3Texture *ogles2_texture_hidden_sized(struct OGLES3Context *ctx, UWORD w, UWORD h, GLenum ifmt)
{
    struct OGLES3Texture *t;
    GLenum format, type;
    if (!sized_storage(ifmt, &format, &type))
        return 0;
    t = hidden(ctx, w, h, format, type, keep_sized(ifmt), TRUE);
    if (t)
        t->f[0].ifmt[0] = ifmt; /* the renderbuffer's format (copy_image's compatibility) */
    return t;
}

void ogles2_texture_hidden_free(struct OGLES3Context *ctx, struct OGLES3Texture *t)
{
    if (!t)
        return;
    t->f[0].rendered = 0;
    /* a job not rendered yet samples it (a blit or copy from a
     * renderbuffer): its memory goes with that job */
    if (t->gpu && t->used_serial && ctx->share && ctx->share->first)
        ogles2_share_defer_free(ctx, t->used_serial, &t->gpu->texture_mem);
    free_levels(t);
    FreeVec(t);
}

/* ---- for glCopyTex* on the GPU (copy.c) ---- */

/* The default framebuffer's region as a texture: w x h RGBA8, filled by the
 * TFU from the raster image at `src` (rows `stride` bytes apart, the top row
 * first, in the render bitmap the GPU drew), red and blue swapped in the
 * sampler for a BGRA bitmap. One per context, made again for another size.
 * The caller has rendered and finished the context's jobs: none still reads
 * the scratch texture, none still writes the bitmap. 0: the TFU could not
 * (the CPU copies). */
struct OGLES3Texture *ogles2_texture_scratch(struct OGLES3Context *ctx, UWORD w, UWORD h, ULONG src, ULONG stride,
                                             BOOL bgra)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    struct OGLES3Texture *t;
    UBYTE sw0, sw2;
    int r;
    if (!ts || !ctx->v3d)
        return 0;
    if ((t = ts->scratch) && (t->f[0].w[0] != w || t->f[0].h[0] != h)) {
        ogles2_texture_hidden_free(ctx, t);
        ts->scratch = t = 0;
    }
    if (!t && !(t = ts->scratch = ogles2_texture_hidden(ctx, w, h, GL_RGBA, GL_UNSIGNED_BYTE)))
        return 0;
    CacheClearE(0, ~0UL, CACRF_ClearD); /* no dirty CPU line over the texture's memory */
    if (!v3d_gpu_lock(ogles2_device_gpu_lock(), TFU_LOCK_TIMEOUT_MS))
        return 0;
    r = v3d_tfu_store_raster(ogles2_device(), t->gpu, 0, t->hw_type, w, h, (const void *)src, stride);
    v3d_gpu_unlock(ogles2_device_gpu_lock());
    if (r) {
        ogles2_log("glCopyTexSubImage2D: the TFU did not copy %ldx%ld from the framebuffer (%ld): the CPU copies",
                   (ULONG)w, (ULONG)h, (LONG)r);
        return 0;
    }
    t->f[0].rendered = 1; /* its RAM copy is not the picture (never read: nothing changes it) */
    t->f[0].blank = 0;
    sw0 = bgra ? v3d_SWIZZLE_BLUE : v3d_SWIZZLE_RED;
    sw2 = bgra ? v3d_SWIZZLE_RED : v3d_SWIZZLE_BLUE;
    if (t->swizzle[0] != sw0 || t->swizzle[2] != sw2) {
        t->swizzle[0] = sw0;
        t->swizzle[2] = sw2;
        t->pver++; /* the state records hold the swizzle */
    }
    return t;
}

/* Texture t on unit 0's 2D target for the copy's draw (draw.c); the one
 * there before is returned, to be put back. */
struct OGLES3Texture *ogles2_texture_unit0(struct OGLES3Context *ctx, struct OGLES3Texture *t)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    struct OGLES3Texture *old;
    if (!ts)
        return 0;
    old = ts->unit2d[0];
    ts->unit2d[0] = t;
    /* Unit 0's sampler object is set aside for the copy's draw (the first
     * call) and put back with the texture (the second). */
    if (!ts->copying) {
        ts->copy_smp = ts->unitsmp[0];
        ts->unitsmp[0] = 0;
    } else {
        ts->unitsmp[0] = ts->copy_smp;
    }
    ts->copying = !ts->copying;
    return old;
}

/* A framebuffer object's colour texture sampled by the copy: level 0,
 * nearest, clamped, whatever the application set (put back with
 * ogles2_texture_params_restore). */
void ogles2_texture_params_copy(struct OGLES3Texture *t, struct OGLES3TexParams *saved)
{
    saved->s = t->s;
    saved->base_level = t->base_level;
    saved->max_level = t->max_level;
    saved->lod_bias = t->lod_bias;
    memcpy(saved->gl_swizzle, t->gl_swizzle, sizeof(saved->gl_swizzle));
    t->gl_swizzle[0] = GL_RED; /* a copy reads the texels as they are */
    t->gl_swizzle[1] = GL_GREEN;
    t->gl_swizzle[2] = GL_BLUE;
    t->gl_swizzle[3] = GL_ALPHA;
    t->s.compare_mode = GL_NONE;
    t->s.min_filter = t->s.mag_filter = GL_NEAREST;
    t->s.wrap_s = t->s.wrap_t = GL_CLAMP_TO_EDGE;
    t->base_level = t->max_level = 0;
    t->s.max_aniso = 1.0f;
    t->lod_bias = 0.0f;
    t->pver++;
}

/* After ogles2_texture_params_copy, for glBlitFramebuffer (blit.c): this
 * level, filtered or not, sRGB always decoded (ES 3.0 4.3.3), and only the
 * first `comps` components as stored: the others read as absent ones. */
void ogles2_texture_params_blit(struct OGLES3Texture *t, int level, BOOL linear, int comps)
{
    t->s.min_filter = t->s.mag_filter = linear ? GL_LINEAR : GL_NEAREST;
    t->s.srgb_decode = GL_DECODE_EXT;
    t->base_level = t->max_level = level;
    if (comps < 2)
        t->gl_swizzle[1] = GL_ZERO;
    if (comps < 3)
        t->gl_swizzle[2] = GL_ZERO;
    if (comps < 4)
        t->gl_swizzle[3] = GL_ONE;
}

void ogles2_texture_params_restore(struct OGLES3Texture *t, const struct OGLES3TexParams *saved)
{
    t->s = saved->s;
    t->base_level = saved->base_level;
    t->max_level = saved->max_level;
    t->lod_bias = saved->lod_bias;
    memcpy(t->gl_swizzle, saved->gl_swizzle, sizeof(t->gl_swizzle));
    t->pver++;
}

static void set_level(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, GLint level, UBYTE *img,
                      GLsizei width, GLsizei height, GLenum format, GLenum type, BOOL given, GLenum sized,
                      BOOL sized_given, GLenum ifmt, BOOL later);

/* OES_required_internalformat: a sized colour format's base format (0 for
 * any other value). */
static GLenum sized_color_base(GLenum ifmt)
{
    switch (ifmt) {
    case GL_RGBA8_OES: case GL_RGBA4: case GL_RGB5_A1: return GL_RGBA;
    case GL_RGB8_OES: case GL_RGB565:                  return GL_RGB;
    case GL_ALPHA8_OES:                                return GL_ALPHA;
    case GL_LUMINANCE8_OES:                            return GL_LUMINANCE;
    case GL_LUMINANCE8_ALPHA8_OES:                     return GL_LUMINANCE_ALPHA;
    default:                                           return 0;
    }
}

/* OES_required_internalformat in glTexImage2D: a sized internal format
 * stands for the base format, given a format and type that fill it with at
 * least its precision (what the image is kept in: stored_type). The value
 * as given if it is not a sized format; NOT_FILLED for one that format and
 * type cannot fill (GL_INVALID_OPERATION). */
#define NOT_FILLED 0xFFFFFFFFUL /* no GL value: 0 is an internal format to refuse too */
/* OES_texture_stencil8 is an ES 3.1 context's (context.c's EXT_ES31): an
 * ES 3.0 or GLES2 context refuses its stencil textures, GL_INVALID_ENUM
 * (dEQP-GLES3 fbo.completeness.renderable.texture.stencil.stencil_index8:
 * an ES 3.0 context made one, and its framebuffer was complete). TRUE:
 * refused, the error set. */
static BOOL stencil8_refused(struct OGLES3Context *ctx, GLenum ifmt, GLenum format)
{
    if (ogles2_es31(ctx) || (ifmt != GL_STENCIL_INDEX8 && ifmt != GL_STENCIL_INDEX && format != GL_STENCIL_INDEX))
        return FALSE;
    ogles2_error(ctx, GL_INVALID_ENUM);
    return TRUE;
}

static GLenum sized_base(struct OGLES3Context *ctx, GLenum ifmt, GLenum format, GLenum type)
{
    GLenum base = sized_color_base(ifmt), f, ty;
    BOOL ok;
    if (int_sized(ifmt, &f, &ty)) /* ES 3.0's integer formats: their own format and type only */
        return f == format && ty == type ? format : NOT_FILLED;
    switch (ifmt) {
    case GL_RGBA4:   ok = type == GL_UNSIGNED_BYTE || type == GL_UNSIGNED_SHORT_4_4_4_4; break;
    case GL_RGB5_A1:
        ok = type == GL_UNSIGNED_BYTE || type == GL_UNSIGNED_SHORT_5_5_5_1 ||
             (type == GL_UNSIGNED_INT_2_10_10_10_REV && ogles2_es3(ctx));
        break;
    case GL_RGB565:  ok = type == GL_UNSIGNED_BYTE || type == GL_UNSIGNED_SHORT_5_6_5; break;
    case GL_DEPTH_COMPONENT16:
        return format == GL_DEPTH_COMPONENT && (type == GL_UNSIGNED_SHORT || type == GL_UNSIGNED_INT)
                   ? GL_DEPTH_COMPONENT : NOT_FILLED;
    case GL_DEPTH24_STENCIL8_OES:
        return format == GL_DEPTH_STENCIL_OES && type == GL_UNSIGNED_INT_24_8_OES ? GL_DEPTH_STENCIL_OES : NOT_FILLED;
    /* ES 3.0's (table 3.2) of what the library stores (stage B item 8) */
    case GL_DEPTH_COMPONENT24:
        return format == GL_DEPTH_COMPONENT && type == GL_UNSIGNED_INT ? GL_DEPTH_COMPONENT : NOT_FILLED;
    case GL_R8:
    case GL_RG8:
        return format == (ifmt == GL_R8 ? GL_RED : GL_RG) && type == GL_UNSIGNED_BYTE ? format : NOT_FILLED;
    case GL_R16F:
    case GL_RG16F:
        return format == (ifmt == GL_R16F ? GL_RED : GL_RG) && (type == GL_HALF_FLOAT_OES || type == GL_FLOAT)
                   ? format : NOT_FILLED;
    case GL_R32F:
    case GL_RG32F:
        return format == (ifmt == GL_R32F ? GL_RED : GL_RG) && type == GL_FLOAT ? format : NOT_FILLED;
    case GL_R8_SNORM: return format == GL_RED && type == GL_BYTE ? format : NOT_FILLED;
    case GL_RG8_SNORM: return format == GL_RG && type == GL_BYTE ? format : NOT_FILLED;
    case GL_RGB8_SNORM: return format == GL_RGB && type == GL_BYTE ? format : NOT_FILLED;
    case GL_RGBA8_SNORM: return format == GL_RGBA && type == GL_BYTE ? format : NOT_FILLED;
    case GL_SRGB8: return format == GL_RGB && type == GL_UNSIGNED_BYTE ? format : NOT_FILLED;
    case GL_SRGB8_ALPHA8: return format == GL_RGBA && type == GL_UNSIGNED_BYTE ? format : NOT_FILLED;
    case GL_RGB10_A2: return format == GL_RGBA && type == GL_UNSIGNED_INT_2_10_10_10_REV ? format : NOT_FILLED;
    case GL_RGB10_EXT: /* EXT_texture_type_2_10_10_10_REV with OES_required_internalformat */
        return format == GL_RGB && type == GL_UNSIGNED_INT_2_10_10_10_REV ? format : NOT_FILLED;
    case GL_R11F_G11F_B10F:
        return format == GL_RGB && (type == GL_UNSIGNED_INT_10F_11F_11F_REV || type == GL_HALF_FLOAT_OES ||
                                    type == GL_FLOAT) ? format : NOT_FILLED;
    case GL_RGB9_E5:
        return format == GL_RGB && (type == GL_UNSIGNED_INT_5_9_9_9_REV || type == GL_HALF_FLOAT_OES ||
                                    type == GL_FLOAT) ? format : NOT_FILLED;
    case GL_DEPTH_COMPONENT32F:
        return format == GL_DEPTH_COMPONENT && type == GL_FLOAT ? format : NOT_FILLED;
    case GL_DEPTH32F_STENCIL8:
        return format == GL_DEPTH_STENCIL_OES && type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV ? format : NOT_FILLED;
    case GL_STENCIL_INDEX8: /* OES_texture_stencil8 */
        return format == GL_STENCIL_INDEX && type == GL_UNSIGNED_BYTE ? format : NOT_FILLED;
    case GL_RGBA16F:
    case GL_RGB16F:
        return format == (ifmt == GL_RGBA16F ? GL_RGBA : GL_RGB) && (type == GL_HALF_FLOAT_OES || type == GL_FLOAT)
                   ? format : NOT_FILLED;
    case GL_RGBA32F:
    case GL_RGB32F:
        return format == (ifmt == GL_RGBA32F ? GL_RGBA : GL_RGB) && type == GL_FLOAT ? format : NOT_FILLED;
    default:
        if (!base)
            return ifmt;
        ok = type == GL_UNSIGNED_BYTE;
        break;
    }
    return ok && format == base ? base : NOT_FILLED;
}

/* The type a level of internal format ifmt, given in `type`, is kept in,
 * which picks its stored format and what it goes with (consistent). In an
 * ES 3 context a sized format's own, as glTexStorage makes it: ES 3.0
 * stores an image in its internal format, whatever type its texels come in,
 * and asks a mip chain and a cube map for the same internal format only
 * (3.8.13). RGBA16F given as floats was kept as RGBA32F, neither filtered
 * nor taken by glGenerateMipmap, and with a level given as half floats the
 * texture was incomplete (until 2026-12-26). GLES2 contexts keep the
 * type's: GLES 2.0 (3.7.10) wants every level of one type, and
 * OES_required_internalformat lets the library store more. */
static GLenum stored_type(struct OGLES3Context *ctx, GLenum ifmt, GLenum type)
{
    GLenum f, t;
    return ogles2_es3(ctx) && sized_storage(ifmt, &f, &t) ? t : type;
}

/* glTexSubImage*: level l of face f takes texels of (format, type): its own
 * format (GLES 2.0 3.7.2), and a type of its RAM copy's class (floats into
 * a float level, depth into a depth level) or, in an ES 3 context, any its
 * sized format may be given in (convert_as). */
static BOOL level_takes(struct OGLES3Context *ctx, const struct OGLES3Face *f, int l, GLenum format, GLenum type)
{
    return format == f->format[l] &&
           (class_of(format, type) == level_class(f, l) ||
            (ogles2_es3(ctx) && (f->sized_given & (1UL << l)) && sized_base(ctx, f->ifmt[l], format, type) == format));
}

static void tex_image(struct OGLES3Context *ctx, GLenum target, GLint level, GLint internalformat,
                         GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type,
                         const void *pixels)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    GLenum err, keep, f0, t0, store, given = (GLenum)internalformat; /* as given: GL_TEXTURE_INTERNAL_FORMAT */
    UBYTE *img;
    const UBYTE *src = 0;
    ULONG cb, row = 0, image;
    BOOL sized, direct;
    int k, cls;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    type = half_type(ctx, type);
    if (rg_refused(ctx, format, type))
        return;
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_RECTANGLE && !face_target(target)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!pixel_size(format, type, &err)) {
        ogles2_error(ctx, err);
        return;
    }
    if (level < 0 || level >= MAX_LEVELS || width < 0 || height < 0 || border != 0 ||
        width > (MAX_SIZE >> level) || height > (MAX_SIZE >> level) ||
        (face_target(target) && width != height)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    /* EXT_texture_format_BGRA8888 (revision 1.4 on): its sized format names
     * the same image as BGRA_EXT. */
    if ((GLenum)internalformat == GL_BGRA8_EXT && format == GL_BGRA_EXT)
        internalformat = GL_BGRA_EXT;
    if (stencil8_refused(ctx, (GLenum)internalformat, format))
        return;
    /* OES_required_internalformat (GLES 3 programs and dEQP's clip_control
     * cases pass GL_RGBA8). */
    if (sized_base(ctx, (GLenum)internalformat, format, type) == NOT_FILLED) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (int_components((GLenum)internalformat)) { /* ES 3.0: integer textures take sized formats only */
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    /* GLES2 contexts: ES 3.0's sized formats are none of theirs but those
     * of the extensions offered with OES_required_internalformat (dEQP-GLES2
     * fbo.completeness.renderable): EXT_texture_rg's R8 and RG8,
     * EXT_texture_type_2_10_10_10_REV's RGB10_A2 (and RGB10, not ES 3.0's),
     * OES_depth24's DEPTH_COMPONENT24 */
    if (!ogles2_es3(ctx) && es3_sized((GLenum)internalformat) && (GLenum)internalformat != GL_R8 &&
        (GLenum)internalformat != GL_RG8 && (GLenum)internalformat != GL_RGB10_A2) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    keep = keep_sized((GLenum)internalformat);
    sized = sized_storage((GLenum)internalformat, &f0, &t0);
    internalformat = (GLint)sized_base(ctx, (GLenum)internalformat, format, type);
    if ((GLenum)internalformat != format) {
        ogles2_error(ctx, internalformat == GL_RGBA || internalformat == GL_RGB ||
                          internalformat == GL_LUMINANCE || internalformat == GL_ALPHA ||
                          internalformat == GL_LUMINANCE_ALPHA || internalformat == GL_DEPTH_COMPONENT ||
                          internalformat == GL_DEPTH_STENCIL_OES || internalformat == GL_RED ||
                          internalformat == GL_RG ? GL_INVALID_OPERATION : GL_INVALID_VALUE);
        return;
    }
    /* OES_depth_texture: 2D textures only (cube maps would need
     * OES_depth_texture_cube_map); ES 3.0 has cube maps too. */
    if ((format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES) && target != GL_TEXTURE_2D &&
        !(ogles2_es3(ctx) && face_target(target))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!(t = image_texture(ctx, ts, target, level, &k)))
        return;
    if (t->immutable_levels) { /* ES 3.0 3.8.4 */
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!unpack_source(ctx, &pixels, unpack_bytes(ctx, format, type, width, height, 1),
                       datum_bytes(type)))
        return;
    if (!before_change_ex(ctx, ts, t, FALSE)) {
        return;
    }
    t->es3_rules = ogles2_es3(ctx);
    store = stored_type(ctx, given, type);
    cls = class_of(format, store);
    cb = copy_bytes(cls);
    direct = width && height && pixels && own_encoding(ctx, format, type);
    img = !width || !height ? 0 : pixels ? AllocVec((ULONG)width * height * cb, MEMF_ANY) : ogles2_alloc_clear((ULONG)width * height * cb);
    if (width && height && !img) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    if (cls != CLASS_RGBA8)
        ogles2_wide_seen |= wide_kept(format, store, keep);
    if (img && pixels) {
        src = unpack_image(ctx, pixels, format, type, width, height, &row, &image);
        if (!direct)
            convert_as(img, (ULONG)width * cb, src, format, type, width, height, row, cls);
    }
    set_level(ctx, t, k, level, img, width, height, format, store, pixels != 0, keep, sized, given, direct);
    if (src && (type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV || format == GL_STENCIL_INDEX) &&
        !keep_stencil(t, &t->f[k], level, src, row, 0, 0, width, height))
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
    if (direct) { /* its texels as given, the RAM copy behind them; else converted after all */
        if (raw_keep(t, &t->f[k], level, format, type, src, row, 0, 0, width, height))
            t->f[k].stale |= 1UL << level;
        else
            convert_as(img, (ULONG)width * cb, src, format, type, width, height, row, cls);
        if (t->gpu && level < t->gpu->num_levels && consistent(&t->f[k], level))
            store_box(t, k, level, img, 0, 0, width, height);
        return;
    }
    /* exact texels: the GPU's copy again from them, if set_level made it */
    if (src && img && raw_keep(t, &t->f[k], level, format, type, src, row, 0, 0, width, height) && t->gpu &&
        level < t->gpu->num_levels && consistent(&t->f[k], level))
        store_box(t, k, level, img, 0, 0, width, height);
}

/* A face's level becomes `img`, its new RAM copy (0: empty); `given`: it
 * holds the image's texels, else zeros. */
static void put_level(struct OGLES3Face *f, int level, UBYTE *img, GLsizei width, GLsizei height, GLenum format,
                      GLenum type, BOOL given, GLenum sized, BOOL sized_given, GLenum ifmt)
{
    f->ifmt[level] = ifmt;
    f->sized[level] = sized;
    if (sized_given)
        f->sized_given |= 1UL << level;
    else
        f->sized_given &= ~(1UL << level);
    if (f->shadow[level])
        FreeVec(f->shadow[level]);
    f->shadow[level] = img;
    if (f->stencil[level]) /* the caller keeps the new image's (keep_stencil) */
        FreeVec(f->stencil[level]);
    f->stencil[level] = 0;
    if (f->raw[level]) /* and its exact texels (raw_keep) */
        FreeVec(f->raw[level]);
    f->raw[level] = 0;
    f->stale &= ~(1UL << level);
    f->w[level] = (UWORD)width;
    f->h[level] = (UWORD)height;
    f->format[level] = format;
    f->type[level] = type;
    f->defined |= 1UL << level;
    if (img && given)
        f->blank &= ~(1UL << level);
    else
        f->blank |= 1UL << level;
}

/* A face's level no longer exists (a 2D array or 3D level given fewer layers). */
static void drop_level(struct OGLES3Face *f, int level)
{
    if (f->shadow[level])
        FreeVec(f->shadow[level]);
    f->shadow[level] = 0;
    if (f->stencil[level])
        FreeVec(f->stencil[level]);
    f->stencil[level] = 0;
    if (f->raw[level])
        FreeVec(f->raw[level]);
    f->raw[level] = 0;
    f->stale &= ~(1UL << level);
    f->defined &= ~(1UL << level);
    f->blank &= ~(1UL << level);
    f->rendered &= ~(1UL << level);
}

/* Level `level` of face k becomes `img`, its new RAM copy (0: empty);
 * `given`: it holds the image's texels, else zeros. The caller has dealt
 * with the jobs that use the texture (before_change). */
static void set_level(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, GLint level, UBYTE *img,
                      GLsizei width, GLsizei height, GLenum format, GLenum type, BOOL given, GLenum sized,
                      BOOL sized_given, GLenum ifmt, BOOL later)
{
    struct OGLES3Face *f = &t->f[k];
    if (!(f->defined & (1UL << level)))
        ctx->display.au_load = TRUE; /* ENV:OGLES3/Buffers auto */
    put_level(f, level, img, width, height, format, type, given, sized, sized_given, ifmt);
    if (!ctx->v3d)
        return; /* a state-only context keeps the images only */
    /* No GPU texture yet, a new level 0, or a level the chain has no room
     * for: rebuilt at its first use (a draw, ogles2_texture_state; a
     * framebuffer, ogles2_texture_surface). A program sends level 0 and
     * then each mip level: rebuilding at each stored every level before it
     * again (Quake III's load, M6). No job uses the old copy (before_change). */
    if (!t->gpu || (level == 0 && (faces(t) == 1 || t->gpu->width != f->w[0])) ||
        level >= t->gpu->num_levels || t->gpu->width != t->f[0].w[0] || t->gpu->height != t->f[0].h[0]) {
        free_gpu(t);
    } else if (consistent(f, level) && img && !later) {
        upload_level(t, k, level);
    }
}

/* Timed only with probe W or P (ogles2_upload_timed). */
void ogles2_glTexImage2D(struct OGLES3Context *ctx, GLenum target, GLint level, GLint internalformat,
                         GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type,
                         const void *pixels)
{
    BOOL timed = ogles2_upload_timed(ctx);
    ULONG t0 = timed ? ogles2_clock_us() : 0;
    tex_image(ctx, target, level, internalformat, width, height, border, format, type, pixels);
    if (timed && ogles2_context_valid(ctx))
        ctx->sum_teximage += (double)(ULONG)(ogles2_clock_us() - t0);
}

static void tex_sub_image(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset,
                            GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type,
                            const void *pixels)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    struct OGLES3Face *f;
    GLenum err;
    UBYTE *sub;
    const UBYTE *src;
    ULONG cb, row, image;
    int k, cls;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    type = half_type(ctx, type);
    if (rg_refused(ctx, format, type))
        return;
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_RECTANGLE && !face_target(target)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!pixel_size(format, type, &err)) {
        ogles2_error(ctx, err);
        return;
    }
    if (!(t = image_texture(ctx, ts, target, level, &k)))
        return;
    f = &t->f[k];
    if (level < 0 || level >= MAX_LEVELS || !(f->defined & (1UL << level))) {
        ogles2_error(ctx, level < 0 || level >= MAX_LEVELS ? GL_INVALID_VALUE : GL_INVALID_OPERATION);
        return;
    }
    if (!level_takes(ctx, f, level, format, type)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (xoffset < 0 || yoffset < 0 || width < 0 || height < 0 ||
        xoffset + width > f->w[level] || yoffset + height > f->h[level]) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!unpack_source(ctx, &pixels, unpack_bytes(ctx, format, type, width, height, 1),
                       datum_bytes(type)))
        return;
    if (!width || !height || !pixels)
        return;
    if (!before_box(ctx, ts, t, k, level)) {
        return;
    }
    if (t->spares)
        spares_behind(t, level, xoffset, yoffset, width, height);
    cls = level_class(f, level);
    cb = copy_bytes(cls);
    src = unpack_image(ctx, pixels, format, type, width, height, &row, &image);
    sub = f->shadow[level] + ((ULONG)yoffset * f->w[level] + xoffset) * cb;
    if (f->rendered & (1UL << level)) {
        /* The GPU's copy has the level's texels, the RAM copy not: the box
         * goes through the RAM copy, which stays behind (sync), and no
         * exact texels are kept. */
        convert_as(sub, (ULONG)f->w[level] * cb, src, format, type, width, height, row, cls);
    } else if (own_encoding(ctx, format, type) &&
        raw_keep(t, f, level, format, type, src, row, xoffset, yoffset, width, height)) {
        f->stale |= 1UL << level; /* the texels as given; the RAM copy behind them */
    } else {
        /* Into the RAM copy where it goes, and the GPU's copy from there. */
        convert_as(sub, (ULONG)f->w[level] * cb, src, format, type, width, height, row, cls);
        if ((type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV || format == GL_STENCIL_INDEX) &&
            !keep_stencil(t, f, level, src, row, xoffset, yoffset, width, height))
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
        raw_keep(t, f, level, format, type, src, row, xoffset, yoffset, width, height);
    }
    f->blank &= ~(1UL << level);
    if (t->gpu && level < t->gpu->num_levels && consistent(f, level)) {
        store_box_from(t, k, level, sub, (ULONG)f->w[level] * cb, xoffset, yoffset, width, height);
    } else if (!t->gpu && ctx->v3d && !upload_all(t)) /* renamed: a new copy, whole */
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
}

/* Timed only with probe W or P (ogles2_upload_timed). */
void ogles2_glTexSubImage2D(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset,
                            GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type,
                            const void *pixels)
{
    BOOL timed = ogles2_upload_timed(ctx);
    ULONG t0 = timed ? ogles2_clock_us() : 0;
    tex_sub_image(ctx, target, level, xoffset, yoffset, width, height, format, type, pixels);
    if (timed && ogles2_context_valid(ctx))
        ctx->sum_teximage += (double)(ULONG)(ogles2_clock_us() - t0);
}

/* ---- 2D array and 3D textures (ES 3.0; stage B item 8) ----
 * Their layers (an array) or slices (3D) are faces, each level's images
 * given at once (a level of a 3D texture has d[l] of them), as glTexImage2D
 * gives a face's; the GPU copy as Mesa lays them out (cube_memory,
 * volume_memory). */

#define MAX_LAYERS 2048 /* GL_MAX_ARRAY_TEXTURE_LAYERS (state.c) */

/* Room for n faces (allocated past six). */
static BOOL faces_room(struct OGLES3Texture *t, int n)
{
    struct OGLES3Face *nf;
    if (n <= t->nf)
        return TRUE;
    if (!(nf = AllocVec((ULONG)n * sizeof(*nf), MEMF_ANY | MEMF_CLEAR)))
        return FALSE;
    memcpy(nf, t->f, (ULONG)t->nf * sizeof(*nf));
    if (t->f != t->f6)
        FreeVec(t->f);
    t->f = nf;
    t->nf = (UWORD)n;
    return TRUE;
}

/* The 3D entries in a GLES2 context: OES_texture_3D's, GL_TEXTURE_3D only
 * (GL_TEXTURE_2D_ARRAY: GL_INVALID_ENUM); ES3 contexts every target. */
static BOOL tex3d_entry(struct OGLES3Context *ctx, GLenum target)
{
    if (!ogles2_context_valid(ctx))
        return FALSE;
    if (!ogles2_es3(ctx) && target != GL_TEXTURE_3D) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return FALSE;
    }
    return TRUE;
}

static struct OGLES3Texture *image_texture_3d(struct OGLES3Context *ctx, struct OGLES3TexState *ts, GLenum target)
{
    if (target == GL_TEXTURE_3D)
        return ts->unit3d[ts->active];
    if (target == GL_TEXTURE_2D_ARRAY)
        return ts->unitarray[ts->active];
    if (target == GL_TEXTURE_CUBE_MAP_ARRAY_OES && ogles2_es31(ctx))
        return ts->unitcubearray[ts->active];
    ogles2_error(ctx, GL_INVALID_ENUM);
    return 0;
}

/* A cube map array's levels: square, whole cubes of layer-faces (ES 3.2
 * 8.5.3: GL_INVALID_VALUE). */
static BOOL cube_array_ok(struct OGLES3Context *ctx, GLenum target, GLsizei width, GLsizei height, GLsizei depth)
{
    if (target == GL_TEXTURE_CUBE_MAP_ARRAY_OES && (width != height || depth % 6)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return FALSE;
    }
    return TRUE;
}

void ogles2_glTexImage3D(struct OGLES3Context *ctx, GLenum target, GLint level, GLint internalformat,
                         GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type,
                         const void *pixels)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    GLenum err, keep, f0, t0, store, given = (GLenum)internalformat; /* as given: GL_TEXTURE_INTERNAL_FORMAT */
    ULONG cb, row, in;
    const UBYTE *src;
    int k, max, cls;
    BOOL sized, direct;
    if (!tex3d_entry(ctx, target) || !(ts = ts_get(ctx)) || !(t = image_texture_3d(ctx, ts, target)))
        return;
    type = half_type(ctx, type);
    if (!pixel_size(format, type, &err)) {
        ogles2_error(ctx, err);
        return;
    }
    max = target == GL_TEXTURE_3D ? MAX_SIZE >> (level >= 0 && level < MAX_LEVELS ? level : 0) : MAX_LAYERS;
    if (level < 0 || level >= MAX_LEVELS || width < 0 || height < 0 || depth < 0 || border != 0 ||
        width > (MAX_SIZE >> level) || height > (MAX_SIZE >> level) || depth > max) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!cube_array_ok(ctx, target, width, height, depth))
        return;
    if ((GLenum)internalformat == GL_BGRA8_EXT && format == GL_BGRA_EXT) /* as glTexImage2D takes it */
        internalformat = GL_BGRA_EXT;
    if (stencil8_refused(ctx, (GLenum)internalformat, format))
        return;
    if (sized_base(ctx, (GLenum)internalformat, format, type) == NOT_FILLED) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (int_components((GLenum)internalformat)) { /* ES 3.0: integer textures take sized formats only */
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    keep = keep_sized((GLenum)internalformat);
    sized = sized_storage((GLenum)internalformat, &f0, &t0);
    internalformat = (GLint)sized_base(ctx, (GLenum)internalformat, format, type);
    if ((GLenum)internalformat != format) {
        ogles2_error(ctx, internalformat == GL_RGBA || internalformat == GL_RGB ||
                          internalformat == GL_LUMINANCE || internalformat == GL_ALPHA ||
                          internalformat == GL_LUMINANCE_ALPHA || internalformat == GL_DEPTH_COMPONENT ||
                          internalformat == GL_DEPTH_STENCIL_OES || internalformat == GL_RED ||
                          internalformat == GL_RG ? GL_INVALID_OPERATION : GL_INVALID_VALUE);
        return;
    }
    /* ES 3.0 3.8.3: no depth formats in 3D textures (arrays have them). */
    if ((format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES) && target == GL_TEXTURE_3D) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (t->immutable_levels) { /* ES 3.0 3.8.4 */
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!unpack_source(ctx, &pixels, unpack_bytes(ctx, format, type, width, height, depth),
                       datum_bytes(type)))
        return;
    if (!before_change_ex(ctx, ts, t, FALSE)) {
        return;
    }
    t->es3_rules = TRUE;
    if (!faces_room(t, depth)) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    store = stored_type(ctx, given, type);
    cls = class_of(format, store);
    if (cls != CLASS_RGBA8)
        ogles2_wide_seen |= wide_kept(format, store, keep);
    cb = copy_bytes(cls);
    src = unpack_image(ctx, pixels, format, type, width, height, &row, &in);
    direct = pixels && own_encoding(ctx, format, type);
    for (k = 0; k < depth; k++) {
        UBYTE *img = !width || !height ? 0 : pixels ? AllocVec((ULONG)width * height * cb, MEMF_ANY) : ogles2_alloc_clear((ULONG)width * height * cb);
        if (width && height && !img) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            depth = k; /* the level has the layers it got */
            break;
        }
        if (img && pixels && !direct)
            convert_as(img, (ULONG)width * cb, src + (ULONG)k * in, format, type, width, height, row, cls);
        if (!(t->f[k].defined & (1UL << level)))
            ctx->display.au_load = TRUE; /* ENV:OGLES3/Buffers auto */
        put_level(&t->f[k], level, img, width, height, format, store, pixels != 0, keep, sized, given);
        if (img && pixels && (type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV || format == GL_STENCIL_INDEX) &&
            !keep_stencil(t, &t->f[k], level, src + (ULONG)k * in, row, 0, 0, width, height))
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
        if (img && pixels) { /* exact texels (uploaded below) */
            if (raw_keep(t, &t->f[k], level, format, type, src + (ULONG)k * in, row, 0, 0, width, height) && direct)
                t->f[k].stale |= 1UL << level; /* the RAM copy behind them */
            else if (direct)
                convert_as(img, (ULONG)width * cb, src + (ULONG)k * in, format, type, width, height, row, cls);
        }
    }
    for (k = depth; k < t->nf; k++)
        drop_level(&t->f[k], level);
    t->d[level] = (UWORD)depth;
    if (!ctx->v3d)
        return;
    /* As set_level: rebuilt at the first use unless the copy has the level
     * and the level stays as the chain wants it. */
    if (!t->gpu || level == 0 || level >= t->gpu->num_levels || !depth_ok(t, level) ||
        !consistent(&t->f[0], level)) {
        free_gpu(t);
    } else {
        for (k = 0; k < faces_at(t, level); k++)
            if (t->f[k].shadow[level])
                upload_level(t, k, level);
    }
}

void ogles2_glTexSubImage3D(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                            GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type,
                            const void *pixels)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    struct OGLES3Face *f;
    GLenum err;
    UBYTE *sub;
    ULONG cb, row, in;
    const UBYTE *src;
    int k, cls;
    BOOL stored, direct;
    if (!tex3d_entry(ctx, target) || !(ts = ts_get(ctx)) || !(t = image_texture_3d(ctx, ts, target)))
        return;
    type = half_type(ctx, type);
    if (!pixel_size(format, type, &err)) {
        ogles2_error(ctx, err);
        return;
    }
    f = &t->f[0];
    if (width < 0 || height < 0 || depth < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (level < 0 || level >= MAX_LEVELS || !(f->defined & (1UL << level)) || !t->d[level]) {
        ogles2_error(ctx, level < 0 || level >= MAX_LEVELS ? GL_INVALID_VALUE : GL_INVALID_OPERATION);
        return;
    }
    if (!level_takes(ctx, f, level, format, type)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (xoffset < 0 || yoffset < 0 || zoffset < 0 || width < 0 || height < 0 || depth < 0 ||
        xoffset + width > f->w[level] || yoffset + height > f->h[level] || zoffset + depth > t->d[level]) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!unpack_source(ctx, &pixels, unpack_bytes(ctx, format, type, width, height, depth),
                       datum_bytes(type)))
        return;
    if (!width || !height || !depth || !pixels)
        return;
    if (depth_ok(t, level)) {
        if (!before_box(ctx, ts, t, 0, level)) {
            return;
        }
        if (t->spares) /* one layer */
            spares_behind(t, level, xoffset, yoffset, width, height);
    } else {
        if (!before_change_ex(ctx, ts, t, FALSE)) {
            return;
        }
    }
    cls = level_class(f, level);
    cb = copy_bytes(cls);
    src = unpack_image(ctx, pixels, format, type, width, height, &row, &in);
    stored = t->gpu && level < t->gpu->num_levels && consistent(f, level) && depth_ok(t, level);
    direct = own_encoding(ctx, format, type);
    for (k = zoffset; k < zoffset + depth; k++) {
        struct OGLES3Face *fk = &t->f[k];
        sub = fk->shadow[level] + ((ULONG)yoffset * fk->w[level] + xoffset) * cb;
        if (fk->rendered & (1UL << level)) { /* as glTexSubImage2D's */
            convert_as(sub, (ULONG)fk->w[level] * cb, src + (ULONG)(k - zoffset) * in, format, type, width, height, row,
                       cls);
            if (stored)
                store_box_from(t, k, level, sub, (ULONG)fk->w[level] * cb, xoffset, yoffset, width, height);
            continue;
        }
        if (direct && raw_keep(t, fk, level, format, type, src + (ULONG)(k - zoffset) * in, row, xoffset, yoffset,
                               width, height)) {
            fk->stale |= 1UL << level; /* the texels as given; the RAM copy behind them */
            fk->blank &= ~(1UL << level);
            if (stored)
                store_box_from(t, k, level, sub, (ULONG)fk->w[level] * cb, xoffset, yoffset, width, height);
            continue;
        }
        /* Into the RAM copy where it goes, and the GPU's copy from there. */
        convert_as(sub, (ULONG)fk->w[level] * cb, src + (ULONG)(k - zoffset) * in, format, type, width, height, row, cls);
        fk->blank &= ~(1UL << level);
        if ((type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV || format == GL_STENCIL_INDEX) &&
            !keep_stencil(t, fk, level, src + (ULONG)(k - zoffset) * in, row, xoffset, yoffset, width, height))
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
        raw_keep(t, fk, level, format, type, src + (ULONG)(k - zoffset) * in, row, xoffset, yoffset, width, height);
        if (stored)
            store_box_from(t, k, level, sub, (ULONG)fk->w[level] * cb, xoffset, yoffset, width, height);
    }
    if (!stored && !t->gpu && ctx->v3d && !upload_all(t)) /* renamed: a new copy, whole */
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
}

/* ---- immutable storage (ES 3.0 3.8.4; stage B item 8) ----
 * glTexStorage2D and 3D for the sized formats the library stores: each
 * level made, blank, as glTexImage* without pixels makes it, in the format
 * and type a level of that sized format is kept in. */

static BOOL sized_storage(GLenum ifmt, GLenum *format, GLenum *type)
{
    if (int_sized(ifmt, format, type))
        return TRUE;
    switch (ifmt) {
    case GL_RGBA8:             *format = GL_RGBA; *type = GL_UNSIGNED_BYTE; return TRUE;
    case GL_RGB8:              *format = GL_RGB; *type = GL_UNSIGNED_BYTE; return TRUE;
    case GL_RGBA4:             *format = GL_RGBA; *type = GL_UNSIGNED_SHORT_4_4_4_4; return TRUE;
    case GL_RGB5_A1:           *format = GL_RGBA; *type = GL_UNSIGNED_SHORT_5_5_5_1; return TRUE;
    case GL_RGB565:            *format = GL_RGB; *type = GL_UNSIGNED_SHORT_5_6_5; return TRUE;
    case GL_RGBA16F:           *format = GL_RGBA; *type = GL_HALF_FLOAT_OES; return TRUE;
    case GL_RGB16F:            *format = GL_RGB; *type = GL_HALF_FLOAT_OES; return TRUE;
    case GL_RGBA32F:           *format = GL_RGBA; *type = GL_FLOAT; return TRUE;
    case GL_RGB32F:            *format = GL_RGB; *type = GL_FLOAT; return TRUE;
    case GL_R8:                *format = GL_RED; *type = GL_UNSIGNED_BYTE; return TRUE;
    case GL_RG8:               *format = GL_RG; *type = GL_UNSIGNED_BYTE; return TRUE;
    case GL_R16F:              *format = GL_RED; *type = GL_HALF_FLOAT_OES; return TRUE;
    case GL_RG16F:             *format = GL_RG; *type = GL_HALF_FLOAT_OES; return TRUE;
    case GL_R32F:              *format = GL_RED; *type = GL_FLOAT; return TRUE;
    case GL_RG32F:             *format = GL_RG; *type = GL_FLOAT; return TRUE;
    case GL_R8_SNORM:          *format = GL_RED; *type = GL_BYTE; return TRUE;
    case GL_RG8_SNORM:         *format = GL_RG; *type = GL_BYTE; return TRUE;
    case GL_RGB8_SNORM:        *format = GL_RGB; *type = GL_BYTE; return TRUE;
    case GL_RGBA8_SNORM:       *format = GL_RGBA; *type = GL_BYTE; return TRUE;
    case GL_SRGB8:             *format = GL_RGB; *type = GL_UNSIGNED_BYTE; return TRUE; /* keep_sized: sRGB */
    case GL_SRGB8_ALPHA8:      *format = GL_RGBA; *type = GL_UNSIGNED_BYTE; return TRUE;
    case GL_RGB10_A2:          *format = GL_RGBA; *type = GL_UNSIGNED_INT_2_10_10_10_REV; return TRUE;
    case GL_R11F_G11F_B10F:    *format = GL_RGB; *type = GL_FLOAT; return TRUE;
    case GL_RGB9_E5:           *format = GL_RGB; *type = GL_FLOAT; return TRUE;
    case GL_DEPTH_COMPONENT32F: *format = GL_DEPTH_COMPONENT; *type = GL_FLOAT; return TRUE;
    case GL_DEPTH32F_STENCIL8: *format = GL_DEPTH_STENCIL_OES; *type = GL_FLOAT_32_UNSIGNED_INT_24_8_REV; return TRUE;
    case GL_STENCIL_INDEX8:    *format = GL_STENCIL_INDEX; *type = GL_UNSIGNED_BYTE; return TRUE; /* OES_texture_stencil8 */
    case GL_DEPTH_COMPONENT16: *format = GL_DEPTH_COMPONENT; *type = GL_UNSIGNED_SHORT; return TRUE;
    case GL_DEPTH_COMPONENT24: *format = GL_DEPTH_COMPONENT; *type = GL_UNSIGNED_INT; return TRUE;
    case GL_DEPTH24_STENCIL8:  *format = GL_DEPTH_STENCIL_OES; *type = GL_UNSIGNED_INT_24_8_OES; return TRUE;
    default:                   return FALSE;
    }
}

/* ES 3.0's sized formats the library does not store yet (the rest of
 * item 8): GL_INVALID_ENUM would say they are none, so they are refused as
 * unsupported values the program can test for. */
static BOOL es3_sized(GLenum ifmt)
{
    return (ifmt >= GL_R8 && ifmt <= GL_RG32UI) || (ifmt >= GL_RGBA32UI && ifmt <= GL_RGB8I) ||
           ifmt == GL_R8_SNORM || ifmt == GL_RG8_SNORM || ifmt == GL_RGB8_SNORM || ifmt == GL_RGBA8_SNORM ||
           ifmt == GL_SRGB8 || ifmt == GL_SRGB8_ALPHA8 || ifmt == GL_RGB10_A2 || ifmt == GL_RGB10_A2UI ||
           ifmt == GL_R11F_G11F_B10F || ifmt == GL_RGB9_E5 || ifmt == GL_DEPTH_COMPONENT32F ||
           ifmt == GL_DEPTH32F_STENCIL8 || ifmt == GL_STENCIL_INDEX8;
}

static void tex_storage(struct OGLES3Context *ctx, GLenum target, GLsizei levels, GLenum ifmt, GLsizei width,
                        GLsizei height, GLsizei depth)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    GLenum format, type;
    BOOL layers = target == GL_TEXTURE_3D || target == GL_TEXTURE_2D_ARRAY || target == GL_TEXTURE_CUBE_MAP_ARRAY_OES;
    int l, k, max, n = 1, big;
    /* ES 3.0 8.18: compressed formats too (ETC2/EAC; S3TC; ASTC with
     * KHR_texture_compression_astc_ldr): levels of zeroed blocks, as
     * glCompressedTexImage2D keeps them (dxt_image); not ETC1 (Mesa's
     * _mesa_is_legal_tex_storage_format), no 3D textures (no ETC2 3D, no
     * sliced 3D ASTC). Found by m8_draw's ASTC levels test (2026-11-16). */
    ULONG bs = dxt_block_bytes(ifmt);
    /* GLES2 contexts: EXT_texture_storage's (2D, cube maps, OES_texture_3D's 3D) */
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    if (!ogles2_es3(ctx) && target == GL_TEXTURE_2D_ARRAY) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (target == GL_TEXTURE_RECTANGLE || target == GL_TEXTURE_2D_MULTISAMPLE ||
        target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES) { /* the latter's: glTexStorage*Multisample */
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!(t = bound(ctx, ts, target)))
        return;
    if (bs && ifmt != GL_ETC1_RGB8_OES && ((!etc2_format(ifmt) && !astc_format(ifmt)) || ogles2_es3(ctx))) {
        if (target == GL_TEXTURE_3D) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return;
        }
        format = ifmt; /* a compressed level's format, its type 0 (dxt_image's) */
        type = 0;
    } else if (stencil8_refused(ctx, ifmt, 0)) {
        return;
    } else if (!sized_storage(ifmt, &format, &type)) {
        ogles2_error(ctx, es3_sized(ifmt) ? GL_INVALID_OPERATION : GL_INVALID_ENUM);
        return;
    } else {
        bs = 0;
    }
    max = target == GL_TEXTURE_2D_ARRAY || target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ? 2048 : MAX_SIZE;
    if (levels < 1 || width < 1 || height < 1 || depth < 1 || width > MAX_SIZE || height > MAX_SIZE ||
        depth > max) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!cube_array_ok(ctx, target, width, height, depth))
        return;
    big = width > height ? width : height;
    if (target == GL_TEXTURE_3D && depth > big)
        big = depth;
    while (big > 1) {
        big >>= 1;
        n++;
    }
    /* more levels than the chain, the default texture, already immutable,
     * a cube map's square, depth in 3D textures */
    if (levels > n || !t->name || t->immutable_levels ||
        ((format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL_OES) && target == GL_TEXTURE_3D)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target == GL_TEXTURE_CUBE_MAP && width != height) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!before_change(ctx, ts, t))
        return;
    free_levels(t);
    if (layers && !faces_room(t, depth)) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (l = 0; l < levels; l++) {
        int w = width >> l ? width >> l : 1, h = height >> l ? height >> l : 1;
        int d = target == GL_TEXTURE_3D ? (depth >> l ? depth >> l : 1) : layers ? depth : 1;
        int nf = target == GL_TEXTURE_CUBE_MAP ? 6 : d;
        ULONG bytes = bs ? bdiv((ULONG)w, blk_w(ifmt)) * bdiv((ULONG)h, blk_h(ifmt)) * bs
                         : (ULONG)w * h * copy_bytes(class_of(format, type));
        for (k = 0; k < nf; k++) {
            UBYTE *img = ogles2_alloc_clear(bytes);
            if (!img) {
                ogles2_error(ctx, GL_OUT_OF_MEMORY);
                return;
            }
            if (bs)
                put_level(&t->f[k], l, img, w, h, format, 0, FALSE, 0, FALSE, format);
            else
                put_level(&t->f[k], l, img, w, h, format, type, FALSE, keep_sized(ifmt), TRUE, ifmt);
        }
        if (layers)
            t->d[l] = (UWORD)d;
    }
    if (!bs && class_of(format, type) != CLASS_RGBA8)
        ogles2_wide_seen |= wide_kept(format, type, keep_sized(ifmt));
    ctx->display.au_load = TRUE; /* ENV:OGLES3/Buffers auto */
    t->immutable_levels = (UBYTE)levels;
    t->es3_rules = TRUE;
    t->pver++; /* the levels the records name */
}

void ogles2_glTexStorage2D(struct OGLES3Context *ctx, GLenum target, GLsizei levels, GLenum internalformat,
                           GLsizei width, GLsizei height)
{
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP) {
        if (ogles2_es3_entry(ctx))
            ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    tex_storage(ctx, target, levels, internalformat, width, height, 1);
}

void ogles2_glTexStorage3D(struct OGLES3Context *ctx, GLenum target, GLsizei levels, GLenum internalformat,
                           GLsizei width, GLsizei height, GLsizei depth)
{
    if (target != GL_TEXTURE_3D && target != GL_TEXTURE_2D_ARRAY &&
        !(target == GL_TEXTURE_CUBE_MAP_ARRAY_OES && ogles2_es31(ctx))) {
        if (ogles2_es3_entry(ctx))
            ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    tex_storage(ctx, target, levels, internalformat, width, height, depth);
}

/* ES 3.1 8.8: a multisample texture (GL_TEXTURE_2D_MULTISAMPLE), errors in
 * Mesa's order (teximage.c's texture_image_multisample): 1 to 4 samples
 * give 4 (Mesa's st_texture_storage asks 2 for 1, V3D has 4 only); the storage
 * holds every sample (MS_SHIFT), sampled by texelFetch at sample i (the
 * compiler's lowering reads the 2x2 square) and rendered into by a 4x job
 * that stores them all (fbo.c). Sampler state is none: nearest. */
/* OES_texture_storage_multisample_2d_array: `depth` layers of them (one for
 * GL_TEXTURE_2D_MULTISAMPLE), each a face, as a 2D array's. */
static void tex_storage_ms(struct OGLES3Context *ctx, GLenum target, GLsizei samples, GLenum internalformat,
                           GLsizei width, GLsizei height, GLsizei depth, GLboolean fixedsamplelocations)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    GLenum format, type;
    BOOL none;
    UBYTE *img;
    int s, sw, sh, k;
    if (!ogles2_es31_entry(ctx) || !(ts = ts_get(ctx)))
        return;
    if (samples < 1) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!sized_storage(internalformat, &format, &type) || !ogles2_fbo_renderable_format(ctx, internalformat, &none)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (samples > 4 || none) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (width < 1 || height < 1 || depth < 1 || width > MAX_SIZE || height > MAX_SIZE || depth > MAX_LAYERS) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(t = bound(ctx, ts, target)))
        return;
    if (!t->name || t->immutable_levels) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    s = 4;
    sw = 2 * width;
    sh = 2 * height;
    if (!before_change(ctx, ts, t))
        return;
    free_levels(t);
    if (target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES && !faces_room(t, depth)) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (k = 0; k < depth; k++) {
        if (!(img = ogles2_alloc_clear((ULONG)sw * sh * copy_bytes(class_of(format, type))))) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
        put_level(&t->f[k], 0, img, sw, sh, format, type, FALSE, keep_sized(internalformat), TRUE, internalformat);
    }
    if (target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES)
        t->d[0] = (UWORD)depth;
    if (class_of(format, type) != CLASS_RGBA8)
        ogles2_wide_seen |= wide_class(format, type);
    t->samples = (UBYTE)s;
    t->fixed_samples = fixedsamplelocations ? GL_TRUE : GL_FALSE;
    t->s.min_filter = t->s.mag_filter = GL_NEAREST;
    t->immutable_levels = 1;
    t->es3_rules = TRUE;
    t->pver++;
}

void ogles2_glTexStorage2DMultisample(struct OGLES3Context *ctx, GLenum target, GLsizei samples,
                                      GLenum internalformat, GLsizei width, GLsizei height,
                                      GLboolean fixedsamplelocations)
{
    if (target != GL_TEXTURE_2D_MULTISAMPLE) {
        if (ogles2_es31_entry(ctx))
            ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    tex_storage_ms(ctx, target, samples, internalformat, width, height, 1, fixedsamplelocations);
}

void ogles2_glTexStorage3DMultisampleOES(struct OGLES3Context *ctx, GLenum target, GLsizei samples,
                                         GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth,
                                         GLboolean fixedsamplelocations)
{
    if (target != GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES) {
        if (ogles2_es31_entry(ctx))
            ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    tex_storage_ms(ctx, target, samples, internalformat, width, height, depth, fixedsamplelocations);
}

UBYTE ogles2_texture_samples(const struct OGLES3Texture *t, GLboolean *fixed)
{
    if (fixed)
        *fixed = t->samples ? t->fixed_samples : GL_TRUE;
    return t->samples;
}

/* ES 3.0's compressed 2D arrays (3.8.6): ETC2/EAC (and S3TC) layers, each
 * kept as its blocks; a 3D texture is GL_INVALID_OPERATION. */
void ogles2_glCompressedTexImage3D(struct OGLES3Context *ctx, GLenum target, GLint level, GLenum internalformat,
                                   GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize,
                                   const void *data)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    ULONG bs, layer;
    int k;
    if (!tex3d_entry(ctx, target) || !(ts = ts_get(ctx)) || !(t = image_texture_3d(ctx, ts, target)))
        return;
    if (!(bs = dxt_block_bytes(internalformat)) || internalformat == GL_ETC1_RGB8_OES) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (target == GL_TEXTURE_3D) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    layer = bdiv((ULONG)width, blk_w(internalformat)) * bdiv((ULONG)height, blk_h(internalformat)) * bs;
    if (width < 0 || height < 0 || depth < 0 || border || level < 0 || level >= MAX_LEVELS ||
        width > (MAX_SIZE >> level) || height > (MAX_SIZE >> level) || depth > MAX_LAYERS ||
        imageSize != (GLsizei)(layer * (ULONG)depth)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!cube_array_ok(ctx, target, width, height, depth))
        return;
    if (t->immutable_levels) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!unpack_source(ctx, &data, (ULONG)imageSize, 1))
        return;
    if (!before_change(ctx, ts, t))
        return;
    t->es3_rules = TRUE;
    if (!faces_room(t, depth)) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (k = 0; k < depth; k++) {
        UBYTE *img = !layer ? 0 : data ? AllocVec(layer, MEMF_ANY) : ogles2_alloc_clear(layer);
        if (layer && !img) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            depth = k;
            break;
        }
        if (img && data)
            CopyMem((UBYTE *)data + (ULONG)k * layer, img, layer);
        if (!(t->f[k].defined & (1UL << level)))
            ctx->display.au_load = TRUE; /* ENV:OGLES3/Buffers auto */
        put_level(&t->f[k], level, img, width, height, internalformat, 0, data != 0, 0, FALSE, internalformat);
    }
    for (k = depth; k < t->nf; k++)
        drop_level(&t->f[k], level);
    t->d[level] = (UWORD)depth;
    free_gpu(t); /* made again at the first use */
}

void ogles2_glCompressedTexSubImage3D(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset,
                                      GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth,
                                      GLenum format, GLsizei imageSize, const void *data)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    struct OGLES3Face *f;
    ULONG bs, bw, bh, row, j, layer, kw, kh;
    int k;
    BOOL stored;
    if (!tex3d_entry(ctx, target) || !(ts = ts_get(ctx)) || !(t = image_texture_3d(ctx, ts, target)))
        return;
    if (!(bs = dxt_block_bytes(format)) || format == GL_ETC1_RGB8_OES) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (target == GL_TEXTURE_3D) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (level < 0 || level >= MAX_LEVELS || xoffset < 0 || yoffset < 0 || zoffset < 0 || width < 0 || height < 0 ||
        depth < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    f = &t->f[0];
    if (!(f->defined & (1UL << level))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    kw = blk_w(format);
    kh = blk_h(format);
    bw = bdiv((ULONG)width, kw);
    bh = bdiv((ULONG)height, kh);
    layer = bw * bh * bs;
    if (xoffset + width > f->w[level] || yoffset + height > f->h[level] || zoffset + depth > t->d[level] ||
        imageSize != (GLsizei)(layer * (ULONG)depth)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (format != f->format[level] || (ULONG)xoffset % kw || (ULONG)yoffset % kh ||
        ((ULONG)width % kw && xoffset + width != f->w[level]) || ((ULONG)height % kh && yoffset + height != f->h[level])) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!unpack_source(ctx, &data, (ULONG)imageSize, 1))
        return;
    if (!width || !height || !depth || !data)
        return;
    if (!before_change(ctx, ts, t))
        return;
    row = bdiv(f->w[level], kw) * bs;
    stored = t->gpu && level < t->gpu->num_levels && consistent(f, level) && depth_ok(t, level);
    for (k = zoffset; k < zoffset + depth; k++) {
        struct OGLES3Face *fk = &t->f[k];
        const UBYTE *src = (const UBYTE *)data + (ULONG)(k - zoffset) * layer;
        for (j = 0; j < bh; j++)
            CopyMem((APTR)(src + j * bw * bs),
                    fk->shadow[level] + ((ULONG)yoffset / kh + j) * row + (ULONG)xoffset / kw * bs, bw * bs);
        fk->blank &= ~(1UL << level);
        if (stored)
            store_box(t, k, level, src, xoffset, yoffset, width, height);
    }
    if (!stored && !t->gpu && ctx->v3d && !upload_all(t))
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
}

/* ---- copies from the framebuffer (glCopyTexImage2D, glCopyTexSubImage2D) ----
 * The region is read as glReadPixels reads it (the open job rendered first,
 * rows bottom-up, which is a texture's row order too), then given to
 * glTexImage2D/glTexSubImage2D, so targets, levels and errors are theirs.
 * The default framebuffer is RGBA8, from which every GLES2 format may be
 * copied (GLES 2.0 3.8.2, table 3.15). */

static int base_components(GLenum format)
{
    switch (format) {
    case GL_ALPHA: case GL_LUMINANCE: return 1;
    case GL_LUMINANCE_ALPHA:          return 2;
    case GL_RGB:                      return 3;
    case GL_RGBA:                     return 4;
    default:                          return 0;
    }
}

/* width x height pixels from (x, y) as `format` bytes, tightly packed
 * (unpack alignment 1): LUMINANCE takes red, ALPHA alpha, RGB drops alpha
 * (table 3.15). Pixels outside the framebuffer read as 0. */
static UBYTE *read_region(struct OGLES3Context *ctx, GLint x, GLint y, GLsizei width, GLsizei height,
                          GLenum format)
{
    ULONG n = (ULONG)width * height, i;
    int c = base_components(format);
    UBYTE *rgba = ogles2_alloc_clear(n * 4 + 1), *out;
    struct OGLES3PixelStore pack = ctx->pack;
    if (!rgba)
        return 0;
    memset(&ctx->pack, 0, sizeof(ctx->pack));
    ctx->pack.alignment = 1;
    ctx->pack.own = TRUE;
    ogles2_glReadPixels(ctx, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    ctx->pack = pack;
    out = rgba; /* converted in place: each pixel only shrinks */
    for (i = 0; i < n; i++) {
        const UBYTE *s = rgba + i * 4;
        UBYTE *d = out + i * c;
        UBYTE r = s[0], g = s[1], b = s[2], a = s[3];
        switch (format) {
        case GL_ALPHA:           d[0] = a; break;
        case GL_LUMINANCE:       d[0] = r; break;
        case GL_LUMINANCE_ALPHA: d[0] = r; d[1] = a; break;
        case GL_RGB:             d[0] = r; d[1] = g; d[2] = b; break;
        default:                 d[0] = r; d[1] = g; d[2] = b; d[3] = a; break;
        }
    }
    return out;
}

static void copy_tex_image(struct OGLES3Context *ctx, GLenum target, GLint level, GLenum internalformat, GLint x,
                           GLint y, GLsizei width, GLsizei height, GLint border);
static void copy_tex_sub_image(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                               GLint x, GLint y, GLsizei width, GLsizei height);

/* ES 3.0: from the read framebuffer (fbo.c, ogles2_fbo_read_begin). */
void ogles2_glCopyTexImage2D(struct OGLES3Context *ctx, GLenum target, GLint level,
                             GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height,
                             GLint border)
{
    struct OGLES3Framebuffer *saved;
    if (!ogles2_context_valid(ctx))
        return;
    saved = ogles2_fbo_read_begin(ctx);
    copy_tex_image(ctx, target, level, internalformat, x, y, width, height, border);
    ogles2_fbo_read_end(ctx, saved);
}

void ogles2_glCopyTexSubImage2D(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset,
                                GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height)
{
    struct OGLES3Framebuffer *saved;
    if (!ogles2_context_valid(ctx))
        return;
    saved = ogles2_fbo_read_begin(ctx);
    copy_tex_sub_image(ctx, target, level, xoffset, yoffset, x, y, width, height);
    ogles2_fbo_read_end(ctx, saved);
}

static void copy_tex_image(struct OGLES3Context *ctx, GLenum target, GLint level, GLenum internalformat, GLint x,
                           GLint y, GLsizei width, GLsizei height, GLint border)
{
    UBYTE *img;
    struct OGLES3PixelStore unpack;
    GLenum ifmt = internalformat; /* the level's: in an ES 3 context as given, to go with glTexImage2D's */
    if (!ogles2_context_valid(ctx))
        return;
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_RECTANGLE && !face_target(target)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (sized_color_base(internalformat)) /* OES_required_internalformat */
        internalformat = sized_color_base(internalformat);
    if (!ogles2_es3(ctx))
        ifmt = internalformat;
    if (!base_components(internalformat)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (width < 0 || height < 0 || border != 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!ogles2_fbo_read_ready(ctx)) /* GL_INVALID_FRAMEBUFFER_OPERATION, multisampled */
        return;
    /* RGB and RGBA on the GPU (copy.c): the level made empty, as
     * glTexImage2D makes it (its errors are glTexImage2D's), then the
     * region drawn into it. */
    if ((internalformat == GL_RGB || internalformat == GL_RGBA) && width > 0 && height > 0 &&
        ctx->error == GL_NO_ERROR && ctx->v3d && !(ctx->probe & OGLES3_PROBE_CPU_COPY)) {
        struct OGLES3TexState *ts;
        struct OGLES3Texture *t;
        int k;
        ogles2_glTexImage2D(ctx, target, level, (GLint)ifmt, width, height, 0, internalformat, GL_UNSIGNED_BYTE, 0);
        if (ctx->error != GL_NO_ERROR)
            return;
        if ((ts = ts_get(ctx)) && (t = image_texture(ctx, ts, target, level, &k)) &&
            ogles2_copy_gpu(ctx, t, k, level, 0, 0, x, y, width, height))
            return;
    }
    if (!(img = read_region(ctx, x, y, width, height, internalformat))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    unpack_tight(ctx, &unpack);
    ogles2_glTexImage2D(ctx, target, level, (GLint)ifmt, width, height, 0, internalformat, GL_UNSIGNED_BYTE, img);
    ctx->unpack = unpack;
    FreeVec(img);
}

static void copy_tex_sub_image(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                               GLint x, GLint y, GLsizei width, GLsizei height)
{
    UBYTE *img;
    struct OGLES3PixelStore unpack;
    GLenum fmt;
    if (!ogles2_context_valid(ctx))
        return;
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_RECTANGLE && !face_target(target)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (width < 0 || height < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!ogles2_fbo_read_ready(ctx)) /* GL_INVALID_FRAMEBUFFER_OPERATION, multisampled */
        return;
    /* In the level's own format, so the conversion is table 3.15's (a
     * LUMINANCE texture takes red); glTexSubImage2D reports a level that
     * does not exist. */
    {
        struct OGLES3TexState *ts = ts_get(ctx);
        struct OGLES3Texture *t;
        const struct OGLES3Face *f;
        int k;
        if (!ts || !(t = image_texture(ctx, ts, target, level, &k)))
            return;
        f = &t->f[k];
        fmt = level >= 0 && level < MAX_LEVELS ? f->format[level] : 0;
        if (!base_components(fmt))
            fmt = GL_RGBA; /* an undefined level: glTexSubImage2D refuses it */
        /* On the GPU (copy.c) when glTexSubImage2D would take the copy: a
         * level of its own, the region inside it, a format a render target
         * holds and RGBA bytes fill (not half-float: glTexSubImage2D takes
         * no bytes into a float level). */
        if (width > 0 && height > 0 && level >= 0 && level < MAX_LEVELS && (f->defined & (1UL << level)) &&
            xoffset >= 0 && yoffset >= 0 && xoffset + width <= f->w[level] && yoffset + height <= f->h[level] &&
            level_class(f, level) == CLASS_RGBA8 &&
            ogles2_copy_gpu(ctx, t, k, level, xoffset, yoffset, x, y, width, height))
            return;
    }
    if (!width || !height) { /* nothing to copy; the level and offsets are still checked */
        ogles2_glTexSubImage2D(ctx, target, level, xoffset, yoffset, width, height, fmt,
                               GL_UNSIGNED_BYTE, 0);
        return;
    }
    if (!(img = read_region(ctx, x, y, width, height, fmt))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    unpack_tight(ctx, &unpack);
    ogles2_glTexSubImage2D(ctx, target, level, xoffset, yoffset, width, height, fmt,
                           GL_UNSIGNED_BYTE, img);
    ctx->unpack = unpack;
    FreeVec(img);
}

/* ES 3.0: a layer of a 2D array, a slice of a 3D texture, from the read
 * framebuffer as glCopyTexSubImage2D copies on the CPU: in the level's
 * format, through glTexSubImage3D (its errors; so only levels that take
 * bytes: not float, integer or packed ones). */
void ogles2_glCopyTexSubImage3D(struct OGLES3Context *ctx, GLenum target, GLint level, GLint xoffset,
                                GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height)
{
    struct OGLES3Framebuffer *saved;
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    struct OGLES3PixelStore unpack;
    GLenum fmt = GL_RGBA;
    UBYTE *img = 0;
    if (!tex3d_entry(ctx, target) || !(ts = ts_get(ctx)) || !(t = image_texture_3d(ctx, ts, target)))
        return;
    if (level < 0 || level >= MAX_LEVELS || width < 0 || height < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if ((t->f[0].defined & (1UL << level)) && base_components(t->f[0].format[level]))
        fmt = t->f[0].format[level];
    saved = ogles2_fbo_read_begin(ctx);
    if (ogles2_fbo_read_ready(ctx)) {
        if (width && height && !(img = read_region(ctx, x, y, width, height, fmt))) {
            ogles2_fbo_read_end(ctx, saved);
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
        unpack_tight(ctx, &unpack);
        ogles2_glTexSubImage3D(ctx, target, level, xoffset, yoffset, zoffset, width, height, 1, fmt,
                               GL_UNSIGNED_BYTE, img);
        ctx->unpack = unpack;
    }
    ogles2_fbo_read_end(ctx, saved);
    if (img)
        FreeVec(img);
}

/* ---- compressed textures ----
 * OES_compressed_ETC1_RGB8_texture, S3TC (DXT1, DXT3, DXT5; M7 step 3) and
 * ES 3.0's ETC2/EAC (stage B item 9): kept as given, in RAM and on the GPU,
 * which samples BC1-BC3 and ETC2/EAC itself (ETC1 as RGB8_ETC2, of which
 * it is a subset); no TexSubImage may change an ETC1 level.
 * glCompressedTexSubImage2D (and 3D, for arrays) replaces whole
 * blocks; glTexSubImage2D, glCopyTexSubImage2D (another format: refused by
 * glTexSubImage2D) and glGenerateMipmap give GL_INVALID_OPERATION, and a
 * framebuffer object cannot draw into one (not colour-renderable). */

/* Level `level` of an S3TC texture: `bytes` of blocks (data 0: zeros). */
static void dxt_image(struct OGLES3Context *ctx, struct OGLES3TexState *ts, GLenum target, GLint level,
                      GLenum format, GLsizei width, GLsizei height, ULONG bytes, const void *data)
{
    struct OGLES3Texture *t;
    UBYTE *img;
    int k;
    if (width > (MAX_SIZE >> level) || height > (MAX_SIZE >> level) || (face_target(target) && width != height)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(t = image_texture(ctx, ts, target, level, &k)))
        return;
    if (t->immutable_levels) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!before_change(ctx, ts, t))
        return;
    img = !bytes ? 0 : data ? AllocVec(bytes, MEMF_ANY) : ogles2_alloc_clear(bytes);
    if (bytes && !img) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    if (img && data)
        CopyMem((APTR)data, img, bytes);
    set_level(ctx, t, k, level, img, width, height, format, 0, data != 0, 0, FALSE, format, FALSE);
}

void ogles2_glCompressedTexImage2D(struct OGLES3Context *ctx, GLenum target, GLint level,
                                   GLenum internalformat, GLsizei width, GLsizei height, GLint border,
                                   GLsizei imageSize, const void *data)
{
    struct OGLES3TexState *ts;
    ULONG bw, bh, bs;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    if (target != GL_TEXTURE_2D && !face_target(target)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    bs = dxt_block_bytes(internalformat);
    if (!bs || ((etc2_format(internalformat) || astc_format(internalformat)) && !ogles2_es3(ctx))) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    bw = bdiv((ULONG)width, blk_w(internalformat));
    bh = bdiv((ULONG)height, blk_h(internalformat));
    if (width < 0 || height < 0 || border != 0 || level < 0 || level >= MAX_LEVELS ||
        imageSize != (GLsizei)(bw * bh * bs)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!unpack_source(ctx, &data, (ULONG)imageSize, 1))
        return;
    /* S3TC, ETC1 and ETC2/EAC are kept and sampled as their blocks */
    dxt_image(ctx, ts, target, level, internalformat, width, height, (ULONG)imageSize, data);
}

void ogles2_glCompressedTexSubImage2D(struct OGLES3Context *ctx, GLenum target, GLint level,
                                      GLint xoffset, GLint yoffset, GLsizei width, GLsizei height,
                                      GLenum format, GLsizei imageSize, const void *data)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    struct OGLES3Face *f;
    ULONG bs, bw, bh, row, j, kw, kh;
    int k;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    bs = dxt_block_bytes(format);
    if ((target != GL_TEXTURE_2D && !face_target(target)) || !bs ||
        ((etc2_format(format) || astc_format(format)) && !ogles2_es3(ctx))) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    /* The order of the checks is dEQP's (negative_api.texture): values
     * first, then the level, its bounds and size; the format and the block
     * bounds last. */
    if (level < 0 || level >= MAX_LEVELS || xoffset < 0 || yoffset < 0 || width < 0 || height < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(t = image_texture(ctx, ts, target, level, &k)))
        return;
    f = &t->f[k];
    if (!(f->defined & (1UL << level))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    kw = blk_w(format);
    kh = blk_h(format);
    bw = bdiv((ULONG)width, kw);
    bh = bdiv((ULONG)height, kh);
    if (xoffset + width > f->w[level] || yoffset + height > f->h[level] ||
        imageSize != (GLsizei)(bw * bh * (bs ? bs : 8))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    /* OES_compressed_ETC1_RGB8_texture: ETC1 images cannot be updated; S3TC
     * (EXT_texture_compression_s3tc) and ETC2/EAC (ES 3.0): the level's own
     * format, whole blocks (a box may end at the level's edge). */
    if (format == GL_ETC1_RGB8_OES || format != f->format[level] || (ULONG)xoffset % kw || (ULONG)yoffset % kh ||
        ((ULONG)width % kw && xoffset + width != f->w[level]) || ((ULONG)height % kh && yoffset + height != f->h[level])) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!unpack_source(ctx, &data, (ULONG)imageSize, 1))
        return;
    if (!width || !height || !data)
        return;
    if (!before_change(ctx, ts, t))
        return;
    row = bdiv(f->w[level], kw) * bs;
    for (j = 0; j < bh; j++)
        CopyMem((UBYTE *)data + j * bw * bs, f->shadow[level] + ((ULONG)yoffset / kh + j) * row + (ULONG)xoffset / kw * bs,
                bw * bs);
    f->blank &= ~(1UL << level);
    if (t->gpu && level < t->gpu->num_levels && consistent(f, level))
        store_box(t, k, level, (const UBYTE *)data, xoffset, yoffset, width, height);
    else if (!t->gpu && ctx->v3d && !upload_all(t)) /* renamed: a new copy, whole */
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
}

/* ---- EXT_/OES_copy_image (ES 3.2 plan item 5) ----
 * glCopyImageSubData between textures, on the CPU: the texels' bits as the
 * application gives them (the format and type that take a format's texels
 * bit for bit, `nc` components of `cs` bytes in this machine's order; a
 * packed format one of 4), read from the source's RAM copy through the GPU's
 * byte order (pack, pack_wide) and given to the destination as
 * glTexSubImage takes them (convert), so a copy between formats of a view
 * class reinterprets them as dEQP's references do on a big-endian machine.
 * The same format both sides: the RAM copy's texels as they are (every
 * format, depth and RGB565 too). A compressed format's blocks are a 64- or
 * 128-bit format's texels (ES 3.2 table 8.27). Renderbuffers and
 * multisample textures are not copied (GL_INVALID_OPERATION, logged). */
struct copy_fmt
{
    GLenum sized, format, type;
    UBYTE nc, cs, bits;             /* bits: the view class (ES 3.2 table 8.26) */
};

static const struct copy_fmt copy_fmts[] = {
    {GL_RGBA32F, GL_RGBA, GL_FLOAT, 4, 4, 128},
    {GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, 4, 4, 128},
    {GL_RGBA32I, GL_RGBA_INTEGER, GL_INT, 4, 4, 128},
    {GL_RGB32F, GL_RGB, GL_FLOAT, 3, 4, 96},
    {GL_RGB32UI, GL_RGB_INTEGER, GL_UNSIGNED_INT, 3, 4, 96},
    {GL_RGB32I, GL_RGB_INTEGER, GL_INT, 3, 4, 96},
    {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT_OES, 4, 2, 64},
    {GL_RG32F, GL_RG, GL_FLOAT, 2, 4, 64},
    {GL_RGBA16UI, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, 4, 2, 64},
    {GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT, 2, 4, 64},
    {GL_RGBA16I, GL_RGBA_INTEGER, GL_SHORT, 4, 2, 64},
    {GL_RG32I, GL_RG_INTEGER, GL_INT, 2, 4, 64},
    {GL_RGB16F, GL_RGB, GL_HALF_FLOAT_OES, 3, 2, 48},
    {GL_RGB16UI, GL_RGB_INTEGER, GL_UNSIGNED_SHORT, 3, 2, 48},
    {GL_RGB16I, GL_RGB_INTEGER, GL_SHORT, 3, 2, 48},
    {GL_RG16F, GL_RG, GL_HALF_FLOAT_OES, 2, 2, 32},
    {GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV, 1, 4, 32},
    {GL_R32F, GL_RED, GL_FLOAT, 1, 4, 32},
    {GL_RGB10_A2UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT_2_10_10_10_REV, 1, 4, 32},
    {GL_RGBA8UI, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, 4, 1, 32},
    {GL_RG16UI, GL_RG_INTEGER, GL_UNSIGNED_SHORT, 2, 2, 32},
    {GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, 1, 4, 32},
    {GL_RGBA8I, GL_RGBA_INTEGER, GL_BYTE, 4, 1, 32},
    {GL_RG16I, GL_RG_INTEGER, GL_SHORT, 2, 2, 32},
    {GL_R32I, GL_RED_INTEGER, GL_INT, 1, 4, 32},
    {GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, 1, 4, 32},
    {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, 1, 32},
    {GL_RGBA8_SNORM, GL_RGBA, GL_BYTE, 4, 1, 32},
    {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, 1, 32},
    {GL_RGB9_E5, GL_RGB, GL_UNSIGNED_INT_5_9_9_9_REV, 1, 4, 32},
    {GL_RGB8, GL_RGB, GL_UNSIGNED_BYTE, 3, 1, 24},
    {GL_RGB8_SNORM, GL_RGB, GL_BYTE, 3, 1, 24},
    {GL_SRGB8, GL_RGB, GL_UNSIGNED_BYTE, 3, 1, 24},
    {GL_RGB8UI, GL_RGB_INTEGER, GL_UNSIGNED_BYTE, 3, 1, 24},
    {GL_RGB8I, GL_RGB_INTEGER, GL_BYTE, 3, 1, 24},
    {GL_R16F, GL_RED, GL_HALF_FLOAT_OES, 1, 2, 16},
    {GL_RG8UI, GL_RG_INTEGER, GL_UNSIGNED_BYTE, 2, 1, 16},
    {GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 1, 2, 16},
    {GL_RG8I, GL_RG_INTEGER, GL_BYTE, 2, 1, 16},
    {GL_R16I, GL_RED_INTEGER, GL_SHORT, 1, 2, 16},
    {GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 2, 1, 16},
    {GL_RG8_SNORM, GL_RG, GL_BYTE, 2, 1, 16},
    {GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, 1, 1, 8},
    {GL_R8I, GL_RED_INTEGER, GL_BYTE, 1, 1, 8},
    {GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1, 1, 8},
    {GL_R8_SNORM, GL_RED, GL_BYTE, 1, 1, 8},
};

static const struct copy_fmt *copy_fmt_of(GLenum sized)
{
    ULONG k;
    for (k = 0; k < sizeof(copy_fmts) / sizeof(copy_fmts[0]); k++)
        if (copy_fmts[k].sized == sized)
            return &copy_fmts[k];
    return 0;
}

/* A level's internal format as copy_image compares them: as given, an
 * unsized RGB or RGBA (GLES2's) as the sized one it stores; the luminance
 * and alpha formats stay theirs (compatible with themselves only). */
static GLenum level_sized(const struct OGLES3Face *f, int l)
{
    GLenum i = f->ifmt[l] ? f->ifmt[l] : f->format[l];
    if (i == GL_RGB || i == GL_RGBA) {
        GLenum s = f->sized[l] ? f->sized[l] : unsized_as_sized(i, f->type[l]);
        return s ? s : i;
    }
    return i;
}

/* The object glCopyImageSubData names (Mesa's prepare_target_err, its
 * order of checks): its texture, else 0 with the error set. */
static struct OGLES3Texture *copy_object(struct OGLES3Context *ctx, GLuint name, GLenum target, GLint level,
                                         GLint z, GLsizei depth)
{
    static BOOL warned;
    struct OGLES3Texture *t;
    int first, last, i;
    if (!name) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    switch (target) {
    case GL_RENDERBUFFER:
    case GL_TEXTURE_2D:
    case GL_TEXTURE_3D:
    case GL_TEXTURE_CUBE_MAP:
    case GL_TEXTURE_2D_ARRAY:
    case GL_TEXTURE_2D_MULTISAMPLE:
    case GL_TEXTURE_CUBE_MAP_ARRAY_OES:
    case GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES:
        break;
    default:
        ogles2_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
    /* A colour renderbuffer: its hidden texture's one level (fbo.c) */
    if (target == GL_RENDERBUFFER) {
        if (!ogles2_glIsRenderbuffer(ctx, name)) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return 0;
        }
        if (level != 0) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return 0;
        }
        if ((t = ogles2_fbo_rb_color(ctx, name)) && (t->gpu || upload_all(t)) && (t->f[0].defined & 1))
            return t;
    }
    if (target == GL_RENDERBUFFER || target == GL_TEXTURE_2D_MULTISAMPLE ||
        target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES) {
        if (target != GL_RENDERBUFFER && !ogles2_texture_get(ctx, name)) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return 0;
        }
        if (!warned) {
            warned = TRUE;
            ogles2_log("glCopyImageSubData: depth, stencil and multisample renderbuffers and multisample "
                       "textures are not copied (GL_INVALID_OPERATION; logged once)");
        }
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return 0;
    }
    if (!(t = ogles2_texture_get(ctx, name))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    /* Mesa's copyimage.c: complete aside from the formats' rules (an
     * integer texture with the default linear filters still copies): the
     * mip chain if the filter mipmaps, else the base level. */
    if (!t->target || (!t->gpu && !upload_all(t)) ||
        !complete(t, mipmapped(t->s.min_filter) ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST, GL_NEAREST, &first, &last)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return 0;
    }
    if (t->target != target) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
    if (level < 0 || level >= MAX_LEVELS) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    if (target == GL_TEXTURE_CUBE_MAP) {
        if (z < 0 || z >= 6) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return 0;
        }
        for (i = 0; i < depth; i++)
            if (z + i >= 6 || !(t->f[z + i].defined & (1UL << level))) {
                ogles2_error(ctx, GL_INVALID_VALUE); /* a missing face */
                return 0;
            }
    }
    if (!(t->f[0].defined & (1UL << level))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    return t;
}

/* ---- glCopyImageSubData on the GPU: depth, stencil and multisample
 * images, which have no RAM copy to copy through (renderbuffers) or whose
 * RAM copy is not their texels (4x textures: every sample), copied tile-
 * wise: each layer's box untiled from the source's image and tiled into
 * the destination's (v3d_load_tiled_image, v3d_store_tiled_image; raster
 * rows as they are), the jobs of every context of the share group
 * rendered first, a destination texture's levels marked rendered (their
 * RAM copy read back when the CPU needs it). The same bytes a texel: a
 * depth or stencil format to itself only, a colour one by its view class;
 * the same samples. ---- */

/* Level l of t's image for a copy, and a DEPTH32F_STENCIL8's or a stencil
 * texture's S8 image (*n 2: depth then S8; a stencil texture: the S8 only). */
BOOL ogles2_texture_copy_img(struct OGLES3Context *ctx, struct OGLES3Texture *t, int l, struct OGLES3CopyImg *img,
                             int *n)
{
    const struct OGLES3Face *f = &t->f[0];
    const V3DTexture *g;
    BOOL ms = t->target == GL_TEXTURE_2D_MULTISAMPLE || t->target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES;
    BOOL s8only = f->format[l] == GL_STENCIL_INDEX, d32s8 = f->type[l] == GL_FLOAT_32_UNSIGNED_INT_24_8_REV;
    int c = level_class(f, l), k;
    if (l < 0 || l >= MAX_LEVELS || !(f->defined & (1UL << l)) || ((!t->gpu || l >= t->gpu->num_levels) && !upload_all(t)) ||
        !(g = t->gpu) || l >= g->num_levels)
        return FALSE;
    memset(img, 0, sizeof(*img) * 2);
    img[0].base = V3D_ALIGN_UP((v3d_uintptr)g->texture_mem.hostptr, 256) + g->levels[l].offset;
    img[0].layer_bytes = t->target == GL_TEXTURE_3D ? (ULONG)g->levels[l].padded_h * g->levels[l].stride : t->face_stride;
    img[0].stride = g->levels[l].stride;
    img[0].padded_h = g->levels[l].padded_h;
    img[0].tiling = g->levels[l].tiling_format;
    img[0].cpp = t->cpp;
    img[0].zs = c == CLASS_DEPTH16 || c == CLASS_DEPTH24 || s8only;
    *n = 1;
    if (s8only || d32s8) { /* the S8 image: what the samplers and jobs read */
        struct OGLES3Surface s;
        k = s8only ? 0 : 1;
        if (!ogles2_texture_s8_surface(ctx, t, 0, l, &s))
            return FALSE;
        img[k].base = s.addr;
        img[k].layer_bytes = s.bytes;
        img[k].padded_h = s.ub * 2 * v3d_utile_height(1);
        img[k].stride = img[k].padded_h ? s.bytes / img[k].padded_h : 0;
        img[k].tiling = V3D_MEMORY_FORMAT_UIF_NO_XOR;
        img[k].cpp = 1;
        img[k].zs = TRUE;
        *n = k + 1;
    }
    for (k = 0; k < *n; k++) {
        img[k].scale = ms ? 2 : 1;
        img[k].w = (UWORD)(f->w[l] / img[k].scale);
        img[k].h = (UWORD)(f->h[l] / img[k].scale);
        img[k].layers = (UWORD)faces_at(t, l);
        img[k].ifmt = level_sized(f, l);
        img[k].tex = t;
        img[k].level = (UBYTE)l;
    }
    return TRUE;
}

/* One layer's box of one image into another (both the same texels). */
static BOOL move_box(const struct OGLES3CopyImg *s, ULONG sbase, int sx, int sy, const struct OGLES3CopyImg *d,
                     ULONG dbase, int dx, int dy, int w, int h)
{
    ULONG row = (ULONG)w * s->cpp, len;
    UBYTE *buf = AllocVec(row * (ULONG)h + 4, MEMF_ANY);
    v3d_texture_box b;
    int j;
    if (!buf)
        return FALSE;
    len = s->layer_bytes ? s->layer_bytes : s->stride * s->padded_h;
    CachePostDMA((APTR)sbase, &len, 0); /* the GPU's bytes, not a cache line's */
    b.z = 0;
    b.depth = 1;
    b.width = w;
    b.height = h;
    b.x = sx;
    b.y = sy;
    if (s->tiling == V3D_MEMORY_FORMAT_RASTER)
        for (j = 0; j < h; j++)
            CopyMem((APTR)(sbase + (ULONG)(sy + j) * s->stride + (ULONG)sx * s->cpp), buf + (ULONG)j * row, row);
    else
        v3d_load_tiled_image(buf, row, (void *)sbase, s->stride, (enum v3d_memory_format)s->tiling, s->cpp,
                             s->padded_h, &b);
    b.x = dx;
    b.y = dy;
    if (d->tiling == V3D_MEMORY_FORMAT_RASTER)
        for (j = 0; j < h; j++)
            CopyMem(buf + (ULONG)j * row, (APTR)(dbase + (ULONG)(dy + j) * d->stride + (ULONG)dx * d->cpp), row);
    else
        v3d_store_tiled_image((void *)dbase, d->stride, buf, row, (enum v3d_memory_format)d->tiling, d->cpp,
                              d->padded_h, &b);
    FreeVec(buf);
    return TRUE;
}

static BOOL copy_compatible(GLenum a, GLenum b);

/* A copy object's GPU image(s): a renderbuffer's, a texture's level's. */
static BOOL copy_img_of(struct OGLES3Context *ctx, GLuint name, GLenum target, GLint level, struct OGLES3CopyImg *img,
                        int *n)
{
    struct OGLES3Texture *t;
    if (target == GL_RENDERBUFFER) {
        if (level) {
            ogles2_error(ctx, GL_INVALID_VALUE);
            return FALSE;
        }
        if (ogles2_fbo_rb_copy(ctx, name, 0, n) == 1) { /* a colour one of one sample: its hidden texture */
            if (!(t = ogles2_fbo_rb_color(ctx, name)) || !ogles2_texture_copy_img(ctx, t, 0, img, n)) {
                ogles2_error(ctx, GL_INVALID_OPERATION);
                return FALSE;
            }
            return TRUE;
        }
        if (ogles2_fbo_rb_copy(ctx, name, img, n) != 2) {
            ogles2_error(ctx, ogles2_glIsRenderbuffer(ctx, name) ? GL_INVALID_OPERATION : GL_INVALID_VALUE);
            return FALSE;
        }
        return TRUE;
    }
    if (!(t = ogles2_texture_get(ctx, name)) || !t->target) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return FALSE;
    }
    if (t->target != target) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return FALSE;
    }
    if (level < 0 || level >= MAX_LEVELS || !(t->f[0].defined & (1UL << level))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return FALSE;
    }
    if (!ogles2_texture_copy_img(ctx, t, level, img, n)) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return FALSE;
    }
    return TRUE;
}

/* A side the RAM copies cannot copy: a renderbuffer but a colour one of one
 * sample, or a multisample texture. */
static BOOL copy_needs_gpu(struct OGLES3Context *ctx, GLuint name, GLenum target)
{
    if (target == GL_RENDERBUFFER)
        return ogles2_fbo_rb_copy(ctx, name, 0, 0) == 2;
    return target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES;
}

static void copy_gpu(struct OGLES3Context *ctx, GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX,
                     GLint srcY, GLint srcZ, GLuint dstName, GLenum dstTarget, GLint dstLevel, GLint dstX, GLint dstY,
                     GLint dstZ, GLsizei w, GLsizei h, GLsizei depth)
{
    struct OGLES3CopyImg s[2], d[2];
    struct OGLES3Context *m;
    int ns, nd, z, k;
    if (!ctx->v3d) /* a state-only context: no GPU images */
        return;
    if (!copy_img_of(ctx, srcName, srcTarget, srcLevel, s, &ns) || !copy_img_of(ctx, dstName, dstTarget, dstLevel, d, &nd))
        return;
    /* Mesa's check_region_bounds, in pixels (a renderbuffer one layer) */
    if (w < 0 || h < 0 || depth < 0 || srcX < 0 || srcY < 0 || srcZ < 0 || dstX < 0 || dstY < 0 || dstZ < 0 ||
        srcX + w > s[0].w || srcY + h > s[0].h || srcZ + depth > s[0].layers || dstX + w > d[0].w ||
        dstY + h > d[0].h || dstZ + depth > d[0].layers) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    /* the same samples; a depth or stencil format to itself, a colour one by
     * its view class (the same bytes a texel) */
    if (s[0].scale != d[0].scale || ns != nd || s[0].cpp != d[0].cpp ||
        (s[0].zs || d[0].zs ? s[0].ifmt != d[0].ifmt : !copy_compatible(s[0].ifmt, d[0].ifmt))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!w || !h || !depth)
        return;
    for (m = ctx->share->first; m; m = m->share_next) /* every job that draws or reads them rendered */
        if (m->v3d) {
            ogles2_job_flush(m, FALSE);
            ogles2_job_finish(m);
        }
    for (z = 0; z < depth; z++)
        for (k = 0; k < ns; k++) {
            int sc = s[k].scale;
            if (!move_box(&s[k], s[k].base + (ULONG)(srcZ + z) * s[k].layer_bytes, srcX * sc, srcY * sc, &d[k],
                          d[k].base + (ULONG)(dstZ + z) * d[k].layer_bytes, dstX * sc, dstY * sc, w * sc, h * sc)) {
                ogles2_error(ctx, GL_OUT_OF_MEMORY);
                return;
            }
            if (d[k].tex && !k) /* the RAM copy read back when the CPU needs it */
                ogles2_texture_rendered(d[k].tex, dstZ + z, d[k].level);
        }
}

/* Mesa's check_region_bounds: the box within the level (a cube's six faces,
 * an array's layers, a 3D texture's slices its depth). */
static BOOL copy_bounds(struct OGLES3Context *ctx, const struct OGLES3Texture *t, GLint level, GLint x, GLint y,
                        GLint z, GLsizei w, GLsizei h, GLsizei d)
{
    LONG depth = t->target == GL_TEXTURE_CUBE_MAP ? 6 : t->target == GL_TEXTURE_2D ? 1 : t->d[level];
    if (w < 0 || h < 0 || d < 0 || x < 0 || y < 0 || z < 0 || x + w > t->f[0].w[level] ||
        y + h > t->f[0].h[level] || z + d > depth) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return FALSE;
    }
    return TRUE;
}

/* A compressed format's view class (ES 3.2 table 8.27), 0 for none: a
 * format and its signed or sRGB twin, the same blocks (dEQP-GLES31
 * copy_image.compressed). */
static int compressed_class(GLenum f)
{
    switch (f) {
    case GL_COMPRESSED_R11_EAC: case GL_COMPRESSED_SIGNED_R11_EAC: return 1;
    case GL_COMPRESSED_RG11_EAC: case GL_COMPRESSED_SIGNED_RG11_EAC: return 2;
    case GL_COMPRESSED_RGB8_ETC2: case GL_COMPRESSED_SRGB8_ETC2: return 3;
    case GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2: case GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2: return 4;
    case GL_COMPRESSED_RGBA8_ETC2_EAC: case GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC: return 5;
    default: break;
    }
    if (f >= GL_COMPRESSED_RGBA_ASTC_4x4_KHR && f <= GL_COMPRESSED_RGBA_ASTC_12x12_KHR)
        return 16 + (int)(f - GL_COMPRESSED_RGBA_ASTC_4x4_KHR);
    if (f >= GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR && f <= GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x12_KHR)
        return 16 + (int)(f - GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR);
    return 0;
}

/* ES 3.2 8.3's compatibility: the same internal format, one view class
 * (compressed ones too), or a compressed format and a 64- or 128-bit one of
 * its block's size. */
static BOOL copy_compatible(GLenum a, GLenum b)
{
    const struct copy_fmt *fa = copy_fmt_of(a), *fb = copy_fmt_of(b);
    ULONG ba = dxt_block_bytes(a), bb = dxt_block_bytes(b);
    if (a == b)
        return TRUE;
    if (compressed_class(a) && compressed_class(a) == compressed_class(b))
        return TRUE;
    if (fa && fb)
        return fa->bits == fb->bits;
    if (ba && fb)
        return (fb->bits == 64 || fb->bits == 128) && fb->bits == ba * 8 && fb->nc * fb->cs == ba;
    if (bb && fa)
        return (fa->bits == 64 || fa->bits == 128) && fa->bits == bb * 8 && fa->nc * fa->cs == bb;
    return FALSE;
}

/* A box of face k's level l as the application's texels of cf (`nc` x `cs`
 * bytes each, tight rows) from the RAM copy, through the GPU's byte order. */
static BOOL copy_read(struct OGLES3Texture *t, int k, int l, const struct copy_fmt *cf, int x, int y, int w,
                      int h, UBYTE *out)
{
    struct OGLES3Face *f = &t->f[k];
    ULONG cb = copy_bytes(level_class(f, l)), cl = (ULONG)cf->nc * cf->cs, i, c, b;
    UBYTE *hw;
    int j;
    if (!f->shadow[l] || t->cpp < cl || !(hw = AllocVec((ULONG)w * t->cpp + 4, MEMF_ANY)))
        return FALSE;
    for (j = 0; j < h; j++) {
        const UBYTE *ram = f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * cb, *s = ram;
        UBYTE *d = out + (ULONG)j * w * cl;
        if (raw_of(t, f, l)) { /* the exact texels (raw_keep) */
            s = raw_of(t, f, l) + ((ULONG)(y + j) * f->w[l] + x) * t->cpp;
        } else if (t->hw_type != V3D_TEXTURE_DATA_FORMAT_RGBA8) { /* as store_box packs them */
            pack_texels(t, ram, hw, (ULONG)w);
            s = hw;
        }
        for (i = 0; i < (ULONG)w; i++) /* the GPU's components are little-endian */
            for (c = 0; c < cf->nc; c++)
                for (b = 0; b < cf->cs; b++)
                    d[i * cl + c * cf->cs + b] = s[i * t->cpp + c * cf->cs + cf->cs - 1 - b];
    }
    FreeVec(hw);
    return TRUE;
}

/* A box of face k's level l given as the RAM copy holds it (`box`, tight
 * rows; a compressed level's blocks), into the RAM copy and the GPU's, as
 * glTexSubImage2D and glCompressedTexSubImage2D store theirs. */
static void copy_write(struct OGLES3Context *ctx, struct OGLES3Texture *t, int k, int l, const UBYTE *box, int x,
                       int y, int w, int h, const struct copy_fmt *cf, const UBYTE *app)
{
    struct OGLES3Face *f = &t->f[k];
    ULONG bs = dxt_block_bytes(f->format[l]), j, kw = blk_w(f->format[l]), kh = blk_h(f->format[l]);
    if (bs) {
        ULONG row = bdiv(f->w[l], kw) * bs, bw = bdiv((ULONG)w, kw);
        for (j = 0; j < bdiv((ULONG)h, kh); j++)
            CopyMem((APTR)(box + j * bw * bs), f->shadow[l] + ((ULONG)y / kh + j) * row + (ULONG)x / kw * bs, bw * bs);
    } else {
        ULONG cb = copy_bytes(level_class(f, l));
        for (j = 0; j < (ULONG)h; j++)
            memcpy(f->shadow[l] + ((ULONG)(y + j) * f->w[l] + x) * cb, box + j * w * cb, (ULONG)w * cb);
        /* its exact texels from the application's (cf's) ones the copy
         * read, else kept from the RAM copy */
        raw_keep(t, f, l, cf ? cf->format : 0, cf ? cf->type : 0, app, cf ? (ULONG)w * cf->nc * cf->cs : 0, x, y,
                 w, h);
    }
    f->blank &= ~(1UL << l);
    if (t->gpu && l < t->gpu->num_levels && consistent(f, l))
        store_box(t, k, l, box, x, y, w, h);
    else if (!t->gpu && ctx->v3d && !upload_all(t)) /* renamed: a new copy, whole */
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
}

void ogles2_glCopyImageSubDataEXT(struct OGLES3Context *ctx, GLuint srcName, GLenum srcTarget, GLint srcLevel,
                                  GLint srcX, GLint srcY, GLint srcZ, GLuint dstName, GLenum dstTarget,
                                  GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ, GLsizei srcWidth,
                                  GLsizei srcHeight, GLsizei srcDepth)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *st, *dt;
    struct OGLES3Context *m;
    struct OGLES3Face *sf, *df;
    GLenum sfmt, dfmt;
    const struct copy_fmt *scf, *dcf;
    ULONG sbs, dbs, sw, sh, unit, cb;
    GLint skw, skh, dkw, dkh;
    GLsizei dw, dh;
    UBYTE *buf, *box;
    int z;
    if (!ogles2_es3_entry(ctx) || !(ts = ts_get(ctx)))
        return;
    /* depth, stencil and multisample images: on the GPU */
    if (copy_needs_gpu(ctx, srcName, srcTarget) || copy_needs_gpu(ctx, dstName, dstTarget)) {
        copy_gpu(ctx, srcName, srcTarget, srcLevel, srcX, srcY, srcZ, dstName, dstTarget, dstLevel, dstX, dstY, dstZ,
                 srcWidth, srcHeight, srcDepth);
        return;
    }
    if (!(st = copy_object(ctx, srcName, srcTarget, srcLevel, srcZ, srcDepth)) ||
        !(dt = copy_object(ctx, dstName, dstTarget, dstLevel, dstZ, srcDepth)))
        return;
    sf = &st->f[0];
    df = &dt->f[0];
    sfmt = level_sized(sf, srcLevel);
    dfmt = level_sized(df, dstLevel);
    sbs = dxt_block_bytes(sf->format[srcLevel]);
    dbs = dxt_block_bytes(df->format[dstLevel]);
    skw = sbs ? (GLint)blk_w(sf->format[srcLevel]) : 1;
    skh = sbs ? (GLint)blk_h(sf->format[srcLevel]) : 1;
    dkw = dbs ? (GLint)blk_w(df->format[dstLevel]) : 1;
    dkh = dbs ? (GLint)blk_h(df->format[dstLevel]) : 1;
    /* Whole blocks (a box may end at the level's edge) */
    if (sbs && (srcX % skw || srcY % skh || (srcWidth % skw && srcX + srcWidth != sf->w[srcLevel]) ||
                (srcHeight % skh && srcY + srcHeight != sf->h[srcLevel]))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (dbs && (dstX % dkw || dstY % dkh)) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    /* The destination's box: a compressed source's blocks are texels, a
     * compressed destination's texels blocks (same-sized blocks between
     * two compressed formats: the same format, copy_compatible). */
    dw = sbs && !dbs ? (GLsizei)bdiv((ULONG)srcWidth, (ULONG)skw) : !sbs && dbs ? srcWidth * dkw : srcWidth;
    dh = sbs && !dbs ? (GLsizei)bdiv((ULONG)srcHeight, (ULONG)skh) : !sbs && dbs ? srcHeight * dkh : srcHeight;
    if (srcWidth < 0 || srcHeight < 0)
        dw = srcWidth, dh = srcHeight;
    if (!copy_bounds(ctx, st, srcLevel, srcX, srcY, srcZ, srcWidth, srcHeight, srcDepth) ||
        !copy_bounds(ctx, dt, dstLevel, dstX, dstY, dstZ, dw, dh, srcDepth))
        return;
    if (!copy_compatible(sfmt, dfmt) ||
        (sfmt == dfmt && !sbs && level_class(sf, srcLevel) != level_class(df, dstLevel))) {
        ogles2_error(ctx, GL_INVALID_OPERATION); /* (the second: LUMINANCE given as bytes and as floats) */
        return;
    }
    if (!srcWidth || !srcHeight || !srcDepth)
        return;
    scf = copy_fmt_of(sfmt);
    dcf = copy_fmt_of(dfmt);
    /* Units of the copy: blocks or texels of the source (sw x sh of them). */
    sw = sbs ? bdiv((ULONG)srcWidth, (ULONG)skw) : (ULONG)srcWidth;
    sh = sbs ? bdiv((ULONG)srcHeight, (ULONG)skh) : (ULONG)srcHeight;
    unit = sfmt == dfmt ? (sbs ? sbs : copy_bytes(level_class(sf, srcLevel))) : sbs ? sbs : (ULONG)scf->nc * scf->cs;
    cb = dbs ? dbs : copy_bytes(level_class(df, dstLevel));
    if (!(buf = AllocVec(sw * sh * unit + 4, MEMF_ANY)) ||
        !(box = AllocVec((ULONG)(dbs ? bdiv((ULONG)dw, (ULONG)dkw) * bdiv((ULONG)dh, (ULONG)dkh) : (ULONG)dw * dh) * cb + 4,
                         MEMF_ANY))) {
        FreeVec(buf);
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    /* The source's RAM copies current (a job drawing into it rendered
     * first), the destination's old GPU copy left to the jobs using it. */
    for (m = ctx->share->first; m; m = m->share_next)
        ogles2_fbo_texture_changing(m, st);
    if (!releaseRenderedImages(st)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        FreeVec(box);
        FreeVec(buf);
        return;
    }
    sync(st);
    if (!before_change(ctx, ts, dt)) {
        FreeVec(box);
        FreeVec(buf);
        return;
    }
    for (z = 0; z < srcDepth; z++) {
        struct OGLES3Face *s = &st->f[srcZ + z], *d = &dt->f[dstZ + z];
        ULONG j;
        const UBYTE *from = buf;
        if (!s->shadow[srcLevel] || !d->shadow[dstLevel]) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            break;
        }
        /* the source's units */
        if (sbs) {
            ULONG row = bdiv(s->w[srcLevel], (ULONG)skw) * sbs;
            for (j = 0; j < sh; j++)
                CopyMem(s->shadow[srcLevel] + ((ULONG)srcY / skh + j) * row + (ULONG)srcX / skw * sbs, buf + j * sw * sbs,
                        sw * sbs);
        } else if (sfmt == dfmt && !(raw_of(st, s, srcLevel) && scf && dcf)) {
            for (j = 0; j < sh; j++)
                memcpy(buf + j * sw * unit, s->shadow[srcLevel] + ((ULONG)(srcY + j) * s->w[srcLevel] + srcX) * unit,
                       sw * unit);
        } else if (!copy_read(st, srcZ + z, srcLevel, scf, srcX, srcY, srcWidth, srcHeight, buf)) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            break;
        }
        /* as the destination's RAM copy holds them (a source's exact texels
         * were read as the application's: converted as another format's) */
        if ((sfmt == dfmt && !(raw_of(st, s, srcLevel) && scf && dcf)) || dbs) {
            from = buf; /* its own texels, or blocks */
        } else {
            convert(box, (ULONG)dw * cb, buf, dcf->format, dcf->type, dw, dh, (ULONG)dw * dcf->nc * dcf->cs);
            from = box;
        }
        /* DEPTH32F_STENCIL8: the stencil indices beside the depth */
        if (sfmt == dfmt && s->stencil[srcLevel] && (d->stencil[dstLevel] ||
            (d->stencil[dstLevel] = ogles2_alloc_clear((ULONG)d->w[dstLevel] * d->h[dstLevel])))) {
            for (j = 0; j < sh; j++)
                memcpy(d->stencil[dstLevel] + (ULONG)(dstY + j) * d->w[dstLevel] + dstX,
                       s->stencil[srcLevel] + (ULONG)(srcY + j) * s->w[srcLevel] + srcX, sw);
            if (dt->s8)
                dt->s8->stale |= 1UL << dstLevel;
        }
        copy_write(ctx, dt, dstZ + z, dstLevel, from, dstX, dstY, dw, dh, from == box ? dcf : 0,
                   from == box ? buf : 0);
    }
    FreeVec(box);
    FreeVec(buf);
}

void ogles2_glCopyImageSubDataOES(struct OGLES3Context *ctx, GLuint srcName, GLenum srcTarget, GLint srcLevel,
                                  GLint srcX, GLint srcY, GLint srcZ, GLuint dstName, GLenum dstTarget,
                                  GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ, GLsizei srcWidth,
                                  GLsizei srcHeight, GLsizei srcDepth)
{
    ogles2_glCopyImageSubDataEXT(ctx, srcName, srcTarget, srcLevel, srcX, srcY, srcZ, dstName, dstTarget, dstLevel,
                                 dstX, dstY, dstZ, srcWidth, srcHeight, srcDepth);
}

/* Level l+1 from level l: each texel the mean of a 2x2 box (a 1-texel edge
 * reuses its row or column). */
static void box_down(const UBYTE *src, int sw, int sh, UBYTE *dst, int dw, int dh)
{
    int x, y, c;
    for (y = 0; y < dh; y++)
        for (x = 0; x < dw; x++) {
            int x0 = x * 2, y0 = y * 2;
            int x1 = x0 + 1 < sw ? x0 + 1 : x0, y1 = y0 + 1 < sh ? y0 + 1 : y0;
            for (c = 0; c < 4; c++) {
                ULONG sum = src[(y0 * sw + x0) * 4 + c] + src[(y0 * sw + x1) * 4 + c] +
                            src[(y1 * sw + x0) * 4 + c] + src[(y1 * sw + x1) * 4 + c];
                dst[(y * dw + x) * 4 + c] = (UBYTE)((sum + 2) / 4);
            }
        }
}

/* The same for an RGBA float copy. */
static void box_down_float(const GLfloat *src, int sw, int sh, GLfloat *dst, int dw, int dh)
{
    int x, y, c;
    for (y = 0; y < dh; y++)
        for (x = 0; x < dw; x++) {
            int x0 = x * 2, y0 = y * 2;
            int x1 = x0 + 1 < sw ? x0 + 1 : x0, y1 = y0 + 1 < sh ? y0 + 1 : y0;
            for (c = 0; c < 4; c++)
                dst[(y * dw + x) * 4 + c] = (src[(y0 * sw + x0) * 4 + c] + src[(y0 * sw + x1) * 4 + c] +
                                             src[(y1 * sw + x0) * 4 + c] + src[(y1 * sw + x1) * 4 + c]) * 0.25f;
        }
}

/* glGenerateMipmap on the GPU (plan 7.6's "later"): the TFU filters levels
 * 1 .. n-1 from level 0 where it is, in the texture's GPU memory. The CPU
 * path below filters the RAM copies and uploads the whole chain, after a
 * read-back when the GPU drew level 0: glmark2's refract, a 1600x1200
 * render target every frame, spent 500 ms a frame there. Only for a 2D
 * texture whose GPU copy already has the chain, laid out by an earlier
 * glGenerateMipmap or the levels given (the first call takes the CPU path),
 * in a format the TFU filters. The levels it writes are newer on the GPU
 * than their RAM copies, as a render target's are (read back when the CPU
 * needs them, sync). Probe M keeps the CPU path. FALSE: the CPU path runs. */
static BOOL generate_tfu(struct OGLES3Context *ctx, struct OGLES3TexState *ts, struct OGLES3Texture *t, int n)
{
    struct OGLES3Face *f = &t->f[0];
    struct OGLES3Context *m, *user;
    int l, r;
    if ((ctx->probe & OGLES3_PROBE_CPU_MIPMAP) || !ctx->v3d || faces(t) != 1 || layered(t) || n < 2 || !t->gpu ||
        !t->gpu->texture_mem.hostptr || t->gpu->num_levels < n || !v3d_tfu_supports_mipmaps(t->hw_type))
        return FALSE;
    for (l = 1; l < n; l++) {
        int w = f->w[l - 1] > 1 ? f->w[l - 1] / 2 : 1, h = f->h[l - 1] > 1 ? f->h[l - 1] / 2 : 1;
        if (!(f->defined & (1UL << l)) || !f->shadow[l] || f->w[l] != w || f->h[l] != h ||
            f->format[l] != f->format[0] || f->type[l] != f->type[0])
            return FALSE;
    }
    /* The job that draws level 0 rendered first (any member's)... */
    for (m = ctx->share->first; m; m = m->share_next)
        ogles2_fbo_texture_changing(m, t);
    /* ...and one that samples the texture and has not rendered yet: it must
     * see the old levels, which the TFU writes over in place (renaming, as
     * before_change does, would need the levels in RAM: the read-back this
     * path is for). Usually rendered already: the next job's start waits
     * for the one before. */
    if (t->used_serial && (user = ogles2_job_user(ctx, t->used_serial)) != 0 && user->v3d) {
        ogles2_job_flush(user, FALSE);
        ogles2_job_finish(user);
    }
    CacheClearE(0, ~0UL, CACRF_ClearD); /* the CPU's writes to level 0 in memory */
    if (!v3d_gpu_lock(ogles2_device_gpu_lock(), TFU_LOCK_TIMEOUT_MS))
        return FALSE;
    r = v3d_tfu_generate_mipmaps(ogles2_device(), t->gpu, t->hw_type, (v3d_u8)(n - 1));
    v3d_gpu_unlock(ogles2_device_gpu_lock());
    if (r) {
        if (r == -2)
            ogles2_log("glGenerateMipmap: the TFU did not finish (texture %ld, %ldx%ld): "
                       "the CPU makes the levels", (ULONG)t->name, (ULONG)f->w[0], (ULONG)f->h[0]);
        return FALSE;
    }
    for (l = 1; l < n; l++) /* their exact texels, if kept, are the old levels' */
        ogles2_texture_rendered(t, 0, l);
    if (!ts->logged_tfu) {
        ts->logged_tfu = TRUE;
        ogles2_log("glGenerateMipmap: the TFU (texture %ld, %ldx%ld, %ld levels; logged once)",
                   (ULONG)t->name, (ULONG)f->w[0], (ULONG)f->h[0], (ULONG)n);
    }
    return TRUE;
}

/* A 3D texture's levels b + 1 to e from level b on the CPU: each slice a
 * box filter of two (the last one of an odd depth alone, as the 2D box
 * filter takes a row). */
static BOOL generate_volume(struct OGLES3Context *ctx, struct OGLES3Texture *t, int b, int e, int cls)
{
    int l, z;
    ULONG i, cb = copy_bytes(cls);
    for (l = b + 1; l <= e; l++) {
        int w = t->f[0].w[l - 1] > 1 ? t->f[0].w[l - 1] / 2 : 1, h = t->f[0].h[l - 1] > 1 ? t->f[0].h[l - 1] / 2 : 1;
        int d = t->d[l - 1] > 1 ? t->d[l - 1] / 2 : 1;
        for (z = 0; z < d; z++) {
            int z1 = 2 * z + 1 < t->d[l - 1] ? 2 * z + 1 : 2 * z;
            struct OGLES3Face *a = &t->f[2 * z], *b = &t->f[z1];
            UBYTE *img = AllocVec((ULONG)w * h * cb, MEMF_ANY), *two = AllocVec((ULONG)w * h * cb, MEMF_ANY);
            if (!img || !two) {
                if (img)
                    FreeVec(img);
                if (two)
                    FreeVec(two);
                return FALSE;
            }
            if (cls == CLASS_FLOAT) {
                box_down_float((const GLfloat *)a->shadow[l - 1], a->w[l - 1], a->h[l - 1], (GLfloat *)img, w, h);
                box_down_float((const GLfloat *)b->shadow[l - 1], b->w[l - 1], b->h[l - 1], (GLfloat *)two, w, h);
                for (i = 0; i < (ULONG)w * h * 4; i++)
                    ((GLfloat *)img)[i] = (((GLfloat *)img)[i] + ((GLfloat *)two)[i]) * 0.5f;
            } else {
                box_down(a->shadow[l - 1], a->w[l - 1], a->h[l - 1], img, w, h);
                box_down(b->shadow[l - 1], b->w[l - 1], b->h[l - 1], two, w, h);
                for (i = 0; i < (ULONG)w * h * 4; i++)
                    img[i] = (UBYTE)((img[i] + two[i] + 1) >> 1);
            }
            FreeVec(two);
            put_level(&t->f[z], l, img, w, h, a->format[l - 1], a->type[l - 1], TRUE, a->sized[l - 1],
                      (a->sized_given >> (l - 1)) & 1, a->ifmt[l - 1]);
        }
        for (z = d; z < t->nf; z++)
            drop_level(&t->f[z], l);
        t->d[l] = (UWORD)d;
    }
    (void)ctx;
    return TRUE;
}

/* ES 3.0 3.8.10: a base level given a sized format is colour-renderable
 * and filterable: not a signed normalized, 32-bit float, RGB16F, RGB9_E5 or
 * SRGB8 one (integer, depth and compressed ones refused before). */
static BOOL mip_sized_ok(const struct OGLES3Face *f, int b)
{
    GLenum s = f->sized[b], ty = f->type[b];
    if (!((f->defined & f->sized_given) >> b & 1) || s == GL_R11F_G11F_B10F || s == GL_SRGB8_ALPHA8)
        return TRUE;
    if (s == GL_RGB9_E5 || s == GL_SRGB8 || ty == GL_UNSIGNED_INT_5_9_9_9_REV)
        return FALSE;
    return ty != GL_FLOAT && ty != GL_BYTE &&
           !((ty == GL_HALF_FLOAT || ty == GL_HALF_FLOAT_OES) && f->format[b] == GL_RGB);
}

/* ES 3.0 3.8.10: levels base + 1 to q from the base level (level 0 in
 * GLES2 contexts), q the chain's last level or the max level, an immutable
 * texture's base and max clamped to its levels. */
void ogles2_glGenerateMipmap(struct OGLES3Context *ctx, GLenum target)
{
    struct OGLES3TexState *ts;
    struct OGLES3Texture *t;
    const struct OGLES3Face *fb;
    int l, n, k, cls, b, e, d;
    if (!ogles2_context_valid(ctx) || !(ts = ts_get(ctx)))
        return;
    if (target == GL_TEXTURE_RECTANGLE || target == GL_TEXTURE_2D_MULTISAMPLE ||
        target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES) { /* no mip levels */
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (!(t = bound(ctx, ts, target)))
        return;
    b = ogles2_es3(ctx) ? t->base_level : 0;
    if (t->immutable_levels && b > t->immutable_levels - 1)
        b = t->immutable_levels - 1;
    if (b >= MAX_LEVELS - 1)
        return; /* no level past it */
    fb = &t->f[0];
    /* A compressed base level (ETC1, S3TC), of any size: GLES 2.0 3.7.11;
     * ES 3.0's integer ones */
    if ((fb->defined & (1UL << b)) &&
        (fb->format[b] == GL_ETC1_RGB8_OES || dxt_block_bytes(fb->format[b]) || int_components(fb->format[b]))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (ogles2_es3(ctx) && !mip_sized_ok(fb, b)) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!level_ok(t, b)) {
        /* GLES 2.0 3.7.11: a cube map that is not cube complete. */
        if (target == GL_TEXTURE_CUBE_MAP)
            ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    /* Depth textures: no mip chain to filter (GLES 3.0's rule for formats
     * that are not filterable; OES_depth_texture says nothing). */
    cls = level_class(fb, b);
    if (cls == CLASS_DEPTH16 || cls == CLASS_DEPTH24) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    n = level_count(fb->w[b], fb->h[b]); /* the chain from the base level (chain_levels') */
    if (t->target == GL_TEXTURE_3D) {
        int m = 1;
        for (d = t->d[b]; d > 1; d /= 2)
            m++;
        if (m > n)
            n = m;
    }
    e = b + n - 1;
    if (e > t->max_level)
        e = t->max_level;
    if (t->immutable_levels && e > t->immutable_levels - 1)
        e = t->immutable_levels - 1;
    if (e > MAX_LEVELS - 1)
        e = MAX_LEVELS - 1;
    if (e <= b)
        return;
    if (b == 0 && generate_tfu(ctx, ts, t, e + 1))
        return;
    if (!before_change(ctx, ts, t))
        return;
    if (t->target == GL_TEXTURE_3D) {
        if (!generate_volume(ctx, t, b, e, cls))
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
        else if (ctx->v3d && !upload_all(t))
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (l = b + 1; l <= e; l++)
        t->d[l] = t->d[b]; /* an array's layers: every level has them all */
    for (k = 0; k < faces_at(t, b); k++) {
        struct OGLES3Face *f = &t->f[k];
        for (l = b + 1; l <= e; l++) {
            int w = f->w[l - 1] > 1 ? f->w[l - 1] / 2 : 1, h = f->h[l - 1] > 1 ? f->h[l - 1] / 2 : 1;
            UBYTE *img = AllocVec((ULONG)w * h * copy_bytes(cls), MEMF_ANY);
            if (!img) {
                ogles2_error(ctx, GL_OUT_OF_MEMORY);
                return;
            }
            if (cls == CLASS_FLOAT)
                box_down_float((const GLfloat *)f->shadow[l - 1], f->w[l - 1], f->h[l - 1], (GLfloat *)img, w, h);
            else
                box_down(f->shadow[l - 1], f->w[l - 1], f->h[l - 1], img, w, h);
            if (f->shadow[l])
                FreeVec(f->shadow[l]);
            f->shadow[l] = img;
            if (f->raw[l]) /* the old level's exact texels (store_box would take them) */
                FreeVec(f->raw[l]);
            f->raw[l] = 0;
            f->stale &= ~(1UL << l);
            f->w[l] = (UWORD)w;
            f->h[l] = (UWORD)h;
            f->format[l] = f->format[l - 1];
            f->type[l] = f->type[l - 1];
            f->sized[l] = f->sized[l - 1];
            f->ifmt[l] = f->ifmt[l - 1];
            f->sized_given = (f->sized_given & ~(1UL << l)) | (((f->sized_given >> (l - 1)) & 1) << l);
            f->defined |= 1UL << l;
            f->blank &= ~(1UL << l);
        }
    }
    if (ctx->v3d && !upload_all(t))
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
}

/* ---- ES 3.1's images in shaders (stage D item 2) ---- */

static struct OGLES3Texture *fallback(struct OGLES3TexState *ts);
static void *claim32(V3DContext *v, ULONG size);

/* The stored format of an image unit's format (ES 3.1 table 8.27) and its
 * texel bytes; 0 for another. */
static UBYTE image_hw_type(GLenum f, UBYTE *cpp)
{
    static const struct { GLenum f; UBYTE type, cpp; } map[] = {
        { GL_RGBA32F, V3D_TEXTURE_DATA_FORMAT_RGBA32F, 16 },  { GL_RGBA16F, V3D_TEXTURE_DATA_FORMAT_RGBA16F, 8 },
        { GL_R32F, V3D_TEXTURE_DATA_FORMAT_R32F, 4 },         { GL_RGBA8, V3D_TEXTURE_DATA_FORMAT_RGBA8, 4 },
        { GL_RGBA8_SNORM, V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM, 4 },
        { GL_RGBA32UI, V3D_TEXTURE_DATA_FORMAT_RGBA32UI, 16 }, { GL_RGBA16UI, V3D_TEXTURE_DATA_FORMAT_RGBA16UI, 8 },
        { GL_RGBA8UI, V3D_TEXTURE_DATA_FORMAT_RGBA8UI, 4 },   { GL_R32UI, V3D_TEXTURE_DATA_FORMAT_R32UI, 4 },
        { GL_RGBA32I, V3D_TEXTURE_DATA_FORMAT_RGBA32I, 16 },  { GL_RGBA16I, V3D_TEXTURE_DATA_FORMAT_RGBA16I, 8 },
        { GL_RGBA8I, V3D_TEXTURE_DATA_FORMAT_RGBA8I, 4 },     { GL_R32I, V3D_TEXTURE_DATA_FORMAT_R32I, 4 },
    };
    unsigned k;
    for (k = 0; k < sizeof(map) / sizeof(map[0]); k++)
        if (map[k].f == f) {
            *cpp = map[k].cpp;
            return map[k].type;
        }
    *cpp = 0;
    return 0;
}

/* Unit u's image when shaders can read and write it (ES 3.1 8.22: a
 * texture, its level and layer there, a format of its texel size), else
 * NULL. */
/* EXT_texture_buffer's imageBuffer: an image format's component bytes (its
 * buffer copy's order, ogles2_buffer_texels). */
static int image_cs(GLenum f)
{
    return f == GL_RGBA16F || f == GL_RGBA16UI || f == GL_RGBA16I ? 2
         : f == GL_RGBA8 || f == GL_RGBA8UI || f == GL_RGBA8I || f == GL_RGBA8_SNORM ? 1 : 4;
}

static struct OGLES3ImageUnit *valid_image(struct OGLES3TexState *ts, int u)
{
    struct OGLES3ImageUnit *im;
    struct OGLES3Texture *t;
    UBYTE cpp;
    if (!ts || !ts->images || u < 0 || u >= MAX_IMAGE_UNITS)
        return 0;
    im = &ts->images[u];
    t = im->t;
    if (t && t->target == GL_TEXTURE_BUFFER_OES) { /* a buffer, of the format's texel size */
        const struct tbo_fmt *tf = tbo_fmt_of(t->tbo_format);
        return tf && tbo_texels(t) && image_hw_type(im->format, &cpp) && cpp == tf->bytes ? im : 0;
    }
    if (!t || !t->immutable_levels || im->level >= t->immutable_levels || !image_hw_type(im->format, &cpp))
        return 0;
    if (!(t->f[0].defined & (1UL << im->level)))
        return 0;
    if (!im->layered && im->layer >= (t->target == GL_TEXTURE_3D ? (GLint)t->d[im->level] : faces(t)))
        return 0;
    if (!t->gpu && !upload_all(t))
        return 0;
    return t->gpu && cpp == t->cpp ? im : 0;
}

ULONG ogles2_image_state(struct OGLES3Context *ctx, int unit, void *dst)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    struct OGLES3ImageUnit *im = valid_image(ts, unit);
    struct OGLES3Texture *t;
    v3d_texture_shader_state *tsr;
    V3DTexture *g;
    ULONG *w, base;
    UBYTE cpp;
    int n, k;
    if (!ts)
        return 0;
    /* imageBuffer: the buffer's copy in the image format's order, a 1D
     * raster texture as a sampler's (buffer_state) */
    if (im && im->t->target == GL_TEXTURE_BUFFER_OES) {
        ULONG texels, addr;
        UBYTE hw = image_hw_type(im->format, &cpp);
        t = im->t;
        texels = tbo_bytes(t) / cpp;
        if (!(addr = ogles2_buffer_texels(ctx, t->tbo, image_cs(im->format))) ||
            !(tsr = dst ? (v3d_texture_shader_state *)dst : claim32(ctx->v3d, sizeof(*tsr))))
            return 0;
        memset(tsr, 0, sizeof(*tsr));
        tsr->texture_base_pointer_rshift_6 = (addr + t->tbo_offset) >> 6;
        tsr->image_width_lo = texels & 0x3f;
        tsr->image_width_hi = (texels >> 6) & 0xff;
        tsr->image_height = (texels >> 14) & 0x3fff;
        tsr->image_depth_lo = 1;
        tsr->texture_type = hw;
        tsr->swizzle_r = v3d_SWIZZLE_RED;
        tsr->swizzle_g = v3d_SWIZZLE_GREEN;
        tsr->swizzle_b = v3d_SWIZZLE_BLUE;
        tsr->swizzle_a = v3d_SWIZZLE_ALPHA;
        w = (ULONG *)tsr;
        for (k = 0; k < 5; k++)
            w[k] = LE32(w[k]);
        return (ULONG)tsr;
    }
    /* No image: the fallback's texel, which nothing reads (its sizes are
     * 0: the shader's bounds checks drop every access, Mesa patch 0017). */
    if (im)
        t = im->t;
    else if (!(t = fallback(ts)))
        return 0;
    if (!t->gpu && !upload_all(t))
        return 0;
    if (!(tsr = dst ? (v3d_texture_shader_state *)dst : claim32(ctx->v3d, sizeof(*tsr))))
        return 0;
    t->used_serial = ctx->job_serial;
    g = t->gpu;
    memset(tsr, 0, sizeof(*tsr));
    /* Mesa's v3d_create_image_view_texture_shader_state: the level alone,
     * every layer or the one bound (a 3D texture's from level 0's slices,
     * as v3d_layer_offset), the unit's format, no swizzle. */
    base = (ULONG)V3D_ALIGN_UP((v3d_uintptr)g->texture_mem.hostptr, 256) + g->levels[0].offset;
    n = faces(t);
    if (im && !im->layered) {
        base += (ULONG)im->layer * t->face_stride;
        if (t->target != GL_TEXTURE_3D)
            n = 1;
    }
    tsr->texture_base_pointer_rshift_6 = base >> 6;
    tsr->base_level = im ? (ULONG)im->level : 0;
    tsr->max_level = tsr->base_level;
    tsr->image_width_lo = g->width & 0x3f;
    tsr->image_width_hi = g->width >> 6;
    tsr->image_height = g->height;
    tsr->image_depth_lo = (ULONG)n & 0x3ff;
    tsr->image_depth_hi = (ULONG)n >> 10;
    tsr->array_stride_64_byte_aligned = faces(t) > 1 ? t->face_stride / 64 : 0;
    tsr->texture_type = im ? image_hw_type(im->format, &cpp) : t->hw_type;
    tsr->swizzle_r = v3d_SWIZZLE_RED;
    tsr->swizzle_g = v3d_SWIZZLE_GREEN;
    tsr->swizzle_b = v3d_SWIZZLE_BLUE;
    tsr->swizzle_a = v3d_SWIZZLE_ALPHA;
    if (g->tiling_format == V3D_MEMORY_FORMAT_UIF_XOR) {
        tsr->level_0_is_strictly_uif = TRUE;
        tsr->level_0_xor_enable = TRUE;
        tsr->level_0_ubpad = g->ub_pad;
        tsr->extended = TRUE;
    }
    w = (ULONG *)tsr;
    for (k = 0; k < 5; k++)
        w[k] = LE32(w[k]);
    return (ULONG)tsr;
}

ULONG ogles2_image_size(struct OGLES3Context *ctx, int unit, int what)
{
    struct OGLES3ImageUnit *im = valid_image(ts_get(ctx), unit);
    struct OGLES3Texture *t;
    if (!im)
        return 0;
    t = im->t;
    if (t->target == GL_TEXTURE_BUFFER_OES) { /* imageBuffer: its texels */
        UBYTE cpp;
        image_hw_type(im->format, &cpp);
        return what ? 1 : tbo_bytes(t) / cpp;
    }
    switch (what) { /* Mesa's get_image_size: the level's, an array's layers */
    case 0: return t->f[0].w[im->level];
    case 1: return t->f[0].h[im->level];
    case 2: return t->target == GL_TEXTURE_3D ? t->d[im->level] : 1;
    default: return t->target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ? (ULONG)faces(t) / 6 : (ULONG)faces(t);
    }
}

void ogles2_image_written(struct OGLES3Context *ctx, int unit, ULONG serial)
{
    struct OGLES3ImageUnit *im = valid_image(ts_get(ctx), unit);
    struct OGLES3Texture *t;
    int k;
    if (!im || im->access == GL_READ_ONLY)
        return;
    t = im->t;
    if (t->target == GL_TEXTURE_BUFFER_OES) { /* the buffer's words, as a storage buffer's */
        ogles2_buffer_image_written(ctx, t->tbo, image_cs(im->format), serial);
        return;
    }
    for (k = 0; k < faces_at(t, im->level); k++)
        if (im->layered || k == im->layer)
            ogles2_texture_rendered(t, k, im->level);
    if (serial) {
        t->img_serial = serial;
        t->img_share = ctx->share;
    }
}

/* ---- for the draw path ---- */

/* textureSize's recipe values (Mesa's get_texture_size): the base level's
 * width or height (level 0's minified to it), the depth and the layers
 * (1: no 3D or array textures before stage B). A kind without textures
 * answers 1, as the fallback it samples. */
ULONG ogles2_texture_size(struct OGLES3Context *ctx, int unit, int kind, int what)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    struct OGLES3Texture *t;
    ULONG s;
    int b;
    if (!ts || kind == OGLES3_TEX_NONE)
        return 1;
    t = unit_texture(ts, kind, unit); /* the integer flag aside */
    if (t->target == GL_TEXTURE_BUFFER_OES) /* its texels (Mesa's QUNIFORM_TEXTURE_WIDTH of a buffer) */
        return what ? 1 : tbo_texels(t);
    /* the depth of a 3D texture (minified as width and height), the layers of an array */
    if (what >= 2 && !(what == 2 ? t->target == GL_TEXTURE_3D
                                 : t->target == GL_TEXTURE_2D_ARRAY || t->target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ||
                                   t->target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY_OES))
        return 1;
    /* a cube map array's layers are its cubes (Mesa: QUNIFORM_TEXTURE_ARRAY_SIZE / 6) */
    if ((b = chain_base(t)) != 0) /* the base level's own (its view's level 0) */
        return what >= 2 ? (t->target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ? t->d[b] / 6 : t->d[b])
                         : what ? t->f[0].h[b] : t->f[0].w[b];
    s = what == 3 ? (t->target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ? t->d[0] / 6 : t->d[0])
      : what == 2 ? t->d[0] : what ? t->f[0].h[0] : t->f[0].w[0];
    if (!s || what == 3)
        return s;
    s >>= MS_SHIFT(t);
    s = t->base_level > 0 && t->base_level < 32 ? s >> t->base_level : s;
    return s ? s : 1;
}

/* ---- sampler objects (ES 3.0 3.8.2; stage B item 7) ---- */

/* The sampler named `name`; their names come from glGenSamplers only. */
static struct OGLES3Sampler *smp_by_name(struct OGLES3Share *sh, GLuint name)
{
    return name && name < sh->nsmp ? sh->smp[name] : 0;
}

void ogles2_glGenSamplers(struct OGLES3Context *ctx, GLsizei count, GLuint *samplers)
{
    struct OGLES3Share *sh;
    GLsizei k;
    GLuint i = 1, nn, j;
    if (!ogles2_es3_entry(ctx))
        return;
    if (count < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    sh = ctx->share;
    for (k = 0; k < count; k++) {
        struct OGLES3Sampler *so, **tab;
        while (i < sh->nsmp && sh->smp[i])
            i++;
        if (i >= sh->nsmp) { /* the table grows */
            nn = sh->nsmp ? sh->nsmp * 2 : 32;
            if (i >= OGLES3_NEAR_NAMES || !(tab = AllocVec(nn * sizeof(*tab), MEMF_ANY | MEMF_CLEAR))) {
                ogles2_error(ctx, GL_OUT_OF_MEMORY);
                return;
            }
            for (j = 0; j < sh->nsmp; j++)
                tab[j] = sh->smp[j];
            if (sh->smp)
                FreeVec(sh->smp);
            sh->smp = tab;
            sh->nsmp = nn;
        }
        if (!(so = AllocVec(sizeof(*so), MEMF_ANY | MEMF_CLEAR))) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
        so->name = i;
        smp_defaults(&so->s);
        so->ver = ++smp_serial;
        sh->smp[i] = so;
        if (samplers)
            samplers[k] = i;
    }
}

/* ES 3.0 says a sampler deleted while another context has it bound lives
 * on there until unbound; here every member of the share group unbinds it. */
void ogles2_glDeleteSamplers(struct OGLES3Context *ctx, GLsizei count, const GLuint *samplers)
{
    ogles2_labels_forget(ctx, GL_SAMPLER_KHR, count, samplers); /* KHR_debug's labels of the names */
    struct OGLES3Context *m;
    GLsizei k;
    int u;
    if (!ogles2_es3_entry(ctx))
        return;
    if (count < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    for (k = 0; samplers && k < count; k++) {
        struct OGLES3Sampler *so = smp_by_name(ctx->share, samplers[k]);
        if (!so)
            continue;
        for (m = ctx->share->first; m; m = m->share_next)
            if (m->tex) {
                for (u = 0; u < OGLES3_MAX_TEXTURE_UNITS; u++)
                    if (m->tex->unitsmp[u] == so)
                        m->tex->unitsmp[u] = 0;
                if (m->tex->copy_smp == so)
                    m->tex->copy_smp = 0;
            }
        ctx->share->smp[so->name] = 0;
        FreeVec(so);
    }
}

GLboolean ogles2_glIsSampler(struct OGLES3Context *ctx, GLuint sampler)
{
    if (!ogles2_es3_entry(ctx))
        return GL_FALSE;
    return smp_by_name(ctx->share, sampler) ? GL_TRUE : GL_FALSE;
}

void ogles2_glBindSampler(struct OGLES3Context *ctx, GLuint unit, GLuint sampler)
{
    struct OGLES3TexState *ts;
    struct OGLES3Sampler *so = 0;
    if (!ogles2_es3_entry(ctx))
        return;
    if (unit >= OGLES3_MAX_TEXTURE_UNITS) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (sampler && !(so = smp_by_name(ctx->share, sampler))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!(ts = ts_get(ctx))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    ts->unitsmp[unit] = so;
}

static void sampler_param(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLint i, GLfloat f)
{
    struct OGLES3Sampler *so;
    GLenum err;
    if (!ogles2_es3_entry(ctx))
        return;
    if (!(so = smp_by_name(ctx->share, sampler))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if ((err = smp_param(ctx, &so->s, pname, i, f)) != GL_NO_ERROR) {
        ogles2_error(ctx, err);
        return;
    }
    so->ver = ++smp_serial;
}

void ogles2_glSamplerParameteri(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLint param)
{
    sampler_param(ctx, sampler, pname, param, (GLfloat)param);
}

void ogles2_glSamplerParameterf(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLfloat param)
{
    sampler_param(ctx, sampler, pname, round_param(param), param);
}

/* The sampler object whose border colour is set or read; 0 (the error set) if none. */
static struct OGLES3Sampler *border_sampler(struct OGLES3Context *ctx, GLuint sampler)
{
    struct OGLES3Sampler *so;
    if (!ogles2_es3_entry(ctx))
        return 0;
    if (!(so = smp_by_name(ctx->share, sampler)))
        ogles2_error(ctx, GL_INVALID_OPERATION);
    return so;
}

static void sampler_border(struct OGLES3Context *ctx, GLuint sampler, const void *v, int how)
{
    struct OGLES3Sampler *so = border_sampler(ctx, sampler);
    if (!so)
        return;
    border_set(&so->s, v, how);
    so->ver = ++smp_serial;
}

void ogles2_glSamplerParameteriv(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, const GLint *param)
{
    if (param && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        sampler_border(ctx, sampler, param, BORDER_N);
    else if (param)
        sampler_param(ctx, sampler, pname, param[0], (GLfloat)param[0]);
}

void ogles2_glSamplerParameterfv(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, const GLfloat *param)
{
    if (param && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        sampler_border(ctx, sampler, param, BORDER_F);
    else if (param)
        sampler_param(ctx, sampler, pname, round_param(param[0]), param[0]);
}

/* EXT_/OES_texture_border_clamp's glSamplerParameterI*, as glTexParameterI*'s. */
void ogles2_glSamplerParameterIivEXT(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, const GLint *param)
{
    if (param && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        sampler_border(ctx, sampler, param, BORDER_I);
    else if (param)
        sampler_param(ctx, sampler, pname, param[0], (GLfloat)param[0]);
}

void ogles2_glSamplerParameterIuivEXT(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, const GLuint *param)
{
    if (param && pname == GL_TEXTURE_BORDER_COLOR_EXT)
        sampler_border(ctx, sampler, param, BORDER_UI);
    else if (param)
        sampler_param(ctx, sampler, pname, (GLint)param[0], (GLfloat)param[0]);
}

void ogles2_glSamplerParameterIivOES(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, const GLint *param)
{
    ogles2_glSamplerParameterIivEXT(ctx, sampler, pname, param);
}

void ogles2_glSamplerParameterIuivOES(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, const GLuint *param)
{
    ogles2_glSamplerParameterIuivEXT(ctx, sampler, pname, param);
}

static BOOL get_sampler_param(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLfloat *v)
{
    struct OGLES3Sampler *so;
    if (!ogles2_es3_entry(ctx))
        return FALSE;
    if (!(so = smp_by_name(ctx->share, sampler))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return FALSE;
    }
    if (!smp_get(ctx, &so->s, pname, v)) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return FALSE;
    }
    return TRUE;
}

void ogles2_glGetSamplerParameteriv(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLint *params)
{
    GLfloat v;
    struct OGLES3Sampler *so;
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT) {
        if ((so = border_sampler(ctx, sampler)))
            border_get(&so->s, params, BORDER_N);
    } else if (params && get_sampler_param(ctx, sampler, pname, &v))
        *params = exact_param(pname) ? (GLint)(ULONG)v : round_param(v);
}

void ogles2_glGetSamplerParameterfv(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLfloat *params)
{
    GLfloat v;
    struct OGLES3Sampler *so;
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT) {
        if ((so = border_sampler(ctx, sampler)))
            border_get(&so->s, params, BORDER_F);
    } else if (params && get_sampler_param(ctx, sampler, pname, &v))
        *params = v;
}

/* glGetSamplerParameterI*: the border colour's words, else glGetSamplerParameteriv's. */
static void get_sampler_param_i(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLint *params, int how)
{
    struct OGLES3Sampler *so;
    if (params && pname == GL_TEXTURE_BORDER_COLOR_EXT) {
        if ((so = border_sampler(ctx, sampler)))
            border_get(&so->s, params, how);
    } else
        ogles2_glGetSamplerParameteriv(ctx, sampler, pname, params);
}

void ogles2_glGetSamplerParameterIivEXT(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLint *params)
{
    get_sampler_param_i(ctx, sampler, pname, params, BORDER_I);
}

void ogles2_glGetSamplerParameterIuivEXT(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLuint *params)
{
    get_sampler_param_i(ctx, sampler, pname, (GLint *)params, BORDER_UI);
}

void ogles2_glGetSamplerParameterIivOES(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLint *params)
{
    get_sampler_param_i(ctx, sampler, pname, params, BORDER_I);
}

void ogles2_glGetSamplerParameterIuivOES(struct OGLES3Context *ctx, GLuint sampler, GLenum pname, GLuint *params)
{
    get_sampler_param_i(ctx, sampler, pname, (GLint *)params, BORDER_UI);
}

/* The fallback texture, 1x1 (0,0,0,1) (GLES 2.0 3.8.2: an incomplete
 * texture samples that). */
static struct OGLES3Texture *fallback(struct OGLES3TexState *ts)
{
    struct OGLES3Texture *t = &ts->fallback;
    if (!t->gpu) {
        init_object(t, 0, GL_TEXTURE_2D);
        t->s.min_filter = t->s.mag_filter = GL_NEAREST;
        if (!(t->f[0].shadow[0] = AllocVec(4, MEMF_ANY | MEMF_CLEAR)))
            return 0;
        t->f[0].shadow[0][3] = 255;
        t->f[0].w[0] = t->f[0].h[0] = 1;
        t->f[0].format[0] = GL_RGBA;
        t->f[0].type[0] = GL_UNSIGNED_BYTE;
        t->f[0].defined = 1;
        if (!upload_all(t))
            return 0;
    }
    return t;
}

/* The same for an integer sampler: (0, 0, 0, 1) in RGBA8UI. */
static struct OGLES3Texture *fallback_int(struct OGLES3TexState *ts)
{
    struct OGLES3Texture *t = &ts->fallback_int;
    if (!t->gpu) {
        init_object(t, 0, GL_TEXTURE_2D);
        t->s.min_filter = t->s.mag_filter = GL_NEAREST;
        if (!(t->f[0].shadow[0] = AllocVec(16, MEMF_ANY | MEMF_CLEAR)))
            return 0;
        ((ULONG *)t->f[0].shadow[0])[3] = 1;
        t->f[0].w[0] = t->f[0].h[0] = 1;
        t->f[0].format[0] = GL_RGBA_INTEGER;
        t->f[0].type[0] = GL_UNSIGNED_BYTE;
        t->f[0].defined = 1;
        if (!upload_all(t))
            return 0;
    }
    return t;
}

/* Claims `size` bytes of the state buffer at a 32-byte boundary (the
 * TMU_CONFIG words carry configuration in the address's low bits). */
static void *claim32(V3DContext *v, ULONG size)
{
    v3d_u8 s = v->build_slot;
    v3d_static_buffer *sb = &v->state_buf[s];
    sb->used = (sb->used + 31) & ~31;
    return v3d_cl_claim_fast(ogles2_device(), &v->state_mem[s], sb, size, &v->frame);
}

static UBYTE wrap_mode(GLenum w)
{
    return w == GL_CLAMP_TO_EDGE ? V3D_WRAP_MODE_CLAMP
         : w == GL_MIRRORED_REPEAT ? V3D_WRAP_MODE_MIRROR
         : w == GL_MIRROR_CLAMP_TO_EDGE ? V3D_WRAP_MODE_MIRRORONCE
         : w == GL_CLAMP_TO_BORDER_EXT ? V3D_WRAP_MODE_BORDER : V3D_WRAP_MODE_REPEAT;
}

static ULONG clamp_word(ULONG w, BOOL is_signed, LONG lo, LONG hi)
{
    if (is_signed)
        return (ULONG)((LONG)w < lo ? lo : (LONG)w > hi ? hi : (LONG)w);
    return w > (ULONG)hi ? (ULONG)hi : w;
}

static GLfloat clamp_float(GLfloat f, GLfloat lo)
{
    return !(f > lo) ? lo : f > 1.0f ? 1.0f : f; /* NaN: lo */
}

/* EXT_texture_border_clamp: the sampler record's colour words for a
 * texture of TMU format `hw` read through the format's swizzle `fsw`
 * (Mesa's v3d_upload_sampler_state_variant and its variants by format,
 * v3d_create_sampler_view). In the hardware's channel order: each channel
 * the GL colour's component the swizzle reads it as (Mesa's BGRA, A and LA
 * cases; an RGB format's alpha, ONE, none). Clamped to what the format
 * holds; 32-bit words for the formats the TMU returns 32 bits for, else
 * halves (V3D 4.2 takes them as it returns). */
static void border_words(const struct OGLES3SamplerParams *sp, UBYTE hw, const UBYTE *fsw, ULONG *w)
{
    int c, k;
    for (c = 0; c < 4; c++) {
        w[c] = 0;
        for (k = 0; k < 4; k++)
            if (fsw[k] == v3d_SWIZZLE_RED + c) {
                w[c] = sp->border[k];
                break;
            }
    }
    if (hw == V3D_TEXTURE_DATA_FORMAT_RGB10A2UI) {
        for (c = 0; c < 4; c++)
            w[c] = clamp_word(w[c], FALSE, 0, c < 3 ? 1023 : 3);
    } else if (hw >= V3D_TEXTURE_DATA_FORMAT_R8I && hw <= V3D_TEXTURE_DATA_FORMAT_RGBA16UI) {
        /* R8I, R8UI, RG8I, ...: the signed and unsigned ones alternate */
        BOOL is_signed = !((hw - V3D_TEXTURE_DATA_FORMAT_R8I) & 1);
        BOOL bits16 = hw >= V3D_TEXTURE_DATA_FORMAT_R16I;
        for (c = 0; c < 4; c++)
            w[c] = is_signed ? clamp_word(w[c], TRUE, bits16 ? -32768 : -128, bits16 ? 32767 : 127)
                             : clamp_word(w[c], FALSE, 0, bits16 ? 65535 : 255);
    } else if (int_type(hw)) {
        ; /* the 32-bit integers as they are */
    } else {
        BOOL unorm, snorm;
        switch (hw) {
        case V3D_TEXTURE_DATA_FORMAT_R8_SNORM: case V3D_TEXTURE_DATA_FORMAT_RG8_SNORM:
        case V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM: case V3D_TEXTURE_DATA_FORMAT_R16_SNORM:
        case V3D_TEXTURE_DATA_FORMAT_RG16_SNORM: case V3D_TEXTURE_DATA_FORMAT_RGBA16_SNORM:
        case V3D_TEXTURE_DATA_FORMAT_SIGNEDR11EAC: case V3D_TEXTURE_DATA_FORMAT_SIGNEDRG11EAC:
            unorm = FALSE, snorm = TRUE;
            break;
        case V3D_TEXTURE_DATA_FORMAT_R16F: case V3D_TEXTURE_DATA_FORMAT_RG16F:
        case V3D_TEXTURE_DATA_FORMAT_RGBA16F: case V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F:
        case V3D_TEXTURE_DATA_FORMAT_RGB9E5: case V3D_TEXTURE_DATA_FORMAT_R32F:
        case V3D_TEXTURE_DATA_FORMAT_RG32F: case V3D_TEXTURE_DATA_FORMAT_RGBA32F:
        case V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP32F:
            unorm = snorm = FALSE;
            break;
        default: /* the rest are normalized unsigned, DEPTH_COMP16 and DEPTH24X8 too */
            unorm = TRUE, snorm = FALSE;
            break;
        }
        for (c = 0; c < 4; c++) {
            GLfloat f = u2f(w[c]);
            if (unorm || snorm)
                f = clamp_float(f, unorm ? 0.0f : -1.0f);
            w[c] = wide_type(hw) ? f2u(f) : ogles2_float_to_half(f);
        }
    }
}

/* What a draw samples for t: t, or the view of its base level (chain_base;
 * Mesa lays a new resource out from the base level so), made again after
 * a change or for another base level, with t's parameters. */
static struct OGLES3Texture *based_view_now(struct OGLES3Context *ctx, struct OGLES3TexState *ts,
                                            struct OGLES3Texture *t);

/* Inline the common case (no view, and chain_base 0 for its first reasons:
 * a texture of GLES2's rules, immutable levels, base level 0): every
 * sampler of every draw asks. */
static inline struct OGLES3Texture *based_view(struct OGLES3Context *ctx, struct OGLES3TexState *ts,
                                               struct OGLES3Texture *t)
{
    if (!t->view && (!t->es3_rules || t->immutable_levels || t->base_level <= 0))
        return t;
    return based_view_now(ctx, ts, t);
}

static __attribute__((noinline)) struct OGLES3Texture *based_view_now(struct OGLES3Context *ctx,
                                                                      struct OGLES3TexState *ts,
                                                                      struct OGLES3Texture *t)
{
    struct OGLES3Texture *v = t->view;
    int b = chain_base(t), n, k, l;
    if (v && t->view_base != b) {
        if (!before_change(ctx, ts, v))
            return t;
        free_view(t);
        v = 0;
    }
    if (!b)
        return t;
    if (!v) {
        sync(t); /* the RAM copies current (a level a job drew into) */
        n = faces_at(t, b);
        if (!(v = AllocVec(sizeof(*v), MEMF_ANY | MEMF_CLEAR)))
            return t;
        init_object(v, 0, t->target);
        if (!faces_room(v, n)) {
            FreeVec(v);
            return t;
        }
        for (l = b; l < MAX_LEVELS; l++) {
            ULONG bit = 1UL << l, to = 1UL << (l - b);
            v->d[l - b] = t->d[l];
            for (k = 0; k < n && k < t->nf; k++) {
                const struct OGLES3Face *s = &t->f[k];
                struct OGLES3Face *f = &v->f[k];
                if (!(s->defined & bit))
                    continue;
                f->w[l - b] = s->w[l];
                f->h[l - b] = s->h[l];
                f->format[l - b] = s->format[l];
                f->type[l - b] = s->type[l];
                f->sized[l - b] = s->sized[l];
                f->shadow[l - b] = s->shadow[l]; /* t's (free_view) */
                f->raw[l - b] = s->raw[l];
                f->raw_hw[l - b] = s->raw_hw[l];
                f->raw_cpp[l - b] = s->raw_cpp[l];
                f->defined |= to;
                if (s->blank & bit)
                    f->blank |= to;
                if (s->sized_given & bit)
                    f->sized_given |= to;
            }
        }
        v->es3_rules = TRUE;
        t->view = v;
        t->view_base = b;
    }
    v->s = t->s;
    v->lod_bias = t->lod_bias;
    memcpy(v->gl_swizzle, t->gl_swizzle, sizeof(v->gl_swizzle));
    v->ds_mode = t->ds_mode;
    v->base_level = 0;
    v->max_level = t->max_level - b;
    v->pver = t->pver;
    return v;
}

/* aglSetParams2's OGLES3_CCT_PISTORM_PREPARE_TEXTURE: the GPU copy the first
 * draw with the texture would make (texture_state_build), made now; its
 * base level's view's, where a draw samples that. A game port loads a
 * model's textures long before it draws them (2026-12-22): 31 first draws
 * in one frame took 23 ms. */
void ogles2_texture_prepare(struct OGLES3Context *ctx, GLuint name)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    struct OGLES3Texture *t = ts && name ? by_name(ts, name) : 0;
    if (!t || !t->target || t->target == GL_TEXTURE_BUFFER_OES) {
        ogles2_log("aglSetParams2: OGLES3_CCT_PISTORM_PREPARE_TEXTURE: %ld is no texture with images: ignored",
                   (ULONG)name);
        return;
    }
    if (!ctx->v3d)
        return; /* a state-only context */
    t = based_view(ctx, ts, t);
    if (t->gpu)
        return;
    if (!upload_all(t))
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
    else if (t->gpu) /* else no complete level 0 yet: at the draw, as ever */
        ctx->n_tex_prepared++;
}

/* The texture and sampler state for unit `unit`'s texture of `cube`
 * kind, written into the job's state buffer (packing as PiStorm3D's
 * v3d_texture_emit_state; values as Mesa's v3dx_state.c). FALSE: out of
 * memory. */
static __attribute__((noinline)) BOOL texture_state_build(struct OGLES3Context *ctx, int unit, int kind,
                                                          ULONG *tex_state, ULONG *sampler_state);

/* The records of the last draw with the unit's texture when they still
 * hold (the check below, again, at texture_state_build's start); else
 * texture_state_build. A small function for the common case: the big one's
 * prologue and epilogue cost every sampler of every draw
 * (tests/perf/drawbench). */
BOOL ogles2_texture_state(struct OGLES3Context *ctx, int unit, int kind, ULONG *tex_state,
                          ULONG *sampler_state)
{
    struct OGLES3TexState *ts = ctx->tex;
    struct OGLES3Texture *t;
    struct OGLES3Sampler *so;
    /* texelFetch's (OGLES3_TEX_TXF): the records' own, sRGB decoded (the
     * top bit of the sampler version they were made with) */
    ULONG txf = (kind & OGLES3_TEX_TXF) ? 0x80000000UL : 0;
    if (ts && (kind & ~OGLES3_TEX_TXF) != OGLES3_TEX_NONE && !(ctx->probe & OGLES3_PROBE_CPU_UPLOAD)) {
        so = ts->unitsmp[unit];
        t = based_view(ctx, ts, unit_texture(ts, kind & ~OGLES3_TEX_TXF, unit));
        if (t->gpu && (t->st_own || (t->st_gen == g_v3d_cl_generation && t->st_ctx == ctx)) &&
            t->st_mem == t->gpu->texture_mem.hostptr && t->st_pver == t->pver &&
            t->st_sver == ((so ? so->ver : 0) | txf)) {
            t->used_serial = ctx->job_serial;
            *tex_state = t->st_tex;
            *sampler_state = t->st_smp;
            return TRUE;
        }
    }
    return texture_state_build(ctx, unit, kind, tex_state, sampler_state);
}

static BOOL texture_state_build(struct OGLES3Context *ctx, int unit, int kind, ULONG *tex_state,
                                ULONG *sampler_state)
{
    struct OGLES3TexState *ts = ts_get(ctx);
    struct OGLES3Texture *t;
    V3DContext *v = ctx->v3d;
    v3d_texture_shader_state *tsr;
    v3d_sampler_state *ss;
    V3DTexture *g;
    char *tiled;
    ULONG *swivel;
    UBYTE *swivel24, temp;
    UWORD *swivel16;
    int first = 0, last = 0;
    BOOL own, stencil, s8_uif = FALSE;
    struct OGLES3Sampler *so;
    const struct OGLES3SamplerParams *sp;
    ULONG sver;
    BOOL isfb, txf;
    static const UBYTE stencil_sw[4] = { v3d_SWIZZLE_RED, v3d_SWIZZLE_ZERO, v3d_SWIZZLE_ZERO, v3d_SWIZZLE_ONE };
    const UBYTE *fsw;
    UBYTE hw;                       /* the format the TMU reads (the border words') */
    BOOL border;

    if (!ts)
        return FALSE;
    /* EXT_texture_sRGB_decode: texelFetch always decodes (Mesa's
     * st_get_sampler_views, textures_used_by_txf) */
    txf = (kind & OGLES3_TEX_TXF) != 0;
    kind &= ~OGLES3_TEX_TXF;
    so = ts->unitsmp[unit];
    sver = (so ? so->ver : 0) | (txf ? 0x80000000UL : 0);
    /* A sampler of a kind with no textures yet (OGLES3_TEX_NONE: GLSL ES
     * 3.00's integer samplers until stage B) reads what an incomplete
     * texture reads. */
    if (kind == OGLES3_TEX_NONE && !(t = fallback(ts)))
        return FALSE;
    if (kind != OGLES3_TEX_NONE)
        t = based_view(ctx, ts, unit_texture(ts, kind, unit));
    if (t->target == GL_TEXTURE_BUFFER_OES) { /* EXT_texture_buffer: its buffer, else the fallback */
        if (buffer_state(ctx, t, tex_state, sampler_state))
            return TRUE;
        if (!(t = (kind & OGLES3_TEX_INT) ? fallback_int(ts) : fallback(ts)))
            return FALSE;
    }
    isfb = FALSE;
    /* The same records as the last draw with it: a texture a draw of a job
     * not yet rendered used gets a new GPU copy (another address) when its
     * images change (before_change); its parameters are compared here.
     * Records in the texture's own block hold across jobs (Quake III: most
     * of a frame's textures are drawn once a frame, 2.5 us a record). */
    if (t->gpu && (t->st_own || (t->st_gen == g_v3d_cl_generation && t->st_ctx == ctx)) &&
        t->st_mem == t->gpu->texture_mem.hostptr && t->st_pver == t->pver && t->st_sver == sver) {
        t->used_serial = ctx->job_serial;
        *tex_state = t->st_tex;
        *sampler_state = t->st_smp;
        return TRUE;
    }
    /* A renamed texture gets its new copy at its first draw at the latest. */
    isfb = t == &ts->fallback || t == &ts->fallback_int;
    if (!t->gpu && !isfb) {
        if (upload_all(t) && t->gpu) /* not a failed one: each draw tries again */
            ctx->n_tex_drawn++;
    }
    /* The unit's sampler object's parameters, else the texture's (the
     * fallback's own: it reads its one texel whatever they are). */
    sp = so && !isfb ? &so->s : &t->s;
    if (!complete(t, sp->min_filter, sp->mag_filter, &first, &last)) {
        if (!t->warned_incomplete && !isfb) {
            int l, n = mipmapped(sp->min_filter) && t->f[0].w[0] ? chain_levels(t) : 1;
            t->warned_incomplete = TRUE;
            for (l = 1; l < n && consistent(&t->f[0], l); l++)
                ;
            ogles2_log("texture %ld sampled while incomplete (it reads black): %s, level 0 %ldx%ld, "
                       "min filter 0x%04lx, level %ld of %ld missing or inconsistent (logged once a texture)",
                       (ULONG)t->name, (ULONG)(!t->gpu ? "no GPU copy" : base_ok(t) ? "mip chain" : "level 0"),
                       (ULONG)t->f[0].w[0], (ULONG)t->f[0].h[0], (ULONG)sp->min_filter, (ULONG)l, (ULONG)n);
        }
        if (!(t = (kind & OGLES3_TEX_INT) ? fallback_int(ts) : fallback(ts)))
            return FALSE;
        sp = &t->s;
        first = last = 0;
    }
    /* Into the texture's own block, unless a job not yet rendered may read
     * the records it holds (the last job that drew with the texture): then
     * into this job's state buffer, as before. */
    own = !t->used_serial || !ogles2_job_uses(ctx, t->used_serial);
    if (!t->rec)
        own = FALSE;
    t->used_serial = ctx->job_serial;
    g = t->gpu;

    if (own)
        tsr = (v3d_texture_shader_state *)t->rec;
    else if (!(tsr = claim32(v, sizeof(*tsr))))
        return FALSE;
    memset(tsr, 0, sizeof(*tsr));
    tiled = (char *)V3D_ALIGN_UP((v3d_uintptr)g->texture_mem.hostptr, 256);
    tsr->texture_base_pointer_rshift_6 = ((ULONG)tiled + g->levels[0].offset) >> 6;
    tsr->flip_texture_y_axis = FALSE;
    tsr->base_level = (ULONG)first; /* SGIS_texture_lod */
    tsr->max_level = (ULONG)last;
    tsr->image_width_lo = g->width & 0x3f;
    tsr->image_width_hi = g->width >> 6;
    tsr->image_height = g->height;
    /* A cube map: six layers, a face stride apart (Mesa's v3dx_state.c); a
     * 2D array its layers so, a 3D texture its slices (the stride level
     * 0's). The fallback is 2D: as a cube, every face reads its one texel. */
    /* a 2D array's layers, a 3D texture's depth; a cube map array's cubes
     * (Mesa's v3d_create_sampler_view: layers / 6 when sampled, not for
     * images) */
    {
        ULONG depth = t->target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ? (ULONG)faces(t) / 6 : (ULONG)faces(t);
        tsr->image_depth_lo = depth & 0x3ff;
        tsr->image_depth_hi = depth >> 10;
    }
    tsr->array_stride_64_byte_aligned = faces(t) > 1 ? t->face_stride / 64 : 0;
    tsr->texture_type = t->hw_type;
    stencil = stencil_sampled(t);
    if (stencil && t->f[0].type[0] != GL_FLOAT_32_UNSIGNED_INT_24_8_REV && t->f[0].format[0] != GL_STENCIL_INDEX) {
        /* D24S8's word as RGBA8UI: its low byte the stencil (Mesa's
         * S8X24_UINT view) */
        tsr->texture_type = V3D_TEXTURE_DATA_FORMAT_RGBA8UI;
    } else if (stencil) {
        /* DEPTH32F_STENCIL8: its S8 image of the base level, R8UI (Mesa's
         * separate stencil), as a texture of one level */
        struct OGLES3Surface s8;
        if (ogles2_texture_s8_surface(ctx, t, 0, first, &s8)) {
            tsr->texture_base_pointer_rshift_6 = s8.addr >> 6;
            tsr->base_level = tsr->max_level = 0;
            tsr->image_width_lo = t->f[0].w[first] & 0x3f;
            tsr->image_width_hi = t->f[0].w[first] >> 6;
            tsr->image_height = t->f[0].h[first];
            /* a cube's or an array's layers, a layer's bytes apart (a cube
             * map array's cubes, as above) */
            ULONG depth = (ULONG)faces_at(t, first) / (t->target == GL_TEXTURE_CUBE_MAP_ARRAY_OES ? 6 : 1);
            tsr->image_depth_lo = depth & 0x3ff;
            tsr->image_depth_hi = depth >> 10;
            tsr->array_stride_64_byte_aligned = faces_at(t, first) > 1 ? s8.bytes / 64 : 0;
            tsr->texture_type = V3D_TEXTURE_DATA_FORMAT_R8UI;
            s8_uif = TRUE;
        }
    }
    /* ES 3.0's sRGB formats: RGBA8 the TMU decodes (Mesa: util_format_is_srgb),
     * unless EXT_texture_sRGB_decode's SKIP_DECODE (Mesa samples the linear
     * format then) and no texelFetch reads it */
    tsr->srgb = (t->f[0].sized[0] == GL_SRGB8 || t->f[0].sized[0] == GL_SRGB8_ALPHA8 ||
                 srgb_etc2(t->f[0].format[0])) && (sp->srgb_decode != GL_SKIP_DECODE_EXT || txf);
    hw = (UBYTE)tsr->texture_type;
    fsw = stencil ? stencil_sw : t->swizzle;
    /* The GL swizzle composed with the format's (Mesa's
     * util_format_compose_swizzles): component k reads the format's channel
     * the GL swizzle names, or zero or one. */
    {
        UBYTE sw[4];
        int k;
        for (k = 0; k < 4; k++)
            sw[k] = t->gl_swizzle[k] == GL_ZERO ? v3d_SWIZZLE_ZERO
                  : t->gl_swizzle[k] == GL_ONE ? v3d_SWIZZLE_ONE
                  : t->gl_swizzle[k] == GL_GREEN ? fsw[1]
                  : t->gl_swizzle[k] == GL_BLUE ? fsw[2]
                  : t->gl_swizzle[k] == GL_ALPHA ? fsw[3] : fsw[0];
        tsr->swizzle_r = sw[0];
        tsr->swizzle_g = sw[1];
        tsr->swizzle_b = sw[2];
        tsr->swizzle_a = sw[3];
    }
    if (s8_uif) { /* the S8 image: UIF without XOR, no padding (ogles2_fbo_zs_alloc) */
        tsr->level_0_is_strictly_uif = TRUE;
        tsr->extended = TRUE;
    } else if (g->tiling_format == V3D_MEMORY_FORMAT_UIF_XOR) {
        tsr->level_0_is_strictly_uif = TRUE;
        tsr->level_0_xor_enable = TRUE;
        tsr->level_0_ubpad = g->ub_pad;
        tsr->extended = TRUE;
    }
    swivel = (ULONG *)tsr;
    swivel[0] = LE32(swivel[0]);
    swivel[1] = LE32(swivel[1]);
    swivel[2] = LE32(swivel[2]);
    swivel[3] = LE32(swivel[3]);
    swivel[4] = LE32(swivel[4]);
    *tex_state = (ULONG)tsr;

    if (own)
        ss = (v3d_sampler_state *)(t->rec + 32);
    else if (!(ss = claim32(v, sizeof(*ss))))
        return FALSE;
    memset(ss, 0, sizeof(*ss));
    ss->mag_filter_nearest = sp->mag_filter == GL_NEAREST;
    ss->min_filter_nearest = sp->min_filter == GL_NEAREST || sp->min_filter == GL_NEAREST_MIPMAP_NEAREST ||
                             sp->min_filter == GL_NEAREST_MIPMAP_LINEAR;
    ss->mip_filter_nearest = sp->min_filter != GL_NEAREST_MIPMAP_LINEAR &&
                             sp->min_filter != GL_LINEAR_MIPMAP_LINEAR;
    /* 32-bit floats and depth: the TMU does not filter them, but for a
     * depth comparison (ES 3.0 3.8.13: a shadow sampler filters as set). */
    if (stencil) /* integers: nearest (ES 3.1 8.17 makes a stencil texture filtered otherwise incomplete) */
        ss->mag_filter_nearest = ss->min_filter_nearest = ss->mip_filter_nearest = TRUE;
    else if (unfilterable_type(t->hw_type) && sp->compare_mode != GL_COMPARE_REF_TO_TEXTURE &&
        !(ss->mag_filter_nearest && ss->min_filter_nearest && ss->mip_filter_nearest)) {
        ss->mag_filter_nearest = ss->min_filter_nearest = ss->mip_filter_nearest = TRUE;
        if (!t->warned_filter) {
            t->warned_filter = TRUE;
            ogles2_log("texture %ld: 32-bit float or depth texels are sampled nearest (no linear filtering "
                       "for them; logged once a texture)", (ULONG)t->name);
        }
    }
    /* GL's comparison functions are V3D's in the same order (Mesa:
     * compare_func when the mode compares, else NEVER). */
    ss->depth_compare_function = sp->compare_mode == GL_COMPARE_REF_TO_TEXTURE ? (UBYTE)(sp->compare_func - GL_NEVER)
                                                                              : V3D_COMPARE_FUNC_NEVER;
    ss->wrap_s = wrap_mode(sp->wrap_s);
    ss->wrap_t = wrap_mode(sp->wrap_t);
    ss->wrap_r = wrap_mode(sp->wrap_r);
    /* EXT_texture_border_clamp: the colour follows, always (the standard
     * colours are in the hardware's order, which an alpha format's swizzle
     * would turn); the record is 32-byte aligned for it (claim32, rec + 32). */
    border = ss->wrap_s == V3D_WRAP_MODE_BORDER || ss->wrap_t == V3D_WRAP_MODE_BORDER ||
             ss->wrap_r == V3D_WRAP_MODE_BORDER;
    if (border)
        ss->border_color_mode = V3D_BORDER_COLOR_FOLLOWS;
    /* The LOD range, Mesa's v3dx_state.c: SGIS_texture_lod's limits within
     * the field's 0 to 15; without mipmapping clamped just above the base
     * level, so the hardware still chooses between the min and mag filters. */
    {
        GLfloat mn = sp->min_lod < 0.0f ? 0.0f : sp->min_lod > 15.0f ? 15.0f : sp->min_lod;
        GLfloat mx = sp->max_lod < mn ? mn : sp->max_lod > 15.0f ? 15.0f : sp->max_lod;
        GLfloat bias = t->lod_bias < -MAX_LOD_BIAS ? -MAX_LOD_BIAS
                     : t->lod_bias > MAX_LOD_BIAS ? MAX_LOD_BIAS : t->lod_bias;
        if (!mipmapped(sp->min_filter)) {
            if (mn > 1.0f / 256.0f) mn = 1.0f / 256.0f;
            if (mx > 1.0f / 256.0f) mx = 1.0f / 256.0f;
        }
        ss->min_level_of_detail = V3D_FLOAT_TO_U4_8(mn);
        ss->max_level_of_detail = V3D_FLOAT_TO_U4_8(mx);
        /* EXT_texture_lod_bias: s8.8 */
        ss->fixed_bias = (UWORD)(WORD)round_param(bias * 256.0f);
    }
    /* EXT_texture_filter_anisotropic, Mesa's levels: 2, 4, 8, 16 */
    if (sp->max_aniso > 1.0f && !unfilterable_type(t->hw_type)) {
        ss->anisotropy_enable = TRUE;
        ss->maximum_anisotropy = sp->max_aniso > 8.0f ? 3 : sp->max_aniso > 4.0f ? 2 : sp->max_aniso > 2.0f ? 1 : 0;
    }
    swivel24 = (UBYTE *)ss;
    temp = swivel24[3];
    swivel24[3] = swivel24[1];
    swivel24[1] = temp;
    swivel16 = (UWORD *)ss;
    swivel16[2] = LE16(swivel16[2]); /* the bias */
    swivel16[3] = LE16(swivel16[3]);
    if (border) {
        ULONG w[4];
        int c;
        border_words(sp, hw, fsw, w);
        for (c = 0; c < 4; c++)
            ((ULONG *)ss)[2 + c] = LE32(w[c]);
    }
    *sampler_state = (ULONG)ss;
    t->st_gen = g_v3d_cl_generation;
    t->st_ctx = ctx;
    t->st_own = own;
    t->st_mem = g->texture_mem.hostptr;
    t->st_pver = t->pver;
    t->st_sver = sver;
    t->st_tex = *tex_state;
    t->st_smp = *sampler_state;
    return TRUE;
}
