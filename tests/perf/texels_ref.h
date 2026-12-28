/* The per-texel conversions texture.c had before ogles3/texels.c (2026-12-23),
 * what texelcheck.c compares with. */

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

static GLfloat pow2f(int e)
{
    union { ULONG u; GLfloat f; } v;
    if (e < -126)
        return 0.0f;
    v.u = (ULONG)(e + 127) << 23;
    return v.f;
}

static GLfloat half_to_float(UWORD h)
{
    ULONG s = (ULONG)(h & 0x8000) << 16, e = (h >> 10) & 31, m = h & 1023;
    if (e == 31)
        return u2f(s | 0x7f800000UL | (m << 13)); /* infinity, NaN */
    if (!e) { /* zero, or a subnormal: m * 2^-24 */
        GLfloat v = (GLfloat)m * (1.0f / 16777216.0f);
        return s ? -v : v;
    }
    return u2f(s | ((e + 112) << 23) | (m << 13));
}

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

static void unpack_word(GLenum type, ULONG w, GLfloat *v)
{
    if (type == GL_UNSIGNED_INT_2_10_10_10_REV) {
        v[0] = (GLfloat)(w & 1023) / 1023.0f;
        v[1] = (GLfloat)((w >> 10) & 1023) / 1023.0f;
        v[2] = (GLfloat)((w >> 20) & 1023) / 1023.0f;
        v[3] = (GLfloat)(w >> 30) / 3.0f;
    } else if (type == GL_UNSIGNED_INT_10F_11F_11F_REV) {
        /* 11- and 10-bit unsigned floats are a half float's top bits */
        v[0] = half_to_float((UWORD)((w & 0x7ff) << 4));
        v[1] = half_to_float((UWORD)(((w >> 11) & 0x7ff) << 4));
        v[2] = half_to_float((UWORD)(((w >> 22) & 0x3ff) << 5));
        v[3] = 1.0f;
    } else { /* 5_9_9_9_REV: three 9-bit mantissas and a shared exponent (ES 3.0 3.7.3) */
        GLfloat scale = pow2f((int)(w >> 27) - 15 - 9);
        v[0] = (GLfloat)(w & 511) * scale;
        v[1] = (GLfloat)((w >> 9) & 511) * scale;
        v[2] = (GLfloat)((w >> 18) & 511) * scale;
        v[3] = 1.0f;
    }
}

static void convert_float(UBYTE *dst, ULONG dst_stride, const UBYTE *src, GLenum format, GLenum type,
                          int w, int h, ULONG src_stride)
{
    int n = components(format), bpc = type == GL_FLOAT ? 4 : type == GL_BYTE ? 1 : 2, x, y, c;
    BOOL packed = type == GL_UNSIGNED_INT_2_10_10_10_REV || type == GL_UNSIGNED_INT_10F_11F_11F_REV ||
                  type == GL_UNSIGNED_INT_5_9_9_9_REV;
    for (y = 0; y < h; y++, src += src_stride, dst += dst_stride) {
        const UBYTE *s = src;
        GLfloat *d = (GLfloat *)dst;
        for (x = 0; x < w; x++, d += 4) {
            GLfloat v[4];
            if (packed) {
                ULONG wd;
                memcpy(&wd, s, 4);
                s += 4;
                unpack_word(type, wd, v);
                d[0] = v[0]; d[1] = v[1]; d[2] = v[2]; d[3] = format == GL_RGB ? 1.0f : v[3];
                continue;
            }
            for (c = 0; c < n; c++, s += bpc) {
                if (bpc == 1) { /* signed normalized (ES 3.0 2.1.6) */
                    GLfloat f = (GLfloat)(BYTE)s[0] / 127.0f;
                    v[c] = f < -1.0f ? -1.0f : f;
                } else if (bpc == 4) {
                    memcpy(&v[c], s, 4); /* the 68k's own byte order, as GL's types are */
                } else {
                    UWORD hv;
                    memcpy(&hv, s, 2);
                    v[c] = half_to_float(hv);
                }
            }
            switch (format) {
            case GL_RGBA:            d[0] = v[0]; d[1] = v[1]; d[2] = v[2]; d[3] = v[3]; break;
            case GL_RGB:             d[0] = v[0]; d[1] = v[1]; d[2] = v[2]; d[3] = 1.0f; break;
            case GL_LUMINANCE_ALPHA: d[0] = d[1] = d[2] = v[0]; d[3] = v[1]; break;
            case GL_LUMINANCE:       d[0] = d[1] = d[2] = v[0]; d[3] = 1.0f; break;
            case GL_RED:             d[0] = v[0]; d[1] = d[2] = 0.0f; d[3] = 1.0f; break;
            case GL_RG:              d[0] = v[0]; d[1] = v[1]; d[2] = 0.0f; d[3] = 1.0f; break;
            default: /* GL_ALPHA */  d[0] = d[1] = d[2] = 0.0f; d[3] = v[0]; break;
            }
        }
    }
}

