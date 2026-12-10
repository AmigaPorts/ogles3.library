/*
 * Contexts (plan section 6.4) and the entries every program calls first:
 * glGetError and glGetString. A context owns its surface (display.c) and its
 * GPU pools (v3dcore's V3DContext, device.c).
 */
#include <exec/memory.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/utility.h>
#include <dos/var.h>
#include <proto/dos.h>
#include <string.h>
#include <libraries/ogles3.h>
#include "ogles3_internal.h"
#include "nvidia_batch.h"
#include "rtg_draw.h"

void ogles2_error(struct OGLES3Context *ctx, GLenum error)
{
    if (ctx && ctx->dbg) /* KHR_debug: each error a message, the first kept or not */
        ogles2_debug_error(ctx, error);
    if (ctx && ctx->error == GL_NO_ERROR)
        ctx->error = error;
}

/* Tags this library acts on; the rest are logged once per context. */
static BOOL known_tag(Tag t)
{
    switch (t) {
    case OGLES3_CCT_WINDOW:
    case OGLES3_CCT_BITMAP:
    case OGLES3_CCT_MODEID:
    case OGLES3_CCT_CONTEXT_FOR_MODEID:
    case OGLES3_CCT_DEPTH:
    case OGLES3_CCT_STENCIL:
    case OGLES3_CCT_VSYNC:
    case OGLES3_CCT_GET_WIDTH:
    case OGLES3_CCT_GET_HEIGHT:
    case OGLES3_CCT_PISTORM_STATE_ONLY:
    case OGLES3_CCT_PISTORM_WIDTH:
    case OGLES3_CCT_PISTORM_HEIGHT:
    case OGLES3_CCT_PISTORM_GET_WINDOW:
    case OGLES3_CCT_PISTORM_MSAA:
    case OGLES3_CCT_DEBUG_SHADER_LOG:
    case OGLES3_CCT_SHARE_WITH:
    case OGLES3_CCT_PISTORM_ES_VERSION:
        return TRUE;
    default:
        return FALSE;
    }
}

struct OGLES3Context *ogles2_aglCreateContext2(ULONG *errcode, struct TagItem *tags)
{
    struct OGLES3Context *ctx;
    struct TagItem *state = tags, *t;
    BOOL state_only = GetTagData(OGLES3_CCT_PISTORM_STATE_ONLY, FALSE, tags) ? TRUE : FALSE;
    ULONG depth = GetTagData(OGLES3_CCT_DEPTH, 0, tags);
    ULONG stencil = GetTagData(OGLES3_CCT_STENCIL, 0, tags);
    BOOL debug_shader_log = GetTagData(OGLES3_CCT_DEBUG_SHADER_LOG, FALSE, tags) ? TRUE : FALSE;
    struct OGLES3Context *with = (struct OGLES3Context *)GetTagData(OGLES3_CCT_SHARE_WITH, 0, tags);
    ULONG asked = GetTagData(OGLES3_CCT_PISTORM_ES_VERSION, OGLES3_ES_MAX, tags); /* none asked: the highest */
    UBYTE version;
    ULONG why = OGLES3_CCE_OK;

