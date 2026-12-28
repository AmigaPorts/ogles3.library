/*
 * The on-target shader compiler, seen from the library (plan section 8.4,
 * stage S2): v3dglslc running as a server process (v3dp/v3dglsl_port.h).
 *
 * The compiler is a separate program, not a library: it is Mesa built with
 * GCC 16 and libnix, ogles2 is GCC 6 and clib2, and a process keeps the two
 * C runtimes, Mesa's C++ static constructors and its 19 MB apart. It is
 * started on the first program the library has no binary for, stays
 * resident (its start costs about a second, a compile about 0.2 s on the
 * A1200), serves every program that uses the library one request at a
 * time, and is stopped when the library is expunged or a program calls
 * glReleaseShaderCompiler. It writes each program's .v3dp into the disk
 * cache, where the library then loads it like any other.
 */
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>
#include "ogles3_internal.h"
#include "../v3dp/v3dglsl_port.h"

/* Where the compiler is looked for: installed, then beside the program
 * that uses the library (its drawer's libs/, then the drawer itself), so a
 * program can bring it when it is not installed. */
static const char *const compiler_where[] = {"LIBS:v3dglslc3", "PROGDIR:libs/v3dglslc3", "PROGDIR:v3dglslc3"};
static char compiler_path[256]; /* the one found, as an absolute path ("" until then) */
#define COMPILER_STACK (4UL * 1024 * 1024) /* what the A1200 spike runs used */
#define START_TICKS    (60 * 50)           /* the first start reads 19 MB */

static BOOL server_up(void)
{
    BOOL up;
    Forbid();
    up = FindPort((STRPTR)V3DGLSL_PORT_NAME) != 0;
    Permit();
    return up;
}

/* An assign of that name exists (without the "insert volume" requester an
 * Open or Lock of a missing one would put up). */
static BOOL assign_exists(const char *name)
{
    struct DosList *dl = LockDosList(LDF_ASSIGNS | LDF_READ);
    BOOL found = FindDosEntry(dl, (STRPTR)name, LDF_ASSIGNS) != 0;
    UnLockDosList(LDF_ASSIGNS | LDF_READ);
    return found;
}

BOOL ogles2_cache_assigned(void)
{
    return assign_exists("OGLES3Cache");
}

/* Where compiled programs go: OGLES3Cache: if assigned (kept), else T:
 * (until the next reboot). The cache's own files are in its subdrawers
 * (ogles2_cache_subdir); this is its top, where caches before 1.0-beta2
 * kept them flat (still read). */
const char *ogles2_cache_dir(void)
{
    return ogles2_cache_assigned() ? "OGLES3Cache:" : "T:";
}

static void make_dir(const char *path)
{
    BPTR l;
    if ((l = Lock((STRPTR)path, SHARED_LOCK)) != 0 || (l = CreateDir((STRPTR)path)) != 0)
        UnLock(l);
}

/* The drawer a cache file whose name begins with hex digit `d` goes in:
 * OGLES3Cache:<compiler>/<d>/, made when missing; <compiler> is the
 * compiler's id (ogles2_compiler_id, 8 hex digits): another compiler's files
 * are in a drawer of their own, never read for this one (2026-11-17: a
 * rebuilt compiler's fixes were not seen until the cache was emptied by
 * hand). 16 subdrawers: a dEQP run leaves tens of thousands of files, and a
 * lookup in one drawer of them all was slow (the developer's call,
 * docs/GLES3_PLAN.md, the remaining gaps). Without a compiler,
 * OGLES3Cache:<d>/ as before; T: as it is without the assign. Into `buf`
 * (at least 32 bytes). */
const char *ogles2_cache_subdir(char *buf, char d)
{
    ULONG id, n;
    if (!ogles2_cache_assigned() || !((d >= '0' && d <= '9') || (d >= 'a' && d <= 'f')))
        return ogles2_cache_dir();
    strcpy(buf, "OGLES3Cache:");
    if ((id = ogles2_compiler_id()) != 0) {
        ogles2_format(buf + 12, 9, "%08lx", id);
        make_dir(buf);
        buf[20] = '/';
        buf[21] = 0;
    }
    n = strlen(buf);
    buf[n] = d;
    buf[n + 1] = 0;
    make_dir(buf);
    buf[n + 1] = '/';
    buf[n + 2] = 0;
    {
        static BOOL told;
        if (!told) {
            told = TRUE;
            ogles2_log("cache: %s", (ULONG)buf);
        }
    }
    return buf;
}

