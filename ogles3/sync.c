/*
 * Sync objects (ES 3.0 5.2; docs/GLES3_PLAN.md §5 item 12): a fence is the
 * library's job serial (job.c), not the GPU's 8-bit counters. It is
 * signalled when no member of the share group has that job open or its
 * render still running (share.c's ogles2_job_user). A fence made while
 * nothing is outstanding is signalled at once.
 *
 * The objects are the share group's (ES 3.0 appendix D), kept in a list so
 * that a name (a pointer) is checked before it is used.
 */
#include <exec/memory.h>
#include <proto/exec.h>
#include "ogles3_internal.h"
#include "v3d_context.h"
#include "nvidia_batch.h"
#include "rtg_draw.h"
#include <devices/timer.h>
#include <proto/timer.h>

struct OGLES3Sync
{
    struct OGLES3Sync *next;
    struct Library *card;
    struct NvidiaBatchFence fence;
    struct OGLES3RTGDraw *owner;
    RTG3DFence rtgFence;
    BOOL failed;
    ULONG serial;   /* the job it waits for; 0: signalled */
};

/* sync as one of the group's, or NULL. */
static struct OGLES3Sync *find(struct OGLES3Context *ctx, GLsync sync)
{
    struct OGLES3Sync *s;
    for (s = ctx->share->syncs; s; s = s->next)
        if ((GLsync)s == sync)
            return s;
    return 0;
}

/* Both backends submit a marker for all preceding draws on this context. */
static LONG gpuFenceStatus(struct OGLES3Sync *s, BOOL wait)
{
    if (s->owner) {
        const struct RTG3DBinding *b = &s->owner->binding;
        LONG status = wait ? b->operations->wait(b->context, s->rtgFence)
                           : b->operations->poll(b->context, s->rtgFence);
        if (status != RTG3D_BUSY) {
            s->owner = NULL;
            s->failed = status != RTG3D_OK;
        }
        return status;
    }

    LONG status = wait ? nvidiaWaitBatchFence(s->card, &s->fence)
                       : nvidiaPollBatchFence(s->card, &s->fence);
    if (status == NVIDIA_FENCE_COMPLETE)
        return RTG3D_OK;
    return status == NVIDIA_FENCE_PENDING ? RTG3D_BUSY : RTG3D_DEVICE_LOST;
}

static BOOL signalled(struct OGLES3Context *ctx, struct OGLES3Sync *s)
{
    if (s->failed)
        return FALSE;
    if (s->owner || s->card)
        return gpuFenceStatus(s, FALSE) == RTG3D_OK;

    if (s->serial && !ogles2_job_uses(ctx, s->serial))
        s->serial = 0;
    return !s->serial;
}

