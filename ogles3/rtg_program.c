/* SPDX-License-Identifier: MIT */
#include "ogles3_internal.h"
#include "native_program.h"
#include "rtg_draw.h"
#include <exec/memory.h>
#include <proto/exec.h>
#include <string.h>

void ogles3_release_rtg_program(struct OGLES3NativeImage *image)
{
    struct OGLES3RTGDraw *owner = image->rtg_owner;
    ogles2_rtg_flush_program(owner, image->rtg_handle);
    owner->binding.operations->destroyProgram(owner->binding.context, image->rtg_handle);
    FreeVec(image);
}

RTG3DHandle ogles2_rtg_program(APTR context, const struct OGLES3Program *program)
{
    const struct OGLES3NativeImage *image = program ? (const void *)program->image : NULL;
    return image && image->image.rtg_program && image->rtg_owner && image->rtg_owner->binding.context == context ? image->rtg_handle : 0;
}

static BOOL getSymbol(const void *symbols, ULONG i, struct OGLES3NativeSymbol *symbol)
{
    *symbol = ((const struct OGLES3NativeSymbol *)symbols)[i];
    return TRUE;
}

static struct OGLES3NativeImage *reflectProgram(struct OGLES3RTGDraw *owner, RTG3DHandle handle)
{
    struct OGLES3NativeSymbol *symbols = NULL;
    ULONG count = 0, capacity = 0, words = 0, samplers = 0;
    struct OGLES3NativeImage *image = NULL;
    for (unsigned k = 0; k < 2; ++k) {
        ULONG interface = k ? RTG3D_UNIFORM : RTG3D_ATTRIB;
        for (ULONG i = 0; ; ++i) {
            struct RTG3DReflection entry = {.size = sizeof(entry)};
            char *name = NULL;
            LONG rc = RTG3D_NO_MEMORY;
            for (ULONG size = 64; rc == RTG3D_NO_MEMORY && size <= 0x40000000UL; size *= 2) {
                name = AllocVec(size, MEMF_ANY);
                if (!name) goto done;
                rc = owner->binding.operations->reflect(owner->binding.context, handle, interface, i, name, size, &entry);
                if (rc != RTG3D_OK) { FreeVec(name); name = NULL; }
            }
            if (rc == RTG3D_INVALID) break;
            if (rc != RTG3D_OK) goto done;

            if (capacity == count) {
                ULONG cap = capacity ? 2 * capacity : 16;
                if (cap > INT32_MAX / sizeof(*symbols)) { FreeVec(name); goto done; }
                struct OGLES3NativeSymbol *next = AllocVec(cap * sizeof(*symbols), MEMF_ANY);
                if (!next) { FreeVec(name); goto done; }
                if (count) CopyMem(symbols, next, count * sizeof(*symbols));
                FreeVec(symbols);
                symbols = next;
                capacity = cap;
            }

            struct OGLES3NativeSymbol *s = &symbols[count++];
            *s = (struct OGLES3NativeSymbol){name, OGLES3_NATIVE_ATTRIBUTE, entry.type,
                entry.elements, entry.location, {entry.location, UINT32_MAX}};
            if (entry.location < 0 || !entry.elements) goto done;
            if (k) {
                /* These offsets describe only the frontend's glUniform storage.
                 * The card places values into the stages when queuing a draw. */
                if (entry.type == GL_SAMPLER_2D || entry.type == GL_SAMPLER_CUBE) {
                    if (entry.elements > OGLES3_MAX_STAGE_SAMPLERS - samplers) goto done;
                    s->kind = OGLES3_NATIVE_SAMPLER;
                    s->placement[0] = UINT32_MAX;
                    s->placement[1] = samplers;
                    samplers += entry.elements;
                } else {
                    ULONG cols = 1;
                    switch (entry.type) {
                    case GL_FLOAT_MAT2:
                    case GL_FLOAT_MAT2x3:
                    case GL_FLOAT_MAT2x4:
                        cols = 2;
                        break;
                    case GL_FLOAT_MAT3:
                    case GL_FLOAT_MAT3x2:
                    case GL_FLOAT_MAT3x4:
                        cols = 3;
                        break;
                    case GL_FLOAT_MAT4:
                    case GL_FLOAT_MAT4x2:
                    case GL_FLOAT_MAT4x3:
                        cols = 4;
                        break;
                    }
                    if (entry.elements > (UINT16_MAX - words) / (4 * cols)) goto done;
                    s->kind = OGLES3_NATIVE_UNIFORM;
                    s->placement[0] = 4 * words;
                    words += entry.elements * 4 * cols;
                }
            }
        }
    }

    struct OGLES3NativeReflection reflection = {.name = "RTG3D", .symbols = symbols, .get_symbol = getSymbol,
        .count = count, .uniform_words = {words, 0}};
    image = ogles3_reflect_native(&reflection);
done:
    for (ULONG i = 0; i < count; ++i) FreeVec((APTR)symbols[i].name);
    FreeVec(symbols);
    return image;
}

BOOL ogles3_link_rtg_program(struct OGLES3Context *ctx, struct OGLES3Program *program, ULONG version)
{
    struct OGLES3RTGDraw *owner = ctx->rtg_draw;
    const struct RTG3DShaderSource stages[] = {
        {RTG3D_VERTEX_SHADER, strlen(program->vs->source), program->vs->source},
        {RTG3D_FRAGMENT_SHADER, strlen(program->fs->source), program->fs->source}
    };
    struct RTG3DAttribBinding bindings[OGLES3_MAX_BINDINGS];
    for (unsigned i = 0; i < program->nbindings; ++i)
        bindings[i] = (struct RTG3DAttribBinding){program->bind_name[i], program->bind_index[i]};
    const struct RTG3DProgramInfo info = {sizeof(info), 2, stages, version, program->nbindings, bindings};
    RTG3DHandle handle = 0;
    if (owner->binding.operations->createProgram(owner->binding.context, &info, &handle) != RTG3D_OK || !handle)
        return FALSE;

    struct OGLES3NativeImage *image = reflectProgram(owner, handle);
    if (!image) {
        owner->binding.operations->destroyProgram(owner->binding.context, handle);
        return FALSE;
    }

    image->rtg_owner = owner;
    image->rtg_handle = handle;
    image->image.rtg_program = TRUE;
    if (!ogles3_bind_native_image(program, image)) {
        ogles3_release_rtg_program(image);
        return FALSE;
    }

    return TRUE;
}
