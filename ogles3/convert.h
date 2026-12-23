/* convert.c: vertices and indices into the GPU's byte order. */
#ifndef OGLES3_CONVERT_H
#define OGLES3_CONVERT_H
#include <exec/types.h>
#include <GLES3/gl3.h>

/* The types the CPU turns into 32-bit floats first (the hardware reads no
 * 32-bit integer as a float, and Mesa never gives it three half floats:
 * u_vbuf converts them), as ogles2_convert_elems' `type`. */
#define CONV_INT_FLOAT   0x10000UL /* GL_INT, + 1: normalized; + 2, + 3: GL_UNSIGNED_INT */
#define CONV_HALF3_FLOAT 0x10004UL

/* Register r's four bytes in the other order; each of its halves' two */
#define SWAP_LONG(r)   "ror.w #8,%%" r "\n\tswap %%" r "\n\tror.w #8,%%" r "\n\t"
#define SWAP_HALVES(r) "ror.w #8,%%" r "\n\tswap %%" r "\n\tror.w #8,%%" r "\n\tswap %%" r "\n\t"
#define SWAP4 SWAP_LONG("d0") SWAP_LONG("d1") SWAP_LONG("d2") SWAP_LONG("d3")

/* `count` elements of `n` components of `type` into the GPU's byte order */
void ogles2_convert_elems(UBYTE *dst, ULONG dst_stride, const UBYTE *src, ULONG src_stride, ULONG count, GLint n,
                          GLenum type);
/* n long words of two 16-bit values each */
void ogles2_swap_halves(ULONG *d, const ULONG *s, ULONG n);
/* n long words in the other byte order */
void ogles2_swap_longs(ULONG *d, const ULONG *s, ULONG n);
#endif
