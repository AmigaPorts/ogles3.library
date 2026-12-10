#ifndef OGLES3_NATIVE_PROGRAM_H
#define OGLES3_NATIVE_PROGRAM_H

#include "ogles3_internal.h"
#include <stdint.h>

enum OGLES3NativeSymbolKind {
    OGLES3_NATIVE_ATTRIBUTE = 1,
    OGLES3_NATIVE_UNIFORM,
    OGLES3_NATIVE_SAMPLER
};

struct OGLES3NativeSymbol {
    const char *name;
    enum OGLES3NativeSymbolKind kind;
    uint32_t type, array_size, location;
    uint32_t placement[2]; /* Attribute and sampler slots, or uniform bytes. */
};

/* A compiler-format decoder supplies validated, borrowed symbol records.
 * The linked image owns its names and state after reflection returns. */
struct OGLES3NativeReflection {
    const char *name;
    const void *symbols;
    BOOL (*get_symbol)(const void *symbols, ULONG index, struct OGLES3NativeSymbol *symbol);
    ULONG count;
    UWORD uniform_words[2];
    UWORD active_inputs;
    BOOL has_input_mask;
};

struct OGLES3NativeImage {
    struct OGLES3Image image;
    struct Library *card;
    struct OGLES3RTGDraw *rtg_owner;
    ULONG rtg_handle;
};

struct OGLES3NativeImage *ogles3_reflect_native(const struct OGLES3NativeReflection *reflection);
BOOL ogles3_bind_native_image(struct OGLES3Program *program, const struct OGLES3NativeImage *image);

#endif