/* A cache from before its subdrawers, read only: OGLES3Cache: itself; NULL
 * with a compiler (its files may be another compiler's). */
const char *ogles2_cache_old(void)
{
    return ogles2_cache_assigned() && ogles2_compiler_id() ? 0 : ogles2_cache_dir();
}

/* The compiler (compiler_where's first): its size and build stamp, hashed
 * (never 0), or 0 when there is none. A shader record of a failed compile carries it, so
 * another compiler compiles that shader again (program.c). Not the file's
 * date: copying the same compiler again (as every A1200 test package does)
 * changes it. The size alone matched two different builds in M7 (19,538,220
 * bytes twice): the stamp ("$V3DGLSLC-STAMP:...$", build_m68k.sh) is in the
 * compiler's data hunk, which comes after its code, so the last 64 KB of
 * the file hold it. A compiler without one is known by its size. Found once
 * while the library is open. */
static ULONG compiler_id;

#define STAMP_TAIL 65536UL

/* FNV-1a over the stamp's text, from the file's tail; 0 if there is none. */
static ULONG stamp_hash(BPTR fh, ULONG size)
{
    static const char tag[] = "$V3DGLSLC-STAMP:";
    ULONG n = size < STAMP_TAIL ? size : STAMP_TAIL, i, k, h = 0;
    UBYTE *buf;
    LONG got;
    if (!n || !(buf = AllocVec(n, MEMF_ANY)))
        return 0;
    if (Seek(fh, -(LONG)n, OFFSET_END) >= 0 && (got = Read(fh, buf, (LONG)n)) > 0) {
        for (i = 0; i + sizeof(tag) - 1 < (ULONG)got && !h; i++) {
            if (memcmp(buf + i, tag, sizeof(tag) - 1))
                continue;
            h = 2166136261UL;
            for (k = i + sizeof(tag) - 1; k < (ULONG)got && buf[k] != '$'; k++)
                h = (h ^ buf[k]) * 16777619UL;
        }
    }
    FreeVec(buf);
    return h;
}

ULONG ogles2_compiler_id(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    struct FileInfoBlock *fib;
    APTR win = 0;
    BPTR lock = 0, fh;
    ULONG id = 0, size = 0;
    unsigned i;
    if (compiler_id)
        return compiler_id;
    /* No requester for a missing file or drawer. PROGDIR: is the calling
     * program's (a task has none: LIBS: only). The one found is kept as an
     * absolute path: the server is started from it, and another program's
     * PROGDIR: would name another drawer. */
    if (me->pr_Task.tc_Node.ln_Type != NT_PROCESS)
        lock = Lock((STRPTR)compiler_where[0], ACCESS_READ);
    else {
        win = me->pr_WindowPtr;
        me->pr_WindowPtr = (APTR)-1;
        for (i = 0; i < sizeof(compiler_where) / sizeof(compiler_where[0]) && !lock; i++)
            lock = Lock((STRPTR)compiler_where[i], ACCESS_READ);
        me->pr_WindowPtr = win;
    }
    if (!lock)
        return 0;
    if (!NameFromLock(lock, (STRPTR)compiler_path, sizeof(compiler_path))) {
        UnLock(lock);
        compiler_path[0] = 0;
        return 0;
    }
    if ((fib = AllocDosObject(DOS_FIB, 0))) {
        if (Examine(lock, fib)) {
            size = (ULONG)fib->fib_Size;
            id = size * 2654435761UL;
        }
        FreeDosObject(DOS_FIB, fib);
    }
    if (size && (fh = OpenFromLock(lock))) {
        lock = 0; /* the file handle has it now */
        id ^= stamp_hash(fh, size);
        Close(fh);
    }
    if (lock)
        UnLock(lock);
    compiler_id = id ? id : 1;
    ogles2_log("compiler: %s, %lu bytes, id %08lx", (ULONG)compiler_path, size, compiler_id);
    return compiler_id;
}