    /* The version (docs/GLES3_PLAN.md §3): 20, or for 30 and 31 (and when
     * none is asked for) the highest ES 3.x the library has, if that is at
     * least the one asked for (Makefile: 3.1, 3.0 in ES3=1 test builds). */
    if (asked != 20 && asked != 30 && asked != 31) {
        ogles2_log("aglCreateContext2: OGLES3_CCT_PISTORM_ES_VERSION %ld is no OpenGL ES version", asked);
        why = OGLES3_CCE_BAD_TAGS;
        goto fail;
    }
    version = asked == 20 ? 20 : OGLES3_ES_MAX;
    if (version < asked) {
        ogles2_log("aglCreateContext2: OpenGL ES %ld.%ld is not supported", asked / 10, asked % 10);
        why = OGLES3_CCE_UNSUPPORTED;
        goto fail;
    }
    if (with && !ogles2_context_valid(with)) {
        ogles2_log("aglCreateContext2: OGLES3_CCT_SHARE_WITH 0x%08lx is not a context", (ULONG)with);
        why = OGLES3_CCE_BAD_TAGS;
        goto fail;
    }
    /* The group's contexts are of one version (this library's rule: a GLES2
     * member would see objects it cannot use). */
    if (with && with->es_version != version) {
        ogles2_log("aglCreateContext2: OGLES3_CCT_SHARE_WITH 0x%08lx is an OpenGL ES %ld.%ld context", (ULONG)with,
                   (ULONG)with->es_version / 10, (ULONG)with->es_version % 10);
        why = OGLES3_CCE_BAD_TAGS;
        goto fail;
    }
    /* A state-only context may report the Pi renderer without a drawable. */
    if (state_only)
        ogles2_device_open();
    ctx = AllocVec(sizeof(*ctx), MEMF_ANY | MEMF_CLEAR);
    if (!ctx) {
        why = OGLES3_CCE_NOMEM;
        goto fail;
    }
    ctx->magic = OGLES3_CONTEXT_MAGIC;
    ctx->es_version = version;
    ctx->debug_shader_log = debug_shader_log;
    ctx->error = GL_NO_ERROR;
    ogles2_state_init(ctx);
    while ((t = NextTagItem(&state)))
        if (!known_tag(t->ti_Tag))
            ogles2_log("aglCreateContext2: tag 0x%08lx = 0x%08lx not supported yet", t->ti_Tag,
                       t->ti_Data);

