/*
 * Rows of texels (texels.h): the loops texture.c had as calls and switches
 * for each texel (2026-12-23: 100 to 215 ns a texel for the float, integer
 * and 10-bit formats, 34 a pixel read back as bytes), one loop a format, on
 * the values' bits. tests/perf/texelcheck.c compares every one with the
 * code it replaced, special values too.
 */
#pragma GCC optimize ("O2") /* as fast as -O3, a third of its size */
#include <exec/types.h>
#include <string.h>
#include "ogles3_internal.h"
#include "v3d_hw.h"
#include "convert.h"
#include "texels.h"

#define ONE_F 0x3f800000UL /* 1.0f */

static __inline__ ULONG swap32(ULONG v)
{
    __asm__("ror.w #8,%0\n\tswap %0\n\tror.w #8,%0" : "+d"(v) : : "cc");
    return v;
}
/* The low word's bytes exchanged, the rest of v undefined */
static __inline__ UWORD swap16(ULONG v)
{
    __asm__("ror.w #8,%0" : "+d"(v) : : "cc");
    return (UWORD)v;
}
/* Two 16-bit values, each one's bytes exchanged */
static __inline__ ULONG swap_two(ULONG v)
{
    return ((v & 0x00ff00ffUL) << 8) | ((v >> 8) & 0x00ff00ffUL);
}

/* The bits of a float: the exact conversion's, whatever the FPU's state */
static __inline__ ULONG bits_of(GLfloat f)
{
    union { GLfloat f; ULONG u; } c;
    c.f = f;
    return c.u;
}

/* A half float's bits as a float's: subnormals, infinity, NaN apart, and
 * zero, which is common, without the call (on Emu68 a call and its return
 * cost several times the rest) */
static ULONG __attribute__((noinline)) rare_half(ULONG h)
{
    ULONG s = (h & 0x8000) << 16, m = h & 1023;
    if (h & 0x7c00)
        return s | 0x7f800000UL | (m << 13);
    return s | bits_of((GLfloat)m * (1.0f / 16777216.0f));
}
static __inline__ ULONG half_bits(ULONG h)
{
    ULONG m = h & 0x7fff;
    if (m - 0x0400 < 0x7c00 - 0x0400)
        return ((h & 0x8000) << 16) | ((m << 13) + 0x38000000UL);
    return m ? rare_half(h) : h << 16;
}
/* And back, rounded to the nearest (ties away from zero) */
static ULONG __attribute__((noinline)) rare_float(ULONG u)
{
    union { ULONG u; GLfloat f; } c;
    c.u = u;
    return ogles2_float_to_half(c.f);
}
static __inline__ ULONG to_half(ULONG u)
{
    ULONG m = u & 0x7fffffffUL;
    if (m - 0x38800000UL < 0x47800000UL - 0x38800000UL)
        return ((u >> 16) & 0x8000) | (((m - 0x38000000UL) >> 13) + ((u >> 12) & 1));
    return m ? rare_float(u) : u >> 16;
}
/* A float as an unsigned one of 11 or 10 bits (5 of them the exponent, as a
 * half's), rounded: negative values and NaN to zero */
static __inline__ ULONG to_small(ULONG u, int drop)
{
    ULONG h;
    if (!u || u > 0x7f800000UL)
        return 0;
    h = to_half(u);
    return h >= 0x7c00 ? 0x7c00UL >> drop : (h + (1UL << (drop - 1))) >> drop;
}

/* Every value of the small normalized types as a float's bits, and of the
 * packed ones' channels as a byte in its place, made at the first use */
static ULONG unorm10[1024], unorm2[4], snorm8[256], scale9[32];
static ULONG r5[32], g6[64], g5[32], b5[32];
static BOOL tables_made;
static void __attribute__((noinline)) make_tables(void)
{
    ULONG i;
    for (i = 0; i < 1024; i++)
        unorm10[i] = bits_of((GLfloat)i / 1023.0f);
    for (i = 0; i < 4; i++)
        unorm2[i] = bits_of((GLfloat)i / 3.0f);
    for (i = 0; i < 256; i++) {
        GLfloat f = (GLfloat)(BYTE)i / 127.0f;
        snorm8[i] = bits_of(f < -1.0f ? -1.0f : f);
    }
    for (i = 0; i < 32; i++) {
        ULONG v = i * 255 / 31;
        r5[i] = v << 24;
        g5[i] = v << 16;
        b5[i] = v << 8;
        scale9[i] = (i + 127 - 15 - 9) << 23; /* 2^(i - 24) */
    }
    for (i = 0; i < 64; i++)
        g6[i] = (i * 255 / 63) << 16;
    tables_made = TRUE;
}

