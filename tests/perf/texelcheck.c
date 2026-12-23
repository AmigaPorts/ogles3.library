/*
 * texelcheck: ogles3/texels.c's rows (the library's own object) against the
 * per-texel code texture.c had before them (texels_ref.h): every format and
 * type of the uploads, the packing into the stored formats and the
 * read-backs, over random texels a quarter of which are special values
 * (zeros, subnormals, infinities, NaNs, halfway cases), odd addresses, rows
 * of 1 to 67 texels, in place too; and both's speeds. A NaN may differ in
 * its bits (the old code passed floats through the FPU), nothing else.
 * Run after a change of texels.c.   usage: texelcheck
 * Compile it with the library's CFLAGS: without their -fbbb the compiler
 * drops a truncation of some float to integer conversions, and the old
 * code's 10-bit values come out rounded.
 */
#include <stdio.h>
#include <string.h>
#include <devices/timer.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include "ogles3_internal.h"
#include "v3d_hw.h"
#include "texels.h"

struct OGLES3Texture { UBYTE hw_type, cpp, swizzle[4]; };
static ULONG f2u(GLfloat f) { union { GLfloat f; ULONG u; } x; x.f = f; return x.u; }
static GLfloat u2f(ULONG u) { union { GLfloat f; ULONG u; } x; x.u = u; return x.f; }
static int ilog2f(GLfloat x) { return (int)((f2u(x) >> 23) & 255) - 127; }
#include "texels_ref.h"

struct Device *TimerBase;
#define N 4096
static ULONG in[N * 4 + 8], old[N * 4 + 8], new[N * 4 + 8];
static unsigned long checks, wrong;
static ULONG seed = 1;

static ULONG rnd(void)
{
    seed = seed * 1664525UL + 1013904223UL;
    return seed >> 8 ^ seed << 13;
}

static double now(void)
{
    struct EClockVal v;
    ULONG f = ReadEClock(&v);
    return ((double)v.ev_hi * 4294967296.0 + v.ev_lo) * 1e9 / f;
}

/* what the input holds: random bits, floats near what the formats keep,
 * or halves; a quarter special */
enum { BITS, FLOATS, INTS, PICTURE };
static void fill(int kind)
{
    static const ULONG fl[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc00000, 0x7f800001,
                               0xffffffff, 1, 0x007fffff, 0x00800000, 0x387fffff, 0x38800000, 0x38801000, 0x38800fff,
                               0x477fefff, 0x477ff000, 0x47800000, 0x477fffff, 0x33000000, 0x32ffffff, 0x33800000,
                               0x3f000000, 0x3effffff, 0x3b000000, 0x47ffffff, 0x3f801000, 0x3f803000, 0x3f800001};
    static const ULONG bi[] = {0, 0x80008000, 0x7c007c00, 0xfc00fc00, 0x7c017e00, 0x03ff0001, 0x83ff0400, 0x7bff3c00,
                               0x80818283, 0x7f7f7f7f, 0xffffffff, 0x0000ffff, 0xffff0000, 0x7fffffff, 0x3c003800};
    ULONG i, r;
    for (i = 0; i < N * 4 + 8; i++) {
        r = rnd();
        if (kind == PICTURE)
            in[i] = 0x3c800000UL + (r & 0x03ffffff);
        else if (!(r & 3))
            in[i] = kind == FLOATS ? fl[(r >> 4) % (sizeof(fl) / 4)] : kind == INTS ? (r >> 4) % 5 - 2
                                   : bi[(r >> 4) % (sizeof(bi) / 4)];
        else if (kind == FLOATS) /* mostly -2 to 2 and the halves' range, half of them halfway between halves */
            in[i] = (rnd() & 0x80000000UL) | (((r >> 4 & 3) ? 112 + (r >> 6 & 15) : 90 + (r >> 6) % 70) << 23) |
                    (r & 1024 ? (rnd() & 0x7ff000) | 0x1000 : rnd() & 0x7fffff);
        else
            in[i] = rnd();
    }
}

static BOOL same(ULONG a, ULONG b, BOOL floats)
{
    return a == b || (floats && (a & 0x7fffffff) > 0x7f800000 && (b & 0x7fffffff) > 0x7f800000);
}

/* `bytes` of old and new; `size` of a value (4: floats, compared as such;
 * 2: halves, their order the GPU's; 1) */