GLsync ogles2_glFenceSync(struct OGLES3Context *ctx, GLenum condition, GLbitfield flags)
{
    struct OGLES3Sync *s;
    if (!ogles2_es3_entry(ctx))
        return 0;
    if (condition != GL_SYNC_GPU_COMMANDS_COMPLETE) {
        ogles2_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
    if (flags) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    if (ctx->rtg_draw) {
        if (ogles2_rtg_enqueue(ctx->rtg_draw) != RTG3D_OK) {
            ogles2_error(ctx, GL_INVALID_OPERATION);
            return NULL;
        }
    } else if (!ogles2_nvidia_enqueue(ctx)) {
        return NULL;
    }
    if (!(s = AllocVec(sizeof(*s), MEMF_ANY | MEMF_CLEAR))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return 0;
    }
    if (ctx->rtg_draw && ctx->rtg_draw->lastFence) {
        s->owner = ctx->rtg_draw;
        s->rtgFence = s->owner->lastFence;
    } else if (getNvidiaDrawFence(ctx->nvidia_batch, &s->fence)) {
        s->card = OpenLibrary("nvidia.card", 1);
        if (s->card != ctx->nvidia.card || !s->card) {
            if (s->card)
                CloseLibrary(s->card);
            FreeVec(s);
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return NULL;
        }
    }

    /* the commands so far: the open job's, else the render still running */
    s->serial = ctx->v3d && ctx->v3d->frame_active ? ctx->job_serial : ctx->pend ? ctx->pend_serial : 0;
    s->next = ctx->share->syncs;
    ctx->share->syncs = s;
    return (GLsync)s;
}

GLboolean ogles2_glIsSync(struct OGLES3Context *ctx, GLsync sync)
{
    if (!ogles2_es3_entry(ctx))
        return GL_FALSE;
    return sync && find(ctx, sync) ? GL_TRUE : GL_FALSE;
}

void ogles2_glDeleteSync(struct OGLES3Context *ctx, GLsync sync)
{
    if (ctx && ctx->share && ctx->share->labels)
        ogles2_label_forget(ctx, GL_SYNC_FENCE, (ULONG)sync); /* KHR_debug's label */
    struct OGLES3Sync **p, *s;
    if (!ogles2_es3_entry(ctx) || !sync)
        return;
    for (p = &ctx->share->syncs; (s = *p); p = &s->next)
        if ((GLsync)s == sync) {
            *p = s->next;
            if (s->card)
                CloseLibrary(s->card);
            FreeVec(s);
            return;
        }
    ogles2_error(ctx, GL_INVALID_VALUE);
}

/* The job a fence waits for rendered: the context's own open job flushed
 * (also without GL_SYNC_FLUSH_COMMANDS_BIT: the wait would never end), a
 * render of the group's waited for. Another member's open job is not
 * flushed from here: FALSE. */
static BOOL wait_for(struct OGLES3Context *ctx, struct OGLES3Sync *s)
{
    struct OGLES3Context *user = ogles2_job_user(ctx, s->serial);
    if (!user)
        return TRUE;
    if (user->v3d && user->v3d->frame_active && user->job_serial == s->serial) {
        if (user != ctx)
            return FALSE;
        ogles2_job_flush(ctx, FALSE);
    }
    ogles2_job_finish(user);
    return signalled(ctx, s);
}

/* A finite wait uses the public monotonic E-clock. Polling with timeout zero
 * neither opens the timer nor waits for a submission to retire. */
static GLenum clientWaitGPU(struct OGLES3Sync *s, GLuint64 timeout)
{
    LONG result = gpuFenceStatus(s, FALSE);
    if (result != RTG3D_BUSY)
        return result == RTG3D_OK ? GL_ALREADY_SIGNALED : GL_WAIT_FAILED;
    if (!timeout)
        return GL_TIMEOUT_EXPIRED;
    if (timeout == GL_TIMEOUT_IGNORED)
        return gpuFenceStatus(s, TRUE) == RTG3D_OK ?
            GL_CONDITION_SATISFIED : GL_WAIT_FAILED;

    struct timerequest timer = {0};
    timer.tr_node.io_Message.mn_Length = sizeof(timer);
    if (OpenDevice(TIMERNAME, UNIT_MICROHZ, &timer.tr_node, 0))
        return GL_WAIT_FAILED;

    struct Device *TimerBase = timer.tr_node.io_Device;
    struct EClockVal start, now;
    ULONG hz = ReadEClock(&start);
    GLuint64 seconds = timeout / 1000000000UL;
    GLuint64 fraction = ((timeout % 1000000000UL) * hz + 999999999UL) / 1000000000UL;
    GLuint64 limit = ~(GLuint64)0;
    if (hz && seconds <= (limit - fraction) / hz)
        limit = seconds * hz + fraction;

    GLuint64 begin = ((GLuint64)start.ev_hi << 32) | start.ev_lo;
    while (hz && (result = gpuFenceStatus(s, FALSE)) == RTG3D_BUSY) {
        ReadEClock(&now);
        GLuint64 ticks = ((GLuint64)now.ev_hi << 32) | now.ev_lo;
        if (ticks - begin >= limit)
            break;
    }
    CloseDevice(&timer.tr_node);
    if (!hz || (result != RTG3D_OK && result != RTG3D_BUSY))
        return GL_WAIT_FAILED;
    return result == RTG3D_OK ? GL_CONDITION_SATISFIED : GL_TIMEOUT_EXPIRED;
}

GLenum ogles2_glClientWaitSync(struct OGLES3Context *ctx, GLsync sync, GLbitfield flags, GLuint64 timeout)
{
    struct OGLES3Sync *s;
    if (!ogles2_es3_entry(ctx))
        return GL_WAIT_FAILED;
    if (!(s = find(ctx, sync))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return GL_WAIT_FAILED;
    }
    if (flags & ~(GLbitfield)GL_SYNC_FLUSH_COMMANDS_BIT) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return GL_WAIT_FAILED;
    }
    if (s->failed)
        return GL_WAIT_FAILED;
    if (s->owner || s->card)
        return clientWaitGPU(s, timeout);
    if (signalled(ctx, s))
        return GL_ALREADY_SIGNALED;
    if (!timeout) {
        /* not waiting, but the flush the bit asks for */
        if ((flags & GL_SYNC_FLUSH_COMMANDS_BIT) && ctx->v3d && ctx->v3d->frame_active &&
            ctx->job_serial == s->serial)
            ogles2_job_flush(ctx, FALSE);
        return GL_TIMEOUT_EXPIRED;
    }
    /* A render takes milliseconds: any timeout is waited out in full. */
    return wait_for(ctx, s) ? GL_CONDITION_SATISFIED : GL_TIMEOUT_EXPIRED;
}

