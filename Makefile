# ogles3.library, libogles3.a and their tests. Run in WSL:  make [-j]
# Output goes to $(B) (default ~/ogles2-build/m68k), outside the source tree.
#
# Toolchain: GCC 6.5.0b + clib2 headers (plan section 2.3), the compiler
# PiStorm3D 29.1 is built with. The library is freestanding: no C library
# startup, no libc; exec/dos/utility are called directly.

B      ?= $(HOME)/ogles2-build/m68k
TC     ?= $(HOME)/amiga-gcc-install
CROSS  := $(TC)/bin/m68k-amigaos-
CC     := $(CROSS)gcc
AR     := $(CROSS)ar
STRIP  := $(CROSS)strip
PYTHON ?= python3
NVIDIA_PROGRAM_LIB ?= -lnvidia_program

# -fbbb=...: bebbo's optimiser without "e" (eliminate dead assignments +
# redundant loads), which deletes the fintrz of every float->integer
# conversion, so (int)255.5f became 256 (found on the A1200 in M1 run 1;
# tools/check_fpconv.py, plan section 2.3). The other letters are the default.
CPU    := -mcpu=68020 -m68881 -fbbb=abcfhilmnprsz0
# EXTRA_CFLAGS=-DOGLES3_LOG_SYNC: write every log line at once (hardware bring-up:
# a hang loses nothing). Use its own B, e.g. B=~/ogles2-build/m68k-sync.
# -O3 and -fomit-frame-pointer (no link/unlk where a function needs no frame,
# most entry points): drawbench's tests 2 to 40% faster than at -O2
# (docs/GLES3_PLAN.md, the hand-off of 2026-10-29), the library about 50%
# larger.
CFLAGS := -std=gnu99 -O3 -Wall -Wextra -Wno-unused-parameter -fno-strict-aliasing $(CPU) -mcrt=clib2 \
          -fomit-frame-pointer $(EXTRA_CFLAGS)
# The release (ogles3.library 1.0): OpenGL ES 3.1 contexts, for 30 and 31
# alike and when no version is asked for; 20 gives OpenGL ES 2.0.
# ES3=1: a test build whose highest is OpenGL ES 3.0 (dEQP-GLES3 runs), its
# own B, e.g. B=~/ogles3-build/m68k-es3. ES31=1 is the release's contexts
# (stage D's test builds had it; kept for their B, ~/ogles3-build/m68k-es31).
ifeq ($(ES3),1)
CFLAGS += -DOGLES3_ES3_CONTEXTS
else
CFLAGS += -DOGLES3_ES3_CONTEXTS -DOGLES3_ES31_CONTEXTS
endif
INC    :=  $(if $(RTG3D_SDK_INCLUDE_DIR),-I$(RTG3D_SDK_INCLUDE_DIR)) $(if $(NVIDIA_SDK_INCLUDE_DIR),-I$(NVIDIA_SDK_INCLUDE_DIR)) -Iinclude -I$(B)/gen/include -Iogles3 -I$(B)/gen/ogles3
# Library objects must not pull C library or startup code.
LIBLINK := $(CPU) -mcrt=clib2 -nostdlib -nostartfiles -nodefaultlibs -noixemul

# v3dcore: PiStorm3D's backend, built with PiStorm3D 29.1's own flags.
# -fno-strict-aliasing is required (v3d_commands.c's packed writes).
V3D_FLAGS := -std=c99 -O2 -fno-strict-aliasing -fno-builtin-cos -fno-builtin-sin -finline-functions \
             -DMGLV3D_NO_LOGGING $(CPU) -mcrt=clib2 -Iv3dcore/include
V3D_SRC   := v3d_assembler v3d_clbuf v3d_commands v3d_context v3d_device v3d_frame v3d_hw \
             v3d_mem_allocvec v3d_submit_timeout v3d_texture v3d_debug v3d_gpu_lock v3d_tfu v3d_csd