    if (!state_only) {
        int v3d_depth;
        char var[16];
        if (GetVar((STRPTR) "OGLES3/Probe", (STRPTR)var, sizeof(var), GVF_GLOBAL_ONLY) > 0) {
            const char *p;
            for (p = var; *p; p++) {
                if (*p == 'D')
                    ctx->probe |= OGLES3_PROBE_STORE_DITHER;
                else if (*p == 'C')
                    ctx->probe |= OGLES3_PROBE_LOG_CLEAR;
                else if (*p == 'Y')
                    ctx->probe |= OGLES3_PROBE_FLIP_Y;
                else if (*p == 'S')
                    ctx->probe |= OGLES3_PROBE_SEMAPHORE;
                else if (*p == 'T')
                    ctx->probe |= OGLES3_PROBE_TRACE;
                else if (*p == 'Z')
                    ctx->probe |= OGLES3_PROBE_NO_ZS_SAVE;
                else if (*p == 'P')
                    ctx->probe |= OGLES3_PROBE_PERIODIC;
                else if (*p == 'A')
                    ctx->probe |= OGLES3_PROBE_ADDR;
                else if (*p == 'M')
                    ctx->probe |= OGLES3_PROBE_CPU_MIPMAP;
                else if (*p == 'U')
                    ctx->probe |= OGLES3_PROBE_CPU_UPLOAD;
                else if (*p == 'K')
                    ctx->probe |= OGLES3_PROBE_CPU_COPY;
            }
            ogles2_log("aglCreateContext2: probes \"%s\" (ENV:OGLES3/Probe)", var);
            if ((ctx->probe & OGLES3_PROBE_ADDR) &&
                GetVar((STRPTR) "OGLES3/ProbeAddr", (STRPTR)var, sizeof(var), GVF_GLOBAL_ONLY) > 0) {
                const char *p;
                for (p = var; *p; p++) {
                    int dgt = *p >= '0' && *p <= '9' ? *p - '0'
                            : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10
                            : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
                    if (dgt >= 0)
                        ctx->probe_addr = ctx->probe_addr * 16 + (ULONG)dgt;
                }
                ogles2_log("aglCreateContext2: probe A: positions at 0x%08lx (%s)", ctx->probe_addr,
                           (ULONG)(ogles2_device_gpu_reachable(ctx->probe_addr, 4096)
                                       ? "inside the GPU-visible RAM"
                                       : "OUTSIDE the GPU-visible RAM"));
            }
        }
        if (!ogles2_display_open(&ctx->display, tags, &why))
            goto fail_ctx;
        ctx->width = ctx->display.width;
        ctx->height = ctx->display.height;
        /* Plan section 7.2: any stencil gives D24S8; otherwise up to 16 bits
         * of depth D16, more D32F. The tile buffer holds them; the default
         * framebuffer never stores them (job.c). */
        if (stencil) {
            ctx->depth_bits = 24;
            ctx->stencil_bits = 8;
            ctx->depth_format = OGLES3_DEPTH_24;
            v3d_depth = 32;
        } else if (depth == 0) {
            ctx->depth_bits = 0;
            ctx->depth_format = OGLES3_DEPTH_16;
            v3d_depth = 16; /* the smallest pools; depth is never used */
        } else if (depth <= 16) {
            ctx->depth_bits = 16;
            ctx->depth_format = OGLES3_DEPTH_16;
            v3d_depth = 16;
        } else {
            ctx->depth_bits = 32;
            ctx->depth_format = OGLES3_DEPTH_32F;
            v3d_depth = 32;
        }
        /* 4x MSAA (plan 7.2): the tag, else ENV:OGLES3/MSAA. */
        if ((t = FindTagItem(OGLES3_CCT_PISTORM_MSAA, tags)) != 0)
            ctx->msaa = t->ti_Data >= 2;
        else if (GetVar((STRPTR) "OGLES3/MSAA", (STRPTR)var, sizeof(var), GVF_GLOBAL_ONLY) > 0)
            ctx->msaa = var[0] >= '2' && var[0] <= '9';
        /* Choose the renderer by the owner of the actual display. Window
         * drawables must also keep their offscreen bitmap on that board. */
        struct BitMap *front = ctx->display.screen ? ctx->display.screen->RastPort.BitMap : ctx->display.bitmap;
        LONG rtg = ogles2_open_rtg(ctx);
        if (rtg != RTG3D_OK && rtg != RTG3D_NO_PROVIDER) {
            why = rtg == RTG3D_NO_MEMORY ? OGLES3_CCE_NOMEM : OGLES3_CCE_UNSUPPORTED;
            goto fail_ctx;
        }
        enum NvidiaOwner owner = ctx->rtg_draw ? NVIDIA_FOREIGN : acquireNvidiaTarget(SysBase, front, &ctx->nvidia);
        if (owner == NVIDIA_UNSUPPORTED) {
            why = OGLES3_CCE_UNSUPPORTED;
            goto fail_ctx;
        }
        if (ctx->rtg_draw) {
            if (ctx->msaa || ((depth || stencil) && !(ctx->rtg_draw->caps.features & RTG3D_CAP_DEPTH_STENCIL))) {
                why = OGLES3_CCE_UNSUPPORTED;
                goto fail_ctx;
            }
        } else if (owner == NVIDIA_PROGRAMMABLE) {
            if (ctx->msaa || (stencil && !nvidiaHasStencilInterface(ctx->nvidia.card))) {
                why = OGLES3_CCE_UNSUPPORTED;
                goto fail_ctx;
            }
            ctx->display.private_target = &ctx->nvidia;
            BOOL sized = ctx->display.private_window ?
                resizeNvidiaWindow(&ctx->nvidia, front, ctx->width, ctx->height, ctx->depth_bits) :
                resizeNvidiaTarget(&ctx->nvidia, ctx->display.bitmap, ctx->width, ctx->height, ctx->depth_bits);
            if (!sized) {
                why = OGLES3_CCE_NO_DISPLAY;
                goto fail_ctx;
            }
        } else {
            if (ctx->display.rgb565) {
                why = OGLES3_CCE_UNSUPPORTED;
                goto fail_ctx;
            }
            if (!ogles2_device_open()) {
                why = OGLES3_CCE_NO_GPU;
                goto fail_ctx;
            }
            ctx->v3d = ogles2_device_context_new(ctx->width, ctx->height, v3d_depth, ctx->msaa);
            if (!ctx->v3d) {
                why = OGLES3_CCE_NOMEM;
                goto fail_ctx;
            }
        }
    }
    if (with && (with->nvidia.board != ctx->nvidia.board || with->rtg_draw || ctx->rtg_draw)) {
        why = OGLES3_CCE_BAD_TAGS;
        goto fail_ctx;
    }
    if (!ogles2_share_join(ctx, with)) {
        why = OGLES3_CCE_NOMEM;
        goto fail_ctx;
    }
    if (!state_only) {
        ObtainSemaphore(&OGLES3LibBase->lock);
        OGLES3LibBase->contexts++;
        ReleaseSemaphore(&OGLES3LibBase->lock);
    }
    ctx->default_draw_buffer = GL_BACK; /* EXT_draw_buffers */
    ctx->draw_rts = 0xFF;               /* draws write every draw buffer (draw.c) */
    ogles2_fb_update(ctx); /* the default framebuffer is drawn into */
    ctx->viewport[2] = ctx->scissor[2] = (GLint)ctx->width;
    ctx->viewport[3] = ctx->scissor[3] = (GLint)ctx->height;

