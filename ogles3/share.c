/*
 * Share groups (OGLES3_CCT_SHARE_WITH; GLES 2.0 appendix C; plan 13, M6).
 *
 * Every context belongs to a group, alone in it unless it was created to
 * share with another. The group holds the name tables of the objects GLES2
 * shares: textures, buffers, shaders and programs (with the program cache's
 * images) and renderbuffers (struct OGLES3Share). Framebuffers, the default
 * textures and every binding stay the context's own.
 *
 * What a job not rendered yet may read is looked for in every member's jobs:
 * job serials are unique across contexts (job.c), so an object's "last used
 * by job N" finds the member whose open or running job N is, and a block
 * that job reads is freed after its render (that member's retire list).
 *
 * The members may be used from several tasks (a loader task with a context
 * of its own, say). A change to a shared object can render, wait for or
 * defer through another member's job, so while a group has two members or
 * more every call into a member runs under the group's semaphore: the
 * dispatch table's wrappers take it (gen/gen_ogles2.py, through
 * ctx->share_lock), aglDestroyContext and aglCreateContext2 (joining) take
 * it themselves. A context alone in its group pays one test a call. Create
 * the contexts of a group before using them from several tasks: a call
 * already running in another task when the second member joins is not
 * waited for.
 *
 * A group whose every member was created with OGLES3_CCT_PISTORM_SHARE_ONE_TASK
 * by one task takes no semaphore: that task's calls come one after another
 * anyway (a game port's two contexts, 2026-12-21: the semaphore cost about
 * 1.1 ms a frame). Each swap, glFlush and glFinish of such a member checks
 * the task (ogles2_share_task_check); another's puts the semaphore back.
 */
#include <exec/memory.h>
#include <proto/exec.h>
#include <string.h>
#include "ogles3_internal.h"
#include "v3d_context.h"

/* The task every member was created by with OGLES3_CCT_PISTORM_SHARE_ONE_TASK,
 * else 0 (a member without it, or two tasks). */
static struct Task *one_task(const struct OGLES3Share *sh)
{
    const struct OGLES3Context *m;
    struct Task *t = sh->first ? sh->first->share_task : 0;
    for (m = sh->first; m && t; m = m->share_next)
        if (m->share_task != t)
            return 0;
    return t;
}

/* Every member takes the group's semaphore while there are two or more,
 * unless all are one task's by OGLES3_CCT_PISTORM_SHARE_ONE_TASK. */
static void set_locks(struct OGLES3Share *sh)
{
    struct OGLES3Context *m;
    struct SignalSemaphore *l = sh->members > 1 && !one_task(sh) ? &sh->lock : 0;
    for (m = sh->first; m; m = m->share_next)
        m->share_lock = l;
}

/* A call from another task than the one the group's members were created by
 * (ogles2_share_task_check): the promise is broken. The tag is forgotten for
 * every member, and the semaphore taken from the next call on; the calls
 * already made, and one running in the other task, were not protected. */
void ogles2_share_wrong_task(struct OGLES3Context *ctx)
{
    struct OGLES3Share *sh = ctx->share;
    struct OGLES3Context *m;
    ObtainSemaphore(&sh->lock);
    if (!ctx->share_lock && ctx->share_task) {
        for (m = sh->first; m; m = m->share_next)
            m->share_task = 0;
        set_locks(sh);
        ogles2_log("share group: context 0x%08lx called from task 0x%08lx, not the one "
                   "OGLES3_CCT_PISTORM_SHARE_ONE_TASK named: the group's semaphore from now on",
                   (ULONG)ctx, (ULONG)FindTask(0));
    }
    ReleaseSemaphore(&sh->lock);
}

BOOL ogles2_share_join(struct OGLES3Context *ctx, struct OGLES3Context *with)
{
    struct OGLES3Share *sh;
    if (with) {
        sh = with->share;
        ObtainSemaphore(&sh->lock); /* the members' calls walk the member list */
        if (!ogles2_nvidia_flush_draws(with)) {
            ReleaseSemaphore(&sh->lock);
            return FALSE;
        }
        ctx->share = sh;
        ctx->share_next = sh->first;
        sh->first = ctx;
        sh->members++;
        set_locks(sh);
        if (!ctx->share_lock)
            ogles2_log("share group: %ld contexts of task 0x%08lx (OGLES3_CCT_PISTORM_SHARE_ONE_TASK): no semaphore",
                       (LONG)sh->members, (ULONG)ctx->share_task);
        ReleaseSemaphore(&sh->lock);
        return TRUE;
    }
    if (!(sh = AllocVec(sizeof(*sh), MEMF_PUBLIC | MEMF_CLEAR)))
        return FALSE;
    InitSemaphore(&sh->lock);
    ctx->share = sh;
    ctx->share_next = 0;
    sh->first = ctx;
    sh->members = 1;
    ctx->share_lock = 0;
    return TRUE;
}