V3D_OBJ   := $(V3D_SRC:%=$(B)/obj/v3dcore/%.o)
V3D_HDR   := $(wildcard v3dcore/include/*.h v3dcore/hw/*.h)
OGLES3_HDR := $(wildcard ogles3/*.h) v3dp/v3dglsl_port.h

GEN_STAMP := $(B)/gen/.stamp
LIB_SRC   := ogles3/library.c ogles3/log.c ogles3/context.c ogles3/nvidia_target.c ogles3/nvidia_draw.c ogles3/nvidia_batch.c ogles3/nvidia_compiler.c ogles3/nvidia_cache.c ogles3/device.c ogles3/runtime.c \
             ogles3/state.c ogles3/display.c ogles3/job.c ogles3/frame.c ogles3/program.c \
             ogles3/draw.c ogles3/v3dp.c ogles3/blake3.c ogles3/texture.c \
             ogles3/buffer.c ogles3/convert.c ogles3/texels.c ogles3/compiler.c ogles3/fbo.c ogles3/copy.c ogles3/share.c \
             ogles3/debug.c ogles3/debug_khr.c ogles3/gles2_ext.c ogles3/variant_key.c ogles3/vao.c ogles3/sync.c ogles3/query.c ogles3/blit.c ogles3/xfb.c \
             ogles3/compute.c ogles3/rtg_owner.c ogles3/rtg_draw.c ogles3/rtg_program.c
# Library files that use v3dcore directly
V3D_USERS := device job draw v3dp texture texels buffer fbo share sync query xfb compute
GEN_LIB   := $(B)/gen/ogles3/dispatch_table.c $(B)/gen/ogles3/stubs.c
CLIENT_SRC := client/ogles3_open.c client/agl.c
GEN_CLIENT := $(B)/gen/client/agl_gen.c $(B)/gen/client/procaddr.c

LIB_OBJ    := $(B)/obj/ogles3/start.o $(patsubst %.c,$(B)/obj/%.o,$(LIB_SRC)) \
              $(B)/obj/gen/dispatch_table.o $(B)/obj/gen/stubs.o
CLIENT_OBJ := $(patsubst %.c,$(B)/obj/%.o,$(CLIENT_SRC)) $(B)/obj/client/lvo.o \
              $(B)/obj/gen/agl_gen.o $(B)/obj/gen/procaddr.o

.PHONY: all gen clean vbcc
all: $(B)/fpcheck.ok $(B)/libv3dcore.a $(B)/ogles3.library $(B)/libogles3.a $(B)/tests/abi_layout $(B)/tests/smoke \
     $(B)/tests/abi_probe $(B)/tests/m1_clear $(B)/tests/m1_probe $(B)/tests/m1_draw $(B)/tests/m1_hwprobe $(B)/tests/m1_soak $(B)/tests/m2_link $(B)/tests/m2_texture $(B)/tests/m2_elements $(B)/tests/m2_buffers $(B)/tests/m4_stress $(B)/tests/m4_depth $(B)/tests/m4_setbitmap $(B)/tests/gears_gles2 $(B)/tests/cachetime $(B)/tests/emuspeed $(B)/tests/m5_fbo \
     $(B)/tests/rtt_churn $(B)/tests/m6_share $(B)/tests/m6_tasks $(B)/tests/m6_ext $(B)/tests/m6_tfu $(B)/tests/m9_tilestate $(B)/tests/m6_flip $(B)/tests/m6_vsync $(B)/tests/m6_msaa $(B)/tests/m7_points $(B)/tests/m7_s3tc $(B)/tests/m7_clip $(B)/tests/m7_mrt $(B)/tests/m7_half $(B)/tests/m7_copy $(B)/tests/m8_es3 $(B)/tests/m8_draw $(B)/tests/m8_es31 $(B)/tests/m8_indirect $(B)/tests/m8_queue $(B)/tests/m8_updates $(B)/tests/m8_blit $(B)/cmd/OGLES3Log $(B)/amictl/amictld \
     $(B)/amictl/v3dglslc-remote

# ---- generated code (plan section 6.6). Re-run when the inputs or the set of
# implemented ogles2_* functions change.
$(GEN_STAMP): gen/gen_ogles2.py gen/api.txt gen/agl.txt gen/abi_order.txt gen/khronos/gl.xml $(LIB_SRC) ogles3/nvidia_cache.h
	$(PYTHON) gen/gen_ogles2.py --out $(B)/gen --impl-dir ogles3
	@touch $@
$(GEN_LIB) $(GEN_CLIENT) $(B)/gen/tests/abi_layout.c: $(GEN_STAMP)
gen: $(GEN_STAMP)

# ---- float->integer check: everything in the library compiled to assembly,
# no conversion without fintrz (see CPU above; tools/check_fpconv.py), and no
# multiply followed by a shift by a register count (Emu68 runs that pair
# wrongly; tools/check_mulshift.py).
$(B)/fpcheck.ok: $(LIB_SRC) $(V3D_SRC:%=v3dcore/hw/%.c) $(V3D_HDR) tools/check_fpconv.py tools/check_mulshift.py \
                 $(GEN_STAMP) ogles3/gm206_compiler_port.h Makefile
	@mkdir -p $(B)/asm
	$(CC) $(CFLAGS) -ffreestanding -S ogles3/runtime.c -o $(B)/asm/runtime.s
	@for f in $(filter-out ogles3/runtime.c,$(LIB_SRC)); do \
	  $(CC) $(CFLAGS) $(INC) -Iv3dcore/include -Iv3dcore/hw -S $$f -o $(B)/asm/$$(basename $$f .c).s || exit 1; \
	done
	@for f in $(V3D_SRC); do \
	  $(CC) $(V3D_FLAGS) -S v3dcore/hw/$$f.c -o $(B)/asm/v3dcore_$$f.s || exit 1; \
	done
	$(PYTHON) tools/check_fpconv.py $(B)/asm/*.s
	$(PYTHON) tools/check_mulshift.py $(B)/asm/*.s
	@touch $@

# ---- v3dcore
$(B)/obj/v3dcore/v3d_debug.o: v3dcore/hw/v3d_debug.c $(V3D_HDR) Makefile
	@mkdir -p $(dir $@)
	$(CC) $(V3D_FLAGS) -DDEBUG -c $< -o $@
$(B)/obj/v3dcore/%.o: v3dcore/hw/%.c $(V3D_HDR) Makefile
	@mkdir -p $(dir $@)
	$(CC) $(V3D_FLAGS) -c $< -o $@
$(B)/libv3dcore.a: $(V3D_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

# ---- library
$(V3D_USERS:%=$(B)/obj/ogles3/%.o): $(B)/obj/ogles3/%.o: ogles3/%.c $(OGLES3_HDR) $(V3D_HDR) $(GEN_STAMP) Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -Iv3dcore/include -Iv3dcore/hw -c $< -o $@
$(B)/obj/ogles3/start.o: ogles3/start.s
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c $< -o $@
# The implementations of libc functions must not be optimized into calls to themselves.
$(B)/obj/ogles3/runtime.o: CFLAGS += -ffreestanding
$(B)/obj/ogles3/nvidia_compiler.o: ogles3/gm206_compiler_port.h
$(B)/obj/ogles3/%.o: ogles3/%.c $(OGLES3_HDR) $(GEN_STAMP) Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@
$(B)/obj/gen/%.o: $(B)/gen/ogles3/%.c $(GEN_STAMP) Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@

# start.o first: the file's first code is "return -1" (start.s).
$(B)/ogles3.library.debug: $(LIB_OBJ) $(B)/libv3dcore.a
	$(CC) $(LIBLINK) -Wl,-Map,$(B)/ogles3.library.map -o $@ $(LIB_OBJ) $(B)/libv3dcore.a $(NVIDIA_PROGRAM_LIB) -lgcc
# The linked table, checked slot by slot against abi_order.txt before stripping.
$(B)/ogles3.library: $(B)/ogles3.library.debug gen/verify_table.py gen/abi_order.txt
	$(PYTHON) gen/verify_table.py $< gen/abi_order.txt
	$(STRIP) -o $@ $<

# ---- import library
$(B)/obj/client/%.o: client/%.c $(GEN_STAMP) Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@
$(B)/obj/client/lvo.o: client/lvo.s
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c $< -o $@
$(B)/obj/gen/%.o: $(B)/gen/client/%.c $(GEN_STAMP) Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@
$(B)/libogles3.a: $(CLIENT_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

# ---- tests (Amiga programs)
$(B)/tests/abi_layout: $(B)/gen/tests/abi_layout.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -o $@
$(B)/tests/smoke: tests/smoke/smoke.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@

$(B)/tests/abi_probe: tests/abi_probe/abi_probe.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m1_clear: tests/m1_clear/m1_clear.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m1_probe: tests/m1_probe/m1_probe.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m1_hwprobe: tests/m1_hwprobe/m1_hwprobe.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m2_link: tests/m2_link/m2_link.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m2_elements: tests/m2_elements/m2_elements.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m2_buffers: tests/m2_buffers/m2_buffers.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m4_stress: tests/m4_stress/m4_stress.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m4_depth: tests/m4_depth/m4_depth.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/cachetime: tests/perf/cachetime.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin $< -o $@
$(B)/tests/emuspeed: tests/perf/emuspeed.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@
$(B)/tests/m5_fbo: tests/m5_fbo/m5_fbo.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m6_share: tests/m6_share/m6_share.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m6_tasks: tests/m6_share/m6_tasks.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m6_ext: tests/m6_ext/m6_ext.c tests/common/ext_shaders.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m6_msaa: tests/m6_msaa/m6_msaa.c tests/common/smooth_shaders.h tests/common/tex_shaders.h \
                    $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m7_points: tests/m7_points/m7_points.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m7_s3tc: tests/m7_s3tc/m7_s3tc.c tests/common/tex_shaders.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m7_clip: tests/m7_clip/m7_clip.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m7_mrt: tests/m7_mrt/m7_mrt.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m7_half: tests/m7_half/m7_half.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m7_copy: tests/m7_copy/m7_copy.c tests/common/smooth_shaders.h tests/common/tex_shaders.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m8_es3: tests/m8_es3/m8_es3.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m8_draw: tests/m8_draw/m8_draw.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m8_es31: tests/m8_es31/m8_es31.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m8_indirect: tests/m8_indirect/m8_indirect.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
# Random changes of buffers and textures between draws, and blits, against a
# model and the CPU's (docs/GLES3_PLAN.md, "What else was slow"; package m8-5)
$(B)/tests/m8_updates: tests/m8_updates/m8_updates.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m8_blit: tests/m8_blit/m8_blit.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin $(INC) $< -L$(B) -logles3 -o $@
# The GLES3 headers with <proto/ogles3.h> in every order (docs/GLES3_PLAN.md
# §3): GCC 6.5 and GCC 16 with -Werror, vbcc without a message but its
# warnings inside Khronos' headers (gl2ext.h's GL_MESA_sampler_objects repeats
# ES 3.0's sampler typedefs, which vbcc's C99 mode warns about).
GCC16 ?= $(HOME)/amiga-gcc162-install/bin/m68k-amigaos-gcc
.PHONY: es3-header-probe
es3-header-probe: $(GEN_STAMP)
	@for o in 1 2 3 4 5; do \
	  $(CC) $(CFLAGS) -Werror $(INC) -DORDER=$$o -fsyntax-only tests/es3_headers/probe.c || exit 1; \
	  $(GCC16) -std=gnu99 -O2 -Wall -Wextra -Werror -mcrt=nix20 $(INC) -DORDER=$$o -fsyntax-only \
	      tests/es3_headers/probe.c || exit 1; \
	  if [ -x $(VBCC)/bin/vc ]; then \
	    out=$$($(VC) $(VCFLAGS) -DORDER=$$o -c tests/es3_headers/probe.c -o /dev/null 2>&1) || { echo "$$out"; exit 1; }; \
	    ours=$$(echo "$$out" | grep -E '^(warning|error)' | grep -vE ' of "(GLES2|GLES3|KHR)/'); \
	    [ -z "$$ours" ] || { echo "vbcc, ORDER $$o:"; echo "$$out"; exit 1; }; \
	  fi; \
	  echo "es3-header-probe: order $$o ok"; \
	done
$(B)/tests/m6_flip: tests/m6_flip/m6_flip.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -o $@
$(B)/tests/m6_vsync: tests/m6_flip/m6_vsync.c tests/common/smooth_shaders.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m6_tfu: tests/m6_tfu/m6_tfu.c tests/common/smooth_shaders.h tests/common/tex_shaders.h \
                   $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m4_setbitmap: tests/m4_setbitmap/m4_setbitmap.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/gears_gles2: tests/perf/gears_gles2.c tests/perf/perf_gears.h tests/perf/perf_target.h \
                       tests/common/lit_shaders.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin $(INC) $< -L$(B) -logles3 -lm881 -o $@
$(B)/tests/rtt_churn: tests/perf/rtt_churn.c tests/perf/perf_gears.h tests/perf/perf_target.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin $(INC) $< -L$(B) -logles3 -lm881 -o $@
# the binner's tile state address (ogles2 issue 7; package m9-1)
$(B)/tests/m9_tilestate: tests/m9_tilestate/m9_tilestate.c tests/common/smooth_shaders.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
# job.c's render chain (from ogles2pi3's m8_queue; package m8-7)
$(B)/tests/m8_queue: tests/m8_queue/m8_queue.c tests/perf/perf_target.h tests/common/tex_shaders.h $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin $(INC) $< -L$(B) -logles3 -lm881 -o $@

# ---- gl4es (desktop OpenGL on GLES2, M6): ports/gl4es builds libgl4es.a from
# gl4es's sources (cloned into GL4ES_SRC); gears_gl4es is gears_mgl.c on it.
GL4ES_SRC ?= $(HOME)/gl4es
.PHONY: gl4es
gl4es: $(B)/libogles3.a $(GEN_STAMP)
	B=$(B) GL4ES_SRC=$(GL4ES_SRC) bash ports/gl4es/build.sh
	@mkdir -p $(B)/tests
	$(CC) $(CFLAGS) -fno-builtin -DGEARS_GL4ES -I$(GL4ES_SRC)/include -Iports/gl4es/include $(INC) 	    tests/perf/gears_mgl.c -L$(B)/gl4es -L$(B) -lgl4es -logles3 -lm881 -o $(B)/tests/gears_gl4es

# ---- the MiniGL side of the speed comparison (tests/perf): needs the SDK
# directory of PiStorm3D 29.1 (Aminet util/libs/PiStorm3D.lha, SDK/).
MGL_SDK ?= $(HOME)/minigl-29.1/SDK
.PHONY: perf-mgl
perf-mgl: $(B)/tests/gears_mgl
$(B)/tests/gears_mgl: tests/perf/gears_mgl.c tests/perf/perf_gears.h tests/perf/perf_target.h
	@test -f $(MGL_SDK)/lib/libminigl.a || { echo "MGL_SDK=$(MGL_SDK): no PiStorm3D 29.1 SDK there"; exit 1; }
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin -Wno-sign-compare -I$(MGL_SDK)/minigl-shared-library/include $< -L$(MGL_SDK)/lib -lminigl -lm881 -o $@

$(B)/tests/m2_texture: tests/m2_texture/m2_texture.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@
$(B)/tests/m1_soak: tests/m1_soak/m1_soak.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fno-builtin $(INC) $< -L$(B) -logles3 -lm881 -o $@
$(B)/tests/m1_draw: tests/m1_draw/m1_draw.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@

# ---- vbcc clients (plan section 6.3): libogles2 built with vbcc, and the
# smoke test and ABI probe built with it, against the same GCC library.
# make vbcc   (needs vbcc in $(VBCC): dev/host-setup/build_vbcc.sh)
VBCC   ?= $(HOME)/vbcc
NDK    ?= $(TC)/m68k-amigaos/ndk-include
VC     := PATH=$(VBCC)/bin:$$PATH VBCC=$(VBCC) $(VBCC)/bin/vc +aos68k
VCFLAGS := -c99 -cpu=68020 -fpu=68881 -O1 -Iinclude -I$(B)/gen/include -I$(NDK)
VB     := $(B)/vbcc
VCLIENT_OBJ := $(VB)/obj/ogles3_open.o $(VB)/obj/agl.o $(VB)/obj/agl_gen.o $(VB)/obj/procaddr.o \
               $(VB)/obj/lvo_vasm.o

vbcc: $(VB)/ogles3.lib $(VB)/tests/smoke $(VB)/tests/abi_probe
$(VB)/obj/%.o: client/%.c $(GEN_STAMP)
	@mkdir -p $(dir $@)
	$(VC) $(VCFLAGS) -c $< -o $@
$(VB)/obj/%.o: $(B)/gen/client/%.c $(GEN_STAMP)
	@mkdir -p $(dir $@)
	$(VC) $(VCFLAGS) -c $< -o $@
$(VB)/obj/lvo_vasm.o: client/lvo_vasm.s
	@mkdir -p $(dir $@)
	$(VBCC)/bin/vasmm68k_mot -quiet -Fhunk -m68020 $< -o $@
# An AmigaOS link library: the hunk objects one after another.
$(VB)/ogles3.lib: $(VCLIENT_OBJ)
	cat $^ > $@
$(VB)/tests/smoke: tests/smoke/smoke.c $(VB)/ogles3.lib
	@mkdir -p $(dir $@)
	$(VC) $(VCFLAGS) $< $(VB)/ogles3.lib -lamiga -lm881 -o $@
$(VB)/tests/abi_probe: tests/abi_probe/abi_probe.c $(VB)/ogles3.lib
	@mkdir -p $(dir $@)
	$(VC) $(VCFLAGS) $< $(VB)/ogles3.lib -lamiga -lm881 -o $@

# ---- remote test station (tools/amictl: the amictl repository, a git submodule)
AMICTL_SRC := tools/amictl/server/amictld.c tools/amictl/server/amictl_proto.h tools/amictl/server/os.h
$(B)/amictl/amictld: $(AMICTL_SRC) tools/amictl/server/os_amiga.c Makefile
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -O2 -Wall -Wno-pointer-sign -mcpu=68020 -mcrt=nix20 -fbbb=abcfhilmnprsz0 \
	    -o $@ tools/amictl/server/amictld.c tools/amictl/server/os_amiga.c
# The shader compiler on the PC (tools/compile_bridge/compile_bridge.py's peer).
$(B)/amictl/v3dglslc-remote: tools/compile_bridge/v3dglslc_remote.c v3dp/v3dglsl_port.h Makefile
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -O2 -Wall -Wno-pointer-sign -mcpu=68020 -mcrt=nix20 -fbbb=abcfhilmnprsz0 -Iv3dp \
	    -o $@ tools/compile_bridge/v3dglslc_remote.c
$(B)/amictl/amictld_host: $(AMICTL_SRC) tools/amictl/server/os_posix.c Makefile
	@mkdir -p $(dir $@)
	gcc -std=c99 -O2 -Wall -Wextra -o $@ tools/amictl/server/amictld.c tools/amictl/server/os_posix.c
.PHONY: amictl-test
amictl-test: $(B)/amictl/amictld_host
	$(PYTHON) tools/amictl/test_host.py $<

# ---- the built-in program's machine code (plan section 9, M1): PiStorm3D's
# assembler run under vamos, so the library carries neither the assembler nor
# its shader sources. The output is checked in; rerun only if the shaders change.
VAMOS ?= $(HOME)/amitools-venv/bin/vamos
$(B)/tools/mkshaders: tools/builtin_shaders/mkshaders.c $(B)/libv3dcore.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Iv3dcore/include $< -L$(B) -lv3dcore -o $@
.PHONY: builtin-shaders
builtin-shaders: $(B)/tools/mkshaders
	cd $(dir $<) && $(VAMOS) -C 68020 -- mkshaders > "$(CURDIR)/ogles3/builtin_shaders.h.new"
	mv ogles3/builtin_shaders.h.new ogles3/builtin_shaders.h

# ---- the test programs' binaries (plan 8.2): the GLSL of tests/common,
# compiled by v3dglslc (host build) and named <hash>.v3dp, as the runtime
# looks them up. Packages ship $(B)/v3dp/*.v3dp next to the tests.
V3DGLSLC ?= $(HOME)/ogles2-build/v3dglslc/host/v3dglslc
.PHONY: test-v3dp
test-v3dp: $(B)/v3dp/.stamp
$(B)/v3dp/.stamp: $(wildcard tests/common/*.h) tools/v3dp_tests/emit.c tools/v3dp_tests/separable_gs.py v3dp/v3dp_hashname.py \
               $(wildcard tools/v3dglslc/test/shaders/*)
	@mkdir -p $(B)/v3dp/src
	rm -f $(B)/v3dp/*.v3dp $(B)/v3dp/*.v3dw
	gcc -O2 -o $(B)/v3dp/emit tools/v3dp_tests/emit.c
	cp tools/v3dglslc/test/shaders/light.* tools/v3dglslc/test/shaders/skin.* \
	    tools/v3dglslc/test/shaders/state.* tools/v3dglslc/test/shaders/tex.* \
	    tools/v3dglslc/test/shaders/es3.* tools/v3dglslc/test/shaders/es3tex.* tools/v3dglslc/test/shaders/es3uni.* \
	    tools/v3dglslc/test/shaders/es3flat.* tools/v3dglslc/test/shaders/es3block.* \
	    tools/v3dglslc/test/shaders/es3size.* tools/v3dglslc/test/shaders/es3vid.* \
	    tools/v3dglslc/test/shaders/es3out.* tools/v3dglslc/test/shaders/es3wide.* \
	    tools/v3dglslc/test/shaders/es3layer.* tools/v3dglslc/test/shaders/es3vol.* \
	    tools/v3dglslc/test/shaders/es3inst.* tools/v3dglslc/test/shaders/es3int.* \
	    tools/v3dglslc/test/shaders/es3utex.* tools/v3dglslc/test/shaders/es3itex.* \
	    tools/v3dglslc/test/shaders/es3rt.* tools/v3dglslc/test/shaders/es3xfb.* tools/v3dglslc/test/shaders/es3tfub.* \
	    tools/v3dglslc/test/shaders/es31cs.comp tools/v3dglslc/test/shaders/es31oob.comp tools/v3dglslc/test/shaders/es31ac.comp tools/v3dglslc/test/shaders/es31img.comp tools/v3dglslc/test/shaders/es31tex32.comp tools/v3dglslc/test/shaders/es31xchg.comp tools/v3dglslc/test/shaders/es31aoa.comp tools/v3dglslc/test/shaders/es31gpu.comp tools/v3dglslc/test/shaders/es31di.* tools/v3dglslc/test/shaders/es31frag.* tools/v3dglslc/test/shaders/es31loc.* tools/v3dglslc/test/shaders/es31ms.* tools/v3dglslc/test/shaders/es32* $(B)/v3dp/src/
	cd $(B)/v3dp/src && ../emit && for v in *.vert; do \
	    $(V3DGLSLC) -o .. $$([ -f $${v%.vert}.link ] && echo -b $${v%.vert}.link) $$v \
	        $$([ -f $${v%.vert}.geom ] && echo $${v%.vert}.geom) $${v%.vert}.frag || exit 1; done && \
	    for c in *.comp; do $(V3DGLSLC) -o .. $$c || exit 1; done && \
	    $(PYTHON) "$(CURDIR)/tools/v3dp_tests/separable_gs.py" $(V3DGLSLC) . ..
	$(PYTHON) v3dp/v3dp_hashname.py $(B)/v3dp/*.v3dp $$(ls $(B)/v3dp/*.v3dw 2>/dev/null)
	touch $@

# ---- host check of ogles3/variant_key.c (the draw-time variants' keys)
# against the keys Mesa computed for the same states: the host compiler's
# .v3dp, .v3dw and (-a) .v3da files of the test programs.
VKEY_PROGS := es3 es3block es3flat es3inst es3int es3itex es3layer es3out es3rt es3size es3tex es3uni es3utex es3vid es3vol es3wide es3old light mrt skin state tex
.PHONY: variant-key-test
variant-key-test:
	@mkdir -p $(B)/host/vkey/src
	gcc -O2 -Wall -Wextra -DVARIANT_KEY_HOST_TEST -Iogles3 tools/variant_key_test/variant_key_test.c \
	    ogles3/variant_key.c -o $(B)/host/variant_key_test
	cd $(B)/host/vkey && rm -f *.v3dp *.v3dw *.v3da && \
	    for n in $(VKEY_PROGS); do sed 's/\r$$//' "$(CURDIR)/tools/v3dglslc/test/shaders/$$n.vert" > src/$$n.vert; \
	        sed 's/\r$$//' "$(CURDIR)/tools/v3dglslc/test/shaders/$$n.frag" > src/$$n.frag; \
	        $(V3DGLSLC) -o . src/$$n.vert src/$$n.frag > /dev/null 2>&1 || exit 1; \
	        $(V3DGLSLC) -a -o . src/$$n.vert src/$$n.frag > /dev/null 2>&1 || exit 1; done
	$(B)/host/variant_key_test $(B)/host/vkey $(foreach n,$(VKEY_PROGS),$(n)-$(n))

# ---- host check of ogles3/blake3.c against Mesa's BLAKE3
MESA ?= $(HOME)/mesa-build/mesa
MESA_SRC ?= $(MESA)/src
.PHONY: blake3-test
blake3-test:
	@mkdir -p $(B)/host
	gcc -O2 -DBLAKE3_HOST_TEST -DBLAKE3_NO_SSE2 -DBLAKE3_NO_SSE41 -DBLAKE3_NO_AVX2 \
	    -DBLAKE3_NO_AVX512 -DBLAKE3_USE_NEON=0 -Iogles3 -I$(MESA_SRC) -I$(MESA_SRC)/util/blake3 \
	    tools/blake3_test/blake3_test.c ogles3/blake3.c $(MESA_SRC)/util/blake3/blake3.c \
	    $(MESA_SRC)/util/blake3/blake3_dispatch.c $(MESA_SRC)/util/blake3/blake3_portable.c \
	    -o $(B)/host/blake3_test
	$(B)/host/blake3_test

# ---- commands
$(B)/cmd/OGLES3Log: cmd/OGLES3Log.c $(B)/libogles3.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< -L$(B) -logles3 -o $@

# The Pi's temperature, throttling and clocks (the test station; no library)
$(B)/cmd/pistat: cmd/pistat.c v3dcore/hw/devicetree_protos.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Iv3dcore/include -Iv3dcore/hw $< -o $@

clean:
	rm -rf $(B)
