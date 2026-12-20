/* SPDX-License-Identifier: MIT */
#pragma once
#include <rtg3d/driver.h>
#include <GLES3/gl31.h>
struct OGLES3Context;
struct OGLES3Buffer;
struct OGLES3Program;
struct OGLES3RTGBuffer;
struct OGLES3RTGImage;
struct OGLES3RTGBatch;
struct OGLES3NativeImage;

struct OGLES3RTGConstant {
    RTG3DHandle handle;
    GLfloat values[4];
};

enum { OGLES3_RTG_TRACKED_FENCES = 16 };

enum OGLES3RTGFlushReason {
    OGLES3_RTG_FLUSH_BUFFER_FULL,
    OGLES3_RTG_FLUSH_BUFFER_PARTIAL,
    OGLES3_RTG_FLUSH_CONSTANT,
    OGLES3_RTG_FLUSH_BUFFER_RETIRE,
    OGLES3_RTG_FLUSH_TEXTURE_RETIRE,
    OGLES3_RTG_FLUSH_REASON_COUNT
};

struct OGLES3RTGDraw {
    struct RTG3DBinding binding;
    struct OGLES3Context *ctx;
    struct OGLES3RTGBatch *batch;
    struct Library *registry;
    struct RTG3DWindow *window;
    struct RTG3DCaps caps;
    struct RTG3DTarget target;
    RTG3DHandle (*program)(APTR context, const struct OGLES3Program *program);
    struct OGLES3RTGBuffer *buffers;
    struct OGLES3RTGImage *images;
    struct OGLES3RTGConstant constants[OGLES3_MAX_VERTEX_ATTRIBS];
    RTG3DFence lastFence;
    RTG3DFence pending[OGLES3_RTG_TRACKED_FENCES];
    unsigned firstPending, countPending;
    ULONG submitted, rejected, frontRejected, presented, presentFailed;
    ULONG packets, groupedPackets, largestPacket, resourceFlushes, programFlushes;
    ULONG resourceFlushReasons[OGLES3_RTG_FLUSH_REASON_COUNT];
    void *uniformStorage;
    ULONG uniformCapacity;
};

BOOL ogles3_link_rtg_program(struct OGLES3Context *ctx, struct OGLES3Program *program, ULONG version);
void ogles3_release_rtg_program(struct OGLES3NativeImage *image);
RTG3DHandle ogles2_rtg_program(APTR context, const struct OGLES3Program *program);
void ogles2_rtg_draw(struct OGLES3Context *ctx, GLenum mode, GLint first, GLsizei count, GLenum type,
    const void *indices, GLint base, GLsizei instances);
void ogles2_rtg_drop_buffer(struct OGLES3Context *ctx, struct OGLES3Buffer *buffer);
void ogles2_rtg_drop_buffers(struct OGLES3Context *ctx);
void ogles2_rtg_drop_images(struct OGLES3RTGDraw *owner);
struct OGLES3Buffer *ogles2_buffer_element(struct OGLES3Context *ctx);
struct OGLES3Texture;
BOOL ogles2_rtg_renderable_texture(const struct OGLES3Texture *texture);
LONG ogles2_rtg_attachment_image(struct OGLES3RTGDraw *owner, struct OGLES3Texture *texture, RTG3DHandle *handle);
void ogles2_rtg_attachment_written(struct OGLES3RTGDraw *owner, struct OGLES3Texture *texture);
LONG ogles2_rtg_fbo_attachment(struct OGLES3Context *ctx, struct OGLES3Texture **texture,
    RTG3DHandle *handle, struct RTG3DTarget *target);
LONG ogles2_rtg_samplers(struct OGLES3Context *ctx, const GLenum *types,
    struct RTG3DTextureBinding *textures, unsigned count);
LONG ogles2_rtg_uniforms(struct OGLES3RTGDraw *owner, const struct OGLES3Program *program, struct RTG3DBindings *bindings);

LONG ogles2_rtg_queue(struct OGLES3RTGDraw *owner, const struct RTG3DCommand *command, RTG3DHandle transientBuffer);
LONG ogles2_rtg_enqueue(struct OGLES3RTGDraw *owner);
BOOL ogles2_rtg_resource_queued(const struct OGLES3RTGDraw *owner, RTG3DHandle handle);
void ogles2_rtg_retire_image(struct OGLES3RTGDraw *owner, RTG3DHandle handle);
LONG ogles2_rtg_reclaim_images(struct OGLES3RTGDraw *owner);
LONG ogles2_rtg_create_resource(struct OGLES3RTGDraw *owner, const struct RTG3DResourceInfo *info,
    RTG3DHandle *handle);
LONG ogles2_rtg_flush_resource(struct OGLES3RTGDraw *owner, RTG3DHandle handle, enum OGLES3RTGFlushReason reason);
void ogles2_rtg_flush_program(struct OGLES3RTGDraw *owner, RTG3DHandle handle);
LONG ogles2_open_rtg(struct OGLES3Context *ctx);
void ogles2_close_rtg(struct OGLES3Context *ctx);
void ogles2_rtg_clear(struct OGLES3Context *ctx, GLbitfield mask, const GLfloat color[4],
    GLfloat depth, GLint stencil);
void ogles2_rtg_present(struct OGLES3Context *ctx);
BOOL ogles2_rtg_finish(struct OGLES3Context *ctx);
