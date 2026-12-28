/*
 * Vertex array objects (ES 3.0, and OES_vertex_array_object in GLES2
 * contexts; docs/GLES3_PLAN.md §5 item 3): a context's
 * attribute arrays and element buffer binding, by name. Not shared: each
 * context has its own (ES 3.0 appendix D).
 *
 * ctx->array points at the bound object's arrays (object 0's:
 * ctx->array0), so the draw path reads the context whatever is bound. The
 * element binding is buffer.c's while the object is bound: a bind saves it
 * into the object bound until then and loads the new one's.
 */
#include <exec/memory.h>
#include <proto/exec.h>
#include "ogles3_internal.h"

struct OGLES3VertexArray
{
    GLuint name;
    BOOL bound_once;                  /* it exists once bound (glIsVertexArray) */
    struct OGLES3Array array[OGLES3_MAX_VERTEX_ATTRIBS];
    struct OGLES3Buffer *element;
};

struct OGLES3VaoState
{
    struct OGLES3VertexArray **tab;   /* by name (glGenVertexArrays'), slot 0 unused */
    GLuint ntab;
    struct OGLES3Buffer *zero_element; /* object 0's while another is bound (its arrays: ctx->array0) */
    struct OGLES3VertexArray *bound;  /* NULL: object 0 */
};

static struct OGLES3VaoState *vs_get(struct OGLES3Context *ctx)
{
    if (!ctx->vao)
        ctx->vao = AllocVec(sizeof(struct OGLES3VaoState), MEMF_ANY | MEMF_CLEAR);
    return ctx->vao;
}

static struct OGLES3VertexArray *by_name(struct OGLES3VaoState *vs, GLuint name)
{
    return name && name < vs->ntab ? vs->tab[name] : 0;
}

/* The bound object becomes `to` (NULL: object 0). Its arrays are used in
 * place: copying them out and in was 3.7 KB a bind (tests/perf/drawbench,
 * glBindVertexArray). The element binding is the context's while bound. */
static void bind(struct OGLES3Context *ctx, struct OGLES3VaoState *vs, struct OGLES3VertexArray *to)
{
    struct OGLES3VertexArray *from = vs->bound;
    if (to == from)
        return;
    *(from ? &from->element : &vs->zero_element) = ogles2_buffer_element(ctx);
    ogles2_buffer_set_element(ctx, to ? to->element : vs->zero_element);
    ctx->array = to ? to->array : ctx->array0;
    vs->bound = to;
}