    if ((t = FindTagItem(OGLES3_CCT_GET_WIDTH, tags)) && t->ti_Data)
        *(ULONG *)t->ti_Data = ctx->width;
    if ((t = FindTagItem(OGLES3_CCT_GET_HEIGHT, tags)) && t->ti_Data)
        *(ULONG *)t->ti_Data = ctx->height;
    if ((t = FindTagItem(OGLES3_CCT_PISTORM_GET_WINDOW, tags)) && t->ti_Data)
        *(struct Window **)t->ti_Data =
            ctx->display.input_window ? ctx->display.input_window : ctx->display.window;
    ogles2_log("aglCreateContext2: context 0x%08lx, OpenGL ES %ld.%ld, %ldx%ld%s", (ULONG)ctx,
               (ULONG)version / 10, (ULONG)version % 10, ctx->width, ctx->height,
               (ULONG)(state_only ? ", state only" : ""));
    if (with)
        ogles2_log("aglCreateContext2: context 0x%08lx shares objects with 0x%08lx (%ld in the group)",
                   (ULONG)ctx, (ULONG)with, ctx->share->members);
    if (errcode)
        *errcode = OGLES3_CCE_OK;
    return ctx;

fail_ctx:
    ogles2_close_rtg(ctx);
    releaseNvidiaTarget(SysBase, &ctx->nvidia);
    ogles2_device_context_free(ctx->v3d);
    ogles2_display_close(&ctx->display);
    ctx->magic = 0;
    FreeVec(ctx);
fail:
    ogles2_log("aglCreateContext2: failed, error %ld", why);
    if (errcode)
        *errcode = why;
    return 0;
}

/* Old clients pass only the new context to aglMakeCurrent. Remember which
 * NVIDIA context this task releases so its pending writes become visible. */
static void unbindNvidia(struct OGLES3Context *ctx)
{
    struct OGLES3Context **link = &OGLES3LibBase->nvidia_current;
    while (*link && *link != ctx)
        link = &(*link)->nvidia_next;
    if (*link) {
        *link = ctx->nvidia_next;
        ctx->nvidia_next = NULL;
        ctx->nvidia_task = NULL;
        if (ctx->rtg_draw) {
            ogles2_rtg_enqueue(ctx->rtg_draw);
        } else {
            ogles2_job_flush(ctx, FALSE);
        }
    }
}