static void convert_int(UBYTE *dst, ULONG dst_stride, const UBYTE *src, GLenum format, GLenum type, int w, int h,
                        ULONG src_stride)
{
    int n = int_components(format), x, y, c;
    for (y = 0; y < h; y++, src += src_stride, dst += dst_stride) {
        const UBYTE *s = src;
        ULONG *d = (ULONG *)dst;
        for (x = 0; x < w; x++, d += 4) {
            ULONG v[4];
            v[0] = v[1] = v[2] = 0;
            v[3] = 1;
            if (type == GL_UNSIGNED_INT_2_10_10_10_REV) {
                ULONG wd;
                memcpy(&wd, s, 4);
                s += 4;
                v[0] = wd & 1023; v[1] = (wd >> 10) & 1023; v[2] = (wd >> 20) & 1023; v[3] = wd >> 30;
            } else
                for (c = 0; c < n; c++)
                    switch (type) {
                    case GL_BYTE:           v[c] = (ULONG)(LONG)(BYTE)*s; s += 1; break;
                    case GL_UNSIGNED_BYTE:  v[c] = *s; s += 1; break;
                    case GL_SHORT:          { WORD w16; memcpy(&w16, s, 2); v[c] = (ULONG)(LONG)w16; s += 2; break; }
                    case GL_UNSIGNED_SHORT: { UWORD u16; memcpy(&u16, s, 2); v[c] = u16; s += 2; break; }
                    default:                memcpy(&v[c], s, 4); s += 4; break;
                    }
            d[0] = v[0]; d[1] = v[1]; d[2] = v[2]; d[3] = v[3];
        }
    }
}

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