static void genvertexarrays(struct OGLES3Context *ctx, GLsizei n, GLuint *arrays)
{
    struct OGLES3VaoState *vs;
    GLsizei k;
    GLuint i = 1, nn, j;
    int a;
    if (n < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(vs = vs_get(ctx))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    for (k = 0; k < n; k++) {
        struct OGLES3VertexArray *o, **tab;
        while (i < vs->ntab && vs->tab[i])
            i++;
        if (i >= vs->ntab) { /* the table grows */
            nn = vs->ntab ? vs->ntab * 2 : 32;
            if (i >= OGLES3_NEAR_NAMES || !(tab = AllocVec(nn * sizeof(*tab), MEMF_ANY | MEMF_CLEAR))) {
                ogles2_error(ctx, GL_OUT_OF_MEMORY);
                return;
            }
            for (j = 0; j < vs->ntab; j++)
                tab[j] = vs->tab[j];
            if (vs->tab)
                FreeVec(vs->tab);
            vs->tab = tab;
            vs->ntab = nn;
        }
        if (!(o = AllocVec(sizeof(*o), MEMF_ANY | MEMF_CLEAR))) {
            ogles2_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
        o->name = i;
        for (a = 0; a < OGLES3_MAX_VERTEX_ATTRIBS; a++) { /* as a context's (state.c) */
            o->array[a].size = 4;
            o->array[a].type = GL_FLOAT;
            o->array[a].binding = (UBYTE)a; /* ES 3.1: its own binding, of stride 16 */
            o->array[a].bstride = 16;
        }
        vs->tab[i] = o;
        if (arrays)
            arrays[k] = i;
    }
}

/* An object going away (out of the table already): its buffers' references
 * (arr's and *element) dropped, each buffer once, so a deleted one nothing
 * else uses is freed. */
static void drop_buffers(struct OGLES3Context *ctx, struct OGLES3Array *arr, struct OGLES3Buffer **element)
{
    struct OGLES3Buffer *b;
    int a, j;
    for (a = 0; a <= 2 * OGLES3_MAX_VERTEX_ATTRIBS; a++) {
        b = a < OGLES3_MAX_VERTEX_ATTRIBS ? arr[a].buffer
          : a < 2 * OGLES3_MAX_VERTEX_ATTRIBS ? arr[a - OGLES3_MAX_VERTEX_ATTRIBS].bbuffer /* ES 3.1's bindings */
                                              : *element;
        if (!b)
            continue;
        for (j = 0; j < OGLES3_MAX_VERTEX_ATTRIBS; j++) {
            if (arr[j].buffer == b)
                arr[j].buffer = 0;
            if (arr[j].bbuffer == b)
                arr[j].bbuffer = 0;
        }
        if (*element == b)
            *element = 0;
        ogles2_buffer_release(ctx, b);
    }
}

/* ES 3.0 2.10: deleting the bound object binds object 0. */
static void deletevertexarrays(struct OGLES3Context *ctx, GLsizei n, const GLuint *arrays)
{
    struct OGLES3VaoState *vs;
    GLsizei k;
    if (n < 0) {
        ogles2_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!(vs = ctx->vao) || !arrays)
        return;
    for (k = 0; k < n; k++) {
        struct OGLES3VertexArray *o = by_name(vs, arrays[k]);
        if (!o)
            continue;
        if (vs->bound == o)
            bind(ctx, vs, 0);
        vs->tab[o->name] = 0;
        drop_buffers(ctx, o->array, &o->element);
        FreeVec(o);
    }
}

static GLboolean isvertexarray(struct OGLES3Context *ctx, GLuint array)
{
    struct OGLES3VertexArray *o;
    if (!ctx->vao)
        return GL_FALSE;
    o = by_name(ctx->vao, array);
    return o && o->bound_once ? GL_TRUE : GL_FALSE;
}

static void bindvertexarray(struct OGLES3Context *ctx, GLuint array)
{
    struct OGLES3VaoState *vs;
    struct OGLES3VertexArray *o = 0;
    if (!(vs = vs_get(ctx))) {
        ogles2_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    /* a name glGenVertexArrays gave and not deleted since */
    if (array && !(o = by_name(vs, array))) {
        ogles2_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (o)
        o->bound_once = TRUE;
    bind(ctx, vs, o);
}

/* ES 3.0's entries, and OES_vertex_array_object's in GLES2 contexts (the
 * same objects; ES3 contexts have both too). */
void ogles2_glGenVertexArrays(struct OGLES3Context *ctx, GLsizei n, GLuint *arrays)
{
    if (ogles2_es3_entry(ctx))
        genvertexarrays(ctx, n, arrays);
}

void ogles2_glDeleteVertexArrays(struct OGLES3Context *ctx, GLsizei n, const GLuint *arrays)
{
    ogles2_labels_forget(ctx, GL_VERTEX_ARRAY_KHR, n, arrays); /* KHR_debug's labels of the names */
    if (ogles2_es3_entry(ctx))
        deletevertexarrays(ctx, n, arrays);
}

GLboolean ogles2_glIsVertexArray(struct OGLES3Context *ctx, GLuint array)
{
    return ogles2_es3_entry(ctx) ? isvertexarray(ctx, array) : GL_FALSE;
}

void ogles2_glBindVertexArray(struct OGLES3Context *ctx, GLuint array)
{
    if (ogles2_es3_entry(ctx))
        bindvertexarray(ctx, array);
}

void ogles2_glGenVertexArraysOES(struct OGLES3Context *ctx, GLsizei n, GLuint *arrays)
{
    if (ogles2_context_valid(ctx))
        genvertexarrays(ctx, n, arrays);
}

void ogles2_glDeleteVertexArraysOES(struct OGLES3Context *ctx, GLsizei n, const GLuint *arrays)
{
    ogles2_labels_forget(ctx, GL_VERTEX_ARRAY_KHR, n, arrays); /* KHR_debug's labels of the names */
    if (ogles2_context_valid(ctx))
        deletevertexarrays(ctx, n, arrays);
}

GLboolean ogles2_glIsVertexArrayOES(struct OGLES3Context *ctx, GLuint array)
{
    return ogles2_context_valid(ctx) ? isvertexarray(ctx, array) : GL_FALSE;
}

void ogles2_glBindVertexArrayOES(struct OGLES3Context *ctx, GLuint array)
{
    if (ogles2_context_valid(ctx))
        bindvertexarray(ctx, array);
}

/* The bound object's name (GL_VERTEX_ARRAY_BINDING); 0: object 0. */
GLuint ogles2_vao_bound(const struct OGLES3Context *ctx)
{
    return ctx->vao && ctx->vao->bound ? ctx->vao->bound->name : 0;
}

/* Whether one of the context's objects not bound now uses b (the bound
 * one's state is the context's): glDeleteBuffers keeps such a buffer
 * (ES 3.0 appendix D.1.2), and buffer.c frees it when none does. */
BOOL ogles2_vao_uses_buffer(struct OGLES3Context *ctx, const struct OGLES3Buffer *b)
{
    struct OGLES3VaoState *vs = ctx->vao;
    GLuint i;
    int a;
    if (!vs)
        return FALSE;
    if (vs->bound) { /* object 0 is not */
        if (vs->zero_element == b)
            return TRUE;
        for (a = 0; a < OGLES3_MAX_VERTEX_ATTRIBS; a++)
            if (ctx->array0[a].buffer == b || ctx->array0[a].bbuffer == b)
                return TRUE;
    }
    for (i = 0; i < vs->ntab; i++) {
        struct OGLES3VertexArray *o = vs->tab[i];
        if (!o || o == vs->bound)
            continue;
        if (o->element == b)
            return TRUE;
        for (a = 0; a < OGLES3_MAX_VERTEX_ATTRIBS; a++)
            if (o->array[a].buffer == b || o->array[a].bbuffer == b)
                return TRUE;
    }
    return FALSE;
}

/* aglDestroyContext: the objects, and the references they and the
 * context's own arrays hold (a deleted buffer only they used is freed). */
void ogles2_vaos_free(struct OGLES3Context *ctx)
{
    struct OGLES3VaoState *vs = ctx->vao;
    struct OGLES3VertexArray *o;
    GLuint i;
    if (!vs)
        return;
    bind(ctx, vs, 0);
    vs->zero_element = ogles2_buffer_element(ctx);
    ogles2_buffer_set_element(ctx, 0);
    drop_buffers(ctx, ctx->array0, &vs->zero_element);
    for (i = 1; i < vs->ntab; i++)
        if ((o = vs->tab[i])) {
            vs->tab[i] = 0;
            drop_buffers(ctx, o->array, &o->element);
            FreeVec(o);
        }
    if (vs->tab)
        FreeVec(vs->tab);
    FreeVec(vs);
    ctx->vao = 0;
}