void ogles2_aglDestroyContext(struct OGLES3Context *ctx)
{
    struct SignalSemaphore *group;
    if (!ogles2_context_valid(ctx))
        return;
    /* A member of a shared group goes under the group's semaphore, as every
     * call into a member (share.c). */
    if ((group = ctx->share_lock))
        ObtainSemaphore(group);
    ogles2_log("aglDestroyContext: context 0x%08lx: freeing", (ULONG)ctx);
    if (ctx->nvidia_task) {
        ObtainSemaphore(&OGLES3LibBase->lock);
        unbindNvidia(ctx);
        ReleaseSemaphore(&OGLES3LibBase->lock);
    }
    if (ctx->rtg_draw) {
        ogles2_rtg_finish(ctx);
    }
    ogles2_nvidia_flush_draws(ctx);
    freeNvidiaDrawBatch(ctx->nvidia_batch);
    ctx->nvidia_batch = NULL;
    ogles2_job_discard(ctx);
    ogles2_trace(ctx, "aglDestroyContext: the job finished", -1, 0);
    ogles2_draw_free(ctx);
    ogles2_compute_free(ctx);
    ogles2_job_free(ctx);
    ogles2_trace(ctx, "aglDestroyContext: draw and job state freed", -1, 0);
    ogles2_xfbs_free(ctx); /* before the programs: an active object holds one */
    ogles2_objects_free(ctx);
    ogles2_trace(ctx, "aglDestroyContext: programs and shaders freed", -1, 0);
    ogles2_fbo_free(ctx); /* before the textures: renderbuffers' colour storage is theirs */
    ogles2_textures_free(ctx);
    ogles2_trace(ctx, "aglDestroyContext: framebuffers and textures freed", -1, 0);
    ogles2_vaos_free(ctx);
    ogles2_queries_free(ctx);
    ogles2_syncs_free(ctx);
    ogles2_buffers_free(ctx);
    ogles2_debug_free(ctx);
    ogles2_trace(ctx, "aglDestroyContext: buffers freed", -1, 0);
    /* The modules freed the shared objects if it was the group's last
     * member (share.c), else only what is the context's own. A group with
     * other members stays, its semaphore with it. */
    ogles2_share_leave(ctx);
    if (group)
        ReleaseSemaphore(group);
    if (ctx->v3d || ctx->nvidia.board || ctx->rtg_draw) {
        ObtainSemaphore(&OGLES3LibBase->lock);
        OGLES3LibBase->contexts--;
        if (OGLES3LibBase->pend_ctx == ctx) /* ogles2_job_discard waited for it */
            OGLES3LibBase->pend_ctx = 0;
        ReleaseSemaphore(&OGLES3LibBase->lock);
    }
    ogles2_close_rtg(ctx);
    if (ctx->nvidia.board) {
        if (!storeNvidiaTarget(&ctx->nvidia))
            ogles2_log("aglDestroyContext: could not resolve the NVIDIA drawable");
        releaseNvidiaTarget(SysBase, &ctx->nvidia);
    }
    ogles2_device_context_free(ctx->v3d);
    ogles2_display_close(&ctx->display);
    ogles2_log("aglDestroyContext: context 0x%08lx (%lu frames, %lu dropped, %lu binning blocks added)",
               (ULONG)ctx, ctx->frames, ctx->frames_dropped, ctx->chained_blocks);
    if (ctx->n_jobs)
        ogles2_log("timing: %lu jobs, each on average: %lu us of CPU work before its flush, %lu us "
                   "waiting for binning, %lu us for the render",
                   ctx->n_jobs, (ULONG)(ctx->sum_build / ctx->n_jobs), (ULONG)(ctx->sum_bin / ctx->n_jobs),
                   (ULONG)(ctx->sum_render / ctx->n_jobs));
    if (ctx->n_jobs)
        ogles2_log("timing: and in each flush %lu us building the render list, %lu us for the CPU cache "
                   "before the GPU, %lu us after",
                   (ULONG)(ctx->sum_list / ctx->n_jobs), (ULONG)(ctx->sum_pre / ctx->n_jobs),
                   (ULONG)(ctx->sum_post / ctx->n_jobs));
    if (ctx->n_swaps > 1)
        ogles2_log("timing: %lu swaps, %lu us from one to the next on average, %lu us of it presenting",
                   ctx->n_swaps, (ULONG)(ctx->sum_frame / (ctx->n_swaps - 1)),
                   (ULONG)(ctx->sum_present / ctx->n_swaps));
    if (ctx->n_swaps) {
        /* Uploads as totals: most happen while the program loads. */
        ogles2_log("timing: per frame %lu draws, %lu us in them; in all %lu ms in glBuffer(Sub)Data, "
                   "%lu ms in glTex(Sub)Image2D",
                   ctx->n_draws / ctx->n_swaps, (ULONG)(ctx->sum_draw / ctx->n_swaps),
                   (ULONG)(ctx->sum_bufdata / 1000), (ULONG)(ctx->sum_teximage / 1000));
        if (ctx->probe & OGLES3_PROBE_PERIODIC)
            ogles2_log("timing: per frame in draws: %lu us checks, %lu shaders, %lu textures, %lu uniforms, "
                       "%lu vertex data, %lu record, %lu indices, %lu binning list",
                       (ULONG)(ctx->stage[0] / ctx->n_swaps), (ULONG)(ctx->stage[1] / ctx->n_swaps),
                       (ULONG)(ctx->stage[2] / ctx->n_swaps), (ULONG)(ctx->stage[3] / ctx->n_swaps),
                       (ULONG)(ctx->stage[4] / ctx->n_swaps), (ULONG)(ctx->stage[5] / ctx->n_swaps),
                       (ULONG)(ctx->stage[6] / ctx->n_swaps), (ULONG)(ctx->stage[7] / ctx->n_swaps));
        if ((ctx->probe & OGLES3_PROBE_PERIODIC) && ctx->n_draws)
            ogles2_log("timing: per draw %lu uniform stream words, %lu bytes of vertex data, %lu indices",
                       (ULONG)(ctx->n_uwords / ctx->n_draws), (ULONG)(ctx->n_vbytes / ctx->n_draws),
                       (ULONG)(ctx->n_indices / ctx->n_draws));
        if ((ctx->probe & OGLES3_PROBE_PERIODIC) && ctx->n_draws)
            ogles2_log("timing: per 100 draws %lu index scans, %lu state packet updates",
                       (ULONG)(ctx->n_scans * 100 / ctx->n_draws), (ULONG)(ctx->n_emits * 100 / ctx->n_draws));
        if ((ctx->probe & OGLES3_PROBE_PERIODIC) && ctx->n_draws)
            ogles2_log("timing: per 100 draws attributes: %lu current values, %lu stream copies reused, %lu stream "
                       "copies made, %lu static buffers' copies, %lu client arrays",
                       ctx->n_a_const * 100 / ctx->n_draws, ctx->n_a_hit * 100 / ctx->n_draws,
                       ctx->n_a_stream * 100 / ctx->n_draws, ctx->n_a_static * 100 / ctx->n_draws,
                       ctx->n_a_client * 100 / ctx->n_draws);
    }
    ctx->magic = 0;
    FreeVec(ctx);
    ogles2_log_flush(); /* the caller is the application: DOS calls are fine */
}