static ULONG small_float(GLfloat f, int bits)
{
    ULONG h;
    if (!(f > 0.0f))
        return 0;
    h = ogles2_float_to_half(f) & 0x7fff;
    if (h >= 0x7c00)
        return bits == 11 ? 0x7c0 : 0x3e0; /* infinity */
    h = (h + (bits == 11 ? 8 : 16)) >> (bits == 11 ? 4 : 5);
    return h;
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

static BOOL int_type(UBYTE hw)
{
    return (hw >= V3D_TEXTURE_DATA_FORMAT_R8I && hw <= V3D_TEXTURE_DATA_FORMAT_RGB10A2UI);
}

static BOOL encoded_type(UBYTE hw)
{
    return hw == V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F || hw == V3D_TEXTURE_DATA_FORMAT_RGB9E5 ||
           hw == V3D_TEXTURE_DATA_FORMAT_RGB10A2 || hw == V3D_TEXTURE_DATA_FORMAT_R8_SNORM ||
           hw == V3D_TEXTURE_DATA_FORMAT_RG8_SNORM || hw == V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM;
}

static void put_le32(UBYTE *d, ULONG v)
{
    d[0] = (UBYTE)v; d[1] = (UBYTE)(v >> 8); d[2] = (UBYTE)(v >> 16); d[3] = (UBYTE)(v >> 24);
}

static void pack_wide(const struct OGLES3Texture *t, const UBYTE *src, UBYTE *d, ULONG n)
{
    ULONG i;
    BOOL alpha = t->swizzle[3] == v3d_SWIZZLE_RED; /* an ALPHA format: its one channel is alpha */
    if (depth_type(t->hw_type)) {
        const ULONG *s = (const ULONG *)src;
        for (i = 0; i < n; i++)
            if (t->hw_type == V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP16) {
                *d++ = (UBYTE)s[i];
                *d++ = (UBYTE)(s[i] >> 8);
            } else {
                put_le32(d, s[i]);
                d += 4;
            }
        return;
    }
    for (i = 0; i < n; i++, src += 16) {
        const GLfloat *s = (const GLfloat *)src;
        GLfloat v[4];
        int c, nc;
        if (int_type(t->hw_type)) { /* ES 3.0's integers: the words narrowed */
            const ULONG *w4 = (const ULONG *)src;
            if (t->hw_type == V3D_TEXTURE_DATA_FORMAT_RGB10A2UI) {
                put_le32(d, (w4[0] & 1023) | ((w4[1] & 1023) << 10) | ((w4[2] & 1023) << 20) | (w4[3] << 30));
                d += 4;
                continue;
            }
            {
                int ncomp = t->hw_type <= V3D_TEXTURE_DATA_FORMAT_R8UI || t->hw_type == V3D_TEXTURE_DATA_FORMAT_R16I ||
                                    t->hw_type == V3D_TEXTURE_DATA_FORMAT_R16UI || t->hw_type == V3D_TEXTURE_DATA_FORMAT_R32I ||
                                    t->hw_type == V3D_TEXTURE_DATA_FORMAT_R32UI ? 1
                          : t->hw_type <= V3D_TEXTURE_DATA_FORMAT_RG8UI || t->hw_type == V3D_TEXTURE_DATA_FORMAT_RG16I ||
                                    t->hw_type == V3D_TEXTURE_DATA_FORMAT_RG16UI || t->hw_type == V3D_TEXTURE_DATA_FORMAT_RG32I ||
                                    t->hw_type == V3D_TEXTURE_DATA_FORMAT_RG32UI ? 2 : 4;
                int bytes = t->cpp / ncomp;
                for (c = 0; c < ncomp; c++) {
                    if (bytes == 1)
                        *d++ = (UBYTE)w4[c];
                    else if (bytes == 2) {
                        *d++ = (UBYTE)w4[c];
                        *d++ = (UBYTE)(w4[c] >> 8);
                    } else {
                        put_le32(d, w4[c]);
                        d += 4;
                    }
                }
            }
            continue;
        }
        if (encoded_type(t->hw_type)) { /* ES 3.0's: one word or 1 to 4 signed bytes */
            ULONG wd = 0;
            switch (t->hw_type) {
            case V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F:
                wd = small_float(s[0], 11) | (small_float(s[1], 11) << 11) | (small_float(s[2], 10) << 22);
                break;
            case V3D_TEXTURE_DATA_FORMAT_RGB9E5:
                wd = rgb9e5(s);
                break;
            case V3D_TEXTURE_DATA_FORMAT_RGB10A2:
                for (c = 0; c < 4; c++) {
                    GLfloat f = s[c] < 0.0f ? 0.0f : s[c] > 1.0f ? 1.0f : s[c];
                    wd |= (ULONG)(f * (c == 3 ? 3.0f : 1023.0f) + 0.5f) << (10 * c);
                }
                break;
            default: /* signed normalized bytes */
                nc = t->cpp;
                for (c = 0; c < nc; c++) {
                    GLfloat f = s[c] < -1.0f ? -1.0f : s[c] > 1.0f ? 1.0f : s[c];
                    *d++ = (UBYTE)(BYTE)(f < 0.0f ? (int)(f * 127.0f - 0.5f) : (int)(f * 127.0f + 0.5f));
                }
                continue;
            }
            put_le32(d, wd);
            d += 4;
            continue;
        }
        switch (t->hw_type) {
        case V3D_TEXTURE_DATA_FORMAT_R32F:
        case V3D_TEXTURE_DATA_FORMAT_R16F:
            v[0] = alpha ? s[3] : s[0];
            nc = 1;
            break;
        case V3D_TEXTURE_DATA_FORMAT_RG32F:
        case V3D_TEXTURE_DATA_FORMAT_RG16F:
            v[0] = s[0];
            v[1] = t->swizzle[1] == v3d_SWIZZLE_GREEN ? s[1] : s[3]; /* GL_RG's green, else alpha */
            nc = 2;
            break;
        default:
            v[0] = s[0]; v[1] = s[1]; v[2] = s[2]; v[3] = s[3];
            nc = 4;
            break;
        }
        for (c = 0; c < nc; c++) {
            if (t->hw_type == V3D_TEXTURE_DATA_FORMAT_R16F || t->hw_type == V3D_TEXTURE_DATA_FORMAT_RG16F ||
                t->hw_type == V3D_TEXTURE_DATA_FORMAT_RGBA16F) {
                UWORD hv = ogles2_float_to_half(v[c]);
                *d++ = (UBYTE)hv;
                *d++ = (UBYTE)(hv >> 8);
            } else {
                put_le32(d, f2u(v[c]));
                d += 4;
            }
        }
    }
}

static void unpack_depth(const struct OGLES3Texture *t, const UBYTE *s, ULONG *d, ULONG n)
{
    ULONG i;
    for (i = 0; i < n; i++)
        if (t->hw_type == V3D_TEXTURE_DATA_FORMAT_DEPTH_COMP16) {
            d[i] = (ULONG)s[0] | ((ULONG)s[1] << 8);
            s += 2;
        } else {
            d[i] = (ULONG)s[0] | ((ULONG)s[1] << 8) | ((ULONG)s[2] << 16) | ((ULONG)s[3] << 24);
            s += 4;
        }
}

static void unpack(const struct OGLES3Texture *t, const UBYTE *s, UBYTE *d, ULONG n)
{
    ULONG i;
    UWORD v;
    for (i = 0; i < n; i++, d += 4) {
        switch (t->hw_type) {
        case V3D_TEXTURE_DATA_FORMAT_RGB565:
            v = (UWORD)(s[0] | (s[1] << 8)); s += 2;
            d[0] = (UBYTE)(((v >> 11) & 31) * 255 / 31);
            d[1] = (UBYTE)(((v >> 5) & 63) * 255 / 63);
            d[2] = (UBYTE)((v & 31) * 255 / 31);
            d[3] = 255;
            break;
        case V3D_TEXTURE_DATA_FORMAT_RGBA4:
            v = (UWORD)(s[0] | (s[1] << 8)); s += 2;
            d[0] = (UBYTE)(((v >> 12) & 15) * 17);
            d[1] = (UBYTE)(((v >> 8) & 15) * 17);
            d[2] = (UBYTE)(((v >> 4) & 15) * 17);
            d[3] = (UBYTE)((v & 15) * 17);
            break;
        case V3D_TEXTURE_DATA_FORMAT_RGB5A1:
            v = (UWORD)(s[0] | (s[1] << 8)); s += 2;
            d[0] = (UBYTE)(((v >> 11) & 31) * 255 / 31);
            d[1] = (UBYTE)(((v >> 6) & 31) * 255 / 31);
            d[2] = (UBYTE)(((v >> 1) & 31) * 255 / 31);
            d[3] = (v & 1) ? 255 : 0;
            break;
        case V3D_TEXTURE_DATA_FORMAT_R8:
            d[0] = d[1] = d[2] = t->swizzle[3] == v3d_SWIZZLE_RED ? 0 : s[0];
            d[3] = t->swizzle[3] == v3d_SWIZZLE_RED ? s[0] : 255;
            if (t->swizzle[1] == v3d_SWIZZLE_ZERO && t->swizzle[3] == v3d_SWIZZLE_ONE)
                d[1] = d[2] = 0; /* GL_RED */
            s++;
            break;
        case V3D_TEXTURE_DATA_FORMAT_RG8:
            if (t->swizzle[1] == v3d_SWIZZLE_GREEN) { /* GL_RG */
                d[0] = s[0]; d[1] = s[1]; d[2] = 0; d[3] = 255;
            } else {
                d[0] = d[1] = d[2] = s[0]; d[3] = s[1];
            }
            s += 2;
            break;
        default:
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            d[3] = t->swizzle[3] == v3d_SWIZZLE_ONE ? 255 : s[3];
            s += 4;
            break;
        }
    }
}

static ULONG get_le32(const UBYTE *s)
{
    return (ULONG)s[0] | ((ULONG)s[1] << 8) | ((ULONG)s[2] << 16) | ((ULONG)s[3] << 24);
}

static GLfloat small_to_float(ULONG v, int bits)
{
    return half_to_float((UWORD)((v & ((1UL << bits) - 1)) << (15 - bits)));
}

static void unpack_wide(const struct OGLES3Texture *t, const UBYTE *s, UBYTE *dst, ULONG n)
{
    ULONG i;
    int c;
    for (i = 0; i < n; i++, dst += 16) {
        GLfloat *d = (GLfloat *)dst;
        ULONG *w4 = (ULONG *)dst;
        int nc = 4;
        if (int_type(t->hw_type)) {
            UBYTE hw = t->hw_type;
            BOOL sgn = ((hw - V3D_TEXTURE_DATA_FORMAT_R8I) & 1) == 0 && hw != V3D_TEXTURE_DATA_FORMAT_RGB10A2UI;
            int bytes;
            if (hw == V3D_TEXTURE_DATA_FORMAT_RGB10A2UI) {
                ULONG v = get_le32(s);
                w4[0] = v & 1023; w4[1] = (v >> 10) & 1023; w4[2] = (v >> 20) & 1023; w4[3] = v >> 30;
                s += 4;
                continue;
            }
            nc = hw <= V3D_TEXTURE_DATA_FORMAT_R8UI || hw == V3D_TEXTURE_DATA_FORMAT_R16I ||
                         hw == V3D_TEXTURE_DATA_FORMAT_R16UI || hw == V3D_TEXTURE_DATA_FORMAT_R32I ||
                         hw == V3D_TEXTURE_DATA_FORMAT_R32UI ? 1
               : hw <= V3D_TEXTURE_DATA_FORMAT_RG8UI || hw == V3D_TEXTURE_DATA_FORMAT_RG16I ||
                         hw == V3D_TEXTURE_DATA_FORMAT_RG16UI || hw == V3D_TEXTURE_DATA_FORMAT_RG32I ||
                         hw == V3D_TEXTURE_DATA_FORMAT_RG32UI ? 2 : 4;
            bytes = t->cpp / nc;
            w4[1] = w4[2] = 0;
            w4[3] = 1;
            for (c = 0; c < nc; c++) {
                if (bytes == 1)
                    w4[c] = sgn ? (ULONG)(LONG)(BYTE)s[0] : s[0];
                else if (bytes == 2)
                    w4[c] = sgn ? (ULONG)(LONG)(WORD)(s[0] | (s[1] << 8)) : (ULONG)(s[0] | (s[1] << 8));
                else
                    w4[c] = get_le32(s);
                s += bytes;
            }
            continue;
        }
        switch (t->hw_type) {
        case V3D_TEXTURE_DATA_FORMAT_R11FG11FB10F: {
            ULONG v = get_le32(s);
            d[0] = small_to_float(v, 11);
            d[1] = small_to_float(v >> 11, 11);
            d[2] = small_to_float(v >> 22, 10);
            d[3] = 1.0f;
            s += 4;
            continue;
        }
        case V3D_TEXTURE_DATA_FORMAT_RGB10A2: {
            ULONG v = get_le32(s);
            for (c = 0; c < 3; c++)
                d[c] = (GLfloat)((v >> (10 * c)) & 1023) / 1023.0f;
            d[3] = (GLfloat)(v >> 30) / 3.0f;
            s += 4;
            continue;
        }
        case V3D_TEXTURE_DATA_FORMAT_R8_SNORM:
        case V3D_TEXTURE_DATA_FORMAT_RG8_SNORM:
        case V3D_TEXTURE_DATA_FORMAT_RGBA8_SNORM:
            d[1] = d[2] = 0.0f;
            d[3] = 1.0f;
            for (c = 0; c < t->cpp; c++) {
                GLfloat f = (GLfloat)(BYTE)s[c] / 127.0f;
                d[c] = f < -1.0f ? -1.0f : f;
            }
            s += t->cpp;
            continue;
        case V3D_TEXTURE_DATA_FORMAT_R32F:
        case V3D_TEXTURE_DATA_FORMAT_R16F:
            nc = 1;
            break;
        case V3D_TEXTURE_DATA_FORMAT_RG32F:
        case V3D_TEXTURE_DATA_FORMAT_RG16F:
            nc = 2;
            break;
        default:
            break;
        }
        for (c = 0; c < nc; c++) {
            if (t->hw_type == V3D_TEXTURE_DATA_FORMAT_R16F || t->hw_type == V3D_TEXTURE_DATA_FORMAT_RG16F ||
                t->hw_type == V3D_TEXTURE_DATA_FORMAT_RGBA16F) {
                d[c] = half_to_float((UWORD)(s[0] | (s[1] << 8)));
                s += 2;
            } else {
                d[c] = u2f(get_le32(s));
                s += 4;
            }
        }
        /* pack_wide's choices backwards: alpha, luminance, red */
        if (nc == 1) {
            GLfloat v = d[0];
            BOOL alpha = t->swizzle[3] == v3d_SWIZZLE_RED, lum = t->swizzle[1] == v3d_SWIZZLE_RED;
            d[0] = alpha ? 0.0f : v;
            d[1] = d[2] = lum ? v : 0.0f;
            d[3] = alpha ? v : 1.0f;
        } else if (nc == 2) {
            if (t->swizzle[1] == v3d_SWIZZLE_GREEN) {
                d[2] = 0.0f;
                d[3] = 1.0f;
            } else { /* luminance and alpha */
                d[3] = d[1];
                d[1] = d[2] = d[0];
            }
        } else if (t->swizzle[3] == v3d_SWIZZLE_ONE) {
            d[3] = 1.0f;
        }
    }
}