BOOL ogles2_compiler_installed(void)
{
    return ogles2_compiler_id() != 0;
}

static BOOL start_server(void)
{
    struct TagItem tags[6];
    char cmd[sizeof(compiler_path) + 16];
    BPTR in, out;
    LONG rc, t;
    if (!ogles2_compiler_id()) /* finds the compiler (compiler_path) */
        return FALSE;
    ogles2_format(cmd, sizeof(cmd), "\"%s\" SERVER", (ULONG)compiler_path);
    ogles2_log("compiler: starting %s", (ULONG)cmd);
    in = Open((STRPTR) "NIL:", MODE_OLDFILE);
    out = Open((STRPTR) "NIL:", MODE_NEWFILE);
    if (!in || !out) {
        if (in)
            Close(in);
        if (out)
            Close(out);
        return FALSE;
    }
    tags[0].ti_Tag = SYS_Input;    tags[0].ti_Data = (ULONG)in;
    tags[1].ti_Tag = SYS_Output;   tags[1].ti_Data = (ULONG)out;
    tags[2].ti_Tag = SYS_Asynch;   tags[2].ti_Data = TRUE;
    tags[3].ti_Tag = NP_StackSize; tags[3].ti_Data = COMPILER_STACK;
    tags[4].ti_Tag = NP_Name;      tags[4].ti_Data = (ULONG)V3DGLSL_PORT_NAME;
    tags[5].ti_Tag = TAG_DONE;
    rc = SystemTagList((STRPTR)cmd, tags);
    if (rc == -1) { /* not started: the handles are still ours */
        Close(in);
        Close(out);
        ogles2_log("compiler: %s could not be started", (ULONG)compiler_path);
        return FALSE;
    }
    for (t = 0; t < START_TICKS; t += 5) {
        if (server_up()) {
            ogles2_log("compiler: started (%ld s)", t / 50);
            return TRUE;
        }
        Delay(5);
    }
    /* A v3dglslc3 built before 2026-11-04 serves the port ogles2 uses, never ours. */
    ogles2_log("compiler: %s did not answer within %ld s (one older than the library?)", (ULONG)compiler_path,
               (LONG)START_TICKS / 50);
    return FALSE;
}

/* Sends `r` to the server; FALSE if there is none. */
static BOOL send(struct V3DGLSLRequest *r)
{
    struct MsgPort *port;
    Forbid();
    if ((port = FindPort((STRPTR)V3DGLSL_PORT_NAME)))
        PutMsg(port, &r->msg);
    Permit();
    return port != 0;
}

/* One request, start to reply: FALSE if the compiler could not be run;
 * else *result is the server's. */