/* The caller holds the group's semaphore when it has other members
 * (aglDestroyContext). */
BOOL ogles2_share_leave(struct OGLES3Context *ctx)
{
    struct OGLES3Share *sh = ctx->share;
    struct OGLES3Context **pp;
    if (!sh)
        return TRUE;
    for (pp = &sh->first; *pp; pp = &(*pp)->share_next)
        if (*pp == ctx) {
            *pp = ctx->share_next;
            break;
        }
    ctx->share = 0;
    ctx->share_next = 0;
    ctx->share_lock = 0;
    if (--sh->members) {
        set_locks(sh);
        return FALSE;
    }
    /* The modules freed the objects and their tables (members was 1). */
    ogles2_labels_free(sh);
    FreeVec(sh);
    return TRUE;
}

struct OGLES3Context *ogles2_job_user(struct OGLES3Context *ctx, ULONG serial)
{
    struct OGLES3Context *m;
    if (!serial)
        return 0;
    m = ctx->share ? ctx->share->first : ctx;
    for (; m; m = ctx->share ? m->share_next : 0)
        if ((m->v3d && m->v3d->frame_active && serial == m->job_serial) || (m->pend && serial == m->pend_serial) ||
            (m->pend && m->pp_active && serial == m->pp_serial)) /* job.c's chain: the older render too */
            return m;
    return 0;
}

void ogles2_share_defer_free(struct OGLES3Context *ctx, ULONG serial, struct v3d_mem *m)
{
    struct OGLES3Context *user;
    if (!m->hostptr)
        return;
    /* A job not rendered yet uses it: freed after that job's render. The
     * frame's retire list nearly full (a buffer replaced before each of more
     * draws than it holds, all in one job: dEQP's copy_image on a 2D array,
     * a quad's vertices each draw), that job is rendered first and the block
     * freed now, as texture.c's before_change does; a full list leaked the
     * block and printed a line on the serial port for each (most of such a
     * dEQP case's time, 2026-11-17). */
    if ((user = ogles2_job_user(ctx, serial)) && user->v3d && user->v3d->frame.retire_count >= V3D_RETIRE_MAX - 8) {
        ogles2_job_flush(user, FALSE);
        ogles2_job_finish(user);
        user = 0;
    }
    if (user && user->v3d)
        v3d_frame_defer_free(&user->v3d->frame, m);
    else
        v3d_mem_free(ogles2_device(), m);
    memset(m, 0, sizeof(*m));
}

/* ---- name tables ----
 * A table of objects by name is an array: the object named n is at n. A
 * program may bind a name it never generated (GLES 2.0 4.4.1), and dEQP
 * binds random 32-bit ones: a table that grew to such a name took hundreds
 * of megabytes, or failed. A name from OGLES3_NEAR_NAMES on gets a slot of
 * its own past them instead, found through the table's short list. The
 * objects keep their names; loops over a table see every slot. */
GLuint ogles2_name_slot(struct OGLES3FarName **far, GLuint name, BOOL create)
{
    struct OGLES3FarName *f;
    GLuint slot = OGLES3_NEAR_NAMES;
    BOOL taken;
    if (name < OGLES3_NEAR_NAMES)
        return name;
    for (f = *far; f; f = f->next)
        if (f->name == name)
            return f->slot;
    if (!create)
        return OGLES3_NO_SLOT;
    do { /* the lowest far slot no name holds */
        taken = FALSE;
        for (f = *far; f; f = f->next)
            if (f->slot == slot) {
                taken = TRUE;
                slot++;
            }
    } while (taken);
    if (!(f = AllocVec(sizeof(*f), MEMF_ANY)))
        return OGLES3_NO_SLOT;
    f->name = name;
    f->slot = slot;
    f->next = *far;
    *far = f;
    return slot;
}

void ogles2_name_forget(struct OGLES3FarName **far, GLuint name)
{
    struct OGLES3FarName **p, *f;
    for (p = far; (f = *p); p = &f->next)
        if (f->name == name) {
            *p = f->next;
            FreeVec(f);
            return;
        }
}

void ogles2_names_free(struct OGLES3FarName **far)
{
    struct OGLES3FarName *f;
    while ((f = *far)) {
        *far = f->next;
        FreeVec(f);
    }
}
