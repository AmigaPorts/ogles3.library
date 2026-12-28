# ogles3.library: OpenGL ES 3.1 with ES 3.2 features for the classic Amiga

An OpenGL ES library for 68k applications on AmigaOS 3.x. It offers GLES 3.1 on V3D
and a programmable rendering backend on the GTX 960.

## Hardware support

| GPU | Platform | Status and requirements |
|---|---|---|
| Broadcom V3D 4.2 (Raspberry Pi 4B and CM4) | PiStorm with Emu68 | GLES 3.1 including compute shaders. Use `LIBS:v3dglslc3` and a 32-bit RTG screen. |
| GeForce GTX 960 (GM206) | x86ume with Picasso96 | Programmable rendering in windows and framebuffer objects. Use `nvidia.card` 1.32 or later and `LIBS:gm206glslc` 1.4.1. Compute and GLES 3.1 conformance are pending. |
| Intel UHD Graphics 620 (Gen9) | x86ume with Picasso96 | In development. Prototype shader compilation and GPU rendering are verified. Application integration is pending. |

GTX 960 rendering supports uniforms, fragment discard, RGBA8 mipmaps with trilinear filtering,
pixel readback, 24-bit depth and two-sided 8-bit stencil. The driver supports queued draws
and clears, face culling and front-face winding.
[NVIDIA driver](https://github.com/AmigaPorts/nvidia.card#readme) · [Shader compiler](https://github.com/AmigaPorts/ogles2.library/releases/tag/gm206glslc-1.4.1)

## Upstream release for Raspberry Pi

**Upstream release 1.1** (library 1.3): [download it](https://github.com/ladislawv/ogles3/releases/latest),
or take the archives from [`release/dist/`](release/dist/).

## New: OpenGL ES 3.2 features

OpenGL ES 3.2 is OpenGL ES 3.1 with some twenty extensions made part of the standard. ogles3 has
all of them but two, tessellation shaders and `EXT_gpu_shader5`, which the Pi 4's GPU driver does
not have either ([below](#what-is-not-there)).

New since release 1.0:

| Feature | What a program can do with it | Extensions |
|---|---|---|
| **Geometry shaders** | Make, change or drop whole primitives on the GPU: sprites and sparks from points, trails, grass, outlines. Up to 256 vertices from each primitive, 32 invocations, lines and triangles with adjacency, transform feedback of the result | `EXT_`/`OES_geometry_shader`, `EXT_`/`OES_geometry_point_size` |
| **Layered rendering** | Draw into all layers of an array texture (up to 256), the six faces of a cube map or the slices of a 3D texture in one pass; the geometry shader picks the layer with `gl_Layer` | the same (`glFramebufferTextureEXT`) |
| **ASTC textures** | Compressed textures the GPU reads as they are, from 8 down to 0.9 bits a texel: all 14 block sizes from 4x4 to 12x12, linear and sRGB, in 2D, array and cube map textures | `KHR_texture_compression_astc_ldr` |
| **Texture buffers** | Read a buffer object in a shader as one long array of texels, for data too large for a uniform block | `EXT_`/`OES_texture_buffer` |
| **Cube map arrays** | Many cube maps in one texture: reflections or point light shadows without changing textures | `EXT_`/`OES_texture_cube_map_array` |
| **Advanced blending** | The 15 blend modes of paint programs: multiply, screen, overlay, colour dodge, soft light, hue, luminosity and the others. Coherent: no barrier between draws | `KHR_blend_equation_advanced`, `_coherent` |
| **Blending for each target** | With several render targets, a blend mode and a colour mask for each one | `EXT_`/`OES_draw_buffers_indexed` |
| **Image copies** | Copy between textures and renderbuffers with one call, `glCopyImageSubData`: also compressed, depth, stencil and multisample ones | `EXT_`/`OES_copy_image` |
| **Sample shading** | Run the fragment shader for each sample, so that 4x MSAA also smooths what is inside a triangle; `gl_SampleID`, `gl_SampleMask`, `interpolateAtSample` | `OES_sample_shading`, `OES_sample_variables`, `OES_shader_multisample_interpolation` |
| **Multisample array textures** | 4x multisampled 2D array textures, read sample by sample in a shader | `OES_texture_storage_multisample_2d_array` |
| **Stencil textures** | Stencil-only textures, to draw into and to read in a shader | `OES_texture_stencil8` |
| **Border colour** | `GL_CLAMP_TO_BORDER`: a colour of your own outside the texture, for shadow maps and decals | `EXT_`/`OES_texture_border_clamp` |
| **Robustness** | Reads that cannot run past the program's own memory: `glReadnPixels`, `glGetnUniform*` | `KHR_`/`EXT_robustness` |

Two extensions that are not in OpenGL ES 3.2 came with them: `EXT_shader_framebuffer_fetch` (a
fragment shader reads the pixel it is about to write, for blending of your own) and
`EXT_texture_sRGB_decode`.

The rest of OpenGL ES 3.2 was in 1.0 already: debug output (`KHR_debug`), rendering into float
textures (`EXT_color_buffer_float`), image atomics (`OES_shader_image_atomic`), draws with a base
vertex (`EXT_`/`OES_draw_elements_base_vertex`), shader interface blocks
(`EXT_`/`OES_shader_io_blocks`), implicit conversions in shaders
(`EXT_shader_implicit_conversions`) and bounding boxes (`EXT_`/`OES_primitive_bounding_box`; kept
and answered, but this GPU has no use for them).

**Tested on a real A1200.** Of the 37,802 cases in our dEQP-GLES31 list (Khronos' conformance
tests), 1.0 passed 13,746; now 30,334 pass and none fails. The others report "not supported". (The
whole list ran with 1.1's first beta, and what later changes touch was run again.)

**See it run:** the demo Boing Fluid Storm draws its trails with geometry shaders.

### Using them

A context is OpenGL ES 3.1, which it is by default, and these features are its extensions. So a
program looks for the extension in `glGetString(GL_EXTENSIONS)`, calls the functions by their
extension names (`glTexBufferEXT`, not `glTexBuffer`; all are in `<proto/ogles3.h>`), and its
shaders name the extension under `#version 310 es`. This geometry shader turns every point into a
square:

```glsl
#version 310 es
#extension GL_EXT_geometry_shader : require
layout(points) in;
layout(triangle_strip, max_vertices = 4) out;
uniform vec2 size;
out vec2 uv;
void main()
{
    for (int i = 0; i < 4; i++) {
        uv = vec2(i & 1, i >> 1);
        gl_Position = gl_in[0].gl_Position + vec4((uv - 0.5) * size, 0.0, 0.0);
        EmitVertex();
    }
}
```

It is compiled with `glCreateShader(GL_GEOMETRY_SHADER_EXT)` and attached to the program beside the
vertex and the fragment shader; `glDrawArrays(GL_POINTS, ...)` then draws the squares.

### What is not there

- **Tessellation shaders and `EXT_gpu_shader5`.** Mesa's driver for this GPU has neither.
- **OpenGL ES 3.2 contexts.** The standard asks for tessellation, so `GL_VERSION` says OpenGL ES 3.1,
  a request for a 3.2 context is refused, and so are shaders that begin with `#version 320 es`.
- **A few formats:** ASTC HDR and 3D textures, and texture buffers of three 32-bit components
  (`GL_RGB32F` and the integer ones).

## Also new in 1.1

Since 1.0.3 (the whole list: [`release/ReadMe`](release/ReadMe)):

- **Safe beside other GPU programs.** A program drawing with ogles3 no longer writes over the GPU
  memory of another program using the GPU at the same time, a fault of all earlier releases.
- **Scenes of many meshes twice as fast.** 400 meshes, each with its own vertex array object, went
  from 15.2 to about 7.5 us a draw on our A1200.
- **Slow paths made fast.** `glBlitFramebuffer` drawn by the GPU (640x480: 104 to 2.8 ms),
  `glReadPixels` (12 to 3 ms), uploads of float, integer and 10-bit textures (up to 30 times),
  draws into framebuffer objects, 16-bit vertex arrays.
- **Loading ahead.** New tags make a texture or a mesh ready for the GPU before its first draw.
- **Sharing without locks.** A new tag for contexts that share objects but are all used by one task.
- **Right pictures.** Textures of OpenGL ES 3 programs are kept in the sized format asked for
  (`GL_RGBA16F` given as floats is filtered and has mipmaps), 4x MSAA keeps its edges in a frame
  that is read from or flushed, and indices written by the GPU draw right with a base vertex.

*One change to know:* in OpenGL ES 3 programs `GL_RGB565`, `GL_RGBA4` and `GL_RGB5_A1` textures given
as bytes are really 16-bit now, as asked for. Ask for `GL_RGB8` or `GL_RGBA8` to keep all colours.

## New in 1.0.1 to 1.0.3

- **1.0.3:** double and triple buffering full screen without tearing (off by default:
  `ENV:OGLES3/Buffers auto`). What a fragment shader writes into storage buffers, counters or images
  is no longer lost in some frames.
- **1.0.2:** faster frames for programs that do not clear each one (Quake III at 1920x1080: 60 to
  65 fps), and faster compute on large buffers.
- **1.0.1:** the OpenGL ES 3.2 features above; vsync without lost refreshes; 16-bit textures
  uploaded 3.4 times faster; a compiled-shader cache for each compiler version.

## Good to know

*Known issue:* a few times, hours into conformance runs, the whole Amiga stopped on a case that
passes when run again; that is still being looked at. Please report what goes wrong.

Upgrading from 1.0-beta1: ogles3's shader compiler now has its own message port (beta1's shared
ogles2's, so with both libraries in use one sent its shaders to the other's compiler). Install
the library and `v3dglslc3` together (the installer does).

ogles3.library is the successor of [ogles2.library](https://github.com/ladislawv/ogles2) 1.x
(OpenGL ES 2.0), built from the same source, as a library of its own: both can be installed at
once, and programs written for ogles2 keep using it.

## Raspberry Pi backend

The performance and conformance figures below were measured on PiStorm with V3D 4.2.
Two long conformance runs stopped on cases that passed when rerun individually.

- **OpenGL ES 3.1, and 3.2's features.** Geometry shaders, ASTC, texture buffers and the rest of the
  table above; compute shaders, shader storage buffers, image load/store, atomic
  counters, indirect draws, separate shader programs, multisample textures; and all of OpenGL
  ES 3.0: instancing, uniform buffers, vertex array objects, transform feedback, multisampled
  framebuffer objects, integer and float render targets, 3D and array textures, sampler
  objects, ETC2/EAC, sync and queries. Programs get an OpenGL ES 3.1 context by default, an
  OpenGL ES 2.0 one when they ask.
- **Real shaders.** GLSL ES 1.00, 3.00 and 3.10, compiled by Mesa's own V3D compiler, running
  *on the Amiga*: a program hands the library its shader source, and it is compiled at link
  time and cached on disk. Or ship the compiled binaries with the program and start instantly.
- **Fast.** Measured with ogles2.library 1.3 (the same drawing core): Quake III with its GLES2
  renderer runs about **30% faster** than on MiniGL (timedemo `four` at 640x480: 80.4 against
  61.3 fps); the gears scene at 1734 fps against MiniGL's 791, and with 32,000 triangles 445 fps
  against 47.
- **Proven against the standard.** Khronos' dEQP tests, each list run whole on a real A1200:
  dEQP-GLES31 30,334 passed and none failed, dEQP-GLES3 44,281 passed and one failed once (it passes
  when run again), both with 1.1's first beta, the groups later changes touch run again since;
  dEQP-GLES2 passes but for 25 cube-map cases, where the GPU filters edges seamlessly (as GLES 3
  requires). Cases that need what this GPU or the library does not have report "not supported".
- **Complete.** All 314 functions of OpenGL ES 3.1 and 112 more, for extensions; 83 extensions
  listed in an OpenGL ES 3.1 context, 53 in a 2.0 one: OpenGL ES 3.2's above, KHR_debug,
  float and half-float render targets, S3TC/DXT and ETC1 compression, clip control, anisotropic
  filtering, 4x MSAA with alpha-to-coverage, debug markers and more. OpenGL ES 2.0 contexts get
  ES 3.0's features as GLES2 extensions (OES_texture_3D, EXT_texture_storage, EXT_texture_rg,
  OES_depth24, EXT_occlusion_query_boolean, EXT_shadow_samplers, ...). Shared contexts across
  tasks, and vsync without tearing.
- **Ready for SDL.** SDL2 and SDL3 with an ogles3 backend: SDL's 2D renderer moves onto the GPU,
  and SDL programs ask for OpenGL ES 2.0, 3.0 or 3.1. A developer archive ships them prebuilt
  ([`docs/SDL.md`](docs/SDL.md)).
- **Easy to ship.** No installation needed: a program can carry `ogles3.library` and the shader
  compiler in its own drawer. Or install them once with the included installer.

## Raspberry Pi demos

Five demos made for OpenGL ES 3 come with the library (and in `ogles3-1.1-demos.zip`):

- **Juggler RT**: Eric Graham's 1987 Juggler ray traced in real time. In 1987 one picture took
  his Amiga about an hour; here compute shaders trace every pixel of every frame, with shadows
  and mirror balls, at 60 fps (640x480 on an A1200), from his own sums and scene files. The
  original 320x200 HAM look, or 2026's smooth edges and soft shadows.
- **Boing Swarm**: 16,384 boids, each simulated on the GPU by compute shaders and drawn with
  instancing; the 68k only sends the time.
- **Boing 2026**: the ball dives into a pool with real waves; caustics shimmer underwater and on
  the walls.
- **Boing Ocean**: the ball floats on an HDR sea with clouds and sun glints.
- **Boing Fluid Storm**: fire and smoke as a real 3D fluid, simulated every frame by compute
  shaders, with the ball bouncing through it, sparks carried by the flow and trails drawn by
  geometry shaders. A program only, by Ladislav and Aleksandar Vojnic, free to use and pass on
  under CC BY-NC-ND 4.0 (`release/prebuilt/boingfluidstorm`).

Compute shaders are what make them possible: general programs on the GPU, not only for drawing
pixels. Physics, particles, animation and ray tracing run on the V3D in parallel, leaving the 68k
free. The first four also have their ES 2.0 way (key E) to compare.

## What it opens up

Most graphics software written in the last fifteen years targets OpenGL ES or something it maps
onto: game engines, emulators with shader-based video, SDL games, and the GPU paths of large
applications such as web-browser engines. OpenGL ES 3.x adds what newer engines expect: instanced
drawing, uniform buffers, multiple render targets for deferred shading, compute, and from 3.2
geometry shaders, texture buffers and ASTC. With ogles3
the graphics side of such a port to the classic Amiga is solved; what remains is the CPU and OS
code.

## Getting it

`release/build_release.sh` builds the archives (`sdl` adds the SDL archive):

| Archive | For | Contents |
|---|---|---|
| `ogles3-1.1.lha` | users | the library, the shader compiler, `Install-ogles3`, `OGLES3Log`, nine examples |
| `ogles3-1.1-sdk.lha` | Amiga programmers | the same plus the SDK: headers, import libraries for GCC and vbcc, the autodoc `ogles3.doc`, the guide `GettingStarted.txt`, example sources |
| `ogles3-1.1-sdk.zip` | cross-development on a PC | the SDK alone |
| `ogles3-1.1-demos.zip` | trying it out | the five demos, ready to run from their drawer: the library beside them in `libs/`, their shaders, Workbench icons |
| `ogles3-1.1-sdl.lha` / `.zip` | SDL programmers | SDL2 and SDL3 with the ogles3 backend, the MiniGL SDK SDL links, two examples; unpacks over the SDK |

The earlier Pi archives above are in [`release/dist/`](release/dist/).

See [GitHub Releases](https://github.com/AmigaPorts/ogles3.library/releases) for current builds.

### Beside ogles2.library

ogles3 shares no file with ogles2.library 1.x: its shader compiler is `LIBS:v3dglslc3` (ogles2's
`LIBS:v3dglslc`), its cache `OGLES3Cache:`, its settings `ENV:OGLES3/`, its log `T:ogles3.log`.
Source written for ogles2 builds against the ogles3 SDK with its `#include` lines changed: the
`OGLES2_` names are still defined.

## Writing a program

```c
#include <proto/ogles3.h>        /* OpenGL ES 3.1+ and agl*, through the library */
#include <GLES3/gl31.h>          /* the ES 3.x enumerants */

if (OGLES3Open()) {              /* libogles3.a: opens ogles3.library */
    ULONG err;
    void *ctx = aglCreateContextTags2(&err, OGLES3_CCT_DEPTH, 24, TAG_DONE); /* ES 3.1+ */
    aglMakeCurrent(ctx);
    /* ... GL calls, aglSwapBuffers() per frame ... */
    aglDestroyContext(ctx);
    OGLES3Close();
}
```

Link with `libogles3.a` (GCC) or `ogles3.lib` (vbcc). `OGLES3_CCT_PISTORM_ES_VERSION` 20 asks for
an OpenGL ES 2.0 context instead (30 and 31 give 3.1). Without a window or screen tag the library
opens its own window; `OGLES3_CCT_WINDOW`, `OGLES3_CCT_MODEID` and `OGLES3_CCT_BITMAP` render into
yours (`include/libraries/ogles3.h`). AmigaOS 4 code compiles unchanged (recompile: the tag values
differ). With clib2 and `-m68881`, link maths with `-lm881`, not `-lm`
([CONTRIBUTING.md](CONTRIBUTING.md#traps)). The SDK's `GettingStarted.txt` walks through windows,
full screen, resizing, shaders, performance, shipping and moving from ogles2, and includes a
prompt for working with an AI assistant.

**V3D shaders.** With the compiler installed (`LIBS:v3dglslc3`, or in the program's drawer) nothing
is needed: programs compile when they link (about 0.2 s, once), into `OGLES3Cache:` if that
assign exists, else `T:`; `glCompileShader` reports GLSL errors with the compiler's messages. A
draw that needs another variant of a program (for float or integer targets, for instance) gets it
compiled at that draw, and cached too. To ship binaries instead: run the program once and ship
the `.v3dp` files from the cache in a `shaders/` drawer beside it (`PROGDIR:shaders/`), or right
next to it (`PROGDIR:`). Without a compiler, the library writes the sources it is missing to
`T:ogles3_missing_shaders.txt` for the offline compiler on a PC (`tools/v3dglslc`,
`v3dp/split_shaders.py`, `v3dp/v3dp_hashname.py`).

**Logging.** The library logs to `T:ogles3.log`, or to the file named in `ENV:OGLES3/LogFile`;
`OGLES3Log` writes the buffered log while a program is still running. `T:ogles3.log` is kept to
256 KB (then it becomes `T:ogles3.log.old` and a new one starts); `ENV:OGLES3/LogMax` sets the cap in
KB, 0 for none, and a file named in `OGLES3/LogFile` has none unless it is set. With `KHR_debug` a program
gets every GL error as a message, in a log or through its own callback.

The full reference, with every call, tag, extension, limit and the deviations, is
[`release/ogles3.doc`](release/ogles3.doc).

## Building from source

With `amigadev/crosstools:m68k-amigaos`, run these commands from the repository root.
The install includes the 68k library, client SDK, and shader compilers for both the Pi and the GTX 960.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DM68K_CPU=custom -DM68K_FPU=custom -DM68K_CRT=custom -DCMAKE_INSTALL_PREFIX="$PWD/install"
cmake --build build --parallel --target install
```

Everything builds on Linux (Ubuntu 24.04; on Windows inside WSL). The m68k toolchains, Mesa (for
the shader compiler) and the host tools are set up by the scripts in
[`dev/host-setup/`](dev/host-setup/README.md), pinned to the commits ogles3 was tested with. A
working copy's `local.env` names its build directories (`~/ogles3-build`) and its Mesa tree.

```sh
. ./local.env
make -j8 B=$B                              # ~/ogles3-build/m68k: ogles3.library, libogles3.a, tests, OGLES3Log
make -j8 ES3=1 B=~/ogles3-build/m68k-es3   # a test build whose highest context is ES 3.0 (dEQP-GLES3)
make amictl-test                           # host test of the remote test station (no Amiga needed)
bash tests/a1200/build_package.sh m8-5     # an A1200 test package -> tests/a1200/out/ogles2-m8-5.lha

# The shader compiler (needs the Mesa build with tools/v3dglslc/patches applied)
python3 tools/v3dglslc/replay.py           # Mesa for 68k (GCC 16.2), ~900 files
OUT=$V bash tools/v3dglslc/build_m68k.sh   # -> ~/ogles3-build/v3dglslc/v3dglslc
OUT=$V bash tools/v3dglslc/build_host.sh   # -> ~/ogles3-build/v3dglslc/host/v3dglslc (the offline compiler)
OUT=$V bash tools/v3dglslc/test/compare_v3dp.sh   # x86-64 and 68k .v3dp files must be identical

bash release/build_release.sh sdl          # the release archives, into ~/ogles3-build/release
```

The legacy Make build uses GCC 6.5.0b for the Pi library and GCC 16.2 with software floating
point for the Pi shader compiler. For current builds, use the Docker CMake setup above.

## Testing

The Pi backend is tested on a real A1200, either by hand (copy a package from `tests/a1200/out/`,
run its `Run-*` script, send back `results/`) or remotely with `tests/a1200/a_run.sh`, through a
test station on the LAN (amigent, a small server on the Amiga, which took over from
`tools/amictl`). Each package's `ReadMe.txt` says what it does and what to look for; the results of
every run are in `tests/a1200/results/`. The dEQP conformance tests run watched from the PC
(`ports/deqp/run_pc.sh`, `ports/deqp/run_full.sh` for whole lists, `tools/amictl/deqp_watch.py`), with the shaders compiled on the PC.
Real programs are checked against Mesa's reference images (`tests/corpus`).
[CONTRIBUTING.md](CONTRIBUTING.md) describes the workflow, and
[the OpenGL ES 3 plan](docs/GLES3_PLAN.md) the work and its state.

## Layout

| Path | What |
|---|---|
| `ogles3/` | The library's source: contexts, state, programs, uniforms, draws, compute, textures, buffers, framebuffers, jobs, display, KHR_debug |
| `v3dcore/` | PiStorm3D's V3D layer (control lists, memory, textures, submission), see `v3dcore/PROVENANCE.md` |
| `client/` | `libogles3.a`, the import library: `OGLES3Open/Close`, current context, `agl*` |
| `include/` | Public headers: `libraries/ogles3.h`, `clib/ogles3_protos.h`; Khronos `GLES2/`, `GLES3/` and `KHR/` |
| `gen/` | `gen_ogles2.py`: dispatch table, client wrappers, `aglGetProcAddress` thunks, stubs and ABI test, from Khronos `gl.xml` and the append-only `abi_order.txt` |
| `v3dp/` | The `.v3dp` program-binary format (`FORMAT.md`), writer, reader, helpers |
| `tools/v3dglslc/` | The GLSL compiler: Mesa's GL front end and V3D driver on a fake DRM device, built for the PC (offline) and for 68k (on the Amiga), with its Mesa patches |
| `tools/amictl/` | The remote test station: `amictld` (Amiga server), `amictl` (PC client), the dEQP watcher; the [amictl](https://github.com/ladislawv/amictl) repository as a git submodule (`git submodule update --init`) |
| `tools/compile_bridge/` | The shader compile bridge: dEQP's shaders compiled on the PC for the Amiga |
| `ports/` | SDL2, SDL3, dEQP (GLES2, GLES3, GLES31); gl4es, Quake III and glmark2 (still on ogles2's names) |
| `tests/` | Unit and hardware tests, `a1200/` test packages and results, `corpus/` (real programs against reference images) |
| `cmd/` | `OGLES3Log` |
| `dev/` | Build-machine setup (`host-setup/`), the reference sources fetcher, the compiler's feasibility study (`spike-c/`) |
| `release/` | The release builder, ReadMe, installer, autodoc, guide, examples, and the current archives (`dist/`) |
| `docs/` | The development plans (ogles2's, OpenGL ES 3's), the SDL guide |
| `licences/` | Licence texts and third-party notices |

## Licence

`ogles3.library` as built incorporates PiStorm3D's V3D backend (`v3dcore/`), so it is under the
Hyperion MiniGL Open Source License ([`LICENSE`](LICENSE), `licences/License_MiniGL_Library.txt`):
the library may only be built for AmigaOS, and the source of all modifications must be published
to the Amiga developer community. That licence covers `v3dcore/`, the six front-end files that
adapt PiStorm3D's code (listed in `LICENSE`) and `tools/builtin_shaders/`. Everything else written
for this project is MIT, including the import library and headers programs build against
(`client/`, `include/libraries/`, `include/clib/`), so a program of any licence, GPL included, may
link them. Third-party code and the ports keep their own licences and notices (`LICENSE` sections
3 and 4; `licences/License_V3D_ThirdParty.txt`).

## Credits

ogles3 is developed by Ladislav Vojnic (ladislawv), Aleksandar Vojnic (R-Typer).

It builds on: PiStorm3D (`minigl.library` for PiStorm) by Steffen "MagicSN" Haeuser, and its V3D
backend, which this library builds on, by Dennis van der Boon; the V3D assembler and V3D
documentation by Macoy Madson; Mesa's V3D driver and compiler (Broadcom, VMware and the Mesa
contributors); Emu68 by Michal Schulz; PiStorm by Claude Schwarz and contributors; bebbo's
amiga-gcc; SDL2_68k and SDL3_68k by Steffen Haeuser; the Khronos dEQP test suite.