static BOOL request(ULONG op, const char *vs, const char *fs, const char *bindings, const char *path,
                    char *log, ULONG log_size, LONG *result, const UBYTE *keys, ULONG keys_len, ULONG crc)
{
    struct V3DGLSLRequest r;
    struct MsgPort *reply;
    struct DateStamp t0, t1;
    BOOL sent;

    if (log_size)
        log[0] = 0;
    if (!(reply = CreateMsgPort()))
        return FALSE;
    memset(&r, 0, sizeof(r));
    r.msg.mn_Node.ln_Type = NT_MESSAGE;
    r.msg.mn_Length = sizeof(r);
    r.msg.mn_ReplyPort = reply;
    r.version = V3DGLSL_VERSION;
    r.op = op;
    r.vs = vs;
    r.fs = fs;
    r.out_path = path;
    r.bindings = bindings;
    r.keys = keys;
    r.keys_len = keys_len;
    r.layout_crc = crc;
    r.log = log;
    r.log_size = log_size;
    r.result = 2;

    DateStamp(&t0);
    /* Two programs may start it at once; the second server leaves again. */
    ObtainSemaphore(&OGLES3LibBase->compiler_lock);
    sent = send(&r) || (start_server() && send(&r));
    ReleaseSemaphore(&OGLES3LibBase->compiler_lock);
    if (!sent) {
        DeleteMsgPort(reply);
        return FALSE;
    }
    /* Wait for the reply, giving up if the server disappears (it replies to
     * everything queued when it quits, so only a crash loses a request). */
    while (!GetMsg(reply)) {
        if (!server_up()) {
            Delay(5);
            if (GetMsg(reply))
                break;
            ogles2_log("compiler: the server went away during a compile");
            DeleteMsgPort(reply); /* r is lost with it; the server cannot use it */
            return FALSE;
        }
        Delay(1);
    }
    DeleteMsgPort(reply);
    DateStamp(&t1);
    ogles2_log("compiler: %s %s in %ld ms%s%s",
               (ULONG)(op == V3DGLSL_COMPILE || op == V3DGLSL_COMPILE_COMPUTE ? "shader" : op == V3DGLSL_COMPILE_VARIANT ? "variants" : "program"),
               (ULONG)(r.result ? "failed" : "compiled"),
               ((t1.ds_Days - t0.ds_Days) * 86400L * 50 + (t1.ds_Minute - t0.ds_Minute) * 3000L +
                (t1.ds_Tick - t0.ds_Tick)) * 20,
               (ULONG)(path ? ", " : ""), (ULONG)(path ? path : ""));
    *result = r.result;
    return TRUE;
}

BOOL ogles2_compile_program(const char *vs, const char *fs, const char *path, char *log,
                            ULONG log_size)
{
    LONG result;
    return request(V3DGLSL_LINK, vs, fs, 0, path, log, log_size, &result, 0, 0, 0) && result == 0;
}

/* As ogles2_compile_program, with glBindAttribLocation's bindings applied
 * before the link (aliased attributes). A compiler older than
 * V3DGLSL_LINK_BOUND refuses the request (result 3). */
BOOL ogles2_compile_program_bound(const char *vs, const char *fs, const char *bindings, const char *path,
                                  char *log, ULONG log_size)
{
    LONG result;
    return request(V3DGLSL_LINK_BOUND, vs, fs, bindings, path, log, log_size, &result, 0, 0, 0) && result == 0;
}

/* The variants for samplers that return 32 bits (the program's .v3dw). A
 * compiler older than V3DGLSL_LINK32 refuses the request (result 3). */
BOOL ogles2_compile_program_wide(const char *vs, const char *fs, const char *bindings, const char *path, char *log,
                                 ULONG log_size)
{
    LONG result; /* bindings: only a geometry shader in front is read (V3DGLSL_GEOM_MARK) */
    return request(V3DGLSL_LINK32, vs, fs, bindings, path, log, log_size, &result, 0, 0, 0) && result == 0;
}

/* The alpha-to-coverage variants (the program's .v3da). A compiler older
 * than V3DGLSL_LINK_A2C refuses the request (result 3). */
BOOL ogles2_compile_program_a2c(const char *vs, const char *fs, const char *bindings, const char *path, char *log,
                                ULONG log_size)
{
    LONG result;
    return request(V3DGLSL_LINK_A2C, vs, fs, bindings, path, log, log_size, &result, 0, 0, 0) && result == 0;
}

/* A program's draw-time variants (docs/GLES3_PLAN.md stage A item 5): the
 * keys' variants into the .v3dx beside `path` (a .v3dp's name), the
 * compiler checking the link against the program file's layout CRC. 1
 * written, 0 not (the log says why), -1 no compiler that knows the request
 * (none, or older than V3DGLSL_COMPILE_VARIANT: result 3). */
int ogles2_compile_variants(const char *vs, const char *fs, const char *bindings, const UBYTE *keys,
                            ULONG keys_len, ULONG layout_crc, const char *path, char *log, ULONG log_size)
{
    LONG result;
    if (!request(V3DGLSL_COMPILE_VARIANT, vs, fs, bindings, path, log, log_size, &result, keys, keys_len,
                 layout_crc))
        return -1;
    return result == 0 ? 1 : result == 3 ? -1 : 0;
}

