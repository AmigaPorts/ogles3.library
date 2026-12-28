/* texels.c: rows of texels between the application's types, the wide RAM
 * copies (RGBA floats or 32-bit integers, a texel 16 bytes) and the GPU's
 * formats. */
#ifndef OGLES3_TEXELS_H
#define OGLES3_TEXELS_H
#include <exec/types.h>
#include <GLES3/gl3.h>

/* How a format of one or two channels stands for RGBA (its swizzle's) */
#define TEXELS_ALPHA 1 /* the one channel is alpha */
#define TEXELS_GREY  2 /* the first is red, green and blue; a second alpha, not green */
#define TEXELS_ONE   4 /* four channels stored, alpha read as 1 */

/* n texels of (format, type) as given into RGBA floats; into 32-bit
 * integers, `nc` channels given. FALSE: not one of these (nothing done). */
BOOL ogles2_texels_float(ULONG *d, const UBYTE *s, GLenum format, GLenum type, ULONG n);
BOOL ogles2_texels_int(ULONG *d, const UBYTE *s, int nc, GLenum type, ULONG n);
/* n texels of a wide copy, or of depth words (one a texel), into the stored
 * format `hw` and back */
BOOL ogles2_texels_pack(UBYTE hw, int mode, const ULONG *s, UBYTE *d, ULONG n);
BOOL ogles2_texels_unpack(UBYTE hw, int mode, const UBYTE *s, ULONG *d, ULONG n);
/* n texels of an 8-bit or packed 16-bit stored format into RGBA8 */
void ogles2_texels_rgba8(UBYTE hw, int mode, const UBYTE *s, ULONG *d, ULONG n);
#endif