static BOOL compare(const char *what, int a, int b, ULONG bytes, int size)
{
    ULONG i;
    checks++;
    for (i = 0; i < (bytes + 3) / 4; i++) {
        BOOL ok = same(old[i], new[i], size == 4);
        if (!ok && size == 2) {
            ULONG o = (old[i] >> 8 & 0xff00ff) | (old[i] & 0xff00ff) << 8,
                  w = (new[i] >> 8 & 0xff00ff) | (new[i] & 0xff00ff) << 8;
            ok = ((o ^ w) >> 16 == 0 || ((o >> 16 & 0x7fff) > 0x7c00 && (w >> 16 & 0x7fff) > 0x7c00)) &&
                 (((o ^ w) & 0xffff) == 0 || ((o & 0x7fff) > 0x7c00 && (w & 0x7fff) > 0x7c00));
        }
        if (!ok) {
            if (wrong++ < 40)
                printf("%s %x %x: word %lu is %08lx, not %08lx\n", what, a, b, (unsigned long)i, (unsigned long)new[i],
                       (unsigned long)old[i]);
            return FALSE;
        }
    }
    return TRUE;
}

#define ROWS(OLD, NEW, NAME, A, B, BYTES, SIZE)                                                     \
    do {                                                                                            \
        static const ULONG lens[] = {N, 1, 2, 3, 5, 8, 31, 67};                                     \
        double t0, t1, t2;                                                                          \
        int r;                                                                                      \
        for (r = 0; r < 24; r++) {                                                                  \
            ULONG n = lens[r % 8], off = r < 8 ? 0 : r & 3;                                         \
            const UBYTE *s = (const UBYTE *)in + off;                                               \
            BOOL took;                                                                              \
            memset(old, 0xAA, sizeof(old));                                                         \
            memset(new, 0xAA, sizeof(new));                                                         \
            t0 = now(); OLD; t1 = now(); took = NEW; t2 = now();                                    \
            if (!took) { printf("%s %x %x: not taken\n", NAME, A, B); wrong++; break; }             \
            if (!compare(NAME, A, B, sizeof(old), SIZE)) break;                                     \
            (void)(BYTES);                                                                          \
            if (!r) printf("%-12s %5x %5x  %4ld -> %3ld ns\n", NAME, A, B, (long)((t1 - t0) / N),   \
                           (long)((t2 - t1) / N));                                                  \
        }                                                                                           \
    } while (0)

#define F(x) V3D_TEXTURE_DATA_FORMAT_##x
#define R v3d_SWIZZLE_RED
#define G v3d_SWIZZLE_GREEN
#define B v3d_SWIZZLE_BLUE
#define A v3d_SWIZZLE_ALPHA
#define O v3d_SWIZZLE_ONE
#define Z v3d_SWIZZLE_ZERO

static int mode_of(const struct OGLES3Texture *t) /* texture.c's texel_mode */
{
    return t->swizzle[3] == R ? TEXELS_ALPHA : t->swizzle[1] == R ? TEXELS_GREY : t->swizzle[3] == O ? TEXELS_ONE : 0;
}