void ogles2_aglMakeCurrent(struct OGLES3Context *ctx)
{
    BOOL track = ogles2_context_valid(ctx) && (ctx->rtg_draw || nvidiaHasBatchInterface(ctx->nvidia.card));
    if (!track && !OGLES3LibBase->nvidia_current)
        return;

    struct Task *task = FindTask(NULL);
    ObtainSemaphore(&OGLES3LibBase->lock);
    struct OGLES3Context *old = OGLES3LibBase->nvidia_current;
    while (old && old->nvidia_task != task)
        old = old->nvidia_next;
    if (old != ctx) {
        if (old)
            unbindNvidia(old);
        if (track) {
            if (ctx->nvidia_task)
                unbindNvidia(ctx);
            ctx->nvidia_next = OGLES3LibBase->nvidia_current;
            ctx->nvidia_task = task;
            OGLES3LibBase->nvidia_current = ctx;
        }
    }
    ReleaseSemaphore(&OGLES3LibBase->lock);
}

GLenum ogles2_glGetError(struct OGLES3Context *ctx)
{
    GLenum e;
    if (!ogles2_context_valid(ctx))
        return GL_NO_ERROR;
    if (ctx->rtg_draw) {
        ogles2_rtg_enqueue(ctx->rtg_draw);
    } else {
        ogles2_nvidia_flush_draws(ctx);
    }
    e = ctx->error;
    ctx->error = GL_NO_ERROR;
    return e;
}

/* The extensions and the context versions that offer each (docs/GLES3_PLAN.md
 * stage A item 1): GL_EXTENSIONS lists their names in this order, and
 * glGetStringi(GL_EXTENSIONS, i) the same list. ES3 contexts offer every
 * extension GLES2 contexts have, as Mesa does, and their own. */