/* The GPU runs the jobs in order: a server-side wait has nothing to wait for. */
void ogles2_glWaitSync(struct OGLES3Context *ctx, GLsync sync, GLbitfield flags, GLuint64 timeout)
{
    if (!ogles2_es3_entry(ctx))
        return;
    struct OGLES3Sync *s = find(ctx, sync);
    if (!s || flags || timeout != GL_TIMEOUT_IGNORED) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (s->failed || ((s->owner && s->owner != ctx->rtg_draw) ||
        (s->card && s->fence.board != ctx->nvidia.board)) &&
        gpuFenceStatus(s, TRUE) != RTG3D_OK)
        ogles2_error(ctx, GL_INVALID_OPERATION);
}

void ogles2_glGetSynciv(struct OGLES3Context *ctx, GLsync sync, GLenum pname, GLsizei bufSize, GLsizei *length,
                        GLint *values)
{
    struct OGLES3Sync *s;
    GLint v;
    if (!ogles2_es3_entry(ctx))
        return;
    if (!(s = find(ctx, sync))) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    switch (pname) {
    case GL_OBJECT_TYPE:    v = GL_SYNC_FENCE; break;
    case GL_SYNC_STATUS:    v = signalled(ctx, s) ? GL_SIGNALED : GL_UNSIGNALED; break;
    case GL_SYNC_CONDITION: v = GL_SYNC_GPU_COMMANDS_COMPLETE; break;
    case GL_SYNC_FLAGS:     v = 0; break;
    default:
        ogles2_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (bufSize < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (bufSize > 0 && values)
        values[0] = v;
    if (length)
        *length = bufSize > 0 ? 1 : 0;
}

/* aglDestroyContext: the group's with its last member. */
void ogles2_syncs_free(struct OGLES3Context *ctx)
{
    struct OGLES3Share *sh = ctx->share;
    struct OGLES3Sync *s;
    if (!sh)
        return;
    if (ctx->rtg_draw) {
        /* A shared GLsync can outlive the context whose provider owns its fence. */
        for (s = sh->syncs; s; s = s->next) {
            if (s->owner == ctx->rtg_draw) {
                s->failed = gpuFenceStatus(s, TRUE) != RTG3D_OK;
                s->owner = NULL;
            }
        }
    }
    if (sh->members != 1)
        return;
    while ((s = sh->syncs)) {
        sh->syncs = s->next;
        if (s->card)
            CloseLibrary(s->card);
        FreeVec(s);
    }
}