int main(void)
{
    static const GLenum formats[] = {GL_RGBA, GL_RGB, GL_RG, GL_RED, GL_LUMINANCE_ALPHA, GL_LUMINANCE, GL_ALPHA};
    static const GLenum ints[] = {GL_RED_INTEGER, GL_RG_INTEGER, GL_RGB_INTEGER, GL_RGBA_INTEGER};
    static const GLenum itypes[] = {GL_BYTE, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_INT, GL_UNSIGNED_INT};
    static const struct OGLES3Texture wide[] = {
        {F(R32F), 4, {R, Z, Z, O}}, {F(R32F), 4, {R, R, R, O}}, {F(R32F), 4, {Z, Z, Z, R}},
        {F(RG32F), 8, {R, G, Z, O}}, {F(RG32F), 8, {R, R, R, G}},
        {F(RGBA32F), 16, {R, G, B, A}}, {F(RGBA32F), 16, {R, G, B, O}},
        {F(R16F), 2, {R, Z, Z, O}}, {F(R16F), 2, {R, R, R, O}}, {F(R16F), 2, {Z, Z, Z, R}},
        {F(RG16F), 4, {R, G, Z, O}}, {F(RG16F), 4, {R, R, R, G}},
        {F(RGBA16F), 8, {R, G, B, A}}, {F(RGBA16F), 8, {R, G, B, O}},
        {F(RGB10A2), 4, {R, G, B, A}}, {F(RGB10A2), 4, {R, G, B, O}},
        {F(R11FG11FB10F), 4, {R, G, B, O}}, {F(R8_SNORM), 1, {R, Z, Z, O}}, {F(RG8_SNORM), 2, {R, G, Z, O}},
        {F(RGBA8_SNORM), 4, {R, G, B, A}}};
    static const struct OGLES3Texture whole[] = {
        {F(R8I), 1, {R, Z, Z, O}}, {F(R8UI), 1, {R, Z, Z, O}}, {F(RG8I), 2, {R, G, Z, O}}, {F(RG8UI), 2, {R, G, Z, O}},
        {F(RGBA8I), 4, {R, G, B, A}}, {F(RGBA8UI), 4, {R, G, B, A}}, {F(R16I), 2, {R, Z, Z, O}},
        {F(R16UI), 2, {R, Z, Z, O}}, {F(RG16I), 4, {R, G, Z, O}}, {F(RG16UI), 4, {R, G, Z, O}},
        {F(RGBA16I), 8, {R, G, B, A}}, {F(RGBA16UI), 8, {R, G, B, A}}, {F(R32I), 4, {R, Z, Z, O}},
        {F(R32UI), 4, {R, Z, Z, O}}, {F(RG32I), 8, {R, G, Z, O}}, {F(RG32UI), 8, {R, G, Z, O}},
        {F(RGBA32I), 16, {R, G, B, A}}, {F(RGBA32UI), 16, {R, G, B, A}}, {F(RGB10A2UI), 4, {R, G, B, A}},
        {F(DEPTH_COMP16), 2, {R, Z, Z, O}}, {F(DEPTH24X8), 4, {R, Z, Z, O}}, {F(DEPTH_COMP32F), 4, {R, R, R, O}}};
    static const struct OGLES3Texture bytes[] = {
        {F(RGB565), 2, {R, G, B, O}}, {F(RGBA4), 2, {R, G, B, A}}, {F(RGB5A1), 2, {R, G, B, A}},
        {F(R8), 1, {R, Z, Z, O}}, {F(R8), 1, {R, R, R, O}}, {F(R8), 1, {Z, Z, Z, R}}, {F(RG8), 2, {R, G, Z, O}},
        {F(RG8), 2, {R, R, R, G}}, {F(RGBA8), 4, {R, G, B, A}}, {F(RGBA8), 4, {R, G, B, O}}};
    struct MsgPort *port = CreateMsgPort();
    struct timerequest *req = port ? (struct timerequest *)CreateIORequest(port, sizeof(*req)) : 0;
    int i, j;
    if (!req || OpenDevice("timer.device", UNIT_ECLOCK, (struct IORequest *)req, 0))
        return 20;
    TimerBase = req->tr_node.io_Device;
    fill(BITS);
    for (i = 0; i < 7; i++) {
        ROWS(convert_float((UBYTE *)old, 0, s, formats[i], GL_HALF_FLOAT, n, 1, 0),
             ogles2_texels_float(new, s, formats[i], GL_HALF_FLOAT, n), "half", (int)formats[i], 0, n * 16, 4);
        if (i < 4)
            ROWS(convert_float((UBYTE *)old, 0, s, formats[i], GL_BYTE, n, 1, 0),
                 ogles2_texels_float(new, s, formats[i], GL_BYTE, n), "snorm", (int)formats[i], 0, n * 16, 4);
    }
    {
        static const GLenum p[] = {GL_UNSIGNED_INT_2_10_10_10_REV, GL_UNSIGNED_INT_2_10_10_10_REV,
                                   GL_UNSIGNED_INT_10F_11F_11F_REV, GL_UNSIGNED_INT_5_9_9_9_REV};
        for (i = 0; i < 4; i++)
            ROWS(convert_float((UBYTE *)old, 0, s, i ? GL_RGB : GL_RGBA, p[i], n, 1, 0),
                 ogles2_texels_float(new, s, i ? GL_RGB : GL_RGBA, p[i], n), "packed", (int)p[i], i, n * 16, 4);
    }
    for (i = 0; i < 4; i++)
        for (j = 0; j < 6; j++)
            ROWS(convert_int((UBYTE *)old, 0, s, ints[i], itypes[j], n, 1, 0),
                 ogles2_texels_int(new, s, i + 1, itypes[j], n), "int", (int)ints[i], (int)itypes[j], n * 16, 1);
    ROWS(convert_int((UBYTE *)old, 0, s, GL_RGBA_INTEGER, GL_UNSIGNED_INT_2_10_10_10_REV, n, 1, 0),
         ogles2_texels_int(new, s, 4, GL_UNSIGNED_INT_2_10_10_10_REV, n), "int 1010102", 0, 0, n * 16, 1);
    /* the read-backs */
    for (i = 0; i < (int)(sizeof(wide) / sizeof(wide[0])); i++)
        ROWS(unpack_wide(&wide[i], s, (UBYTE *)old, n),
             ogles2_texels_unpack(wide[i].hw_type, mode_of(&wide[i]), s, new, n), "read", wide[i].hw_type,
             mode_of(&wide[i]), n * 16, 4);
    for (i = 0; i < (int)(sizeof(whole) / sizeof(whole[0])); i++)
        ROWS((depth_type(whole[i].hw_type) ? unpack_depth(&whole[i], s, old, n)
                                           : unpack_wide(&whole[i], s, (UBYTE *)old, n)),
             ogles2_texels_unpack(whole[i].hw_type, mode_of(&whole[i]), s, new, n), "read int", whole[i].hw_type, 0,
             n * 16, 1);
    for (i = 0; i < (int)(sizeof(bytes) / sizeof(bytes[0])); i++)
        ROWS(unpack(&bytes[i], s, (UBYTE *)old, n),
             (ogles2_texels_rgba8(bytes[i].hw_type, mode_of(&bytes[i]), s, new, n), TRUE), "read bytes",
             bytes[i].hw_type, mode_of(&bytes[i]), n * 4, 1);
    /* in place, where a stored texel is as large as the copy's */
    ROWS(unpack_wide(&wide[5], s, (UBYTE *)old, n),
         (memcpy(new, s, n * 16), ogles2_texels_unpack(F(RGBA32F), 0, (UBYTE *)new, new, n)), "in place", 0, 0, 0, 4);
    ROWS(unpack_wide(&wide[6], s, (UBYTE *)old, n),
         (memcpy(new, s, n * 16), ogles2_texels_unpack(F(RGBA32F), TEXELS_ONE, (UBYTE *)new, new, n)), "in place", 1, 0,
         0, 4);
    ROWS(unpack_depth(&whole[20], s, old, n),
         (memcpy(new, s, n * 4), ogles2_texels_unpack(F(DEPTH24X8), 0, (UBYTE *)new, new, n)), "in place", 2, 0, 0, 1);
    ROWS(unpack(&bytes[9], s, (UBYTE *)old, n),
         (memcpy(new, s, n * 4), ogles2_texels_rgba8(F(RGBA8), TEXELS_ONE, (UBYTE *)new, new, n), TRUE), "in place", 3, 0,
         0, 1);
    {
        ULONG k;
        for (k = 0; k < N * 2; k++) /* halves of 0.03 to 2 */
            in[k] = 0x28002800UL + (rnd() & 0x17ff17ffUL);
        ROWS(convert_float((UBYTE *)old, 0, s, GL_RGBA, GL_HALF_FLOAT, n, 1, 0),
             ogles2_texels_float(new, s, GL_RGBA, GL_HALF_FLOAT, n), "half usual", 0, 0, n * 16, 4);
        for (k = 0; k < N * 2; k++) /* and zeros of both signs */
            in[k] = rnd() & 0x80008000UL;
        ROWS(convert_float((UBYTE *)old, 0, s, GL_RGBA, GL_HALF_FLOAT, n, 1, 0),
             ogles2_texels_float(new, s, GL_RGBA, GL_HALF_FLOAT, n), "half zero", 0, 0, n * 16, 4);
    }
    /* the packing, from what the RAM copy holds */
    fill(FLOATS);
    for (j = 0; j < 2; j++, fill(PICTURE)) /* then what a picture holds, for the speeds */
    for (i = j ? 7 : 0; i < 17; i++)
        ROWS(pack_wide(&wide[i], s, (UBYTE *)old, n),
             ogles2_texels_pack(wide[i].hw_type, mode_of(&wide[i]), (const ULONG *)s, (UBYTE *)new, n), "store",
             wide[i].hw_type, mode_of(&wide[i]), n * wide[i].cpp, wide[i].hw_type == F(R16F) ||
             wide[i].hw_type == F(RG16F) || wide[i].hw_type == F(RGBA16F) ? 2 : 1);
    fill(INTS);
    for (i = 0; i < (int)(sizeof(whole) / sizeof(whole[0])); i++)
        ROWS(pack_wide(&whole[i], s, (UBYTE *)old, n),
             ogles2_texels_pack(whole[i].hw_type, mode_of(&whole[i]), (const ULONG *)s, (UBYTE *)new, n), "store int",
             whole[i].hw_type, 0, n * whole[i].cpp, 1);
    printf("texelcheck: %lu checks, %lu wrong\n", checks, wrong);
    CloseDevice((struct IORequest *)req);
    DeleteIORequest((struct IORequest *)req);
    DeleteMsgPort(port);
    return wrong ? 20 : 0;
}