/* Three 9-bit mantissas and a shared exponent (ES 3.0 3.7.3) */
static __inline__ void rgb9e5(ULONG v, ULONG *d)
{
    union { ULONG u; GLfloat f; } c;
    c.u = scale9[v >> 27];
    ((GLfloat *)d)[0] = (GLfloat)(LONG)(v & 511) * c.f;
    ((GLfloat *)d)[1] = (GLfloat)(LONG)((v >> 9) & 511) * c.f;
    ((GLfloat *)d)[2] = (GLfloat)(LONG)((v >> 18) & 511) * c.f;
    d[3] = ONE_F;
}

/* The formats' channels out of values GET gives of consecutive T */
#define FLOAT_ROWS(T, GET)                                                     \
    {                                                                          \
        const T *p = (const T *)s;                                             \
        ULONG v;                                                               \
        switch (format) {                                                      \
        case GL_RGBA:                                                          \
            for (; n; n--, p += 4, d += 4) {                                   \
                d[0] = GET(p[0]); d[1] = GET(p[1]); d[2] = GET(p[2]); d[3] = GET(p[3]); \
            }                                                                  \
            return TRUE;                                                       \
        case GL_RGB:                                                           \
            for (; n; n--, p += 3, d += 4) {                                   \
                d[0] = GET(p[0]); d[1] = GET(p[1]); d[2] = GET(p[2]); d[3] = ONE_F; \
            }                                                                  \
            return TRUE;                                                       \
        case GL_RG:                                                            \
            for (; n; n--, p += 2, d += 4) {                                   \
                d[0] = GET(p[0]); d[1] = GET(p[1]); d[2] = 0; d[3] = ONE_F;    \
            }                                                                  \
            return TRUE;                                                       \
        case GL_RED:                                                           \
            for (; n; n--, p++, d += 4) {                                      \
                d[0] = GET(p[0]); d[1] = 0; d[2] = 0; d[3] = ONE_F;            \
            }                                                                  \
            return TRUE;                                                       \
        case GL_LUMINANCE_ALPHA:                                               \
            for (; n; n--, p += 2, d += 4) {                                   \
                v = GET(p[0]); d[0] = v; d[1] = v; d[2] = v; d[3] = GET(p[1]); \
            }                                                                  \
            return TRUE;                                                       \
        case GL_LUMINANCE:                                                     \
            for (; n; n--, p++, d += 4) {                                      \
                v = GET(p[0]); d[0] = v; d[1] = v; d[2] = v; d[3] = ONE_F;     \
            }                                                                  \
            return TRUE;                                                       \
        case GL_ALPHA:                                                         \
            for (; n; n--, p++, d += 4) {                                      \
                d[0] = 0; d[1] = 0; d[2] = 0; d[3] = GET(p[0]);                \
            }                                                                  \
            return TRUE;                                                       \
        }                                                                      \
        return FALSE;                                                          \
    }
#define SAME(v)  (v)
#define SNORM(v) snorm8[v]

BOOL ogles2_texels_float(ULONG *d, const UBYTE *s, GLenum format, GLenum type, ULONG n)
{
    const ULONG *w = (const ULONG *)s;
    if (!tables_made)
        make_tables();
    switch (type) {
    case GL_FLOAT:
        if (format == GL_RGBA) {
            memcpy(d, s, n * 16);
            return TRUE;
        }
        FLOAT_ROWS(ULONG, SAME)
    case GL_HALF_FLOAT:
    case GL_HALF_FLOAT_OES:
        FLOAT_ROWS(UWORD, half_bits)
    case GL_BYTE:
        FLOAT_ROWS(UBYTE, SNORM)
    case GL_UNSIGNED_INT_2_10_10_10_REV:
        for (; n; n--, d += 4) {
            ULONG v = *w++;
            d[0] = unorm10[v & 1023];
            d[1] = unorm10[(v >> 10) & 1023];
            d[2] = unorm10[(v >> 20) & 1023];
            d[3] = format == GL_RGB ? ONE_F : unorm2[v >> 30];
        }
        return TRUE;
    case GL_UNSIGNED_INT_10F_11F_11F_REV: /* a half float's top bits */
        for (; n; n--, d += 4) {
            ULONG v = *w++;
            d[0] = half_bits((v & 0x7ff) << 4);
            d[1] = half_bits(((v >> 11) & 0x7ff) << 4);
            d[2] = half_bits((v >> 22) << 5);
            d[3] = ONE_F;
        }
        return TRUE;
    case GL_UNSIGNED_INT_5_9_9_9_REV:
        for (; n; n--, d += 4) {
            rgb9e5(*w++, d);
        }
        return TRUE;
    }
    return FALSE;
}