/* ES 3.1: a compute program's .v3dp (docs/GLES3_PLAN.md stage D item 1). A
 * compiler older than V3DGLSL_LINK_COMPUTE refuses the request (result 3). */
BOOL ogles2_compile_compute(const char *cs, const char *path, char *log, ULONG log_size)
{
    LONG result;
    return request(V3DGLSL_LINK_COMPUTE, cs, 0, 0, path, log, log_size, &result, 0, 0, 0) && result == 0;
}

/* ES 3.1: a separable program (docs/GLES3_PLAN.md stage D item 5). A
 * compiler older than V3DGLSL_LINK_SEPARABLE refuses the request (result 3). */
BOOL ogles2_compile_separable(const char *vs, const char *fs, const char *bindings, const char *path, char *log,
                              ULONG log_size)
{
    LONG result;
    return request(V3DGLSL_LINK_SEPARABLE, vs, fs, bindings, path, log, log_size, &result, 0, 0, 0) && result == 0;
}

/* ES 3.1: a program pipeline's variants (docs/GLES3_PLAN.md stage D item 5):
 * vs's and fs's separable programs drawn through a Mesa pipeline, into the
 * .v3dx beside `path`, its layout CRC `layout_crc` (the library composes
 * it). A compiler older than V3DGLSL_LINK_PIPELINE refuses (result 3). */
BOOL ogles2_compile_pipeline(const char *vs, const char *fs, const char *bindings, ULONG layout_crc, const char *path,
                             char *log, ULONG log_size)
{
    LONG result;
    return request(V3DGLSL_LINK_PIPELINE, vs, fs, bindings, path, log, log_size, &result, 0, 0, layout_crc) &&
           result == 0;
}

/* ES 3.1: as ogles2_compile_shader, a compute shader. */
int ogles2_compile_compute_shader(const char *src, char *log, ULONG log_size)
{
    LONG result;
    if (!request(V3DGLSL_COMPILE_COMPUTE, src, 0, 0, 0, log, log_size, &result, 0, 0, 0))
        return -1;
    return result == 0 ? 1 : result == 1 ? 0 : -1;
}

/* EXT_geometry_shader: as ogles2_compile_shader, a geometry shader (a
 * compiler older than V3DGLSL_COMPILE_GEOMETRY answers 3: -1). */
int ogles2_compile_geometry_shader(const char *src, char *log, ULONG log_size)
{
    LONG result;
    if (!request(V3DGLSL_COMPILE_GEOMETRY, src, 0, 0, 0, log, log_size, &result, 0, 0, 0))
        return -1;
    return result == 0 ? 1 : result == 1 ? 0 : -1;
}

int ogles2_compile_shader(BOOL fragment, const char *src, char *log, ULONG log_size)
{
    LONG result;
    if (!request(V3DGLSL_COMPILE, fragment ? 0 : src, fragment ? src : 0, 0, 0, log, log_size, &result, 0, 0, 0))
        return -1;
    return result == 0 ? 1 : result == 1 ? 0 : -1;
}

/* Stops the server without waiting (also from LibExpunge, under Forbid):
 * a QUIT without a reply port belongs to the server, which frees it. */
void ogles2_compiler_stop(void)
{
    struct V3DGLSLRequest *r = AllocVec(sizeof(*r), MEMF_PUBLIC | MEMF_CLEAR);
    if (!r)
        return;
    r->msg.mn_Node.ln_Type = NT_MESSAGE;
    r->msg.mn_Length = sizeof(*r);
    r->version = V3DGLSL_VERSION;
    r->op = V3DGLSL_QUIT;
    if (!send(r))
        FreeVec(r);
}

void ogles2_glReleaseShaderCompiler(struct OGLES3Context *ctx)
{
    if (!ogles2_context_valid(ctx))
        return;
    if (ctx->nvidia.board)
        ogles2_nvidia_compiler_stop(ctx->share);
    else
        ogles2_compiler_stop(); /* started again by the next program without a binary */
}