#define EXT_ES2 1
#define EXT_ES3 2
#define EXT_ES31 4 /* ES 3.1 contexts only (they have the ES3 ones too) */
#define EXT_ALL (EXT_ES2 | EXT_ES3)
static const struct { const char *name; UBYTE in; } extensions[] = {
    {"GL_OES_element_index_uint", EXT_ALL}, {"GL_OES_compressed_ETC1_RGB8_texture", EXT_ALL},
    {"GL_EXT_texture_format_BGRA8888", EXT_ALL}, {"GL_OES_mapbuffer", EXT_ALL},
    {"GL_EXT_blend_minmax", EXT_ALL}, {"GL_OES_draw_elements_base_vertex", EXT_ALL},
    {"GL_OES_rgb8_rgba8", EXT_ALL}, {"GL_OES_packed_depth_stencil", EXT_ALL},
    {"GL_OES_fbo_render_mipmap", EXT_ALL}, {"GL_EXT_discard_framebuffer", EXT_ALL},
    {"GL_OES_texture_npot", EXT_ALL}, {"GL_EXT_read_format_bgra", EXT_ALL},
    {"GL_EXT_texture_filter_anisotropic", EXT_ALL}, {"GL_EXT_texture_lod_bias", EXT_ALL},
    {"GL_SGIS_texture_lod", EXT_ALL}, {"GL_ARB_texture_mirror_clamp_to_edge", EXT_ALL},
    {"GL_OES_standard_derivatives", EXT_ALL}, {"GL_OES_get_program_binary", EXT_ALL},
    {"GL_OES_texture_float", EXT_ALL}, {"GL_OES_texture_half_float", EXT_ALL},
    {"GL_OES_texture_half_float_linear", EXT_ALL}, {"GL_OES_depth_texture", EXT_ALL},
    {"GL_ARB_texture_rectangle", EXT_ALL}, {"GL_EXT_debug_marker", EXT_ALL}, {"GL_KHR_debug", EXT_ALL},
    {"GL_EXT_texture_compression_dxt1", EXT_ALL}, {"GL_EXT_texture_compression_s3tc", EXT_ALL},
    {"GL_ANGLE_texture_compression_dxt3", EXT_ALL}, {"GL_ANGLE_texture_compression_dxt5", EXT_ALL},
    {"GL_EXT_clip_control", EXT_ALL}, {"GL_EXT_draw_buffers", EXT_ALL},
    {"GL_NV_fbo_color_attachments", EXT_ALL}, {"GL_OES_required_internalformat", EXT_ALL},
    {"GL_EXT_color_buffer_half_float", EXT_ALL}, {"GL_EXT_frag_depth", EXT_ALL},
    {"GL_OES_vertex_array_object", EXT_ALL}, {"GL_EXT_instanced_arrays", EXT_ALL},
    /* ES 3.0's features as GLES2 extensions (ogles3.library 1.0; gles2_ext.c,
     * texture.c, fbo.c, draw.c), listed in every context as Mesa does */
    {"GL_OES_texture_3D", EXT_ALL}, {"GL_EXT_texture_storage", EXT_ALL},
    {"GL_EXT_texture_rg", EXT_ALL}, {"GL_OES_depth24", EXT_ALL},
    {"GL_EXT_map_buffer_range", EXT_ALL}, {"GL_EXT_occlusion_query_boolean", EXT_ALL},
    {"GL_EXT_shadow_samplers", EXT_ALL}, {"GL_EXT_unpack_subimage", EXT_ALL},
    {"GL_OES_vertex_half_float", EXT_ALL}, {"GL_EXT_texture_type_2_10_10_10_REV", EXT_ALL},
    {"GL_EXT_multi_draw_arrays", EXT_ALL},
    {"GL_EXT_color_buffer_float", EXT_ES3}, /* stage B item 10: the float targets */
    /* The compiler's (Mesa offers it in ES 3.0 contexts): gl_FragDepth's
     * layout is a hint the hardware has no use for. */
    {"GL_EXT_conservative_depth", EXT_ES3},
    /* ES 3.1's image atomics (Mesa offers it in every ES 3.1 context;
     * GLES3 plan stage D item 2) */
    {"GL_OES_shader_image_atomic", EXT_ES31},
    /* The OES name's entries under EXT's (draw.c) */
    {"GL_EXT_draw_elements_base_vertex", EXT_ALL},
    /* ES 3.1 contexts: the box is kept for the queries, never used (state.c) */
    {"GL_OES_primitive_bounding_box", EXT_ES31}, {"GL_EXT_primitive_bounding_box", EXT_ES31},
    /* The compiler's (Mesa's dummy_true in ES 3.1 contexts) */
    {"GL_EXT_shader_io_blocks", EXT_ES31}, {"GL_OES_shader_io_blocks", EXT_ES31},
    {"GL_EXT_shader_implicit_conversions", EXT_ES31},
};
#define NUM_EXTENSIONS (sizeof(extensions) / sizeof(extensions[0]))

static UBYTE ext_mask(const struct OGLES3Context *ctx)
{
    return ogles2_es31(ctx) ? EXT_ES3 | EXT_ES31 : ogles2_es3(ctx) ? EXT_ES3 : EXT_ES2;
}

ULONG ogles2_num_extensions(const struct OGLES3Context *ctx)
{
    ULONG k, n = 0;
    for (k = 0; k < NUM_EXTENSIONS; k++)
        if (extensions[k].in & ext_mask(ctx))
            n++;
    return n;
}