#define INT_ROWS(T, S)                                                         \
    {                                                                          \
        const T *p = (const T *)s;                                             \
        switch (nc) {                                                          \
        case 4:                                                                \
            for (; n; n--, p += 4, d += 4) {                                   \
                d[0] = (ULONG)(S)p[0]; d[1] = (ULONG)(S)p[1]; d[2] = (ULONG)(S)p[2]; d[3] = (ULONG)(S)p[3]; \
            }                                                                  \
            return TRUE;                                                       \
        case 3:                                                                \
            for (; n; n--, p += 3, d += 4) {                                   \
                d[0] = (ULONG)(S)p[0]; d[1] = (ULONG)(S)p[1]; d[2] = (ULONG)(S)p[2]; d[3] = 1; \
            }                                                                  \
            return TRUE;                                                       \
        case 2:                                                                \
            for (; n; n--, p += 2, d += 4) {                                   \
                d[0] = (ULONG)(S)p[0]; d[1] = (ULONG)(S)p[1]; d[2] = 0; d[3] = 1; \
            }                                                                  \
            return TRUE;                                                       \
        case 1:                                                                \
            for (; n; n--, p++, d += 4) {                                      \
                d[0] = (ULONG)(S)p[0]; d[1] = 0; d[2] = 0; d[3] = 1;           \
            }                                                                  \
            return TRUE;                                                       \
        }                                                                      \
        return FALSE;                                                          \
    }

BOOL ogles2_texels_int(ULONG *d, const UBYTE *s, int nc, GLenum type, ULONG n)
{
    switch (type) {
    case GL_BYTE:           INT_ROWS(BYTE, LONG)
    case GL_UNSIGNED_BYTE:  INT_ROWS(UBYTE, ULONG)
    case GL_SHORT:          INT_ROWS(WORD, LONG)
    case GL_UNSIGNED_SHORT: INT_ROWS(UWORD, ULONG)
    case GL_INT:
    case GL_UNSIGNED_INT:
        if (nc == 4) {
            memcpy(d, s, n * 16);
            return TRUE;
        }
        INT_ROWS(ULONG, ULONG)
    case GL_UNSIGNED_INT_2_10_10_10_REV: {
        const ULONG *w = (const ULONG *)s;
        for (; n; n--, d += 4) {
            ULONG v = *w++;
            d[0] = v & 1023;
            d[1] = (v >> 10) & 1023;
            d[2] = (v >> 20) & 1023;
            d[3] = v >> 30;
        }
        return TRUE;
    }
    }
    return FALSE;
}

BOOL ogles2_texels_pack(UBYTE hw, int mode, const ULONG *s, UBYTE *dst, ULONG n)
{
    ULONG *d = (ULONG *)dst;
    UWORD *h = (UWORD *)dst;
    int second = mode & TEXELS_GREY ? 3 : 1; /* the second channel: alpha, or green */
    switch (hw) {
    case V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP16:
        for (; n; n--)
            *h++ = swap16(*s++);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_DEPTH24X8:
    case V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP32F:
        ogles2_swap_longs(d, s, n);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA32F:
    case V3D_TEXTURE_DATA_FORMAT_RGBA32I:
    case V3D_TEXTURE_DATA_FORMAT_RGBA32UI:
        ogles2_swap_longs(d, s, n * 4);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG32I:
    case V3D_TEXTURE_DATA_FORMAT_RG32UI:
        second = 1;
        /* fall through */
    case V3D_TEXTURE_DATA_FORMAT_RG32F:
        for (; n; n--, s += 4) {
            *d++ = swap32(s[0]);
            *d++ = swap32(s[second]);
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R32F:
        if (mode & TEXELS_ALPHA)
            s += 3;
        /* fall through */
    case V3D_TEXTURE_DATA_FORMAT_R32I:
    case V3D_TEXTURE_DATA_FORMAT_R32UI:
        for (; n; n--, s += 4)
            *d++ = swap32(s[0]);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA16F:
        for (; n; n--, s += 4) {
            *d++ = swap_two((to_half(s[0]) << 16) | to_half(s[1]));
            *d++ = swap_two((to_half(s[2]) << 16) | to_half(s[3]));
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG16F:
        for (; n; n--, s += 4)
            *d++ = swap_two((to_half(s[0]) << 16) | to_half(s[second]));
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R16F:
        if (mode & TEXELS_ALPHA)
            s += 3;
        for (; n; n--, s += 4)
            *h++ = swap16(to_half(s[0]));
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F:
        for (; n; n--, s += 4)
            *d++ = swap32(to_small(s[0], 4) | to_small(s[1], 4) << 11 | to_small(s[2], 5) << 22);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGB10A2:
        for (; n; n--, s += 4) {
            const GLfloat *f = (const GLfloat *)s;
            ULONG v = 0;
            int c;
            for (c = 3; c >= 0; c--) {
                GLfloat x = f[c] < 0.0f ? 0.0f : f[c] > 1.0f ? 1.0f : f[c];
                v = v << 10 | (ULONG)(x * (c == 3 ? 3.0f : 1023.0f) + 0.5f);
            }
            *d++ = swap32(v);
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGB10A2UI:
        for (; n; n--, s += 4)
            *d++ = swap32((s[0] & 1023) | (s[1] & 1023) << 10 | (s[2] & 1023) << 20 | s[3] << 30);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA8I:
    case V3D_TEXTURE_DATA_FORMAT_RGBA8UI:
        for (; n; n--, s += 4)
            *d++ = s[0] << 24 | (s[1] & 255) << 16 | (s[2] & 255) << 8 | (s[3] & 255);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG8I:
    case V3D_TEXTURE_DATA_FORMAT_RG8UI:
        for (; n; n--, s += 4)
            *h++ = (UWORD)(s[0] << 8 | (s[1] & 255));
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R8I:
    case V3D_TEXTURE_DATA_FORMAT_R8UI:
        for (; n; n--, s += 4)
            *dst++ = (UBYTE)s[0];
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA16I:
    case V3D_TEXTURE_DATA_FORMAT_RGBA16UI:
        for (; n; n--, s += 4) {
            *d++ = swap_two(s[0] << 16 | (s[1] & 0xffff));
            *d++ = swap_two(s[2] << 16 | (s[3] & 0xffff));
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG16I:
    case V3D_TEXTURE_DATA_FORMAT_RG16UI:
        for (; n; n--, s += 4)
            *d++ = swap_two(s[0] << 16 | (s[1] & 0xffff));
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R16I:
    case V3D_TEXTURE_DATA_FORMAT_R16UI:
        for (; n; n--, s += 4)
            *h++ = swap16(s[0]);
        return TRUE;
    }
    return FALSE;
}

/* One channel's value where the mode has it */
#define UNPACK_ONE(GET)                                                        \
    if (mode & TEXELS_ALPHA)                                                   \
        for (; n; n--, d += 4) {                                               \
            d[0] = 0; d[1] = 0; d[2] = 0; d[3] = GET;                          \
        }                                                                      \
    else if (mode & TEXELS_GREY)                                               \
        for (; n; n--, d += 4) {                                               \
            v = GET; d[0] = v; d[1] = v; d[2] = v; d[3] = ONE_F;               \
        }                                                                      \
    else                                                                       \
        for (; n; n--, d += 4) {                                               \
            d[0] = GET; d[1] = 0; d[2] = 0; d[3] = ONE_F;                      \
        }                                                                      \
    return TRUE;
/* Two channels, x and y made from the next word */
#define UNPACK_TWO(NEXT, X, Y)                                                 \
    if (mode & TEXELS_GREY)                                                    \
        for (; n; n--, d += 4) {                                               \
            ULONG x;                                                           \
            NEXT; x = X; d[0] = x; d[1] = x; d[2] = x; d[3] = Y;               \
        }                                                                      \
    else                                                                       \
        for (; n; n--, d += 4) {                                               \
            NEXT; d[0] = X; d[1] = Y; d[2] = 0; d[3] = ONE_F;                  \
        }                                                                      \
    return TRUE;
#define SIGNED(v) ((ULONG)(LONG)(WORD)(v))

BOOL ogles2_texels_unpack(UBYTE hw, int mode, const UBYTE *s, ULONG *d, ULONG n)
{
    const ULONG *w = (const ULONG *)s;
    const UWORD *h = (const UWORD *)s;
    ULONG v, u;
    if (!tables_made)
        make_tables();
    switch (hw) {
    case V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP16:
        for (; n; n--) {
            v = *h++;
            *d++ = swap16(v);
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_DEPTH24X8:
    case V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP32F:
        ogles2_swap_longs(d, w, n);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA32F:
        if (!(mode & TEXELS_ONE)) {
            ogles2_swap_longs(d, w, n * 4);
            return TRUE;
        }
        for (; n; n--, w += 4, d += 4) {
            d[0] = swap32(w[0]);
            d[1] = swap32(w[1]);
            d[2] = swap32(w[2]);
            d[3] = ONE_F;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA32I:
    case V3D_TEXTURE_DATA_FORMAT_RGBA32UI:
        ogles2_swap_longs(d, w, n * 4);
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG32F:
        UNPACK_TWO((v = w[0], u = w[1], w += 2), swap32(v), swap32(u))
    case V3D_TEXTURE_DATA_FORMAT_R32F:
        UNPACK_ONE(swap32(*w++))
    case V3D_TEXTURE_DATA_FORMAT_RGBA16F:
        for (; n; n--, w += 2, d += 4) {
            v = swap_two(w[0]);
            d[0] = half_bits(v >> 16);
            d[1] = half_bits(v & 0xffff);
            v = swap_two(w[1]);
            d[2] = half_bits(v >> 16);
            d[3] = mode & TEXELS_ONE ? ONE_F : half_bits(v & 0xffff);
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG16F:
        UNPACK_TWO((v = *w++, v = swap_two(v)), half_bits(v >> 16), half_bits(v & 0xffff))
    case V3D_TEXTURE_DATA_FORMAT_R16F:
        UNPACK_ONE(half_bits(swap16(*h++)))
    case V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F:
        for (; n; n--, d += 4) {
            v = swap32(*w++);
            d[0] = half_bits((v & 0x7ff) << 4);
            d[1] = half_bits(((v >> 11) & 0x7ff) << 4);
            d[2] = half_bits((v >> 22) << 5);
            d[3] = ONE_F;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGB9E5:
        for (; n; n--, d += 4) {
            rgb9e5(swap32(*w++), d);
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGB10A2:
        for (; n; n--, d += 4) {
            v = swap32(*w++);
            d[0] = unorm10[v & 1023];
            d[1] = unorm10[(v >> 10) & 1023];
            d[2] = unorm10[(v >> 20) & 1023];
            d[3] = unorm2[v >> 30];
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R8_SNORM:
        for (; n; n--, d += 4) {
            d[0] = snorm8[*s++];
            d[1] = d[2] = 0;
            d[3] = ONE_F;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG8_SNORM:
        for (; n; n--, d += 4, s += 2) {
            d[0] = snorm8[s[0]];
            d[1] = snorm8[s[1]];
            d[2] = 0;
            d[3] = ONE_F;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM:
        for (; n; n--, d += 4, s += 4) {
            d[0] = snorm8[s[0]];
            d[1] = snorm8[s[1]];
            d[2] = snorm8[s[2]];
            d[3] = snorm8[s[3]];
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGB10A2UI:
        for (; n; n--, d += 4) {
            v = swap32(*w++);
            d[0] = v & 1023;
            d[1] = (v >> 10) & 1023;
            d[2] = (v >> 20) & 1023;
            d[3] = v >> 30;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R8I:
        return ogles2_texels_int(d, s, 1, GL_BYTE, n);
    case V3D_TEXTURE_DATA_FORMAT_R8UI:
        return ogles2_texels_int(d, s, 1, GL_UNSIGNED_BYTE, n);
    case V3D_TEXTURE_DATA_FORMAT_RG8I:
        return ogles2_texels_int(d, s, 2, GL_BYTE, n);
    case V3D_TEXTURE_DATA_FORMAT_RG8UI:
        return ogles2_texels_int(d, s, 2, GL_UNSIGNED_BYTE, n);
    case V3D_TEXTURE_DATA_FORMAT_RGBA8I:
        return ogles2_texels_int(d, s, 4, GL_BYTE, n);
    case V3D_TEXTURE_DATA_FORMAT_RGBA8UI:
        return ogles2_texels_int(d, s, 4, GL_UNSIGNED_BYTE, n);
    case V3D_TEXTURE_DATA_FORMAT_R16I:
    case V3D_TEXTURE_DATA_FORMAT_R16UI:
        for (; n; n--, d += 4) {
            v = swap16(*h++);
            d[0] = hw == V3D_TEXTURE_DATA_FORMAT_R16I ? SIGNED(v) : v;
            d[1] = d[2] = 0;
            d[3] = 1;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG16I:
    case V3D_TEXTURE_DATA_FORMAT_RG16UI:
        for (; n; n--, d += 4) {
            v = swap_two(*w++);
            u = v >> 16;
            v &= 0xffff;
            d[0] = hw == V3D_TEXTURE_DATA_FORMAT_RG16I ? SIGNED(u) : u;
            d[1] = hw == V3D_TEXTURE_DATA_FORMAT_RG16I ? SIGNED(v) : v;
            d[2] = 0;
            d[3] = 1;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RGBA16I:
    case V3D_TEXTURE_DATA_FORMAT_RGBA16UI:
        for (n *= 2; n; n--, d += 2) {
            v = swap_two(*w++);
            u = v >> 16;
            v &= 0xffff;
            d[0] = hw == V3D_TEXTURE_DATA_FORMAT_RGBA16I ? SIGNED(u) : u;
            d[1] = hw == V3D_TEXTURE_DATA_FORMAT_RGBA16I ? SIGNED(v) : v;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_R32I:
    case V3D_TEXTURE_DATA_FORMAT_R32UI:
        for (; n; n--, d += 4) {
            d[0] = swap32(*w++);
            d[1] = d[2] = 0;
            d[3] = 1;
        }
        return TRUE;
    case V3D_TEXTURE_DATA_FORMAT_RG32I:
    case V3D_TEXTURE_DATA_FORMAT_RG32UI:
        for (; n; n--, d += 4, w += 2) {
            d[0] = swap32(w[0]);
            d[1] = swap32(w[1]);
            d[2] = 0;
            d[3] = 1;
        }
        return TRUE;
    }
    return FALSE;
}

void ogles2_texels_rgba8(UBYTE hw, int mode, const UBYTE *s, ULONG *d, ULONG n)
{
    const UWORD *h = (const UWORD *)s;
    ULONG v;
    if (!tables_made)
        make_tables();
    switch (hw) {
    case V3D_TEXTURE_DATA_FORMAT_RGB565:
        for (; n; n--) {
            v = swap16(*h++);
            *d++ = r5[v >> 11] | g6[(v >> 5) & 63] | b5[v & 31] | 255;
        }
        return;
    case V3D_TEXTURE_DATA_FORMAT_RGBA4:
        for (; n; n--) { /* each digit twice */
            v = swap16(*h++);
            v = (v & 0xf000) << 12 | (v & 0x0f00) << 8 | (v & 0x00f0) << 4 | (v & 0x000f);
            *d++ = v | v << 4;
        }
        return;
    case V3D_TEXTURE_DATA_FORMAT_RGB5A1:
        for (; n; n--) {
            v = swap16(*h++);
            *d++ = r5[v >> 11] | g5[(v >> 6) & 31] | b5[(v >> 1) & 31] | (v & 1 ? 255 : 0);
        }
        return;
    case V3D_TEXTURE_DATA_FORMAT_R8:
        if (mode & TEXELS_ALPHA)
            for (; n; n--)
                *d++ = *s++;
        else if (mode & TEXELS_GREY)
            for (; n; n--) {
                v = *s++;
                v |= v << 8;
                *d++ = v << 16 | (v & 0xff00) | 255;
            }
        else
            for (; n; n--)
                *d++ = (ULONG)*s++ << 24 | 255;
        return;
    case V3D_TEXTURE_DATA_FORMAT_RG8:
        if (mode & TEXELS_GREY)
            for (; n; n--) {
                v = *h++;
                *d++ = (v & 0xff00) << 16 | (v & 0xff00) << 8 | v;
            }
        else
            for (; n; n--)
                *d++ = (ULONG)*h++ << 16 | 255;
        return;
    default:
        if ((const ULONG *)s != d)
            memcpy(d, s, n * 4);
        if (mode & TEXELS_ONE)
            for (; n; n--)
                *d++ |= 255;
        return;
    }
}