/* GL_EXTENSIONS of a context version, built at its first query. */
static const char *ext_string(const struct OGLES3Context *ctx)
{
    static char s[3][2048];
    static BOOL made[3];
    int v = ogles2_es31(ctx) ? 2 : ogles2_es3(ctx);
    if (!made[v]) {
        ObtainSemaphore(&OGLES3LibBase->lock);
        if (!made[v]) {
            ULONG k, len = 0, n;
            for (k = 0; k < NUM_EXTENSIONS; k++) {
                if (!(extensions[k].in & ext_mask(ctx)))
                    continue;
                n = strlen(extensions[k].name);
                if (len + n + 2 > sizeof(s[v])) {
                    ogles2_log("glGetString: GL_EXTENSIONS longer than %ld bytes", (ULONG)sizeof(s[v]));
                    break;
                }
                if (len)
                    s[v][len++] = ' ';
                memcpy(s[v] + len, extensions[k].name, n);
                len += n;
            }
            s[v][len] = 0;
            made[v] = TRUE;
        }
        ReleaseSemaphore(&OGLES3LibBase->lock);
    }
    return s[v];
}

#define STR_(x) #x
#define STR(x) STR_(x)
#define LIB_VERSION_TEXT "ogles3.library " STR(OGLES3_LIB_VERSION) "." STR(OGLES3_LIB_REVISION)

const GLubyte *ogles2_glGetString(struct OGLES3Context *ctx, GLenum name)
{
    if (!ogles2_context_valid(ctx))
        return 0;
    switch (name) {
    case GL_VENDOR:
        return (const GLubyte *)"ogles3.library";
    case GL_RENDERER:
        if (ctx->rtg_draw) {
            return (const GLubyte *)"Picasso96 RTG3D";
        }
        return (const GLubyte *)(ctx->nvidia.board ? "NVIDIA GM206" : ogles2_device_renderer());
    case GL_VERSION: /* must begin "OpenGL ES 2.0", "3.0" or "3.1" (plan section 7.10) */
        return (const GLubyte *)(ogles2_es31(ctx) ? "OpenGL ES 3.1 " LIB_VERSION_TEXT
                                 : ogles2_es3(ctx) ? "OpenGL ES 3.0 " LIB_VERSION_TEXT
                                                   : "OpenGL ES 2.0 " LIB_VERSION_TEXT);
    case GL_SHADING_LANGUAGE_VERSION: /* must begin "OpenGL ES GLSL ES 1.00", "3.00" or "3.10" */
        return (const GLubyte *)(ogles2_es31(ctx) ? "OpenGL ES GLSL ES 3.10"
                                 : ogles2_es3(ctx) ? "OpenGL ES GLSL ES 3.00" : "OpenGL ES GLSL ES 1.00");
    case GL_EXTENSIONS:
        return (const GLubyte *)ext_string(ctx);
    default:
        ogles2_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
}

const GLubyte *ogles2_glGetStringi(struct OGLES3Context *ctx, GLenum name, GLuint index)
{
    ULONG k;
    if (!ogles2_es3_entry(ctx))
        return 0;
    if (name != GL_EXTENSIONS) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
    for (k = 0; k < NUM_EXTENSIONS; k++)
        if ((extensions[k].in & ext_mask(ctx)) && !index--)
            return (const GLubyte *)extensions[k].name;
    ogles2_error(ctx, GL_INVALID_VALUE);
    return 0;
}

/* Generated stubs (stubs.c) call this for entries not written yet. Each name
 * is logged once; the stubs pass string literals, so the pointer identifies
 * the entry. */
void ogles2_unimplemented(struct OGLES3Context *ctx, const char *name)
{
    static const char *seen[64];
    static ULONG nseen;
    ULONG i;
    BOOL first = TRUE;

    ogles2_error(ogles2_context_valid(ctx) ? ctx : 0, GL_INVALID_OPERATION);
    Forbid();
    for (i = 0; i < nseen; i++)
        if (seen[i] == name)
            first = FALSE;
    if (first && nseen < 64)
        seen[nseen++] = name;
    Permit();
    if (first)
        ogles2_log("not implemented yet: %s", (ULONG)name);
}
