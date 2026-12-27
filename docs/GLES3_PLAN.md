# OpenGL ES 3.0 and 3.1 on ogles2.library

**Draws of a scene of many meshes (2026-12-16; not released yet; the port measured 14% less m68k time a frame, below).** A report from a game port (A1200, library
1.1, its game logic on another ARM core; 385 `glDrawElements`, 390 `glBindVertexArray` and 429 program or uniform changes a frame,
22 ms of m68k time): 33 us a draw, 15 us for the same draw again. Found by reading the code, then measured with three new
`drawbench` tests (`glBindVertexArray`; `scene_vao_per_draw`: 400 static meshes of 60 to 480 indices, each with a vertex array object, a uniform
and a draw; `scene_index_updates`: also 8 bytes of indices changed by `glBufferSubData` before every 8th draw):
- **The index ranges** had 16 slots: in such a frame nearly every draw scanned its indices again (22 to 25 ns an index), and
  any change of the element buffer dropped all of its ranges. Now 512 sets of 4 (`range_find`, `draw.c`; 64 KB a context from
  its first draw from an element buffer), and an element buffer keeps the data serial of each 256 bytes' last change
  (`changed`, `buffer.c`; 1/64 of its size more memory), so only the ranges a change touches are scanned again. 64 blocks a
  buffer, tried first, were too coarse (50 small updates a frame touched all of them).
- **A vertex array object's arrays are used in place** (`ctx->array` is a pointer now, object 0's `ctx->array0`): a bind copied
  3.7 KB out and in, and pushed it through the cache. Loops over the arrays read the pointer once (reading it at each
  array made the streaming mix 5% slower).

ns a call, before / after, 3 s a test, the two libraries in turn: `scene_vao_per_draw` 15,200 / **9,450**, `scene_index_updates` 15,460 /
**11,310**, `frame_mix_per_draw` 21,250 / 21,440, `draw_same` 5,750 / 5,900 (2.5% slower), `draw_blend_toggled` 8,070 / 8,180,
`draw_client_arrays` the same; whole runs of 0.7 s a test: `glBindVertexArray` 840 / 200, `draw_static_meshes` 8,690 / 6,610,
`draw_matrix_pointers` 14,870 / 13,120. Not explained: the report's bind (5.9 us) and its repeated draw (15 us) are several times
drawbench's; its own numbers with this library and `ENV:OGLES3/Probe` P would tell.
Tested: `m8_draw` has six checks more ("index ranges": each way to change indices; five fail in a library that keeps the
ranges too long), `m8-5` 408 passed, none failed; `m8-1` 1,105 passed and 7 failed, `m8-4` 14 and 2, the same ones as in
November (they expect a 3.0-only build). dEQP-GLES3 `buffer`, `draw`, `vertex_arrays`,
`vertex_array_objects`, `default_vertex_array_object`, `instanced`, `primitive_restart` and `lifetime`, and dEQP-GLES31
`vertex_attribute_binding`, `draw_base_vertex` and `draw_indirect`, each whole: 2,989 passed, 18 not supported, none failed.
**Games, 1.0.4-beta1's library against the test build below, in turn (2026-12-16): no difference, and none drawn wrong.** Quake III
(build 299, demo `four`, 640x480, three runs each) 111.4, 111.3, 111.1 / 111.8, 111.6, 111.2 fps, the screenshots after 400 frames
the same in every pixel. Doom 3 (the ogles3 build of November, `timeDemo demo1`, 1280x720 Low, no shadows) 31.2, 31.0, 31.6, 31.0, 31.2 /
31.4, 30.6, 30.5, 31.8 fps: the runs' own spread; the screenshots 600 frames in differ as two runs of the same library do. Neither is
the scene of the report: Quake III streams its vertices and indices, and Doom 3 draws with `glDrawRangeElements`, which never
scanned them. Not run: the demos.
**Test build for the port (2026-12-16):** commit `2ba5bb7` built as the library 1.4 (16.12.2026), the source still 1.3 (an installed
1.3 would win over another 1.3): `ogles3-1.4-test-20261216.lha` (the library, `drawbench`, a ReadMe with what to measure) in
`tests/a1200/out/testbuild/`, not in git. The next release's library must be newer than 1.4. Installed and run on the A1200 by its ReadMe;
`m8-5`'s `m8_es31` 105 and `m8_draw` 303 checks passed with it. **Reboot before measuring:** after hours of tests every build was up to
25% slower in `frame_mix_per_draw` (21 -> 25 to 27 us) and 1.4 seemed slower than 1.3; after a reboot both 21.1.
**The port's results with the test build (2026-12-17, its report and probe log in `C:\- CPP\shay\`, not in git):** the same
scripted race (5,196 frames), m68k time to replay a frame 16.9 ms mean (p95 23.3) with 1.1, **14.4 (20.0) with 1.4: 2.4 ms
less (-14%)**, screenshots byte-identical. Its 5.9 us `glBindVertexArray` was its measuring: with a VNC client connected
and/or after hours of uptime; fresh, 0.94 (1.1) / 0.27 (1.4), as ours (so a VNC client is one cause to rule out in our
own drift above). Its drawbench, 1.1 / 1.4: `draw_static_meshes` 11.4 / 9.3, `scene_vao_per_draw` ~17 / 11.6, but
`draw_same` 7.8 / **8.2** and `frame_mix` 519 / **504 fps** (our 2.5% and 1% slower, there 5% and 3%: to look at).
With its game logic busy on the other ARM core every test 6-10% slower (the bus, not ours to change). Probe P over the
race: 409 draws a frame, 8,766 us in them (21.4 us a draw, the probe's 9 clock reads included): 0 index scans; per draw
uniforms 4.2 us (87 stream words), binning list 3.5, vertex data 3.3 (2.9 static buffers' arrays), checks 3.2, indices 1.9
(131, copied and rebased into each job), textures 1.8, shaders 1.6, record 1.5. Also from the log: 3.3 jobs a frame
(a 512x512 framebuffer object drawn between two parts of the default framebuffer's: "kept across a mid-frame flush"), each
flush about 263 us of CPU (92 list, 121 cache clean, 50 after); "application window", not all of its screen, so each
swap copies the picture (`ClipBlit`, 1,355 us a frame). Not retested: their freeze with many small index updates.
**Written 2026-12-17, not yet run on the A1200 (amigentd not answering):** (1) and (2) below. (1)
`indices_in_place` (`draw.c`) and `ogles2_buffer_index_gpu` (`buffer.c`): an element buffer's GPU form, its blocks
changed since brought up to date at the next draw, the whole after `glBufferData` or another index size; while a job
not yet rendered reads it, the draw copies as before. INDEX_BUFFER_SETUP gets the form's start, INDEXED_PRIM_LIST's
index offset the indices' byte offset (Mesa's `v3dx_draw.c`); probe P counts the draws ("indices read where they
lie"). (2) each GPU copy has a generation (`struct OGLES3CopyTag` at its start); an array keeps its copy while
generation and data serial agree, marking it read by each job. `m8_draw`'s `test_in_place` (ten checks), and
three broken builds to prove them (`ogles3.brkA` to `C` in `tests/a1200/out/`). **Found while at it:** `gpu_elements`
passes the base vertex as INDEXED_PRIM_LIST's index offset, which is a byte offset into the index buffer (Mesa sends
the base vertex in BASE_VERTEX_BASE_INSTANCE): GPU-written 32-bit indices with a base vertex other than 0 would be
read from the wrong place. **Fixed 2026-12-21** (below, "The base vertex of GPU-written indices").
**Run on the A1200 (2026-12-17):** `m8-5` **420 passed, none failed** (`test_in_place`'s twelve: the ten above, an
element buffer changed between two draws of a frame and then drawn the next frame, and one written through a mapping).
Broken builds (`ogles3.brkA` to `D` in `tests/a1200/out/`): 11 failed (A: arrays not moved back), 1 (B: dynamic and
client arrays moved too: undetectable by drawing, the moved-back copy reads the same vertices; only the instanced check),
6 (C: stale copy and form used), 4 (D: the form brought up to date while a job reads it; the mapping check cannot fail
that way: unmapping marks the whole buffer changed). **drawbench, how to measure:** (a) placement alone moves tests by
up to 8% (the committed source with 512 bytes of unexecuted padding in `draw.c`), so each build is measured at three
paddings (0, 160, 320 bytes; `/tmp/padb.sh`-style copies) and averaged; (b) the station drifts slower over hours (the
same build 15% apart in one afternoon), so a reboot first and the order HEAD, new, new, HEAD, HEAD, new; (c) a change's
own cost from one binary run twice: probe letter **`I`** (`ENV:OGLES3/Probe`, `OGLES3_PROBE_NO_INPLACE`) copies the
indices as before. The first comparisons' 12-19% on the state-change tests were (a) and (b): with `I` they moved
under 1.5%. **Found with (c):** reading in place cost a repeated draw 10% and the draws after a mid-frame index change
8% (a loop over the arrays and a call into `buffer.c` each draw, the failed tries repeated): now the arrays' test is
`draw_arrays`' own attribute counters (`n_a_hit`, `n_a_stream`, `n_a_client` unmoved), the form's check inline (its
address, serial, size and last job moved into `struct OGLES3BufferHead`; `glMap*` clears its serial), and a form found
in use and stale is marked (`idx_busy`) so that job's later draws copy at once. With `I` against without, one binary:
`draw_static_indexed` -1.7%, `scene_index_updates` -1.7%, `draw_static_meshes` **-8.4%**, `scene_vao_per_draw`
**-10%**, the rest within 1.5%. **Against HEAD (`2ba5bb7`), rebooted, three paddings each:** `scene_vao_per_draw` 9.09
-> 7.41 us (**-18.5%**), `draw_static_meshes` -6.5%, `scene_index_updates` -1.3%, but the draws that take neither new
path about **+2%** (`draw_same` +1.9, `draw_client_arrays` +1.6, the state-change tests +0.6 to +2.3,
`draw_texture_switched` +4.3, `frame_mix_per_draw` +1.9) and `draw_static_indexed` +3.3: `draw_arrays` spills more
(738 -> 784 stack-frame references, 8 bytes more frame), from both changes (747 with every in-place line taken out
again: the rest is `copy_array`'s tag check). Tried and dropped: the in-place tests moved out of `draw_arrays` (779
references): at two of three paddings `frame_mix_per_draw` 25.1 us against 21.4 (placement). The station stopped
answering twice today (once before any run of ours, once in a run of the committed code padded); not known why.
**Test build 1.5 for the port (2026-12-17):** commit `03bccf8` built as the library 1.5 (17.12.2026) in an export
(the source still 1.3): `ogles3-1.5-test-20261217.lha` in `tests/a1200/out/testbuild/`, not in git: the library,
`drawbench` (unchanged since 1.4) and a ReadMe asking for the race 1.4 against 1.5 and with and without probe `I`, a
probe P log (its "indices read where they lie"), `drawbench` and the freeze. Its library is `ogles3.nj`'s code (the
measured build above). The next release's library must be newer than 1.5. Installed on the A1200 (`Version`: 1.5);
the station then stopped answering during `m8-5` with it (the third time today, the first before any run of ours), and
the copy in `LIBS:` was lost with it. After a power cycle, installed again: `m8-5` 420 PASS, 0 FAIL with the library
1.5 (its log: "ogles3.library 1.5 init"; `results/ogles2-m8-5-20261217-201219`).
**`draw_same` and `draw_static_indexed` (2026-12-17, evening; (a) committed 2026-12-18, (b) set aside):** probe P
over both (1.5): per draw 1.26 us checks, 0.61 shaders, 0.92 textures, 0.83 uniforms, 1.12 vertex data, 0.79 record,
0.40 / 0.26 indices, 0.96 binning list, the probe's own reads about 1.5 us of the 7.6; every stage made again for a
draw the same as the last. Written: (a) a draw's time summed only with probe `W` (new) or `P` (`draw_clock_start`,
`draw_clock_end`; the log's "us in them" says so without them); (b) the fragment shader's uniform stream reused
(`fragment_uniforms`, out of line; v3dp.c's `fs_keyed`: constants, uniforms, state values, blend colour and TMU words
only): while the variant, control list, context and constant buffer version are the same, its other words made
again and compared with the stream itself; after a draw of the control list found it changed, none tried again in
it (`fs_miss_gen`); probe `R` (new) writes it at each draw; probe P counts the reuses. `m8_draw`'s `test_reuse`
(eight checks: the same draw three times, then a uniform, the texture, a texture parameter, its image, a sampler,
the array or the viewport changed before a third draw): `m8-5` 428 passed with it; broken builds failed 4 (texture
words not compared) and 6 (constant buffer version not compared). **Measured (rebooted, drawbench `ONLY=3`):** one
binary with and without the letters: the clock reads cost 3-6% of a simple draw (`W`); the stream's reuse saved
`draw_same` 8%, state-change draws 5-6%, others within 1% (`R`). **Against 1.5 (`ogles3.nj*`), three paddings, ABBA:
`draw_same` -1.3%, `draw_static_indexed` -0.5%, but `scene_vao_per_draw` +3.6%, `scene_index_updates` +3.1%,
`frame_mix` -1.3% fps:** the gains do not survive a build of their own; not for the port as it is. **Learnt on the
way:** each word kept or compared costs on Emu68 (a key of 40 stores beside the stream: texture switches 6% slower);
anything added to `draw_arrays` costs every draw (inlined, `fragment_uniforms` slowed the vertex stage 0.15 us);
fields inserted into `OGLES3Context` moved later fields' alignment by 2 (the 68k ABI aligns longs to 2) and cost a
few per cent: new fields go last; with `shader_record_body` in a third function GCC stopped inlining `attr_record`
(three calls a draw). **Tried and dropped:** the shader record reused (`same_record` against the last record's own
attribute records, only after both streams were reused): out of line its call cost what it saved (record stage 0.76
us against 0.77-0.79). The station stopped answering twice more in these runs (once with the clock-only build).
**The PC sampler on `scene_vao_per_draw` (2026-12-17, late; 1.5 `nj0` against the build above, A B B A, 4 s each,
`tools/perf/libprof.py`, `cmpprof.py --per`), us a draw:** the clock reads saved 0.29 (`ogles2_clock_us` 0.29 -> 0.00);
`fragment_uniforms` with `write_uniforms` 0.89 -> 0.89 in one build, 0.92 -> 1.07 in the next (the scene's streams
never match: its tests and call); but unchanged functions moved as much: `arrays_ok` 1.06 -> 1.33 in one build and
1.26 -> 1.04 in the next, `set_uniform` +0.20 / +0.05, `draw_arrays` -0.06 / +0.52, `glBindVertexArray` +0.05 /
+0.15 (the sampler counts at translated blocks' starts: where the code lies moves them). The library's time a draw
19.84 -> 19.95 and 20.03 -> 21.02. So the scenes' 3% is not in the new code's work but in where everything lies; the
changes' own worth, measured in one binary: the clock reads 0.29 us a draw, the stream's reuse 0.14 us a repeated
draw and 0 to 0.15 us more a scene's draw. Also found: with the time's sum inline, GCC grew `draw_elements` (now
`draw_clock_add`, out of line). **Decided (2026-12-18):** (a) committed alone (`ogles3.c0`: `m8-5` 428 PASS, 0 FAIL,
`results/ogles2-m8-5-20261218-115205`; drawbench with `W` 2-8% slower a draw than without, its clock reads);
`test_reuse` kept in `m8_draw`; (b) set aside as `tests/a1200/out/fragment-reuse-20261217.patch` (not in git; the
whole change against `cef26f9`, (a) included), to be tried by the user.
**The port's report on the test build 1.5 (2026-12-18; their A1200, PiStorm32, Pi 4, the game's logic on a second ARM
core):** their scripted race (5196 frames, 428 draws a frame) 16.0 -> 14.9 ms of 68k time a frame (p95 21.9 -> 20.3),
images byte-identical; with probe `I` back at 1.4's figures: the gain is the indices read in place (90 of 100 draws;
the others likely their `GL_STREAM_DRAW` ring: 27 stream copies a 100 draws). Probe P, per draw (465 a frame, the
probe's reads included): uniforms 4.1 us (87 words), binning list 3.3, checks 3.3, vertex data 3.2, textures 1.8,
shaders 1.5, record 1.5, indices 0.4 (1.9 with 1.4). 21365 jobs for 6513 swaps: 3.3 jobs a frame, each flush about
260 us of CPU (the framebuffer object, 512x512, not yet drawn before the default framebuffer's first draw). Their
drawbench is about 35% slower than ours with the same library on every test (`draw_same` 8.3 against 5.9 us,
`scene_vao_per_draw` 9.7 against 7.2, `frame_mix` 499 against 660 fps; ours rebooted, two runs,
`results/ogles2-drawbench-20261218-*`): our station's Pi 4 runs a faster firmware (the user); their 1.4 -> 1.5 differences there
(-16% to +7%, one run each) within placement's spread. The freeze with many small index updates not retried.
**The fragment stream's reuse with the version 1.6 (2026-12-18):** built as a test (HEAD and the patch, `ogles3.t16`),
`m8-5` 428 PASS; drawbench rebooted, 1.5 1.6 1.6 1.5: slower than 1.5 on every draw test (`draw_same` +3.6%,
`scene_vao_per_draw` +7.6%, `draw_texture_switched` +6.7%), with `R` in the same binary only 2-4% back on repeated
draws: not sent (the user). **Test build 1.6 for the port (2026-12-18; first built from `724d7a4`, not sent; then from
`1985c46` with the library's init line giving the date and release name, `library.c`):**
`tests/a1200/out/testbuild/ogles3-1.6-test-20261218.lha` (not in git; `OGLES3_LIB_REVISION` 6, date 18.12.2026,
release "1.6 test" set only in the build's copy, the user's choice; drawbench the same binary as 1.5's), with a ReadMe
(the race 1.5 against 1.6 in 1.5 1.6 1.6 1.5, the freeze, the framebuffer object tip: 3.3 jobs a frame) and
`Summary.html` for the port (what 1.4, 1.5 and 1.6 changed and gave, what was tried and dropped, why little is left in
the draw path: the GPU's own input, Emu68's cost a memory access, every draw pays for added checks, placement's spread
above what is left; open: the uniform stream's cost a word; and what helps on their side). On our A1200: `m8-5` 428
PASS (`results/ogles2-m8-5-20261218-130158`, "ogles3.library 1.6 init (18.12.2026, release 1.6 test)"); drawbench
rebooted, 1.5 1.6 1.6 1.5: `glBufferSubData_960B` -31%, `glBufferData_960B` -24%, `draw_same` -4.0%,
`draw_texture_switched` -2.9%, `scene_vao_per_draw` +2.6%, `scene_index_updates` +1.0%, `frame_mix` +2.0% fps. `LIBS:`
on the station holds 1.6.
**The port's report on the test build 1.6 (2026-12-18, `C:\- CPP\shay\3`):** the race, rebooted, 1.5 1.6 1.6 (the
second 1.5 froze): 14.63, 14.66, 14.62 ms of 68k time a frame, images byte-identical: no difference (the race's
uploads are few). Their drawbench, 1.5 / 1.6: `glBufferSubData_960B` -29%, `glBufferData_960B` -19% (ours -31%, -24%),
the draw tests -3% to -8%, `draw_then_depth_clear` +6%, `frame_mix` +2%. **A freeze** of the whole A1200 (no ping, a
manual reset) halfway through the race with 1.5, no probe; one the day before with 1.1 and probe P: not tied to a
release, cause unknown, no log (ours in dEQP, above, are as unexplained). **The framebuffer object tip, with 1.1:** the
screen's clear held back to its first draw and an off-screen target's clear skipped while it is clean: 19.00 / 18.66
-> 17.65 / 17.56 ms (B A A B), about 1.2 ms a frame, where they expected 0.5 (two jobs at the 260 us we gave). **Why
more:** the 260 us was the flush's CPU work alone; their 1.5 probe log has 1,163 us **waiting for the render** a job.
In an application window a flush of the default framebuffer is never left running (`may_defer`: only a framebuffer
object's job, an own screen's or a window that is all of its screen): their early screen clear was a job the 68k
waited for (the screen's colour, depth and stencil stored), and the next one loaded them back. **What is left for
them, no library change:** that window mode, which defers the default framebuffer's renders too (the GPU renders
while the 68k builds the next frame) and drops the swap's copy (`ClipBlit`, 1,355 us a frame in their log).
**The port's request of 2026-12-21 (`C:\- CPP\shay\4`; not released yet):** with beta2 and a kernel of their own (Emu68,
RGB2RTG 0.92) their race takes 9.9 ms of 68k time a frame. For 60 fps they draw frame N into one of two framebuffer
objects in one context and show frame N-1 from a second context of the same task sharing objects (`ChangeScreenBuffer`
takes 25.4 ms on their "VideoCore 1.17 for RGB2RTG", so no screen buffers): drawing into an object cost about 1.9 ms a
frame, the share group's semaphore 1.1 ms. Their patch (`o3_mod.patch`, froze their A1200, built with another GCC) was
an illustration only. **(1) A complete object's check kept** (`fbo.c`): `ogles2_fb_ready` ran `ogles2_fb_update` and
`status_of` at every draw into an object; now a change count (`fb_gen`: any framebuffer's attachments, draw buffers or
default size, a renderbuffer's storage, an attachment released, the image of a texture attached anywhere, `fbo_refs` in
`texture.c`), the object's `complete_gen` and the context's `fb_made` keep both while nothing changed; a rebinding
redoes only `ogles2_fb_update`. **(2) `OGLES3_CCT_PISTORM_SHARE_ONE_TASK`** (BOOL, `aglCreateContext2`): a share group
whose every member was created with TRUE by one task takes no semaphore (`share.c`'s `set_locks`); a member without it
or another task's puts it back; a swap, `glFlush` or `glFinish` of such a member from another task is logged once and
puts it back from then on (`ogles2_share_task_check`, about once a frame a context; not at each draw, below). Header,
`ogles3.doc`. Tests:
`m5_fbo` "kept" (an attached texture made LUMINANCE, a renderbuffer's storage changed, another object bound meanwhile:
each next draw GL_INVALID_FRAMEBUFFER_OPERATION), `m6_share` twice (without, then with the tag), `m6_tasks` "promise"
(a child task draws with a tagged group and flushes: logged, the group right after); drawbench `fbo_draw_same`,
`fbo_scene_vao_per_draw`, `share_draw_same`, `share1_draw_same`. On the A1200, a fresh library each run (the log's
init line its first), the final build: `m5-1` 293 PASS with both log lines ("no semaphore", "not the one ... named"),
`m8-5` 428 PASS, dEQP `fbo` GLES2 705 (4 quality warnings), GLES3 2,025 and 44 not supported (6 warnings), GLES31 110
and 8 not supported, none failed (`results/ogles2-*-20261221-2020*` to `-2040*`). Drawbench rebooted, HEAD (`h0`)
against it (`k0`), A B B A: `fbo_draw_same` 8.95 -> 5.94 us (-34%), `fbo_scene_vao_per_draw` 9.64 -> 6.93 (-28%), as a
draw into the default framebuffer now; `share_draw_same` 6.16 against `share1_draw_same` 5.59 us (the semaphore about
0.5 us a call, the tag leaves none); the other draw tests -2.9% to +3.5%, both ways (about +1%, single runs' outliers).
**Why the first build's draws were 1-4% slower (found 2026-12-21):** the task check was then at each draw, in
`draw_instances` and `draw_elements`: two instructions, but `draw_elements` grew past GCC's inlining limit, so
`glDrawElements` became a 72-byte stub calling it (3,906 bytes with it inlined; `gs_stage`, `indirect_packets` and
`indices_in_place` inlined otherwise too). Shown with 14 rebooted runs: HEAD and that build each with 0, 160 and 320
bytes before `draw.c`'s code (`padb.sh`): HEAD's spread under 2%, the build +1.1% to +3.6% at every padding; without the
two lines it was 1.4-2.8% faster than HEAD, its `draw.o` HEAD's to the function. Now `draw.c` is HEAD's (`nm`: every
function the same size). **Lesson:** a line added to the draw path can cost a call a draw through inlining; compare
`draw.c`'s functions with HEAD's before measuring (`tools/perf/funcsizes.sh`). **Test build 1.7 for the port (2026-12-21, first from `2f97b56`; rebuilt from `778ab4f` with the faster
float uniforms and the base vertex fix, the ReadMe with both: `m5-1` 293 PASS, `m8-5` 431 PASS with it in `LIBS:`,
`results/ogles2-m8-5-20261221-235327`; the figures below are the first build's):**
`tests/a1200/out/testbuild/ogles3-1.7-test-20261221.lha` (not in git; `OGLES3_LIB_REVISION` 7, date 21.12.2026,
release "1.7 test" only in the build's copy), with `bin/drawbench`, `include/libraries/ogles3.h` (the tag) and a ReadMe:
the two changes, the tag's value (0xCF4C1009), their table again (beta2 1.7 1.7 beta2), the whole frame's time from the
log, and an order to try: the game context's frame N drawn but not flushed, then the other context's frame N-1 and swap,
then `glFlush` (`take_gpu` finishes another context's render left running before a submission: their order makes the
swap wait for frame N). On our A1200, installed in `LIBS:`: `m5-1` 293 PASS (the tag's log lines), `m8-5` 428 PASS
("1.7 init (21.12.2026, release 1.7 test)"), drawbench `fbo_draw_same` 5.90, `share1_draw_same` 5.60 us. `LIBS:` on the
station holds 1.7. **Trap:** a dEQP run
broken off on the Amiga left the library open: the next runs used the old one in memory (its log's numbering did not
start at 1; "tag ... not supported yet"); a reboot before checking a build.
**The port's report on the test build 1.7 (2026-12-22, `C:\- CPP\shay\5`; the rebuilt one: its drawbench has
`draw_lit_matrix`):** the race's short stretch (2,200 frames, about 294 draws each), rebooted, two framebuffer objects and the
second context, beta2 1.7 1.7 beta2, both contexts with the tag in 1.7: the frame's commands 11.05 / 11.21 -> 7.82 / 7.87 ms of
68k time (-3.3 ms, -30%), with the swap 13.96 / 14.14 -> 10.98 / 11.12 ms (-21%), the whole frame 15.15 / 15.32 -> 13.29 /
13.46 ms (-12%), frames over 16.7 ms 27 / 33 -> 5 / 5. The commands cost what they do in the window with one context (7.83): both
costs of the request are gone. 1.7's other modes, with the swap: window 14.75 ms (163 frames over), a second context unused 14.81
(175), one object and `glFinish` 14.53 (129). Screenshots the same in every bit, beta2 and 1.7, each mode; "no semaphore" in the
log; no freeze reported. The whole race at 60 fps with sound (10,800 frames, about 456 draws): 11.99 ms with the swap, 95% within
16.19, 347 frames over 16.7 ms (3.2%), 16,971 us a swap (58.9 fps); beta2's 2,989 over was without the two objects, so not the
library alone. Their drawbench is within -10% and +10% of ours (`glUniformMatrix4fv` 470 ns, `share1_draw_same` 5.99 us). They
have the frame N-1 first, `glFlush` of N last order already. **Left, by their account:** their game logic on the other ARM core.
On our side about 3.2 ms a frame outside the commands, 1.2 of it the swap's copy into the window (`ClipBlit`); not asked for. **What
they wait for:** a release with 1.7's changes; beta2 is back in their `LIBS:` until then. **The next
release's numbers (the user's decision, 2026-12-22): release 1.1, library 1.3**, one 0.1 step over `gles3`'s release 1.0 for all of
`es32`'s work, whatever numbers the test builds (1.4 to 1.8) and betas had; this replaces "must be newer than" 1.4 and 1.5 above. The library's
1.3 is one over the stable 1.0.3's 1.2 (1.1 would lose to an installed 1.2, and `OGLES3OpenVersion(1, 2)` would refuse it).
Known and accepted: an installed beta's 1.3 wins over a game's own 1.3 (`OGLES3Open`) and does not know the tag;
an installed test build (1.4 to 1.8) wins too; `Install-ogles3` replaces either (it deletes the installed one first).
**The port's request on new textures (2026-12-22, `C:\- CPP\shay\5\ogles3_request_texprep.md`; built, goes into
release 1.1 by the user's decision, not released yet):** two to four times a race a model with new textures appears, loaded about 8 s before; the first draws with them cost 23.5 ms
(31 draws, 0.76 ms each) and 16.5 ms (28), a large texture about 2 ms, in frames of 35-43 ms; a new VAO's first draw 0.04 ms (7-9 ms
for 200). BC1-BC3 and RGBA8, 2D and cube, all levels. They ask for the GPU copy before the first draw: a call of their own for each
texture (preferred), or an option to make it at the upload. **Their reading is right:** `set_level` leaves the GPU copy to the first
use (`texture_state_build` -> `upload_all`; on purpose: made at each level, Quake III's load took twice as long). **Measured** with
`tests/perf/texfirst.c` (package `texfirst`; us a texture with all its levels: load, copy made early, first and second draw):
what made the copy dear was (a) three `AllocMem`s and a `FreeMem` a texture (level 0 alone, the whole chain, the records), level 0 and the
chain both cleared and level 0's zeros copied, and (b) BC's 8 and 16 byte blocks on the general tiling path. **With the system's
free list in 10,000 pieces each texture cost 2.7 ms more, whatever its size** (exec walks the whole list for a block from the
top, MEMF_REVERSE). **Now** `upload_all` lays out first (`v3d_texture_layout_blocks_wh`) and takes one block (`copy_memory`), the records
at its end, cleared only when a level is not stored; `v3d_store_uif_blocks_wide` stores 8 and 16 byte blocks a UIF block
at a time (checked against the general path at the first store, as the 2 and 4 byte ones). First draw, 1.7 / now, rebooted, one run
each (a first pair without a reboot between agreed within 17%):

| us | 128 | 256 | 512 | 1024 | 128 in 10,000 pieces |
|---|---|---|---|---|---|
| BC1 | 96 / 62 | 184 / 90 | 1,120 / 237 | 4,393 / 835 | 2,842 / 1,016 |
| BC3 | 113 / 57 | 326 / 146 | 2,376 / 472 | 8,375 / 1,383 | 2,890 / 1,084 |
| RGBA8 | 363 / 152 | 1,400 / 570 | 4,129 / 1,091 | 12,423 / 2,674 | 3,209 / 1,118 |

**`OGLES3_CCT_PISTORM_PREPARE_TEXTURE`** (ULONG, a texture's name; `aglSetParams2` only; 0xCF4C100A; the user's yes): the copy made now
(`ogles2_texture_prepare`): the first draw then 8 to 17 us, a later one 5 to 12. No new library entry; 1.7 and earlier ignore it (a
line in the log each, run with 1.7). The log at a context's end counts the copies made at a draw and before it. Header, `ogles3.doc`.
**Their own try** (level 0's first block given again after the load, which made their frame 525 ms) works here: 15 to 27 us with
1.7, 9 to 17 now. Why it was slower for them is not known; a guess is a free list in many more pieces than ours (their 227 ms
for 31 draws would be such walks). If so the tag's time moves to the quiet frames but does not vanish: one walk is left, a third of the time.
VAOs, not changed: a new mesh's first draw scans the indices for their range (22-25 ns each); `glDrawRangeElements` with the real range
skips it.
**Tested on the A1200 (2026-12-22):** `m8_draw`'s `test_prepare` (BC1 to BC3 and RGBA8, every block of three levels, made at the
draw and prepared; changed after the preparing; a base level view; bad names): `m8-5` 441 PASS (`-174439`), `m7-2` (S3TC pictures) 66 PASS. dEQP with
the final library, none newly failed: GLES31 `texture` 2,048 and 521 not supported, GLES2 `texture` 783 with its 24 known failures (the
same cases as on 19 November), GLES3 `fbo` 2,025, 44 not supported, 6 quality warnings, GLES3 `texture` 5,831 and 64 not supported,
GLES31 `copy_image` whole (12,395 cases in five lists, 3 h 35 min): 11,219 and 1,176 not supported, as in November
(`results/ogles2-m8-3c-20261222-195302` to `-225459`). **Draws cost what they did:** the first pair against 1.7 (A B B A) had the draws +1% (up to +3.5%)
and `glBindTexture` +5.8%; at six placements (0 to 400 bytes before `draw.c`'s code), rebooted, one run each, the 19 draw tests are
-0.3% on average (-1.9% to +1.3%), `glBindTexture` -2.9%, `scene_vao_per_draw` 6.84 / 6.76 us. HEAD alone moves by up to 8% between
placements in a draw test, 14% in `glBindTexture`. **Trap:** three placements were too few: `scene_vao_per_draw` was
slower at all three (+1.7%) and faster over six. Restoring the texture structure's old field offsets (three words of padding) gained nothing: not
done.
The control: HEAD with unused filler of the change's size at the end of the same six files (the code behind them at the same addresses as
the change's): -0.2% on average, and `scene_vao_per_draw` +2.9% at the same three placements. So it was placement. Padding before `draw.c` alone does
not show this: it moves all the code behind it together.
**Test build 1.8 for the port (2026-12-22, from `32282d7`):** `tests/a1200/out/testbuild/ogles3-1.8-test-20261222.lha` (not in git;
`OGLES3_LIB_REVISION` 8, date 22.12.2026, release "1.8 test" only in the build's copy; the release stays 1.1, library 1.3), with
`bin/texfirst`, the header and a ReadMe: the tag and when to give it, the first draws 1.7 / 1.8, a guess at their 525 ms,
`glDrawRangeElements` for new meshes, and what to measure (their frames 6097 and 5956 with 1.7, with 1.8 and the game unchanged, with
the tag; how long the tags take; the log's count; screenshots). On our A1200 in `LIBS:`: `m5-1` 293 PASS, `m8-5` 441 PASS
(`results/ogles2-m8-5-20261222-192252`, "1.8 init"). `LIBS:` on the station holds the 1.3 of `32282d7` again (for `copy_image`).
**The port's report on the test build 1.8 (2026-12-23, `C:\- CPP\shay\6`; a whole race a run, 10,800 frames, one run each: a = 1.7,
b = 1.8 with the game unchanged, c = 1.8 with the tag on every texture):** the worst frames, whole, a / b / c: 6097 51.0 / 43.2 / 36.0 ms,
10084 49.9 / 37.3 / 33.1, 5956 43.1 / 38.1 / 33.9, 9905 58.7 / 52.2 / 46.9 (their timer adds 2 to 5 ms to each, the same in all three).
Averages the same; frames over 16.7 ms 669 / 712 / 597 and 1,360 / 1,410 / 1,325 (one run: no more than a hint). The tag: 1,120 and 1,349
textures, 116 and 95 us on average (20 of it their timer), 15 and 9 of 1 ms or more, the longest 2.96 ms; 2 copies left to a draw. So
their free list is not in many pieces as a rule: **the guess about their 525 ms is not confirmed**, nothing more to do there. Screenshots the same in every
bit, no GL error; their `texfirst` as ours (BC3 1024x1024 6,948 -> 1,290 us). **Memory:** 76.9 MB of GPU memory in a, 86.1 in c:
about 400 loaded textures are never drawn and get a copy too. On a Pi limited to 1 GB (10 to 16 MB free in the race) the tag on every texture runs
out of memory (1,731 frames dropped, a file not loaded); without it 1.8 runs normally. They leave it off there. `glDrawRangeElements` gave them 0.2
to 0.4 ms in the frames with the most new meshes: not needed. The library from before 1.7 is back in their `LIBS:` until the release.
**Left in c: 0.2 to 0.5 ms a first draw (6 to 13 ms in those frames)** though its texture is prepared; `texfirst`'s takes 8 to 17 us. Those draws
have new vertex and index buffers too, and that is it (`tests/perf/meshfirst.c`, 2026-12-23): a static buffer's GPU copy was made at its first
draw as a texture's: `ogles2_buffer_copy` converts the whole buffer once for each array (about 3 a draw in their logs),
`index_gpu_now` the indices.
**Fixed (2026-12-23, for release 1.1):** the copies are not cleared before they are written (`v3d_mem_alloc_dirty`), nor
`glBufferData`'s shadow when data are given; 16-bit indices are swapped eight at a time (movem). **And
`OGLES3_CCT_PISTORM_PREPARE_VERTEX_ARRAY`** (0xCF4C100B; `aglSetParams2` only; the user's wish; value: the index type, 0 without indices): the
bound vertex array object's copies made now (`ogles2_arrays_prepare`, `draw.c`; `ogles2_buffer_prepare` and `_prepare_index`,
`buffer.c`). The bound object and not a name, as the indices' form depends on the type they are drawn with. The indices' form is made only when every enabled
array is static (`d->ip`'s condition). **Trap:** a copy that is there keeps its `used_job`: marked with the serial of a job not begun it
would count as unused while an earlier job still reads it. us a mesh (three float arrays, 32 bytes a vertex, 16-bit indices, 300 drawn), before / now:

| vertices | load | first draw | three shorts, 3, 2 instead | prepared: the tag, first draw | a later draw |
|---|---|---|---|---|---|
| 128 | 13 / 8 | 52 / 47 | 59 / 51 | 40, 16 | 11 |
| 1,000 | 61 / 20 | 109 / 67 | 153 / 64 | 52, 17 | 12 |
| 4,000 | 224 / 59 | 351 / 149 | 499 / 159 | 148, 26 | 19 |
| 16,000 | 891 / 214 | 1,148 / 524 | 1,757 / 434 | 402, 44 | 34 |

With the free list in 10,000 pieces a first draw costs 3.4 ms more (a block an array and one for the indices): not changed, the port's list is not so. The log's
line at a context's end counts these copies too ("static buffers: ..."). `n_tex_drawn` no longer counts failed copies (each
draw tried again: the port's 1,443 with no memory left). `m8_draw`'s `test_prepare_mesh`: three layouts and a dynamic one, each index
type and none, made at the draw and prepared, with changes before the first draw, in the job, after a flush, given anew: `m8-5` 450 PASS
(`results/ogles2-m8-5-20261223-125315`).
**The conversions of vertex arrays (2026-12-23, for release 1.1; `ogles3/convert.c`, a file of its own now):** 16-bit elements were swapped by
plain C, a component at a time, bytes copied one by one. Now each element is read and written whole with `movem` and swapped in registers
(`ror.w #8; swap; ror.w #8; swap` for two halves), in hand-written loops of eight elements a pass, then four, then one; half floats become floats with integer
instructions. `tests/perf/convbench.c` (it includes `convert.c`) compares 19,200 conversions of 20 types, strides, odd addresses and 0 to 39 elements
with the loops of `309ba64`, and all 65,536 half floats: the same. ns an element, 32 bytes apart, 1,000 of them, before / now:
two shorts 23.4 / 2.2, three 23.1 / 3.2, four (or half floats) 25.1 / 3.3, one to three bytes 64-77 / 1.7-1.9, three half floats 78.5 / 32.8, one float
19.2 / 1.9, three floats 3.6 / 3.2; four colour bytes packed, 4 vertices: 216 / 109 a call (`memcpy`'s call). Packed floats as before.
The draws (`309ba64` against this): six layouts of each, one rebooted run each: +0.26% on average over 30 tests, `scene_vao_per_draw` +3.7% and
`scene_index_updates` +2.5%; these again in 24 short runs each (the same layouts in turn, no reboot): -0.9% and -0.8%, `draw_client_arrays` -1.3%,
`draw_static_meshes` +0.6%, each to about 1.2%: no difference shown.
**Lessons:** (1) with these loops in `draw.c`, GCC inlined less there (it counts an asm's lines as instructions): `glDrawElements` was a
72-byte stub again. In a file of their own the other 74 functions of `draw.c` are HEAD's, instruction for instruction. (2) `nm -S` gives no
sizes for these objects, and some local symbols have a wrong address: compare GCC's assembler text, `tools/perf/funcsizes.sh [draw buffer ...]` (seconds). (3) One build
against another says little below 4%: the same code in six layouts (the same random filler after nine files of both versions) spreads by 1.5 to 5%, and
even six rebooted runs of each showed 3.7% that is not there. Better: `drawbench MS=400 TEST=name` with the layouts of both in turn, copied to `LIBS:`
after `Avail FLUSH`, without a reboot: 48 runs of four tests in 5 minutes.
(4) `make` did not know the library's headers but `ogles3_internal.h` (an old `draw.o` stayed after a change in another one): it depends on all of them now.
**Test build 1.9 for the port (2026-12-23, from the working tree on `309ba64`):** `tests/a1200/out/testbuild/ogles3-1.9-test-20261223.lha` (not in
git; `OGLES3_LIB_REVISION` 9, release "1.9 test" only in the build's copy), with `bin/meshfirst`, `include/libraries/ogles3.h` (the tag) and a
ReadMe: the tables above, the tag, and what to measure (their four frames with 1.8 and the texture tag, with 1.9, with the mesh tag; how long the tags take; the
log's counts; screenshots; their vertex formats). On our A1200 in `LIBS:`: `m5-1` 293 PASS, `m8-5` 450 PASS (`results/ogles2-m8-5-20261223-134415`);
dEQP-GLES3 `buffer` 695, `draw` 323, `vertex_arrays` 1,005, `vertex_array_objects` 10, `instanced` 45, `primitive_restart` 504, dEQP-GLES31
`draw_base_vertex` 114, `draw_indirect` 203 (18 not supported), `vertex_attribute_binding` 31, dEQP-GLES2 `buffer` 49, `draw` 101, `vertex_arrays` 571:
none failed. `LIBS:` on the station holds the 1.3 of `32282d7` again.
**The port's report on 1.9 (2026-12-24; Emu68 C3 0.6-55be170, 2 GB, one race a run):** game unchanged, their four slow frames 1.7 to 3.6 ms shorter than with 1.8 (31.8 / 29.4 / 30.4 / 40.5 ->
30.1 / 27.7 / 26.8 / 38.8 ms). With the mesh tag no buffer is converted at a draw (1,772 and 1,658 before it) and the GL calls lose another 5 to 12 ms, but 3 to 9 of them come back as loading: the game loads
a model and draws it in the same frame (27.4 / 28.7 / 27.1 / 35.7); without any loading in them these frames would be 18 to 19 ms. Theirs to do: send models some frames ahead, as their textures. Race
averages unchanged, screenshots identical, no GL errors, no frames dropped. Nothing asked of us.
- *Clearing memory costs them 0.28 to 0.31 ns a byte, us 1.3* (`meshfirst`, loading, 1.8 less 1.9): exec or the firmware differs, so not clearing gains them a quarter of what our table shows; their "no gain" at
  4,000 vertices (231 -> 236, once) is noise, the range lines show the 37 us expected.
- *Their layouts:* floats (3, 2, few of 1 and 4), 24 to 52 bytes a vertex, mostly 32; four normalized colour bytes in 4 to 6% of the arrays; no shorts or halves.
- *Models share large buffers, the first one drawn or prepared pays for the whole:* the longest tags 2.14 ms (42,774 vertices of 32 bytes) and 5.47 ms (85,857 of 36), 50 and 63 ns a vertex, against 25 to 29 in
  `meshfirst`'s 512 KB. `ogles2_buffer_copy` went through the buffer once for each array, each time from memory.
**Large static buffers' copies made together (2026-12-26, `buffer.c`, not released):** a buffer over 128 KB gets the copies of all arrays the draw reads (the tag: all enabled ones) in one go, in strips of 128 KB
of its data, each array's part in turn, so that only the first reads the strip from memory (`copies_together`, `convert_copies`). The copies are what they were: nothing changes for the draws (`funcsizes.sh`:
of `draw.c` only the tag's function compiles otherwise). `tests/perf/convgroup.c` (new) measured the ways, ns a vertex, 42,774 of 32 bytes and 85,857 of 36: a pass an array 36 and 41, strips of 16 to 128 KB 20 to 24, one pass
into separate copies 32 to 34 (four streams written), one pass with the layout kept 21 and 18: hardly better than strips, and every draw would read other strides. `meshfirst` (its two new sizes, three arrays of 32 bytes), old and new
in three code layouts each, three runs: first draw 1,873 -> 1,244 us and 3,277 -> 2,039, the tag 1,775 -> 1,132 and 3,166 -> 1,933; to 16,000 vertices level (-1 to +3%, within the spread). Not more than the buffer's 8 copies at a time; a program
pipeline's draw still makes them one at a time.
Test: `m8_updates TEST=mesh` (new): five layouts of 11,003 vertices (22 to 52 bytes, odd places, one array after the other), drawn and prepared, changed across a strip's end, more layouts than copies; transform feedback gives every
vertex back, compared to the bit. The library before passes it too; one with a vertex left out at each strip's end fails all 11. `m8-5` 469 PASS (`results/ogles2-m8-5-20261226-124339`), `m5-1` 293.
**Test build 1.10 for the port (2026-12-26, from `ccfd60d`):** `tests/a1200/out/testbuild/ogles3-1.10-test-20261226.lha` (not in git; `OGLES3_LIB_REVISION` 10, release "1.10 test" only in the build's copy; the release
stays 1.1, library 1.3), with the header (as in 1.9) and a ReadMe: the large buffers, `c90974b`'s faster calls, one tag for a shared buffer prepares it for all its models. The port is not asked to measure anything (the
user's wish). `tests/perf/meshfirst.c`, 1.9 -> 1.10, medians of 24 runs at twelve places in memory, first draw / tag, us: 16,000 vertices 538 -> 508 / 494 -> 459,
42,774 1,649 -> 1,134 / 1,552 -> 1,053, 85,857 3,096 -> 1,886 / 2,942 -> 1,821; to 4,000 level. (Two rebooted runs had shown 502 -> 637 at 16,000: a reboot gives the same addresses every time, so runs after reboots do not average
that out.) On our A1200 in `LIBS:`: `m5-1` 293 PASS, `m8-5` 469 (`results/ogles2-m8-5-20261226-144503`), dEQP-GLES3 `buffer` 695, `draw` 323, `vertex_arrays` 1,005, `vertex_array_objects` 10, `primitive_restart` 504, dEQP-GLES31
`vertex_attribute_binding` 31: none failed; its code is that of `d1` (all groups below).
**Trap:** a library copied to `LIBS:` and the Amiga rebooted at once: the old one is back (the file system had not written it yet; 6 s are enough). Test scripts reboot first and copy then, or wait.
**The port's display driver and triple buffering (2026-12-26, from sources, nothing run):** the port has "VideoCore 1.17 for RGB2RTG" (RGB2RTG 0.92, `astair86.itch.io/rgb2rtg-amiga1200`; a fork of
`VideoCore.card` at `e49193a`, just before flype's vertical blank interrupt), so each `ChangeScreenBuffer` polls (25.4 ms there). RGB2RTG 0.93-1 has card 1.20 (24.12.2026), source in its package, with an interrupt of its own
(`src/vblank.c`: pixel valve 2 through gic400.library 1.3 or later, as 1.17's DMA already needs) that also sends the safe message at the first blank, as our patch in ogles2pi3 `dev/videocore-card` does and 2.0 does not.
Its `SetPanning` writes the pointer where `hvs_shows` looks (words 5 and 6). So `OGLES3_CCT_PISTORM_BUFFERS` 3 should work with it. `Buffers auto` wanted
"VideoCore 2" or higher and kept one buffer with 1.20: **fixed** (`display.c`, `card_has_blank_irq`: 2.0 and later, or 1.20 and later "for RGB2RTG"; 19 version strings checked on the PC).
**What else was slow, and what was done (2026-12-23; on `es32`, the commit after `ea2e2dd`, not released):** `tests/perf/apibench.c` (new) times the calls
drawbench leaves out: uploads in 33 formats, whole, aligned and odd boxes, mipmaps, 31 kinds of draw, buffers changed between draws, framebuffer
objects at 640x480, jobs, state calls, memory. `apibench [MS=60] [TEST=part of a name]`. Nine things stood out; all nine are done, here with the times on our
A1200 before and after:
1. *Memory was cleared by exec, 1.10 ns a byte*; now by the library's `memset` (`movem`, `ogles2_alloc_clear`, `v3d_mem_allocvec.c`).
2. *`memmove` and `memcpy` between addresses of different phase went byte by byte* (`runtime.c`): `glCopyBufferSubData` 64 KB 61.6 -> 16.3 us.
3. *A uniform buffer changed while the open job reads it* was copied whole again. The GPU's words of a buffer a job still
   reads now stay as they are, the bytes they are behind by noted (`words_pend`), and the bound range alone is copied into the job's state buffer (`ogles2_buffer_uniform_ready`), until such
   ranges add up to what the words would take. A 64 KB ring, 256 new bytes a draw, 110.9 -> 9.9 us a
   draw; a 4 KB buffer 23.5 -> 9.6. That ring also took 64 KB of GPU memory a draw until the job ended.
4. *A static buffer changed while the open job reads it* lost its copies, and the next draw converted all of it. After a few such changes it acts as a dynamic one
   (`acting`, until it is left alone, `ogles2_buffers_quiet`): 128 bytes of 96 KB 53 -> 8.6 us a draw, a 64 KB ring 42.6 -> 8.2.
5. *A texture changed after a draw used it* got a new GPU copy, stored whole. A texture changed so again and again keeps its retired copies (`struct tex_spare`: two,
   more for small ones, dropped when it is left alone) with the box each is behind by; the next change takes one whose job is done and stores that
   box (`rename_copy`). A 16x16 box of a 512x512 atlas between draws 708 -> 454 us, RGB565 471 -> 200, with mip levels 1,202 -> 922, a box a frame 1,630 -> 1,130 with
   its flush. Most of what is left is waiting for the GPU.
6. *`glBlitFramebuffer` was all on the 68k*, in floats. Colour is now drawn by the GPU (`blit.c`, `blit_gpu`; the 4x resolve by the linear filter between each 2x2
   samples), depth and stencil copied as they lie (`ogles2_fbo_blit_zs`): 640x480 104 -> 2.8 ms, linear 144 -> 2.8, **the 4x resolve 231 -> 3.7**, depth 40 ->
   3.4. The CPU keeps integers, 32-bit floats, cube faces and layers as the source, an image into itself, and probe `K`.
7. *Texels one at a time* where a box is not whole UIF blocks, and in every read-back: `v3d_hw.c`'s `v3d_move_blocks` takes any box both ways, a part of a block a
   utile at a time; checked against the general path when the device opens (`v3d_uif_fast_check`, which keeps the general path if they differ). A 61x61 `glTexSubImage2D` of RGBA8 50 ->
   9.5 ns a texel, RGB565 40 -> 8.2.
8. *`glTexSubImage2D` read back the levels* the GPU had made: the box goes straight into the GPU's copy, the level stays marked (`before_box`). 4x4
   texels and `glGenerateMipmap` on 256x256 1,096 -> 213 us, rgba16f 4,266 -> 331.
9. *Float, integer and 10-bit formats were converted a call a texel into a RAM copy of 16 bytes a texel*. The loops are rows now, one a format, on the values' bits
   (`ogles3/texels.c`), and every level given in its own encoding keeps those texels, its RAM copy made only when something reads it, as the 16-bit
   packings since 2026-11-19 (`own_encoding`, `raw_fmt`, RGB10_A2 added). Aligned box, ns a texel: rgba16f 133 -> 8.3, rg16f 89 -> 5.1, rgb10_a2 167 -> 4.9, r11g11b10f 180 -> 5.3,
   rgb9_e5 54 -> 5.1, rgba8_snorm 66 -> 5.0, rgba32f 123 -> 23, rgba8ui 128 -> 26, r32f 95 -> 25, depth 22 to 28 -> 12 to 17; r11f given as halves 259 -> 119. `glReadPixels` 640x480 11.9 -> 3.1 ms,
   as floats 172 -> 37 ns a pixel.
Slightly slower: odd boxes of luminance, alpha and R8, 0 to 7%. Left as they are: `glCopyTexSubImage3D` and copies into LUMINANCE levels (128x128 1.0 to 1.2 ms, on the CPU).
Looked at, nothing to gain: getters 0.3 to 0.5 us, state changes 1 to 3 us a draw, buffers mapped, filled and orphaned, compressed uploads 1.2 to 2.9 ns a texel, the other
draws, the client arrays, `glDispatchCompute` 71 us, queries, fences. A program linked from the cache 1.9 ms: 94% outside the library
(AmigaDOS reads the file). A flush 265 to 275 us: known, mostly the GPU's start and end; the whole data cache cleaned 34 us of it, and refilled after.
**What it gives:** little to the port's race (its 1.5 probe log): after loading no texture renamed, buffers 0.13 to 0.18 ms a frame and textures next to
nothing, against 8 to 16 ms in its draws, which these do not touch. They matter to
programs that use ES 3.0 as it is meant (uniform buffer rings, multisampling, post-processing), text and lightmap atlases, render targets made anew.
**How it was checked:** four new programs, each comparing with a model or with the old code. `tests/perf/memcheck.c`: `runtime.c`'s copies at every phase, length and overlap (36,600 checks).
`tests/perf/texelcheck.c`: `texels.c`'s rows against the per-texel code they replaced (`texels_ref.h`), special values too (3,528 checks; compile it with the library's
flags, without their `-fbbb` GCC drops truncations). `tests/m8_updates` (package `m8-5`): buffers and textures of 11 formats changed at random between draws, every draw and read-back
against a model, guard bytes round the read-backs. `tests/m8_blit` (`m8-5`): random blits by the GPU and by the CPU. Broken on purpose, one piece at a time, the library failed them
(the retired copies' boxes, the GPU-made levels not copied, the exact texels not kept current, a store without a new copy, a strip off by a row, a blit off by half a texel, the RAM copy
left behind its exact texels: this one only once a masked clear beside a 32-bit float target was among the changes, about the only thing that reads that copy).
**A use after free it brought, found and fixed the same day:** `m8_blit` restarted the A1200 twice. A blit into two draw buffers attaches a renderbuffer's own texture to
the library's copy framebuffer (`copy_fb`); the renderbuffer deleted, its texture was freed, and the next blit's detach wrote into it. Now the copy framebuffer
lets go first (`copy_fb_forget`), and a job that still samples the deleted renderbuffer keeps its memory (`ogles2_texture_hidden_free`). Looked for more of the kind with a debug build whose
`AllocVec` and `FreeVec` keep 128 marked bytes behind each block and freed blocks for up to 300 MB, filled and checked again later: it reports that error in every
run with the fix taken out, and none with it.
**Screen buffers on `auto`:** frames of only a blit now stay on one buffer: the GPU's blit is a short render like any other, where the CPU wrote into the picture on
display; the blits left to the CPU still bring three (`m8_draw` checks both).
**An older fault it showed, fixed 2026-12-26 (not released yet): a sized format was stored by the type its texels were given in.** `GL_RGBA16F` given as `GL_FLOAT` was kept as RGBA32F: no linear
filter, `glGenerateMipmap` refused (`GL_INVALID_OPERATION`), wrong bits reported for a framebuffer; and levels or cube faces of one format given in two types made the texture incomplete (black). The same for
RGB16F, RG16F, R16F, R11F_G11F_B10F, RGB9_E5, RGB565, RGBA4, RGB5_A1 and DEPTH_COMPONENT16: every one ES 3.0's table 3.2 lets a program give in more than one type. `glTexStorage*` was right.
Now an ES 3 context keeps such a level in the format's own type, as `glTexStorage*` does (`texture.c`: `stored_type`), and converts what is given in another (`convert_as`). Also right now: RGB5_A1 given as
`GL_UNSIGNED_INT_2_10_10_10_REV` (was refused), `glTexSubImage*` in any type the format allows (`level_takes`; RGB5_A1 as 2_10_10_10 and DEPTH_COMPONENT16 as 32-bit integers were refused, on `glTexStorage*`
textures too), and `glCopyTexImage2D` keeps the sized format it is asked for, so its levels go with `glTexImage2D`'s. GLES2 contexts are as they were: GLES 2.0 wants one type for all levels, and
`OES_required_internalformat` lets the library store more.
*What a program sees:* in an ES 3 context RGB565, RGBA4 and RGB5_A1 given as bytes are really 16 bits a texel (they were kept as RGBA8, finer than asked for), and DEPTH_COMPONENT16 given as 32-bit integers is
16-bit; RGBA16F given as floats takes half the memory, is filtered and has mipmaps.
*Cost* (`apibench`, 256x256, ns a texel before / after): bytes into RGB565, RGBA4, RGB5_A1, whole images 5.3 to 5.9 / 16 to 19, 64x64 boxes 6 / 14 to 17; floats into RGBA16F, whole 50 / 56, boxes 23 / 50; into
R16F 28 / 27, boxes 22 / 28; 32-bit depth into DEPTH_COMPONENT16 8.4 / 18.4; texels given in the format's own type as before. `draw.c`'s code is the same to the instruction. (`apibench`'s float rows read random bits
until now, mostly numbers below a half float's normal ones, which convert several times slower: they have a picture's values now.)
*Checked* (`f1`): `m8_updates`' new `fmt`: the ten formats, their levels and faces in every pair of types, 2D, cube, array and 3D, given as images, last level first, as boxes into empty images and into `glTexStorage*`,
read texel by texel, filtered, attached and mipmapped, against a model: 13 checks, 10 of them fail on the library before (`e3`). `m8-5` 480 PASS, `m6-10` 270, `m5-1` 293, no FAIL. dEQP-GLES3 `texture` 5,831 (64 not
supported), `fbo` 2,025 (44; 6 quality warnings), `fragment_out` 940, `shaders-texture_functions` 586, `state_query` 952, `negative_api` 314, `pbo` 54, `read_pixels` 48, `samplers` 42; dEQP-GLES31 `texture` 2,048 (521),
`copy_image` 1,466 (84; every 8th case), `state_query` 1,095 (236), `image_load_store` 747, `fbo` 110 (8), `stencil_texturing` 14, `srgb_texture_decode` 7 (14); dEQP-GLES2 `fbo` 705 and 4 quality warnings, `negative_api` 246:
none failed; dEQP-GLES2 `texture` 783 and the 24 known failures. Games, `e3` / `f1` in turn, one boot: Quake III 112.1, 111.8 / 112.5, 111.4, 111.3 fps, with 4x MSAA 109.3, 109.3 /
109.2, 109.0, Doom 3 32.6 / 32.5, 32.5: no difference beyond the runs' own.
**Another older fault, found and fixed 2026-12-26 (not released yet): a frame of the 4x MSAA default framebuffer rendered in two parts lost its samples' colours.** Depth and stencil were kept for all four samples across a mid-frame
flush (`job.c`'s `zs_save`), the colour only resolved, in the bitmap, and loaded back from there the same for all four: what was drawn later over partly covered pixels left some of the old colour there. Any mid-frame flush did it:
`glReadPixels`, `glFlush`, `glFinish`, a framebuffer object drawn between two parts of the screen's frame, 1,016 deleted blocks (`V3D_RETIRE_MAX` less 8: how dEQP-GLES31 `multisample` showed it, with a 4x context, never run before).
Now a job that drew and ends before its frame stores the four samples too, beside the resolved picture (`ms_get`: 16 bytes a pixel, taken at the first such flush), and the frame's next job loads them (`ms_load`), unless the
bitmap is newer: another context rendered into it (`bitmap_rendered`, a list of 16 in the library base), or a blit by the CPU wrote it (`ogles2_fbo_write`). What a program draws into its own bitmap between two such parts is lost
(between frames it stays): the header says so.
*A second fault behind it:* 16-bit depth of a multisampled framebuffer lost single samples when loaded back, on triangles' edges (28 of 60 random scenes, 96 pixels at 256x128), on the screen and in framebuffer objects. The stored
depth is right; it is erratum GFXH-1918: early Z can load wrong depth for an odd size, which the library knew, and for 16-bit multisampled depth, which it did not. Early Z is off now for a job that loads such depth
(`emit_state_all`, from its first draw, so in the draws and the render list alike, as Mesa's `v3d_update_job_ez`; for odd sizes too, where only the render list had it off).
*Checked:* `m6_msaa`'s new `samples` draws random scenes whole and in parts (four kinds of flush, depth 24, 16, 32 and 0, four sizes, framebuffer objects too) and compares to the bit; `outside` checks what others write into the bitmap.
Without the first fix up to 231,609 pixels differ, without the second up to 50, now 0.
*Cost* (`e2` against `d1`, us a frame): a frame in one part, and any without MSAA, as before (1280x720 with 4x: 6.0 ms); a 4x frame's every further part about 1.2 ms more at 640x480, 3.6 to 4 at 1280x720, 8 to 9 at 1920x1080.
**Results so far (2026-12-23, this commit's library, `c4`):** `m5-1` 293 PASS, `m8-5` 458 PASS (`results/ogles2-m8-5-20261223-190112`). dEQP-GLES3 `pbo` 54, `read_pixels` 48, `samplers` 42,
`color_clear` 19, `depth_stencil_clear` 11, `multisample` 32 (32 not supported), `lifetime` 58, `fragment_out` 940, `ubo` 2,357, `buffer` 695, `draw` 323, `transform_feedback` 987 (333), `negative_api` 314;
with the guarded build `fbo` 2,025 (44; 6 quality warnings), `texture` 5,831 (64), dEQP-GLES31 `fbo` 110 (8), `srgb_texture_decode` 7 (14): none failed, no guard report.
On `c4` also (2026-12-23): dEQP-GLES2 `fbo` 709 (4 quality warnings), `buffer` 49, `draw` 101, `vertex_arrays` 571, `read_pixels` 8, dEQP-GLES3 `vertex_arrays` 1,005, `shaders-texture_functions` 586: none failed;
dEQP-GLES2 `texture` 783 and the 24 known failures, the same as on 2026-12-22.
On the next library, `d1` (with the large buffers' copies above; 2026-12-26, one boot, `results/ogles2-m8-2c-20261226-125001` to `ogles2-m8-3c-20261226-133200`), every listed case run, in brackets the unsupported: dEQP-GLES31
`texture` 2,048 (521), `stencil_texturing` 14, `copy_image` 1,466 (84; a sample, every 8th case), `ubo` 836, `draw_indirect` 203 (18), `compute` 195, `image_load_store` 747, `ssbo` 2,061, `fbo` 110 (8),
`vertex_attribute_binding` 31; dEQP-GLES3 `vertex_arrays` 1,005, `buffer` 695, `draw` 323, `transform_feedback` 987 (333), `instanced` 45; dEQP-GLES2 `vertex_arrays` 571, `draw` 101: none failed.
With `MSAA=1`: dEQP-GLES3 `multisample` 48 (16), dEQP-GLES31 `multisample` 3 of 8: the 4x MSAA fault above, the same five on `c4` and on the published 1.0.4-beta2.
On the next library, `e2` (the 4x MSAA fixes; 2026-12-26, one boot, `results/ogles2-m8-2c-20261226-154528` to `ogles2-m8-3c-20261226-163212`), none failed. With `MSAA=1`: dEQP-GLES31 `multisample` 8 of 8, `sample_shading` 20 (8),
`shaders-sample_variables` 143 (64), `shaders-multisample_interpolation` 127 (42); dEQP-GLES3 `multisample` 48 (16), `color_clear` 19, `depth_stencil_clear` 11, `fragment_ops` 3,171 (3), `read_pixels` 48, `occlusion_query` 62,
`polygon_offset` 20, `dither` 20, `rasterization` 108 (2 quality warnings: lines in single-sampled framebuffer objects, the same two on `d1`), `rasterizer_discard` 51, `primitive_restart` 504, `shaders-discard` 25, `shaders-fragdepth` 18, `clipping` 602. Without: dEQP-GLES3 `fbo` 2,025 (44; 6 quality
warnings), `fragment_ops` 3,174, `draw` 323, `multisample` 32 (32), `depth_stencil_clear` 11, `read_pixels` 48, dEQP-GLES31 `fbo` 110 (8). `m6-10` 270, `m5-1` 293, `m8-5` 469 PASS, no FAIL.
*Games, `d1` against `e2`* (`Buffers` 1): Quake III 113.3 and 113.3 fps before, 113.3 and 113.0 now; with `MSAA=1` 110.4 before (the first run, 78.1, had one frame of 3 s), 110.1 and 110.3 now, its samples kept; Doom 3 32.5 and 32.6.
*Games, `c4` against `d1`* (`Buffers` 1, twice each): Quake III 111.9 and 111.7 fps on both; Doom 3 32.6 and 32.5 before, 32.4 and 32.5 now.
*Speed, `ea2e2dd` against `c4`:* `drawbench MS=100`, six layouts of each, five boots, 29 tests: -0.6% on average (faster), every one within its spread but `glUseProgram` (-2.8%) and `glBufferData_960B`
(+1.3% +-0.5, 7 ns: the usage it now keeps; left so). The 2 to 5% that single builds showed for `draw_client_arrays` and `glBufferSubData_960B` were code placement (+0.1%, +0.7%). Quake III `four` (`m6-5`,
640x480, 1260 frames, twice each) 113.7 and 113.4 fps before, 113.7 and 113.6 now; Doom 3 `demo1` (1280x720, 2148 frames) 32.3 and 32.4 before, 32.4 and 32.5 now. Games that do none of the changed calls keep their speed.
The station has `ENVARC:OGLES3/buffers` 3 (since 2026-12-21): flips at the refresh, so every timedemo shows 60 fps; `SetEnv OGLES3/Buffers 1` before benchmarks (RAM only).
**Different builds of the library loaded one after another in one boot crash the A1200: Emu68 1.1.0-beta.1's (2026-12-21) JIT, not the library.** `Avail FLUSH`, another build copied to `LIBS:`, `drawbench MS=100`, six builds in turn:
a crash within a dozen runs in nearly every boot (`SysBase` read as 0 in `ogles2_log`; exec's free lists with nearly all memory allocated). The builds load at the same address, and the flush LoadSeg asks for leaves translations of the
one before in use. With `EmuControl NOCACHE SILENT` and `EmuControl CACHE SILENT` after each copy, which empty the JIT cache (52,568 units -> 1,939), 24 runs in two boots and no damage; with `CACHE` twice instead, the crash as before.
A soft flush switched off (JITCTRL bit 0) does not help. For tests: empty the cache so after every change of library, or reboot; one build alone is safe (150 loads).
**The base vertex of GPU-written indices (fixed 2026-12-21; not released yet):** `gpu_elements` (32-bit indices a
compute shader or transform feedback wrote, read where they lie) put the base vertex into INDEXED_PRIM_LIST's index
offset, which on V3D 4.2 is a byte offset into the index buffer (Mesa's `v3dx_draw.c`: `index_offset = start *
index_size`; the base vertex in packet 43, BASE_VERTEX_BASE_INSTANCE, "for the next draw call only"): a draw with
base vertex 4 read the indices 4 bytes on. Now its index offset is 0 (its address the indices' own) and `draw_arrays`
writes packet 43 before the draw (`base_vertex_packet`, out of line; `draw.o`'s inlining unchanged, `nm`). The other
paths were right: CPU copies are rebased, indices read in place fold the base vertex into the arrays' addresses,
the indirect draws take it from the GPU's command. `m8_draw`'s `test_gpu_written`: `glDrawElementsBaseVertexOES` of
the compute shader's indices 3-5 with base vertex 4, the same instanced twice, then without it (nothing drawn: one
draw's only). On the A1200: with 2f97b56's library the first two FAIL (`results/ogles2-m8-5-20261221-211644`), with
the fix `m8-5` 431 PASS (`-212031`); dEQP-GLES31 `draw_base_vertex` 114, `draw_indirect` 203 and 18 not supported,
dEQP-GLES3 `draw` 323, none failed; drawbench rebooted, 2f97b56 against the fix, A B B A: every test within -2.5% to
+5.2% both ways (`glBufferSubData_960B` +5.2%, its code untouched: placement), `draw_same` +0.8%.
**(4) and (2b) looked into (2026-12-21; drawbench rebooted before each run, three paddings a build, two runs each):**
*(4), uniforms.* The stream is not the cost: new test `draw_lit_matrix` (a matrix, a normal matrix, four lights; both
vertex streams, about 105 words, written again each draw) under the PC sampler: about 7 ns a word (estimated from the
samples), not the 48 of the port's probe P log. Tried and dropped: the constants from a template and the constant buffer
words in runs (`draw_lit_matrix` +1.3%). The cost was the upload: `set_uniform` called `ogles2_cbuf_set` for each word.
Now floats are written directly, a stage's version moved once a call (`program.c`): `glUniformMatrix4fv` 682 -> 527 ns
(-23%), `glUniform4f` -7.5%, `draw_lit_matrix` -2.9%, `draw_matrix_pointers` -2.6%, the rest within noise. The new loop
against the old on the PC: 300,000 random uniforms, no difference. On the A1200 with it: `m5-1` 293 PASS, `m8-5`
431 PASS, dEQP-GLES3 `uniform_api` 2,181 of 2,181 (`results/ogles2-m5-1-20261221-234227`, `ogles2-m8-5-20261221-234327`,
`ogles2-m8-2c-20261221-234843`). The station went off the network at 23:14 during a benchmark's reboot (a power cycle; not known why).
*(2b), the static buffers' cost to other draws: real, left.* Without that work draws from other buffers are about 2.5%
faster (`draw_same` -2.4%, client arrays -2.6%), static ones 8-21% slower. It is the in-place index decision (without it
`draw_same` -2.2%, the scene tests +14%), not the kept copies' check (without it `draw_same` +0.3%, the scenes +6%).
Tried and dropped: `copy_array`'s static branch out of line (static draws 5-7% slower, the others no faster); the
decision behind one test and out of line (`draw_same` +5.6%, `draw_static_indexed` +5.7%; 8 of 12 runs).
**Uploads timed only with a probe (2026-12-18):** `glBufferData`, `glBufferSubData`,
`glTexImage2D` and `glTexSubImage2D` read the timer twice at every call, for the log's upload totals, as the draws
did; now only with `W` or `P` (`ogles2_upload_timed`), and without them the log's closing line gives the draws'
count alone. The other reads stay: about 8 a job (job.c) and 4 a swap (frame.c, display.c), a few us a frame, and
the lines printed without a probe need them. On our A1200 (`ogles3.b0` against `c0`, rebooted, A B B A):
`glBufferSubData_960B` 0.56 -> 0.39 us (-30%), `glBufferData_960B` 0.65 -> 0.50 (-23%), `frame_mix` +2.4% fps,
the draw tests -2.3% to +3% (their code unchanged: placement); in one binary `W` puts back 0.17-0.19 us a call.
`m8-5` 428 PASS (`results/ogles2-m8-5-20261218-123233`). Doom 3 (dhewm3, `demo1` timedemo, one run each, `c0` then
`b0`): 2148 frames in 67.1 s, 32.0 fps both; 28109 against 28103 us between swaps (its uploads 604 us a frame): no
difference a run shows.
**Next here:** (1) and (2) are done (above, commit `03bccf8` on `es32`): a test build for the port, whose frames are
mostly static meshes; (2b) the ~2% they cost the other draws (`draw_arrays`' spills; looked into 2026-12-21, left, below); (2c) `gpu_elements`' base vertex
(above; fixed 2026-12-21); (3) `draw_same`'s 5%: the clock reads only with a probe (above, committed); the fragment stream's reuse set aside, no
gain against 1.5 measurable (the sampler: placement, not the work); (4) the uniform stream's cost a word (~48 ns; 2026-12-21: about 7, below). For the port, no library change:
a window that is all of a screen of its own (no copy, `window_is_screen`), and its framebuffer object drawn before the
default framebuffer's first draw (two jobs a frame, not three).

**Release 1.1 (2026-12-26, the user's request; tag `v1.1` on `es32` and a GitHub release with the six archives and `SHA256SUMS`, the latest one now; on 2026-12-27 `es32` was renamed `main` and made the default branch in place of `gles3`, see §1):** the library 1.3 (26.12.2026), all of `es32`'s work since 1.0.3; the compiler unchanged (1.1, its binary and every shipped shader
the same files as beta2's). `release/ReadMe` section 1 is one "New in 1.1" for a user of 1.0.3 (the two betas' lists in it), with the one change to know (RGB565, RGBA4 and RGB5_A1 given as bytes are 16-bit in ES 3 contexts);
`README.md`, the guide (texels in the format's own type, the prepare tags) and the autodoc (texture formats, `OGLES3OpenVersion(1, 3)`, conformance, what brings `auto` to three buffers: the blits left to the CPU) follow.
`build_release.sh dist sdl`: the six archives in `release/dist/`, beta2's gone from there.
**Tested on the A1200 from the archives** (`tests/a1200/out/rel11/`, not in git): the demos zip with no ogles3.library in `LIBS:` (the one in its `libs/`): five demos, 0 frames dropped. The user archive unpacked with its LhA, `Execute
Install-ogles3 ALL`, the installed file compared with the archive's; the nine examples: every context freed to 0 bytes of GPU memory, 0 dropped. Frames a second, FRAMES=600, beta2 and 1.1 in turn, three runs each: boing2026-ogles3
34.1 / 33.9, boing2026 57.7 / 56.8, boingocean-ogles3 49.6 / 49.2, boingocean 54.6 / 54.6, juggler 85.7 / 84.7, Boing Fluid Storm 41.5 / 41.6, Boing Swarm 100.2 / 97.7: the last looked like 2% lost, but beta2 itself
gave 97.2 to 100.4 from one load to the next (six other builds in turn: 96.9 to 100.2). The SDL archive's `sdl2_sprites` 59.0 and `sdl3_gles2` 59.5 fps.
Packages with the installed 1.1 (its line in each log): `m5-1` 293 PASS, `m6-6` 391, `m6-8` 121, `m6-10` 270, `m7-2` 66, `m7-3` 105, `m7-4` 129, `m8-5` 480, `m8-7` 10, no FAIL; `m8-6` as before; `m8-4` 14 and its 2 known failures;
`m9-1` 3 and `m8-1` 1,234 with its 7 known failures (both rebuilt; the older `m8-1`'s `m8_draw` still wanted three buffers for frames of only a blit, 3 failures more). Games, beta2 / 1.1: Quake III 111.4, 111.5 / 112.5, 112.8, 112.8 fps,
with 4x MSAA 109.5, 109.0 / 110.3, 110.1; Doom 3 32.0 / 32.5, 32.4.
Stopped with Ctrl-C, `juggler-ogles3` and `boingswarm-ogles3` still do not free their contexts (as in 1.0.3; the other three demos do): in both ReadMes now, not fixed.
*Traps:* a comparison that ends on the old library leaves it in `LIBS:` (a whole round of packages ran on beta2 and was thrown away: the script now compares the installed file first); `m9-1` opens its own `libs/` on purpose, so its package
must be built with the library under test; the first program to start the compiler in a boot fails "destroy returns the memory" by the compiler's 27.9 MB. Not run: the whole dEQP lists on 1.1 (the last whole ones: 2026-12-12).
**Release 1.0.4-beta2 (2026-12-18, the user's request; tag `v1.0.4-beta2` on `b5915fc` and a GitHub pre-release with the six archives and `SHA256SUMS`, 1.0.3 still the latest):** the library 1.3 (18.12.2026;
the number kept, the user's choice: an installed beta1 1.3 wins over a program's own beta2 1.3, `OGLES3Open`; the
installer replaces it whatever its version) with the draw path's work since beta1 (`2ba5bb7`, `03bccf8`, `724d7a4`,
`1985c46`, `b661060`: index ranges kept by block, a VAO bind without a copy, static indices read where they lie, static
arrays' copies kept, no timer reads in draws and uploads, the init line's date and release); the compiler unchanged
(1.1). `release/ReadMe` section 1, `README.md` and the release texts renamed. `build_release.sh dist sdl`: the
archives in `release/dist/`. Tested before the build: dEQP-GLES3/31 buffer, draw and vertex array groups with
`2ba5bb7` only; `m8-5` with each later change; Quake III and Doom 3 with `2ba5bb7`, Doom 3 with `1985c46`. **Run on
the A1200 from the user archive** (2026-12-18, 1.5 in `LIBS:`; `tests/a1200/out/beta2/`, not in git): unpacked with its
LhA (311 files OK), `Execute Install-ogles3 ALL` (`ogles3.library 1.3 (18.12.2026)`, `v3dglslc3 1.1`), the nine
examples from its drawer (FRAMES=300; `triangle` and `cube` ended by Ctrl-C): boing2026-ogles3 34.2 fps, boing2026
58.1, boingocean-ogles3 49.9, boingocean 55.2, boingswarm-ogles3 102.4, juggler-ogles3 86.5, BoingFluidStorm 49.2;
the log's one init line "1.3 init (18.12.2026, release 1.0.4-beta2)", nine contexts each freed to 0 bytes of GPU
memory, no frame dropped (two `aglCreateContext2` failures: boingswarm's 16-bit modes tried first, as it should); then
`m9-1` 3 PASS (`results/ogles2-m9-1-20261218-163224`) and `m8-5` 428 PASS (`-163251`) with the installed library.
Then dEQP (`m8-2c`, `m8-3c`, the bridge compiling; the installed beta2 in each log), the groups of 2026-12-16 again:
GLES3 `vertex_array_objects` 10, `default_vertex_array_object` 1, `buffer` 695, `draw` 323, `instanced` 45,
`primitive_restart` 504, `lifetime` 58, `vertex_arrays` 1,005; GLES31 `vertex_attribute_binding` 31, `draw_base_vertex`
114, `draw_indirect` 203 and 18 not supported: 2,989 passed, none failed, as with `2ba5bb7`
(`results/ogles2-m8-2c-20261218-165110` to `ogles2-m8-3c-20261218-170404`).
**Release 1.0.4-beta1 (2026-12-10, the developer's request; tag `v1.0.4-beta1` and a GitHub pre-release):** the library
1.3 (10.12.2026) with the fix below, `auto` without the loading frames and `OGLES3Open`'s newer library; the
compiler unchanged (1.1). Install-ogles3 checks for 1.3. `build_release.sh dist sdl`: the archives in `release/dist/`.
Run on the A1200 from the user archive, 1.0.3 in `LIBS:`: `m9_tilestate` PASS, all nine examples, every program from
`shaders/`, no reset, no dropped frame; they take their own 1.3, but for the prebuilt Boing Fluid Storm, linked with the older SDK
(the installed 1.2). **Found, not new:** `juggler-ogles3` stopped by Ctrl-C does not close its context (20.8 MB of GPU memory and the
library stay until a reboot), the same with 1.0.3; `boingswarm-ogles3` seemingly too (36.5 MB). Ended by FRAMES they return all. Not run: the demos, SDK and
SDL archives.
**README.md's front (2026-12-27, the user's request):** begins with OpenGL ES 3.2's features (a table by feature, what 1.0 had
already, what is not there, a geometry shader), since this is the first release on `main` that has them; they came in 1.0.1, which
the text says. Its counts taken anew from the sources: 314 functions of ES 3.1 (`gl31.h`, none missing, no stubs) and 112 more (the "366" was wrong),
83 extensions in a 3.1 context (57 in 1.0), 53 in a 2.0 one. The shader and the calls it shows compile (`v3dglslc`, the 1.1 SDK).
**The 1.1 archives made again with corrected texts (2026-12-27, the user's request: "update all that needs updating"):** the guide
said there were no geometry shaders (twice), that shaders are GLSL ES 1.00 only, that ETC1 is decoded at upload and framebuffer objects
have no MSAA; it named `libs/v3dglslc` and a cache with no drawers. It now has OpenGL ES 3.2's features (section 2, and the rules for an
assistant) and collects a program's binaries from `T:` with the `OGLES3Cache:` assign away (flat there, `compiler.c`; from the code, not run: the
A1200 was off). `ogles3.doc`: `GL_VERSION`'s 1.3, what of ES 3.2 is missing, the hash with a geometry shader, float targets and their
`glReadPixels` in 3.x contexts. `release/ReadMe`, `ReadMe-SDL`, `docs/SDL.md` (full screen has no copy; ES 3.x goes to ogles3), the bug report form
(it asked for ogles2's log), `CONTRIBUTING.md` and `CLAUDE.md` (ogles2's names; the repositories are public). Compared file by
file with `v1.1`'s: only these texts differ, the library, the compiler, the programs and the headers are the same files; the demos zip has no change and
was kept. The five archives and `SHA256SUMS` replaced in the GitHub release; the tag `v1.1` stays on `b73c141`.

**The binner's tile state address (`ogles2`'s GitHub issue 7; fixed 2026-12-10,
released in 1.0.4-beta1).** `V3D_T0QTS_ENABLE` was byte-swapped twice, so the GPU never took our tile state buffer:
it kept the last address another program had enabled (and wrote over that program's memory), or used
physical address 0. Now it is bit 1, and after each binning `v3d_wait_binning_timeout` parks the binner at
address 0 with a binning without draws (about 1 us; 12 KB a context), so that a program whose driver still
has the fault (MiniGL 29.1, older releases of ours) does not write into our memory after it is freed. The
same change as in ogles2pi3, whose `docs/DEVELOPMENT_PLAN.md` §13 ("`ogles2` GitHub issue 7") has the
measurements, the choice and the runs. It matters more here: without the fix a frame of more than 43,008 tiles
(layered or attachment-less framebuffers) reaches, from address 0, Emu68's copy of the Kickstart (read from
the sizes, not measured). Run on the A1200: `tests/m9_tilestate` (package `m9-1`, results
`ogles2-m9-1-20261210-142003`) PASS, and with the library built as 1.99 dEQP-GLES31 `fbo` 110, `geometry_shading`
198 and dEQP-GLES3 `multisample` 32, `fbo` 2,025 passed (6 quality warnings), as in their last runs.
**The rest of dEQP-GLES3 and -GLES31 with the library 1.3 (2026-12-10 to 12-12, the developer's request; paused twice by
the developer):** packages `m8-2c` and `m8-3c` built from `bc741cf`, every program compiled on the PC through the bridge,
the 1.3 in the packages winning over the installed 1.2 (each log: "ogles3.library 1.3 init"), every must-pass group but
the five above, `copy_image` in parts (a line a group, the failure's log, the freeze's and the reruns' in
`tests/a1200/results/deqp-rest-20261210/`; the lists and the driver in `tests/a1200/out/deqp-rest-20261210/`, not in git). No GPU reset, no dropped frame. With the five groups above: **dEQP-GLES3 whole 44,281 passed, 1 failed, 473 not
supported, 11 quality and 2 compatibility warnings; dEQP-GLES31 whole 30,334 passed, 7,468 not supported, none failed.**
Every group as in November's runs (2026-11-17 to 11-19) but for:
- the 93 sample shading cases fixed on 2026-11-19 (`shaders-sample_variables` 143 and `shaders-multisample_interpolation`
  129 passed now, none failed), first run whole here;
- `texture.format.unsized.luminance_alpha_cube_pot` (`ogles2-m8-2c-20261211-193417`): one face wrong by up to 193, the
  others right, 2 hours into the run: the intermittent failure of 2026-10-30 (below, "Intermittent, not reproduced"), the
  same case and the same difference, seen then with the old library. The 150 cube format cases alone three times after
  the run: 146 passed, 4 not supported, each time. So not the fix's, and ogles2pi3's `la88_cube_pot` of 2026-12-10 is
  most likely the same fault.

One freeze of the whole A1200 (18:59 on 12-11, off the network too, back 15 minutes later after a reset) in `shaders-random` at case
1,468 of 1,829, the log ending inside a compile (the shader compiled, the program not), as the 2026-11-18 freezes did with
the old library; the group again: 1,829 passed. After that reset `core3.library`'s service was not running ("Core 3: off,
no Core 3 service"): dEQP-GLES31's `shaders-builtin_functions` checked its values on the m68k, 52 minutes against 13,
with the same counts. Not run: the demos and games with this library.

**Screen buffers from ogles2pi3, for release 1.0.3 (planned 2026-12-07, approved by the
developer; steps 1 to 5 done the same day; released as `v1.0.3`).** Optional double
and triple buffering on the library's own screen and in a window that is all of its private screen (SDL2's full screen), without tearing and at nearly one
buffer's speed: `OGLES3_CCT_PISTORM_BUFFERS` 2 or 3, `ENV:OGLES3/Buffers` 1, 2, 3 or `auto` (one
buffer, three once the renders are long). The plan, with the differences to ogles2 (above all
`glBlitFramebuffer` into the screen, a CPU write outside any job, and `ogles2_log_hold`), the five
steps and the tests, is in ogles2pi3 (branch `ogles2pi3-beta`), `docs/DEVELOPMENT_PLAN.md` §13,
"Plan: the same for ogles3"; how it works and what was measured in its §7.2, from "Page flipping
revisited" on. The code to port is ogles2pi3's `bb31837`. Decided: one buffer stays the default
(`auto` as the default later, in both libraries together); release 1.0.3 with `v3dglslc3` unchanged, as
1.0.2, and the library 1.2 (first planned as still 1.1; changed the same day, "The library is 1.2" below); test builds may go into the A1200's `LIBS:`, the installed
library kept beside them.
**Step 1, two and three buffers (2026-12-07, built and run on the A1200):** ogles2pi3's
`bb31837` without `auto` (step 3) and without its backends: `display.c` (the buffers, the flip task,
`flip_shown`, the lock spared during a flip), `job.c` (`ogles2_display_ready` before the submission
lock, `sb_drawn`, `ogles2_job_render_done`), `frame.c` (the swap; `set_window` takes the buffers
down and makes them again), `context.c` (the tag; another value than 1, 2 or 3 is `BAD_TAGS`),
`copy.c`, `<libraries/ogles3.h>`. `ENV:OGLES3/Buffers` takes 1, 2 or 3 (`auto`:
step 3). `probe_bitmap` now keeps `d->bprow`, which `open_buffers` compares with. Taken from
step 2 already, because the test package `m6-9` is a sync build: `flip_call` holds the log's file
(`ogles2_log_hold`) while it locks the next buffer and while `ChangeScreenBuffer` runs, and releases
it under `Forbid`, so that the flip task writes no file; a spared lock neither holds nor releases.
`m6_vsync` has ways 9 (three buffers) and 10 (two), a preserved colour read back through three
buffers, and `BUFFERS 4` refused. Both builds without new warnings, 777,364 bytes (sync 777,504).
**On the A1200** (Pi 4, stock VideoCore.card 2.0 `99455de`, 640x480 at 60 Hz; the test libraries in
`LIBS:`, the installed one put back after and compared, its copy `LIBS:ogles3.library.kept-20261207`
left for the next steps): `m6-9` with the sync build (`ogles2-m6-9-20261207-141520`) and the normal
one (`-141608`): ways 9 and 10 60 fps, both checks PASS, no flip refused, the HVS saw every flip it
was asked about, in way 9 415 of 422 locks spared. `m8-5` without the setting, sync build: 351/0
(`ogles2-m8-5-20261207-141745`), as 1.0.2. A
window that is all of its screen (SDL2's full screen) and `set_window` with buffers: step 5.
**Open, one buffer a little slower with vsync off:** way 5 2,298-2,329 fps against 1.0.2's
2,403-2,408 (`-141655` and repeats in turn), 4 %, 19 us a frame; ways 6 and 8 60 fps in both. By the
log (`-141608`, `-141655`) 16 us of it are CPU work before the flush, code this step did not change.
Tried in scratch builds, not kept: `OGLES3Display` padded so that the context's later fields keep
their places in the cache lines, 2,360-2,368; the display at the context's end and every other field
at 1.0.2's offset, 2,332-2,340. So the fields' places are part of it at most; the cause is not
found. With step 2's library one run each, 2,363 against 2,394 (1 %); step 3's 2,372 (one run). To be judged by Quake III and
the demos with one buffer against 1.0.2 (step 4).
**Step 2, the CPU's paths (2026-12-07, built and run on the A1200):** `ogles2_display_write`
(`glBlitFramebuffer` into the screen) waits for its buffer (`ogles2_display_ready`, with the shown
picture for a preserved colour) and sets `sb_drawn`, so a frame of only a blit is flipped. What the
CPU wrote there (the blit, the preserved colour's copy) is marked (`cpu_dirty`); a job's cache clean
clears the mark, else `ogles2_display_clean` cleans before the swap shows it and before
`ogles2_display_read` invalidates the lines; one buffer's blits too. The log's hold was done in step
1. `m8_draw`'s new `test_screen` (in `m8-5`; about a minute on a 640x480 screen; `ENV:M8_SKIP
screen`): one, two and three buffers, the colour preserved and destroyed, 30 checks, most of them
of the bitmap on display: frames of only a blit; a blit, read back, and a draw over it; a job with
storage buffers; preserved also a scissored blit, and `glReadPixels`, a blit and
`glCopyTexSubImage2D` right after a swap. **`m8-5`, sync build: 381/0**
(`ogles2-m8-5-20261207-143945`); the control, step 1's library, fails the blit-only and scissored
blits with 2 and 3 buffers (`-143702`). `m6-9`, normal build: ways 9 and 10 60 fps, both checks PASS
(`ogles2-m6-9-20261207-144235`; 1.0.2 beside it `-144321`). **The developer watching ways 9 and 10
in turn (2026-12-07, this library, 60 fps in every run): no tearing in either; 10 (two buffers) a bit
better than 9 (three), but difficult to see.** Why is not looked into; three and two to be compared
again in step 4, with renders that take longer.
**Found by step 2's checks, a bug of the releases up to 1.0.2, fixed:** a fragment shader's writes to storage
buffers, atomic counters (and images, by the same flag) were lost in a frame that followed a render
left running: finishing that render (`job.c`, `after_render`) cleared `job_storage`, by then the open
job's, which was then left running too and its caches never cleaned. Now cleared only with the
submission lock held, by the storing job's own render. 1.0.2 loses the first of four frames' 4,096
counts, with one buffer (`ogles2-m8-5-20261207-144110`, 378/3; `-143537` this library before the
fix). For 1.0.3's "New in".
**Step 3, `ENV:OGLES3/Buffers auto` (2026-12-07, built and run on the A1200):** as in ogles2pi3: one
buffer; at every fourth swap the flip task looks once, 3/4 of a refresh after the render's start,
whether it is still running; when four of the last eight looks found it so, `aglSwapBuffers` finishes
the frame and makes three buffers, kept until the context goes or its window changes. One buffer
stays, with the reason in the log, without VideoCore.card 2.0 and an open gic400.library 1.3 (or
later ones), or without the task. One rule more than there: a frame with a `glBlitFramebuffer` into the screen
(`au_blit`, set by `ogles2_display_write`) counts as a look that found the render running, since the
CPU wrote into the picture on display. The tag has no value for `auto`. Normal build 781,060 bytes
(sync 781,200), no new warnings. **`m6-9`, normal build** (`ogles2-m6-9-20261207-150406`), all 4
checks PASS: `m6_vsync`'s new way 11, vsync off, light frames 2,159 fps on one buffer, heavy ones of
49 ms bring three, light ones then 61 fps, 64 squares of a preserved colour kept through the switch;
the switch took 16 ms (25 ms in `m8-5`). **`m8-5`, sync build: 384/0** (`ogles2-m8-5-20261207-150506`),
with `m8_draw`'s new `test_screen_auto`: light frames keep the one bitmap, frames of only a blit have
another on display from the 18th on, all 40 blits kept. The control, step 2's library, fails the
blits' switch alone (`-150640`, 383/1). Not run: the cases where `auto` keeps one buffer for want of
the card, gic400 or the task.
**Step 4, regression and speed (2026-12-07, done: no check lost, three buffers within 3 % of one under
60 fps, no tearing seen; stock VideoCore.card 2.0 `99455de`; Quake III with step 3's library, the rest
with the rule added below):**
- **Quake III** (`m6-5`, 1920x1080, the whole timedemo `four`, 1,260 frames; `Run-M1` now also finds
  the game in `Stuff:Quake3-GLES3`), two runs each in turn: 1.0.2 47.8 fps, one buffer 47.7 and 47.8,
  three 44.9, `auto` 44.7 (it switched at its first four looks; the switch 106 ms, once); with 4x
  antialiasing one 43.1 (one run; the other, 37.1, has a single frame of 3.5 s, its cause not looked
  into), three 41.6, `auto` 41.4. So one buffer is as fast as 1.0.2 in a game, whatever `m6_vsync`
  shows with vsync off (step 1's open point).
- **Three buffers' 6 % are the refresh's limit:** frame by frame (`SPEEDS=1`,
  `ogles2-m6-5-20261207-155044`, `-155259` one, `-155151`, `-155406` three), in groups of ten, 89 % of
  the added time is in the 520 frames that one buffer draws faster than 60 fps (13.5 ms, three 16.4).
  In the other 740 three are **1.0 % slower**, within the 3 %. A perfect queue of three buffers fed
  with one buffer's times gives +6.9 % in all, measured +6.7 %.
- **The developer watching Boing 2026 full screen at 1280x720 (2026-12-07), 30 s each, one and three
  in turn, twice: tearing with one buffer both times, none with three**; 36.2 fps against 35.9. Boing
  Ocean 21.0 against 20.9.
- **The demos against 1.0.2**, 300 frames, two runs each (`ogles2-demos-20261207-163949-fullscreen`),
  fps with 1.0.2, one buffer, three, `auto`: Boing 2026 at 1280x720 35.9, 35.9, 35.6, 35.5; at 640x480
  35.9, 35.8, 35.6, 35.5; Boing Ocean 21.0, 21.0, 20.9, 20.8; at 640x480 53.2, 53.1, 52.7, 52.4. Three
  cost 1 % at most, `auto` 1.4 % with its switch.
- **The GLES2 regression set and `m8-5`**, with `ENV:OGLES3/Buffers` 1 and 3 (`-163345` to `-163810`):
  `m5-1` 257, `m6-6` 391, `m6-8` 121, `m6-10` 210, `m7-2` 66, `m7-3` 105, `m7-4` 129, the corpus `m2-5`
  0 failed, `m8-5` 386. Only `m8-5` has screens of its own; the others' windows and bitmaps ignore the
  setting. In the first pass `m5-1` and `m6-6` failed "destroy returns the memory" (27.9 MB): with the
  test shaders not yet in `T:` the compiler starts inside the check and stays loaded. 1.0.2 fails it
  the same way, and both libraries pass with the shaders there.
- **dEQP-GLES3 `fbo` full screen**, 2,075 cases, three buffers (`ogles2-m8-2-20261207-164800`) and one
  (`-165535`): 2,025 passed, 6 quality warnings, 44 not supported, none failed, every case the same in
  both.
- **`auto` missed the demos, one rule more (2026-12-07, the developer's decision; ogles2pi3 has the
  same gap, not changed there):** it timed only the render of the screen, and Boing 2026 and Boing
  Ocean draw their long passes into textures and end with a short one, so it kept one buffer ("0 of 75
  frames looked at") though that tears. Now, without vsync, a frame longer than a refresh counts as a
  look that found the render running (`ogles2_display_auto_look`, `frame_us`); faster ones keep one
  buffer, and with vsync the screen's render starts at the refresh, so the old rule stays. Normal build
  781,168 bytes (sync 781,308). `m8-5` **386/0** (`ogles2-m8-5-20261207-162514`; `test_screen_auto` now
  with vsync, and without it two new checks), `m6-9` 4/0 (`-162411`: light frames 2,117 fps still on one
  buffer). Both demos switch at their first four looks, in 45 ms. **The developer watching Boing 2026
  at 1280x720, 30 s each: `auto` (35.7 fps) no tearing, twice; one buffer (36.1) tears; `auto` with
  vsync (one buffer kept, 30.0) no tearing.**
- **A program that leaves `ogles3.library` open keeps the old build in memory**, whatever is put into
  `LIBS:` (FBNeo, played during a first regression batch, left it open once a game, it seems; `Avail
  FLUSH` could not remove it until a reboot). A log that does not begin with "ogles3.library 1.1 init"
  after a flush shows it. That batch's runs (`-1556*` to `-1612*`) are not used.
- **The patched VideoCore.card is left out (the developer's decision, 2026-12-07):** it needs the
  card replaced and two reboots; ogles2pi3 measured the same flips on both cards.
- dEQP-GLES3 can now run on a screen of its own, where the buffers apply (it drew only in a Workbench
  window): `m8-2`'s `FULLSCREEN=1`, `--deqp-visibility=fullscreen` (`ports/deqp/src`).
- The log's "screen buffer 1 at ..., NOT in memory the GPU reaches" was wrong (the screen's own bitmap
  is in the card's memory, not in the device tree's RAM, and the GPU does write there): removed in
  step 5.

**Step 5, the texts and release 1.0.3 (2026-12-07, built and run on the A1200):** `OGLES3_RELEASE`
1.0.3, the library 1.1 dated 07.12.2026, 781,800 bytes (sync 781,940); `v3dglslc3` is 1.0.2's, byte for
byte. `ogles3.doc` (`ENV:OGLES3/Buffers`, the tag, `aglSwapBuffers`), `<libraries/ogles3.h>`, the
ReadMe's "New in 1.0.3" (the buffers, the storage buffer fix of step 2) and the texts that name the
release.
- **A window changed under the buffers, one bug found and fixed:** `m8_draw`'s new `test_screen_window`
  moves a context from a Workbench window to one that is all of its private screen, back, and there
  again, with three buffers and `auto`. The second time the library took the full-screen window for an
  ordinary one: a copy and one buffer. Once a screen has been through `ChangeScreenBuffer`, its going
  behind another puts its embedded `BitMap` into its RastPort and RasInfo, the same pixels by another
  pointer, while its windows keep the first (a program with Intuition alone shows it; without
  `ChangeScreenBuffer` the pointers stay). `window_is_screen` compared the pointers, now the pixels'
  addresses (`same_pixels`). The test also sends the screen behind and to the front while the program
  draws (Amiga+M). **`m8-5`, sync build: 402/0** (`ogles2-m8-5-20261207-180145`; before the fix
  `-175318`, 394/4: two of the four were the test's own pointer comparison, and its second full screen
  passed wrongly).
- **The release's library:** `m6-9` 4/0 (`-180506`; way 5 2,332 fps, so step 1's open point stays as it
  was). Quake III as in step 4, one run each: one buffer 47.7 fps, `auto` 44.8, three 44.9 (`-180607`,
  `-180715`, `-180824`). **SDL2's full screen** (`m6-3`, `testgles2` at 640x480): three buffers flip,
  60.2 fps (`-181026`); one 1,918 (`-180928`).
- **Quake III's current build costs more with three buffers (2026-12-07, asked by the developer):**
  `m6-5` still carries the fork's `5e6a9ea` (2026-10-29), so its figures here and in step 4 are that
  game's. The installed build 298 (`Stuff:Quake3-GLES3`, `quake3-gl2` 1,764,236 bytes), 1920x1080, the whole timedemo `four`,
  sound off, two runs each in turn (`ogles2-quake3-298-20261207-183247`): 1.0.2 72.6 and 72.5 fps, one
  buffer 72.5 and 72.3, **three 57.3 and 57.1, `auto` 57.3 twice**; with Paula sound, one run each, one
  66.7, three 56.4. So 1.0.3 is as fast as 1.0.2 by default, and three cost 21 %: most frames are
  faster than the 60 Hz refresh, which is their limit.
- **`auto` stays as it was: one that goes both ways was built, watched and dropped (2026-12-07, the
  developer's decision).** 1.0.3's `auto` puts 298 on three buffers at its first four looks (the first 16
  or so swaps, while it loads) and keeps them, 57.3 fps though the game averages 72 on one; the texts
  say so. The other one, without vsync: three while the frames' average over half a second is over a
  refresh, else one; from three, one buffer tried for a tenth of a second and kept if the frames are 5 %
  under a refresh; the three buffers kept, the frames drawn into the one on display, so that only the
  first change costs 100 ms. Its checks passed (`m6-9` 9/0 `ogles2-m6-9-20261207-190854`, `m8-5` 402/0
  `-191003`) and 298 ran at 63 to 68 fps (`PROBE=-`: 67.9 `-191615`; one buffer 71.3 `-191508`, 1.0.2
  70.9 `-191734`), with two to four frames of 36 to 57 ms (`-191349`) that one buffer does not have
  (`-191917`). **The developer watching 298 at 1920x1080, the demo four times: tearing with one buffer
  (71.1 fps, `-194803`) and with that `auto` both times (63.2 `-194910`, 65.0 `-195132`, about half of
  the frames on one buffer); none with three (57.3, `-195020`).** A game around the display's rate
  tears as soon as `auto` leaves three, so there is no way back.
- **`auto` leaves loading out (2026-12-08, the developer's request, after 1.0.3; ogles2pi3's
  `DEVELOPMENT_PLAN.md` §7.2 has the traces behind it):** a frame in which the program made a texture image
  it did not have, compiled a shader or linked a program (`au_load`) is not looked at, unless 250 in a row
  do, and one over 100 ms does not count as longer than a refresh. `m6_vsync` way 11 has three checks more
  (the loading one failed before); all of `m6-9`'s pass, `m8-5` 404/0 (`ogles2-m8-5-20261208-000939`). Boing
  2026 and Boing Ocean still switch at their first four looks: 35.4 fps against 35.8 on one buffer, 20.8
  against 21.0 (`ogles2-demos-20261208-000939-fullscreen`). Not run: Quake III 299 with it. **No more work on
  `auto` (the developer's decision): who sees tearing sets three buffers.** The test programs and the
  library ran with another name inside (`oglesT.library`, the same length): FBNeo had left the installed
  one open, and exec keeps one library of a name.
- **The newer library wins (2026-12-08, the developer's request, after 1.0.3; as `OGLES2Open` in ogles2pi3):**
  `OGLES3Open` and `OGLES3OpenVersion` (`client/ogles3_open.c`, the import library) read the `$VER` of a copy in
  `PROGDIR:libs/` or `PROGDIR:` and try it first when its version.revision is above the installed one's (in
  memory, else `LIBS:`'s file); at the same version the installed one, as before. On the A1200, with libraries
  built as 1.1 and 1.2 under another name (`oglesT.library`) and a small program: the program's 1.2 before an
  installed 1.1, also with that in memory unused; the installed 1.2 before the program's 1.1 and 1.2; the
  program's when none is installed; with 1.1 held open by another program 1.1, and `OGLES3OpenVersion(1, 2)`
  fails. Programs get it when linked again: 1.0.3's archives in `release/dist/` do not have it (`ogles3.doc`,
  GettingStarted and the ReadMe say so or describe the next SDK).
- **`m6-5` has the released build 298** (`ports/ioq3/sources.sh`, `ioq3_game`: its repository's
  `Quake3-GLES3-298.lha` at tag `build-298`, the shaders with it; the old game's 680 in
  `tests/a1200/m6-5/cache` removed), and starts from the game's default settings: without a
  `q3config.cfg` of its own it read the installed game's.
- **Quake III has the buffers in its menu (2026-12-07, the developer's request; in ioq3-amiga, its
  build 299, packed with 1.0.3's library and released as `build-299`; `m6-5` has it now: 71.4 fps at 1920x1080,
  `ogles2-m6-5-20261207-210537`):** System >
  Graphics > Screen Buffers, `r_screenBuffers`, by `OGLES3_CCT_PISTORM_BUFFERS`. On the A1200 with 1.0.3's library, timedemo `four` at 1920x1080, one run
  each: one buffer 71.2 fps, two 46.7, three 57.1 (with vsync 57.4), one with vsync 55.3. Changed in the
  menu to three, two and one, the context made again each time, no flip refused. The package from its own
  drawer, its library copied to `LIBS:`: all 213 programs from its `shaders/`, 71.2 fps, three buffers 57.1 (640x480: 59.6); the A1200's
  installed older library (764,736 bytes) ignores the tag, 71.0.
- **The library is 1.2 in release 1.0.3 (2026-12-07, the developer's decision):** 1.0.1's to 1.0.3's were all
  1.1, so a program could not tell them apart, and Quake III 299 took an older one in `LIBS:` before its own
  in `libs/`. New in the import library: `OGLES3OpenVersion(version, revision)`, which passes over an older
  one as `OGLES3Open` does one of another ABI; `OGLES3Open` is as before (programs built with this SDK still
  run on 1.1). The compiler has its own revision now (`OGLES3_COMPILER_REVISION`, 1), so `v3dglslc3` stays
  1.0.1's byte for byte, and the caches with it. (`OGLES3_VERSION` on a program's compile line, as the autodoc
  had it, never did anything: the opener is in `libogles3.a`.) Quake III asks for 1.2, else takes what there
  is. All of 1.0.3's archives and 299 rebuilt. On the A1200 with 1.1 (19.11.2026) in `LIBS:`, 299 from its own drawer,
  1920x1080: its own 1.2 loaded, three buffers 57.2 fps, one 70.7; with 1.1 held open by another program, 1.1
  and no buffers, 69.0; with 1.2 in `LIBS:` and none in `libs/`, three buffers 57.4. Not run: the rest of the test set with the rebuilt library, whose only
  change is the number.
- **The test packages put the installed `OGLES3Cache:` back (2026-12-07):** the 22 `Run-M1` scripts that point it
  at their `cache/` removed the assign at their end, so until a reboot the station had none; now
  `SYS:OGLES3Cache` (Install-ogles3's) is assigned again if it exists. The lines were tried on the A1200 by
  themselves. A run stopped halfway still leaves the package's.
- Not run: SDL2's own change between window and full screen (Ctrl+Return could not be sent from the
  station); `auto` keeping one buffer for want of the card, gic400 or the task. The GLES2 set and dEQP
  were run in step 4, before `same_pixels`, and not repeated.
- **Released (2026-12-07, the developer's word):** 1.0.3's archives in `release/dist/` (the demos zip is
  1.0.2's with `libs/ogles3.library` and the version in its ReadMe replaced; not run again on the A1200),
  `es32` pushed, and the GitHub release `v1.0.3`, the first there since `v1.0`.
- **1.0.3's archives rebuilt with Boing Fluid Storm (2026-12-08, the developer's request):** the work of
  2026-12-03 (Boing Fluid Storm prebuilt, the Workbench icons by `release/make_icons.py`, Boing 2026's draw
  variants, the demos zip built by `build_release.sh`) rebased onto 1.0.3, and `build_release.sh dist` run
  in a worktree at `v1.0.3` with only `es32`'s `release/` (not `ogles3.doc`) and `LICENSE` over it, so the
  library is 1.0.3's without the loading change above: `ogles3.library` and `v3dglslc3` byte for byte
  those of the archives of 2026-12-07, in the demos zip too. The SDL archives kept. The SDK no longer
  has `proto/ogles2.h` and `libraries/ogles2_dispatch.h`: leftovers of 2026-10-28 in the old build
  directory's `gen/include`, which the Makefile no longer writes. Not run on the A1200. The GitHub
  release `v1.0.3` has them too (2026-12-08, the developer's request: the four and `SHA256SUMS`
  replaced, the SDL archives kept; all seven the same as `release/dist/`), and its Downloads table
  says nine examples and five demos.

**Release 1.0.2 (2026-12-02, the developer's call: the archives in `release/dist/` brought up to
`es32` for the swap behaviour below).** `OGLES3_RELEASE` 1.0.2; the library stays 1.1, dated
02.12.2026 (765,480 bytes, `$VER: ogles3.library 1.1 (02.12.2026)`), as 1.0.1's rebuild of
2026-11-27 kept it: `v3dglslc3` is 1.0.1's own, byte for byte (`$VER` 1.1 (19.11.2026);
`build_release.sh` checks only the version.revision), so compiler ids, users' caches and the demos'
shipped variants stay. A new revision would have needed a new compiler build, so a new stamp and
every cache recompiled. `<libraries/ogles3.h>` says libraries before release 1.0.2 ignore the swap
tag. The ReadMe's "New in 1.0.2" (the swap behaviour; the compute dispatch fix, already in the
rebuilt 1.0.1 archives); README.md, Install-ogles3, GettingStarted, ReadMe-SDL, SDL.md and
ogles3.doc name 1.0.2. The demos zip is 1.0.1's with only `libs/ogles3.library` replaced (no shader
or variant key changed); `build_release.sh dist` deletes every `ogles3-*.zip` in `release/dist/`,
the demos zip included, so it is kept aside first. `SHA256SUMS` lists all six. The library is
6c2206a's, run below (`m8-5`, `m1-1`, Quake III). **The demos zip on the A1200**
(`ogles2-demos-20261202-220532`; the developer's `LIBS:ogles3.library` renamed for the run and put
back after, `LIBS:v3dglslc3` theirs): `00-version.txt` 1.1 (02.12.2026), each of the nine logs
"the colour destroyed by aglSwapBuffers (the default)", no compile (all 120 links from `shaders/`;
the one "compiler:" line names it for the cache drawer), no error. Boing 2026 33.1 fps (ES 2.0 way
56.3), Boing Ocean 48.9 (56.7), Boing Swarm 101.1 (15.3), Juggler 84.6, MODERN 30.4, ES 2.0 way
16.5 (no screenshots: that none needs the colour kept is from reading them, below).

**The colour undefined after aglSwapBuffers (2026-12-02, the developer's task; built and run on
the A1200).** A program that does not clear its colour each frame (Quake III never
does) made every frame's first job load the whole picture into the tiles: 8 MB a frame at
1920x1080. Now a context has a swap behaviour, EGL's `EGL_SWAP_BEHAVIOR` (EGL 1.4, 3.5.6: "The
initial value of EGL_SWAP_BEHAVIOR is chosen by the implementation"; 3.9.1: "The contents of
ancillary buffers are always undefined after calling eglSwapBuffers. The contents of the color
buffer are undefined if the value of the EGL_SWAP_BEHAVIOR attribute of surface is not
EGL_BUFFER_PRESERVED"): destroyed, as phone drivers give it, or preserved. Destroyed, the swap
marks the default framebuffer's colour discarded for its next job, as
`glDiscardFramebufferEXT(GL_COLOR_EXT)` with no job open did (`frame.c`, `ctx->swap_preserve`;
`default_discarded`, `job_noload`); a mid-frame flush keeps its colour and framebuffer objects are
not touched. Chosen by `OGLES3_CCT_PISTORM_SWAP_BEHAVIOR` (aglCreateContext2, and aglSetParams2 from
the next swap on; `OGLES3_SWAP_PRESERVED` 0x3094 and `OGLES3_SWAP_DESTROYED` 0x3095, EGL's values;
another value is `OGLES3_CCE_BAD_TAGS`), else `ENV:OGLES3/SwapPreserve` 1 or 0 (as `OGLES3/MSAA`:
for a program built without the tag), else destroyed, **but preserved for `OGLES3_CCT_BITMAP`**:
an application's bitmap is the program's, which may draw into it between frames and presents it
itself. The library's own displays are written by the GPU alone (a screen of its own and a window
that is all of its screen show what the GPU stores; the window copy's bitmap is read only by the
ClipBlit), with one exception: **glBlitFramebuffer into the default framebuffer writes the bitmap
on the CPU and relied on the next job loading it**, so `ogles2_fbo_write` now takes the discard
back (it was already wrong after a program's own discard). The log says which applies
("aglCreateContext2: the colour destroyed by aglSwapBuffers (the default)"). `ogles3.doc`
(ENVIRONMENT, aglCreateContext2, aglSwapBuffers, aglSetParams2) and `<libraries/ogles3.h>` describe
it. Tests: `m8_draw`'s `test_swap_behavior` (destroyed, a blit at a frame's start stays under that
frame's first draw; preserved, a frame drawing one corner keeps the rest); `m1_clear`'s depth-only
frame now asks for preserved (it asserted the old behaviour) and each kind then runs its default.
`m6-5`'s Run-M1: `PROBE=`, `PRESERVE=`, `CLEAR=` (`r_clear`), `q3config.cfg` deleted before each
run, and `Stuff:Quake3-GLES2` tried when `Q3DATA` has no game (the second A1200's drawer;
amigent-ctl passes no `:` in a script's arguments).
- **A1200 (2026-12-02, through amigent with this machine's own wrapper; the build in `LIBS:` for the
  runs, the developer's own put back after):** `m8-5` 351/0 (`ogles2-m8-5-20261202-155628`), `m1-1`
  59/0 (`ogles2-m1-1-20261202-155642`: the log names destroyed for the own window, the application
  window and fullscreen, preserved for the bitmap). The control, the library without the blit
  fix: `m8-5` 349/2, exactly the two new checks (`ogles2-m8-5-20261202-164103`: the blit's red lost
  under the old picture's blue).
- **Quake III (`m6-5`, renderergl2, timedemo `four`, 1920x1080, 400 frames, `SPEEDS=1`):**
  destroyed 15.26 and 15.31 ms a frame (65.5, 65.3 fps; the warm-up 15.31), preserved
  (`PRESERVE=1`) 16.64 and 16.54 ms (60.1, 60.5 fps): **1.3 ms a frame, 8% more frames**; the
  render's own 7.40-7.45 ms against 8.48-8.50 (`ogles2-m6-5-20261202-163652`, `-163758`, `-163057`,
  `-163202`). Probe C at job 256 (520 frames: 400 of them are only 238 jobs, the loading's
  included): "discarded, not loaded" against "loaded" (`-163903`, `-163522`). The task's 67.4 and
  72.2 fps (the game discarding at its frame start, `r_discardColor`) came from a build not in this
  repository or the fork (`5e6a9ea` is the fork's head): not reproduced; the same gain, 7% there.
- **Screenshots at frame 400:** destroyed against preserved differ in 392-661 pixels, two runs of
  one setting in 305-350, all of them in the same five or six tiles of the top 64-pixel row
  (text that changes with timing); no tile whole, as an unloaded tile would be. With `r_clear 1`
  (the game clears every frame) 392 (`-163308`, `-163414`). Those two runs were slower, 19.97 and
  21.49 ms: Quake III's clear comes with its depth mask off (left from its 2D drawing, likely), so
  `clear_partial` draws it as a full-screen rectangle (render 11.5 and 13.0 ms against 7.4)
  instead of the tile buffer's clear, and preserved loads the colour under it. A masked-off depth
  bit could be dropped from a clear instead: not done (another change).
- **Who would see a difference (the tests and ports here, read, not all run):** dEQP's GLES modules
  never set `EGL_SWAP_BEHAVIOR` (only `modules/egl`'s preserving tests do, explicitly): they run
  under each driver's default, destroyed on phones; the Amiga platform swaps in `postIterate`
  between iterations (not run now: the developer's call). The test packages clear every frame or
  use `OGLES3_CCT_BITMAP` (`m4_setbitmap`, `m5_fbo`, `m6_share`, `m7_copy`, `m8_draw`), but for
  `m1_clear`'s check above. Quake III (renderergl2 here: no framebuffer objects on this port; and
  renderer1 through gl4es) draws every pixel and never clears: the gain. Doom 3 clears every frame
  (`r_clear 2`). The demos clear, or draw the whole window (Juggler MODERN, Boing Ocean's composite).
  SDL says the back buffer is undefined after a present; its tests clear. glmark2 clears. gl4es
  programs that draw into the front buffer or only part of the picture would show undefined
  pixels where they did not draw: none among those run here; `ENV:OGLES3/SwapPreserve 1` for one.
  **Recommendation: destroyed as the default** (nothing here needs preserved but an application's
  bitmap, which keeps it).
- Quake III's screenshots (`shot0000.tga`) stay out of git, as all screenshots: the results
  folders hold the rest.

**A dispatch copied back every storage buffer an earlier dispatch had bound (2026-11-21, found by
the ES 3.2 demo Boing Sand, `C:\GitHub\ogles32demos\boingsand`).** `buffer.c`'s `storage_range`
called `gpu_written` for each storage block of a dispatch, so a buffer with `cs_written` (any
earlier dispatch's binding, readonly blocks too) had its words byte-swapped back into the shadow
on the 68k before every dispatch, which then reads the words anyway. Boing Sand's 4.6 MB grains
buffer, bound by several dispatches a frame, cost 20 to 50 ms each time: its automaton's two
dispatches took 100 ms with an empty grid; without the buffer bound, 1.5 ms. Now `storage_range`
settles only transform feedback's job and an imageBuffer's 8/16-bit texels; an earlier dispatch's
words are read where they lie and `cs_written` stays, so the CPU's or a draw's next use copies
back as before. A1200, Boing Sand 640x480 (the same build of it), this library loaded by path
beside the installed 1.1 (`boingsand LIB=`), its first 700 frames with `TIMING`: 4.9 -> 18.6 fps
(grains pass 22 -> 5 ms, automaton 100 -> 1-11 ms). `m8_draw`'s `test_compute`: a check that a
dispatch reads what the dispatch before wrote and the CPU then reads both. **Run on the A1200
(2026-11-27, `m8-5` with the package's library and compiler put into `LIBS:`, `LIBS_INSTALL=1`'s
way; ES 3.1 contexts): 349 checks, 0 failed** (`m8_es31` 105, `m8_draw` 244 with the new check;
`tests/a1200/results/ogles2-m8-5-20261127-164223`). Still marked written: readonly
storage blocks (the CPU or a draw then copies back for nothing; the compiler's block flags would
be needed). **In the 1.0.1 archives (`release/dist/`, 2026-11-27):** rebuilt with this fix, still
named 1.0.1 and the library still 1.1 (19.11.2026; `Install-ogles3` deletes an installed one before
copying, so it replaces 1.0.1's). The library is 764,596 bytes (1.0.1's sources with only this
`buffer.c` give the same file byte for byte; 1.0.1's sources alone build 1.0.1's 763,228 here). The
`v3dglslc3` in them is 1.0.1's own, taken from its archive (no compiler change since; a new build
would have a new stamp, so a new compiler id and every cache and the demos' shipped variants
recompiled). The hand-made demos zip kept aside and only its `libs/ogles3.library` replaced;
`SHA256SUMS` lists all six. `build_release.sh` reads the PiStorm3D SDK from `PISTORM3D_SDK`
(`/mnt/c/GitHub/pistorm3d/SDK` on the second machine).

**Release 1.0.1 (2026-11-19, the developer's call: the archives in `release/dist/` brought up to
`es32`, named 1.0.1).** The library and `v3dglslc3` are 1.1 (19.11.2026): the installer's
`Version` checks and the compiler's `$VER` say so, so `Install-ogles3` and `OGLES3Open` take them for
newer than 1.0. Programs built with the 1.0.1 SDK need 1.1 (43 entry points more than 1.0's, and
`OGLES3Open` refuses a smaller function table): GettingStarted and ReadMe-SDL say so. The ReadMe's
"New in 1.0.1" names what a 1.0 user gets (the ES 3.2 plan's extensions, the vsync wait, 16-bit
uploads, the render chain, the cache per compiler, `ENV:OGLES3/Version`); fixes of things 1.0
never had (the draw path's slowdown, sample shading, stencil textures in ES 3.0 contexts) are not
listed. README.md says that the complete conformance runs are 1.0's and 1.0.1's only of the
groups its changes touch. `build_release.sh dist sdl` made five archives;
`ogles3-1.0.1-demos.zip` is made by hand as 1.0's was: 1.0's with the 1.1 library, the ReadMe's
version, and ten shader files more. The demos are unchanged since 1.0, but run from 1.0's archive
with 1.1 Boing 2026 compiled draw-time variants of four programs (`.v3dx`, 9 s; their keys changed
since 1.0) and Boing Ocean six shader checks (`.v3ds`, 20 ms each), into `T:`, lost at each reboot.
Those ten (the same names with the 1.1 compiler and the one before) are in the zip's `shaders/`
now. New package `tests/a1200/demos`: the release's demos archive unpacked as a user has it, each
demo 150 frames the ES 3 and the ES 2.0 way (Juggler also MODERN), a log each; run
`ogles2-demos-20261119-161524` (the 1.1 compiler in `LIBS:`, those files gone from `T:`): no
compile in any of the nine (each log's one "compiler:" line names it), Boing 2026 33 fps (11
while compiling), the rest as before. `SHA256SUMS` lists all six. Also in it: `destroy` clears a texture's stale bits as it clears
`rendered` (a deleted texture's 16-bit levels were expanded for nothing by its `before_change`;
found by the review of ogles2pi3's port plan).
**The 1.0.1 archives rebuilt for their texts (2026-11-21, the developer's request; library and
compiler unchanged):** the authors named "Ladislav Vojnic (ladislawv), Aleksandar Vojnic (R-Typer)"
(README.md, release/ReadMe at its top and in Credits, ogles3.doc's AUTHORS, LICENSE's copyright
line); release/ReadMe laid out anew (a contents list, numbered sections, the examples one to an
entry, the 1.0-beta1 note in "5. Upgrading"; "no geometry shaders" corrected to ogles3.doc's "no
OpenGL ES 3.2 contexts and no tessellation shaders"); "OpenGL ES 3.1+" where a text names what the
library is or offers (README.md, ReadMe, Install-ogles3, GettingStarted, ReadMe-SDL, ogles3.doc's
PURPOSE), "3.1" kept where it is a version a program asks for or reads (the 20/30/31 tag, GL_VERSION),
the core's own (366 entry points, "every function of OpenGL ES 3.1"), the conformance lists, and the
two demos written for ES 3.1. `build_release.sh dist sdl` made five; it clears `release/dist/`, so
the hand-made demos zip was kept aside and given the new LICENSE and its ReadMe.txt's "3.1+" in place;
`SHA256SUMS` lists all six.

**Quake III before and after 2026-11-19's work (the same day).** renderergl2's timedemo (1,260
frames; `tools/perf/q3cmp.sh build`'s `ogles2-q3o3`, the data at `Stuff:Quake3-GLES2`, run with
`amigent-ctl run`: `runpkg` takes no `:` in a script argument), the library in `LIBS:`, alternating
after a warm-up: `es32` at 5f1559b (before the upload fixes and the render chain) 91.6, 91.6, 91.6
against 1.0.1's 92.3, 92.1, 92.1 fps. (ogles2pi3 with the same upload fixes ported: first 1.2 %
slower, then, with the order of each pair reversed and each step's build timed, 0.5 % over nine runs
each, inside the run-to-run spread: the first run of a pair is faster, the station slowing over a
session. Its `PI3_PLAN.md`.)

**16-bit texture uploads (2026-11-19, a user's report: `C:\- CPP\ogles3
fix\bug2`).** `glTexSubImage3D` of 256x256 tiles into a 1024x1024x4
array: RGB565, RGB5_A1 and RGBA4 3.7 times slower a texel than RGBA8
(ogles2 1.3 as slow), also with RGBA/UNSIGNED_BYTE data, so the cost was
the 16-bit store. The reporter's test is `tests/perf/upload_test.c`,
package `tests/a1200/upload` (`Run-M1 SIZE= REPS=`). Timed by stage on the
A1200 (a build with clocks around each, not kept), a 16-bit format's 64
tiles: `pack` (RGBA8 copy to the 16-bit texels, a texel a word store) 50
ms, the RAM copy's `memcpy` 20, `convert` 20, the CPU's UIF tiling 12
(already on the block path below). Three changes:
- `v3d_hw.c`: the UIF block path (`v3d_store_uif_blocks`, was
  `v3d_store_uif32_blocks`) for 2-byte texels too (a block 16x8 of them; a
  block row is still 32 bytes of the source), with `v3d_uif_fast_check`
  comparing both sizes, with and without XOR, against the general path.
- `texture.c`: `glTexSubImage2D` and `3D` convert into the RAM copy where
  the box goes (no temporary and copy), and `store_box_from` stores from
  there with its stride; when the type is the texture's own packing (5_6_5
  into RGB565, 4_4_4_4 into RGBA4, 5_5_5_1 into RGB5_A1) the GPU's copy
  takes the application's words byte-swapped two a long (`swap16_row`),
  not packed back from the RAM copy (the same bits: 8-bit channels
  expanded from 5, 6 or 4 bits keep them on top). (Replaced by the second
  step below: the words kept as the level's exact texels.)
- `pack`'s 16-bit formats two texels a long store (`PACK16`), for the
  other cases (RGBA bytes into a 16-bit texture, glTexImage2D's whole
  levels).

Measured (`ogles2-upload-20261119-130921`, measure pass, 64 tiles):

| format, data | before | after |
|---|---|---|
| RGBA8, RGBA bytes | 70 ms (59 Mtexel/s) | 74 ms (57) |
| RGB565, 5_6_5 | 203-211 ms (20) | 60 ms (70) |
| RGB5_A1, 5_5_5_1 | 226-230 ms (18) | 66 ms (64) |
| RGBA4, 4_4_4_4 | 214 ms (20) | 63 ms (67) |
| RGB565, RGB bytes | 221-232 ms (18) | 100 ms (42) |
| RGB5_A1 and RGBA4, RGBA bytes | 209-217 ms (19-20) | 95-101 ms (42-44) |

dEQP-GLES3's `texture` list after it (`ogles2-m8-2c-20261119-131523`):
5,831 passed, none failed, 64 not supported, as on 2026-11-18.

A 16-bit texel then cost less than an RGBA8 one but a byte still more
(136 MB/s against 221): the RAM copy is RGBA8 for every format, 16 MB
written for 4 M texels whatever the texture.

**The second step (2026-11-19, the developer's request: a byte as fast as
RGBA8's, and glTexImage2D too).** The 16-bit packings join the exact
texels (`raw_fmt`, `raw_texels` swapping words): a level given in its own
packing keeps the words as the GPU stores them (`raw[]`), the GPU's copy is
stored from there (`store_box` already took `raw[]` first), and its RGBA8
RAM copy is left behind them (`OGLES3Face.stale`) until something reads
it: `fresh_level` expands it with `convert`'s tables (the same bytes as
converting the application's texels), from `sync` (every reader goes
through it: `before_change`, the reads, glCopyImageSubData, the views) and
from `ogles2_texture_read`'s RAM path. The uploads and `upload_all` skip
the expansion (`before_change_ex`, `sync_ex` with `expand` FALSE): a box
written into a stale level from other data (RGBA bytes) goes into the RAM
copy and is packed into `raw[]` (`raw_pack_box`, now for RGBA8-class levels
too), which stays the level's truth. glTexImage2D (`set_level`'s
`later`: stored once, from `raw[]`) and glTexImage3D take the same path. The
first exact texels of a blank level are zeros (`MEMF_CLEAR`), not packed
from its RAM copy. A level whose `raw[]` goes (a new level, a render,
`ogles2_texture_rendered`) drops its stale bit; `generate_tfu` now marks
its levels through `ogles2_texture_rendered` (it kept their exact texels:
a later store would have taken the old level's), and the CPU's
glGenerateMipmap drops a replaced level's exact texels (the same, latent
for the float formats). `swap16_row` byte-swaps with `ror.w #8; swap;
ror.w #8; swap` (Emu68).

| 64 x 256x256, measure pass | RGBA8 | RGB565 | RGB5_A1 | RGBA4 |
|---|---|---|---|---|
| glTexSubImage3D (`20261119-142222`) | 75 ms, 218 MB/s | 45 ms, 183 | 45 ms, 181 | 48 ms, 171 |
| the same, 256 tiles (`-142245`) | 220 ms, 297 MB/s | 112 ms, 292 | 109 ms, 301 | 111 ms, 296 |
| glTexImage2D, drawn once each (`-142222`) | 90 ms, 176 MB/s | 36 ms, 218 | 37 ms, 210 | 36 ms, 217 |

A byte now costs what an RGBA8 byte does (16-bit glTexImage2D less): the
64-tile glTexSubImage3D's gap is each new layer's first exact texels (2 MB
cleared, once; RGBA8's RAM copy is cleared at glTexStorage3D, under
"create"). RGBA bytes into a 16-bit texture stay at 96-103 ms (convert and
pack). The 16-bit levels' RAM copy is still allocated (RGBA8, every reader
expects it): the time is saved, not the memory (the exact texels add 2
bytes a texel). `upload_test IMAGE` is the glTexImage2D case (Run-M1's
step 2).
**`OES_texture_stencil8` in ES 3.0 contexts (found by the second step's
dEQP run, 2026-11-19).** dEQP-GLES3 `fbo` failed
`completeness.renderable.texture.stencil.stencil_index8` ("checked as
complete, expected incomplete"): the m8-2c package's library is an `ES3=1`
build (ES 3.0 contexts), whose GL_EXTENSIONS lacks the extension (it is
`EXT_ES31`), but glTexImage2D, glTexImage3D and glTexStorage took
`GL_STENCIL_INDEX8` / `GL_STENCIL_INDEX` all the same. Not the upload
change: the committed HEAD built with `ES3=1` failed it too. The earlier
m8-2c runs that passed it (`20261119-000112`, `-125323`) ran ES 3.1
contexts: an installed ES 3.1 library in `LIBS:` won over the package's
(run them with `LIBS_INSTALL=1`; the log's "OpenGL ES 3.x" line says which
ran). Fixed: `stencil8_refused`, GL_INVALID_ENUM outside ES 3.1 contexts.

ogles2.library 1.x (`C:\- CPP\ogles2`) has the same path and is not
changed here. An earlier "no change" measurement was a stale library: a
dEQP run stopped with Ctrl-C left ogles3.library open (`open (count 2)` in
the log), so `Avail FLUSH` kept the old one; rebooted.

**Plan: ogles2pi3's two speedups into ogles3 (2026-11-19, the developer's
request; not begun).** From `ladislawv/ogles2pi3`, branch
`ogles2pi3-beta2` (`C:\- CPP\ogles2pi3`), commits 78d6b58 and f25dfaf.
ogles2pi3 splits its library into V3D and VC4 backends and ogles3 does
not, so nothing merges with git: both are written again into ogles3's
`draw.c`, `job.c`, `fbo.c`, `share.c` and v3dcore, from the net change
`git diff 429b11c f25dfaf` (429b11c the commit before them). Its other
speed work since the split is VC4's or the test station's. Checked
against both trees' code (the line numbers below are ogles3's at 2deb7ff).

**A. Kept index copies** (78d6b58's first part; a day). An element buffer
of `GL_STATIC_*` usage read as 16-bit indices gets a little-endian GPU
copy of the whole of it, kept as one of the buffer's copies; a draw whose
indices need no rebasing reads them there instead of copying, swapping
and rebasing them into its job (ogles3 makes that copy once a job: `struct
index_copy`, `d->ic`, in `draw_arrays` after `mark(ctx, 5)`). Measured in ogles2pi3 with
SA68 on the Pi 4: indices 1.42 -> 0.02 ms a frame. (78d6b58's Quake III
88.4 -> 91.4 fps was a run of an installed 1.3, as f25dfaf's note says; on
the build Quake III gave 88.0: it gains little.)
1. `buffer.c`: `ogles2_buffer_index_copy(ctx, b)`, as ogles2pi3's
   (`git show 78d6b58 -- ogles2/buffer.c`) with ogles3's names: a free slot
   of `b->copy[]`, else `drop_copy(&b->copy[0])`;
   `v3d_mem_alloc(ogles2_device(), &c->mem, (b->size & ~1UL) + 4)`; the
   bytes swapped by pairs; `c->type = GL_ELEMENT_ARRAY_BUFFER` (no
   attribute's type, so `ogles2_buffer_copy`'s lookup never matches it),
   `c->convert = 0`, `c->serial = b->serial`, `c->used_job =
   ctx->job_serial`, **and `b->copied = TRUE`**: ogles3's `patch_copies`
   looks at a buffer's copies only when `copied` is set (`buffer.c` 708),
   and with it a `glBufferSubData` or `glCopyBufferSubData` retires the
   copy (no `convert`: `drop_copy`, freed after its last job; ogles2pi3
   has no such flag). Not for a stream buffer (`ogles2_buffer_stream`,
   which counts `GL_STATIC_READ` and `_COPY` as static too), a mapped one,
   one without data or under 2 bytes. A GPU write into the buffer
   (transform feedback, storage, image stores) bumps its serial when read
   back (`gpu_written_now`, `texels_back`), so a copy of an older serial is
   never used. No cache call: the flush cleans the whole data cache
   (`job.c` 863, `clean_all`).
2. `draw.c`: `struct elements` gets `buf` and `offset`; `draw_elements`
   sets them where it takes the element buffer (`ogles2_buffer_element`,
   the original `indices` argument as the offset), 0 for client indices.
3. `draw_arrays`, before the vertex data (the arrays read from `first`): the
   direct path when all of: `el && el->buf`, `el->type ==
   GL_UNSIGNED_SHORT`, `itype_gl == GL_UNSIGNED_SHORT` (no widening for
   `gl_VertexID`), an even `el->offset`, `(ULONG)first == el->min` (no base
   vertex: `draw_elements` passes `first = lo + basevertex`, `el.min =
   lo`), no `gd` (GPU-read or indirect), not `ogles2_draw_rare` (feedback,
   counts), and every array the program reads (`p->slot_attrib`, enabled)
   a static buffer (`ctx->array[g].buffer && !ogles2_buffer_stream`). Then
   `count = first + count`, `first = 0` (static arrays are addressed
   `base + first * stride`, `draw.c` 1727: they start at the copy), and at
   the indices `idx_addr = copy + el->offset`, `idx_size = count * 2`,
   past the `ic` copy. Primitive restart stays right (the index 0xFFFF is
   not rebased; the packet's restart bit as before). Instanced arrays
   (divisors) are static buffers too and start at instance 0 anyway.
4. Measured with a drawbench test of its own (`tests/perf/drawbench.c`,
   e.g. `draw_static_indexed`: static vertex and element buffers):
   drawbench's draw tests read stream buffers, which never take this path.
   Then Quake III (m6-2, m6-5), Probe P's "indices" stage.
5. Checked: dEQP-GLES3 `draw`, `instanced`, `primitive_restart`,
   `vertex_arrays`, `buffer`; dEQP-GLES31 `draw_base_vertex`,
   `draw_indirect`; dEQP-GLES2 `draw`; m5-1, m8-5.

**B. The render chain** (78d6b58's queue as f25dfaf replaced it; 3-5
days). A job flushed while this context's last render still runs is binned
at once and its render written to the render thread's queue behind the
running one (the hardware holds one queued: up to two renders on the GPU;
a third job waits for the older). Measured in ogles2pi3: SA68 at 1920x1080
with framebuffer-object effects 18.1 -> 15.1 ms a frame (then the GPU is
the limit); Quake III chains nothing. Pieces:
1. **v3dcore** (its five files differ from 429b11c's only in
   `V3D_RETIRE_MAX` and `g_v3d_cl_generation`: f25dfaf's hunks nearly as
   they are). `v3d_context.h`: the control-list arrays [3] (`binning_mem`,
   `render_mem`, `tile_list_mem`, `state_mem` and their buffers), slot [2]
   allocated at the first chain (`v3d_context_alloc_slot2`, about 8 MB;
   freed in `v3d_context_free`), `slot2_ready`, `last_slot` (78d6b58's
   `queued_slot` unused by f25dfaf: not ported); its comments of two slots
   and "GPU execution strictly serial" rewritten. `v3d_frame.c`:
   `v3d_frame_retire_upto(device, frame, seq)`, `v3d_frame_retire` its call
   with `render_seq`. `v3d_submit_timeout.c` 166: done once the count has
   passed the wanted one modulo 256, `(v3d_u8)(currentFrameCount -
   lastFrame - 1) < 128` (with two renders in flight it may be one short
   or two past).
2. **`ogles3_internal.h`**: the context's `pend_seq`, `pend_ta` and the
   older render's `pp_active`, `pp_frame`, `pp_serial`, `pp_seq`, `pp_fb`
   (`pp_tg` only for `target_dma`, a no-op: not needed); `job_own_pools`,
   `no_queue`, `n_queued`, `n_chain_waits`;
   `ogles2_fbo_want_own_pools`. ogles2pi3's backend hooks
   (`job_can_queue`, `job_seq`, `job_retire_upto`) become static functions
   of `job.c`.
3. **`job.c`**: `job_own_pools` at the job's start (in `ogles2_job_begin` at
   `ctx->job_fb = ctx->draw_fb`, 238, only when `draw_fb` and its target
   were made); `pp_done` (the
   older render's blocks retired up to `pp_seq`, `ogles2_fbo_rendered` of
   `pp_fb`) called by `ogles2_job_finish` before `after_render`, which
   waits for `pend_frame` only (renders run in order); `no_queue` from
   `ENV:OGLES3/NoQueue` (not OGLES2: ogles3's variables), read once and
   logged; `can_queue` (not with probe S, `OGLES3_PROBE_SEMAPHORE`; not
   when `build_slot == last_slot`; slot [2] allocated or refused, logged);
   `end_slot` (after a chained submission `3 - s - last_slot`, else the
   other of 0 and 1; `last_slot = s`). In `ogles2_job_flush` (1007-1208):
   the decision before anything else, from what the job's start found (a
   first version deciding after `ogles2_fbo_target(…, TRUE)` failed m5-1 in
   ogles2pi3): an open job, `ctx->pend`, an object job or the frame's end,
   **`may_defer(ctx, fb != 0)`** (ogles3's refuses a `job_storage` job,
   also an object's: its caches are cleaned in `after_render`), not
   NoQueue, **not `ctx->job_xfb` (H2)** and **no binning-stage texture or
   block read (H1)**, below; neither render on the context's pools (else
   `ogles2_fbo_want_own_pools` and no chain this time); `can_queue`. Then
   re-checked after `ogles2_fbo_target(…, TRUE)` (1057: pools made anew, or
   the running render's: an ordinary job), after `take_gpu` (1063: `pend`
   gone or `pend_done` set by another task: ordinary; two renders already
   on the GPU: wait for the older, `n_chain_waits`, `pp_done`; that wait
   failing: `ogles2_job_finish`, ordinary), the binning at once, and inside
   the binning's success (after `v3d_frame_render_submitted`, 1119) the
   chained submission: `pend` to `pp`, the new job `pend` with `pend_frame
   + 1`, `pend_seq = v->frame.render_seq`, `pend_ta`; ogles3's
   `g_v3d_cl_generation++` and `frame_active = FALSE` kept. The deferred
   path sets `pend_seq` and `pend_ta` too (1128-1132); a binning failure of
   a job that was to chain finishes the older first (1166).
   **`v->build_slot = 1 - v->build_slot` (1145 and 1187, the latter also
   the probe-S and failure paths) becomes `end_slot`: with slot [2] it
   would give 255.** Comments of `list_room` (644-649), `take_gpu`,
   `ogles2_job_finish` (930-932: "one past ours at most") rewritten.
4. **`fbo.c`**: `want_own_pools` in the object (after `pool_tiles`, 110);
   `pools()` 1658 `if (tiles <= mine && !fb->want_own_pools)` (ogles2pi3's
   `fbo_v3d.c` 91: part of the chain, not in its `ogles2/` diff's obvious
   files); `ogles2_fbo_want_own_pools` (logged once); `before_fb_change`
   (312-318), `before_rb_change` (321-335) and
   `ogles2_fbo_texture_changing` (351-357) also for `pp_fb` while
   `pp_active`.
5. **`share.c` 98**: `ogles2_job_user` also matches `pp_serial` while
   `pp_active`. Without it every caller of `ogles2_job_user` and
   `ogles2_job_uses` takes the older render for finished: queries'
   counters and results (`query.c` 216-220, 297-309), fences (`sync.c`
   92-100), buffer renaming and waits (`buffer.c` 180-182, 213-215,
   720-721, 745, 1085, 1128), textures' `before_change` and the TFU
   (`texture.c` 444-468, 6696-6698), deferred frees (`share.c` 115).
   `texture.c` 3439-3442 (`image_writes_done`) for symmetry. Already right
   (they call `ogles2_job_finish`, which then waits for both):
   `glReadPixels` and CPU clears (`frame.c`), `blit.c` 338, `copy.c` 72,
   `compute.c` 374, `texture.c` 4162 and 6360-6366, `fbo.c` 1661.
6. `context.c`: the chained jobs' count in the closing timing lines.
**Two hazards ogles2pi3 has not met** (before the chain no binning ran
beside a render: the flush began with `ogles2_job_finish`): **H1**, a
binning-stage variant (`OGLES3_VARIANT_CS`, `_GS_BIN`) that samples a
texture or reads a block the running render writes would read it before
it is written: a per-job flag set by `draw.c` when a binning-stage variant
has TMU, uniform block or image uniforms, and no chain with it set (the
built-in image's `no_textures` is 0, so test the recipes, not that);
**H2**, transform feedback: the new job's binner writes the feedback
buffers' words, which `ogles2_buffer_words` reuses in place without
asking whether a running render reads them (`buffer.c` 1081-1084): no
chain with `ctx->job_xfb` (the counts alone, `job_counts`, are the
binner's only: fine). Not affected: the vsync work (a4f6ab7 changed
`display.c` and the HVS's counter, not V3D's render count or `job.c`);
`ogles2_xfb_gpu_counts` (read after the binning, which the chain still
waits for); the retire change of 5653559 (its flush and finish wait for
both; the list now holds three jobs' blocks, its thresholds reached
sooner); the cache invalidation now during a render (as Mesa's kernel
does). minigl.library submitting more than 127 renders while ours waited
would fool the modulo test (the old test could misjudge at a wrap too).
**Test:** ogles2pi3's `tests/m8_queue/m8_queue.c` (its own 640x480 screen,
a 64x64 object cleared to a colour of its frame each frame and drawn,
every second frame `glReadPixels` of the centre checked, a context
destroyed with a job chained, a second context's memory back within 4 KB;
step 2 with NoQueue as the control) with `OGLES3*` names, in a package of
its own (m8-1 to m8-6 are ogles3's: `tests/a1200/m8-7`), its Makefile rule
as `rtt_churn`'s; added: a vertex shader sampling the texture the previous
object job rendered (H1) and transform feedback into a buffer the previous
job drew from (H2). Then m5-1, m7-6, m2-5, m6-8, m8-5, m8-6, vsync-3 and
vsync-4 (tearing), drawbench, Quake III, rtt_churn; dEQP-GLES3 `fbo`,
`occlusion_query`, `sync`, `transform_feedback`, `texture.vertex`,
`state_query`; dEQP-GLES31 `geometry_shading`, `texture.multisample`,
`sample_shading`, `copy_image`, `compute`, `synchronization`,
`draw_indirect`, `image_load_store`; dEQP-GLES2 `fbo`. With
`LIBS_INSTALL=1` (an installed library wins: the trap that made 78d6b58's
Quake III number a 1.3's).

**A, done and measured (2026-11-19): not taken.** Written as above (with
one change: the job's index copy looked up first, a direct one remembered
in it with `sub` `0xFFFFFFFF`, so that only a miss calls buffer.c) and
measured against the same build without the direct path, two new
drawbench tests (`draw_static_indexed`: static vertex and element buffers,
the same indices each draw; `draw_static_meshes`: 64 static meshes in
turn, more than the job's 16 index copies, as a scene of models). The
path works (Probe P's "indices" stage 1.19 -> 0.28 us a draw on the
meshes) but the vertex stage pays 0.65 us for it (the array loop, the
lookup, the call), so the meshes gain about 0.25 us (2%, within the
noise), and the repeated draws lose about as much (`draw_static_indexed`
7,350 -> 7,400-8,000 ns, `frame_mix` 556-569 -> 517-545). ogles3 already
had what made it worthwhile in ogles2pi3 1.4: its indices copied once a
job (`struct index_copy`) two to a long word, and its ranges kept
(`struct index_range`): a new mesh's draw is mostly the index scan (3.6
us of "checks"), which the direct path does not save. The library change
reverted; the two drawbench tests kept.

**Order:** B next.

**B, done (2026-11-19; the regression run not finished).** Written as
above: a third control-list slot (`v3d_context_alloc_slot2`, 4 MB + 64 KB
+ 32 KB + 4 MB), a job queued behind a running render (`pend` and `pp`,
`job_end_slot`, `v3d_frame_retire_upto`), the render wait on the frame
count modulo 256 (`v3d_submit_timeout.c`), objects drawn into with tile
pools of their own (`want_own_pools`), and the two hazards: a job whose
binning reads through the TMU (`job_bin_tmu`, from the variants'
`tmu_reads`, H1) or writes transform feedback (`job_xfb`, H2) is not
queued. `ENV:OGLES3/NoQueue` turns the chain off. Test `tests/m8_queue`,
package `m8-7` (the run, H1 and H2, then again with NoQueue): 5 of 5,
58 jobs queued a context, the memory given back; a build without the
H2 condition drew 58 of 60 frames wrong, so the test sees the hazard.
The regression run before it was stopped (the 16-bit upload report
first): `m8-5` 348, `m6-8`, `m6-10`, `m7-2`, `m7-3`, `m7-4`, `m7-6` pass;
`m8-6` 500 iterations; `m2-5` all 14 pictures the same; GLES2 `fbo` 705;
`m5-1` and `m6-6` one memory check each (-27.9 MB: the on-target
compiler started during the test, no job queued there; to be confirmed);
dEQP-GLES3 `texture` 5,831 passed, none failed (with the upload fix).
**The demos with the chain and without (2026-11-19, 1.0.1's library; `ENV:OGLES3/NoQueue` set or
not, 600 frames each, the order on, off, off, on; the demos archive's package):** Boing 2026 33.58
and 33.54 fps against 33.03 and 33.05 (1.6 % faster with it), Boing Ocean 48.92 and 48.89 against
46.13 and 46.16 (6 %), Boing Swarm 75.5 and 75.6 against 75.6 and 75.5, Juggler 76.6 all four,
Juggler MODERN 28.8 and 28.8 against 28.9 and 28.8: the chain helps the demos that render into
textures before the frame (several jobs a frame), costs nothing in the others. Nothing of B left to
run. **`m5-1` again (2026-11-19, 1.0.1's
code):** compiling on the Amiga 256 PASS and 1 FAIL, "destroy returns the memory (-27862400 bytes
difference)", the log showing the compiler server started for the test's first shader
(`v3dglslc3 SERVER`, 19 MB, resident from then on); compiling on the PC (`BRIDGE=1`, no compiler
started there) 257 PASS, 0 FAIL (`ogles2-m5-1-20261119-230941` and `-230954`). So the earlier
m5-1 and m6-6 failures were the compiler's start, not a leak; the memory check counts what the
compiler keeps.

**The dEQP groups the day's changes touch, on 1.0.1's code (2026-11-19, evening; each package's
library in `LIBS:`, `LIBS_INSTALL=1`; the shaders compiled on the PC):** the render chain (every
job's submission; its two hazards), the 16-bit uploads and their stale RAM copies, stencil textures
refused outside ES 3.1, `destroy`'s stale bits; not the shaders, the API checks or the rest of the
lists, which none of them reach. None failed: dEQP-GLES3 (`m8-2c`, ES 3.0 contexts)
`occlusion_query` 62/62, `fence_sync` 10/10, `transform_feedback` 987 passed and 333 not supported,
`state_query` 952/952, `multisample` 32 passed and 32 not supported, and the day's earlier `texture`
5,831 and `fbo` 2,025; dEQP-GLES31 (`m8-3c`) `texture` 2,048 and 521 not supported,
`geometry_shading` 198 and 9, `sample_shading` 18 and 10, `compute` 195/195, `synchronization`
104/104, `draw_indirect` 203 and 18, `image_load_store` 747/747; dEQP-GLES2 (`m7-1`) `fbo` 705 and 4
quality warnings, `texture` 783 with its 24 known failures. Each as its last run before (the GLES3
`transform_feedback` had none complete). The GLES3 sync group's list is `fence_sync`, not `sync`
(the earlier batches named it `sync`, which a_run.sh skips without a word: no such list).

**Item 9, geometry shaders: stage A, the compiler and the file
(2026-11-16).** The plan for item 9, in four stages: (A) the compiler
compiles a geometry stage and the file holds it; (B) the library reads it
(`glCreateShader(GL_GEOMETRY_SHADER)`, the link request, the program
queries); (C) the draw: Mesa's `v3dx_draw.c` with a geometry shader (the
geometry shader state record and its `TESSELLATION_GEOMETRY_*` params, the
VPM sizes with one, `v3d_compute_vpm_config`), the adjacency primitives;
(D) layered rendering (`glFramebufferTexture`, `gl_Layer`). **A, done and
checked on the PC:** `v3dglslc` takes a `.geom` between a pair
(`vs.vert gs.geom fs.frag`; `link_gs_src` for a request), its key-state
draws use the geometry shader's input primitive alone, with its vertices
(the fragment shader's class comes from its output); the writer stores
the driver's geometry and geometry binning variants (VARIANT stages 2 and
3: `struct v3d_gs_key` and `v3d_gs_prog_data` field by field), the
geometry stage's `STAGE_PARAMS` (stage 3, after the others: files without
one keep their layout), a third sampler index per uniform, and feature bit
5 (FORMAT.md); `v3dp_dump.py` reads them. A vertex + geometry (triangles
in, a strip of 3 out, a uniform) + fragment program: its file holds
vertex, vertex binning, geometry, geometry binning and fragment variants,
the vertex key's used outputs the geometry stage's inputs. The library
refuses such a file until stage B (an unknown feature bit). **The request
protocol, done (stage B's first part):** a geometry shader rides in front
of any link op's link state (`V3DGLSL_GEOM_MARK`, "GEOM <length>
" and
its bytes, then the rest as before: `take_geometry`), the serve paths now
pass `bindings` for `LINK`, `LINK32` and `LINK_A2C` too (only the GEOM part
is read there), and `V3DGLSL_COMPILE_GEOMETRY` (12) checks one alone. A
`SERVE` request of the program above wrote a file identical to the command
line's; the bridge's 31 programs as before. Both compilers rebuilt.

**Stage B, done (2026-11-16, built; the reader not run anywhere):**
- `ogles3_internal.h`: `OGLES3_GL_STAGES` (3: vertex 0, fragment 1,
  geometry 2) sizes the per-stage arrays (`sampler`, `cbuf_words`,
  `cbuf_template`, `stage_nblocks`/`stage_block`, `stage_nsblocks`/
  `stage_sblock`, the program's `cbuf`, `cbuf_le`, `cbuf_ver`);
  `OGLES3_VARIANT_GS` 2, `_GS_BIN` 3; a variant's `gs_simd_width`,
  `gs_out_prim`, `gs_invocations` (its `uses_pid`, `num_inputs`,
  `writes_psiz`, `input_slots`, `vpm_output_size` the others'); the image's
  `geometry`, `gs_src` and the GEOMETRY section's layout. The built-in
  program's image is a designated initializer now (it was positional: a
  field more shifted it).
- `v3dp.c`: feature bit 5, stage 3's `STAGE_PARAMS` and block maps
  (`stage_slot`), up to three storage places, the third sampler index,
  VARIANT stages 2 and 3 (`OGLES3_GS_KEY_BYTES` 84), the `GEOMETRY`
  section (16: in, out, vertices, invocations; FORMAT.md).
- `program.c`, `compiler.c`: `glCreateShader(GL_GEOMETRY_SHADER_EXT)` in
  ES 3.1 contexts, its compile check (`V3DGLSL_COMPILE_GEOMETRY`), `p->gs`
  (attach, detach, `glGetAttachedShaders`, `GL_ATTACHED_SHADERS`, its
  release), the link (a vertex and a fragment shader with it, not
  separable: logged), the hash (stage 3 after the vertex shader), the
  requests' link state with the geometry shader in front (`geometry_state`,
  kept as the image's `bind_src`: the draw-time, 32-bit and
  alpha-to-coverage compiles carry it; `ogles2_compile_program_wide`/`_a2c`
  take link state now), `GL_GEOMETRY_LINKED_VERTICES_OUT`, `_INPUT_TYPE`,
  `_OUTPUT_TYPE`, `GL_GEOMETRY_SHADER_INVOCATIONS`. The compiler: a
  `LINK_BOUND` whose link state was the geometry shader alone links as
  `LINK`; `-L` lists the geometry limits (64 input and output components,
  16 texture units, 256 vertices, 1024 total components, 16352 uniform
  components, 15 blocks, 32 invocations, 32 images, no atomic counters or
  storage blocks); both rebuilt. Draws with such a program stay
  `GL_INVALID_OPERATION` (its stages 0x19, not 0x11) until stage C; the
  extension is not offered yet.

**Stage C, done (2026-11-16, built; not run):** `draw.c`.
- A draw with a geometry program: its mode one the geometry shader's input
  takes (`gs_takes`; the adjacency modes, accepted by the entry points in
  ES 3.1 contexts, `draw_mode_ok`, only with one: else
  `GL_INVALID_OPERATION`); the fragment variant's class the geometry
  output's; the vertex and binning variants the non-point ones; the
  precompiled variants only (`es3_variants` keys the vertex outputs on the
  fragment inputs: skipped).
- The geometry and geometry binning variants (`ogles2_image_variant`),
  their code, their uniform streams (`write_uniforms`: a variant's
  constant buffer by `var_slot`, its texture states by `var_row`, the
  geometry stage's in a second `struct tex_states` of the draw's,
  `OGLES3Draw.gs_tst`, its row 0, so the common draw's stays as it was),
  their UBO copies, spill area, images and textures (`ubo_copies`,
  `spill_area`, `image_states`, `texture_states` take a variant count and
  the geometry stage).
- `vpm_gs`: Mesa's `compute_vpm_config_gs` (half the VPM, else all of it;
  Gv, then the dispatch width lowered; the VPM size v3dcore reads from the
  core's IDENT1), for binning and rendering.
- `gs_records`: the geometry shader state record, the common params (the
  output format, the instances) and the bin and render shader params
  (the GS segment size and pack mode, Gv), V3D 4.2's bit layout from
  v3d_packet.xml, 36 bytes before the shader state record
  (`shader_record`'s block, not cached as a template); the record's Ve
  fields, the primitive id flags (Mesa's), the point size by the geometry
  output; VCM_CACHE_SIZE's Vc and GL_SHADER_STATE_INCLUDING_GS (66) patched
  into draw_packets' bytes (`gs_packets`).
- (Done since: the 32-bit-sampler, alpha-to-coverage and draw-time
  variants of geometry programs, 2026-11-16/17.) (Transform feedback, indirect and GPU-read draws:
  done 2026-11-16, below; the draw-time variants and
  `GL_PRIMITIVES_GENERATED` too, below that.)

**Geometry shaders with transform feedback and indirect draws (2026-11-16,
built; not run on the A1200).**
- **The compiler** (`v3dglslc.c`, `capture_tf`): the feedback layout from
  the geometry shader when the program has one (Mesa's `get_tf_shader`,
  `v3dx_emit.c`), not the vertex shader's (which has none then: a
  geometry program's file had no `TRANSFORM_FEEDBACK` section, so
  `glBeginTransformFeedback` refused it). The geometry binning variant
  outputs the fed-back varyings already (Mesa's key from `tf_outputs`).
  Both compilers rebuilt.
- **Counting** (`xfb.c`): what a geometry shader writes is not known on
  the CPU. As Mesa (`v3d_read_and_accumulate_primitive_counters`), the
  binner's counts are read back: a geometry draw that feeds back gets a
  job of its own (draw.c flushes an open job that fed back first), the
  job is flushed after it (`ogles2_xfb_after_gs_draw`), and
  `PRIMITIVE_COUNTS_FEEDBACK`'s primitives written (word 5, stored and
  zeroed at each job's end now: `STORE_PRIMITIVE_COUNTS_AND_ZERO`) advance
  each buffer by that many primitives of the begun mode and count in the
  primitives-written query; a sentinel the CPU puts there tells a job
  that did not bin (none written). One wait for the binner per such draw.
- **Rules** (`ogles2_xfb_draw_ok`): with a geometry shader, its output
  (points, line strip, triangle strip) must be the begun mode
  (`GL_INVALID_OPERATION`), and no room is checked (ES 3.2 12.1.2: the
  binner stops at each buffer's end). The specs: the geometry binning
  variant's points with or without their size (its key's
  `per_vertex_point_size`).
- **Indirect and GPU-read draws** (`draw.c`): `indirect_packets` patches
  the geometry stage's VCM_CACHE_SIZE and `GL_SHADER_STATE_INCLUDING_GS`
  as `draw_packets`' users do (`gs_packets`); the other GPU-read draws
  (vertices or indices a shader wrote) use the common packets. Commands
  the CPU reads were drawn already (`indirect_command` calls the common
  draw).
- **Tests:** m8_draw `test_geometry` (ES 3.1 contexts; `program()` attaches
  `<name>.geom`): `es32gsd` (triangles moved right by the geometry
  shader) drawn directly, by `glDrawArraysIndirect` and from es31gpu's
  GPU-written vertices and command; `es32gsx` (points to quads, `g_val`
  and `g_pos` fed back: 3 points then 1, the second draw appended after
  the binner's count, 8 primitives in the query, a triangle's values in
  any order); a mode mismatch refused; `es32gs` into a layered 2D array
  (layers 0 and 1 drawn, 2 and 3 kept). `compare_v3dp.sh` compiles the
  geometry programs too: host and m68k compilers 37 of 37 identical. vamos:
  m8_es31 68 of 68, m8_es3 33 of 33. Not run on the A1200 yet.

**`GL_PRIMITIVES_GENERATED` and geometry programs' draw-time variants
(2026-11-16, built; not run on the A1200).**
- **The query** (`query.c`, ES 3.1 contexts): a third kind beside occlusion
  and primitives written (`kind`, `slot`), `ctx->gen_active` while one is
  active. Each draw counts its primitives (`draw.c`, as Mesa): on the CPU
  from its mode and count times its instances (`prims_of`, Mesa's
  `u_prims_for_vertices`), or, when only the binner knows them (a geometry
  shader's draw; one with primitive restart; a command the GPU wrote), the
  binner's: such a draw gets a job of its own and its counts are read back
  (`ogles2_xfb_gpu_counts`, word 4 "written" of `PRIMITIVE_COUNTS_FEEDBACK`,
  the counters' enum in v3d_packet.xml; `ogles2_xfb_job_end` stores the
  counts at the end of a job that fed back or holds such a draw,
  `ctx->job_counts`). With `GL_RASTERIZER_DISCARD` a draw is still made
  while the query runs (it counts, CFG_BITS draws nothing). The library's
  own draws count none (`ogles2_query_pause` sets `ctx->query_paused`; the
  clears now pause for this query too).
- **Draw-time variants of a geometry program** (`draw.c` `es3_variants`
  with a `struct gs_pick`; `variant_key.c` `ogles2_vk_gs_want`/`_fits`, a
  geometry key's outputs where a vertex key's are, its point size at 81):
  the fragment variant keyed as before (the primitive class the geometry
  output's), the geometry variant on the fragment variant's inputs (Mesa's
  `v3d_update_compiled_gs`) and the geometry stage's 32-bit samplers
  (`sampler_bits(..., 2)`, `bits[2]`), the geometry binning variant on
  those samplers, the vertex variant on its own (its outputs the geometry
  stage's inputs, as compiled). What is missing is asked for in one
  `COMPILE_VARIANT` request (a fragment variant with the geometry variant
  `KEY_OUTPUTS_FROM_FS`, then the others). The program's cached choice
  holds five variants now (`var[5]`, `var_code[5]`, `var_bits[3]`); `try_x`
  checks a geometry variant's uniform blocks against the geometry stage's.
- **The compiler:** `v3dp_key_parse` reads geometry keys (`get_gs_key`), the
  variant loop compiles them (`KEY_OUTPUTS_FROM_FS` for a geometry key
  too), and Mesa patch **0019** lets `v3d_compile_variant` take the
  geometry stage (`bind_gs`). Checked on the PC: es32gs's own keys with a
  32-bit sampler bit set, through `-x`, made a `.v3dx` of a fragment,
  geometry (outputs the fragment inputs), geometry binning and vertex
  variant, stages 0x19 and feature bit 5 (the library's loader takes
  that).
- **This machine's Mesa tree** stopped `apply_mesa_patches.sh` at 0015
  again: its copy said `ogles2.library` in a comment where the
  repository's patch (since the rename) says `ogles3.library`. The tree's
  comment made the repository's; every patch now reports present, 0019
  applied; Mesa, both compilers (`replay.py` 908 of 908, `build_m68k.sh`)
  rebuilt; `compare_v3dp.sh` (es32gst added) 39 of 39 identical.
- **Tests:** m8_es31 the query's state (begun, current, twice, its result
  0, another target's name): 72 of 72 under vamos; m8_draw
  `test_geometry`: es32gst's geometry stage reads an RGBA32F texel (a
  draw-time geometry variant with a 32-bit sampler), es32gsd into an
  RGBA32F target (a draw-time fragment variant), and the query (es32gsx's
  3 points: 6 triangles from the binner, es3flat's triangle: 1 from the
  CPU, 7 in all). Not run on the A1200 yet.

**Stage D, done (2026-11-16, built; not run): layered rendering, and the
extension offered.**
- `fbo.c`: `glFramebufferTextureEXT`/`OES` (new entries, `gen/api.txt`):
  a level of a 3D texture, cube map, 2D or cube map array or multisample
  array is attached layered (`OGLES3Attachment.layered`, face 0), of any
  other the level's one image; `GL_FRAMEBUFFER_ATTACHMENT_LAYERED`;
  `GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS` when some attachments are
  layered and some not, or the layered colour ones are of two targets;
  `GL_FRAMEBUFFER_DEFAULT_LAYERS` (at most 256). A job's layers
  (`OGLES3Target.layers`, `fb_layers`): the fewest of its layered
  attachments' (`ogles2_texture_layers`: faces, layers, a cube map
  array's layer-faces, a 3D level's slices), the default layers without
  attachments, at most 256 (`NUMBER_OF_LAYERS`' eight bits; also
  `GL_MAX_FRAMEBUFFER_LAYERS`); each layered surface's `layer_stride`
  (`face_stride`, a 3D level's slice size: `face_gpu`'s steps); tile pools
  by layers (Mesa's `v3d_job_allocate_tile_state`); every layer marked
  rendered.
- `job.c`: `NUMBER_OF_LAYERS` the job's layers; the render list's
  configuration once, then per layer (Mesa's `emit_render_layer`) a
  generic tile list loading and storing that layer's images, its tile
  list base a layer of tiles on in the tile allocation, the supertile
  configuration, the two dummy tiles and its supertiles. `draw.c`:
  `QUNIFORM_FB_LAYERS` (35, which a geometry shader writing `gl_Layer`
  reads) the job's layers (`ctx->job_layers`).
- Offered in ES 3.1 contexts: `EXT_`/`OES_geometry_shader` and
  `_geometry_point_size` (`context.c`); the geometry limits (`state.c`,
  `v3dglslc -L`'s), `GL_LAYER_PROVOKING_VERTEX` `GL_UNDEFINED_VERTEX`;
  `glUseProgramStages` takes `GL_GEOMETRY_SHADER_BIT` (a separable program
  has no geometry stage). A program with `gl_Layer`, `invocations = 4` and
  `gl_PointSize` compiled on the PC.
- **Not yet:** a big layered job may overflow the render list (64 KB:
  supertile coordinates per layer; dropped and logged, `any_overflow`).
  Every layer of a layered framebuffer is loaded and stored by each job
  into it. (Layered depth and stencil: done 2026-11-16, next entry; a
  renderbuffer beside a layered attachment stays `_LAYER_TARGETS`, as the
  extension says.)

**What is left on `es32` (2026-11-16): nothing this GPU and its Mesa
driver can do.** The last three gaps are written (below: program
pipelines with a geometry stage; `glCopyImageSubData` of depth, stencil
and multisample images; a buffer's words and texels kept in step). One
program of the vertex and fragment stages around a geometry program of its
own is an invalid pipeline by ES 3.2 7.4.1 (as Mesa says, "Program is
active for multiple shader stages with an intervening stage provided by
another program"): `pipe_validate` says so too, a draw
`GL_INVALID_OPERATION`; v3dglslc prints a pipeline's validation message
when Mesa refuses a key-state draw through it. Not possible on this GPU
and its Mesa driver: RGB32 buffer textures, `EXT_gpu_shader5`,
tessellation (so no ES 3.2 context), ASTC HDR and 3D.
**dEQP-GLES31's "To run" groups on the A1200 (2026-11-16, evening; amigent,
`BRIDGE=1 tests/a1200/a_run.sh m8-3`, the programs compiled on the PC).**
After the fixes below, none failed: `geometry_shading` 198 (9 not
supported), `texture.border_clamp` 601 (23: no `OES_texture_float_linear`,
V3D 4.2 filters no 32-bit floats), `srgb_texture_decode` 7 (14: the
`EXT_texture_sRGB_R8`/`RG8` formats), `shaders.framebuffer_fetch` 44,
`texture.multisample` 55 (102: 4 samples only), `blend_equation_advanced`
102, `sample_shading` 20, `separate_shader` 223 (40: GLSL ES 3.20),
`state_query` 1,095 (236), `debug.negative_coverage` 1,377 (117: ES 3.2
contexts, tessellation, `EXT_gpu_shader5`), `texture.texture_buffer` 351,
`texture.filtering.cube_array` 200, `texture.format` 178,
`texture.specification` 236, `texture.gather` 435 (396: `EXT_gpu_shader5`),
`copy_image.non_compressed` 7,835 of 7,835. This dEQP has no
`draw_buffers_indexed` group (`state_query.indexed` covers its state);
dEQP's `--deqp-case` takes no `*` inside a name (the cube array groups by
name). Fixed on the way:
- **v3dglslc crashed on `textureSize()` of a buffer texture** (290 of
  `texture_buffer`'s cases): its key-state draws bound no texture for
  buffer, cube map array or 2D multisample array samplers (Mesa's sampler
  view NULL, `get_texture_size` read it). `more_samplers` has them now.
- **texelFetch decodes sRGB whatever `SKIP_DECODE` says**
  (EXT_texture_sRGB_decode; Mesa's `textures_used_by_txf`): `UNIFORMS`
  flags bit 4 (FORMAT.md), `OGLES3_UNIFORM_TXF`, `OGLES3_TEX_TXF` into
  `ogles2_texture_state` (the records' sampler version's top bit).
- **A pipeline's interface blocks matched by type** (Mesa's `validate_io`
  compares `interface_type`): `INTERFACE_TYPES` hashes the block's identity
  and array size too (a member's order, a block against a variable).
- **64 combined texture units** (four stages of 16, as Mesa sums them with
  a geometry stage; dEQP wants 64 with `EXT_geometry_shader`), in every
  context version and `gl_MaxCombinedTextureImageUnits`.
- `glGetInternalformativ` of `GL_TEXTURE_2D_MULTISAMPLE_ARRAY`;
  `glGetTexLevelParameter`'s `GL_TEXTURE_BUFFER_*` 0 for other targets;
  KHR_blend_equation_advanced's errors for empty draws too.
- **Compressed copies within a view class** (ES 3.2 table 8.27: R11 and
  signed R11, ETC2 and its sRGB, each ASTC size and its sRGB):
  `compressed_class`. `m8_es31` (vamos) checks each class's pair and a
  refused one between classes. (The 22:09 run's 76 refusals,
  `ogles2-m8-3-20261116-220903`, were the library installed before.)
- **ASTC's small levels: v3dcore's power-of-two padding from the block
  size** (2026-11-17), as Mesa's `v3d_get_dimension_mpad(dim, 1, block)`:
  `v3d_texture_alloc_mipchain` padded the texels' power of two, the same for
  blocks of 1, 4 and 8 but not ASTC's 5, 6, 10 and 12, so levels 2 on of a
  130x124 ASTC 5x4 texture were laid out where the TMU did not read them
  (the error colour; dEQP's sRGB ASTC level-2 failures). `m8_draw`'s ASTC
  levels test (8 levels, linear and sRGB, copies within the class): all
  right on the A1200, `m8-5` 345 checks, none failed.
- **`glTexStorage2D`/`3D` of compressed formats** (ES 3.0 8.18; none was
  accepted): zeroed blocks, as `glCompressedTexImage2D` keeps them; found by
  `m8_draw`'s new ASTC levels test (run on the A1200 since: `m8-5`, 345
  checks, none failed).
- The program cache is not keyed on the compiler: after a compiler change
  `Stuff:amigent/work/ogles2-m8-3/cache` must be emptied (the reruns of
  `srgb_texture_decode` and `separate_shader` read the old files until it
  was).
**`copy_image.compressed` after the ASTC fix (2026-11-17): 584 passed, none
failed, 392 not supported** (3D targets: no sliced 3D ASTC), in two parts:
stopped after 863 cases (`ogles2-m8-3-20261117-120441`) and resumed from the
case cut off (`-134615`, list `cirest`). A stopped run resumes so: its
group's cases from the last one without a result, from the package's
`caselists/<group>.txt` (dEQP's order), into
`tests/a1200/out/extra-lists/<name>.txt` (not in git; `m8-3/build.sh` copies
them into the package), then `ARGS="LIST=<name> NAME=<name>"`.
**dEQP on the Pi's free ARM cores (Core 3 SDK 1.4, investigated
2026-11-17).** `C:\- CPP\Core3_SDK_1.4`: an Emu68 kernel with a service
on Core 3 (and Core 1, a second coprocessor) and `core3.library`: an
Amiga program loads an AArch64 big-endian module (`.c3m`) and calls its
kernels, which work in place on Fast RAM (the same byte order and
addresses), about 10x the emulated m68k; no AmigaOS on those cores, 64-bit
pointers there (the shared blocks are 32-bit fields), C++ with
`std::vector` and the like, a heap the program hands over, **exceptions
fatal**, no global constructors; each kernel may have an m68k twin of the
same source. **The A1200 has it:** `LIBS:core3.library` 1.4, `C3Info`
`RESULT OK`, Core 1 too.
- **Where dEQP's time goes** (`pc_sample` over 150 cases of dEQP-GLES3's
  `shaders-builtin_functions`, its programs cached; `nm` of
  `deqp-gles3`): 90.5% in dEQP's own code, 0.3% in ogles3.library, and
  every sample "ready": the CPU, never the GPU or the compiler. The
  precision checks' interval arithmetic in doubles
  (`tcu::FloatFormat::convert/round/ulp`, `tcu::Interval`,
  `BuiltinPrecisionTests::...::applyMonotone`), libnix's software
  `ldexp`/`frexp`/`scalbn`/`modf` (14%), `deSetRoundingMode` and
  `deGetRoundingMode` (6%: the FPU's rounding mode changed per
  operation), `printf` (4%). That group was the longest of the run (1,347
  of its 1,637 cases in about 70 minutes; dEQP-GLES2's 59 groups 101
  minutes in all). `copy_image`'s were dEQP's too (decoding, reference
  images, comparing: 90% of an array case, above).
- **What could move to the ARM cores**, by gain against work:
  1. **The built-in functions' precision check** (`glsBuiltinPrecisionTests.cpp`
     with `tcuInterval`, `tcuFloatFormat`): a module of that code; dEQP
     on the m68k runs the shader and reads its outputs, a kernel builds the
     same case from its name and checks every value (the inputs and outputs
     in Fast RAM), returning the failures for the m68k to log (`TestLog`
     is file I/O: not on Core 3). The check loop must not throw (a throw is
     fatal there); static objects with constructors must go. Core 1 can
     take half the values. The group could take a fifth of its time.
  2. **Reference images and comparisons**: `tcu::decompress` (pure
     functions, easy), `sampleTexture` for 2D, 2D array and cube views,
     `intThresholdCompare`/`fuzzyCompare`: flat parameter blocks of the
     level accesses (format, size, pitch, a Fast RAM address).
  3. The reference rasterizer (`rr`, `sglr::ReferenceContext`:
     `fragment_ops`, `fbo`, about a fifth of the GLES2/3 time): object-heavy,
     more work.
  - Not so: **all of dEQP on Core 3** with its GL calls served by the
    m68k through shared memory (the SDK's persistent kernels): the most to
    gain, but dEQP throws for every "not supported" case and test error,
    and exceptions are fatal on Core 3 (the SDK's runtime would need an
    unwinder: not this repository's), and it reads and writes files.
- **Without the ARM cores**, smaller: libnix's `ldexp`, `frexp`,
  `scalbn` replaced by the 68881's `fscale`/`fgetexp`/`fgetman` (in the
  port's `amiga-compat.cpp`), and `deSetRoundingMode` skipping a write of
  the mode already set: about a fifth of that group's time.

**Item 1, done: the precision checks on the ARM cores (2026-11-18;
`ports/deqp/c3/README.md`).** A second dEQP build, `C3=1 MODULE=gles3|gles31
bash ports/deqp/build.sh`, into `$B/deqp-<module>-c3`. Its packages are
`tests/a1200/m8-2c` and `m8-3c` (m8-2's and m8-3's, with that binary and
`bin/deqp-c3.c3m`; Run-M1 `VERIFY=1`). The plain build and m7-1, m8-2 and
m8-3 are left as they were: the plain `deqp-gles3` and `deqp-gles31`, rebuilt with the
changed `build.sh`, are byte for byte the ones m8-2 and m8-3 had on
2026-11-17.
- **How it works.** `patches/c3/0001-precision-checks-on-core3.patch`
  (applied for `C3=1` only) hands each case's values to the kernels after
  the shader ran: the inputs and outputs in Fast RAM, the case named by its
  function group and its own name. The values are split between Core 3 and
  Core 1, one module loaded per core, each with its own heap.
  `testStatement()`'s loop then logs only the values flagged there, so the
  log and the result are the same. After any failure there, it checks every
  value on the m68k, as the plain build does.
- **Making the module work.** The module is the same source with
  `DEQP_C3_KERNEL`, plus `tcuFloatFormat`, `tcuInterval` and delibs' maths.
  It needed three changes:
  - What it refers to and never calls is stubbed: 64 stubs (the test case,
    the log, libstdc++'s streams and exception classes).
  - glibc's libm sets `errno`, which is thread-local: musl 1.2.5's maths
    replaces it.
  - delibs' `toLower` and the derived functions' symbol names used C++
    locales and `std::ostringstream`: ASCII and `snprintf` replace them.
- **On the A1200 (23:27, before it went offline)**, all 24 cases of
  `dEQP-GLES3...precision.sin.*` passed, as on the m68k. 331,258 values
  were checked on the cores, 0.9 s on Core 3 and 0.9 s on Core 1. The run
  took 8.2 s, against 33.7 s with the checks on the m68k (the first try,
  when the setup kernel faulted on a locale stub). `VERIFY=1` did not take
  effect then (libnix's `getenv` reads nothing: the settings now use
  `GetVar`). The run with it (`precision.m*`, 174 cases) was cut off by the
  station going offline.
- **Checked on the PC** (`ports/deqp/c3/selftest/run.sh`), without the
  Amiga. Every case of every function at every precision (705) runs
  through the module under `qemu-aarch64_be`, loaded as core3.library
  loads it. It also runs through the same source built for the PC with
  glibc. Each case uses dEQP's inputs, with outputs at the reference
  intervals' midpoints, low and high ends:
  - No fault and no stub hit. The first run stopped at `smoothstep` on the
    `ostringstream` stub; it would have turned Core 3 off on the Amiga.
  - The same verdicts in all 3 x 705 cases.
  - The same references except in the last bits of `ldexp` highp with
    tiny or subnormal results (`exp2` in directed rounding: musl's `pow`
    against glibc's) and one `atan` vec4 value. Neither changes a verdict.
- **On the A1200, 2026-11-18 (the package of 01:39):**
  - `precision.m*` with `VERIFY=1`: 180 of 180 passed. 3,114,096 values
    were checked on the cores (16.2 s on Core 3, 15.2 s on Core 1), and
    the m68k's own check of every one differed on 0. Took 710 s.
  - The same 180 without verify took 110.7 s; with the plain m8-2, 667.0 s
    (its program cache warm, all passed): **6x**.
  - m8-3c, dEQP-GLES31's `precision.f*` and `ldexp` (144 cases: vertex,
    fragment and compute) with `VERIFY=1`: 108 passed and 36 not supported
    (`fma`: `GL_EXT_gpu_shader5`). 1,682,957 values were checked on the
    cores, and 0 differed from the m68k's check.
  - The regression run resumed with them (`a_regress.sh`, `C3=1`: m8-2c and
    m8-3c for dEQP-GLES3 and -GLES31).

**The regression run on the final library (2026-11-17, evening; paused
at 22:3x by the developer).** `tests/a1200/a_regress.sh`, every program
compiled on the PC:
- **The GLES2 regression set** with ES 2.0 contexts, none failed: `m5-1`
  257, `m6-6` 391, `m6-8` 121, `m6-10` 210, `m7-2` 66, `m7-3` 105, `m7-4`
  129; the corpus `m2-5` 0 differ; `m8-5` 348; `m8-6` 500 iterations.
  The set had failed 14 + 1 + 1 checks first: written for ogles2 1.x, it
  got ES 3.1 contexts (the default since 1.0, 2026-10-28; its last run
  was 2026-10-23), with ES 3's rules (depth textures read as (d, 0, 0),
  colour attachments of different sizes, the 43 compressed formats).
  Now **`ENV:OGLES3/Version`** (20, 30, 31) gives a context that asks for
  none its version (`context.c`, `release/ogles3.doc`), and the set's
  `Run-M1` scripts set 20 (unset at their end; `a_regress.sh` unsets it
  after each package too). `m6_ext`'s `GL_VERSION` check looked for 1.3
  (ogles2's release), now the library's name; `m2_texture` read 16
  compressed formats at most, now 64.
- **dEQP-GLES2 whole: 17,110 of 17,165 passed**, 27 failed: the 25 cube
  map texture cases and `vertex.texturecubelod` of --deviations-- (as on
  2026-10-30), and `shaders.swizzles...mediump_ivec2_rgrr_vertex`, whose
  program the PC's compiler ended on ("compile_bridge: the host compiler
  ended"): to rerun alone with its sources.
  - **Looked at on the PC (2026-11-18):** the bridge's request 510 (a
    link) ended after 7 ms. Two bridges were running then (the stray
    batch below). The compiler was the 2026-11-16 build, not rebuilt
    during the run.
  - The case's program as dEQP writes it (`swizzles.test`'s `in0.rgrr`,
    an `ivec2` from a float attribute, compared with a uniform `ivec4`)
    compiles and links on the command line. So the crash needs the
    request's state keys, or the compiler's state after the requests
    before it.
  - **The bridge now keeps such a request.** `compile_bridge.py` saves
    the frame as sent (`~/compile_bridge-crashes/`), sends it once more
    to a new compiler (the run goes on if that one answers), and
    `--replay FILE` sends a kept frame to a fresh one.
  - `--check` now sends the geometry programs' shader too (38 of 38
    identical; before, 32 and the 6 geometry ones differing).
- **dEQP-GLES3:** 32 lists (10,034 passed, none failed), then
  `shaders-builtin_functions` 1,347 of 1,637 when paused.
- **Resumed 2026-11-18 with m8-2c (`C3=1`), running:** the group's last
  290 passed; then `shaders-builtin_variable` to `state_query`, 36 lists,
  20,240 passed and none failed (until 14:38, `swizzle_math_operations`'
  544 from its second run); `texture` and on in progress.
  - **The A1200 froze once (14:13)** in `shaders-swizzle_math_operations`
    after 423 of its 544 cases, at `vector_divide.mediump_vec3_x_x_fragment`
    (its shader compiled, its program not: the log's last line; the
    bridge's requests all answered, no compiler crash). Ping answered,
    amigentd not; a reset by hand. The group again: 544 of 544 passed
    (49 s, its programs cached), so not the case itself. With the GLES2
    `rgrr` case above, the second trouble in a swizzle group: watched.
  - **A second freeze (15:23)** in `transform_feedback`, at case 665 of
    1,320 (`array.interleaved.lines.mediump_mat3x2`, its program linked,
    so in the draw); the group again: 987 passed, 333 not supported. The
    rest of dEQP-GLES3 then: `texture` 5,831 (64 not supported), `ubo`
    2,357, `uniform_api` 2,181, `vertex_array_objects` 10,
    `vertex_arrays` 1,005, none failed. **dEQP-GLES3 whole: none failed.**
  - **dEQP-GLES31 (m8-3c), paused 18:56 for a restart of the PC:**
    `android_extension_pack` 56 not supported, `atomic_counter` 298,
    `blend_equation_advanced` 102, `compute` 195, `layout_binding` 104 (64
    not supported); `copy_image` 10,205 of 12,395 (9,499 passed, 706 not
    supported, none failed; `ogles2-m8-3c-20261118-161308-paused`):
    `non_compressed` and `compressed` whole, `mixed` 1,394 of 3,584, at
    about 20 a minute (ASTC decoded by dEQP), so the group would not
    have fit `a_regress.sh`'s 4 hours.
  - **Resumed (19:05-22:01):** `copy_image`'s last 2,190 (list `ci31rest`):
    1,720 passed, 470 not supported, none failed, so **`copy_image` whole:
    11,219 passed, 1,176 not supported, none failed** (as 2026-11-17's
    parts). Then `debug` to `vertex_attribute_binding`, 40 lists (the
    package's extra GLES3 list `gles3-bf-rest` taken out first: `a_regress.sh`
    runs every list in `caselists/` as a group): 18,427 passed, 6,236 not
    supported, 93 failed; `shaders-builtin_functions` 1,985 (920 not
    supported) in 13 minutes. **dEQP-GLES31 whole: 30,241 passed, 7,468
    not supported, 93 failed**, all 93 in item 6 (sample shading, written
    2026-11-16 and run here for the first time):
    - `shaders.sample_variables.num_samples` 9: "the program binary was
      refused: state variable not implemented: state.numsamples 38"
      (`gl_NumSamples`). **Fixed, not yet run:** `OGLES3_STATE_NUM_SAMPLES`
      (38), one int, the draw framebuffer's samples, at least 1 (Mesa's
      `prog_statevars.c`; `v3dp.c`, `draw.c`).
    - `shaders.sample_variables.sample_mask` 36 (`discard_half_*` and
      `inverse_*`, 6 each): only the 4x targets fail ("Expecting color
      non-zero and non-saturated green channel"): the `gl_SampleMask`
      write has no effect. To look at first: whether a 4x draw gets a
      fragment variant compiled with the key's `msaa` set.
    - `shaders.multisample_interpolation` 48: `interpolate_at_offset` 36
      (all 4 subgroups), `interpolate_at_sample` 12, "Image verification
      failed". Probably the same cause.
    - **All 93 fixed (2026-11-19, 00:00), three causes.** (1) The library:
      a 4x draw's fragment key kept the plain variant's `msaa` 0 and
      `ignore_sample_mask` 1 (only alpha to coverage set them); now as
      Mesa's `v3d_update_compiled_fs`, from the draw framebuffer
      (`ctx->fb_msaa`, made with `fb_nrt` by `ogles2_fb_update`; the
      variant cache keyed on it, `var_msaa`; `ogles2_vk_fs_want`'s `msaa`;
      `variant-key-test` 703 of 703). An ES 3 program drawn into a 4x
      target gets a variant of its own, compiled at its first such draw
      (the code differs only where a shader writes `gl_SampleMask` or uses
      `interpolateAt*`, framebuffer fetch or a logic op). That fixed
      `sample_mask` (36) and `interpolate_at_sample` (12) and 18 of
      `interpolate_at_offset`. (2) Mesa patch 0020: v3d's
      `load_interpolated_input` ignored the offset without MSAA (Mesa's
      v3d does not offer `OES_shader_multisample_interpolation`, so its CI
      never runs these): the single-sample targets' 12. (3) Patch 0021: a
      `centroid` input's raw varying is at the centroid, and its quad
      differences are not its gradient on the pixels a triangle covers in
      part (the quad's diagonal, the error growing with the offset: seen
      in the result image, `IMAGES=1`); the gradient solved from those and
      the centroids' differences: the last 6. Now `sample_variables` 143,
      `multisample_interpolation` 129, `sample_shading` 18 passed, none
      failed; `multisample` (GLES3 32, GLES31 8 not supported), `fbo`
      (GLES3 2,025, GLES31 110) and GLES31 `texture` 2,048 as before.
      Both compilers rebuilt (the host's: the bridge's; `replay.py` 908 of
      908 and `build_m68k.sh` for `v3dglslc3`, not yet in the A1200's
      `LIBS:`). A test of these clears the package's `cache/` first: the
      cache is keyed on the A1200's compiler, not the bridge's.
  - **drawbench (22:01, `ogles2-drawbench-20261118-220052`) against
    2026-10-31's (`-20261031-174119`):** ogles2 1.4's numbers in the same
    run are within a few per cent of then (the machine the same), but
    ogles3's draws are slower: `draw_same` 6,479 to 8,023 ns (+24%),
    `draw_blend_toggled` +33%, `draw_blendfunc_switched` 9,533 to 14,237
    (+49%), `draw_depthfunc_switched` +25%, `draw_texture_switched` +22%,
    `draw_matrix_pointers` +23%, `frame_mix` 559 to 513 fps (-8%); the
    calls alone are the same or faster (`glBindTexture` -25%). Something
    on the draw path since 2026-10-31 (es32's items: advanced blending's
    state, sample shading's per-draw checks, the state variables): to find
    with `tools/perf/` before anything else.
  - **Found and mostly fixed (2026-11-18, evening).** Bisected with a
    library and its own `drawbench3` per commit (a worktree, `LIBS:`
    replaced; an older library's dispatch table is shorter, so the client
    built for a newer one refuses it): 1.0 (649d7b3) as fast as
    2026-10-31; three steps after it. (A) 821a42c, `EXT_draw_buffers_indexed`:
    the blend packets made per draw buffer (24 lookups, `memcmp` calls)
    where 1.0 made one set, `draw_blendfunc_switched` +28%. (B) 49b2bec,
    geometry shaders stage C: the geometry stage's code in `draw_arrays`
    (Probe P: every stage of a draw a little slower; `texture_states` out
    of line with its loop bounds variable), `draw_same` +15%. (C) a few per
    cent more by 5653559, layout. Fixed: `state.blend_split` (set only by the
    indexed calls) and 1.0's blend packets while it is 0;
    `ogles2_advanced_blend` inline (the 15-entry search only for an advanced
    equation); `texture_states` inlined with the geometry stage's in
    `gs_stage`, `vpm_gs` and `gs_records` out of line; the variant choice
    (`pick_variants`), `advanced_blend_ok`'s check and `packets_ok`'s
    one-off test out of line. Probe P counts "variant choices" now (0 a
    100 draws in drawbench: the cache hits). drawbench against 1.0 in the
    same session: `frame_mix` 565 fps (1.0 573, before the fix 513-519),
    `draw_same` 7,150-7,570 ns (6,562; before 8,368),
    `draw_blendfunc_switched` 10,400-10,850 (9,515; before 13,629). The
    rest is in `draw_arrays`' first part (the "shaders" stage, +0.4 us):
    two ways of moving its rare tests out (one branch for geometry,
    feedback and counting) each made it slower, not faster: GCC's layout of
    the whole function moves with them. A build's numbers vary 3-5% from
    the same source between sessions (where the library lands), so smaller
    changes are not measurable this way. dEQP after it, the library in
    `LIBS:`: `draw_buffers_indexed` 76, `fragment_ops` 3,174,
    `geometry_shading` 198, `blend_equation_advanced` 102, `draw_indirect`
    203 passed, none failed; `shaders.sample_variables` 107 passed and 36
    failed (the 9 `num_samples` now pass: `gl_NumSamples` works).
  - **The rest (2026-11-19, morning).** Two throwaway builds with the ES 3.2
    work's tests taken out of `draw_arrays` (not committed) showed what
    they cost: 0.7 us a draw for the geometry, feedback, counting,
    advanced blending and sample shading tests at its start, though each is
    a field and a branch (on Emu68 every field read costs: seven fields),
    and 0.3 us for the variant cache's new keys and the blend-enable test.
    Now: `ogles2_draw_rare`, set and never cleared by the first
    `GL_PRIMITIVES_GENERATED` query, transform feedback, mixed buffer
    writes, advanced blend equation or `GL_SAMPLE_SHADING`; while it is 0 a
    program without a geometry stage reads it and `im->geometry` only.
    `var_ps` and `var_msaa` one byte (`var_sx`); the geometry stage's
    sampler bits not compared at each draw (a change clears `var_ok`
    where they are made); the blend-enable test without `blend_rts` (set
    with the cap) and the advanced mode only with the flag; `gen` and
    `gpu_count` not held through the draw (`GEN`, `ctx->draw_gpu_count`);
    `shader_record` made twice from one body (`g` a constant `NULL` in the
    common one). Of these the flag and the cache's keys were measurable;
    the others are within the noise. **The limit of measuring:** release
    1.0 itself, with only 2 to 6 KB of unused code put before
    `draw.c`'s functions (nothing it runs changes), draws `draw_same` in
    6,775-6,890 ns instead of 6,176-6,518, its `frame_mix` 579-594 as
    before; aligning functions and labels to 16 bytes makes both 1.0 and
    the work about 5% slower. So up to 0.6 us of `draw_same` is where the
    code lies under Emu68, not what it does. Against those builds the
    work is about 0.3 us (4%) a draw slower, `frame_mix` 562-574 against
    580-594 (3%). The ablation of all that is left of the new tests in
    `draw_arrays` gains 0.2 us and no `frame_mix`. Not chased further.
    Checked on the A1200 with this build in `LIBS:`: dEQP-GLES3 `draw` 323,
    `transform_feedback` 987, `fragment_ops` 3,174, `draw_buffers_indexed`
    76, `rasterizer_discard` 51, `occlusion_query` 62, `instanced` 45,
    `negative_api` 314; dEQP-GLES31 `geometry_shading` 198,
    `blend_equation_advanced` 102, `draw_indirect` 203,
    `shaders.sample_variables` 143, `multisample_interpolation` 129,
    `sample_shading` 18, `texture` 2,048, `state_query` 1,095 passed, none
    failed.
  - **The PC sampler froze the A1200 twice** (`Run-Bench PC=1`, 22:37 and
    22:56, each the first sampled run after a reset): not used again until
    that is understood. A third freeze needed two resets.
  - **A stopped batch ran on:** the task stopped from the agent's side left
    `a_regress.sh` running (the Git Bash trap below), and it went on
    through 9 groups with "NO RESULTS" (the Amiga's lock), then, the lock
    removed, ran `layout_binding` for real. Kill its process group by the
    Windows PIDs (`ps -ef`, `/proc/<pid>/cmdline`, `Stop-Process`) before
    touching the locks.
  - **The reset left `runpkg.lock`** in the package's work drawer, and
    every run of the package after it ended with "NO RESULTS" until it was
    removed. Fixed in amigent (`ladislawv/amigent` 5bc4234, not pushed):
    the lock has a twin in `RAM:`, which a reset empties; a lock without
    it is removed with a line saying so.
- **Speed seen on the way:** gl4es `m6-1` 6-15% and SDL2 `m6-3` up to 35%
  slower than 2026-10-23 (SDL3 `m6-4` the same): both ask for no version,
  so ES 3.1 contexts now; to run with `OGLES3/Version` 20 to tell.
- **To do on resuming:** start `compile_bridge.py --port 6802`, then
  `BRIDGE=1 ARGS="LIST=gles3-bf-rest NAME=gles3-bf-rest" a_run.sh m8-2`
  (the group's last 290 cases: `tests/a1200/out/extra-lists/`), then
  `FROM=shaders-builtin_variable bash tests/a1200/a_regress.sh deqp3
  deqp31 speed`; then `m8-1` and `m8-4` with their own ES3=1 library in
  `LIBS:` (they check a 3.0-only build; the 3.1 one installed failed 7 and
  2 of their checks), the ES 3.1 one put back (`LIBS_INSTALL=1` with
  `m8-5`); Quake III `m6-2` and `m6-5` (their build took
  `~/ioq3-amiga`, the 1.x copy's clone: `ports/ioq3/sources.sh` now
  defaults to `~/ioq3-amiga-ogles3`, its repository's; both packages
  build again, 2026-11-18); the swizzle case.
- A background batch stopped from the agent's side left its shells
  running (Git Bash): two batches ran at once, a dEQP-GLES3 on the GPU
  beside `m8-5` (one alpha-to-coverage check failed then). Stop one by
  its process group's Windows PIDs (`ps -W`, `taskkill /F /PID`).

**The cache by compiler; geometry programs with alpha to coverage
(2026-11-17, evening).**
- **The program cache keyed on the compiler:** `OGLES3Cache:<compiler>/<d>/`,
  `<compiler>` the compiler's id (`ogles2_compiler_id`, its size and
  build stamp, 8 hex digits): a new `v3dglslc3` starts a drawer of its own
  and another compiler's files are never read (the cache before the
  subdrawers, read only, too: `ogles2_cache_old` is none with a compiler).
  Shipped files (`PROGDIR:shaders/`) are named by the program's hash as
  before. Without a compiler the layout is the old one. `release/ogles3.doc`
  says so. The log names the drawer once (`cache: ...`) and each compiler
  start (`compiler: starting ...`). On the A1200: `m8-5` 348 checks, none
  failed, its compiles into `OGLES3Cache:145EE868/`.
- **Alpha to coverage through a geometry program:** done by the draw-time
  variants (the fragment variant's key; item 9's "not yet" above was
  older). `m8_draw`'s `test_geometry_a2c` (`es32gsa`: alpha 0.5 from the
  geometry stage) in a 4x MSAA ES 3.1 context: half the samples covered
  with it, all without.
- An A1200 hang at 18:2x while `m8-5` started (ping answered, amigent and
  amictld did not; reset by the developer): its log ended at the compiler's
  id, the same build then ran through; as the restart at 15:28, not found.
- `tests/a1200/a_run.sh`: `NOBUILD=1` (the package as built) and
  `BUILD_ENV`; `tests/a1200/a_regress.sh`: the regression run (the test
  packages, dEQP-GLES2, -GLES3 and -GLES31 a must-pass list at a time,
  drawbench).

**`copy_image.mixed` on the A1200 (2026-11-17): 2,800 passed, none failed,
784 not supported** (ASTC on a 3D texture: no sliced 3D ASTC), in three
parts (`ogles2-m8-3-20261117-140147`, `-151243`, `-155951`, lists
`cimrest`, `cimrest2`); the last 3,121 cases, after the retire list fix
below, in two hours (20 a minute, 5 before). With it every group of the
plan's "To run" lists has run: `copy_image` in all, 11,219 passed, none
failed.

**Why `copy_image` was slow: a full retire list, a leak and the serial port
(2026-11-17).** Timed inside dEQP (a temporary patch) and sampled
(`pc_sample`, the Doom 3 port's; dEQP's own functions by
`m68k-amigaos-nm`): the 2D array cases took 92% of `copy_image.compressed`
(18 s an array texture, 37.6 s array to array; 2D cases 0.4 s), 29.7 s of
it in dEQP's draws, yet 1% in the library: 64% of the samples in exec's
RawPutChar. A RawPutChar spy (its characters kept in RAM) showed
v3dcore's `v3d_frame_defer_free: retire list full -- leaking a 112-byte
block` once a draw: dEQP replaces its quad's vertex buffer before each
draw, the old copy waits on the frame's retire list until the job renders,
and an array's verification draws 136 images in one job, past the list's
128. Each block then leaked and the line went out on the serial port, a
character at a time. Fixed: `ogles2_share_defer_free` renders the job
first when the list is nearly full (as `texture.c`'s `before_change`), and
`V3D_RETIRE_MAX` is 1024. The ASTC 5x4 array case: 37.6 s to 8.2 s (its
draws 29.7 s to 0.27 s); what is left is dEQP's (decoding 3.1 s, the
reference images 3.2 s, comparing 1.4 s). (An A1200 restart at 15:28 while
a run started: its cause not found; the next run went normally.)

**dEQP's compressed references decoded on the PC: tried, no gain
(2026-11-17).** A `V3DGLSL_DECODE` request from dEQP's `tcu::decompress`
through `v3dglslc-remote` to `compile_bridge.py`, which ran the CTS's own
decoder built for the PC (identical output): it worked (about 130 decodes a
case, 0-1 ms each on the PC), but `copy_image.compressed`'s ASTC 5x4 class
took 15.1 s a case against 13.4 s decoding on the 68k: the decoding is not
where those cases spend their time (the reference images sampled from half
floats on the CPU and compared, likely; to measure before anything else).
Set aside, not committed. A build note: `ports/deqp/build.sh` does not
recompile a file whose patch was removed (rsync restores it with its old
time): delete its object in `obj/`.
`copy_image.compressed` and `.mixed` are slow (dEQP decodes the references
on the 68k: 15 cases a minute).

**dEQP-GLES31 `functional.geometry_shading.*` on the A1200 (2026-11-16,
`BRIDGE=1 ARGS="CASES=... NAME=gs" tests/a1200/a_run.sh m8-3`, the
programs compiled on the PC): 198 of 207 passed, none failed, 9 not
supported** (`basic.output_256`: 2048 output components, the limit is
1024; eight `*_2d_multisample_array` cases: dEQP wants an ES 3.2
context beside `OES_texture_storage_multisample_2d_array`, which is
offered; no ES 3.2 context without tessellation). The first run
(176 passed, 11 failed, then aborted) found two faults, fixed:
- **The adjacency primitives** went to the GPU as GL's numbers (0xA to
  0xD); the hardware's are 8 to 11 (Mesa's `v3d_hw_prim_type`):
  `GL_LINES_ADJACENCY` drew as triangles with adjacency. `draw.c`'s
  `HW_PRIM` at each packet.
- **EXT_geometry_shader's feedback relaxations** (ES 3.1 contexts, which
  offer it; Mesa's draw_validate.c with `OES_geometry_shader`): a strip,
  loop or fan of the primitives begun with feeds back (its primitives'
  vertices each: `xfb.c`'s `verts`, Mesa's u_stream_outputs_for_vertices);
  indexed and indirect draws feed back; no room is no error (the writes
  stop at the buffer's end). Such a draw, indexed, GPU-read indirect or
  without room, reads the binner's counts after its own job (as a geometry
  shader's: `gpu_count`, `ogles2_xfb_fits`); the GPU-read indirect path
  passed `fed` FALSE there, now the draw's. ES 3.0 contexts keep 3.0's
  errors (`m8_es3`).
`m8-5` after these: 330 checks, none failed.

**Run on the A1200 (2026-11-16, amigent, `tests/a1200/a_run.sh m8-5`
with `LIBS_INSTALL=1`): 330 checks, 0 failed.** `m8_es31` 94 of 94 on the
GPU; `m8_draw` 236 of 236 with every new `es32` test (`test_geometry`:
moved triangle, indirect, GPU indirect, feedback, primitives generated,
layered colour and depth, 32-bit samplers, RGBA32F; `test_advanced_blend`,
`test_copy_exact`, `test_image_buffer_small`, `test_copy_gpu`,
`test_pipeline_geometry`). The first run's two failures were the test's:
`GL_NUM_COMPRESSED_TEXTURE_FORMATS` is 43 with ASTC's 28, and an RGBA8UI
store's bytes (10, 20, 30, 40) read as a uniform block's uint are
`0x0a141e28` on the 68k (a buffer holds the client's representation; the
test now makes the word from the bytes). Next: dEQP-GLES31 (the plan's
"To run" lists), with `v3dglslc3` rebuilt
(`~/ogles3-build/v3dglslc/v3dglslc.stripped`, 39 of 39 identical with the
host compiler) and the tree's Mesa patches 0015 to 0019 all present.

**Remaining items, the first batch (2026-11-16, built; not run on the
A1200).**
- **A layered job's lists** (`job.c`, `list_room`): a render list (64 KB a
  slot) or generic tile list buffer (32 KB) too small for a layered job's
  layers (about 900 and 256 bytes each) is replaced by a larger one, the
  slot's from then on, before the job's lists are written (the slot is not
  the GPU's then); 256 layers fit now instead of being dropped.
- **`KHR_blend_equation_advanced`'s draw rules** (Mesa's
  `draw_validate.c`): a draw blending with an advanced equation is
  `GL_INVALID_OPERATION` when a draw buffer past the first is not
  `GL_NONE` (`ogles2_fbo_draws_beyond_0`) or the fragment shader does not
  declare that equation's `blend_support`. The modes come from the
  program file's new `ADVANCED_BLEND` section (17, FORMAT.md: Mesa's
  `info.fs.advanced_blend_modes`, written only when some are declared,
  after the layout CRC; older readers skip it; `blend_support_all_equations`
  0xfffe), `OGLES3Image.blend_modes`, a pipeline's its fragment
  program's. m8_draw `test_advanced_blend` (es32adv: multiply declared and
  drawn, screen refused, es3flat refused).
- **`glCopyImageSubData`'s exact bits** (`texture.c`, "exact texels"):
  the formats whose float RAM copy cannot give every encoding back
  (R8/RG8/RGB8/RGBA8_SNORM, R16F to RGBA16F, R11F_G11F_B10F, RGB9_E5) keep
  a level's texels as the GPU stores them (`raw[]`, in `raw_hw[]`'s stored
  format) when an upload gives them in that format's own type (`raw_fmt`:
  `GL_BYTE`, `GL_HALF_FLOAT`, the packed words; `raw_texels` puts them in
  the GPU's byte order). The GPU copy (`store_box`, the TFU's whole level
  too) and the copy (`copy_read`; a destination's from the application's
  texels the copy read, `copy_write`) use them; every other change to the
  level keeps them current from the RAM copy (`raw_pack_box`: sub-images
  in another type, `fill_bytes`, `ogles2_texture_write`/`_fill`), a new
  level or a render into it drops them (the GPU copy is the texels then).
  A base-level view shares them as it shares the RAM copy. m8_draw
  `test_copy_exact` (R8_SNORM's 0x80, a half NaN's payload 0x7E01 and the
  non-canonical RGB9_E5 word 0x08000002 copied into R8UI, R16UI, R32UI and
  read back as given). Not checkable under vamos: a state-only context
  reads no pixels, and `glTexImage2D` times itself on the system timer,
  which vamos has not got (as `glBufferData`).
- **`GL_SAMPLE_SHADING`'s per-sample inputs** (item 6's open point): on
  v3d Mesa's state tracker makes a per-sample variant of the fragment shader
  for it (`force_persample_in_shader`: `nir_lower_sample_shading`, its inputs
  a sample's), the driver key the same, the prog data's
  `force_per_sample_msaa` set. A draw with `GL_SAMPLE_SHADING` above one of
  the 4 samples (`ps`, Mesa's `MinSampleShadingValue * samples > 1`) of an
  ES3 program now takes such a fragment variant (`find_in`/`find_xs`: one
  with the flag; without `ps` a plain one first), or asks for it: a key
  entry with `V3DGLSL_KEY_PER_SAMPLE` (0x200, `v3dglsl_port.h`) makes the
  compiler draw once into a 4x target with `GL_SAMPLE_SHADING` at 1.0
  (`per_sample_draw`, `make_ms_target`) so that variant is bound, then
  compile the key (and draw normally again before a plain key). The
  program's choice remembers it (`var_ps`). Checked on the PC: es3flat's
  key through `-x` plain and per-sample: two fragment variants, the second
  `force_per_sample_msaa=1`. To run: dEQP-GLES31 `sample_shading` with
  `MSAA=1`.
- **Separable programs with a geometry stage** (EXT_geometry_shader): a
  geometry shader alone or beside either or both of the others links
  (`program.c`; the compiler's `link_pair` and `LINK_SEPARABLE` take a
  geometry shader alone, `write_program` writes no variants unless the
  vertex and fragment stages are both there; the loader takes a separable
  file's stages with bit 3 and any of 0 and 4). A program pipeline has a
  geometry stage (`stage[3]`): `glUseProgramStages`'
  `GL_GEOMETRY_SHADER_BIT`, `GL_GEOMETRY_SHADER`'s query, validation (a
  program active for every stage it was linked with, the geometry one
  too). A pipeline draws with a geometry stage only when one program
  holds the vertex, geometry and fragment stages (it draws as that
  program); a geometry program of its own beside others is
  `GL_INVALID_OPERATION`, logged (the pair program's link has no geometry
  stage: a three-program link is not written). Fixed on the way: the
  missing-shaders file and `es3_program` read a separable program's
  absent vertex or fragment shader. `make test-v3dp` makes the two
  separable files by SERVE requests (`tools/v3dp_tests/separable_gs.py`:
  the command line links no separable programs); m8_es31 links them,
  their uniform's geometry stage, a pipeline's geometry stage set and
  queried, an invalid pipeline (85 of 85 under vamos).
- **imageBuffer's 8- and 16-bit stores reach the buffer's data**
  (`buffer.c`): a store through such a format marks the buffer's texels
  GPU-written (`tex_job` for a draw's job, `tex_cs_written` after a
  dispatch); the next CPU access (`gpu_written`, which the element path
  now also takes for them) renders that job and copies the texels back
  (`texels_back`: bytes as they are, 16-bit values from the GPU's order),
  as the words are for 32-bit stores; a draw sampling them meanwhile reads
  them where they are (`ogles2_buffer_texels`, no copy back while a draw
  builds). m8_draw `test_image_buffer_small` (es32ib: RGBA8UI and
  RGBA16UI stores, both buffers mapped).
- **`glCopyImageSubData` of depth, stencil and multisample images**
  (`texture.c`, "on the GPU"): a renderbuffer other than a colour one of
  one sample, or a multisample texture, on either side makes the copy go
  image to image (`copy_gpu`): each layer's box untiled from the source's
  GPU image and tiled into the destination's (`move_box`:
  `v3d_load_tiled_image`/`v3d_store_tiled_image`, raster rows as they
  are; 4x images a pixel's 2x2 samples), DEPTH32F_STENCIL8's S8 image too
  and a stencil texture's S8 image as its texels
  (`ogles2_texture_copy_img`, `ogles2_fbo_rb_copy`); every share member's
  job rendered first, a destination texture's levels marked rendered.
  Rules: the same samples, a depth or stencil format to itself, a colour
  one by its view class (`GL_INVALID_OPERATION`), the box within both
  (`GL_INVALID_VALUE`). m8_draw `test_copy_gpu` (a depth renderbuffer's
  half copied and drawn against, a 4x one's half copied and resolved, two
  refusals).
- **Mesa patch 0019 rewritten**: it changed a line patch 0015 added, so
  `apply_mesa_patches.sh` (a patch is present when it applies in reverse)
  stopped at 0015 on a tree with both. Now a function of its own,
  `v3d_compile_variant_gs`, before `v3d_program_fini`, which v3dglslc
  calls for geometry keys; the tree's old 0019 reverted, the new applied,
  every patch present on a second run; Mesa and both compilers rebuilt.
- **Program pipelines with a geometry stage** (EXT_geometry_shader): the
  pair program of a pipeline now takes its geometry stage's program, in
  the vertex program (V), in the fragment program (F) or a program of its
  own (G). The library: `pair_image` hashes `PIPV`, `PIPG`, `PIPF` and
  sends "PIP3 <a> <g> <b> <V|F|G>\n" (`V3DGLSL_PIP3_MARK`), the geometry
  shader in front; `ogles2_v3dp_compose(a, g, b)` composes three images
  (uniforms, blocks, storage blocks, atomic buffers, state variables,
  interface, units: a's, g's own, b's; each stage's constant buffer and
  block maps its program's; the geometry layout g's; the layout CRC with
  g's); `pair_link`/`pair_sync` map units, block bindings and the third
  constant buffer from the geometry stage's program; the pipeline's
  validation matches vertex to geometry to fragment. The compiler:
  `link_pipeline` links the geometry shader with the program it is in (as
  the library's files were, so each stage's layout is its program's),
  draws the key states through a Mesa pipeline with its geometry stage
  (`pipe_gs`), and writes the .v3dx's PROGRAM with stage 3 and feature bit
  5 (`v3dp_pipeline_geometry`). (ES 3.1 pipelines want the varyings
  between programs by location and of one precision; Mesa refuses the
  draw otherwise.)
- **Found on the way:** the writer's layout CRC began at a geometry
  program's GEOMETRY section, the loader's at STAGE_PARAMS: the compiler
  would have refused every draw-time variant of a geometry program
  ("another compiler made its .v3dp"); the writer's starts at
  STAGE_PARAMS now (other programs' CRCs unchanged). And
  `ogles2_clock_us` read the Pi's system timer whatever the context: a
  state-only context (or vamos, with no Pi peripherals) crashed at the
  first `glDrawArrays` or `glTexImage2D`; it reads 0 until the GPU device
  is open.
- **Tests:** `make test-v3dp` makes es32gsp's three separable programs and
  their pipeline's .v3dx (`separable_gs.py`: the CRC composed as the
  library does, the file named by the hash the compiler wrote); vamos.sh
  copies .v3dx files; m8_es31 links the three, validates the pipeline and
  draws (88 of 88 under vamos: the library found the .v3dx by its hash,
  so hash, CRC and loader agree); m8_draw `test_pipeline_geometry` draws it
  on the A1200 (the geometry program's uniform by
  `glProgramUniform4f`).
- **A buffer's words and texels kept in step** (`buffer.c`,
  `ogles2_buffers_settle`): once a buffer texture of 8- or 16-bit texels
  exists or such a store happened (`ogles2_mixed_writes_seen`), each draw
  and dispatch first settles the buffers it may read through the other
  copy than the GPU wrote: uniform, storage and atomic bindings whose
  texels a store wrote, buffer textures on a unit whose words the GPU wrote
  (8- and 16-bit) or whose texels a store wrote (32-bit), copied back
  (`gpu_written`, the job rendered first) and so made again from the data,
  before the job is built. That also ends a flush in the middle of a draw's
  build, which `ogles2_buffer_texels`' read-back could cause when a buffer
  texture was sampled after transform feedback or a storage store into it
  in the same job. m8_draw: es32ibu reads the RGBA8UI buffer after a store
  as a uniform block (its first word the store's bytes).

**Layered depth and stencil; depth and stencil by face or layer
(2026-11-16, built; not run on the A1200).** Depth textures attached as 2D
only (`ogles2_texture_depth` took 2D targets; a face or layer was
`GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT`), though ES 3.0 makes them in cube
maps and 2D arrays. Now:
- `texture.c`: `ogles2_texture_depth` takes cube maps and the arrays (2D,
  cube map, multisample) too; `ogles2_texture_zs_surface` and
  `_s8_surface` take a face or layer (`face_gpu`'s address; an S8 image's
  layers `bytes` apart, already made for every layer; a cube map's face
  checked defined in level 0's format); `ogles2_texture_stencil8` takes a
  cube map's or an array's stencil textures.
- `fbo.c`: completeness without the face and layered refusals (the face or
  layer checked by `att_size`); `same_image` compares the face and the
  layered flag (depth and stencil from two layers of one texture are two
  images: `GL_FRAMEBUFFER_UNSUPPORTED`, as before for two textures);
  `ogles2_fbo_target` gives the depth and stencil surfaces their face and,
  layered (`zs_layered`), their layer stride (a depth image's face stride,
  an S8 image's bytes), which job.c's per-layer render list already adds;
  `ogles2_fbo_rendered` marks the face, or every layer.
- **Tests:** m8_es31 (vamos, 80 of 80): a DEPTH_COMPONENT32F array and a
  DEPTH24_STENCIL8 array layered beside a layered colour array, a layer
  of it beside layered colour (`_LAYER_TARGETS`), a colour layer with a
  depth-stencil layer, depth and stencil from two layers
  (`_UNSUPPORTED`), a depth cube map's face, its faces layered beside a
  colour array's layers; m8_draw (the A1200): es32gs into a colour array
  with a DEPTH_COMPONENT32F array, the job finished between a blue and a
  green draw at the same depth with `GL_LESS`: layers 0 and 1 stay blue
  only if each layer's depth was stored and loaded where it belongs.
- **To run:** dEQP-GLES31 `functional.geometry_shading.*`, and
  `functional.state_query` and `negative_api` with the extension.
- **Checked under vamos (2026-11-16):** `m8_es31` links a vertex +
  geometry (`gl_Layer`, 2 invocations) + fragment program from its file
  (`tools/v3dglslc/test/shaders/es32gs.*`; `make test-v3dp` passes a
  `.geom` between the pair): the library's program hash is the
  compiler's, the loader reads the file, the layout queries,
  `GL_REFERENCED_BY_GEOMETRY_SHADER`, a geometry uniform set and read, and
  the layered attachments' completeness and errors (68 of 68);
  `check_limits.sh` with the geometry limits, identical (57 lines).
  **Found by it:** stage B's loader still refused a program whose stages
  were not 0x11 (a geometry one's are 0x19: no geometry program could
  link), and `uniform_stages` counted a geometry place as the fragment
  stage's; both fixed. `m2_link` looked for the 1.x name
  `T:ogles2_missing_shaders.txt` (the library writes `ogles3_`): fixed, 27
  of 27.

**Stages B to D, what is left (the map for the next session):**
- **B, the library reads it.** `program.c`: `GL_GEOMETRY_SHADER_EXT` in
  `glCreateShader` (ES 3.1 contexts), its compile through
  `V3DGLSL_COMPILE_GEOMETRY` (`compiler.c`), `p->gs` beside `vs`/`fs`
  (attach, detach, `GL_ATTACHED_SHADERS`), the link request's `bindings`
  with the GEOM part in front, and `program_hash` with the geometry source
  as stage 3 after the vertex shader's (`write_program`'s order: vertex,
  geometry, fragment, then the link state). `v3dp.c`: feature bit 5,
  `STAGE_PARAMS` and the uniform block list of stage 3, a uniform's third
  sampler index, VARIANT stages 2 and 3 into `struct OGLES3Variant` (the
  gs prog data: `uses_pid`, `num_inputs`, `simd_width`, `out_prim_type`,
  `num_invocations`, `writes_psiz`, `input_slots`, `vpm_output_size`). The
  stage-sized arrays become three: `ogles3_internal.h`'s `sampler[2]`,
  `cbuf_words[2]`, `cbuf_template[2]`, `stage_nblocks[2]`, `stage_block[2]`,
  `stage_nsblocks[2]`, `stage_sblock[2]`, the program's `cbuf[2]`,
  `cbuf_le[2]`, `cbuf_ver[2]`, `us_var[2]`/`us_*[2]`, `var_bits[2]`, and
  draw.c's `struct tex_states`' `[2]`s, with each loop over them. The
  program queries: `GL_GEOMETRY_LINKED_VERTICES_OUT`, `_INPUT_TYPE`,
  `_OUTPUT_TYPE`, `_SHADER_INVOCATIONS`; the limits (`v3dglslc -L` lists
  them).
- **C, the draw** (Mesa's `v3dx_draw.c`, lines 340-460 and 700-890 at the
  pinned commit): a `GEOMETRY_SHADER_STATE_RECORD` (the gs_bin and gs
  code, uniforms, threading) and `TESSELLATION_GEOMETRY_COMMON_PARAMS` and
  two `TESSELLATION_GEOMETRY_SHADER_PARAMS` (bin and render: output
  primitive `GEOMETRY_SHADER_POINTS`/`LINE_STRIP`/`TRI_STRIP`, invocations,
  SIMD width, VPM output sizes) in the indirect list after the shader
  state record; `GL_SHADER_STATE_INCLUDING_GS` instead of `GL_SHADER_STATE`;
  `v3d_compute_vpm_config` with the geometry stages (the VPM's
  segments for vs, gs and their binning ones; v3dcore has the 1.x form
  without them); the geometry variants' uniform streams (their own
  `TMU_CONFIG`s: a third stage in `write_uniforms`); the vertex variant's
  key's used outputs from the geometry stage's inputs; the adjacency
  primitive types (`GL_*_ADJACENCY_EXT`, V3D's own primitive codes); the
  draw refused for a primitive the geometry shader does not take.
- **D, layered rendering:** `glFramebufferTextureEXT` (all layers),
  `GL_FRAMEBUFFER_ATTACHMENT_LAYERED`, completeness
  (`GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS`), and the job: Mesa's
  `TILE_BINNING_MODE_CFG.number_of_layers` (`v3dx_draw.c` 61), the tile
  allocation by layers (`v3d_tile_alloc_sizes`) and one render of every
  layer in the RCL (`v3dx_rcl.c` 941, its supertile coordinates by layer).

**`KHR_blend_equation_advanced` and `_coherent`, item 7's second half
(2026-11-16, built, not run; ES3 contexts).** The compiler had them: Mesa's
state tracker offers them with framebuffer fetch, and its linker lowers a
program that declares `layout(blend_support_*) out` to blend in the shader
(`gl_nir_lower_blend_equation_advanced`) on a hidden state uniform,
`gl_AdvancedBlendModeMESA` (`STATE_ADVANCED_BLENDING_MODE`, 67 at the
pinned commit: one int; a program with `blend_support_all_equations`
compiled to 15 KB). The library: `glBlendEquation(i)` takes the 15
equations (not `glBlendEquationSeparate`: `GL_INVALID_ENUM`); while draw
buffer 0 blends with one, the state variable holds its mode (Mesa's
`_mesa_get_advanced_blend_sh_constant`, 1 to 15) and the tile buffer does
not blend (`be`, software blending's key). `glBlendBarrierKHR` does nothing
(the reads are coherent); `GL_BLEND_ADVANCED_COHERENT_KHR` is a capability,
on. Checked at the draw since (the entry "Remaining items" at the top): a
program that does not declare the mode, or more than one draw buffer.

**`glCopyImageSubData` of colour renderbuffers (2026-11-16, built, not
run).** A colour renderbuffer is its hidden texture's one level
(`ogles2_fbo_rb_color`; Mesa's checks: level 0, else `GL_INVALID_VALUE`; no
completeness rule), its internal format now recorded on it
(`ogles2_texture_hidden_sized`) for the compatibility; a job rendering into
it is rendered first, as for a texture. Depth, stencil and multisample
renderbuffers and multisample textures: still `GL_INVALID_OPERATION`.

**Item 6, sample shading (2026-11-16; run and fixed 2026-11-19: the regression run's "All 93 fixed"; ES3 contexts).**
`OES_sample_variables`, `OES_sample_shading` and
`OES_shader_multisample_interpolation`. The compiler's context turns
`OES_sample_variables` on (`v3dglslc.c`; Mesa gates all three on it, its
state tracker on `ARB_gpu_shader5`'s other parts too): programs with
`gl_SampleID`, `gl_SamplePosition`, `gl_SampleMaskIn`/`gl_SampleMask`,
`sample in` and `interpolateAtSample`/`Offset`/`Centroid` compiled and
linked. The library reads the file's `force_per_sample_msaa` (written all
along, skipped until now: v3dp.c) and sets the shader record's
`enable_sample_rate_shading` in a 4x job for it (Mesa's `v3dx_draw.c`), and
for `GL_SAMPLE_SHADING` with `glMinSampleShadingOES` above 0.25 (more than
one of the 4 samples). The latter's per-sample inputs: since "Remaining
items, the first batch" (the state tracker's per-sample variants). `GL_MIN_SAMPLE_SHADING_VALUE`, the interpolation offset limits
(-0.5, 0.4375, 4 bits, Mesa's). Both compilers rebuilt.

**`KHR_texture_compression_astc_ldr` (2026-11-16, built, not run; ES3
contexts).** The 28 2D formats (14 block sizes, linear and sRGB) kept as
their 16-byte blocks and given to the TMU as they are (Mesa's table:
`ASTC_4X4` on, 16-bit returns, filtered); the sRGB ones by the texture
state's bit. Each compressed format's block is its own now (`blk_w`,
`blk_h`: 4x4 but ASTC's) in every compressed path (`glCompressedTex*`,
`store_box`, `copy_image`), and v3dcore lays a level out by blocks of
`block` x `block_h` texels (`v3d_texture_alloc_blocks_wh`, PROVENANCE.md).
`GL_COMPRESSED_TEXTURE_FORMATS` lists them (43 in ES3 contexts; the
query's values hold 48). No 3D textures (`astc_sliced_3d`, HDR: not
offered).

**`OES_texture_stencil8` (2026-11-16, built, not run; ES 3.1 contexts).**
STENCIL_INDEX8 textures (`glTexImage2D`/`3D` with `GL_STENCIL_INDEX` and
bytes, `glTexStorage*`) as DEPTH32F_STENCIL8's stencil is: the texels kept
as the faces' stencil bytes (`keep_stencil`), the level's S8 image
(`ogles2_texture_s8_surface`) both what the samplers read (R8UI, nearest,
(s, 0, 0, 1): `stencil_sampled`) and what a job renders into as a stencil
attachment of its own (`fbo.c`: complete as the stencil, the stencil bits 8,
the depth the depth attachment's). The texture's own GPU copy (R8 of the
RAM copy's red) is never read. As DEPTH32F_STENCIL8's: an upload after a
render refills the whole S8 level from the RAM bytes (what was drawn
outside the box is lost). Attached from 2D textures, and since the
layered depth entry also a cube map's face or an array's layer (or all).

**More of items 4 and 7, written without the A1200 (2026-11-16, after
the entry below; built, not run).**
- **`EXT_`/`OES_texture_buffer`** (ES 3.1 contexts): the compiler's
  `OES_texture_buffer` turned on (`v3dglslc.c`: Mesa's state tracker
  leaves it off for want of the RGB32 buffer formats; the driver reads
  buffer textures, its desktop GL 3.1 has them; a `samplerBuffer` and a
  `usamplerBuffer` program compiled and linked; both compilers rebuilt).
  The library: the target, `glTexBuffer`/`glTexBufferRange` (EXT and OES),
  the `GL_TEXTURE_BUFFER` buffer binding, the queries
  (`glGetTexLevelParameter*`'s, `GL_MAX_TEXTURE_BUFFER_SIZE` 2^27,
  `GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT` 64), and the TMU's 1D raster record at
  the buffer's GPU copy (Mesa's `v3d_setup_texture_shader_state_from_buffer`:
  the width's upper 14 bits in the height), made at every draw. The copy is
  in the GPU's byte order for the format's components
  (`ogles2_buffer_texels`): the words for 32-bit ones (`ogles2_buffer_words`,
  so what the GPU wrote is read as it is), else the bytes as they are or
  16-bit values swapped, made and renamed as the words are; a deleted
  buffer a texture holds lives on (`ogles2_texture_uses_buffer`). The RGB32
  formats: `GL_INVALID_ENUM`, logged (V3D has no RGB32 textures).
  **`imageBuffer`** (added after): `glBindImageTexture` takes a buffer
  texture (no immutable storage needed), an image format of its texel
  size; the image record is the same 1D raster one at the buffer's copy in
  the image format's component order, `imageSize` its texels. Stores
  through 32-bit formats go to the words and are read back as a storage
  buffer's (`ogles2_buffer_image_written`: `cs_written` after a dispatch,
  `xfb_job`/`sto_job` for a draw's job); through 8- and 16-bit formats
  they go to the texels, read back since "Remaining items, the first
  batch".
- **`OES_texture_storage_multisample_2d_array`** (ES 3.1 contexts):
  `glTexStorage3DMultisampleOES`, the target (no sampler state, one level),
  its layers stored as `GL_TEXTURE_2D_MULTISAMPLE`'s image is (every
  sample, twice the size), layered as a 2D array; framebuffer layers;
  `sampler2DMSArray` (the compiler had it).
- **`EXT_shader_framebuffer_fetch`** (ES3 contexts): the name only. Mesa's
  v3d reads the tile buffer for it (`v3d_nir_lower_logic_ops`, coherent:
  `fbfetch_coherent`) with the keys a draw already gives: the formats only
  for logic ops and software blending, 8-bit and 16F targets read as
  halves, 32-bit ones by `f32_color_rb`.
- **Not done:** `KHR_blend_equation_advanced` (the state tracker's
  lowering to framebuffer fetch is a compile-time key per blend mode, which
  the offline variants do not have); item 6 (`OES_sample_shading`,
  `_sample_variables`, `_shader_multisample_interpolation`: Mesa gates
  all three on `OES_sample_variables`, which needs `ARB_gpu_shader5`'s
  sample parts; turning it on in the compiler also needs the program file
  to carry `force_per_sample_msaa` for the shader state's sample-rate
  shading, as `v3dx_draw.c` sets it); ASTC (v3dcore's blocks are square).
- GL_EXTENSIONS of a 3.1 context: 1,868 bytes, its buffer now 3,072.
  48 entry points in all on this branch.
- **To run** besides those below: dEQP-GLES31 `texture.texture_buffer`,
  `shaders.framebuffer_fetch`, `texture.multisample` (its arrays), and the
  m68k `v3dglslc3` against the host one (`compare_v3dp.sh`).

**ES 3.2 plan items 2-5 and 8, written without the A1200 (2026-11-16, branch
`es32`, the developer's request: "implement as much as you can without
testing on amiga").** Built, **not run on the A1200** (it was not
available); each item's dEQP groups are its test when it is. The A1200's
runs go through amigent from now on, not amictl (the developer's call;
the fork `ladislawv/amigent`, `C:\- CPP\amigent`, port 6502;
ogles2pi3's `tests/a1200/p5_run.sh` and its CONTRIBUTING.md, "The Pi 3
card and the amigent station", are the model; ogles3's runner is
`tests/a1200/a_run.sh`, since 2026-11-16). What was written (the plan's list below, "Plan:
OpenGL ES 3.2's features"):
- **Item 2, sampler state:** `EXT_texture_sRGB_decode` (ES3 contexts:
  `GL_TEXTURE_SRGB_DECODE_EXT` on textures and samplers; `SKIP_DECODE`
  clears the texture record's `srgb` bit, as Mesa samples the linear
  format); `EXT_`/`OES_texture_border_clamp` (every context:
  `GL_CLAMP_TO_BORDER`, `GL_TEXTURE_BORDER_COLOR` through
  `gl*Parameter{f,i}v` and the 16 `I*` entries, the colour's words kept as
  given, Mesa's union; the sampler record's colour always "follows", in
  the hardware's channel order through the inverse of the format's
  swizzle, clamped to what the format holds, halves or 32-bit words by
  the TMU's return size, Mesa's `v3d_upload_sampler_state_variant`).
  `OES_texture_stencil8` is **left**: formats, uploads, the stencil
  attachment and sampling, too much to write unchecked.
- **Item 3, per-target blending:** `EXT_`/`OES_draw_buffers_indexed`
  (ES3 contexts; the 16 entries; `glGetIntegeri_v`'s blend queries,
  `glGet*i_v`'s `GL_COLOR_WRITEMASK`, `glGetBooleani_v(GL_BLEND, i)`).
  `OGLES3State`'s blend factors, equations and colour masks are arrays by
  draw buffer, `blend_rts` the ones blended; `OGLES3_CAP_BLEND` is set
  while any is (so the library's own draws, which clear `caps`, still
  blend nothing), `glIsEnabled(GL_BLEND)` answers draw buffer 0's. The
  draw emits a `BLEND_CFG` for each set of targets alike (one as a rule,
  as before) and `BLEND_ENABLES` the targets blended; software
  blending's key and the clears (`frame.c`) use each target's state.
- **Item 5, copies:** `EXT_`/`OES_copy_image` (ES3 contexts):
  `glCopyImageSubData` between textures on the CPU, Mesa's order of
  checks (`copyimage.c`). The same format both sides: the RAM copy's
  texels as they are (any format; DEPTH32F_STENCIL8's stencil copy too);
  between formats of a view class (ES 3.2 table 8.26) and between a
  compressed format's blocks and a 64- or 128-bit format's texels: the
  bits as an application gives them, read through the GPU's byte order
  (`pack`, `pack_wide`) and given to `convert`, so a reinterpretation
  matches dEQP's references on this big-endian machine (a raw copy of the
  GPU's bytes would not, RGBA8 into R32UI). Completeness as Mesa's
  (aside from the formats' rules: an integer texture with the default
  linear filters copies). **Not bit-exact** where the RAM copy keeps
  floats: SNORM's 0x80 (read as -1.0, stored 0x81 already at the upload),
  RGB9_E5's non-canonical encodings, half and small floats' NaN payloads;
  dEQP's copies of random bits from those into integer formats will show
  it. (Fixed in "Remaining items, the first batch": the exact texels.)
  Renderbuffers and multisample textures: not copied
  (`GL_INVALID_OPERATION`, logged once). An independent review of the
  diff found that and the four fixed: the completeness rule,
  `glCompressedTexImage3D`'s cube array checks, `glTexStorage3DEXT`'s
  target, a stencil-sampled cube array's depth.
- **Item 4, in part:** `EXT_`/`OES_texture_cube_map_array` (ES 3.1
  contexts): the target, its default texture and units, layered as a 2D
  array of layer-faces (cube i's faces layers 6i to 6i + 5),
  `glTexImage3D`/`glTexStorage3D` (square, whole cubes), framebuffer
  layers, the sampler and image types; the texture record's depth the
  cubes when sampled (Mesa: layers / 6), the layers for images;
  `textureSize` and `imageSize` the cubes. The compiler had them already
  (a `samplerCubeArray` program compiled and linked, and
  `sampler2DMSArray`'s and `EXT_shader_framebuffer_fetch`'s: items 4's
  multisample arrays and 7 need no compiler change); `GL_EXT_texture_buffer`,
  `OES_sample_variables` and `OES_shader_multisample_interpolation` are
  refused by it (Mesa's v3d does not offer them: no RGB32 buffer formats,
  no `ARB_gpu_shader5`), and the compiler has no geometry stage. The rest
  of item 4 (texture buffers, multisample arrays, ASTC: v3dcore's blocks
  are square, ASTC's are not) is left.
- **Item 8, robustness:** `EXT_`/`KHR_robustness` (every context):
  `glReadnPixels` and `glGetnUniform*` within `bufSize` (a pixel pack
  buffer's own bounds, as Mesa), `GL_NO_RESET_NOTIFICATION` (a context
  cannot ask for another), so `glGetGraphicsResetStatus` answers
  `GL_NO_ERROR`, `GL_CONTEXT_ROBUST_ACCESS` false.
- 43 entry points appended to `gen/abi_order.txt`; `release/ogles3.doc`'s
  EXTENSIONS lists the new ones. GL_EXTENSIONS of a 3.1 context: 1,688 of
  its 2,048 bytes.
- **To run when the A1200 is back**, dEQP-GLES31: `texture.border_clamp`,
  `srgb_texture_decode`, `draw_buffers_indexed`, `copy_image`,
  `texture.*cube_map_array*` and `state_query` (the new queries); dEQP-GLES3
  `draw_buffers_indexed`; then `m8-5`, `m5-1` and drawbench (the blend
  emission changed shape: it must cost the same).

**Vsync on the HVS's frame counter (2026-11-16, a user's report).** With
`OGLES3_CCT_VSYNC` a swap now and then took 33 ms although the frame was
ready 15 ms early (the reporter's `VsyncTest`, `tests/vsync/VsyncTest.c`:
13 of 2940 swaps; 14 on the station). `tests/vsync/vsync_probe` (no GL;
package `vsync-1`, run `ogles2-vsync-1-20261116-224140`) timed the waits
against the Pi's display scaler (HVS, channel 1: `SCALER_DISPSTAT1`, the
line it outputs and a frame counter; only read). On the station
(VideoCore.card 1.5 of 03.02.2026, without the card's later vblank
interrupt; rtg.library 43.787; HDMI 1920x1080 at 60.000 Hz) `WaitBOVP`
spins (a priority -1 counter kept 1% of its rounds; inside a vsync program
at priority 10, none) until the HVS's line is the display's height, which
it is for about 117 us a refresh: a task that does not run then spins a
refresh more (30 of 1200 waits at priority 0 on an idle system; a task at
15 spinning 2 ms at drifting times, 53). M6's "they sleep" (§7.2 of
DEVELOPMENT_PLAN.md) does not hold there. `WaitTOF` follows the chipset's
50 Hz, unrelated to the HDMI (a window's copy is therefore not in step).
The counter moves once a refresh, as the line goes from the last to 0.
`display.c` now waits on it on a screen of its own and on one a window is
all of (`hvs_wait`): at priority 10 from the start, a timer.device sleep to
about a millisecond before the change, then reads; a refresh that began
after the last frame went out, its scan still in the picture's top eighth,
is taken at once (the task ran late), one further on is let go (it would
tear). `WaitBOVP` stays where the counter is not there (`hvs_probe`: channel
1 on, two equal refreshes of 5-50 ms). The log names the wait at the first
swap and counts it at destroy. Package `vsync-2` (the library in `LIBS:`
replaced for the run and put back), run `ogles2-vsync-2-20261116-225726`
(old) and `-231119` (new): 3000 frames of 5 ms work, 17 swaps of 33 ms
before, 2 of 27-35 ms after (each followed by one of 6 ms: the program held
up outside the swap; the log: no wait slept through a refresh); with a
busy task 19 and 0; 15 ms work 9 and 0; at priority 20 none after; the CPU a priority -1
task gets during `VsyncTest`: none before, 140 million rounds a second
after (247 million idle). Found on the way: a read between the counter's
change and the line's showed the new count at the last line (taken for a
late wake-up, a refresh lost: runs `-230334`, and a few in `-225726`);
the last line counts as the start. Tearing (package `vsync-3`: `m6_vsync`'s
white bar, the developer watching, runs `ogles2-vsync-3-20261116-233649`
new and `-233839` old): ways 5 and 7 (vsync off) tear with both, 6 and 8
(vsync on) tear with neither; the old perhaps stutters more (way 6: 359
frames in 6 s against 361). Its first run (`-233151`) found the limit that
keeps a stopped display from hanging the wait counted from the wait's
start: after a long stall (vsync switched on) it let one frame out at line
574; it counts from the counter's last move now. What a viewer sees,
measured (`tests/vsync/vsync_watch`: the bar with `glClear` and a scissor,
after each swap the refresh it went out at and the line from the HVS;
package `vsync-4`, old and new alternately, 30 s each, about 1737
refreshes; run `ogles2-vsync-4-20261116-234302`): refreshes skipped (the
frame shown twice: a stutter) idle 13 old against 1 new, with the busy
task 10 against 1, with 5 ms of work 7 against 0; judder over 2 ms 37/30/14
against 3/5/2; frames whose swap returned past the picture's top eighth
6/5/0 against 1/0/1. Of the new's two skips one is a wake-up at line 146,
just past the eighth (135), let go; the other the program held up after
its swap (the library's log: no refresh lost). Not yet: ogles2 1.x has
the same wait; the reporter's sound case (AHI's paula.audio mixing) not
run. The work as a report: `docs/vsync_fix_report.html`.

**Release 1.0 (2026-11-14, the developer's call): 1.0-beta2 made the full
release, on GitHub as `v1.0`.** `OGLES3_RELEASE` 1.0; the library and
`v3dglslc3` are beta2's, unchanged (version 1.0, dated 05.11.2026: only
comments changed in their sources since). The beta wording left README.md,
the ReadMe (its "New in 1.0-beta2" is now "Upgrading from 1.0-beta1"),
`ogles3.doc` (VERSION, CONFORMANCE), GettingStarted, `Install-ogles3`,
ReadMe-SDL and `docs/SDL.md`; the two freezes seen in the dEQP runs are
named as the known issue. Archives: `build_release.sh sdl dist` (beta2's
left `release/dist/` first: the script's `ogles3-$RELEASE*` glob would
take them into `SHA256SUMS`); unpacked and compared with beta2's, only
the ReadMe, ReadMe-SDL, `SDL.md`, GettingStarted, `ogles3.doc`, the
installer and LICENSE (the amictl submodule's path) differ, every binary
byte for byte the same. `ogles3-1.0-demos.zip` made from beta2's with its
ReadMe.txt's release name replaced, the other 180 files unchanged;
`SHA256SUMS` checks.

**amictl from its own repository (2026-11-05, the developer's call).** The
test station (`tools/amictl`: amictld, the client, `deqp_watch.py`,
`amikvm.ps1`, the host test) is now the
[amictl](https://github.com/ladislawv/amictl) repository (amictl 1.4, public, shared by
ogles2, ogles2pi3 and ogles3) as a git submodule at the same path, so
every command and script keeps its path; improvements to it are made there.
Its copy differed from ours only in generic paths and comments,
`AMICTL_RESULTS` and `AMICTL_STATION` (runpkg's results still go to
`tests/a1200/results/`). ogles3's own part moved to
`tools/compile_bridge/` (`compile_bridge.py`, which imports
`tools/amictl/amictl.py`, and `v3dglslc_remote.c`; the Makefile, the dEQP
scripts and the comments follow); `station.local` stays in the
submodule's directory, in its `.gitignore`. CI checks out the submodule.
Moved to amictl's `9374802` (2026-11-14): a stalled client gives up after
15 s ("STATION DOWN", exit 4) instead of holding the station, and runpkg
leaves out files the station already has (`uploads.local`); `make
amictl-test` 43 of 43, `compile_bridge.py` imports it unchanged.
CONTRIBUTING.md ("Setting up a build machine", "The remote test station"),
README.md, CLAUDE.md, DEVELOPMENT_PLAN.md §10.1.

**The log file capped (2026-11-05, a user's report).** A JUCE porter
measured Fast RAM lost when contexts are made and destroyed: 1,040 bytes
every cycle or two, more with clears and swaps, none with one context
kept. Their samples (physical A500 + PiStorm, beta1) put every loss inside
`aglDestroyContext`, where the library appends the context's lines (about
500 bytes; the timing lines after drawing and swapping) to `T:ogles3.log`,
which is on the RAM disk; each context's 18.48 MB came back whole. Not a
leak, but the file grew without end. `log.c`: `T:ogles3.log` is capped at
256 KB; a flush that would pass the cap renames the file to
`<file>.old` (replacing the one before) and starts a new one with a line
that says so, so the two stay within about 512 KB; where the rename fails
the file starts over. `ENV:OGLES3/LogMax` sets the cap in KB (0: none); a
file named in `OGLES3/LogFile` (the test packages' results) has none
unless it is set. ReadMe, `ogles3.doc` (ENVIRONMENT), README.md. Checked
on the PC: `log_cap` and `log_open` copied unchanged into a harness with
POSIX stand-ins for DOS (2,000 flushes of 700 bytes: five rotations, the
file never above 256 KB, the two at most 523,774 bytes; a named file
uncapped; LogMax 0, 1, 64, junk, empty); the library builds. **Not run on
the A1200 yet.** In the 1.0-beta2 archives, rebuilt (the developer's call): the
library and `v3dglslc3` dated 05.11.2026, `sdl dist`, the user archive
checked unpacked (the date, the port, `OGLES3/LogMax` in the library), the
demos zip with only `libs/ogles3.library` replaced; `SHA256SUMS` checks.

**Release 1.0-beta2 (2026-11-04, the developer's call), for the compiler
port below.** `OGLES3_RELEASE` 1.0-beta2; the library stays version 1.0,
dated 05.11.2026 since the log cap above (04.11.2026 first; its `$VER` and `v3dglslc3`'s). `Install-ogles3`: an
installed `LIBS:v3dglslc3` is replaced whatever its version (beta1's is
1.0 too and would have been kept), and the library and the compiler are
deleted before each copy, so a failed copy is not hidden by beta1's 1.0
answering `Version`. README.md and the ReadMe say what is new; the release
name in GettingStarted, `ogles3.doc`, ReadMe-SDL, `docs/SDL.md`. Archives:
`sdl dist` (beta1's left `release/dist/`), the user archive checked
unpacked (both binaries 04.11.2026, the new port name, the installer; 05.11.2026 after the log cap);
`ogles3-1.0-beta2-demos.zip` made from beta1's with its ReadMe.txt's
release name and `libs/ogles3.library` replaced, the other 179 files byte
for byte; `SHA256SUMS` checks. The installer's new steps are **not run on
the A1200 yet** either: over a beta1 install, `Execute Install-ogles3 ALL`
and `Version LIBS:ogles3.library FULL` / `LIBS:v3dglslc3 FULL` (05.11.2026).

**Own compiler port (2026-11-04, a user's report; in 1.0-beta2).**
ogles3 and ogles2 1.x served their compilers on the same public port,
`v3dglsl compiler` (and with the same request version, 1): the library
that came second sent its programs to the other's compiler (ES 3 shaders
failed in ogles2's GLES2 context, ES 3-only requests were refused, ES 2
programs went into `OGLES3Cache:` from ogles2's compiler, and the other
way round), and either library's expunge stopped the other's compiler
(its QUIT goes to the port by name). `v3dp/v3dglsl_port.h`'s
`V3DGLSL_PORT_NAME` is now `v3dglsl3 compiler`, and the server process
takes that name too (`compiler.c`, `v3dglslc-remote`); ogles2 1.x is left
as it is. A `v3dglslc3` from before the fix with the new library never answers:
the library gives up after 60 s and its log says so (one older than the
library?); `Install-ogles3` installs the two together. Built (the library,
`v3dglslc3` m68k, `v3dglslc-remote`: each holds the new name, none the
old); released as 1.0-beta2 (above). **Not tested on the A1200 yet** (busy): run
an ogles2 program that compiles, then an ogles3 one, then `Avail FLUSH`,
and in the other order.

**The 1.0-beta1 archives rebuilt (2026-11-01, the developer's call: the
same release name and library version 1.0, dated 01.11.2026).** The
ReadMe, `ogles3.doc` (the new extensions, CONFORMANCE) and README.md have
the full runs' results; both compilers rebuilt (`v3dglslc3 1.0
(01.11.2026)`, 34 of 34 programs identical); the two ES 3 examples'
Makefiles quote `$(OGLES3)` (the release builder's path has a space).
`build_release.sh dist sdl`: all five archives in `release/dist/`, the
examples built with GCC and vbcc. Tested from `ogles3-1.0-beta1.lha` on
the A1200: unpacked with its LhA, `Execute Install-ogles3 ALL`
(`ogles3.library 1.0`, `v3dglslc3 1.0`), the six examples each running
(Boing 2026 ES3 33 fps, Boing Ocean ES3 47 fps at 640x480). **Trap:**
the compiler scripts' `OUT` defaults to `~/ogles2-build` (local.env's
note): a build without it overwrote the 1.x line's host compiler, rebuilt
from `C:\- CPP\ogles2` since (8 of 8 identical).
**The repository trimmed (the developer's call):** ogles2 1.3.2's archives
left `release/dist/` (they are the ogles2 repository's), and the 541
result folders up to 2026-10-19 (ogles2's work, 162 MB, all in the ogles2
repository) left `tests/a1200/results/`; the history rewritten without
them (git filter-repo) and force-pushed. Results cited before 2026-10-20
are in github.com/ladislawv/ogles2.
**The source drawer renamed (2026-11-01, the developer's call):** `ogles2/`
is `ogles3/`, and its header `ogles2_internal.h` is `ogles3_internal.h`
(`git mv`: `git log --follow` keeps their history). The `ogles2_` prefix of
the library's functions and the generated `ogles2_api.h` stay: no program
sees them, and fixes from the 1.x line still port. The Makefile, the
generator (its output in `$(B)/gen/ogles3/`), CI, the compiler and release
scripts and the tools follow; the library builds byte for byte the same.
Older entries below name `ogles2/` paths: they are now in `ogles3/`.
`tools/perf/q3cmp.sh` takes ogles2 1.3.2's archive from the 1.x copy
(`OGLES2_LHA`).
**Quake III again (2026-11-01, `q3cmp.sh run 3` after a warm-up, the
renamed tree's build):** ogles2 1.3.2 7.88 ms a frame (126.8 fps), ogles3
**7.88 ms (126.8 fps)**, back end 4.98 / 5.00 ms; a run's spread about
1.5% (`ogles2-q3o2/-q3o3-20261101-181822` to `-182147`). On 2026-10-29
126.2 / 125.2: ogles3 now level with 1.x. The game from
`~/ioq3-amiga-ogles3` (the fork at `5e6a9ea`), the script's default since
(`C:\GitHub\ioq3-amiga`, the old one, is gone).

**The demos' keyboard (2026-11-02, a user's report).** Started from a
launcher (Caffeine OS) or an icon, Boing 2026 ES3 took no Esc or E, Boing
Ocean ES3's E switched to ES 2 and not back, and its FULLSCREEN could not
be quit, the launcher's console coming back after every close at 100% CPU.
Their status lines (printf) went to a console window, which takes the
keyboard when it opens: Boing 2026 printed at its start, Boing Ocean at E
and, in FULLSCREEN, its title once a second. From a real Workbench start
`ReadArgs` waited for a command line in libnix's console and the window
never opened (the ES 2 examples too). Now: status lines through `say()`
(printed, the window with the keys activated again; nothing from
Workbench), the fullscreen title not printed, a fullscreen backdrop window
activated whenever its screen is in front, no `ReadArgs` without a Shell
(the ES 2 `boingocean` and `boing2026` too), the run's summary only for
`FRAMES`/`TIMING`. Checked on the A1200 started both ways (`Run` with an
`AUTO` console, `WBRun`), keys from `amictl key`: E switches ES 3, ES 2,
ES 3, Esc quits, window and FULLSCREEN; no console left. The
1.0-beta1 archives rebuilt (`release/dist/`). Beside them
`ogles3-1.0-beta1-demos.zip`: the two ES 3 demos with `libs/ogles3.library`
and their 104 shader binaries (work/v3dp-b3, -o3 and the ES 2.0 Boing
Ocean's four their E mode draws with), no compiler; unzipped on the A1200,
all 14 and 21 programs from its `shaders/`, none compiled. Made by hand,
not by `build_release.sh`.

**Plan: OpenGL ES 3.2's features the Pi 4's GPU has (2026-10-31, the
developer's request).** What V3D 4.2 can do comes from Mesa's driver for
it (`src/gallium/drivers/v3d/v3d_screen.c`, `v3dx_format_table.c`, the
reference tree in `~/fetch-ext-test/reference/mesa`): geometry shaders
(up to 256 output vertices, 32 invocations), texture buffers (RGBA views
only), cube map arrays, independent blending per render target,
framebuffer fetch (coherent), sample shading, ASTC LDR (all block sizes,
linear and sRGB), robust buffer access, a reset counter. **Not:**
tessellation (no stage; Mesa's v3d stops at GLSL ES 3.10 for that reason).
ES 3.2 needs tessellation, so the library cannot report version 3.2 (the
`ES_VERSION` 32 request stays refused); it offers ES 3.2's parts as the
extensions ES 3.2 was made of, in ES 3.1 contexts, as Mesa does on this
GPU. Tessellation emulated with compute shaders is not planned (a week at
least, slow, no program on the Amiga wants it).

The dEQP-GLES31 run of 2026-10-31 reported 24,056 cases not supported;
each item names the groups it should turn into passes. In order, cheapest
and most used first:
1. **Names for what exists** (a day): `EXT_draw_elements_base_vertex`
   (the OES one's entry points under EXT names; `draw_base_vertex` 114);
   `OES_primitive_bounding_box` / `EXT_primitive_bounding_box` (the
   bounding box is a hint: kept and queried, never used;
   `primitive_bounding_box` 227); `EXT_shader_implicit_conversions` and
   `EXT_shader_io_blocks` (compiler only: the extension flags in
   `v3dglslc`'s Mesa context; `shaders-implicit_conversions` 2,068,
   parts of `shaders-linkage`).
   **Base vertex and bounding box done 2026-10-31:** the extension
   offered only `glDrawElementsBaseVertexOES`; now its Range and Instanced
   entries too, all of them under the EXT names, and
   `glMultiDrawElementsBaseVertexEXT` (`draw.c`); `GL_EXT_draw_elements_
   base_vertex` in every context. `glPrimitiveBoundingBoxOES`/`EXT` keep
   the box (`state.bounding_box`, default (-1,-1,-1,1), (1,1,1,1)),
   `GL_PRIMITIVE_BOUNDING_BOX_OES` answers it; both names in ES 3.1
   contexts. **Found on the way:** a draw range wider than the vertex
   arrays (legal: it need only hold the indices) drew nothing; now the
   indices' own range is scanned then (`draw_elements`, `arrays_ok` quiet
   with no name). dEQP-GLES31 `draw_base_vertex` 114 of 114
   (`ogles2-m8-3-20261031-173812`), `primitive_bounding_box` 45 passed, 182
   not supported (geometry and tessellation stages); dEQP-GLES3 `draw` 323
   of 323; `m8-5` 270, `m5-1` all but its known one; drawbench as before
   (the same draw 6.48 us, `ogles2-drawbench-20261031-174119`).
   **The compiler's two done the same day:** Mesa's compiler takes
   `EXT_shader_implicit_conversions` and `EXT_`/`OES_shader_io_blocks` in
   ES 3.1 already (`dummy_true`; a test program with both compiled and
   linked); the library names them (ES 3.1 contexts). dEQP-GLES31
   `shaders-implicit_conversions` 1,034 passed (the other 1,034 its ES 3.2
   cases), `shaders-linkage` 131 (121 before), `shaders-arrays_of_arrays`
   292 and `shaders-uniform_block` 142 as before, none failed
   (`ogles2-m8-3-20261031-203203` on). **Item 1 done.**
   **A freeze again:** the first run stopped the whole A1200 on
   `implicit_conversions...div.int_to_vec2_fragment` (19:39, reset by
   hand), a division like the 2026-10-30 freeze; its 168 division cases
   three times since and the whole group: no freeze. Not tied to the
   case: the A1200 had run 8 hours since its reboot (the other one 3.5).
   To watch.
2. **Sampler state** (2-3 days; **written 2026-11-16 but for stencil8, not
   run yet**, at the top): `EXT_texture_sRGB_decode` (the sampler's
   or texture's `SKIP_DECODE`: the linear format in the texture state;
   `srgb_texture_decode` 21); `EXT_texture_border_clamp` (V3D 4.2's border
   colour words in the sampler state, `CLAMP_TO_BORDER`; parts of
   `texture`); `OES_texture_stencil8` (STENCIL_INDEX8 textures, the S8
   image `ogles2_texture_s8_surface` already keeps for D32F_S8;
   `stencil_texturing`, `fbo`).
3. **Per-target blending** (2 days; **written 2026-11-16, not run yet**):
   `EXT_draw_buffers_indexed`
   (`glEnablei`, `glBlendFunci`, `glBlendEquationi`, `glColorMaski`: the
   render list's per-target blend and mask, today one for all;
   dEQP-GLES3 `draw_buffers_indexed` 76).
4. **Textures the GPU reads as they are** (a week; **cube map arrays
   written 2026-11-16, not run yet**):
   `EXT_texture_cube_map_array` (the TMU's cube arrays, `samplerCubeArray`,
   images), `EXT_texture_buffer` (a buffer's words as a 1D texel array;
   formats other than RGBA through the swizzle as Mesa does),
   `OES_texture_storage_multisample_2d_array`, `KHR_texture_compression_
   astc_ldr` (blocks given to the GPU as they are, no CPU decoding; ASTC
   HDR not). Parts of `texture` (most of its 2,098), `image_load_store`,
   `state_query`.
5. **Copies** (3 days; **written 2026-11-16 for textures, not run
   yet**): `EXT_copy_image` (`glCopyImageSubData`: the CPU's
   copy between the GPU images, uncompressed and compressed, the TFU where
   it fits; `copy_image` 12,395, a third of dEQP-GLES31).
6. **Multisampling's shader parts** (a week): `OES_sample_shading`,
   `OES_sample_variables` (`gl_SampleID`, `gl_SamplePosition`,
   `gl_SampleMaskIn`, `gl_SampleMask`), `OES_shader_multisample_
   interpolation` (`interpolateAtSample`/`Offset`/`Centroid`): the
   fragment shader run per sample (the V3D state's per-sample flag, the
   compiler's keys); needs the MSAA contexts of §6 (`sample_shading` 28,
   `sample_variables` 207, `multisample_interpolation` 169; run with
   `MSAA=1`).
7. **Framebuffer fetch and advanced blending** (a week):
   `EXT_shader_framebuffer_fetch` (the TLB read, Mesa's `fbfetch`; not ES
   3.2 core but what the next one is built on), then
   `KHR_blend_equation_advanced` (the advanced equations in the fragment
   shader on the fetched colour, Mesa's NIR lowering;
   `blend_equation_advanced` 102, `shaders-framebuffer_fetch` 44).
8. **Robustness** (2 days; **written 2026-11-16, not run yet**):
   `KHR_robustness` / `EXT_robustness`
   (`glGetGraphicsResetStatus` from the GPU resets `device.c` already
   counts, the `glReadnPixels`/`glGetnUniform*` entries; robust buffer
   access the GPU gives).
9. **Geometry shaders** (3-4 weeks, the large one): `EXT_geometry_shader`
   (and `EXT_gpu_shader5`'s parts the GPU has: `precise`, `fma`, sampler
   array indexing, gather offsets). The compiler: Mesa's v3d GS stage
   (`v3d_compile` for `MESA_SHADER_GEOMETRY`), a new variant kind in the
   `.v3dx` images; the library: the GS state record and the pipeline's
   vertex-GS-binning order (Mesa's `v3dx_draw.c`, `GEOMETRY_SHADER_STATE`),
   the primitive types `*_ADJACENCY`, layered rendering
   (`glFramebufferTexture`, `gl_Layer`), the queries. dEQP
   `geometry_shading` 207 and the geometry variants in
   `shaders-builtin_functions`, `program_interface_query`, `layout_binding`
   and others.

Each item: its dEQP groups whole, then `m8-5`/`m8-1` (a test of its own
there), and the speed of drawbench unchanged (none of these may touch the
draw path's common case). About 9-10 weeks in all, item 9 half of it.
After them dEQP-GLES31's not-supported cases should be tessellation's and
ASTC HDR's only.

**Plan: the remaining gaps before the full dEQP runs (2026-10-30, the
developer's request).** An audit of every "not yet" in this plan against
the code and the later entries: most are stale. `glTexStorage2D/3D`,
`glCopyTexSubImage3D`, `glCompressedTexImage3D`/`SubImage3D` and layers as
framebuffer attachments were done in stage B item 8 and 11 (§5, after the
note at "Not yet: `glCopyTexSubImage3D`"); ES 3.1's vertex array object form
in stage D item 5; textures, images and atomic counters in compute shaders,
and robust storage, image and shared access (Mesa patch 0017), in stage D
items 1-2. Every dEQP-GLES31 group of `gles31-main` has passed on its own
(§7's last entries); the "not supported" cases are ES 3.2 and extensions
the library does not offer. What is really left, in order (items 1-5
**done 2026-10-30**, below each):
1. **The stale notes** (an hour): the "Not yet" sentences in §5 item 8, §5
   item 3 ("not yet in ES 3.1's form"), §7 item 1, and `ogles3/compute.c`'s
   header comment ("Not yet: textures and images in a compute shader...,
   atomic counters") say what was done instead, with the entry that did it.
   **Done:** each now says where the work was finished.
2. **Transform feedback read by the GPU in the same job** (§6 item 1's open
   point; a few days): a buffer written by transform feedback and read in
   the same job as a uniform buffer is not waited for today (vertex and
   index reads render the job first, through the CPU). Mesa's way:
   `WAIT_FOR_TRANSFORM_FEEDBACK` and `TRANSFORM_FEEDBACK_FLUSH_AND_COUNT`
   before such a draw (`v3d_emit_wait_for_tf_if_needed`,
   `v3dx_draw.c:290-336`, Appendix B.3), the buffer's GPU copy the one
   read. Test: an `m8_draw` case (feedback into a buffer, a uniform block
   read of it by the next draw, checked by pixel), then dEQP-GLES3
   `transform_feedback` again.
   **Done:** `draw.c`'s `xfb_wait` (a draw whose vertex stage reads a
   uniform block bound to a buffer fed back in the open job, after a
   feedback draw since the last wait: `FLUSH_TRANSFORM_FEEDBACK_DATA`,
   `WAIT_FOR_TRANSFORM_FEEDBACK` 255; `ctx->xfb_draws`, `xfb_waited`;
   `ogles2_buffer_uniform_fed_back`). `m8_draw`'s `test_xfb_ubo`
   (`es3tfub`: 999 triangles fed back with the rasterizer off, then the last
   ones' words read as the vertex shader's block in the same job): `m8-5`
   58 of 58, 205 of 205 (`ogles2-m8-5-20261030-135712`). On this A1200 the
   test passed without the wait too (`-135624`, the wait off; the library
   found the buffer fed back in the same job): the binner seems to finish a
   draw's feedback before the next draw's vertex shaders. The wait stays,
   as Mesa's: the hardware does not promise that order.
3. **The compiler's state between programs** (§1, "Open points"; a day or
   two to find): a program's default variants can depend on the program
   the same `v3dglslc` process compiled before it (`es3uni` after
   `es3tex`: 7 bytes differ). A cached binary must not depend on the order
   of compiles. Find the state Mesa keeps across links in the server
   (`tools/v3dglslc`), reset it per request, then `compare_v3dp.sh` with
   the programs compiled in two orders.
   **Done:** reproduced on the PC (`es3uni` alone against after `es3tex`
   in one run: 9 bytes, `sampler_is_32b` 63 and 1 in its keys). The
   key-state textures `bind_samplers` binds (32-bit ones for the wide
   variants) stayed in the driver: the state tracker sends a stage's sampler
   views only while its program reads samplers, so a program without any
   kept the last one's, and V3D's key takes `sampler_is_32b` from the views
   bound. `bind_samplers`' restore now drops every stage's views in the
   driver (`set_sampler_views`, 0 views), as in a fresh process. The 42
   test programs' files identical compiled alone, in one run and in one run
   in reverse order. Both compilers rebuilt (host and m68k).
4. **`derivate.dfdx.texture.basic.float_mediump`** (seen failing once, 12
   pixels): run it 20 times; fix or document as a deviation.
   **Done:** 20 of 20 passed (`ogles2-m8-2-20261030-140719` on): not
   reproduced; watched in the full runs. On the way: the dEQP-GLES3
   package ran nothing with the release library in `LIBS:` (it gives a 3.1
   context for 3.0; the AmigaOS platform wanted "OpenGL ES 3.0" and threw
   NotSupported): `ports/deqp/src/tcuAmigaPlatform.cpp` takes a 3.1
   context for dEQP-GLES3 too.
5. **GPU-written data used by the GPU** (performance, not conformance;
   §8's risk "a full stall and a swap at every use"; a week): a buffer
   written by transform feedback or a compute shader and then used as
   vertices, indices or indirect commands waits for the render and is
   swapped back by the CPU. The 32-bit words' GPU copy can be read as they
   are (vertices of 32-bit types, 32-bit indices) and indirect commands by
   the hardware's indirect packets (`INDIRECT_VERTEX_ARRAY_INSTANCED_PRIMS`,
   `INDIRECT_INDEXED_INSTANCED_PRIM_LIST`): no wait, no swap. Only once
   1-4 are done and the full runs pass.
   **Done (the developer's call, before the full runs):**
   - **Vertices:** an array in a buffer the GPU wrote (`xfb_job`,
     `cs_written`) whose elements are whole 32-bit words read as they are
     (float, fixed, integers read as integers, 10-10-10-2), at word
     boundaries, is read from the buffer's words (`buffer.c`,
     `ogles2_buffer_gpu_words`; `draw.c`, `gpu_array`, `gpu_source`):
     no wait, no copy back. Smaller components lie byte-swapped in the
     words, and integers read as floats are converted on the CPU: those
     keep the CPU path. A buffer a draw of the open job writes as storage
     (`sto_job`: those fragment shaders run at the render, after the
     binning) keeps it too.
   - **Indices:** 32-bit indices the GPU wrote, `glDrawElements*`
     (`gpu_elements`): read where they lie, nothing rebased, the base
     vertex in `INDEXED_PRIM_LIST`'s index offset, every array its whole
     buffer from vertex 0 (`gpu_draw`, `arrays_whole`: the CPU does not know
     which vertices are read; client arrays keep the CPU path).
   - **Indirect commands** the GPU wrote (`gpu_indirect`): read by the
     GPU, packets 33 and 37 (`indirect_packets`, one record, strides 20 and
     16), whole arrays; 32-bit indices where they lie (the GPU's words or
     the shadow's in the GPU's order), 8- and 16-bit ones the whole buffer
     converted once a job (the CPU path's conversion).
   - **Order:** transform feedback of the open job is waited for before
     such a draw (`ctx->draw_fed`, `xfb_wait`); a compute dispatch is
     already finished when it returns.
   - **Tests:** `m8_draw`'s `test_gpu_written` (`es31gpu.comp` writes
     vertices, indices and both commands; `glDrawArrays`,
     `glDrawElements`, both indirect draws, then the CPU's read-back):
     `m8-5` 58 of 58, 210 of 210 (`ogles2-m8-5-20261030-150317`), the log
     naming each path once; `m7-6` all, `m5-1` 257 of 257 run alone
     (`-150355`; after other packages its "destroy returns the memory"
     fails, 27,853,056 bytes, as before this work). dEQP-GLES31
     `draw_indirect` 203 of 203 (its `compute_interop` cases take these
     paths; `-150436`), `compute` 195 of 195, dEQP-GLES3
     `transform_feedback` 987 passed, 333 not supported, as before.
   - **Speed:** the first version made draws on repeated data 15-20%
     slower in drawbench (the same draw 7.1-7.4 us against the committed
     build's 6.5, probe P's vertex and binning stages larger), though they
     take none of these paths: the checks in `draw_arrays`' vertex loop
     and binning part changed GCC's code there. The GPU cases now have a
     loop of their own (`gpu_sources`, out of line, only once GPU writes
     were seen or for a `gpu_draw`), the indirect packets too
     (`indirect_packets`), the rest `__builtin_expect`ed: the same draw
     6.55 us again, the state-change draws 0.62-0.68 of ogles2's as
     yesterday. The committed build (`1040a1a`, the same draw code that
     measured 6.08 on 2026-10-29) measures 6.48 today: the A1200 differs
     by about 6% from day to day; this code and it agree.
6. **The developer's decisions:** the extensions dEQP reports as not
   supported (`EXT_texture_sRGB_decode`, `OES_texture_stencil8`,
   `EXT_texture_border_clamp`, ...: ES 3.2's own) come later, after the
   full runs (decided 2026-10-30).
   **The shader cache in subdrawers: done 2026-10-30.** A file goes in
   `OGLES3Cache:<d>/`, `d` the first hex digit of its name (16 drawers,
   made when missing; `compiler.c`, `ogles2_cache_subdir`): images,
   variants, pipelines and shader records (`program.c`). Lookups try the
   subdrawer, then the cache's top, where caches before it kept their
   files flat (read, never written; a file refused there is compiled again
   into the subdrawer). Without the assign, `T:` stays flat. The test
   packages that empty their cache now `Delete cache/#? ALL`; `m8-1`'s
   step 7 collects the `.v3dx` files with `List ... ALL FILES`. Checked:
   `m8-1` (16 subdrawers, an old flat file refused and replaced, step 7
   210 of 210), `m8-5` 210 of 210, `m5-1`.

Then the full runs the beta skipped (§1's release note): dEQP-GLES2, -GLES3
and -GLES31 whole, the GLES2 regression set (`m5-1` and the rest), the
speed against 1.x (drawbench, `q3cmp.sh`, Doom 3's timedemo), and a
1.0-beta2 with the speed work of 2026-10-29.

**The full runs of 2026-10-30** (`ports/deqp/run_full.sh`, every case list
of a package, one watched run each, every shader compiled on the PC:
`compile_bridge.py` and the A1200's `v3dglslc-remote WAIT NOFALLBACK`).
dEQP-GLES31 is left for the next day (the developer's call).
- **dEQP-GLES2** (`m7-1`, 17,165 cases, 88 minutes, the build before the
  fixes below; `ogles2-m7-1-20261030-153825` to `-170110`): 17,091 passed,
  44 failed, 9 quality and 3 timing warnings (`flush_finish`), 18 not
  supported (`multisample`: no MSAA context in this run). The failures:
  the 25 cube cases of the documented deviation (seamless filtering,
  DEVELOPMENT_PLAN §13); 18 `fbo.completeness.renderable` cases (below,
  fixed); `texture.format.rgb888_cube_pot` (below, intermittent).
- **dEQP-GLES3** (`m8-2`, 44,768 cases, 17:53-23:37, the fixed build;
  `ogles2-m8-2-20261030-175334` to `-233015`): 42,860 passed, 2 failed, 1
  froze, 1,892 not supported (extensions left for later, compressed
  formats, multisampling), 11 quality and 2 timing warnings. `fbo` 2025,
  `fragment_ops` 3174, `state_query` 943 (its old failures gone), `ubo`
  2357, `texture` 4500 of 5895. The failures: `derivate.dfdx.texture.basic.
  float_mediump` (item 4 above, 12 pixels again, in the whole group) and
  `texture.format.unsized.luminance_alpha_cube_pot` (below). The freeze:
  `shaders.operator.binary_operator.div_assign_effect.highp_uvec3_uint_vertex`
  (21:19, the whole A1200 stopped, no requester; reset by hand, the list
  went on after it).
- **Fixed on the way:**
  - **A crash in `glClearBufferfv`/`iv`/`fi`** (`frame.c`, `clear`): the
    colour loop read `cv[0..3]`, which depth and stencil clears pass as
    NULL; since `-O3` (2026-10-29) GCC inlines `clear` there and made the
    NULL read a `trap #7` (SmartCrash "trap instruction #7" in
    `fragment_ops.scissor.clear_fixed_buffer`, a scissored depth clear).
    No colour is read without one now; `frame.s` has no `trap #7` left.
    `program.s` keeps five, in `glGetProgramiv` and
    `glGetActiveUniformsiv`: GCC's copies of `active_attrib`/
    `active_uniform` lookups the loop condition already found, never run.
    **Trap:** after a GCC flag change, `grep "trap #7" $B/asm/*.s`.
  - **GLES2 contexts' sized formats** (`texture.c`): `e58b872` offers
    `EXT_texture_rg`, `OES_depth24`, `EXT_texture_type_2_10_10_10_REV` and
    `OES_required_internalformat` to GLES2, but `glTexImage2D` still
    refused their formats there: R8, RG8, RGB10_A2, RGB10 (new,
    `sized_base`), DEPTH_COMPONENT24, and RGB in 2_10_10_10_REV words (in
    ES3 contexts too, as Mesa: the extension is offered to both; stored as
    RGB10A2, alpha one). R8 and RG8 of a GLES2 context are
    colour-renderable (`rt_out`, `EXT_texture_rg`). dEQP-GLES2 `fbo` 705
    of 709 and 4 quality warnings (float RED/RG, which GLES2 cannot render
    to; `ogles2-m7-1-20261031-000757`), `negative_api` 246 of 246;
    dEQP-GLES3 `fbo` 2025 as before, `negative_api` 310 and 4 not
    supported.
  - **`run_full.sh`:** `m7-1`'s `Run-M1` takes `PROGRESS=1` (the watcher's
    progress file, as `m8-2`'s); a dEQP that crashed (its requester keeps
    the task and its open result file, so every later list lost its
    results: `fragment_ops.qpa` "not found") is logged `CRASHED`, the A1200
    rebooted, and the list goes on after the case.
- **Intermittent, not reproduced:** the two cube format cases (one face
  wrong by up to 193, the other five right; alone 2 x 18 and 2 x 146
  passed, GLES2's whole `texture` twice with only the deviation's 24),
  the derivate case (40 cases 3 times, the whole group 3 times, 556 of
  556), the freeze (the 42 unsigned divisions twice). The library logs
  show no GPU reset near them. Each came hours into a run; to look at if
  they recur (a face's upload, the A1200 itself).
- **Regression:** `m8-5` 270 of 270, `m7-6` all, `m5-1` all but its
  known "destroy returns the memory" after other packages
  (`ogles2-m8-5-20261031-002107` on).
- **dEQP-GLES31** (`m8-3`, 37,802 cases, 2026-10-31 11:23-14:18, the
  fixed build; `ogles2-m8-3-20261031-112347` to `-141806`): 13,746
  passed, **none failed**, 24,056 not supported (`copy_image` 12,395,
  `shaders-implicit_conversions` 2,068, `program_interface_query` 1,913,
  `texture` 2,098, `shaders-builtin_functions` 1,342, tessellation,
  geometry shaders, bounding boxes, advanced blending, sample shading and
  the multisample groups: ES 3.2's and the extensions left for later), no
  hang, no crash. `draw_indirect`'s 203 passed and 18 not supported are
  from its `.txt` (the `.qpa`'s transfer timed out). `draw_base_vertex`'s
  114 are not supported though GLES2 contexts offer
  `OES_draw_elements_base_vertex`: dEQP-GLES31 looks for
  `EXT_draw_elements_base_vertex` (or ES 3.2); to look at with the
  extensions.
- **Next:** the 1.0-beta2 (made 2026-11-04 for the compiler port, at the top; the two freezes still open).

**Plan: Boing Swarm (2026-11-02, the developer's request).** A new ES 3.1
demo: thousands of boids that flock into a spinning Boing ball, burst apart
on a bounce and swarm back; the design is the developer's
`BOING_SWARM_PLAN.md` (outside the repository): its show, look, the ES 3.1
feature for each job, a budget of 14-16 ms at 640x480, and the build order
(1 measure, 2 the ball, 3 the flock, 4 the show, 5 the look, 6 the ES 2 way
and capture mode, 7 release). Success: 8192 boids at 30 fps or better, the
68k under 20% busy.
- **Step 1, the compute benchmark (done 2026-11-02):**
  `tests/perf/swarmbench/` (its shaders in `shaders/`, compiled offline,
  `.comp` included) and the package `tests/a1200/swarm` (`Run-Swarm`). The
  boids live in two storage buffers (position and velocity, swapped each
  frame); the simulation writes positions into an RGBA32F image too, which
  the boids' draw (one instanced draw of 4-vertex strips, lit balls in the
  fragment shader) reads with `texelFetch`. The neighbour grid: 32^3 cells
  of 0.5; count (`atomicAdd`, each boid's rank kept), scan (one group of 128,
  shared memory; it also zeroes the counts), scatter, then flocking over
  the 27 cells, at most `MAX` neighbours looked at. A1200, 640x480 full
  screen, 4x MSAA, 300 frames:

  | Run | fps | Simulation a frame |
  |---|---|---|
  | free (pull only), 4096 / 8192 / 16384 | 202 / 152 / 105 | 0.97 / 1.52 / 2.76 ms |
  | grid + flocking, MAX 24: 4096 / 8192 / 16384 | 78.1 / 50.1 / 29.3 | 8.8 / 14.9 / 27.2 ms |
  | grid, 16384, MAX 12 / 8 | 37.5 / 41.3 | 20.0 / 17.4 ms |
  | vbo (free's buffer drawn as vertices), 16384 | 103 | 2.79 ms |

  Findings: (1) the GPU runs the pull alone at 170 ns a boid; a dispatch
  costs about 0.5 ms however small (scatter 0.6-0.9, count 0.8-1.6). (2)
  Flocking is the cost: 1.4 us a boid at 24 neighbours, 0.8 at 8; the grid's
  three passes 3.6-4 ms whatever the count (the scan 1.5 ms alone, one
  group: to make wider). (3) The storage buffer drawn as an instanced
  array costs nothing measurable over the image (the copy back through the
  68k of 512 KB is hidden in the dispatch's wait), so both ways are open.
  (4) The draw of 16384 lit balls: about 1.5 ms plus the render (`finish`
  5 ms with the simulation, 9 ms in `draw`, where the image was never
  written and every boid lies at the origin: overdraw, not a measure).
  So: 8192 flocking boids at 50 fps meets the target with room for the
  look; 16384 reach 30 only with the free flight or flocking at half rate.
  The picture (8192, grid) already reads as the ball, red and white checks
  of boids; it is a little taller than wide, to look at in step 2. Then
  (the developer's request) each boid as wide as its share of the surface
  and see-through (premultiplied alpha, soft edge, no depth test), so the
  far side shows through: the draw's cost unchanged (16384, MAX 8: 41.9
  fps). The blended draw needs a shader variant the offline compiler does
  not make: the first run compiles it on the Amiga (12.5 ms a frame in
  that run's average), the cache has it after. Then the boids as lights
  (the developer's request): a small white-hot core in the boid's colour
  and a faint glow, added (`GL_ONE, GL_ONE`), the glow 1.6 times a boid's
  share of the surface. Added lights cost fill: 16384, MAX 8: 35.8 fps
  (the render 7 ms against 4.7 with the balls). The near side brighter
  than the far (the vertex shader's `v_bright`, from 0.2 at the ball's back
  to 1 at its front): the front's checks read over the back's (35.1 fps).
  A star on each light (four rays and two fainter diagonals, a fifth of the
  core): at 640x480 a boid's square is about 8 pixels, so the rays show as
  a sparkle more than a shape; five more `exp` a pixel cost 3 ms of render
  (31.9 fps). Then billboards with a texture (the developer's request):
  the light made once by the program into a 64x64 RGBA8 texture, mipmapped
  (red the core and its star, green the glow), each boid a square along
  the camera's right and up (`u_right`, `u_up`) sampling it: one texture
  read instead of the `exp`s, 36.1 fps (16384, MAX 8). Trap: the program
  must link `-lm881` (the examples' maths library) with `-m68881`; `-lm`
  gave `exp` garbage, every texel bright, the ball solid white. The front
  3x brighter (`v_bright` 0.2 at the back to 3 at the front); then all of
  it half as bright (the fragment shader's factor 1.6 -> 0.8). Fixed: the
  checker came from the spun longitude, so it stood still while the boids
  orbited through it; now from each boid's own (`phi`), it turns with them.
- **Optimised to 60 fps and more (2026-11-02, the developer's request; the
  spin also halved):** 16384 boids flocking, 640x480, from 34 to **70.0
  fps** (14.3 ms a frame). What each step gave (`TIMING`):
  1. MSAA off by default (`MSAA` turns it on): lights added up need none;
     the render 8.3 -> 6.5 ms (38.9 fps).
  2. The grid 16^3 cells of 0.5 over -4..4 (was 32^3 over -8..8): the scan
     1.5 -> 0.55 ms. The count folded into flocking (each boid counted
     into the cell it moved to, for the next frame; a count pass only on
     the first frame): one dispatch less, 1.6 ms (45.5 fps).
  3. Half the boids look for neighbours a frame, with twice the steer: by
     whole work groups (`(i >> 7)`), not by boid: the GPU runs 16 boids side
     by side, so alternate boids saved nothing (13.3 -> 12.0 ms), whole
     groups did (8.8 ms; 53.8 fps). The search stops at `MAX` found, also
     between cells (8.0 ms; 56.4 fps).
  4. `EVERY=n` (default 3): an n-th of the groups look a frame, n times the
     steer: 6.8 ms (60.5 fps; 4: 63.2).
  5. Only the light's inner 70% drawn (its faint outer glow cut, the light
     on screen the same size): the render was fill (`SIZE=50`: 6.5 -> 3.2
     ms), now 4.4 ms: **70.0 fps** with `EVERY=3`, 64.2 with 2.
  Tried and dropped: the homes read from a buffer made once instead of
  computed (the pull pass 2.7 -> 3.1 ms: the GPU computes faster than it
  reads); no `glFinish` after the swap (the next dispatch waits for the
  render instead: the same 60.6 fps; it is now `TIMING` only). A frame
  now: scan 0.55, scatter 0.8, flocking 6.8, draw calls and swap 1.7,
  render 4.4 ms, one after another (each dispatch waits for the render
  before it). The ball is round now (the taller shape is gone with the
  old grid's flocking).
- **Steps 2-3, the program (2026-11-02):** `release/examples/boingswarm-ogles3/`
  (`boingswarm-ogles3.c`, `shaders/`, `Makefile`, `ReadMe.txt`; built into
  the `swarm` package's `bin/` by its `build.sh`). The benchmark's passes
  (count once, scan, scatter) and one simulation shader, `sim.comp`, whose
  forces the show scales: the pull to the ball (`u_pull`), a flow round a
  wandering centre for the murmuration (`u_flow`: a swirl, slow waves, a
  pull back beyond 6 units), a burst kick (one frame, each boid a little
  off its own direction and speed: a storm, not a growing ball), flocking
  (8 neighbours, every 3rd frame). The grid wraps (cell coordinates modulo
  16), so the swarm flies anywhere without piling into border cells. The
  camera circles (a real look-at; the billboards face it, brightness by
  distance to the eye). The timeline: the gathering (0-12 s, from a shell
  14-20 units out), the Boing (to 35), the burst (35), the murmuration
  (37-55), the return (55-65), then again from the Boing; Space pauses.
  Defaults: 16384 boids, no MSAA, a 640x480 window, 1280x720 full screen.
  A1200, the whole show: **74.6 fps** at 640x480, **65.7** at 1280x720
  (sim 7.1, scan 0.6, scatter 0.8, draw calls 1.6, render 3.1/5.0 ms).
- **Step 4, the show (2026-11-02; the developer: no 60 fps limit for now,
  optimised later):** the ball bounces as in 1984 (across x = +-4, a bounce
  every 1.4 s, 3 high; its centre `u_centre`) over a floor (`floor.vert`,
  `floor.frag`: dark checks of 1.5 with faint violet lines, fading out
  beyond 9 units, and the ball's soft shadow, fainter and wider as it
  rises, faded with the pull). Boids slide on the floor (y = 0). Each held
  landing (`u_hit`) knocks about 65 boids loose (0.4%), free of the pull
  for 0.9 s (`vel.w` counts it down) and falling as sparks. The burst comes
  on the first landing from 35 s. The mouse is a hawk (`u_hawk`: its ray
  met with the plane 2.6 units before the ball's centre, facing the
  camera, so it reaches the seen side; boids within 2.2 flee; for 1.5 s
  after the mouse last moved; it needed that plane: through the centre it
  touched no boid). The return goes stripe by stripe (`u_stripe`: each
  boid's pull rises with its band of the ball, bottom first). A boid's
  speed (its share of 12 units/s, in the image's w beside the check)
  makes it whiter and brighter: the burst flashes white and cools. SOUND
  (off by default): the boing on each held landing, panned by the ball's
  x, and a whoosh (falling low-passed noise, 1.5 s) at the burst. The
  camera at 17 units, 6 high, looking at (0, 3.5, 0). 69.7-69.9 fps at
  640x480 (full screen).
- **The ripple (2026-11-02, the developer's request):** the knocked-loose
  boids dropped (the Fibonacci order put them on one line: "loses one line
  of particles"); instead each landing ripples the ball's skin, a wave
  simulation on the GPU (`wave.comp`): 64 x 32 cells over the surface
  (longitude, latitude; fixed in the world, the ball spins through it),
  (height, height a step before) in two storage buffers swapped each step,
  two steps a frame (0.9 ms). A held landing kicks the bottom three rings
  for 3 frames; the ring wave runs up and meets itself at the top. Each
  boid's place is lifted by the height there (`skin_at`, the 4 nearest
  cells mixed; 0.3 of the radius per unit). The hawk also dents the skin
  where it touches. The mouse worked in amictl's tests at 640x480 and
  1280x720 (`amictl move` sweeps: the window gets IDCMP_MOUSEMOVE, the
  boids part); the developer saw nothing with the real mouse, not yet
  explained. 63.5 fps at 640x480 (sim 7.6, wave 0.9 ms). Then tuned with
  the developer watching ("invisible", then "too fast and too high", "drop
  at random places"): the skin 128 x 64; the boids shown lifted by the
  skin in the image only (0.4 of a unit per height unit, times the pull;
  the pull alone smoothed a quick ripple away), crests a little brighter;
  one step a frame at a wave speed of 0.08 (was 0.45, two steps), damped
  0.99 a step and more within 4 rows of a pole (the rings shrink there:
  waves heaped into spikes); drops (`u_drop`: a Gaussian of strength 1)
  at random cells every 0.1-0.4 s, and one under the ball at a held
  landing. 62.3 fps at 640x480 (wave 0.8 ms). Then ("too high", "waves
  scroll as the ball goes up or down", "not like water"): the lift halved
  (0.2); the skin turns with the ball (read at the boid's unspun place, so
  a ripple stays where its drop fell, not the checks sliding under it); the
  lift along the home's normal, not the lagging position's (its lag behind
  the bouncing home slid the sampled place: the scrolling). 62.6 fps.
  Then ("less drops: one a second that travels across the ball"): a drop
  of strength 1.5 at a random place every second (then every 3 s, the
  developer's next ask), none at the landings;
  damped 0.997 a step (was 0.99), so its ring runs across the ball (at
  about 0.28 cells a step, some 4 s round to the far side).
  The waves wait for the ball: drops only once it has been whole (held,
  not returning) for 3 s, the skin's lift faded in over the next 2 s
  (`u_skin`).
- **Step 5, the look (2026-11-02):** five passes after the simulation.
  (1) The swarm's shadow: every boid a soft spot seen from above
  (`shadow.vert/frag`, wider and fainter the higher), added into a 256x256
  RGBA8 texture over the floor's 28 x 28 units; the floor darkens by
  `exp(-1.5 x sum)`, so the ball and the free swarm alike cast shadows
  (instead of the ball's analytic shadow, and of the plan's shadow sampler:
  a swarm has no surface to map). (2) The scene into two RGBA16F targets at
  once (`glDrawBuffers`): the floor and the lights, and the lights alone
  (the glow). (3) Trails at half size: the glow added to the last frame's
  trails faded by 0.8 (`trail.frag`, two targets swapped). (4) The bloom
  at quarter size: the trails blurred across and down (`blur.frag`, 9
  taps). (5) The picture (`comp.frag`): scene + trails x 0.15 + bloom x 0.3,
  tone-mapped (`1 - exp(-1.1 c)`), graded (a touch of warmth in the
  lights), vignetted. The first try (bloom 0.9, a blue lift) washed the
  ball out and turned the black navy. 36.5 fps at 640x480: the draw's CPU
  time 1.9 -> 15.6 ms (the passes' framebuffer changes: each render is
  waited for before the next reads it), to optimise later (the
  developer: no frame-rate limit for now).
- **The look's cost, and the trails only while the shape changes
  (2026-11-02, the developer's request):** `TIMING` now finishes and times
  each draw pass. At first: shadow 8.2, scene 6.2, trails and blur 1.6,
  picture 1.8 ms. The shadow from every 4th boid (`u_step`, each spot 4x
  as dark, 0.55 wide) into 128x128, every other frame: 1.2 ms. The trails
  and the bloom fade out over 2 s once the ball has formed (`u_fx` in
  `comp.frag`; "too much for the ball") and are skipped while out, the
  scene then drawn into its texture alone (`scene1_fbo`: one target, no
  glow); back from that the stale trails are cleared. The scene and glow
  in R11F_G11F_B10F (was RGBA16F): scene 6.1 -> 5.7 ms (the rest is the
  lights' overdraw). 640x480: 36.5 -> **53.1 fps**. Then the swarm's
  shadow taken out (the developer's request: no shadow on the floor):
  `shadow.vert/frag`, its texture and pass gone, the floor plain. 55.5 fps.
  The trails' fade then moved earlier ("fade faster, before the ball
  forms"): `1 - smoothstep(0.6, 0.9, pull)` (the return: its stripe
  progress), gone before the ball is whole.
  Then the lights'
  reflection in the floor (the developer's request): the instanced draw
  again with `u_mirror` (y mirrored, brightness x 0.25 x exp(-0.25 y)).
- **Step 6, the ES 2 way, the stats, capture (2026-11-02):**
  - Key E (`ES2` to start so): the same show with 256 boids (`N2`)
    simulated by the 68k (`cpu_step`: sim.comp's forces, flocking with
    every other boid, N2^2 looks), their squares built by the CPU each frame
    (`cpu_verts`, six vertices a boid) and drawn from client arrays with
    GLSL ES 1.00 shaders (`es2boid`, `es2floor`: no fwidth) straight to the
    screen: no compute, instancing, float targets or bloom.
    Later (2026-11-02) as many boids as the GPU's (N, 16384), with
    sim.comp's grid on the 68k (count, sum, scatter; 27 cells, at most 8
    looks; an EVERY-th a frame): 1280x720 full screen 18 fps, the 68k
    50 ms a frame (91%).
  - Key F (`NOFLOOR` to start so): the floor and the lights' reflection
    off and on, in both ways; without them 47 fps at 1280x720 (ES 3.1).
    The ES 2 way's reflection too (`es2boid.vert` u_mirror, a second draw).
  - The text ring (the default for the last eighth of the boids, 2048:
    a quarter was too dense): they spell OGLES3 in lights on a ring of
    radius 5.4 round the ball, on the camera's side; from the start of its
    forming it scrolls round it, 20 degrees a second, from 60 degrees right
    (the text forms on its own clock, from the ball's pull 0.1, in 1.5 s:
    `u_tpull`, `tx_pull`; sharp from about 30 right) past the front to
    45 left at 5.25 s and on the same way, the rings' way, while it becomes the
    rings (`tx_orbit`; first tries: a whole turn, slow in front and fast
    behind; a sway of 60, then 45 degrees left and right; a clock from the
    ball whole or half formed, then from 135 degrees right at 30/s: there, side on, it moved
    towards the camera, not across: each looked standing; then from 75 right
    at the gathering's start: it first showed in front; formed by the
    ball's slow pull it stood or came sharp only past the front), held
    as the ball's boids are. Their places (angle, height, depth) are made
    once by the 68k from the stats' 5x7 font (`text_init`: 0.15 a font
    pixel, each pixel an s x s grid (5x5 at 2048 boids) of places in line with its neighbours',
    the places a boid short spread evenly; first tries: 0.3 a pixel and
    places by a hash of the boid's index fell in clumps and stripes) into a
    table for the ES 2 way and an RGBA32F texture that
    sim.comp reads (`text_home`, `u_text` on unit 6). 1280x720: 35 fps.
    From 5.25 s the text turns (over 2 s) into Saturn's
    rings (`u_ring`, `tx_ring`): in the ball's tilted equator, an inner band
    3.7-4.85 and an outer 5.1-5.75 with a gap, each boid orbiting as a moon
    (the inner faster). Held 0.5 s, they are let go (over 1.5 s,
    `u_storm`, `tx_storm`) into the murmuration's flow centred on the ball
    (`flow(p, c)`), kept out of it: a storm of streams round the ball until
    the burst. After the burst and return, the text again first.
    (1280x720 then: 35 fps.)
  - The schools of fish (key T, `FISH`; 2026-11-02), a quarter, then an
    eighth of the boids as four schools round the ball with leaders the 68k
    steered (they turned back when two met): taken out again (the
    developer: "drop fish code"). Tried: a ring of fixed places (a
    lattice), free steering forces (flies), lanes behind one leader (a box),
    leaders with fish that keep their speed and turn in arcs (better, but
    not fish). Their code had cost sim.comp 2 ms a frame (registers).
  - Full screen shows the pointer (ogles3 hides it on its own screen,
    `display.c` blank_pointer; the hawk needs it): ClearPointer on the
    library's window unless in capture mode. The hawk works there as in a
    window (the screen's pointer position read each frame).
  - Key S: the stats, a 5x7 font of capitals made into a texture once
    (`make_font`, `draw_text`, `text.vert/frag`; scale 2 from 600 lines, 1 below: whole numbers, as 1.8 and 1.2 drew uneven pixels): who simulates how many
    boids, frames a second, the 68k's own work a frame (the show and the
    camera; in the ES 2 way the swarm too). ES 3.1: 16384 boids, the 68k
    0.1 ms a frame (0%); the ES 2 way: 256 boids, 5.3 ms a frame (86% at
    162 fps). The plan's "68k busy" by an idle task at priority -127
    (`idle_entry`, an idle 68k's count calibrated over 0.6 s at the start)
    reads 100% in both ways, with VSYNC too: **ogles3 waits for the GPU on
    the 68k** (the dispatches' and the swap's waits poll, they do not
    sleep), so the 68k is never idle while a frame is in flight; the
    overlay shows the own work instead, the idle measure is printed at the
    end. A library change to look at: waiting by an interrupt or a Wait()
    would free the 68k.
  - Key C (`CAPTURE`): no text, no pointer (an empty sprite), every frame
    1/60 s of the show. `VSYNC` added.
  - The mouse, at last: the pointer read from the screen each frame
    (`WScreen->MouseX/Y`) instead of IDCMP_MOUSEMOVE: the developer's
    mouse moved it without the window getting events (amictl's `move` did
    send them, so the tests passed).
  - 640x480 full screen: about 50 fps on the ball (the reflection: a
    second instanced draw), the ES 2 way 160 fps.
- **60 fps at 1280x720 full screen (2026-11-02, the developer's request:
  "the trails slowed it down").** `TIMING` now also prints each part of the
  show's frame rate and passes (`part_pass`). At the start (text, rings,
  storm, fish code in): 30 fps, the passes (TIMING, each finished) sim 10.4,
  scene 12.2, picture 4.8, trails 1.2-3.2 ms. Measured one change at a time:
  - sim.comp: the fish code out (10 -> 8.2 ms: its registers; the shader
    runs 2 threads at 66 registers, 1048 instructions, and splitting the
    ball's and the text's paths would not reach 4 threads); the murmuration
    flow's sines only where flowing, the skin read only where it shows, the
    work group's turn by a float product (`u_einv`, `u_look`) instead of
    an integer modulo (the QPU has no division); no looking round when held
    fast (pull 1: the formed ball, the text), and then no grid either
    (`u_count`: sim.comp counts no boid, scan and scatter skipped; the first
    frame looking round again uses the last grid); looking round in the 8
    cells of the boid's octant, not 27 (two chained reads a cell), at most
    6 (was 8), EVERY 4 (was 3; the steer scaled by it); the atomic count
    0.75 ms, the skin 0.3 (kept); wave.comp only once its skin can show.
  - The lights as point sprites (`gl_PointSize`, `gl_PointCoord`; a vertex a
    boid) instead of 4-vertex instanced billboards: scene 12.8 -> 8.9 ms
    (half-size lights showed some 3.5 ms in the vertices alone).
  - The floor made once into a 1024x1024 mipmapped texture by the 68k
    (`make_floor`): 8.9 -> 7.6 ms (its per-pixel grid with fwidth, 3 ms).
  - The scene straight to the screen (8-bit: the saturating adds are the
    picture's clamp; the gain and vignette in floor.frag and boid.frag),
    no float scene, no picture pass: a full-screen pass costs some 3.5 ms
    here whatever its shader (the memory). While the trails show: the
    lights drawn again, small (every 4th, 4 times as bright, `u_step`),
    into a quarter-size glow, the trails and the bloom at quarter size
    before the screen's pass, which then runs unbroken and ends with the
    bloom added (comp.frag: one read, the trails' own term dropped). The
    reflection from every 2nd boid. The tone curve and grade dropped (the
    developer: an exp and three pows a pixel).
  Then (A1200, 1280x720, full screen, without TIMING): the gathering 62,
  the Boing 76, the burst 59, the murmuration 60, the whole show 66 fps
  (was 30-35).
- **The look after (2026-11-02, the developer's requests):** the lights
  "burnt white" with the trails: dimmer while the trails show (`u_gain`
  1 - 0.45 fx), fast lights brighter by up to 1.6 (was 3) and whiter by
  half (was 0.8), the bloom 0.28 (was trails 0.15 + bloom 0.3). The bounce
  ("the boids are slow to react"): the ball glides round instead (0.55
  rad/s, on a radius swelling and shrinking 1.5-4.5, rising and sinking
  4.3 +- 1.1), the boing at each sink's low point, the burst at 35 s.
  Then ("the ES 2 way should say OGLES2"; "trails lost or very short"): a
  second table of places, OGLES2, for the 68k (`text_places`, `tx_place[1]`);
  the trails fade by 0.92 a frame (was 0.8: lost at quarter size), the
  sharp trails added back in the bloom's second blur (`u_add`, 0.6: still
  one read on the screen), the screen's weight 0.09 for the longer sum.
  The murmuration 56-58 fps (the blur's extra read).
- **In the release (2026-11-02, the developer's request):** `build_release.sh`
  ships Boing Swarm as Boing Ocean is (`SDK/examples/boingswarm-ogles3`,
  `Examples/boingswarm-ogles3` with its .txt and shaders); the 1.0-beta1
  archives rebuilt (`sdl dist`; this machine's PiStorm3D SDK:
  `PISTORM3D_SDK=/mnt/c/GitHub/pistorm3d/SDK`). `ogles3-1.0-beta1-demos.zip`
  remade by hand with it (three demos, 145 shader files; the library and the
  other two byte for byte as before). Checked with an empty `OGLES3Cache:`
  (assigned to a RAM: drawer for the run): at first the draw programs all
  compiled at start: `link()` bound `a_pos` and `a_xz` both to slot 0, and
  an aliased program's binary is named by its bindings too (FORMAT.md), so
  none of the shipped ones matched (es2floor.vert's `a_xz` now `a_pos`); the
  compute shaders had no records (`v3ds_record.py` takes `.comp`, stage 5,
  and the Makefile records every shader); one draw-time variant set the
  defaults lack (the lights, `variants/d2004d2df7213872c9dfec1f.v3dx`, made
  by the library on the A1200, shipped in `shaders/`; make it again when the
  shaders change). Then a first start compiles nothing: 13 programs from
  `PROGDIR:shaders`, nothing written to the cache, the ES 2 way too.
- **Next:** step 7, polish and release: tuning on the A1200, a video; and
  the ogles3 waits on the 68k (above).
- (Step 1's "next", done below otherwise: 16384 boids stayed the default,
  the grid made cheaper by a smaller grid instead of a wider scan.)

**Plan: Juggler RT (2026-11-03, the developer's request).** Eric Graham's
1987 Juggler ray traced live in compute shaders; the design is the
developer's `JUGGLER_RT_PLAN.md` (outside the repository), from his ray
tracer's sources (github.com/AlphaPixel/Eric-Graham-1987-Juggler-Raytracer-1.0:
`rt1.c` the tracer, `rt2.c` the exposure, `rt3.c` HAM; "anyone can do what
they want with the code, so long as I get a mention"). Done without the
A1200 (the developer's ask: as much as can be): steps 1-6 of its build
order written, checked on a PC; nothing measured on the Amiga yet.
- **The program:** `release/examples/juggler-ogles3/` (`juggler-ogles3.c`
  the Amiga side; `juggler_gl.h` the renderer and `juggler_scene.h` the
  scenes, both portable C shared with the PC check; `shaders/`, `scenes/`
  the three original `.dat` files, also built in; `Makefile`, `ReadMe.txt`).
  A frame: `animate.comp` (one group: robot.dat's 22 control points at the
  time into shared memory, the 79 spheres between them and each object's
  bounding sphere into storage buffers; the juggler only), `trace.comp`
  (rt1.c: 8 x 8 tiles, each first gathering the spheres inside its rays'
  cone into a shared list with `atomicAdd`, at most 96, more: all; shadow
  and mirror rays through the 13 objects' bounding spheres; up to 4
  reflections; `imageStore` to RGBA8 levels or RGBA16F light),
  `ham.comp` (1987: one invocation a row decodes rt3.c's HAM6 with the 16
  registers its allocation gave over the scene's first picture, read back
  once), a full-screen triangle. 1987: 320x200 4-bit levels shown 4:3; 2026:
  the window's size (`SCALE`, keys + -), and still pictures (Space, or a
  still scene) added up with Halton jitter and points on the lamp's disc:
  edges and soft shadows, 64 pictures, then shown without tracing. The ES
  2.0 way (key E): `es2trace.frag`, GLSL ES 1.00, every ray against every
  sphere from uniform arrays (320 at most) the 68k fills, the 68k doing the
  juggling (`j_juggle`, the shader's twin). Keys N (scenes), O, R, mouse
  drag (the camera round the scene's middle).
- **The juggling** (not in the original release: `movie.data` is only the
  24 rendered frames; robot.dat is one pose): a three-ball cascade, a throw
  every 0.4 s, each hand round a circle (caught outside, thrown inside),
  elbows and knees by two-bone IK towards their rest bends, the body
  bobbing at each throw. Its constants were searched for balls 0.2 clear of
  each other and 0.3 of the head at every moment (the throws from the right
  bowed towards the camera, from the left away); `pccheck` measures it.
- **Checked on a PC** (`tools/pccheck.sh`: Mesa's llvmpipe through EGL
  without a surface, the same renderer and shaders): robot.dat's 1987
  picture against the original program's own (`robot.rgb`, ssg's dump:
  its light x128 + 4) **99.71% of pixels the same level, 0.27% more than one
  level apart** (edges); that needed rt1.c's ray through the pixel's corner
  (x = i, y = the row from the top), 82.6% at the centre. `ham.comp`
  against the C HAM: identical; `animate.comp` against `j_juggle`: 1.6e-6;
  the ES 2.0 way against ES 3.1: within a level (1.9% of pixels, the
  half-float's rounding). ele.dat (120 spheres) and dragon.dat (288) as
  the originals'. The offline compiler takes all five programs (`make
  shaders`): trace.comp 1642 instructions, 2 threads, no spills; ham.comp
  4 threads; es2trace.frag 825, 2 threads.
- **The package:** `tests/a1200/juggler` (`Run-Juggler`: 1987 and 2026 at
  640x480 full screen, each way, 150 frames; ele.dat and dragon.dat in
  1987), built (`build_package.sh juggler`).
- **On the A1200 (2026-11-03, `results/ogles2-juggler-20261103-155853`):**
  it draws (the juggler in 2026, ele.dat in 1987 on the screenshots), no
  variant needed. 150 frames, ms a frame for trace / ham:
  1987 ES 3.1 25.4 fps (27.9 / 9.9), ES 2.0 16.5 fps (59.6);
  2026 640x480 ES 3.1 9.0 fps (109.1); SCALE=50 ES 3.1 29.6 fps (32.0),
  ES 2.0 13.9 fps (70.9); ele.dat 1987 26.9 fps (24.3 / 11.7), dragon.dat
  12.3 fps (68.5 / 12.1). The tiles' sphere lists halve the ES 2.0 way's
  time; the trace is ~4x the 5-8 ms budget. The throws bowed towards the
  camera do leave the frame's top (seen in 2026).
- **Optimised to 60 fps (2026-11-03, the developer's request):** 1987
  from 25.4 to **61.4 fps** (ES 3.1, 150 frames; ele.dat 73.3, dragon.dat
  60.5; 2026 SCALE=50 65.9, full 640x480 27.4). Measured with the
  environment variable `JUGGLER_DBG` (1 no shadows, 2 no reflections, 4
  no shading): the shadow rays were 16.5 of the trace's 30 ms, the
  primary rays 11.6. What each step gave:
  1. **On ogles3 a work group costs much however small:** fewer, bigger
     ones are faster. ham.comp from 16 rows a group (13 groups) to one
     group of 256: 6.4 -> 1.5 ms (with 4 a group it was 21.7); trace.comp
     tiles 8x8 -> 16x16 (1000 -> 250 groups): 30.2 -> 14.9 ms. 32x32 (each
     invocation 2x2 pixels) gave nothing more.
  2. ham.comp's nearest register looked up (`jgl_near`: 4096 colours, a
     64x64 RGBA8 texture made with the palette) instead of searched.
  3. **The shadows' grid** (`shadow.comp`, one group a frame): the lamp
     is a point, so a shadow ray seen from it is a point; 16x16 cells
     over the spheres' discs seen from the lamp, each listing up to 48
     spheres (more: -1, the objects' way). Shadows 9 -> ~2 ms, the pass
     1.2 ms (32x32 cells cost 1.6 ms and traced slower).
  4. The tile list holds the spheres themselves (one read a test).
  The PC check unchanged: 99.71% against the original, HAM identical.
  Also (the developer's report): the left knee bent backwards, its rest
  pose all but straight; the knees now bend forwards (pole -x).
- **The camera and the text (2026-11-03, the developer's request):** the
  camera swings slowly left and right in every scene (30 degrees each way,
  24 s; key O: swinging, round, still; R back and swinging); the keys'
  text as Boing Swarm's (its 5x7 font, `text.vert`/`text.frag`, each line
  with a dark shadow to read over the checks; key H): the title, the
  scene, the way and size, fps, the camera, the keys. 1987: 63.1 fps with
  the text (300 frames).
- **In the release (2026-11-03, the developer's request):** the title
  line says what it is ("JUGGLER - REALTIME RAYTRACING OF ERIC GRAHAM'S
  1987 DEMO", the font got an apostrophe). `build_release.sh` ships it as
  Boing Swarm is (`SDK/examples/juggler-ogles3` with its scenes and PC
  check, `Examples/juggler-ogles3` with its .txt and 23 shader files); the
  1.0-beta1 archives rebuilt (`sdl dist`). `ogles3-1.0-beta1-demos.zip`
  remade by hand with it (four demos, 181 files; the library and the
  others byte for byte as before). Checked from the unzipped demos with an
  empty `OGLES3Cache:` (a RAM: drawer for the run): every program from its
  `shaders/`, nothing compiled, 62.7 fps; no draw-time variant to ship.
- **Next:** the full-size 2026 picture (27 fps: the reflected rays still
  go through the objects; a grid for them, or fewer bounces); lower the
  front throws; a video.
- **Docs (2026-11-03):** README.md gained "The demos" (the four ES 3 demos, compute shaders)
  and says eight examples; release/ReadMe lists Boing Swarm and Juggler RT; the
  archives rebuilt (`sdl dist`, the demos zip kept).

**Plan: Boing Ocean for ogles3 (2026-10-30, the developer's request).** A
copy, `release/examples/boingocean-ogles3.c` (with
`boingocean-ogles3_shaders.h`), becomes the OpenGL ES 3 version of example 3:
faster and better looking than `boingocean.c` can be on ogles2, which stays
the GLES2 example. Nothing of it is written yet; the A1200 was off when this
was planned, so the figures are the example's own.
- **What Boing Ocean is now** (`boingocean.c`, `boingocean_shaders.h`): one
  full-screen triangle whose fragment shader (about 1,300 instructions) does
  everything: the view ray from the vertex shader, a slope-bounded march
  over the water (at most 8 reads of a height texture), the water's normal
  (the texture's slope plus three sine ripples), Fresnel, the sky (a table
  texture), the sun, the ball (analytic sphere: a checkerboard from
  `atan`/`asin` of its normal, Blinn highlight, reflection of the sky), the
  ball reflected in and seen through the water near it, its waterline,
  haze, ACES. Before it each frame: the coarse water (8 wave octaves with
  their drag and slope by the chain rule) into a 160x160 RGBA8 texture,
  height in red and the slope packed into green and blue (/4 + 0.5: 8 bits);
  every 16th frame the sky into a 64x64 RGBA8 table stored as RGBM. The CPU
  works out what is the same for every pixel (camera, sun, the ball's float
  from 5 wave samples, its checker axes, the sky light) as 12 uniforms. Keys
  1-4 draw it at 1/1..1/4 of the window into a texture brought up by a
  second shader. 60 fps at 640x480 at 1/1 (`boing2026/ReadMe.txt`).
- **What it shows of ogles3 against ogles2:** the same rules as Boing 2026's
  plan (below): on the GPU half-float targets, several render targets,
  `textureLod`, cube maps (seamless, mipmapped by the TFU from RGBA8), 3D
  and array textures, instancing with `gl_InstanceID`/`gl_VertexID`, uniform
  blocks written once a frame, vertex array objects, `glInvalidateFramebuffer`,
  GLSL ES 3.00; never per frame `glBlitFramebuffer`, `glDispatchCompute`,
  transform feedback or compute results as vertices, multisampled
  framebuffer objects (their resolve is a blit), `glGenerateMipmap` of 3D or
  float textures (the CPU makes those levels: draw them instead).
- **Step 0, the baseline:** on the A1200 at 640x480 and 1280x720, scale 1/1
  and 1/2, on ogles2 1.3.2 and on ogles3: the frame rate and, from probe P
  and a `TIMING`-like split (`glFinish` between the passes), the height,
  sky and scene passes; the shader's instruction count (`v3dglslc3`). Each
  step below is measured against it.
- **Faster:**
  1. **The water as half floats:** the coarse water into RGBA16F: height and
     slope as they are (no packing, no 8-bit steps in the slope, the
     normal's banding gone), and in alpha the waves' folding (the
     determinant of the drag's Jacobian `J`, which the shader already
     carries) for foam (step 7). Read with `textureLod(..., 0.0)` in the
     march: no implicit level of detail inside a loop whose rays diverge.
  2. **The ripples from a texture:** the three sine ripples (three `cos` and
     their sums per water pixel) replaced by two reads of a small tiling
     RG16F ripple-slope texture drawn once a frame (more, finer ripples for
     less), faded out with distance as now.
  3. **The sky as a cube map:** the sky and the sun drawn into a small
     RGBA16F cube map (6 faces of 64x64) when the sun has moved (every 16th
     frame, as now), with its blurred levels drawn by a pass each (the
     water's and the ball's rough reflections take a level by roughness
     with `textureLod`): one read instead of the table's RGBM decode, the
     `pow(d, 720)` sun and its tests in every reflection.
  4. **The checkerboard from a cube map:** the ball's checker in a small
     RGBA8 cube map (mipmapped by the TFU), read with the ball-space normal:
     no `atan`/`asin` per ball pixel, and its edges filtered by the mips
     (they alias now, and crawl as it turns).
  5. **The CPU's share:** the frame's data in one uniform block (written once
     a frame; the 12 `glUniform3f` calls gone), a vertex array object for
     the triangle, `glInvalidateFramebuffer` on the scaled target after it
     is brought up; the ball's 5 wave samples on the CPU stay (the float
     must match the GPU's surface).
- **Fantastic (new; each something a GLES2 program could not afford):**
  6. **HDR and bloom:** the scene into an RGBA16F target (at the render
     scale), then one pass to the window: ACES, the bloom of what is
     brighter than white (the sun's glitter on the waves, the ball's
     highlight, the sun) blurred at a quarter size, a soft vignette. The
     sun's path on the water becomes a sparkling road (a high-exponent
     glint per ripple, kept by the half floats instead of clipped).
  7. **Foam on the crests:** where the waves fold (step 1's alpha) and
     around the ball's waterline, white foam with its own ripple texture,
     fading as the crest falls.
  8. **Spray from the ball:** as it bobs and the crests hit it, droplets
     thrown up and falling back: instanced quads whose path is worked out
     in the vertex shader from `gl_InstanceID` and the hit's time and place
     (a uniform block of the last few hits, found on the CPU from the
     ball's float): no vertex data and no CPU work per droplet; lit by the
     sun and the sky, refracting nothing, blooming where the sun catches
     them. Drawn after the scene, hidden behind the ball by a test against
     the sphere in the vertex shader (there is no depth buffer).
  9. **Clouds:** a 3D noise texture (`sampler3D`, 32x32x32 RGBA8, made once
     at start, its levels by drawing) drifting through the sky cube map's
     faces as it is redrawn: clouds lit by the sun, reflected in the water
     and the ball, at no cost per pixel of the scene.
  10. **Caustics** on the ball under the water: a moving light pattern read
      from the ripple texture where the refracted ray meets the ball.
  11. **Comparing:** `E` switches the whole frame to the GLES2 way
      (`boingocean.c`'s shaders and passes) with the frame rate in the
      title, so the example shows the difference itself; keys for each new
      effect, as Boing 2026's.
- **Order:** step 0; 1-5 (speed, measured each); then 6 and 7 (the look),
  8, 9, 10 within the frame time 1-5 freed; then 11. Each step's cost and
  what it shows go into the example's header comment (as `boingocean.c`'s)
  and the release ships its compiled shaders (`.v3dp`, `.v3ds`) as the
  other examples'.
- **Done when:** at 640x480, scale 1/1, it holds 60 fps with 6-10 on; at
  1280x720 it runs faster than `boingocean.c` on ogles2 at the same scale,
  on the A1200, measured against step 0.

- **Made ready for the release (2026-11-01):** `release/examples/boingocean-ogles3/` with its ReadMe, in `build_release.sh` (`Examples/boingocean-ogles3`), the ES 3 way with every effect on at start, `FULLSCREEN` 1280x720 by default. `ogles2-b26-20261101-161226` (`Run-B26 ONLY=oc`, full screen, scale 1/1): Boing Ocean on ogles2 1.3.2 59.5 / 20.9 fps at 640x480 / 1280x720, on ogles3 59.1 / 20.9; the copy's ES 2.0 way 61.6 / 21.3, its ES 3 way 49.5 / 19.7. **Not met:** the plan's "60 fps at 640x480 with 6-10 on" (the ES 3 way's effects cost about 4 ms).

**Plan: Boing 2026 for ogles3 (2026-10-30, the developer's request).** A
copy, `release/examples/boing2026-ogles3/`, becomes the example of what
ogles3 does that ogles2 cannot: faster, and with effects an ES 2.0 program
could not afford. `boing2026/` stays the GLES2 example (both run on ogles3;
the copy needs it).
- **What Boing 2026 is now** (`boing2026/ReadMe.txt`, `boing2026.c`): five
  passes a frame: two 512x512 depth-texture shadow maps (the ball from each
  light); the mirrored ball into a half-size texture (the floor's
  reflection); the bloom: **the whole room and the ball drawn again at a
  quarter size** with the room's shader (about 1,050 instructions) for its
  bright parts, then two blurs each way; the room at the render scale into a
  texture (most of the frame: 8.2 ms of it at 640x480); the window: the room
  brought up to it with the bloom and the vignette, the ball over it with 4x
  MSAA, a lens flare of 8 quads (8 draws). Shadows: 12 and 8 rotated taps
  of nearest depth (GLES2 has no hardware comparison), only inside the
  ball's footprint. The bright pass stores a quarter of the value (8-bit
  targets clip at 1.0). About 40 uniform calls a frame. 60 fps at 640x480
  and at 1280x720 with the room at 50%; 28 fps at 1280x720 with the room at
  100%.
- **What ogles3 gives, and what to keep away from** (this plan's §§, the
  measurements above):
  - On the GPU, at its speed: several render targets (`glDrawBuffers`, up to
    4), half-float targets (RGBA16F, blended in the tile buffer), shadow
    samplers (`sampler2DShadow`/`sampler2DArrayShadow`: the TMU compares
    and, with `GL_LINEAR`, filters 2x2 taps in one read), texture arrays and
    3D textures, instancing with `gl_InstanceID` and `gl_VertexID`, uniform
    blocks, vertex array objects, `texelFetch`/`textureLod`/`textureSize`,
    `glInvalidateFramebuffer`, GLSL ES 3.00 (integers, `flat`, loops with
    bounds from uniforms).
  - On the CPU or with a wait, so never per frame: `glBlitFramebuffer` (the
    CPU reads and writes every pixel, a multisampled resolve too: so no
    multisampled framebuffer objects in the frame), `glDispatchCompute` (it
    waits for its job), transform feedback's and compute's results read as
    vertices (a CPU wait and a byte swap). A uniform buffer rewritten after a
    draw of the same frame read it is copied whole again: each frame's
    blocks are written once, before the first draw, into ranges bound with
    `glBindBufferRange`.
- **Step 0, the baseline** (on the A1200, `TIMING`, 640x480 and 1280x720
  with the room at 50% and 100%): the GLES2 program on ogles2 1.3.2 and on
  ogles3, pass by pass; probe P for the CPU's share. Every step below is
  measured against it and keeps the GLES2 path behind a key (`E`: the ES 2.0
  way, for comparing in one run) where that is cheap.
- **Faster:**
  1. **The bloom's bright parts from the room's own pass (MRT):** the room
     shader writes its colour and its bright part (HDR, RGBA16F) into two
     targets at once; the bloom pass no longer draws the room again (the
     quarter-size room was most of its 2.3 ms). The first blur reads the
     bright target with a downsampling kernel into the quarter-size chain;
     the ball keeps a small bright pass of its own (it covers little of the
     screen) or writes its bright part into the same chain as it is drawn.
  2. **HDR bloom:** RGBA16F bloom targets, no "store a quarter, multiply
     back": brighter, cleaner glow, the neon and the highlights blooming by
     their real values.
  3. **Hardware shadow filtering:** both shadow maps in one
     `GL_DEPTH_COMPONENT16` 2D array texture with `GL_TEXTURE_COMPARE_MODE`
     and `GL_LINEAR`, read through one `sampler2DArrayShadow`: each tap a
     2x2 comparison filtered by the TMU, so 4-6 taps give the softness of
     12 nearest ones (fewer instructions where the shadow is, a smoother
     penumbra); one shadow pass for both lights (layers of one framebuffer
     each, the same program).
  4. **Fewer calls on the 68k:** a uniform block of the frame's data (the
     lights, their colours and matrices, the eye, the ball, the modes)
     written once a frame and shared by the ball, the room and the flare;
     vertex array objects for the sphere, the room, the screen triangle and
     the quad; the flare as one instanced draw (`gl_InstanceID` picks the
     piece from a constant array); `glInvalidateFramebuffer` where the
     discard is now.
  5. **Shaders in GLSL ES 3.00:** the shadow loop with a bound from a
     uniform (no break on a float compare), `flat` where a value is constant
     per triangle (the room's normal and albedo per wall), `textureLod` for
     the reflection read; measured shader by shader with the compiler's
     instruction counts (`v3dglslc3`).
- **Fantastic (new, each one something GLES2 could only do on the CPU):**
  6. **Sparks at every impact:** thousands of tiny additive HDR sparks
     burst where the ball hits the floor or a wall, bounce once on the floor
     and fade, lit by the two lights' colours: one instanced draw, the
     positions computed in the vertex shader from `gl_InstanceID`, the
     impact's time and place (a uniform block of the last impacts): no
     vertex data and no CPU work per spark. Drawn into the reflection too,
     and into the bloom's bright target (they glow).
  7. **Dust in the light:** motes floating in the ceiling light's cone,
     instanced point-like quads moved by a small 3D noise texture
     (`sampler3D`, made once at start), lit only inside the cone and shadowed
     by the ball (a shadow-sampler read each): the light's beam becomes
     visible.
  8. **Shadow-map quality:** with filtering in hardware, the maps' penumbra
     can follow the distance from the ball (contact-hardening: sharp where
     the ball touches the floor, soft as it rises) for the cost the 12 taps
     had.
  9. **TOUR stops for each of these**, saying what ES 3 feature it shows,
     and `E` to switch the whole frame to the ES 2.0 way (the original
     passes and shaders) with the frame rate in the title: the example
     compares the two itself.
- **Order:** step 0; then 1-4 (the speed, measured each); then 6, 7, 8 (the
  new effects, each within the frame rate step 1-4 freed); then 5 and 9.
  Each step: the copy's ReadMe says what it proves and costs, as the
  GLES2 one does; the release ships the copy's compiled shaders (`make
  shaders` with `v3dglslc3`) and their `.v3ds` records.
- **Done when:** at 640x480 the copy runs at the display's 60 fps with all
  of 6-8 on and the frame time to spare shown by `TIMING`; at 1280x720 with
  the room at 100% clearly above the GLES2 program's 28 fps; on the A1200,
  measured against step 0 with both libraries.
- **Written 2026-10-31: steps 0-9 in `release/examples/boing2026-ogles3/`**
  (its `ReadMe.txt` says what each proves and costs), measured by package
  `b26` (`tests/a1200/b26`: `Run-B26 ONLY=2|3|3n|3e`, `ONLY=3t` the timed
  tour); shipped by `build_release.sh` (`Examples/boing2026-ogles3`, its
  shaders in `Examples/shaders/`, the sources in the SDK). Not yet done:
  the targets above (below).
  - **Step 0** (`ogles2-b26-20261031-205647`, full screen, 4x MSAA,
    `TIMING`): ogles2 1.3.2 / ogles3, the GLES2 program: 640x480 61.1 /
    60.2 fps, 1280x720 at 50% 60.4 / 59.6, at 100% 24.7 / 24.8 (not the
    ReadMe's 28). The room pass is the frame: 10.3 ms at 640x480, 31 ms at
    720p 100%; bloom 2.4, window 2.9, shadows 1.0-1.7, reflection 0.6.
  - **Now** (`-212525`, `-212741`, ogles3; the copy's ES 2.0 way in the
    same runs 59.5 / 58.4 / 24.5): the ES 3 way, sparks, dust and
    contact-hardening on, 61.4-63.4 fps at 640x480, 56.5-59.9 at 720p 50%,
    25.1-26.3 at 720p 100% (runs differ by about 3%). Passes at 640x480:
    shadows 0.9 ms (1.0), reflection 0.9 (0.6: the sparks), room 9.7
    (10.4), bloom 2.2 (2.5), window 3.4 (2.8: sparks, dust).
  - **What the steps gave, measured:** MRT with the bright part in RGBA16F
    first made the room pass *slower* (11.5 against 10.3 ms) and the bloom
    no faster; R11F_G11F_B10F for the bright part and the bloom chain
    (half the store) brought the bloom to 2.1. Step 5's "loop bound from a
    uniform" is a pessimisation on V3D: the loop stays a loop (5 loops, 118
    nops, each shadow read waited for); a constant count is unrolled: 0.7
    ms off the room. What made the ES 3 way faster than the GLES2 one is
    not in the plan's list: the floor a program of its own (`floor3.frag`,
    constant normal; the walls' `room3.frag` 1,167 instructions against
    the one room shader's 1,451): room 10.7 to 9.7 ms. The sparks cost
    about 0.5 ms a draw until only the live impacts' instances are drawn
    (the CPU puts those first in the block): about 0.2. Dust: 512 motes in
    a column that follows the light (each stays put in the room), 0.2 ms.
    `glInvalidateFramebuffer` on the window measured the same as
    `glClear`: the copy clears it.
  - **Changed from the plan:** both shadow maps in the halves of one
    1024x512 depth texture (one pass, one `sampler2DShadow`), not a depth
    array: **the library attaches no layer of a depth array texture**
    (`glFramebufferTextureLayer` to `GL_DEPTH_ATTACHMENT`: the framebuffer
    is `INCOMPLETE_ATTACHMENT`, as `ogles2_texture_depth` in `texture.c`
    takes 2D textures only). A conformance gap to look at with dEQP-GLES3's
    `fbo` groups. The reflection and the bright parts are held at 4 and 6
    above white: unclipped, the clear-coat's peaks bloomed into blots.
  - **Later the same evening (the developer):** the dust removed (it did
    not look good); sparks 640 an impact, thinner (1.5 pixels) and shorter,
    the reflection and the bloom drawing each impact's first 128 (instance
    i: impact i % live, spark i / live). `-213828`: 60.7 fps at 640x480,
    55.6 at 720p 50%, 25.0 at 720p 100%; window pass 3.7 ms.
  - **Water on the floor (key 9, the developer's request):** ripples
    simulated on the GPU in two 128x128 RGBA16F textures swapped each frame
    (`water3.frag`, the ball pushing where it squashes), the floor's normal,
    refracted grid and reflections from their slope; floor hits throw drops
    (`spark3.vert`, the impact's w). `-214742`, water on: 55.7 fps at
    640x480, 52.5 at 720p 50%, 23.5 at 720p 100% (room +1 ms, the step and
    the drops +0.4 ms). Its cost with the water off not measured yet (the
    floor's normal is no longer a constant to the compiler).
    Then deeper (refraction 0.8 units), caustics on the bottom (the slope's
    divergence where the lamp's refracted ray met the surface, 2x2-averaged
    reads) and bounced onto the walls (the water point mirroring the lamp),
    the finest ripple smoothed in the step, livelier (push 6, damping
    0.996): `-215546` 52.2 fps at 640x480, 49.9 at 720p 50%, 21.3 at 100%.
  - **The water grown into a pool (2026-10-31/11-01, the developer's
    requests):** a bowl (none at the walls, `[` `]` its depth in the middle),
    the ceiling lamp off with it; the ball dives in (no squash; seen
    through the water below the surface), its motion pushing the waves;
    traced caustics on the bottom (`caust3.vert`: a 96x96 surface mesh from
    `gl_VertexID`, refracted rays, area by `dFdx`/`dFdy`, added into an
    RGBA16F texture) and traced reflected light on the walls and ceiling
    (`refl3.vert`: a 64x64 mesh, each vertex working out its whole triangle
    so misses and stretched ones are dropped before any pixel; `+` `-` the
    waves' tilt it sees, default 0.02); the coloured light follows the
    mouse (back to its flight 5 s after); camera swing 3x faster; sound off
    by default (`SOUND`). **Found:** a program drawing into one of two
    attached targets needs another fragment variant, which the shipped
    binaries lack: the on-Amiga compiler ran 15 s mid-frame (the copy keeps
    both draw buffers); triangles rejected only per pixel cost 25-60 ms.
    About 35 fps at 640x480 with the water on (its passes about 9 ms).
  - **Made the release default (2026-11-01):** the pool is the scene it
    opens on (`DRY` for the dry floor, key 9 either way), full screen at
    1280x720 by default (a window 640x480), the grid's glow blue round
    magenta lines, the ball's reflection on the water clearer.
    `ogles2-b26` (full screen): the pool 35.1 fps at 640x480, 35.2 at 720p
    50%, 17.6 at 720p 100%; the dry floor 59.3 / 56.2 / 24.6 (the ES 2.0
    way 60.1 / 59.1 / 24.7). The dry floor had been 54.3 / 52.5 / 22.6:
    its room shaders carried the water's code behind a uniform (floor 1,617
    instructions, room pass 11.9 ms); now the floor's and the walls'
    shaders are compiled twice, the pool's with `POOL` defined (`pool3.frag`,
    `poolroom3.frag`, made by the Makefile), key 9 picking the programs:
    room pass 10.4 ms dry (9.7 before the pool; the rest is the grid's blue
    glow).
  - **Next, for the targets:** the room shader is still 9.7 ms of a
    16 ms frame at 640x480 (2 threads, 50-62 registers): fewer registers
    (4 threads) or the shadow taps only where the penumbra is (the 6
    taps run wherever the ball's footprint is, 2.2 ms with both lights);
    the window pass (3.4 ms, 6.5 at 720p) has the composite's full-size
    read and the ball with MSAA as before. A run with `VSYNC` for the
    display's 60 at 640x480 and the frame time to spare.

**Performance, the evening of 2026-10-29 (after the hand-off below; the
user's goal: ogles3 30% faster than ogles2 1.3, ogles3 first).**
- **Second round** (`ogles2-drawbench-20261029-195814`, ogles3 / ogles2):
  glVertexAttribPointer 0.78, glUseProgram 0.69, glBindBuffer 0.67,
  glBindTexture 0.69, glEnable 0.59, glUniform4f 0.85, matrix 0.87,
  glBufferSubData 0.58, glBufferData 0.65; the same draw 0.56, after a
  state change 0.58-0.63, depth clear 0.96, new matrix and pointers
  0.80-0.91, client arrays 0.95-0.99, Quake III's mix 0.96-1.04 (that test
  moves about 4% between a whole run and a run of it alone). Quake III
  126.1 fps against 126.4 (`-q3o3-20261029-200315`; screenshot 0.07% of
  the pixels apart); `m8-5`, `m7-6`, `m5-1` all passed (`-195923` on).
  - The dispatch wrapper (`gen/gen_ogles2.py`) returns at once for an
    invalid context when the entry is void (each one's own test returned
    and nothing else; the ones with a value keep jumping in, two return
    -1); the hot void entries' fast paths then test nothing
    (`ogles2_entry_valid`): glUseProgram 234 to 152 ns, glBindBuffer 290
    to 220.
  - `scan_u16` eight indices a pass in two independent minimum/maximum
    pairs (client indices: 1.98 us a draw before).
  - Disabled attributes' current values reuse their block in the control
    list, and an array's static-buffer copy lookup is kept for the job
    (`bc_*`): no change measured in Quake III (probe P now counts the
    draws' attributes by source: 1.37 current values, 1.42 stream copies,
    1.32 static copies a draw there).
  - Folding draw_elements' argument checks and `ogles2_fb_update`'s
    compares into one branch each made Quake III's mix 5% slower, not
    faster (reverted): in a large function fewer branches can still cost.
  - The default framebuffer's colour discarded with no job open
    (`glDiscardFramebufferEXT(GL_COLOR_EXT)`, `glInvalidateFramebuffer`,
    a program's frame start) is not loaded by its next job
    (`ctx->default_discarded`, `job_noload`); programs that never discard
    keep the colour as ogles2 does. Probe C logs every 256th job's clear,
    colour load and early-Z state. Doom 3 gains nothing from it (it clears
    the colour every frame, `r_clear 2`); at 1920x1080 its frame waits
    7.8 ms for the GPU, whose time is the scene's shading (trilinear or
    not, the same 19.0 fps): ogles3 cannot shorten it from the CPU's side.
  - Doom 3 (github.com/ladislawv/doom3-amiga, its `OGLES=3` build;
    `timeDemo demo1`, 1920x1080, low settings, 12 lights, Paula, 20 Hz):
    ogles3 17.6 fps against ogles2 1.3.2's 17.6 (`bench-20261029-213644`,
    `-214036` there; 1.0-beta1 16.3). Its PLAN.md has the details.
  - Quake III spends about 2.2 ms of its 7.9 ms frame in draws and most
    of the rest in the game (the PC sampler: 5% of the ready samples in the
    library): the library alone cannot make it 30% faster; its own calls
    are where ogles3 leads.
- **Where it stood after the first round** (`ogles2-drawbench-20261029-191826`, ns a call or
  draw, ogles2 / ogles3): the same draw 10,815 / **6,393** (0.59); after a
  blend, blend function, depth function, program or texture change
  0.62-0.70; a draw and a depth clear 0.93; new matrix and pointers 0.92;
  client arrays 1.03; Quake III's frame by its counts 1.03. Calls:
  glVertexAttribPointer 0.90, glEnable 0.52, glBindBuffer 0.86,
  glBindTexture 0.76, glUseProgram 1.07, glUniform4f 0.92, matrix 0.97,
  glBufferSubData **0.56**, glBufferData 0.68. Quake III (`q3cmp.sh run 3`,
  `ogles2-q3o2/-q3o3-20261029-191956` on): ogles2 126.2 fps, ogles3
  **125.2** (was 117; its screenshot differs from ogles2's by 0.18% of the
  pixels). `m8-5` 58 and 204, `m7-6` all, `m5-1` all 257
  (`-20261029-191930`, `-191940`, `-191947`).
- **`v3dcore/hw/v3d_hw.h` left `#pragma pack(push,1)` open** (1.x too):
  every struct defined after an `#include` of it was packed (draw.c's,
  buffer.c's, texture.c's...; `V3DTexture` a byte shorter in texture.c than
  in v3d_texture.c), and a 32-bit member at an odd offset is read a byte
  at a time. Popped at the file's end; nothing else changed layout
  (sizes compared packed and natural for every header struct).
- **Emu68 runs `muls.l`/`mulu.l #imm,Dn` then `lsr.l Dx,Dn` wrongly**: the
  shift by a register count sees the product's upper half ((1 x
  0x9E3779B1) >> 28 gave 0xFFFFFFF9; an immediate count, `swap` and each
  instruction alone were right). The first multi-slot caches hashed so:
  slots out of the tables, memory overwritten, the A1200 down twice.
  `tools/check_mulshift.py` now runs with the float check (`fpcheck.ok`):
  0 such pairs in the library. Hashes fold by shifts instead.
- **Emu68 pays per branch:** the PC sampler's samples fall evenly on a
  small function's basic blocks, so a call's cost is its branch count more
  than its work. glVertexAttribPointer's checks as one value without
  branches (a type-size table, comparisons ORed) took it from 301 to 164
  ns. The same applies to glUseProgram (still 1.07) and the draw path.
- **Changes:** `-O3 -fomit-frame-pointer` (2-40% on drawbench, the library
  about 50% larger; `-fomit-frame-pointer` alone took 2-15%); the index
  range, index copy and stream vertex copy caches of 16, 16 and 32 slots
  (`draw.c`: a mesh drawn several times a frame from other offsets of the
  same buffers: draw_matrix_pointers 1.11 to 0.92); the uniform streams'
  state values made once per state change (`state_fx`: their float work
  was 96% of `write_uniforms`); glEnable/glDisable by one table lookup;
  `patch_copies` skipped for a buffer never copied (glBufferSubData 0.88 to
  0.56); glVertexAttribPointer and glUseProgram fast paths;
  `ogles2_fb_update` skips the default framebuffer's unchanged fields;
  transform feedback asked about only once begun (`ctx->xfb_begun`); probe
  P counts index scans and state packet updates.
- **Measuring:** the PC sampler's function totals mislead around exec
  calls (samples after Supervisor()'s return, 0xF80CC0) and `drawbench.sh
  lines` maps lines wrongly at -O3 (its listing is compiled at -O2):
  trust probe P's stages and `hotpc.py`'s offsets. A test package that
  measures memory (m5-1's `destroy returns the memory`) can fail once right
  after another package's run.
- **Next:** Quake III's draw is the whole gap now (`q3cmp.sh probe`: vertex
  data 11.7 against 9.8 us a draw, binning +0.7, textures +0.4): the
  stream path's per-array copies, `emit_state_all` (3.7 KB, 2.9 us when the
  state changed), the index scan of new indices; then fewer branches in
  the draw path and glUseProgram.

**Hand-off of 2026-10-29 (read this first; it continues on another machine
and with another developer).** The work since 1.0-beta1 is making ogles3
faster than ogles2 1.3 (the user's goal; §1's "The draw's CPU cost against
1.3.1" below has every step and figure).
- **Where it stands:** `tests/perf/drawbench` (one 30 s run compares the
  libraries call by call): ogles3 is faster than ogles2 for draws whose
  data repeats (the same draw 7.1 against 11.0 us; after a blend, depth,
  program or texture change 23-32% faster) and slower for draws whose data
  is new each time (new matrix and pointers 18.3 against 16.4 us; Quake
  III's frame by its counts 29.0 against 24.4 us a draw). Quake III: 117
  fps against 125.5 (1.0-beta1: 105). Calls: glVertexAttribPointer 243
  against 184 ns, glBufferSubData 1,365 against 1,181, glBufferData 1,599
  against 1,364, glEnable 307 against 250, glUseProgram 290 against 224.
- **Next, in order:** (1) the draw on new data (Quake III's): the miss
  path's per-attribute cost (`copy_array` with its caches' bookkeeping), the
  index scan (an attempt at one pass, scan and copy fused with the arrays'
  addresses moved back as for gl_VertexID, measured mixed: client arrays
  and Quake's mix 1-3% faster, the same draw and new pointers 3-6% slower,
  not kept; worth a second look with longer runs); (2) the buffer updates
  and glBufferData (`buffer.c`: `patch_copies`, `drop_copies`); (3) the
  small calls (VAP's ES 3.1 binding state, set_cap, glUseProgram); (4)
  Quake III's remaining 0.5 ms a frame by its glue profile (`q3cmp.sh
  glue`). Then the GLES3 plan's own queue (stage D, the release).
- **Tools (all in the repository now, in WSL):** `tools/perf/drawbench.sh
  run|probe TEST|profile TEST|lines DIR FUNC` (drawbench: the table,
  probe P's stages, the PC sampler's functions in us a call, a function's
  samples by source line); `tools/perf/q3cmp.sh build|run|glue|probe|pc|shot`
  (Quake III on both libraries: build both games and packages first, then
  a pair of runs is 90 s; a package's first run compiles its shaders);
  `tools/perf/listing.sh FILE.c` (a source file's compile as a listing).
  `tools/perf/common.sh` says what they need: this copy's `local.env`, the
  Doom 3 port's checkout for its PC sampler (`DOOM3_REPO`), and
  `LIBS_INSTALL=1` before one copies the build over `LIBS:ogles3.library`.
  The Python helpers (hunksyms, libsyms, libprof, hotpc, hotline,
  cmpprof, dbcmp, tgacmp) say what they do at their tops. Not tried on
  the A1200 in this form (it was offline when they were written): first
  run them once and fix what a path or name gets wrong.
- **Quake III for these comparisons:** github.com/ladislawv/ioq3-amiga-ogles3 (a fork of github.com/RTyp3r/ioq3-amiga-ogles3, made 2026-11-01)
  (ioq3-amiga with `build_ioq3_ogles3_wsl.sh`, commit 5e6a9ea; clone it to
  `C:\GitHub\ioq3-amiga` or set `IOQ3_SRC`). Benchmarks run at most 10 s or
  400 frames a test (the user's rule).
- **The A1200 as left (2026-10-29):** `LIBS:ogles3.library` a development
  build (0475f84's, from before the reverted index experiment: put this
  copy's build there again before measuring), 1.0-beta1's kept as
  `LIBS:ogles3.library.beta1`; `LIBS:v3dglslc3` is 1.0-beta1's archive's,
  built from a Mesa tree without patches 0016-0018 (below): replace it with
  `~/ogles3-build/v3dglslc/v3dglslc.stripped` after a correct build, and
  rebuild the 1.0-beta1 archive before publishing it; `Install-ogles3 ALL`
  added the `OGLES3Cache:` assign to `S:User-Startup`.
- **A new machine's Mesa tree:** after `apply_mesa_patches.sh` check that
  every patch reports "present" or "applied" (this machine's tree had
  0015 changed and 0016-0018 missing, and the script stopped at 0015
  without anyone noticing); then `ninja install`, `build_host.sh`,
  `replay.py`, `build_m68k.sh` and `tools/v3dglslc/test/compare_v3dp.sh`
  (34 of 34 identical).
- **Test packages that ask for no version run in ES 3.1 contexts:** GLES2
  checks need `OGLES3_CCT_PISTORM_ES_VERSION, 20` (done for `m5_fbo`,
  `m2_buffers`, `m2_link`); after a draw-path change run `m5-1`, `m7-6`,
  `m8-5` and `q3cmp.sh shot` (0.15% of pixels differ between any two
  runs).

**Release 1.0-beta1 of ogles3.library (2026-10-28, the developer's
decisions):** the work ships as a library of its own, `ogles3.library`
1.0, beside `ogles2.library` 1.x, in one release (no 2.0/2.1/2.2 split,
§1 below is history). Its names: the compiler `LIBS:v3dglslc3`, the cache
`OGLES3Cache:`, the settings `ENV:OGLES3/`, the logs `T:ogles3.log` and
`T:ogles3_missing_shaders.txt`; the SDK `<proto/ogles3.h>`,
`<libraries/ogles3.h>` (with the `OGLES2_` names as aliases, unless
`OGLES3_NO_OGLES2_NAMES`), `<clib/ogles3_protos.h>`, `libogles3.a`,
`ogles3.lib`, `OGLES3Open`, `OGLES3_` tags, `OGLES3Log`, `Install-ogles3`,
`ogles3.doc` (the source directory and the internal `ogles2_` names stay).
A context asked for no version is OpenGL ES 3.1; the default build has ES
3.0 and 3.1 contexts (`ES3=1` caps a test build at 3.0). GLES2 contexts
offer ES 3.0's features as GLES2 extensions (`ogles3/gles2_ext.c`:
`OES_texture_3D`, `EXT_texture_storage`, `EXT_texture_rg`, `OES_depth24`,
`EXT_map_buffer_range`, `EXT_occlusion_query_boolean`,
`EXT_shadow_samplers`, `EXT_unpack_subimage`, `OES_vertex_half_float`,
`EXT_texture_type_2_10_10_10_REV`, `EXT_multi_draw_arrays`;
`EXT_shader_texture_lod` not: Mesa's V3D lacks it), and every context
`KHR_debug`. Geometry shaders and the rest of OpenGL ES 3.2 are for later
releases. Skipped for the beta (the developer's call): the whole
dEQP-GLES2, -GLES3 and -GLES31 runs, the GLES2 regression set and the
speed against 1.x. `release/build_release.sh` builds
`ogles3-1.0-beta1.lha`, `-sdk.lha` and `-sdk.zip` (into
`~/ogles3-build/release`) and, with `sdl`, `ogles3-1.0-beta1-sdl.lha` and
`.zip`: SDL2 and SDL3 moved to the ogles3 names (ports/sdl2, ports/sdl3:
their files and patches; `gles3test ES31`: ES 3.0 asked of the release
gives 3.1). `m8-4` on the A1200: both SDLs' ES 3.0 contexts (the ES3=1
build) and the release's ES 3.1 draw their GLSL ES 3.00 programs, ES 3.2
refused, ES 2.0 as before, `testgles2` 500 fps; the SDL archive's
`sdl2_sprites` (47.9 fps) and `sdl3_gles2` run and quit by their close
gadgets. gl4es, Quake III and glmark2 still use the ogles2 names. On the A1200 from the release tree (the
library in `Examples/libs/`, no compiler): the four examples run in ES 3.1
contexts from their shipped binaries; `boingocean` 54.8 fps in its
window, `boing2026` 49.7 fps at 640x480 (1.3.2's ReadMe: about 53; the Pi
then ran at 2.2 GHz, now at its default clock, so not comparable). The
source is to be published as github.com/ladislawv/ogles3 (the ReadMe's
link; the private repository ogles3.1 renamed to it on 2026-10-28, done). Found on the way: the m68k compiler lacked Mesa patch
0018 (only the host one had been rebuilt; `es31aoa` in `compare_v3dp.sh`
caught it).

**The draw's CPU cost against 1.3.1 (2026-10-28/29, open).** A GLES2 draw
cost 44% more CPU than in 1.3.1: the Doom 3 port's timedemo (its
PLAN.md, "Next" 3 and §14; `bench-20261028-223954`) 34.6 against 24.1 µs
a draw, 16.3 fps against 17.6. **Quake III** (renderergl2 from
`C:\GitHub\ioq3-amiga`, a clone of ioq3-amiga's head `d58221c`, where
Quake benchmarks now build from with `IOQ3_SRC`; its own
`build_ioq3_ogles2_wsl.sh` built twice in `~/q3cmp`, with ogles2's SDK
and with ogles3's under ogles2's names, `OGLES2Open` and the others
defined to `OGLES3Open`'s; packages `ogles2-q3o2` and `-q3o3` made from
`m6-5`'s, the library their only difference; `FRAMES=400 SPEEDS=1`,
640x480, 199 demo frames, the shader caches warm; with `FRAMES` the
package prints no timedemo line and probe T fills the log, so Quake's
`com_speeds` is the measure; ogles3's context is ES 3.1, the glimp asks
for no version): ogles2 1.3.2 8.19 ms a frame (122 fps), beta1 9.51 ms
(105 fps), all of it in the renderer's back end (5.2 against 6.65 ms).
- **Where:** probe P (Quake, µs a draw, ogles2 / beta1): checks 4.5 / 6.6,
  shaders 0.8 / 2.2, textures 2.1 / 3.3, vertex data 10.1 / 12.5, binning
  list 4.1 / 6.1; and outside the draws (the glue's `PROFILE=1`, µs a
  frame) `glVertexAttribPointer` 69 / 289, `glBufferSubData` 216 / 309,
  small calls 30-40% slower. A sampling profile by function (the Doom 3
  port's `pc_sample` in both packages; the library's PCs mapped through
  its link map and each object's own hunk symbols, static functions too,
  by scripts not in the repository) showed the rest spread over the draw
  path (`draw_arrays` with `emit_state` and `copy_array`, 1.3.1 inlining
  them: 155 against 233 samples a run), the buffer updates and
  `write_uniforms`.
- **Done (uncommitted until the commit of 2026-10-29):** the render target
  key only for ES3 programs, compared as `ctx->fb_wide` (the 32-bit
  targets, kept by `ogles2_fb_update`) unless the shader blends, made in
  full only for a new choice of variants; the wrong-width check from
  `fb_wide` and the variant's `p->var_f32`; `struct tex_states`' images
  not cleared at a draw (`TEX_STATES_CLEAR`); an array's format worked out
  once (`array_fmt`, kept while `fmt_key` matches) instead of at every
  draw; `glVertexAttribPointer` without `vab_refresh`'s look at all 16
  attributes until `glVertexAttribBinding` first moves one
  (`ctx->vab_moved`); `arrays_ok` asks `ogles2_buffer_cpu` only once a
  buffer was ever given to the GPU to write (`ogles2_gpu_writes_seen`);
  the draw's transform feedback calls only once `ctx->xfb` exists;
  `glEnable`/`glDisable` ask KHR_debug only for a cap they do not know;
  `write_uniforms`' rare recipe entries in `rare_uniform`, so its switch
  is 1.x's (the main plan's `bb8665d` finding); runtime.c's `memcpy`,
  `memset` and `memcmp` take long words for addresses 2 bytes off too
  (the m68k ABI aligns structures to 2). Correction: the library's
  `memcmp` (runtime.c) compares long words already; only misaligned
  addresses went a byte at a time.
- **Result:** Doom 3 (the first three items only; `bench-20261028-230541`)
  17.4 fps against **16.5**, 32.2 µs a draw (shaders 0.95). Quake III
  (`ogles2-q3o2-20261029-102001`, `-102127`; `-q3o3-20261029-102043`,
  `-102210`): ogles2 7.82 and 7.75 ms (128 fps), ogles3 8.84 and 8.83 ms,
  **113 fps** (beta1 105), back end 4.9 against 5.94 ms. `boing2026` the
  same (52.8 fps; the GPU waits). Still 1 ms a frame to find.
- **Found on the way:** this machine's Mesa tree
  (`~/mesa-build-gles3/mesa`) lacked patches 0016-0018 (and 0015 matched
  neither way), so the compilers built here, and the 1.0-beta1 archive
  made from them on 2026-10-28, had none of them: the host compiler
  crashed on `es31aoa.comp` (0018), which stopped every test package's
  build. Reset and patched again (`apply_mesa_patches.sh`), Mesa and both
  compilers rebuilt (`replay.py` and `build_m68k.sh` for the m68k one);
  `compare_v3dp.sh` 34 of 34 identical. With this library in `LIBS:`
  (the 1.0-beta1 `v3dglslc3` still there, as installed): `m8-5` 58 of 58
  and 204 of 204 in ES 3.1 contexts (`ogles2-m8-5-20261029-103115`),
  `m7-6` 17, 1 and 1 (`ogles2-m7-6-20261029-103128`). The 1.0-beta1
  archive must be built again from these compilers before it is published.
- **gl4es and Quake III on the ogles3 names:** `ports/gl4es` (`agl_os3.c`,
  `gen_glue.py`, `include/gl4es_agl.h`, `build.sh`), `ports/ioq3` and
  `ports/ioq3-gl2` (link `-logles3`, `ogles3_dispatch.h`,
  `<libraries/ogles3.h>`); the three build, `m6-5` runs
  (`ogles2-m6-5-20261028-233733`).
- **Tried after that commit (2026-10-29), no gain, not kept:** one
  `copy_array` call for every kind of array, inlined (6.02 ms a frame
  against 5.94) or not (6.01-6.21); `slot()` inline for GLES2's two
  targets and `gpu_written` only when it has work (in the same runs); the
  whole library at `-O3` (673 KB; 5.95-6.07 ms): GCC's optimisation level
  is not where the cost is. **Kept:** `glVertexAttribPointer` looks up the
  vertex array object only for a client array and works the element size
  out itself (the glue's profile: 191 -> 169 us a frame, 1.3.1 68; the
  rest is ES 3.1's binding state it keeps); `m8-5` 58 and 204, `m7-6` 17,
  1 and 1 again (`ogles2-m8-5-20261029-104934`, `-m7-6-20261029-104956`).
  Probe P after it (µs a draw, ogles2 / ogles3): checks 4.61 / 5.46,
  shaders 0.77 / 1.63, textures 2.17 / 3.07, uniforms 5.54 / 6.00, vertex
  data 9.69 / 11.51, record 1.58 / 1.82, indices 1.45 / 1.75, binning list
  4.31 / 6.01: about 7 µs a draw, half the frame's gap; the other half in
  the calls outside the draws (the glue's profile, µs a frame:
  `glBufferSubData` 218 / 324, `glBufferData` 541 / 602, `glClear` 96 /
  138, `glVertexAttribPointer` 68 / 169).
- **drawbench (2026-10-29): a benchmark of our own, to measure in seconds
  what a game takes minutes for.** `tests/perf/drawbench.c`, package
  `tests/a1200/drawbench` (`Run-Bench`; `ONLY=2|3|3es2`, `TEST=<name>`,
  `MS=`, `PC=1` runs the Doom 3 port's `pc_sample` on it when the package
  has one, `PC_SAMPLE` at build): the same program built against this
  tree's `libogles3.a` and ogles2 1.3's SDK, run in turn (ogles3 in its
  default ES 3.1 context and in an ES 2.0 one), about 10 s each; a line
  per test, ns a call: the calls Quake III makes most, one at a time
  (attribute pointers, enable, binds, uniforms, buffer updates), draws
  (the same draw again, from client arrays, after a blend, blend
  function, depth function, program or texture change, a mid-frame
  depth clear, a new matrix and pointers into another part of the
  buffers), and Quake III's frame by its counts (`frame_mix`). Probe P
  (`ENV:OGLES3/Probe P`) on one test gives its stages; the PC sampler,
  mapped through the link map and the objects' hunk symbols (static
  functions too) and a `-g -dA` listing of `draw.c`, its functions and
  source lines. Scripts in the session's scratchpad, not in the
  repository: the method is what is kept here.
- **What it found and what was done (all on the A1200, `drawbench` and
  Quake III after each step):** draw.c's big functions cost their
  prologues and register spills on the common paths (GCC kept loop
  values in the frame): `emit_state` split (the "nothing changed" test
  inline, `emit_state_all` the rest), `ogles2_texture_state` (the reuse
  of a texture's records a small function, `texture_state_build` the
  rest), `write_uniforms` (a kinds table and a small switch, the draw's
  state values made before the loop; PiStorm3D's viewport sizes, the
  built-in clears', in it), `convert_elems` (the conversions to float in
  `convert_to_float`), the index scan (`scan_u16`, two indices a long
  word: faster than 1.x's loop; inside `draw_elements` slower), the
  16-bit index copy two a long word; `gpu_written` and `based_view` an
  inline test before the work, `ogles2_job_begin`'s open-job case
  inline at the draw, the buffer's first fields read inline
  (`struct OGLES3BufferHead`, checked by `_Static_assert` in buffer.c),
  `slot()` inline for GLES2's targets, `glVertexAttribPointer` direct
  for GLES2's types, `glUseProgram`'s transform feedback test behind
  `ctx->xfb`, the clear's attribute format kept (`fmt_keep`). **Caches
  1.x has not:** a draw from a GL_DYNAMIC/STREAM buffer reuses the
  vertices an earlier draw of the same job converted from the same data
  (`sc_*` in the attribute; each buffer a `uid`, so a deleted one's
  data never matches), and the last element buffer indices' range and
  copy (`ir_*`, `ic_*` in the draw state). **The state emit by parts:**
  every setter says which parts of the state it changed
  (`OGLES3_STATE_CHANGED`, `OGLES3_SG_*`: clip window, configuration
  bits, stencil, polygon offset, line width, viewport group, blending,
  write masks, samples; unknown ones ALL), and `emit_state_all`
  computes those again alone (all of them for a new list, pass,
  framebuffer or primitive; a new fragment shader the configuration
  bits). Tried and not kept: the vertex loop out of `draw_arrays` (every
  draw slower), copy_array inlined there before the caches (no gain).
- **Result** (`ogles2-drawbench-20261029-125253`, ns, ogles2 / ogles3):
  the same draw 10,967 / **7,114**; after a blend change 14,287 /
  **10,251**, blend function 14,925 / **10,482**, depth function 13,164 /
  **8,960**, program 13,264 / **10,159**, texture 11,505 / **7,728**;
  a draw and a mid-frame depth clear 33,010 / 33,733; from client arrays
  10,566 / 11,593; new matrix and pointers 16,390 / 18,297; Quake III's
  frame 24,426 / 28,991 a draw; calls: attribute pointer 184 / 243,
  enable 250 / 307, uniform 547 / 495, matrix 1,013 / 1,082, buffer
  update 1,181 / 1,365. Quake III (`ogles2-q3o2-20261029-125842`,
  `-130006`; `-q3o3-20261029-125924`, `-130049`): ogles2 125.5 fps,
  ogles3 **117** (105 at 1.0-beta1); its screenshot at frame 400 differs
  from ogles2's by 0.15% of the pixels, as two ogles2 runs do. `m8-5`
  58 and 204, `m7-6` 17, 1 and 1, `m5-1` all (257).
- **`m5-1`'s GLES2 tests asked for no version** and so ran in ES 3.1
  contexts since 1.0-beta1, where ES 3.0's rules differ (separate depth
  and stencil renderbuffers unsupported, mixed sizes complete, transpose
  allowed, more buffer usages, the default framebuffer's attachments
  queried): seven checks failed the same with beta1's library. `m5_fbo`,
  `m2_buffers` and `m2_link` now ask for ES 2.0
  (`OGLES3_CCT_PISTORM_ES_VERSION`, 20).
- **Next:** draws whose data changes every time (Quake III's): one pass
  over the indices (copied as they are, the arrays' addresses moved back
  by the smallest, as for gl_VertexID, instead of a scan and a rebased
  copy), the attribute path's remaining cost on a miss, the buffer
  updates (1,365 against 1,181 ns).

**Status: plan (2026-10-18; revised eight times, research added and checked
2026-10-19, every line citation and each stage reviewed for implementation
the same day), work on branch `gles3`.** Stage A (begun 2026-10-22) is
done, tested on the A1200 (§4, each item's "Done" paragraph and "Stage A's
end", 2026-10-23): the GLES2 regression set and the speed figures as at
1.3.1; dEQP-GLES2's whole list is postponed until the ES3 library is
finished. Stage B's features are done (2026-10-27; its end checkpoint
open), stage C's features are done (transform feedback, multisampled
renderbuffers, the complete ES 3.0 table, SDL; its must-pass run waits
for the end), stage D is next; §1's "Hand-off of 2026-10-27" is where to start.
Its facts were checked against this repository, Mesa at the pinned commit
(`~/mesa-build/mesa`), Khronos' `gl.xml` (`gen/khronos/`) and extension
specifications, the Linux kernel's V3D driver (`drivers/gpu/drm/v3d`,
kernel.org, 2026-10-18), VK-GL-CTS `opengl-es-cts-3.2.14.1` (`~/vk-gl-cts`,
the source of the dEQP port), the sources of the ports (gl4es, SDL, Quake
III) and the host `v3dglslc`. Appendix B holds the research each stage
needs, with its sources; the few facts not confirmed are marked
"unverified". "The main plan" is `docs/DEVELOPMENT_PLAN.md`.

ogles2.library 1.3 is a complete OpenGL ES 2.0 with 33 extensions. The GPU it
drives, the Raspberry Pi 4's V3D 4.2, is OpenGL ES 3.1 capable: Mesa's V3D
driver, which `v3dglslc` is built from, is conformant for GLES 3.1 on it
under Linux. This plan extends ogles2 to OpenGL ES 3.0, then 3.1, as far as
the hardware allows, without changing anything for GLES2 programs.

Not in scope: tessellation and the rest of OpenGL ES 3.2. The packet
definitions have a tessellation shader state record
(`mesa/src/broadcom/cle/v3d_packet.xml:1389`), but neither of Mesa's V3D
drivers supports tessellation shaders (the Vulkan one reports
`tessellationShader = false`, `mesa/src/broadcom/vulkan/v3dv_device.c:329`),
so there is no compiler for them. Geometry shaders exist on V3D 4.2 and in
Mesa's driver, so they could follow later as an extension
(`GL_EXT_geometry_shader`, §10).

## 1. Where the work lives, and releases

- **Branches since 2026-12-27 (the user's decision):** the work is on `main` of
  `github.com/ladislawv/ogles3`, its default branch: `es32` renamed, with all its
  commits. `gles3` stays as the 1.0 branch and has no commit that `main` lacks.
  Text here from before that day says `es32` for today's `main`, `gles3` for the
  branch before it, and `main` for the `main` of ogles2's repository
  (`ogles2/main` in this copy), as in the rest of this section.
- **Private until released.** The branch `gles3` lives in the private
  repository `github.com/ladislawv/ogles3` (named ogles3.1 until 2026-10-28), in a working copy of its own
  beside the ogles2 clone; the public `github.com/ladislawv/ogles2` is a
  fetch-only remote there (`ogles2`), and a `pre-push` hook refuses `gles3`
  to it. `local.env` (not in git) sends this copy's builds to
  `~/ogles3-build` and names its own Mesa tree (`MESA`, `MESA_INSTALL`;
  §3). The compiler, test and release scripts default `OUT` to
  `~/ogles2-build` (`tools/v3dglslc/build_host.sh:8`, `build_m68k.sh:6`,
  `release/build_release.sh:28`), so `OUT` is given per command, as
  `local.env` says, or a 1.x build is overwritten. Another machine is set
  up with `setup_gles3.sh` from `gles3-setup.zip` (from the developer; not
  in the repository).
- **Working on it** (the commands as of 2026-10-22; in WSL, in this copy):
  - **Set-up:** `setup_gles3.sh` (above), then `. ./local.env` before every
    build: it sets `B`, `BS`, `V`, `V3DGLSLC` (`~/ogles3-build`) and `MESA`,
    `MESA_INSTALL` (this work's Mesa tree, §3). A new machine builds that
    tree with `build_mesa.sh`, `apply_mesa_patches.sh` and
    `ninja -C $MESA/build install` after `. ./local.env` (on WSL1 also
    `patch_drmshim.sh`, which takes `$MESA` since 2026-10-23: before, it
    patched and rebuilt the 1.x tree whatever `local.env` said). Cloning
    `~/mesa-build/mesa` into `$MESA` first (`git clone`, the 1.x tree's
    patches stay out: they are not committed) saves the download.
  - **Trap: the Mesa trees.** This copy's `tools/v3dglslc/patches` has
    0015 on, which the 1.x tree (`~/mesa-build/mesa`) must never get, and
    `apply_mesa_patches.sh` without an argument works on `$MESA`, or on the
    1.x tree when `MESA` is unset. So from this copy run it only after
    `. ./local.env`, or with the tree named; check another tree with
    `git apply --check [--reverse]`, never with the script (it applies).
    (Found 2026-10-22: a script without `local.env` put 0015 into the 1.x
    tree; taken out again, that tree not rebuilt meanwhile.)
  - **Builds:** `make -j8` (as a release builds the library: ES 3.0
    contexts refused) and `make -j8 ES3=1 B=~/ogles3-build/m68k-es3` (the
    test build with ES 3.0 contexts); the compiler with
    `OUT=$V bash tools/v3dglslc/build_host.sh`, and for the m68k one
    `OUT=$V python3 tools/v3dglslc/replay.py` then
    `OUT=$V bash tools/v3dglslc/build_m68k.sh`.
  - **Checks on the PC, after every change:**
    `OUT=$V bash tools/v3dglslc/test/compare_v3dp.sh` (host and m68k
    compilers byte for byte, the ES3 test programs included; every file
    decoded by `v3dp_dump.py`); `make es3-header-probe`;
    `B=... bash tests/vamos.sh m8_es3 NOGPU` with the release build and
    `... m8_es3 NOGPU ES3` with the test build (vamos runs state-only
    tests: no GPU, no FPU; `make test-v3dp` first, for the programs'
    files, which `vamos.sh` puts in `T:`: under vamos `PROGDIR:` is not
    the test's drawer and assigns are missing from the DOS list, so the
    library's cache is `T:`); `B=~/ogles3-build/m68k-es3 bash
    tests/m8_es3/check_limits.sh` (the library's limits against
    `v3dglslc -L`); `B=$B bash tests/vamos.sh m2_link NOGPU` (GLES2
    programs linked from their files, 27 checks); after a compiler or
    writer change `python3 tools/v3dglslc/test/variant_roundtrip.py
    $V3DGLSLC <dir> <vs> <fs>` for each test program (every variant
    compiled again from its key alone, byte for byte, and each fragment
    variant with its vertex variant in one request: the draw-time
    variants' ground); after a change to the keys (`ogles3/variant_key.c`)
    or the compiler `make variant-key-test` (the library's keys against
    Mesa's, 486 checks); and after a Mesa change the m68k compiler again
    (`replay.py`, `build_m68k.sh`: the Mesa objects are replayed from the
    tree). GLES2 programs' files must stay byte for byte what the
    compiler wrote before (keep a compiler built before a change and
    compare its output on `tools/v3dglslc/test/shaders`). The smoke test
    passes again: its two checks of an error set through the table used
    a stub, which no entry is any more (now a bad target's
    GL_INVALID_ENUM).
  - **On the A1200:** check `List LIBS:ogles2#? LIBS:v3dglslc` is empty
    first (`amictl.py run`), then package `m8-1` (`bash
    tests/a1200/build_package.sh m8-1` after `. ./local.env`, then
    `python3 tools/amictl/amictl.py runpkg tests/a1200/out/ogles2-m8-1 -t
    900`), seven steps: `smoke` and `m8_es3` with the release build;
    `m8_es3 ES3`, `LIMITS` and `m8_draw` with the test build and the
    m68k compiler in `LIBS:` (draw-time variants compiled into the run's
    `cache/`, a 1.x compiler's file there replaced); `m8_draw` again
    without the compiler (from the cache), then with the cache's `.v3dx`
    files beside the program. Last passed 2026-10-23 (`tests/a1200/results/
    ogles2-m8-1-20261023-143820`: 14, 42, 42 limits identical, 17, 17, 17;
    the package needs a 1.x compiler in `~/ogles2-build/v3dglslc`, `V1`). A
    GLES2 drawing regression after any change to the draw, the reader or
    the textures: package `m7-4` from this copy's sync build (`B=$BS V=$V
    bash tests/a1200/build_package.sh m7-4`; 23, 44, 33 and 29 checks as
    at 1.3, `ogles2-m7-4-20261023-143829`). Results directories are
    committed (`tests/a1200/results/`), screenshots never.
  - **dEQP-GLES3** (item 6): `MODULE=gles3 B=~/ogles3-build/m68k-es3 bash
    ports/deqp/build.sh`, package `m8-2` (`bash tests/a1200/build_package.sh
    m8-2` after `. ./local.env`), groups with `python ports/deqp/run_groups.py
    --package=m8-2 <group>...` (patch `gles3/0001`, which let a run go on
    past the state reset stage A's library refused, is gone since
    2026-10-25: §5 item 13). **Only groups of features the library has**
    (the developer, 2026-10-27): a run leaves out the groups of a later
    stage's work (stage C: `transform_feedback`, `multisample`, program
    binaries in `shader_api`, and the like) until that stage starts, and
    its notes say which it left out. A1200 time is scarce; the 2026-10-26
    run spent hours on 1212 `transform_feedback` cases that could only
    fail.
  - **Compiling on the PC (built 2026-10-27; its A1200 test below):** the A1200
    spends most of a shader group's time in the compiler (a
    `builtin_functions.precision` case: 0.7 s for the program, 2.9 s for
    its variants; a 500-case chunk 45 minutes), the host `v3dglslc` 15 ms
    a program with its variants (`tools/v3dglslc/test/shaders`, one
    process), and the two write the same files byte for byte
    (`compare_v3dp.sh`). The library needs no change: it sends every
    request to the public port `v3dglsl3 compiler` (`v3dglsl compiler`
    until 2026-11-04, see "Own compiler port") and starts its own
    server only when the port is missing (`compiler.c`'s `send`). Three
    parts:
    - `v3dglslc-remote` on the A1200 (GCC 6 + libnix and Roadshow's
      `bsdsocket.library`, as `amictld`): adds the port, listens on TCP
      6802 (the PC connects to it, as to `amictld`: no inbound port on the
      PC, which WSL's NAT and Windows' firewall would need), and turns each
      request into a frame: op, both sources, bindings, keys and layout
      CRC, the output file's name, and for `V3DGLSL_COMPILE_VARIANT` the
      existing `.v3dx` (its variants are kept, `v3dp_write_variants`). The
      answer (result, log, the written file: `.v3dp`, `.v3dw`, `.v3da` or
      `.v3dx` by op) is written next to `out_path` and the request
      replied. `V3DGLSL_QUIT` (each `Run-M1`'s `Avail FLUSH` expunges the
      library, which sends it) does not end it: it goes on to the bridge,
      which starts its compiler anew, as the local server would be (a
      program's default variants can depend on the program compiled before
      it in the same process: `es3uni` after `es3tex`, 7 bytes, its CRC and
      three in its variants; in the A1200's server too, not yet looked
      into). Ctrl-C ends it; `WAIT` waits for a local server to leave
      first. With no bridge connected, or the link lost, it removes its
      port, starts the local `v3dglslc SERVER` (`COMPILER`), hands it the
      request and the queued ones and ends: a run goes on, slowly.
      `tools/compile_bridge/v3dglslc_remote.c` (then `tools/amictl/server/`), 20 KB
      (`$(B)/amictl/v3dglslc-remote`).
    - `v3dglslc` on the host: `SERVE` reads the requests as frames on
      stdin and answers on stdout (`serve_stdio`); both servers call one
      `handle()`, and `v3dglsl_port.h`'s `V3DGLSL_OPS_ONLY` gives the host
      the op codes without Exec.
    - `tools/compile_bridge/compile_bridge.py` (then `tools/amictl/`): connects to the A1200's 6802
      with the station's token, runs the host `v3dglslc SERVE`, each
      request in a directory of its own (the `.v3dx` sent along placed
      there first), and sends back the files written or changed.
      `--check`: the 25 test programs through that path, 25 identical to
      the command line's files.
    **On the A1200 (2026-10-27):** started with `WAIT` in the middle of
    the whole run, it took the port at the next chunk and compiled the
    last 21 chunks' programs on the PC (about 12,500 requests, none
    failing; a program 40 ms, the round trip and the file's writing
    included, against 3.6 s; a 500-case chunk 2.5 minutes instead of 45).
    The same 56 `texture_functions.texture` cases into fresh caches, once
    with the A1200's compiler and once through the PC: 95 files, all
    identical (`ogles2-m8-2-20261027-123827`, `-123926`). How: start
    `python3 tools/compile_bridge/compile_bridge.py` on the PC (after
    `. ./local.env`: the host compiler) and run cases with `bash
    ports/deqp/run_pc.sh PATTERN NAME`, which does the rest; by hand: put
    `$B/amictl/v3dglslc-remote` into the package's `bin/` and `amictl start
    -d <package> bin/v3dglslc-remote WAIT COMPILER=<package>/libs/v3dglslc`
    before the runs, `amictl abort <job>` after them.
    The test packages can start `v3dglslc-remote` before dEQP when a
    bridge answers. A run's compiles then cost a network round trip each
    (a few KB each way); the A1200's own compiler keeps its runs in the
    m8-1 package (it is what users run).
  - **The GLES2 regression set** (§3): the packages take `B`, `BS`, `V`
    from `local.env`, except `m5-1`, `m6-6`, `m6-8`, `m6-10`, `m7-2` and
    `m7-3`, whose `B` is the sync build (`B=$BS V=$V bash
    tests/a1200/build_package.sh <name>`). The corpus is judged on the PC:
    `python3 tests/corpus/compare.py ~/ogles3-build/m68k/corpus/ref
    <results>/results`. Speed against 1.x needs 1.x's binaries
    (`~/ogles2-build/m68k/ioq3gl2`, `glmark2`), §4 "Stage A's end".
    After a crash on the A1200 the library stays in memory, open (`Version
    ogles2.library` answers though `LIBS:` has none): reboot, with the
    developer's leave, before the next run.
  - **Hand-off of 2026-10-27 (read this first; the older notes below are
    the history it summarises).**
    - **Where the work stands.** Stage A is done. Stage B's features are
      all in, each item's "Done" paragraph in §5: the whole dEQP-GLES3
      run fails only stage C's groups (and one intermittent `derivate`
      case, §5 item 13's notes). Its end checkpoint is open: the GLES2
      regression set and the speed against 1.x (above), then release
      2.0, when the developer says so. Stage C item 1, transform
      feedback, passes on the A1200 (§6 item 1, 2026-10-27), items 2
      (multisampled renderbuffers), 3 (done in stage B), 4 and 6 (SDL)
      are done; item 5 (the must-pass lists) waits for the whole run at
      the end, and stage D is next.
    - **Update of 2026-10-27, evening:** the developer's order: dEQP-GLES3
      runs only the groups of what is new; stages C and D come first, as
      far as they go, and the whole dEQP-GLES3 run at the end. The
      `texture` and `negative_api` reruns of step (3) below are dropped
      (`negative_api` ran: 307 of 316, §6 item 1). After that run's stop
      from the PC (its `runpkg` killed mid-run) `amictld` answered no
      request (ping and TCP connects did, `amictl reboot` too timed out):
      a reset by hand. Stop a run on the A1200's side (`amictl abort`)
      rather than its PC side.
    - **The developer's standing decisions:** dEQP-GLES2 is not run, not
      even single groups, until stages B to D are all finished; a run
      leaves out the groups of features not written yet; ask before
      rebooting the A1200 or changing its system files, and before
      changing the library's cache layout; release 2.0 waits for the
      developer; commit and push each finished piece.
    - **The A1200 as this session left it** (check before the first run):
      `LIBS:ogles2.library` and `LIBS:v3dglslc` are renamed to `.saved`,
      with the owner's leave, so packages use their own; rename them
      back when the test runs end (`List LIBS:ogles2#? LIBS:v3dglslc#?`).
      The work stopped mid-run (2026-10-27 about 15:00, the developer
      needed the machine): a dEQP-GLES3 `texture` run of package `m8-2`
      and its `v3dglslc-remote` may have been left running or killed;
      `amictl run Status` lists the processes, and `Avail FLUSH`
      expunges a library left open. `Stuff:amictld/work/ogles2-m8-2/`
      holds old cache drawers (`cache-old`, `cache-r-*`,
      `cache-before-*`) to delete: PFS3 grows slow with tens of
      thousands of files in a drawer and the whole run filled them (§5
      item 6's stops).
    - **Next, in order:** (1) and (2), done 2026-10-27: package `m8-1`
      (`m8_es3` with the GPU, `m8_draw`'s `test_xfb`) and `m7-4`;
      dEQP-GLES3's `transform_feedback` and `rasterizer_discard` groups
      and the transform feedback cases of `state_query` and
      `negative_api`, with `ports/deqp/run_pc.sh` and the PC compiling;
      (3) dropped (the update above); (4) stage C items 2 and 6 (done
      2026-10-27), then stage D, each with the dEQP groups of its own
      features (under way: §7's "Compute" and "Then" notes; items 1, 2, 3
      and 4 done (2026-10-28: `image_load_store`, `ssbo` and
      `stencil_texturing` whole; `draw_indirect`'s restarts, a double free,
      fixed: §7), formerly the A1200 restarts in `draw_indirect.draw_arrays_indirect`
      parked; next item 5's separate shader objects, the rest of 6
      (framebuffers without attachments first), dEQP's `ssbo` and
      `program_interface_query`); (5) stage
      B's end without dEQP-GLES2 and the whole dEQP-GLES3 run at the end.
    - **Open points:** the `derivate.dfdx.texture.basic.float_mediump`
      failure seen once (12 pixels); a program's default variants can
      depend on the program the same compiler process compiled before it
      (`es3uni` after `es3tex`, "Compiling on the PC"); a buffer fed back
      and read as a uniform buffer in the same job is not waited for (§6
      item 1); the library's cache in one drawer (in 16 subdrawers since
      2026-10-30, "Plan: the remaining gaps" item 6).
    - **Tools:** `ports/deqp/run_pc.sh` (cases with PC compiles),
      `tools/compile_bridge/compile_bridge.py`, `ports/deqp/summary.py`,
      `failed_list.py`, `qpa_images.py` (`ports/deqp/README.md`);
      `tools/v3dglslc/test/compare_v3dp.sh` after any compiler change
      (host and m68k byte for byte); `bash tests/vamos.sh m8_es3 NOGPU
      ES3` with `B=~/ogles3-build/m68k-es3` for state tests without the
      A1200. CONTRIBUTING.md's traps, and those in this plan's notes. The
      results directories the notes name since 2026-10-23
      (`tests/a1200/results/ogles2-*`) stayed in the working copy that
      made them, not committed: what they showed is in these notes.
  - **Where to go on, in order** (hand-off of 2026-10-23: stage A is done
    but for dEQP-GLES2, §4 "Stage A's end"; 2026-10-24: dEQP-GLES3's
    `builtin_variable.fragcoord_xyz` and `fragcoord_w` pass, 2 of 2,
    `ogles2-m8-2-20261024-223221`, as do the four groups not run before,
    `shaders-declarations`, `-qualification_order`, `-linkage` and
    `-switch`, 425 of 425, `ogles2-m8-2-20261024-223828` to `-223938`.
    **Trap:** the A1200 then had a 1.x release installed, `LIBS:ogles2.library`
    and `LIBS:v3dglslc` (no `$VER:`); the library takes `LIBS:v3dglslc`
    before a package's compiler, and the first runs failed 222 cases on
    its format 1.0 files (refused, as they must be). Check
    `List LIBS:ogles2#? LIBS:v3dglslc#?`, and with the owner's consent
    rename both to `.saved` for the runs and back afterwards): (1) stage
    B (§5). Item 13's state is done (2026-10-25): `glu::resetState` raises
    no error in an ES 3.0 context, and patch `gles3/0001` is gone (its
    parts, in `framework/opengl/gluStateReset.cpp`'s order: primitive
    restart and rasterizer discard, §5 item 12; swizzle, compare mode,
    sampler objects, 2D array and 3D textures and the pixel store, items 7
    and 8; the buffer targets and indexed bindings, item 2; the transform
    feedback and query state, item 12). Without it the stage A groups pass
    as with it (`info` 6, `shaders-fragdata` 8, `-function` 4,
    `-negative` 12, `-discard` 25, `-return` 38, `-conditionals` 41,
    `-declarations` 54, `-qualification_order` 79, `-linkage` 118, and
    `shaders-builtin_variable` 7 of 29: the 22 of the shader executor's
    sized formats, item 10), `switch` 174, and dEQP confirms the new
    features: `primitive_restart` 504 of 504, `samplers` 42 of 42
    (`ogles2-m8-2-20261025-002234` to `-002732`); `pbo` 0 of 54 waits for
    sized renderbuffers (item 10), `glMapBufferRange` (item 12, done since)
    and ES 3.0's read formats. A run's `.txt` lists the ES 3.0 entries the
    library lacks (the platform's no-op stubs): a work list. Then the
    rest of stage B: done since are uniform buffers (items 1 and 6:
    `shaders-uniform_block` 138 of 138; `ubo` stopped the A1200 in its
    1388th case, item 6's open point), buffer mapping (item 12) and
    vertex array objects in ES3 contexts (item 3): `buffer` 695 of 695,
    `vertex_array_objects` 10 of 10; since then instancing (item 4), the
    vertex formats (item 5), sync objects and occlusion queries (item 12),
    `glDrawBuffers` and `glReadBuffer` (item 11): `instanced` 45 of 45,
    `vertex_arrays` 1005 of 1005, `fence_sync` 10, `occlusion_query` 62;
    since then item 8's textures (immutable storage, every ES 3.0 sized
    format, integer samplers: `texture` 4101 of 5895, no failure) and
    item 9's ETC2/EAC (ETC1 sampled natively too): every ETC1, ETC2 and EAC
    case of dEQP-GLES3 (492) and dEQP-GLES2's 97 ETC1 cases pass; since
    then item 10's render targets beyond 8 bits (`fragment_out` 940 of
    940, `read_pixels` 48, `pbo` 54, `color_clear` 19,
    `shaders-builtin_variable` 29 of 29, `fragment_ops` 3165 of 3174,
    `texture` 4501 of 5895 and no failure). **Trap found with it:** a
    colour write of the wrong width into a 32-bit float or integer target
    leaves the A1200 drawing wrong pixels until it is switched off (§5 item
    10; CONTRIBUTING.md, "Traps"): after a GPU-heavy run, `m7-4` passing is
    the check that the machine is sound. Since then most of item 11
    (the draw and read bindings, `GL_DEPTH_STENCIL_ATTACHMENT`, layers,
    invalidation, ES 3.0's completeness and queries, colour blits), then
    its depth and stencil blits and `DEPTH32F_STENCIL8` textures' stencil:
    `fbo` 2032 of 2075 and none failing, `fragment_ops` 3174 of 3174.
    Since then glCopyTexSubImage3D and ES 3.0's texture errors (item 8):
    `negative_api` 287 of 314, the rest stage C's; and `EXT_frag_depth`
    (item 12, now done); every `ubo` case passes. **Stage B's whole
    dEQP-GLES3 run (2026-10-26 to 27):** the 75 groups, the shader groups
    in chunks of 500 cases (`ogles2-m8-2-20261026-*` to
    `-20261027-0920-chain`; the last 26 chunks as one script on the A1200,
    their programs since 11:45 compiled on the PC, below). Failing,
    stage B's: the 336 `operator.binary_operator.*shift*` cases at highp
    (every one; all 672 at lowp and mediump passed; with the A1200's own
    compiler too, `ogles2-m8-2-20261027-123631`), not the library's:
    libnix's printf wrote their result scale 5e-10 into the shaders as
    `1.5e-09` (the GPU's results were right, three times dEQP's
    reference); fixed in the dEQP port (`ports/deqp/README.md`, "libnix's
    printf"), the 1008 shift cases pass (`ogles2-m8-2-20261027-130545`);
    `derivate.dfdx.texture.basic.float_mediump`, 12 pixels in pairs with
    dFdx 0 (it passes alone and in the whole `derivate` group again, 612 of
    612, `ogles2-m8-2-20261027-141357`: not reproduced; watch for it);
    and the 10 of `state_query` and `lifetime` fixed since (§5 items 2
    and 11; their A1200 run next). The rest of the failures are stage
    C's (transform feedback, multisampling, program binaries), whose
    groups later runs leave out (below). The 10 fixes pass in dEQP since
    (`state_query` and `lifetime` fail only stage C's transform feedback
    and program binary cases, `ogles2-m8-2-20261027-124745`, `-124856`).
    Item 8's base levels beyond 0 since (2026-10-27).
    **Trap:**
    `ports/deqp/build.sh` copies the CTS with `rsync -a`, which keeps the
    sources' old dates, so a patch changed or removed rebuilds nothing:
    delete the copy (`$B/deqp-gles3/src`), and for a removed patch the
    objects of the files it touched (`ports/deqp/README.md`). **dEQP-GLES2
    is not run, not even single groups, until all of ES3 (stages B, C and
    D) is finished** (the developer's decision, 2026-10-27); its whole list
    runs then, and the stage ends before go without it. §4's items each have a "Done"
    paragraph that says what is in and where; the code of this work so far
    is in `context.c` (versions, extensions), `state.c` (limits),
    `program.c` (the `#version` check, uniforms, `glGetFragDataLocation`,
    the lookup, `.v3dx` images), `v3dp.c` (format 2), `draw.c` (blocks,
    `textureSize`, varying flags, `gl_VertexID`, `es3_variants`),
    `variant_key.c` (the keys),
    `texture.c` (`OGLES2_TEX_NONE`, `ogles2_texture_size`),
    `compiler.c` (`V3DGLSL_COMPILE_VARIANT`), and on the compiler's side
    `v3dglslc.c` (`-L`, `-x`, the key-state draws, the server),
    `v3dp_writer.c` (format 2, `.v3dx`, `v3dp_key_parse`) and Mesa patch
    0015.
- **`main`** (public) is the released 1.x line. Fixes and small additions go
  there and are released as 1.4, 1.5 and so on (the library's revision; the
  dispatch table only grows, the ABI version stays).
- **1.x fixes first, on `main` (1.4):**
  - **GLES2 contexts refuse GLSL ES 3.x shaders.** 1.3 does not:
    `glCompileShader` does not look at `#version`, and the compiler's Mesa
    context is already ES 3.1 (§2), so a `#version 300 es` program compiles
    and links, and may draw, without its `flat` qualifiers (§2) and with
    its file in format 1.0. The library refuses `#version 300 es` and
    `310 es` in the compile log ("GLSL ES 3.00 needs an OpenGL ES 3
    context"), as the GLSL ES 1.00 specification requires of a version the
    implementation does not support. The check is the library's own (it
    reads the `#version` line), so it also works without the compiler, and
    it comes before the shader record lookup (`.v3ds`).
  - **`OGLES2_VERSION`.** `ogles2.doc` (`:242`) and
    `<libraries/ogles2.h>` (`:21-25`) say a program may define it on its
    compile line to require a newer library. That has no effect:
    `OGLES2Open()` is compiled into `libogles2.a` with the header's value 1
    (`client/ogles2_open.c:52`). What does work is the dispatch-size check
    (§3). 1.4 corrects both texts.
  - **`FORMAT.md`'s hash order.** It says the shaders are hashed "in attach
    order"; the library and the compiler hash the vertex shader, then the
    fragment shader, then the bindings (`ogles3/program.c:683-685`,
    `tools/v3dglslc/v3dglslc.c:377-379`). 1.4 corrects `FORMAT.md`, and with it
    the table row that a line break inside `<index> <name>` splits
    (`FORMAT.md:75-76`).
  - **`.v3dw` and `.v3da` of a program linked with its bindings.** Their
    requests carry no bindings (`compiler.c:290`, `:299`), and the compiler
    reads them only for `V3DGLSL_LINK_BOUND` (`v3dglslc.c:502`), so it links
    such a program without them and hashes two sources: the file's hash
    differs from the program's, and the library drops the file without a
    word (`program.c:968`). 1.4 adds request codes that carry the bindings
    (an older library's request is shorter, so the old codes cannot read
    them); stage A's `V3DGLSL_COMPILE_VARIANT` sends them in any case.
- **`gles3` takes in `main`** after each `main` release at least
  (`git fetch ogles2 && git merge ogles2/main`), so 1.x fixes reach the ES3
  code and the GLES2 regression tests on `gles3` test today's 1.x code.
- **Numbers are `main`'s first.** Whatever gets a number on `gles3` keeps it
  only once a release publishes it: dispatch entries (`gen/abi_order.txt`),
  context tags and their values, compiler request codes (`V3DGLSL_*`) and
  the fields appended to `struct V3DGLSLRequest`, `.v3dp` section types,
  stage values and feature bits, Mesa patch numbers, test package names.
  Until then each merge of `main` puts `gles3`'s new ones after `main`'s
  (`abi_order.txt` keeps `main`'s order, then `gles3`'s entries; the rest
  renumbered to match). Nothing built from `gles3` is given out before its
  release, so no program depends on a number that moves.
  `V3DGLSL_VERSION` stays 1 on both branches: the compiler refuses a
  request of any other version (`v3dglslc.c:474`). `gen/abi_order.txt` is
  append-only for the generator, which never reorders it; such a merge is
  the one place where the file is edited by hand. The host checks
  (`.github/workflows/host-checks.yml`, on every push) run in the private
  repository too and check that the file is complete.
- **Releases from this work** (decided at each merge, §10):
  - **2.0, after stage B:** stage B's features as **GLES2 extensions** in
    GLES2 contexts: `OES_vertex_array_object`, `EXT_instanced_arrays`,
    `OES_texture_3D`, `EXT_texture_storage`, `EXT_texture_rg`, `EXT_sRGB`,
    `EXT_map_buffer_range` (the GLES2 extensions of ES 3.0 features stage B
    builds; all in Khronos' registry, all ES 2.0 ones, as Mesa's
    `extensions_table.h` agrees; `EXT_color_buffer_half_float` is in 1.3 since
    GitHub issue 5, `main` 7f4b91d), and `OES_depth24` and `EXT_frag_depth`:
    24-bit depth renderbuffers come with stage B, and the compiler and the
    draw already handle depth writes (tested 2026-10-19: `gl_FragDepthEXT`
    compiles; `draw.c:863`). Of the programs here, gl4es looks for
    `EXT_texture_rg`, `OES_depth24` and `EXT_frag_depth`
    (`gl4es/src/glx/hardext.c:327-377`; with its `floattex` option also for
    `EXT_color_buffer_half_float`, which 1.3 has); SDL3 looks for none of
    these (only for `EXT_sRGB_write_control`, an ES 3.0 extension, §10); Quake
    III's GLES2 renderer looks for `EXT_occlusion_query_boolean`,
    `EXT_shadow_samplers`, `NV_read_depth`, `NV_read_stencil`,
    `OES_standard_derivatives` and `OES_element_index_uint` (its GLES branch,
    `code/renderergl2/tr_extensions.c:70-163`, taken because
    `ports/ioq3-gl2/amiga_glimp_gl2.c:186` reads "OpenGL ES" from
    `GL_VERSION`), so 2.0, which offers none of the four that 1.3 lacks,
    changes nothing for it (§10). ETC2/EAC has no GLES2 extension: it comes
    with the ES3 contexts (2.1), while ETC1 is sampled natively at once (§5
    item 9). Not in 2.0: `OES_texture_stencil8`, which needs ES 3.1 (2.2;
    gl4es looks for it, but in the GLES2 contexts it creates, which never list
    it). No ES3 context yet: an ES 3.0 context must offer all of ES 3.0, and
    transform feedback, multisampled framebuffer objects and pixel buffer
    objects come only in stage C. Release 2.0 writes no format 2 file (§3).
  - **2.1, after stage C:** ES 3.0 contexts, dEQP-GLES3 passing.
  - **2.2, after stage D:** ES 3.1.

  Each release: `gles3` merged into `main` in a clone of the public
  repository, `main` pushed; from then on that history is public.
- Tags as now: `v1.4`, ..., `v2.0`. The release archives (`release/dist/`)
  are refreshed on `main` only.

## 2. What exists

- **GPU:** V3D 4.2: compute shader dispatch (the CSD unit), cache flush and
  clean for shader writes, the texture formatting unit (TFU), instanced and
  indirect draws in the control list, occlusion counters, transform
  feedback, multisampled tiles, 16- and 32-bit float and integer render
  targets, sRGB conversion at the tile load and store, ETC2/EAC and BC1-BC3
  textures in the TMU, `textureGather`, seamless cube map filtering (always
  on). Appendix B.3 and B.4 give the packets and registers.
- **Limits** (Mesa's `v3d_limits.h`, `v3d_screen.c`, `u_screen.c`), each at
  or above the ES 3.0 and 3.1 minimum (in brackets): 4096 texels a side
  (2048; 13 levels, also for 3D: 256), 2048 array layers (256), texel offsets
  -8 to 7 (the same), vertex attribute strides up to 2048 (2048), 4 render
  targets (4), 4 samples (4), 64 vertex output and fragment input components
  (64, 60), 16 constant buffers a stage, the default one included (12
  uniform blocks), 64 KB each (16 KB), 4 transform feedback buffers (4),
  compute work groups of up to 256 invocations (128) and 65535 a dimension
  (65535), 32 KB compute shared memory (16 KB), storage blocks of 128 MB
  (128 MB), 16 vertex attribute bindings and relative offsets up to 2047
  (16, 2047), uniform buffer offsets aligned to 256 bytes (at most 256),
  storage buffer offsets to 4. Storage buffers, images and atomic
  counters: fragment and compute shaders only (Mesa offers images in the
  vertex stage too, `drv/v3d_screen.c:172-178`, but the vertex shader runs
  for binning and again for each tile it touches, so its stores would
  repeat); ES 3.1 allows 0 of each in the vertex stage. Element indices: Mesa
  writes 0xffffff into the attribute record's 32-bit maximum index field
  (`v3dx_draw.c:844`) and reports its core default 2^32 - 1; ogles2 will
  report 2^24 - 1, ES 3.0's minimum (stage A; 1.3 has no
  `GL_MAX_ELEMENT_INDEX`).
- **Limits ES 3.1 raises above 1.3's values** (dEQP-GLES31's
  `es31fIntegerStateQueryTests.cpp:680-836` checks them): 48 combined
  texture units (ES 3.0: 32; 1.3 has 32), 36 uniform buffer bindings (ES
  3.0: 24). The units are binding points of the library (16 a stage, three
  stages with compute), so the library gets 48 **in every context from
  2.0**: `gl_MaxCombinedTextureImageUnits` is a GLSL ES 1.00 built-in, and
  one value for both context versions keeps a 1.00 shader's compiled file
  the same in both (GLES2 and ES 3.0 allow more than their minimum).
- **Compiler:** `v3dglslc`'s fake DRM device
  (`tools/v3dglslc/compat/fake_drm.c`) reports CSD and cache flush, so Mesa's
  V3D driver enables compute shaders, storage buffers and images; its
  `SUBMIT_CSD` and `SUBMIT_CL` do nothing, which is all a compile needs. It
  cannot export a sync file: Mesa then logs "MESA: error: Export failed"
  (`drv/v3d_context.c:72`, a flush with a fence), seen with a GLES2 program
  sampling a 3D texture (the file is written all the same). Its one Mesa
  context (`attribs.major = 2`, `v3dglslc.c:587`) is **already ES 3.1**: Mesa
  creates the highest version the driver allows. Tested 2026-10-18 with the
  host compiler: `#version 300 es` and `310 es` programs compile and link
  (with `flat`, `layout(location)`, `gl_VertexID`), `320 es` is refused
  ("Supported versions are: 1.00 ES, 3.00 ES, and 3.10 ES"). `v3dglslc` sets
  ogles2's limits in it (4 draw buffers, 16 texture units a stage, 32 in all),
  so GLSL's `gl_Max*` constants equal the library's queries. It has a build
  stamp (`$V3DGLSLC-STAMP:`, `v3dglslc.c:62`) but no `$VER:` string (one
  since stage A item 2, 2026-10-23).
- **Library:** the GLES 2.0 core, 33 extensions, 164 dispatch entries,
  `GL_VERSION` "OpenGL ES 2.0 ogles2.library 1.3", library version 1
  (`lib_Version`), dispatch ABI 1, 240,312 bytes (release 1.3.1, the same
  library version). Share
  groups (`OGLES2_CCT_SHARE_WITH`, `share.c`) hold textures, buffers, shaders
  and programs, and renderbuffers. Already covering parts of ES 3.0: several
  render targets (`EXT_draw_buffers`), float, half-float and depth textures
  (sampled), half-float colour targets (`EXT_color_buffer_half_float`, GitHub
  issue 5: RGBA16F textures and RGBA16F, RGB16F, RG16F and R16F renderbuffers,
  all stored as RGBA16F), `glCopyTexImage2D` and `glCopyTexSubImage2D` drawn
  by the GPU (`copy.c`), 32-bit index buffers, program binaries, standard
  derivatives, 32 texture units, 4x MSAA on the default framebuffer, base and
  max level and LOD clamps (`SGIS_texture_lod`), the vertex and instance ID
  flags of the shader record (`draw.c`, from prog data's
  `uses_vid`/`uses_iid`), and `glDrawRangeElements` (AmigaOS 4's entry, which
  is ES 3.0's). Unknown context tags are logged and ignored.
- **What the library lacks, besides the API** (Appendix B.2 has the places):
  - **no GPU copy of a buffer object:** a buffer is a CPU copy in the 68k's
    byte order (`buffer.c`), and draws read converted copies per attribute
    layout; uniform buffers, transform feedback, storage buffers and atomic
    counters need the GPU to read or write the buffer itself;
  - **buffers:** only the `GL_ARRAY_BUFFER` and `GL_ELEMENT_ARRAY_BUFFER`
    targets and the three `*_DRAW` usages (`buffer.c:256-500`); a deleted
    buffer is unbound from every share member's current bindings and freed
    at once (`buffer.c:215-237`), with no references from other objects;
  - **no `flat` or `centroid` varyings:** the reader reads the flags, but
    `draw.c` sends only the "zero all" packets;
  - **vertex numbering:** draws start the attribute copies at `first` and
    draw from vertex 0, and indexed draws rebase their indices
    (`draw.c:1654`, `:1601-1625`), so a vertex's index is not the one ES
    3.0 gives `gl_VertexID` (GLSL ES 1.00 has no `gl_VertexID`); 32-bit
    indices of 2^31 or more are refused, so a restart index would be
    rebased, refused or widen the copied vertex range;
  - **vertex attributes:** float, fixed, short and byte only; no divisor, no
    integer reads; a disabled array reads a float record
    (`constant_attrib`, `draw.c:794-808`) and missing components come from
    one (0, 0, 0, 1.0) block per control list (`default_attribs`,
    `:608-624`); matrix attributes get columns only for `mat2`, `mat3` and
    `mat4` (`v3dp.c:344-345`);
  - **uniforms:** `glUniformMatrix*fv` refuse `transpose` (GLES 2.0's rule,
    `program.c:1789-1817`);
  - **one framebuffer binding** (`ctx->draw_fb`), no separate read binding;
    attachment queries refuse the default framebuffer and answer
    `GL_INVALID_ENUM` on an empty attachment (`fbo.c:1299-1311`);
  - **framebuffer objects:** each target 32 bpp of internal type 8 or, for
    a half-float one, 64 bpp of type 16F, clamped never
    (`TileRenderingModeCFGColorEach`, `job.c:602-627`), the clear colour in
    parts 1 and 2 (`clear_colors`, `:482-501`); never multisampled; tiles
    and pools follow Mesa for 32- and 64-bit targets, down to 32x16
    (`fbo.c:1097-1116`, the pools at `:1035-1077`); no 128-bit, integer or sRGB
    targets, no part 3 clear colour but for a UIF pad; one of size 0 cannot
    be drawn (`fbo.c:1117`, `job.c:848-850`); renderbuffers:
    `DEPTH_COMPONENT16`, `STENCIL_INDEX8`, `DEPTH24_STENCIL8`, the colour
    formats of GLES2 and the four half-float ones (`fbo.c:166-190`), no
    `DEPTH_COMPONENT24`, which ES 3.0 requires; `glReadPixels` reads a
    half-float target as clamped bytes only (`read_half`,
    `texture.c:1841`; a deviation in `ogles2.doc`, `:193-195`);
  - **blending:** one blend state and one `BLEND_CFG` for all render targets
    (`BLEND_ENABLES 0x0F`, `draw.c:1266-1272`);
  - **clear and blend colours** are clamped to 0-1 when set
    (`state.c:157-160`, `:435`); clears the tile buffer cannot do
    (scissored, masked, mid-frame) and `glCopyTex*` on the GPU draw with
    built-in programs (`draw.c`'s built-in image, `clear_mrt_v3dp.h`,
    `copy_tex_v3dp.h`), whose variants serve 8-bit and 16F targets alike
    (Mesa's key does not change for 16F);
  - **textures:** texture and sampler records are cached in the texture and
    reused while its parameters are unchanged (`texture.c:2765-2771`);
    completeness measures the mip chain from level 0 (`complete`,
    `:1152-1170`); 32-bit float and depth textures with linear filters are
    sampled nearest, a GLES2 deviation (`:2846`); ES 3.0 makes such a
    texture incomplete instead, except a depth texture with compare mode on
    (§3.8.13 of the specification);
  - **queries** answer at most 8 values (`state.c:544`), which ES3's
    compressed format list (15) exceeds;
  - **jobs:** renders into framebuffer objects are left running while the
    next job is built (`may_defer`, `job.c:749-760`); no cache clean after
    a job (only invalidation before one, `v3d_invalidate_caches`); no CSD
    code or registers;
  - **CPU and GPU memory:** CPU reads of memory the GPU wrote happen only
    for read-backs (`CachePostDMA`, `display.c`, `texture.c`); blocks are
    aligned to 64 bytes at the start but not padded at the end
    (`v3d_mem_allocvec.c:45`, `:81-98`);
  - **no per-context checks:** `aglGetProcAddress` lives in the client
    library and returns every table entry; an entry has to check the
    context version itself;
  - **the compiler is optional:** `GL_SHADER_COMPILER` is always TRUE, and
    without the compiler `glCompileShader` reports success unchecked
    (`state.c:687`, main plan §7.8).
- **Variants today:** the reader keeps of each variant's key only its
  primitive class, render-target count and point size; the draw picks the
  variants by those, and from the program's `.v3dw` (32-bit samplers) or
  `.v3da` (alpha to coverage) file when such a state is on. With no exact
  match it takes the closest variant and logs it once (main plan §7.8).
  `FORMAT.md`'s "the runtime uses a variant only when its key equals the key
  the draw computes" is the format's intent, not what 1.3 does.
- **`.v3dp` format 1.0** (`v3dp/FORMAT.md`): stages vertex, binning and
  fragment; uniform recipe types are Mesa's enum values (0-46). The reader
  (`ogles3/v3dp.c`) refuses an unknown major version, an unknown stage,
  recipe types it does not implement (`recipe_ok`), uniform blocks other than
  the default one, anything but a vertex and fragment program, and more
  than 64 sections (`:169`, `:193`). It accepts any minor version and skips
  unknown sections. The lookup stops at a file it refuses
  (`program.c:926`): it neither tries the next place nor compiles.
- **Tests:** the dEQP-GLES2 port (`ports/deqp`, package `m7-1`; its must-pass
  list `aosp_mustpass/main/gles2-main.txt`, 17,165 cases, about 2.5 hours on
  the A1200), the A1200 test packages, the corpus, Quake III, glmark2. The
  same CTS has `dEQP-GLES3` and `dEQP-GLES31` (`modules/gles3`,
  `modules/gles31`). Test packages add their `libs` after the system's
  (`Assign LIBS: M7R1:libs ADD`, `tests/a1200/m7-1/Run-M1:64`), so a release
  installed in `LIBS:` wins over a package's library and compiler.

## 3. Shared ground

- **One library, two context versions.** A new context tag,
  `OGLES2_CCT_PISTORM_ES_VERSION` (ULONG; name and values provisional,
  §10), asks for a version as major x 10 + minor: 20 (the default), 30 or
  31. 20 gives a GLES2 context; 30 and 31 give the highest ES 3.x the
  library has, at least the one asked for (a request for 30 gets 3.1 from
  2.2, which ES 3.1's compatibility allows); a version the library lacks
  fails with `OGLES2_CCE_UNSUPPORTED`, any other value with
  `OGLES2_CCE_BAD_TAGS`. A
  GLES2 context behaves as in 1.x, apart from the table's added entries
  (`aglGetProcAddress` returns them; the ES3-only ones refuse with
  `GL_INVALID_OPERATION` there) and 2.0's GLES2 extensions: `GL_VERSION`
  stays "OpenGL ES 2.0 ogles2.library 2.x", and GLSL ES 3.x shaders are
  refused (§1's 1.4 fix). An ES3 context reports "OpenGL ES 3.0
  ogles2.library 2.x" (later 3.1), GLSL "OpenGL ES GLSL ES 3.00" (later
  3.10), `GL_MAJOR_VERSION` and `GL_MINOR_VERSION`, and accepts
  `#version 100`, `300 es` and (stage D) `310 es`. One library keeps one
  driver and one SDK.
- **Old libraries and new programs.** 1.x ignores tags it does not know, so
  a program asking for ES 3 there would get a GLES2 context; what keeps
  ES3 programs off old libraries is `OGLES2Open()`'s dispatch-size check
  (`client/ogles2_open.c:60`): a program linked with the 2.1 SDK's
  `libogles2.a` refuses a library whose table is shorter, 2.0 and 1.x
  among them. A program still checks `aglCreateContext2`'s error code:
  2.0 knows the tag and refuses 30 and 31 (`OGLES2_CCE_UNSUPPORTED`), so
  no program sees a half ES 3.0; only test builds (a build option,
  `make ES3=1`) accept them, from stage A.
- **Share groups** (ES 3.0 appendix D): samplers and sync objects join the
  group's name tables beside textures, buffers, shaders and programs, and
  renderbuffers (`struct OGLES2Share`); vertex array objects, queries,
  transform feedback objects and program pipelines stay per context, as
  framebuffers do now. A context may share only with a context of the same
  version (this library's choice: a GLES2 member would see objects it
  cannot use, such as integer textures or uniform buffers). The versions
  the contexts get are compared (from 2.2, 30 and 31 both give 3.1), so
  the tag is read before the group is joined (`ogles2_share_join`,
  `context.c:79`, comes before the tag loop now), and a mismatch fails
  with `OGLES2_CCE_BAD_TAGS`, as an invalid `OGLES2_CCT_SHARE_WITH` does
  (`context.c:58-62`).
- **The compiler is mandatory in ES 3.0** (dEQP-GLES3 expects
  `GL_SHADER_COMPILER` TRUE, `es3fImplementationLimitTests.cpp:546`). An ES3
  context is still created without `v3dglslc`, so programs that ship their
  binaries run; `glCompileShader` then reports success unchecked, as in 1.x,
  and `ogles2.doc` lists it among the ES3 deviations.
- **Entry points** come from Khronos' `gl.xml` as now: each command gets a
  `command` line in `gen/api.txt` when it is implemented, and
  `gen/gen_ogles2.py --append` adds it to `gen/abi_order.txt` (from which the
  generator writes the dispatch header, `<proto/ogles2.h>`, the table, the
  stubs and `aglGetProcAddress`'s thunks and name table, and from them
  `libogles2.a` and vbcc's `ogles2.lib` are built). A
  `feature GL_ES_VERSION_3_0` line would pull in all its commands at once, and
  the generator refuses to run while any is missing from `abi_order.txt`
  (`resolve_order`, `gen_ogles2.py:141-164`; the host checks run it without
  `--append`): so the `feature` lines come last, when every command of the
  version is in. ES 3.0 has 104 commands, 103 of them new to the table
  (`glDrawRangeElements` is there); ES 3.1 68 more. Appendix A gives each
  one's stage. ES 3.0 names get entries of their own where 1.3 has the
  extension's (`glDrawBuffers` beside `glDrawBuffersEXT`, `glUnmapBuffer`
  beside `glUnmapBufferOES`, `glProgramBinary` beside `glProgramBinaryOES`),
  sharing the code; 2.0's GLES2 extensions add their suffixed names
  (`glBindVertexArrayOES`, `glTexImage3DOES`, ...: 18 entries,
  `glFramebufferTexture3DOES` among them, which ES 3.0 lacks). Each ES3-only
  entry checks the context version first. 1.3's extensions gain what their
  specifications add with ES 3.0 or with the new extensions:
  `OES_draw_elements_base_vertex` adds `glDrawElementsInstancedBaseVertexOES`
  with any instancing (so in 2.0's GLES2 contexts too, with
  `EXT_instanced_arrays`) and `glDrawRangeElementsBaseVertexOES` with ES 3.0
  only.
- **Headers.** `<GLES3/gl3.h>` and `<GLES3/gl31.h>` (MIT),
  `<GLES3/gl3platform.h>` (Apache-2.0, as `gl2platform.h`) and
  `<GLES3/gl3ext.h>` (Khronos' empty placeholder, SGI Free Software License
  B 2.0; it points programs to `<GLES2/gl2ext.h>`) join `include/` (and so
  the SDK: `build_release.sh` copies `include/`); each carries its licence
  in the file. `<proto/ogles2.h>` must work with `<GLES2/gl2.h>` or the
  GLES3 headers included before or after it (the macros against Khronos'
  prototypes: `GL_GLES_PROTOTYPES`; the typedefs both declare), with GCC
  6.5, GCC 16 and vbcc: a probe compiled every way in stage A.
- **Library version 2** for the first release from this work (§1);
  `lib_Version` 2. The ABI version does not change: 1.x programs run on
  2.x. As between 1.x releases, a program linked with a newer
  `libogles2.a` needs at least that library (the dispatch-size check).
- **The compiler** keeps its one Mesa context: it is ES 3.1 already (§2).
  The library decides which GLSL versions a context accepts. What ES3 adds
  to the compiler:
  - **link state** that is not in the sources: transform feedback varyings
    and their buffer mode (ES 3.0 allows them with GLSL ES 1.00 shaders too),
    and `GL_PROGRAM_SEPARABLE` (stage D). It is sent with the link and
    applied before Mesa links (`_mesa_TransformFeedbackVaryings`,
    `_mesa_ProgramParameteri`). The program's hash covers it after the
    shaders and the bindings, written as the bindings' "BIND" pseudo-stage
    is (`FORMAT.md`): stage 0x58464256 ("XFBV") with the text: the buffer
    mode as four lowercase hex digits (`8c8c` interleaved, `8c8d`
    separate) and `\n`, then each varying name and `\n` **in the order
    given** (the order is the buffers' layout; "BIND" is sorted by name,
    this is not); and stage 0x53455041 ("SEPA") with the text `1` for a
    separable program; neither appears without its state. So two
    programs of the same sources with different link state never share a
    file;
  - **the files of ES3 programs** (a shader of `#version 300 es` or `310 es`,
    or ES3 link state) in format 2 (below), with what Appendix B.1 lists;
  - **variants by key** (stage A item 5; compute ones in stage D);
  - **the GLSL limits** of ES 3.0 and 3.1: every `gl_Max*` built-in and every
    limit Mesa's compiler and linker check comes from the context's
    `ctx->Const` (Appendix B.1); the library reports the same values, and
    where its own limit is lower `v3dglslc` lowers `ctx->Const` to it, as it
    does now for draw buffers and texture units. The GLSL ES 1.00 built-ins
    have the same value in both context versions (§2: 48 combined units from
    2.0), so one `ctx->Const` serves every program and a 1.00 program's file
    does not depend on the context that linked it.
  - **Request codes:** new ones (`V3DGLSL_LINK_ES3`, which names the stages
    it sends: vertex, fragment, compute, so one code serves whole,
    separable and compute programs; `V3DGLSL_COMPILE_VARIANT`; ...), as
    `V3DGLSL_LINK_BOUND` did: a field added to
    `struct V3DGLSLRequest` is read only for the codes that send it, so an older
    library's shorter request is never read past its end. The compiler keeps
    every old code (a 1.x library may use a 2.x compiler).
  - **An older compiler** answers a new code with result 3 (bad request), and
    links an ES3 program sent with an old code (by a 1.x library) into a
    format 1.0 file without its ES3 parts. A 2.x library therefore takes
    only a format 2 file for an ES3 program, whoever made it (1.3 made
    1.0 files of such programs, §1), and otherwise reports "the installed
    compiler is too old for OpenGL ES 3" in the program's info log; it
    serves GLES2 programs as 1.3 does (stage A item 5).
  - **A refused file no longer ends the lookup** (`program.c:926`): the
    library tries the next place (`PROGDIR:shaders/`, `PROGDIR:`, the
    cache), and if none has a file it can use, compiles the program into
    the cache, replacing a refused file there.
  - **Which compiler:** the library uses `LIBS:v3dglslc` first and a running
    server whatever its file (`compiler.c:28`, `:237`), so a program's own
    `PROGDIR:libs/v3dglslc` is shadowed by an older installed one
    (`ogles2.doc` says so). From 2.0 `v3dglslc` carries a `$VER:` string;
    `Install-ogles2` (which asks about the library and the compiler
    separately, `:20-53`) compares it with the installed one (the
    `Version` command) and replaces an older `LIBS:v3dglslc` whenever it
    installs the library (done 2026-10-23, §4 item 2).
  - **Caches across compiler changes.** A cached file is used whatever
    compiler made it (main plan, M7): the program's hash covers its sources,
    bindings and link state, nothing of the compiler, and the header's Mesa
    commit is the same for 1.x and 2.x compilers. So the installer of a
    release whose compiler changes existing programs' files clears
    `OGLES2Cache:` (it is only a cache), and test packages clear theirs as
    now. 2.0 is such a release (48 combined units change
    `gl_MaxCombinedTextureImageUnits`; a 1.3-cached file of a shader reading
    it keeps 32, which dEQP-GLES2's `builtin_variable` cases would catch).
    Shipped binaries (`PROGDIR:shaders/`) keep working; only a shader reading
    that built-in sees the old value.
  - The offline compiler writes the same files as the on-target one. Every
    compiler change rebuilds both compilers (host and m68k, byte-identical:
    `tools/v3dglslc/test/compare_v3dp.sh`).
- **The Mesa tree.** Stage A needs a Mesa patch of its own (item 5), which
  must not reach the 1.x compiler, so this work has a separate tree
  (2026-10-22), `~/mesa-build-gles3/mesa`, installed into
  `~/mesa-install-gles3`: the same Mesa commit with the same changes,
  configured afresh (a copy would not do: `build.ninja` holds absolute paths
  into the tree it was made in). The scripts take the tree from `MESA` and
  the prefix from `MESA_INSTALL`, which `local.env` sets; unset, they mean
  `~/mesa-build/mesa` and `~/mesa-install` as before: `build_mesa.sh`
  (which checks out a tree already there instead of cloning it),
  `apply_mesa_patches.sh`, `build_host.sh`, `replay.py` (and with it
  `build_m68k.sh`), `test/compare_v3d.sh`, the Makefile's host checks and
  `build_release.sh`. The compiler's Mesa changes, patches 0001-0014 of
  `tools/v3dglslc/patches/`, are applied by
  `dev/host-setup/apply_mesa_patches.sh` (added 2026-10-21: before it no
  script applied them, and `~/mesa-build/mesa` held them as uncommitted
  edits; on a clean checkout of the pinned commit it gives that tree's
  changes exactly), on WSL1 with `patch_drmshim.sh`'s `memfd_create`
  fallback as well (that script still names `~/mesa-build/mesa`); stage A's
  own patch is 0015 (2026-10-22, `v3d_compile_variant`, item 5), in this
  work's tree only (§1, "Working on it": the trap). A new machine: `. ./local.env`, `build_mesa.sh`,
  `apply_mesa_patches.sh`, `ninja -C $MESA/build install`.
- **`.v3dp` format 2 for ES 3.x programs.**
  - **Why a major version:** a 1.x reader skips unknown sections and accepts
    any minor version, so an ES3 program's file read by 1.x would draw
    wrongly instead of failing (an ES3 program on 1.x gets a GLES2 context
    and looks for its binaries as usual). ES3 programs' files therefore
    carry major version 2, which 1.x refuses at the header ("unknown format
    major version"). GLES2 programs' files stay 1.0, readable by 1.x; the
    reader's new recipe types (Mesa's 0-46) are not a format change. A GLES2
    context refuses a format 2 file from `glProgramBinary`.
  - **Provisional until 2.1:** release 2.0 writes no format 2 file (it has no
    ES3 contexts, and GLES2 programs have no ES3 link state), so the format is
    frozen at 2.1, the first release that writes it. Until then the `gles3`
    builds write major version 0x8002, which released readers refuse; a merge
    that renumbers sections or stage values only invalidates such test files.
  - **Must-understand features:** format 2 files carry, in the `PROGRAM`
    section, a word of feature bits a reader must know (transform feedback,
    uniform and storage blocks, compute, separable programs, explicit
    locations, ...); a reader refuses a file with a bit it does not know. So a
    2.1 library refuses a file an ES 3.1 program got from 2.2 (from
    `glProgramBinary`, or a cache after a downgrade) instead of misreading it,
    and later additions that older readers may skip go in new sections and
    minor versions, as in 1.x.
  - **Contents** (Appendix B.1 gives where each comes from in Mesa): uniform
    blocks and storage blocks with their members and initial bindings, and for
    each stage the map from its block numbers (`QUNIFORM_UBO_ADDR`'s unit
    minus 1) to the program's blocks; each stage's storage block count (an
    atomic counter buffer is the stage's storage slot `num_ssbos + binding`);
    atomic counter buffers; explicit uniform locations and `layout(binding)`
    values (stage D); fragment outputs and their locations; transform feedback
    varyings, buffer strides and Mesa's transform feedback specs (stage C);
    every program's interface: the `GL_PROGRAM_INPUT` and `GL_PROGRAM_OUTPUT`
    entries of Mesa's `ProgramResourceList`, built-ins included (dEQP-GLES31
    expects `gl_VertexID`, `gl_FragCoord`, `gl_Position`, `gl_FragDepth`,
    `gl_NumWorkGroups`, `es31fProgramInterfaceDefinitionUtil.cpp:1400-1426`),
    with name, type, array size, precision, location, interpolation and the
    stages that reference them, written from stage A so that 2.1's files serve
    2.2's `glGetProgramResource*` and pipeline matching; compute programs
    (stage value 5, Mesa's `MESA_SHADER_COMPUTE`, with local size and shared
    memory size; named apart from `OGLES2_VARIANT_CS`, which is the coordinate
    shader, 1); and in `ATTRIBUTES` integer attribute types (which 1.x would
    read as float) and which inputs have a location of their own
    (`layout(location)`: bit 30 of the location word, from Mesa's
    `explicit_location`, `shader_types.h:1191`). In 1.0 the location is
    informational (`FORMAT.md:145`) and the library numbers inputs itself,
    bindings first (`program.c:1060`); an explicit location is kept, and
    `glBindAttribLocation` cannot move it. Stage values 2 and 3 are reserved
    for geometry shaders' binning and render variants (§10). Programs of one
    stage are allowed (separable programs, compute).
  - **More sections:** the 2.x reader takes up to 256 sections, allocated
    rather than on the stack (1.x: 64); a `.v3dx` file (stage A) that would
    exceed that drops its oldest variants.
  - `FORMAT.md` records format 2 (major version 2, minor 0) before stage A
    writes its first file.
- **Tests:**
  - each stage brings its ogles2 tests and its dEQP groups;
  - the dEQP port (`ports/deqp`, Appendix B.5) creates ES3 contexts with the
    tag (stage A) and builds `deqp-gles3` (stage B) and `deqp-gles31` (stage
    D), their must-pass lists split by group as with GLES2. The lists that
    hold on any platform are `main` (a 256x256 RGBA8 default framebuffer
    with depth and stencil) and `multisample` (the same with 4 samples,
    `rgba8888d24s8ms4`): `gles3-multisample.txt` (4,635 cases) and
    `gles31-multisample.txt` (239) beside `gles3-main.txt` and
    `gles31-main.txt` (`aosp_mustpass/main/mustpass.xml`; the rotation and
    565 lists are Android's);
  - **the lists are long:** dEQP-GLES3's main must-pass list has 44,768
    cases (21,239 in
    `shaders`), 2.6 times GLES2's: at GLES2's rate about 6.5 hours, more if
    its shaders compile more slowly on the Amiga. dEQP-GLES31's has 37,802, of
    which about 16,000 test ES 3.2's extensions (`copy_image` alone 12,395;
    `tessellation`, `geometry_shading`, `texture.border_clamp`,
    `texture.texture_buffer`, 1,121 of `debug`'s 1,617 ...) and report "not
    supported" here, quickly; `debug`'s other 496
    (`negative_coverage.get_error`) test ES 3.1's errors without
    `KHR_debug` (`es31fDebugTests.cpp:850-861`) and run (stage D item 6);
  - **`amictld`'s large-reply stall** (main plan §13, postponed) is fixed
    before stage B's first GLES3 runs;
  - **nothing of ogles2 in the test A1200's `LIBS:`** while packages run (the
    station's rule, `CLAUDE.md`: check `List LIBS:ogles2#? LIBS:v3dglslc`
    before tests, since a package's `libs` are added after the system's, §2),
    so the regression packages run unchanged; packages of this work also put
    their `libs` first (`Assign LIBS: <package>:libs SYS:Libs`, the old
    assignment restored afterwards; never a bare `Assign LIBS:`, which
    removes the assign, `CONTRIBUTING.md`) and flush the library first
    (`Avail FLUSH`);
  - the GLES2 regression set runs unchanged at each stage's end, as at 1.3's
    release: dEQP-GLES2 (`m7-1`, 17,165 cases), `m5-1`, the corpus `m2-5`,
    `m6-6`, `m6-8`, `m6-10`, SDL `m6-3`/`m6-4`, glmark2 `m6-7`, `m7-2`,
    `m7-3`, `m7-4`, Quake III `m6-5`, the examples, and gl4es `m6-1` and
    Quake III through gl4es `m6-2` (gl4es compiles its shaders at run time,
    so stage A's variant path meets it first, and it looks for three of
    2.0's extensions);
  - **speed:** Quake III's timedemo (80.4 fps at 1.3) and glmark2's score
    (242) are measured at each stage's end against 1.x on the same day; a
    GLES2 program may get at most 2% slower from ES3 state checks (the 68k
    CPU is the limit).
- **Docs:** `ogles2.doc` gains the new extensions (`--background--`
  EXTENSIONS and LIMITS), an ES3 section with its deviations
  (`--deviations--`), the tag (`aglCreateContext2`); `GettingStarted.txt` an
  ES3 chapter, `docs/SDL.md` ES3 contexts from SDL (2.1), the SDK the ES3
  headers, the main plan's Appendix B.3 the new extensions.

## 4. Stage A: GLSL ES 3.00 and draw-time variants (3-4 weeks)

The base everything else stands on.

1. **ES3 contexts in the library** (behind the tag, test builds only until
   2.1, §3): a version field in `struct OGLES2Context`, the tag in
   `known_tag`, version strings, the limits ES 3.0 raises (`GL_MAX_*`, §2)
   and its new queries (`GL_MAJOR_VERSION`, `GL_MINOR_VERSION`,
   `GL_NUM_EXTENSIONS`, `GL_MAX_ELEMENT_INDEX` 2^24 - 1,
   `GL_MAX_ELEMENTS_VERTICES` and `_INDICES`, `GL_MAX_SERVER_WAIT_TIMEOUT`,
   `GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT` 256, ...; all of ES 3.0's state
   tables in the end, which dEQP-GLES3's `state_query` checks), queries of
   more than 8 values and of 64-bit ones (`state.c`), `glGetStringi`,
   `glGetInteger64v`. 48 combined texture units in every context (§2). The
   extensions per context version: one table of names with a version mask
   builds both `GL_EXTENSIONS` and the `glGetStringi` list (today one
   string, `context.c:311-322`; dEQP-GLES3 compares the two,
   `es3fImplementationLimitTests.cpp:463-494`). ES3 contexts list every
   extension GLES2 contexts have (1.3's 33, then 2.0's), as Mesa does, and
   the ES3-only ones as they land (`EXT_color_buffer_float`, stage B item
   10); each must work there, which settles some of dEQP-GLES3's choices:
   with `EXT_color_buffer_half_float` listed, RGB16F renderbuffers and
   textures are colour-renderable (stored as RGBA16F;
   `es3fNegativeBufferApiTests.cpp:1116-1121`, `es3fFboTestCase.cpp:230-236`),
   and (dEQP-GLES3 draws `EXT_draw_buffers`'
   GLSL ES 1.00 shaders into two targets,
   `es3fShaderFragDataTests.cpp:242-250`; `ARB_texture_rectangle`'s sampler
   compiles in `#version 300 es` shaders with its `#extension`, tested
   2026-10-19). The share groups' version check (§3). The headers' probe
   (§3).
   **Done (2026-10-22; on the A1200 the same day, run `ogles2-m8-1`):**
   `OGLES2_CCT_PISTORM_ES_VERSION` (`OGLES2_CCT_PISTORM_MIN + 6`), 30 only
   in `make ES3=1` builds (`OGLES2_ES_MAX`), 31 refused until stage D;
   `ctx->es_version`; ES3-only entries refuse in GLES2 contexts through
   `ogles2_es3_entry`; the version strings from `OGLES2_LIB_VERSION` and
   `_REVISION`; one extension table with a version mask (`context.c`)
   behind `GL_EXTENSIONS`, `GL_NUM_EXTENSIONS` and `glGetStringi`;
   `glGetInteger64v`; queries of up to 16 values; ES 3.0's limits in ES3
   contexts (`state.c`'s `es3_limits`); 48 combined texture units in every
   context (`OGLES2_MAX_TEXTURE_UNITS`, and `v3dglslc` sets the same); the
   share groups' version check; `include/GLES3/` (`gl3.h`, `gl31.h`,
   `gl3platform.h` from the registry as of 2026-08-03, the same as our
   `gl2.h`). Found on the way: Khronos no longer publishes `gl3ext.h` (its
   URL answers 404; ES3 extensions are in `gl2ext.h`), so the SDK's is a
   placeholder of ours that includes `<GLES2/gl2ext.h>`; and the probe
   (`make es3-header-probe`, five orders, GCC 6.5, GCC 16 and vbcc) found
   that vbcc refuses a program that includes `<GLES2/gl2.h>` before
   `<proto/ogles2.h>` and `<GLES3/gl3.h>` after it (Khronos' prototypes
   come back under the wrappers' names), so `<proto/ogles2.h>` now ends by
   setting `GL_GLES_PROTOTYPES` to 0; vbcc's warnings about typedefs
   repeated inside Khronos' own headers (`gl2ext.h`'s
   `GL_MESA_sampler_objects`) are accepted. **The limits:** `v3dglslc -L`
   prints every ES 3.0 and 3.1 limit as its Mesa context answers it, and
   `m8_es3 LIMITS` the library's in the same format; the two lists are
   identical (42 lines up to ES 3.0). `v3dglslc` sets the limits that are
   the library's own besides those of §3 (`GL_MAX_ELEMENT_INDEX` 2^24 - 1,
   `GL_MAX_SERVER_WAIT_TIMEOUT` 0, `GL_MAX_TEXTURE_LOD_BIAS` 15, where Mesa
   now offers 16), so the lists stay comparable; Mesa's others stand (15
   uniform blocks a stage, 108 uniform buffer bindings, 69 combined
   blocks). `m8_es3` (12 checks with a release build, 23 with an ES3
   build) passes under vamos and on the A1200 (`tests/a1200/results/ogles2-m8-1-20261022-210505`: 14 of 14 with the
   release build, 28 of 28 with the ES3 build, the limits read there
   identical to `v3dglslc -L`, the smoke test as before); the library was
   243,024 bytes then (+2,712).
   "All of ES 3.0's state tables" grow with the features that own the
   state (stages B and C).
2. **GLSL ES 3.00 programs through the compiler:** the version check per
   context (`glCompileShader`), the new request codes, ES3 link state and
   its hash (tested on the host, `tools/v3dglslc/test/`: the library sends
   transform feedback varyings from stage C, the separable flag from stage
   D), the format 2 writer (`v3dp/v3dp_writer.c`; Appendix B.1),
   key-state draws that bind every sampler type (also `sampler3D`, which
   2.0's `OES_texture_3D` brings to GLES2 programs) and draw into targets
   of the fragment outputs' types (Appendix B.1), the offline compiler's
   output for ES3 programs, 48 combined texture units, a `$VER:` string.
   The front end needs nothing: `in`/`out`, `layout(location)`, integer and
   unsigned types, non-square matrices, `texelFetch`, `textureSize`,
   `textureLod`, switch, bit operations, array constructors, `flat`,
   `centroid` and `invariant` already compile (§2).
   **Done so far (2026-10-22, on the host):** format 2 in `v3dp/FORMAT.md`
   (provisional, major 0x8002) and in the writer: `PROGRAM`'s feature word,
   `UNIFORMS`' block fields, `ATTRIBUTES`' explicit-location bit,
   `UNIFORM_BLOCKS` with each stage's map, `INTERFACE`; the `.v3dx` layout
   (`VARIANT_OF`) is specified for item 5. The writer refuses storage blocks,
   atomic counters and images until stage D. `v3dp_dump.py` decodes format
   2. The key-state draws of GLSL ES 3.x programs: a zeroed 64 KB buffer at
   every binding the uniform blocks name (Mesa asserted in `u_upload_alloc`
   without one), integer inputs through `glVertexAttribIPointer`, every
   column of non-square matrices, and one target whose colour attachments
   match the outputs' locations and types (RGBA8, RGBA8I, RGBA8UI) instead
   of 1.3's two- to four-target RGBA8 draws, which gave a `uvec4` output
   nine variants no draw uses. Seen in the test program (`es3.vert`,
   `es3.frag`): Mesa gives the vertex stage the fragment-only block too
   (its map has all three), so the map is what the state tracker binds, not
   what each shader declares. GLES2 programs' files are byte for byte what
   the compiler wrote before these changes (8 of 8). Every sampler type in
   the key-state draws: the three of GLSL ES 1.00 keep their textures, the
   others (3D, 2D array, the three shadow ones, integer and unsigned) get
   1x1 textures of their kind, made when first bound (`more_samplers`):
   RGBA8, DEPTH_COMPONENT16 compared, RGBA8I, RGBA8UI, and for the 32-bit
   variants RGBA32F, DEPTH_COMPONENT32F, RGBA32I, RGBA32UI. Seen in the
   test program (`es3tex.vert`, `es3tex.frag`): depth textures return 32
   bits even at 16 bits of depth, so shadow samplers have their
   `sampler_is_32b` bit in the plain variants too; 8-bit integer ones
   return 16. The offline compiler writes format 2 for ES3 programs as it
   is (`v3dglslc -o`), and `compare_v3dp.sh` checks the m68k compiler's
   ES3 files against the host's. The version check per context
   (`glCompileShader`'s `glsl_version`, the library's own reading of the
   `#version` line after whitespace and comments, before any record or
   compiler: `300 es` refused in GLES2 contexts, `310 es` until stage D,
   with the reason in the info log; `m8_es3` checks both). **The request
   codes wait for stage C (decided 2026-10-22):** the writer chooses the
   format itself (a GLSL ES 3.x program gets format 2 whatever request
   asked for it), so a 2.x compiler answers `V3DGLSL_LINK` with a format 2
   file, and a 1.x compiler's 1.0 file of an ES3 program is refused by the
   library ("a GLSL ES 3.x program in a format 1.0 file (made by an older
   compiler)"), which is the "compiler too old" answer this item asked
   for. `V3DGLSL_LINK_ES3` comes when there is ES3 link state to send
   (stage C's transform feedback varyings, stage D's separable flag), and
   `V3DGLSL_COMPILE_VARIANT` with item 5. **The `$VER:` string done
   (2026-10-23, on the A1200):** `v3dglslc` carries `$VER: v3dglslc
   <version>.<revision> (<date>) PiStorm V3D 4.2`, the library's
   (`OGLES2_LIB_VERSION`, `_REVISION`, `_DATE` in `ogles3_internal.h`, which
   `build_m68k.sh` and `build_host.sh` read and pass as `V3DGLSLC_VER`),
   in the data hunk beside the stamp (still in the file's last 64 KB, which
   `ogles2_compiler_id` reads). `Install-ogles2`, after installing the
   library, replaces a `LIBS:v3dglslc` older than it or without a version
   string (`Version ... 1 3 FILE` answers 5 and 20) without asking, and
   then skips the compiler question; every copy is checked with `Version`
   afterwards, because AmigaDOS' `Copy` answers 0 when it copied nothing
   (found on the A1200: "object is in use", "protected from deletion").
   `build_release.sh` checks that the shipped compiler's `$VER:` and every
   `Version` line of the installer carry the library's numbers. Tested on
   the A1200 against a scratch drawer standing for `LIBS:`: a 1.x compiler
   replaced, the same version kept, none installed by the compiler step, a
   protected one refused with rc 20. Item 2 is done.
3. **The reader and the draw:** format 2 (§3) and the lookup that goes on past
   a refused file; the recipe types GLSL ES 3.00 brings (Mesa's
   `QUNIFORM_TEXTURE_WIDTH`, `_HEIGHT`, `_DEPTH` and `_ARRAY_SIZE` for
   `textureSize`: the base level's size, which the shader minifies for the lod
   itself, and the layer count, `drv/v3d_uniforms.c:58-80`;
   `QUNIFORM_GET_UBO_SIZE`, whose data is the stage's plain block index *i*,
   where `QUNIFORM_UBO_ADDR`'s unit is *i* + 1, `:341-349`; ...; 1.3
   implements 0-7, 16, 26, 27, 31, 32, 42-46); unsigned uniforms
   (`glUniform*ui`, `glGetUniformuiv`) and non-square matrix uniforms
   (`glUniformMatrix2x3fv`, ...: `type_shape` in `program.c` learns them),
   with `transpose` allowed in ES3 contexts; non-square matrix attributes
   (`mat2x3` ... `mat4x3`: their columns, as the writer already stores every
   matrix's column mask, `v3dp_writer.c:473-489`); every sampler type of GLSL
   ES 3.00 as a uniform (`type_shape` and `ogles2_sampler_kind`,
   `ogles3_internal.h:654`, know 2D, cube and rectangle samplers only, and
   take the rest for 2D): until stage B item 8 brings their textures, 3D,
   array, shadow and integer samplers read the incomplete texture's (0, 0, 0,
   1); the draw's side of integer samplers (the TMU's integer return; 32 bits
   for 32-bit formats, `sampler_is_32b`) and of uniform blocks
   (`QUNIFORM_UBO_ADDR` for blocks other than the default one, through the
   stage's block map; a block with no buffer reads a zeroed block of the
   library's until stage B item 6 binds buffers); explicit locations of vertex
   inputs (§3) and fragment outputs (`glGetFragDataLocation`).
   **Done (2026-10-22; on the A1200 the same day):** the reader takes
   majors 2 and 0x8002, refuses unknown feature bits, takes up to 256
   sections (an allocated index), and reads `UNIFORMS`' block fields,
   `ATTRIBUTES`' explicit locations, `UNIFORM_BLOCKS` (into
   `OGLES2Image`'s `ublocks` and each stage's map) and `INTERFACE`; a
   variant may read `QUNIFORM_UBO_ADDR` units its stage's map names; the
   recipe types 10-13 and 21. The lookup goes on past a refused file, and
   the compiler then replaces the cache's; an ES3 program takes only a
   format 2 file; `glProgramBinaryOES` refuses format 2 in a GLES2 context.
   `glUniform*ui`, `glGetUniformuiv`, the six non-square
   `glUniformMatrix*fv`, `transpose` in ES3 contexts (GLES2 contexts still
   refuse it), every GLSL ES 3.00 sampler type as a sampler uniform; the
   new ones read the fallback texture (`OGLES2_TEX_NONE`) until stage B.
   Uniform blocks read a zeroed 64 KB block of the context's
   (`ubo_copies`); `textureSize` from the base level (Mesa's
   `get_texture_size`). Explicit attribute locations come before
   `glBindAttribLocation`'s. 18 more dispatch entries (182). **Trap:** the
   built-in image's structures are initialised by position
   (`program.c`), so new fields of `OGLES2Variant`, `OGLES2Image`,
   `OGLES2ImageAttrib` and `OGLES2ImageUniform` go at their ends, with
   explicit values there (an attribute's `location` 0xff, a uniform's
   `block` -1). Tests: `m8_es3` links the ES3 test programs from their
   files and checks the uniforms (42 checks); the new `m8_draw` draws
   GLSL ES 3.00 programs into a bitmap (`tests/a1200/results/
   ogles2-m8-1-20261022-212632`: 5 of 5, the flat varying, a block read as
   zeros, `textureSize` at two base levels); the GLES2 drawing tests as at
   1.3 (`ogles2-m7-4-20261022-212706`: 23, 44, 33 and 29 of the same).
   The library is 251,840 bytes (+11.5 KB on 1.3.1). Left for stage B:
   the integer samplers' textures.
4. **`flat` and `centroid` varyings, `gl_VertexID`:** the `FLAT_SHADE_FLAGS`
   and `CENTROID_FLAGS` packets from the fragment variant's flags, as Mesa's
   `emit_varying_flags` does (Appendix B.3), instead of the "zero all"
   packets alone. 1.3 already sets the shader record's vertex and instance
   ID flags, but its draws number the vertices from 0 (§2). For a vertex
   shader that reads `gl_VertexID` (prog data's `uses_vid`), a draw passes
   its real first vertex (`VERTEX_ARRAY_PRIMS`'s first index) and its
   indices unrebased, with each attribute's address moved back by that
   first vertex, or the lowest index, times its stride, so the copies stay
   as small as now; where that address would leave GPU-reachable memory
   (wrap past 0, or fall below what `gpu_reachable` accepts) the copy
   starts at element 0 instead. The hardware gives the shader the vertex's
   index from the VPM (`nir_to_vir.c:2409-2421`, `:3719-3721`), and Mesa
   draws with the real first vertex and the indices as given and passes
   conformance, so that index includes them. `gl_InstanceID` is 0 until
   stage B's instanced draws.
   **The flags done (2026-10-22, on the A1200):** `emit_state` sends the
   fragment shader's flat, no-perspective and centroid flags when the
   fragment variant changes (`varying_flags`, Mesa's
   `emit_varying_flags`), and a "zero all" packet only where an earlier
   shader of the pass set a kind, so GLES2 programs send nothing new
   (`m8_draw`'s flat triangle). **`gl_VertexID` done (2026-10-22, on the
   A1200):** a draw whose binning or vertex shader reads it numbers from
   `first` (`VERTEX_ARRAY_PRIMS`' first index; the indices as given plus
   the base vertex, written as `index - min + first`), each array's
   address moved back by `first` elements, a copy from element 0 where
   that address would leave the memory the GPU reaches; indices that
   outgrow 8 or 16 bits so are written as 32-bit ones. Other draws are as
   before. `m8_draw` (`tests/a1200/results/ogles2-m8-1-20261022-222729`, 9
   of 9): `glDrawArrays` from vertex 3, indices as given, a base vertex, and
   8-bit indices with base vertex 297; the covering triangle lies only at
   the vertices each draw names, so a wrong address would draw nothing. The
   GLES2 drawing tests as before (`ogles2-m7-4-20261022-222739`).
5. **Draw-time variants by key.** The two special files (`.v3dw`, `.v3da`)
   become one general path, which ES3's states need (integer and float
   render targets, sRGB, multisampled framebuffer objects, transform
   feedback, integer samplers):
   - the reader keeps each variant's whole key;
   - the library computes per draw the key fields these states change, as
     Mesa's `v3d_update_compiled_fs` and `_vs` do (Appendix B.1 lists each
     field's source): `software_blend` (set when any bound colour target
     cannot be blended in the tile buffer, internal types other than 8 and
     16F, **even with blending off**), with it `color_fmt[i]` (format and
     swizzle) and `blend[i]` for every target; `f32_color_rb`, `norm_16`,
     `snorm`; `sampler_is_32b`; `msaa`, `sample_alpha_to_coverage`,
     `sample_alpha_to_one` (always 0: GLES has no alpha-to-one),
     `ignore_sample_mask`; `can_earlyz_with_discard`, always 0 (what
     `v3dglslc`'s default draws give, with the depth test and depth writes on,
     `v3dglslc.c:166`; Mesa sets it only without depth or stencil writes and
     without an active occlusion query, `v3d_program.c:687-691`, and a variant
     with it set would count wrong samples during a query); the vertex
     shader's used outputs (from the fragment variant chosen; for the binning
     variant, the transform feedback varyings from the file, none without
     them); and `logicop_func`, always `PIPE_LOGICOP_COPY` (12; GLES has no
     logic op, and 0 would be CLEAR, which makes the shader write zeros). It
     matches them (`sampler_is_32b` matches when the variant's bits include
     the draw's: a 32-bit return reads 8-bit textures correctly too, which is
     why 1.3's `.v3dw` variants serve any mix); `msaa` and
     `ignore_sample_mask` only when the draw has alpha to coverage or
     `software_blend` (below ES 3.2 they change the code only there: the
     shader's per-sample tile-buffer reads, `nir_to_vir.c:2713-2716`, and
     alpha to coverage; the sample-mask output and interpolation at a sample
     are ES 3.2's), so the variants 1.3 compiled without MSAA (`msaa` 0,
     `ignore_sample_mask` 1) keep serving a multisampled default
     framebuffer, as now (`draw.c:1483`); the other fields keep 1.x's
     matching, so **a GLES2 draw that finds its variant in 1.3 finds the same
     one** (checked in stage A: Quake III from a fresh install compiles
     nothing, with 4x MSAA and without, and the release examples draw from
     `PROGDIR:shaders/` alone).
     The computed keys are checked against the keys `v3dglslc` stores for the
     same states (a host test);
   - on a miss it sends the program's sources (and bindings, and any ES3
     link state), the stage and the key to the compiler
     (`V3DGLSL_COMPILE_VARIANT`). The compiler links the program, draws once
     to get the driver's uncompiled shaders, and compiles that key directly
     through a Mesa patch: an exported wrapper of `v3d_get_compiled_shader`,
     which is `static` now (Appendix B.1). The variant goes to the program's
     **variant file in the cache**, `<hash>.v3dx`, which the compiler
     rewrites with each new variant: it reads the cache's file, adds the
     variant and writes a temporary file it then renames (the writer keeps
     at most 64 variants now, `v3dp_writer.c:132`; a `.v3dx` holds up to 256
     sections). Its header counts sections and holds the CRC; its format
     version is the program's file's (0x8002 for an ES3 program until 2.1,
     §3). A variant's uniform recipes index the program's constant buffer
     as its link laid it out (`FORMAT.md:171-172`), so a `.v3dx` records
     the CRC of the program sections it was compiled with (`STAGE_PARAMS`,
     `UNIFORMS`, `ATTRIBUTES`): the library takes variants only from a
     `.v3dx` whose CRC is that of the `.v3dp` it loaded, sends that CRC
     with the request, and the compiler, which links the same sources,
     answers a mismatch (another compiler made the `.v3dp`) with no variant,
     so the draw goes on as without a compiler (below). Not into the
     program's `.v3dp`: that one may be shipped in `PROGDIR:shaders/`,
     read-only, and is found before the cache. The library reads
     `<hash>.v3dx` from the three places it looks for a `.v3dw` now
     (`PROGDIR:shaders/`, `PROGDIR:`, the cache), all of them: the first two
     hold a program's shipped variants, the cache the ones compiled here;
   - the library keeps a linked program's sources, bindings and ES3 link
     state for this (1.3 keeps the sources, `program.c:1172-1173`); a
     program restored by `glProgramBinary` has none of them, so its missing
     variants follow the rule below;
   - the draw waits for the compile once (about 0.1 s, as a `.v3da`; longer
     for a large program), later starts load it;
   - **without a compiler, or with one too old, or without the sources,** the
     draw uses the closest variant and logs it once per program, as 1.x
     does (main plan §7.8), except where the closest variant cannot be right
     (a render target of another kind: integer against float; transform
     feedback outputs missing): that draw is skipped and logged
     (`draw: no variant for program <hash> and no compiler for it`).
     Programs that need such states ship their `.v3dx`;
   - **Done so far (2026-10-22, on the host), in four steps of which two
     are in:** (1) the reader keeps every variant's whole key as the file
     has it (`OGLES2Variant`'s `key`: 88 bytes vertex and binning, 296
     fragment), so the library can compute a draw's key in the same layout
     and compare bytes; (2) Mesa patch 0015 (`v3d_compile_variant`, at the
     end of `v3d_program.c`: the shader the last draw bound, compiled for
     exactly the key given), `v3dp_key_parse` (the inverse of the writer's
     key fields), the `.v3dx` writer (`v3dp_write_variants`: the existing
     file's variants of the same program and layout kept, new ones added,
     the oldest dropped past 253, written to a temporary file and renamed),
     and `v3dglslc -x KEYS` to compile given keys from the command line.
     `tools/v3dglslc/test/variant_roundtrip.py`: every variant of every
     test program, compiled again from its key alone, comes out byte for
     byte (`mrt`'s 14 included), so the file's key fields are all of Mesa's
     key; the `.v3dx`'s `VARIANT_OF` is the `.v3dp`'s layout CRC, and a
     second run adds nothing. (3) and (4), for OpenGL ES 3 programs
     (format 2 images), done 2026-10-22 on the A1200: the draw builds the
     key it needs from the closest variant's (1.x's choice) with the fields
     stage A's states give (primitive class, `cbufs` from the draw buffers,
     no software blending, every target's format and blend 0,
     `f32_color_rb`, `norm_16`, `snorm` 0, the logic op COPY; a .v3dw's or
     .v3da's 32-bit samplers and alpha to coverage as their image has
     them), takes a fragment variant of that key from the program's file or
     its `.v3dx` images (shipped in `PROGDIR:shaders/` or `PROGDIR:`, the
     cache's), else has it compiled (`V3DGLSL_COMPILE_VARIANT`: sources,
     bindings, the keys, the program file's layout CRC, which the compiler
     checks), then the vertex variant whose used outputs are that fragment
     variant's input slots the same way (`es3_variants`, `draw.c`). A
     `.v3dx` is taken only when its hash, `VARIANT_OF` and uniform blocks
     are the program's (`try_x`); a newer cache `.v3dx` keeps the older
     image chained (programs may hold its variants). Without a compiler,
     or with one too old, the closest variant is used and logged once.
     `m8_draw`'s `es3out` (two outputs, one `uvec4`, precompiled for a
     float and an unsigned target) drawn into RGBA8: with the compiler its
     fragment variant is compiled at the first draw (180 ms on the A1200),
     without it read from the cache's `.v3dx`
     (`tests/a1200/results/ogles2-m8-1-20261022-232345`, 10 of 10 both
     ways); the GLES2 drawing tests as before
     (`ogles2-m7-4-20261022-232417`). **Decided:** GLES2 programs keep 1.x's
     choice in stage A (so the same variants as in 1.3, trivially): their
     key fields change with no state stage A brings; they join the key path
     when stage B's float, integer and sRGB targets reach GLES2 contexts.
     **The rest done (2026-10-23, on the A1200):** an ES3 program's keys
     carry the draw's 32-bit samplers (Mesa's `sampler_is_32b`, a bit per
     texture index whose bound texture returns 32 bits, both stages; a
     variant matches when its bits include the draw's) and alpha to coverage
     (`msaa` and `sample_alpha_to_coverage` set, `ignore_sample_mask` clear,
     as Mesa's multisampled job), so it never asks for a `.v3dw` or `.v3da`
     (`V3DGLSL_LINK32`, `_A2C`); shipped or cached ones are still looked in
     (`ogles2_image_wide_file`, `_a2c_file`), GLES2 programs keep 1.x's
     path. A missing fragment variant comes with its vertex variant in one
     request: the vertex key's stage word carries
     `V3DGLSL_KEY_OUTPUTS_FROM_FS` (0x100, FORMAT.md), and the compiler
     takes its used outputs from the fragment variant it compiled just
     before (`v3dp_last_fs_inputs`, from the capture hook: no Mesa change);
     the program's last choice is kept by the sampler bits and alpha to
     coverage too (`var_bits`, `var_a2c`). The keys are computed and matched
     in `ogles3/variant_key.c`, which the host test
     `make variant-key-test` (`tools/variant_key_test`) checks against
     Mesa's own keys in the host compiler's `.v3dp`, `.v3dw` and `.v3da`
     (`v3dglslc -a`, new) of 15 test programs: every key computed from its
     own state is Mesa's byte for byte, the `.v3da`'s and `.v3dw`'s follow
     from the plain ones, the vertex keys from the fragment variants' inputs
     (486 checks; the keys of integer targets wait for stage B).
     `variant_roundtrip.py` checks the one-request path: every fragment
     variant with its vertex variant, the latter's outputs wiped, gives both
     byte for byte. `m8_draw` (17 checks; `tests/a1200/results/
     ogles2-m8-1-20261023-143820`): a float texture through the shipped
     `.v3dw`, alpha to coverage in a 4x MSAA context compiled by key (one
     request, 100 ms), both together, then all of it without the compiler
     from the cache and from `.v3dx` files shipped in `PROGDIR:`. Left for
     stage B: skipping a draw whose closest variant cannot be right
     (integer targets).
   - existing `.v3dw` and `.v3da` files stay readable. With a compiler that
     knows `V3DGLSL_COMPILE_VARIANT` the library asks for no new ones; with
     an older one it asks for them as 1.3 does (`V3DGLSL_LINK32`,
     `V3DGLSL_LINK_A2C`), so a 2.x library with a 1.x compiler serves GLES2
     programs exactly as 1.3 does. The compiler keeps both codes.
6. **The dEQP port** creates an ES3 context (Appendix B.5: the platform's
   API check, the tag's 30, `glw::initES30`).
   **Done (2026-10-23, on the A1200):** the platform takes ES 2.0 and 3.0,
   passes the tag's 20 or 30, refuses 3.0 as not supported when the library
   answers `OGLES2_CCE_UNSUPPORTED` (a release build) or gives a context
   whose `GL_VERSION` is not "OpenGL ES 3.0" (a library before 2.0 ignores
   the tag), and loads `glw::initES30`. `ports/deqp/build.sh` builds
   dEQP-GLES3 with `MODULE=gles3` into `$B/deqp-gles3` (its own copy of the
   sources; `modules/gles3` without `tgl45es3*`, `data/gles3`, the
   GraphicsFuzz cases; the patches of `modules/gles2` moved to
   `patches/gles2/`), `caselists.sh` splits `gles3-main.txt` with
   `MODULE=gles3`, `run_groups.py` takes `--package=m8-2`; package `m8-2`
   (Appendix B.5) is `m7-1`'s for dEQP-GLES3 with the ES3 sync build.
   **Found on the A1200:** the first run hit SmartCrash in its first case:
   `aglGetProcAddress` answers 0 for the 88 ES 3.0 functions the library
   lacks (the list the run's `.txt` prints: VAOs, samplers, queries, sync,
   transform feedback, 3D textures, `glDrawBuffers`, `glReadBuffer`,
   `glBlitFramebuffer`, `glClearBuffer*`, `glMapBufferRange`, the uniform
   block queries, `glVertexAttribI*`, instancing, ...), and `glu::resetState`
   calls many of them after every case. In ES 3.0 contexts the platform now
   gives each a stub that does nothing, returns 0 and names it once (a throw
   would end the run: an exception in a case's deinit terminates dEQP); ES
   2.0 contexts keep null pointers (which `patches/gles2/0004` tested for
   until GLES2 contexts offered `OES_vertex_array_object`).
   Then `dEQP-GLES3.info.vendor` passes in an ES 3.0 context, freed cleanly
   (`tests/a1200/results/ogles2-m8-2-20261023-135140`), but the run ends
   there: `resetState` checks `glGetError` after each part of the state, and
   `glDisable(GL_PRIMITIVE_RESTART_FIXED_INDEX)` is `GL_INVALID_ENUM`, which
   terminates dEQP. So dEQP-GLES3 runs one case a run until stage B gives
   the state `resetState` touches (§5 item 13). dEQP-GLES2 as before
   (`ogles2-m7-1-20261023-135452`: info 6 of 6).
7. **Tests:** a new `m8_es3` in a new package `m8-1` (GLSL ES 3.00 features
   against expected pixels,
   `flat`, `centroid` and `gl_VertexID` among them, a GLES2 context
   refusing `#version 300 es`, a build without the option refusing the
   tag's 30), the variant path (a program drawn in states with no
   precompiled variant, then from the cache without the compiler, then from
   a shipped `.v3dx`), a 1.0 file of an ES3 program refused and replaced;
   gl4es `m6-1` and `m6-2` with the regression set.
   **Done but for gl4es (2026-10-23, on the A1200):** `m8-1` has seven
   steps: `smoke`, `m8_es3` with the release build (14), `m8_es3 ES3` (42),
   the limits (identical to `v3dglslc -L`), `m8_draw` with the compiler,
   without it, and with the `.v3dx` files moved beside the program (17
   each). Its cache starts with a 1.x compiler's format 1.0 file of
   `es3old` (`m8-1/build.sh`, from `~/ogles2-build/v3dglslc`), which the
   library refuses ("a GLSL ES 3.x program in a format 1.0 file") and
   replaces with a format 2 one that the later steps link
   (`ogles2-m8-1-20261023-143820`). gl4es with the regression set (§3).

Done when: GLSL ES 3.00 programs compile, link and draw in an ES3 context;
dEQP-GLES2, the GLES2 regression set and the speed figures unchanged.

**Stage A's end (2026-10-23, on the A1200; all but dEQP-GLES2):**
- **dEQP-GLES2 postponed** (the developer's decision, 2026-10-23): its
  17,165 cases take about 4 hours; it runs once the ES3 library is
  finished. `m7-1`'s `info` passes 6 of 6 with this work's library
  (`ogles2-m7-1-20261023-135452`).
- **The GLES2 regression set**, built from this copy (release and sync
  builds of `gles3` at ecfbeae), each against its last 1.x run: `m5-1`,
  `m6-6`, `m6-8`, `m6-10`, `m7-2`, `m7-3`, `m7-4` every check as before;
  the corpus `m2-5` 14 of 14 against llvmpipe's references
  (`tests/corpus/compare.py`); SDL2 `m6-3` and SDL3 `m6-4` the same output
  (pointer values aside; SDL3's extension list now has 1.3's
  `EXT_color_buffer_half_float`), frame rates no lower; gl4es `m6-1`
  (gears 731, 355, 452 and 1095 fps against 706, 333, 412 and 1044) and
  Quake III through gl4es `m6-2` ran; Quake III `m6-5` drew its demo; the
  release's four examples from `PROGDIR:shaders/`, nothing compiled (a
  drawer of the release build's `Examples/` with this library;
  `ogles2-ex-20261023-151615`). Results: `tests/a1200/results/*-20261023-14*`.
- **Speed, against 1.3.1 the same day, with 1.x's binaries** (a binary
  linked against this work's `libogles2.a` refuses 1.3.1: its dispatch
  table is larger, the import library's size check, as intended; so the
  comparison runs 1.x's Quake III and glmark2, of 2026-10-14/15, on each
  library): Quake III's timedemo `four` 88.0 and 87.1 fps against 88.3
  and 88.3 (about 0.9% slower), glmark2 251, 258, 257 against 260, 251,
  260 (means 255.3 and 257.0, 0.7%; runs of one library differ by 9). Both
  within the 2% (§3). Packages `ogles2-m6-5-new`/`-131`, `ogles2-m6-7-new`/
  `-131` (copies of `m6-5` and `m6-7` with the library swapped,
  `tests/a1200/out/`, not in git).
- **dEQP-GLES3, the groups of stage A's features** (package `m8-2`, with
  `ports/deqp/patches/gles3/0001`: a state reset that fails after a case is
  logged instead of ending the run): `info` 6/6, `shaders.fragdata` 8/8,
  `function` 4/4, `negative` 12/12, `discard` 25/25, `return` 38/38,
  `conditionals` 41/41, `builtin_variable` 5/29 (`vertex_id`, `frontfacing`,
  `pointcoord`, `depth_range` pass; 22 fail setting up the shader
  executor's framebuffer, `GL_INVALID_ENUM` at `glsShaderExecUtil.cpp:670`:
  its sized formats, stage B; `fragcoord_xyz` and `fragcoord_w` fail their
  image comparison, **not looked at yet**). Stopped there (the developer):
  `declarations`, `qualification_order`, `linkage` and `switch` not run.
  Runs `ogles2-m8-2-20261023-1517*` to `-151958`.

## 5. Stage B: the ES 3.0 core that saves CPU (5-6 weeks)

The 68k CPU is the limit in most programs; these features cut its work. Each
is offered in ES3 contexts and, where §1 names its GLES2 extension, in GLES2
contexts as that extension (the 2.0 release), with the enums, queries and
formats that extension's specification adds (`gl.xml`):
`VERTEX_ATTRIB_ARRAY_DIVISOR_EXT`, `VERTEX_ARRAY_BINDING_OES`,
`TEXTURE_BINDING_3D_OES`, `MAX_3D_TEXTURE_SIZE_OES`,
`FRAMEBUFFER_ATTACHMENT_TEXTURE_3D_ZOFFSET_OES`,
`FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING_EXT`, `SRGB_EXT` and
`SRGB_ALPHA_EXT`, `TEXTURE_IMMUTABLE_FORMAT_EXT` and `EXT_texture_storage`'s
sized formats for what GLES2 contexts have (`ALPHA8_EXT`,
`LUMINANCE8_EXT`, `LUMINANCE8_ALPHA8_EXT`, the 16F and 32F ones of
`OES_texture_*float`, `BGRA8_EXT`, R8 and RG8 with `EXT_texture_rg`); in
ES3 contexts the core names, with `VERTEX_ATTRIB_ARRAY_INTEGER`,
`VERTEX_ATTRIB_ARRAY_DIVISOR`, `TEXTURE_IMMUTABLE_FORMAT` and
`TEXTURE_IMMUTABLE_LEVELS` (dEQP-GLES3's `state_query.shader` and
`state_query.texture`).

1. **GPU copies of buffer objects** (first: item 6 and stages C and D need
   them). A buffer gets a GPU copy in the GPU's byte order, made
   when the GPU first needs the buffer itself (a uniform buffer binding,
   later transform feedback, storage and atomic counter bindings) and kept
   up to date as `buffer.c` keeps its copies now (renamed while a job uses
   it, patched otherwise). Every use that reads or writes it on the GPU
   does so in 32-bit words (std140 and std430 have no smaller types in GLSL
   ES 3.x; transform feedback writes 32-bit words; indirect commands are
   read on the CPU, stage D item 3), so the copy is the CPU copy swapped
   per 32-bit word; the data cache clean before every submission
   (`clean_all`, `job.c:680-683`, called at `:883`) covers it, as it covers
   every block the CPU writes for the GPU now. 16- and 8-bit data
   (indices, vertex attributes) would be
   scrambled by that swap; they keep going through the converted copies.
   A buffer the GPU wrote (transform feedback, storage, atomics) has its
   GPU copy current: **any CPU access** first waits for the job, calls
   `CachePostDMA` on the copy (as `display.c` does before reading the GPU's
   pixels) and swaps it back into the CPU copy: reads (a read mapping,
   `glCopyBufferSubData` from it, a pixel unpack, a vertex or index use)
   and writes too (`glBufferSubData`, a write mapping, a copy or pixel pack
   into it), since `patch_copies` would otherwise drop the GPU's results
   (`buffer.c:351-381`). The same waiting and `CachePostDMA` apply to every
   other value the CPU reads from the GPU: occlusion counters and indirect
   counts (transform feedback's primitives are counted on the CPU, stage
   C). A block the GPU writes is padded to whole
   64-byte cache lines, so no cache line is shared with other data
   (blocks are aligned but not padded now, §2).
2. **Buffer objects in full:** the ES 3.0 targets (`GL_COPY_READ_BUFFER`,
   `GL_COPY_WRITE_BUFFER`, `GL_PIXEL_PACK_BUFFER`, `GL_PIXEL_UNPACK_BUFFER`,
   `GL_TRANSFORM_FEEDBACK_BUFFER`, `GL_UNIFORM_BUFFER` beside the two of
   now) and usages (`*_READ`, `*_COPY` beside `*_DRAW`) as bindings
   (dEQP-GLES3's `buffer.write` uses all of them, `es3fBufferWriteTests.cpp`);
   and references: a buffer stays alive while a vertex array object, an
   indexed binding or a transform feedback object holds it, after
   `glDeleteBuffers` unbinds it from the current context (ES 3.0 appendix
   D; `lifetime.attach.deleted_input.buffer_vertex_array`), as textures'
   orphans do now, in both context versions. 1.3 frees it at once (§2).
   **Targets done (2026-10-25, on the A1200):** the six ES 3.0 targets and
   their binding queries, the nine usages (the static ones keep GPU
   copies, the others are read from the shadow as `GL_DYNAMIC_DRAW` is),
   every data call on any target (`slot` in `buffer.c`); the indexed
   bindings (`glBindBufferBase`, `glBindBufferRange` with Mesa's checks,
   `glGetIntegeri_v`, `glGetInteger64i_v`; 108 uniform and 4 transform
   feedback ones, which also set the target's binding), held for item 6
   and stage C; `glCopyBufferSubData` (of item 12) on the shadows, its
   copies patched. The pixel buffers work now rather than in stage C item
   3, since a bound one makes an application's pointer an offset: the
   uploads (`glTexImage2D`/`3D`, the sub-images, the compressed ones)
   read from the unpack buffer, `glReadPixels` writes into the pack buffer
   (`ogles2_buffer_pixels`; past the end or mapped, `GL_INVALID_OPERATION`),
   and the library's own images and reads set it aside
   (`OGLES2PixelStore.own`). Deleting unbinds a buffer from all of them in
   every member. **References done (2026-10-27, on the A1200):** a buffer deleted while a vertex
   array object not bound uses it leaves the name table (its name is free
   again, `glIsBuffer` false) and waits on the share group's
   `orphans` list, data and GPU copies kept; the object still answers its
   old name and draws from it. Each dropped reference
   (`glVertexAttribPointer`, the element binding, `glDeleteVertexArrays`,
   the context's end) calls `ogles2_buffer_release`, which frees a deleted
   buffer no member's arrays, element binding or other objects use
   (`in_use`, `ogles2_vao_uses_buffer`). The indexed bindings are the
   context's own state and are unbound (ES 3.0 2.9.1); transform feedback
   objects (stage C) will be the other holder. For dEQP-GLES3's
   `state_query.integers.element_array_buffer_binding*` (4) and
   `lifetime.attach.deleted_*.buffer_vertex_array` (2). `m8_es3`'s check
   (95 of 95 under vamos; on the A1200, the data read back too, 27 and
   104 of 104, `ogles2-m8-1-20261027-124405`).
   `m8_es3`'s targets, bindings, ranges and errors (under vamos without
   `glBufferData`: it times itself on the Pi's system timer, which vamos
   lacks); `m8_draw`'s texel from an unpack buffer, the pixel read into a
   pack buffer and back, texels copied between buffers
   (`ogles2-m8-1-20261025-001318`: 24, 82, 37 of 37; the GLES2 drawing
   tests as before, `ogles2-m7-4-20261025-001342`).
3. **Vertex array objects** (`glBindVertexArray` and friends;
   `OES_vertex_array_object`): `ctx->array[16]` and the element buffer binding
   move into the object, kept in ES 3.1's form from the start: 16 attribute
   formats and 16 buffer bindings with their strides and divisors (Mesa's
   `gl_array_attributes` and `gl_vertex_buffer_binding`),
   `glVertexAttribPointer` and `glVertexAttribDivisor` setting both, so stage
   D's vertex attribute binding adds only its API
   (`vertex_attribute_binding.usage.mixed_usage` mixes the two). Client-side
   arrays are refused while a vertex array object other than 0 is bound:
   `GL_INVALID_OPERATION` from `glVertexAttribPointer` when no buffer is bound
   and the pointer is not NULL, in both context versions (ES 3.0 and
   `OES_vertex_array_object`'s issue "Should a vertex array object be allowed
   to encapsulate client vertex arrays? RESOLVED: No."); object 0 keeps them,
   so GLES2 programs are unchanged. The dEQP port's patch 0004 can then go.
   **Done in ES3 contexts (2026-10-25, on the A1200); ES 3.1's form
   (vertex attribute binding) came with stage D item 5:** `glGenVertexArrays`, `glDeleteVertexArrays`, `glIsVertexArray`
   (once bound), `glBindVertexArray` (names `glGenVertexArrays` gave),
   `GL_VERTEX_ARRAY_BINDING`, in `vao.c`. An object holds the 16 arrays as
   the context does (`struct OGLES2Array`) and the element buffer; the bound
   one's state is the context's own, so binding saves the old one's and
   loads the new one's and the draw path is unchanged (object 0's waits
   meanwhile). Stage D's attribute bindings will split the arrays into
   formats and bindings then. Client arrays are refused in an object but
   0. A deleted buffer stays in the context's other objects (item 2's
   references, 2026-10-27). **`OES_vertex_array_object` in GLES2
   contexts (2026-10-27, on the A1200):** the same objects, through
   `glGenVertexArraysOES` and friends (`vao.c`'s ES3 and OES entries call
   one implementation); `GL_VERTEX_ARRAY_BINDING` answered in both
   versions. `m8_es3`'s GLES2-context check, `m8_draw`'s
   `test_instanced_ext` (item 4) in an object (with buffers: client
   arrays are refused there). The dEQP-GLES2 port's patch 0004 is gone
   (2026-10-27; dEQP-GLES2 rebuilt, its `clip_control` not run yet: with
   the whole list after ES3, §1). `m8_es3`'s state and errors, `m8_draw`'s two objects with their
   own buffers, one with an element buffer (`ogles2-m8-1-20261025-141310`:
   25, 89, 44 of 44; the GLES2 drawing tests as before,
   `ogles2-m7-4-20261025-141334`). dEQP-GLES3's `vertex_array_objects`
   10 of 10 (`ogles2-m8-2-20261025-141411`), and with items 2 and 12's
   targets, usages, mappings and copies `buffer` 695 of 695
   (`-141428`).
4. **Instancing:** `glDrawArraysInstanced`, `glDrawElementsInstanced`,
   `glVertexAttribDivisor` (the `VERTEX_ARRAY_INSTANCED_PRIMS` and
   `INDEXED_INSTANCED_PRIM_LIST` packets, the attribute record's divisor;
   `EXT_instanced_arrays`). The per-draw attribute copies cover, for an
   attribute with a divisor, round-up(instances / divisor) elements instead
   of the index range. The record's divisor field is 16 bits (Mesa clamps
   larger divisors to 0xffff, `v3dx_state.c:388`); a divisor at or above
   the instance count is the same as one equal to it, so only a draw of more
   than 65535 instances with a larger divisor differs, a deviation
   `ogles2.doc` lists.
   **Done in ES3 contexts (2026-10-25, on the A1200):** the three entries
   and `GL_VERTEX_ATTRIB_ARRAY_DIVISOR`, as above (`draw.c`: an array's
   `divisor`, the source's and the record's, `draw_packets`' instanced
   forms, packets 34 and 38, which v3dcore has no writers for; the packet
   check compares a record with a divisor too). An instanced array is not
   moved back for `gl_VertexID`; the library's own draws clear the
   divisor of the arrays they borrow. **`EXT_instanced_arrays` in GLES2
   contexts (2026-10-27, on the A1200):** `glVertexAttribDivisorEXT`,
   `glDrawArraysInstancedEXT`, `glDrawElementsInstancedEXT` and the
   divisor query; `m8_draw`'s `inst100` (GLSL ES 1.00, an instanced
   colour, both draws: 124 of 124 in the three steps,
   `ogles2-m8-1-20261027-124405`; the GLES2 drawing tests as before,
   `ogles2-m7-4-20261027-124222`). `m8_draw`'s `es3inst` (`gl_InstanceID` moves instance i
   right by i): two instances, a divisor of 2, then none
   (`ogles2-m8-1-20261025-142206`: 25, 89, 47 of 47; the GLES2 drawing
   tests as before, `ogles2-m7-4-20261025-142237`). dEQP-GLES3's
   `instanced` 37 of 45: the 8 others are integer attributes, item 5
   (`ogles2-m8-2-20261025-142314`).
5. **Vertex formats:** integer attributes (`glVertexAttribIPointer`,
   `glVertexAttribI4*`: the attribute record's "read as int/uint"), and ES
   3.0's `GL_HALF_FLOAT`, `GL_INT`, `GL_UNSIGNED_INT` and
   `GL_INT_2_10_10_10_REV`/`GL_UNSIGNED_INT_2_10_10_10_REV` attributes
   (`copy_array` and `attr_record` in `draw.c`). Unsigned 32-bit values read
   as float are converted on the CPU: the hardware has no such conversion
   (Mesa lists none and has `u_vbuf` convert them). Three-component half
   floats are widened to 32-bit floats on the CPU, as `u_vbuf` does (Mesa
   never gives them to the hardware; whether it could read them is
   unverified). The current values of disabled attributes become typed
   (float, int or uint, as the last `glVertexAttrib*` call gave them):
   `constant_attrib`'s record (`draw.c:794-808`) gets the INT type with
   "read as int/uint" and the raw words for an integer one; and
   `default_attribs`' block (`:608-624`), which supplies components an
   array lacks, gives an integer input slot the integer 1 in w (Mesa does
   the same, `v3dx_state.c:440-456`), which makes that block per program
   rather than per control list.
   **Done in ES3 contexts (2026-10-25, on the A1200):**
   `glVertexAttribIPointer` (an array's `integer`, the record's bit 39),
   `glVertexAttribI4i`/`ui`/`iv`/`uiv` (the state's `attrib_kind` and
   `attrib_word`; `constant_attrib` writes the words with type INT, read
   as integers), `glGetVertexAttribIiv`/`Iuiv`,
   `GL_VERTEX_ATTRIB_ARRAY_INTEGER`; the five types in
   `glVertexAttribPointer` (2_10_10_10 of 4 components only). Half floats
   and 32-bit integers read as integers are swapped for the hardware's
   types; signed as well as unsigned 32-bit integers read as floats are
   converted on the CPU (simplest, and the hardware's conversion of the
   signed ones is unverified too), and so are three half floats
   (`CONV_*`, as `convert_elems`' type, which keeps a buffer's copies of
   each apart; `ogles2_buffer_copy` takes the converted stride). The
   default values: a block of the draw's own with the integer 1 in each
   integer array's w, when there is one, rather than per program.
   `m8_draw`'s `es3int`: two-component `GL_INT` and `GL_SHORT` integer
   arrays (w the integer 1), an unsigned current value, three half floats,
   normalized unsigned ints, a 2_10_10_10 word
   (`ogles2-m8-1-20261025-180052`: 25, 89, 51 of 51; the GLES2 drawing
   tests as before, `ogles2-m7-4-20261025-180123`). dEQP-GLES3 with items
   3 to 5: `instanced` 45 of 45, `default_vertex_attrib` 80 of 80,
   `attribute_location` 298 of 298, `vertex_arrays` 1005 of 1005
   (`ogles2-m8-2-20261025-1802xx` to `-180408`).
6. **Uniform buffers:** `glBindBufferBase/Range`, `glUniformBlockBinding`,
   `glGetUniformBlockIndex`, `glGetActiveUniformBlock*`, `glGetUniformIndices`,
   `glGetActiveUniformsiv`, `glGetIntegeri_v`; `QUNIFORM_UBO_ADDR` points into
   the GPU copy (item 1) of the buffer bound to the block that the stage's
   block map names (§3).
   **Items 1 and 6 done (2026-10-25, on the A1200):** a buffer's GPU copy
   (`ogles2_buffer_words`): every 32-bit word swapped into the GPU's order,
   padded to whole cache lines, made at the first use, kept with the data
   serial; a `glBufferSubData` swaps the words it touches again unless a
   job not yet rendered reads the copy, which then goes with that job and
   is made anew at the next use (as the draws' copies are renamed). Not
   yet: the GPU-written side (the CPU waits and `CachePostDMA`), with
   stage C's transform feedback. A program keeps each block's binding
   (`block_binding`, from the image's at link; `glUniformBlockBinding`);
   `glGetUniformBlockIndex`, `glGetActiveUniformBlockiv` and `_Name`,
   `glGetUniformIndices`, `glGetActiveUniformsiv` (the default block's
   offsets and strides -1, as Mesa's), `GL_ACTIVE_UNIFORM_BLOCKS` and its
   name length. A draw's `QUNIFORM_UBO_ADDR` of block k of a stage (Mesa's
   UBO k + 1) reads the range bound at that block's binding, or the zeroed
   block without one (`block_buffer`); `QUNIFORM_GET_UBO_SIZE` is the
   range's bytes (Mesa's `buffer_size`; data 0 the constant buffer: it
   took the block's size by the wrong index before). `m8_draw`'s `Extra`
   block: its queries, a range at binding 3, two draws of one frame either
   side of a `glBufferSubData`, zeros again once the buffer is deleted
   (`ogles2-m8-1-20261025-003343`: 24, 84, 41 of 41 in each drawing step;
   the GLES2 drawing tests as before, `ogles2-m7-4-20261025-003422`).
   dEQP-GLES3: `shaders-uniform_block` 138 of 138
   (`ogles2-m8-2-20261025-003501`); `ubo` passed its first 1387 cases,
   then the A1200 stopped in the 1388th,
   `ubo.single_nested_struct_mixed_matrix_packing.per_block_buffer.
   shared_block_row_major_matrix_row_major_matrixarray_row_major_instance_array_vertex`,
   after one shader compiled and before its program did (the on-target
   compiler, it seems; the case's shaders are not in the log, so not
   reproduced on the PC yet) and needed a restart
   (`ogles2-m8-2-20261025-003529`, the files fetched from the A1200).
   **Since (2026-10-26):** the rest of `ubo`, cases 1389 to 2357, 969 of 969
   (`ogles2-m8-2-20261026-183605`; `m7-4` after it): `ubo` 2356 of 2357.
   The case's shaders rebuilt after `glsUniformBlockCase.cpp`'s generator
   (two block instances, every used member compared in the vertex shader;
   1 and 3 instances too) compile on the host in under 0.2 s, 8516 bytes
   for two (the case before it: 8712), so the host compiler does not
   reproduce it; alone on the A1200 it passes (16 s,
   `ogles2-m8-2-20261026-190534`): every `ubo` case passes. What stopped
   the machine came of the long run before it (1387 cases in one dEQP
   process), not of the case; if a whole run stops there again, that is
   the place to look (the compiler server's memory after many programs).
   **The whole run's stops (2026-10-27):** three more, each in a case that
   passes alone. `texture_functions` case 518, an invalid shader the
   host compiler refuses cleanly; `builtin_functions` chunk 00, where
   only the network died (ping unreachable, Workbench usable) while dEQP
   finished its 500 cases (all pass) an hour later on its own; chunk 01
   after 30 minutes (209 cases, fresh boot and process), the machine
   frozen but for the mouse pointer, the synchronous log ending at
   `cosh.highp_vertex.vec2`'s program compile (alone: 4 of 4 in 50 s). The
   compiler server has its 4 MB stack (`NP_StackSize` holds; sampled on
   the A1200 with a task lister), priority 0, as are Roadshow's
   `TCP/IP Control` and the `genet` driver. A frozen machine whose pointer
   moves keeps `input.device` (priority 20) running: something busy above
   the other tasks, or a deadlock, during heavy compiling. The likely
   cause: the package's `cache/` on the A1200 (`Stuff:`, PFS3 on the SD
   card, 98% full) was never emptied since 2026-10-24 and holds every
   program dEQP compiled, so many files that listing it timed out after
   5 minutes; every compile looks up and creates files in it, and a DOS
   handler runs above the priority-0 tasks (Workbench, Roadshow, `genet`,
   dEQP), which fits the frozen machine with a moving pointer and ping
   taking 14-41 ms instead of 1. Moved aside (`cache-old`) for the rest of
   the run, which goes as one script on the Amiga with a sampler (task
   list and `Avail` every 30 s into `results/tasks.log`), so a stop leaves
   the state before it. If it holds, the library's cache wants
   subdirectories (by the hash's first digits) before 2.0, since a cache
   is never pruned.
7. **Sampler objects** (`glGenSamplers`, ...): the sampler state record per
   unit from the sampler object when one is bound (`ogles2_texture_state`).
   The texture's cached records (`texture.c:2765-2771`) are keyed on the
   bound sampler object and its version too; filters, completeness and the
   forced-nearest rule read the sampler's parameters, not the texture's
   (dEQP-GLES3's `samplers` draws with a sampler, unbinds it and draws
   again with the texture unchanged, `glsSamplerObjectTest.cpp:520-541`).
   **Done (2026-10-24, on the A1200):** `glGenSamplers`, `glDeleteSamplers`,
   `glIsSampler`, `glBindSampler`, `glSamplerParameter*`,
   `glGetSamplerParameter*` and `GL_SAMPLER_BINDING` (ES3 contexts; in
   `texture.c`). A texture's sampling parameters are a `struct
   OGLES2SamplerParams` (filters, the three wraps, LODs, anisotropy, compare
   mode and function), a sampler object's too; `smp_param` and `smp_get`
   serve both (`GL_TEXTURE_LOD_BIAS`, the levels and the swizzle are the
   texture's only). `ogles2_texture_state` reads the unit's sampler
   object's, for completeness too, and the records are checked against its
   version (`st_sver`; versions unique across samplers). The names are
   the share group's, from `glGenSamplers` only (a plain table); deleting
   one unbinds it in every member of the group (ES 3.0 keeps it alive in
   another context while bound there: a deviation). A copy's draw sets
   unit 0's sampler object aside (`ogles2_texture_unit0`). `m8_es3`'s
   state and error checks, `m8_draw`'s sampler that completes a texture
   and one that makes it incomplete (`ogles2-m8-1-20261024-233802`: 20,
   62, 24 of 24 in each drawing step); the GLES2 drawing tests as before
   (`ogles2-m7-4-20261024-233832`).
8. **Textures:** immutable storage (`glTexStorage2D/3D`;
   `EXT_texture_storage`), 3D and 2D array textures (`glTexImage3D`,
   `glTexSubImage3D`, `glCopyTexSubImage3D`, `glCompressedTexImage3D`;
   `OES_texture_3D`: new texture kinds and unit bindings, the sampler's wrap
   R), the sized internal formats of ES 3.0 (R and RG: `EXT_texture_rg`;
   integer, 8-bit signed normalized (sampled only), sRGB, 10:10:10:2,
   11:11:10, 9:9:9:5, `DEPTH_COMPONENT24`, `DEPTH_COMPONENT32F` and
   `DEPTH32F_STENCIL8`, whose stencil Mesa keeps in a buffer of its own) and
   their upload types: `GL_HALF_FLOAT` (0x140B; `OES_texture_half_float`'s
   `HALF_FLOAT_OES` is 0x8D61, and both are accepted where each applies),
   the packed `GL_UNSIGNED_INT_2_10_10_10_REV`, `_10F_11F_11F_REV`,
   `_5_9_9_9_REV`, `_24_8` (swapped per 32-bit word from the 68k's order,
   as all packed types are) and `GL_FLOAT_32_UNSIGNED_INT_24_8_REV` (two
   words a texel). The RAM copies (`texture.c`'s copy classes RGBA8, FLOAT,
   DEPTH16, DEPTH24, BLOCKS) gain classes for these formats. Texture
   swizzle, `GL_TEXTURE_COMPARE_MODE` and `_FUNC` (shadow samplers: the
   sampler's compare function, fixed to NEVER now), the unpack parameters
   ES 3.0 adds (`UNPACK_ROW_LENGTH`, `_IMAGE_HEIGHT`, `_SKIP_ROWS`,
   `_SKIP_PIXELS`, `_SKIP_IMAGES`, with their queries; 1.3 has the
   alignments only, `texture.c:670-689`).
   Completeness in ES3 contexts by ES 3.0's rules (§3.8.13): the mip chain
   measured from `GL_TEXTURE_BASE_LEVEL`, not level 0, with ES 3.0's rules
   for base and max level on immutable textures; 32-bit float, integer and
   depth textures (depth without compare mode) with a linear filter are
   incomplete, not sampled nearest as in GLES2 contexts, and a depth
   texture with compare mode on filters as set (dEQP-GLES3's
   `texture.shadow.*linear*`). `glGenerateMipmap` of 3D textures on the CPU
   (the TFU makes 2D levels). Cube maps: ES 3.0 requires the seamless
   filtering V3D always does, so 1.3's deviation is correct behaviour in
   ES3 contexts.
   **Swizzle and compare done (2026-10-24, on the A1200):**
   `GL_TEXTURE_SWIZZLE_R/G/B/A`, `GL_TEXTURE_COMPARE_MODE` and `_FUNC`, and
   `GL_TEXTURE_WRAP_R` (ES3 contexts; `GL_INVALID_ENUM` in GLES2 ones). The
   swizzle composes with the stored format's (Mesa's
   `util_format_compose_swizzles`); with the compare mode on, the sampler
   record has the compare function and a depth texture filters as set
   (not forced nearest). A copy's draw (`ogles2_texture_params_copy`) uses
   the identity swizzle and no comparison. `m8_draw`'s (b, 0, 1, r)
   swizzle; the shadow samplers' drawing waits for the depth formats of
   this item.
   **2D array and 3D textures done (2026-10-25, on the A1200):**
   `GL_TEXTURE_2D_ARRAY` and `GL_TEXTURE_3D` bindings (and their queries),
   parameters, `glTexImage3D`, `glTexSubImage3D`, `glGenerateMipmap`, and
   `sampler2DArray`, `sampler3D` and the shadow samplers in programs
   (`OGLES2_TEX_ARRAY`, `OGLES2_TEX_3D`; `OGLES2_TEX_NONE` is left to the
   integer samplers), in ES3 contexts. A texture's faces are a pointer
   (`f6`, or allocated past six): an array's layers and a 3D texture's
   slices are faces, `d[l]` their number at level l (a 3D level has
   `d[l]` slices); completeness checks each level's depth (`depth_ok`) and
   a 3D chain's length by its depth too (`chain_levels`). The GPU copy as
   Mesa lays it out: an array as a cube map with N layers (`cube_memory`),
   a 3D texture each level's slices together, smallest level first, from
   level 1 on the depth of the power-of-two chain (`volume_memory`, Mesa's
   `v3d_setup_slices`; the texture state's array stride is level 0's
   slice size); `face_gpu` gives a slice of a level. 3D mipmaps are made
   on the CPU, each slice two of the level above. A depth comparison makes
   a sampler's return 16 bits (`ogles2_texture_wide`, as Mesa's
   `v3d_get_tex_return_size`). Not yet at this point, all done since:
   `glCopyTexSubImage3D` and `glCompressedTexImage3D` (below, 2026-10-26),
   layers as framebuffer attachments (item 11), immutable storage (below,
   `tex_storage`). `m8_draw`'s layers of a 2x2x4 array (and one
   replaced), slices of a 2x2x4 and a 64x64x8 3D texture (UIF levels) and
   their `glGenerateMipmap` levels, through `es3layer` and `es3vol`;
   `m8_es3`'s errors (`ogles2-m8-1-20261024-235209`: 22, 71, 31 of 31).
   **The pixel store done (2026-10-25, on the A1200):** `GL_UNPACK_ROW_LENGTH`,
   `_IMAGE_HEIGHT`, `_SKIP_PIXELS`, `_SKIP_ROWS`, `_SKIP_IMAGES`,
   `GL_PACK_ROW_LENGTH`, `_SKIP_PIXELS`, `_SKIP_ROWS` (ES3 contexts, with
   their queries; `struct OGLES2PixelStore`, `ctx->unpack` and
   `ctx->pack`): the uploads read the application's image through
   `unpack_image` (the converters take a row stride), `glReadPixels`
   packs so (`frame.c`), and the library's own tight images go through
   `unpack_tight`. `glPixelStorei` checks the name before the value (a
   new name with 0 was `GL_INVALID_VALUE`). `m8_draw`'s texel from inside
   a 4x3 image, layers from images with a gap, a read into the middle of a
   larger buffer (`ogles2-m8-1-20261024-235930`: 23, 75, 34 of 34; the
   GLES2 drawing tests as before, `ogles2-m7-4-20261024-235957`); the
   state reset's pixel transfer part then stops at the buffer targets
   (`ogles2-m8-2-20261025-000023`).
   **Immutable storage for the stored formats done (2026-10-25, on the
   A1200):** `glTexStorage2D` and `glTexStorage3D` (`tex_storage`) for the
   sized formats the library stores (`sized_storage`: RGBA8, RGB8, RGBA4,
   RGB5_A1, RGB565, RGBA/RGB16F and 32F, `DEPTH_COMPONENT16`/`24`,
   `DEPTH24_STENCIL8`): every level of every face made blank, in the format
   and type such a level is kept in; `immutable_levels`, with
   `GL_TEXTURE_IMMUTABLE_FORMAT` and `_LEVELS`; ES 3.0's clamping of base
   and max level to the levels (`complete`); glTexImage* of such a texture
   is `GL_INVALID_OPERATION`. ES 3.0's other sized formats are refused
   with `GL_INVALID_OPERATION` until they are stored (`es3_sized`), the
   unsized with `GL_INVALID_ENUM`. glTexImage* take the float and
   `DEPTH_COMPONENT24` sized formats too (`sized_base`), and ES 3.0's
   `GL_HALF_FLOAT` as `GL_HALF_FLOAT_OES` (`half_type`). A texture given
   its images in an ES3 context samples depth as ES 3.0's (d, 0, 0, 1)
   (`es3_rules`; GLES2's `OES_depth_texture` keeps (d, d, d, 1)), and ES3
   contexts take depth cube maps. `m8_es3`'s storage state and errors,
   `m8_draw`'s two levels by sub-images at base levels 0, 1 and 5
   (clamped) (`ogles2-m8-1-20261025-190352`: 25, 100, 61 of 61; the GLES2
   drawing tests as before, `ogles2-m7-4-20261025-190402`); dEQP-GLES3's
   `texture.specification.texstorage*` 74 of 240: every case of the stored
   formats and every size case; the other 166 are formats not stored yet
   (`ogles2-m8-2-20261025-190429`).
   **R and RG (2026-10-25, on the A1200):** `GL_RED` and `GL_RG` (ES3
   contexts only, `rg_refused`: `EXT_texture_rg` is not offered in GLES2
   ones) with unsigned bytes, half floats and floats, and the sized `R8`,
   `RG8`, `R16F`, `RG16F`, `R32F`, `RG32F` (glTexImage*, glTexStorage*):
   the RAM copy holds (r, 0, 0, 1) and (r, g, 0, 1); stored as the
   luminance and alpha formats' hardware types (R8, RG8, R16F, RG16F,
   R32F, RG32F), told apart by the swizzle, (R, 0, 0, 1) and (R, G, 0, 1),
   which `pack`, `pack_wide` and `unpack` read (RG's second byte green,
   not alpha). `m8_draw`'s `GL_R8`, `GL_RG8`, `GL_R16F`, `GL_RG32F` texels
   (`ogles2-m8-1-20261025-191649`: 25, 100, 63 of 63; the GLES2 drawing
   tests as before, `ogles2-m7-4-20261025-191659`); dEQP-GLES3's
   `texture.specification.texstorage*` 98 of 240 and `texture.format.*` 206
   of 546, every failure a format not taken yet, none an image
   (`ogles2-m8-2-20261025-191749`, `-191827`). Rendering into them
   is item 10's.
   **Signed normalized, sRGB, packed and 32F depth (2026-10-25, on the
   A1200):** `R8_SNORM` to `RGBA8_SNORM` (`GL_BYTE`), `SRGB8` and
   `SRGB8_ALPHA8`, `RGB10_A2` (`UNSIGNED_INT_2_10_10_10_REV`),
   `R11F_G11F_B10F` and `RGB9_E5` (their packed types, half floats or
   floats), `DEPTH_COMPONENT32F` and `DEPTH32F_STENCIL8` (`GL_FLOAT`,
   `FLOAT_32_UNSIGNED_INT_24_8_REV`; the depth only, as sampling sees
   it), in glTexImage* and glTexStorage* (ES3 contexts; `rg_refused` keeps
   GLES2 contexts' errors). The signed and packed ones keep a float RAM
   copy (`convert_float`, `unpack_word`) the store encodes per hardware
   type (`pack_wide`, `encoded_type`: the 11- and 10-bit floats as a half
   float's top bits, RGB9_E5 by ES 3.0's equations 3.4 to 3.7 without
   libm, `rgb9e5`); sRGB keeps its bytes and the texture state's sRGB bit;
   32F depth its float's bits (the TMU's `DEPTH_COMP32F`). A level keeps
   the sized format where format and type do not say the storage
   (`OGLES2Face.sized`: sRGB, the packed floats given as floats), which
   also keeps those from the 32-bit variants (`level_wide`). `m8_draw`'s
   texel of each (`ogles2-m8-1-20261025-192536`: 68 of 68; the GLES2
   drawing tests as before, `ogles2-m7-4-20261025-192608`); dEQP-GLES3's
   `texstorage*` 140 of 240 and `texture.format.*` 290 of 546, the rest
   all integer formats (`ogles2-m8-2-20261025-192636`, `-192748`).
   **Integer formats (2026-10-25, on the A1200):** the `*_INTEGER` formats
   with 8-, 16- and 32-bit types and `RGB10_A2UI`, sized only
   (`int_sized`; an unsized one is `GL_INVALID_VALUE`): a RAM copy of four
   32-bit words a texel (`convert_int`, signed types sign-extended), the
   TMU's integer types (RGB as RGBA, alpha 1) narrowed into by
   `pack_wide`; the 32-bit ones return 32 bits (`wide_class`, Mesa's
   table), the others 16 as the plain variants read. The integer samplers
   are their dimension's kind with `OGLES2_TEX_INT` (`ogles2_sampler_kind`;
   `OGLES2_TEX_NONE` is left to samplers of no kind), and an incomplete
   integer texture reads `fallback_int`, (0, 0, 0, 1) in RGBA8UI; ES 3.0
   3.8.13's integer texture with a linear filter is incomplete; no mipmaps
   of them (`GL_INVALID_OPERATION`). `m8_draw`'s `es3utex` and `es3itex`:
   RGBA8UI, RGBA32UI, R16I, one filtered linearly
   (`ogles2-m8-1-20261025-193512`: 72 of 72; the GLES2 drawing tests as
   before, `ogles2-m7-4-20261025-193542`). dEQP-GLES3's
   `texture.specification.texstorage*` 240 of 240, `texture.format.*` 490
   of 546 and no failure (56 not supported), `ogles2-m8-2-20261025-193607`,
   `-193718`. The whole `texture` group then: 4077 of 5895, 24 failing
   (`ogles2-m8-2-20261025-193925`): glTexImage3D lacked glTexImage2D's
   `GL_BGRA8_EXT` name, and ES 3.0 clamps depth components to [0, 1] when
   given (3.7.2), floats too; both fixed, the 24 pass
   (`ogles2-m8-2-20261025-204518`): 4101 of 5895 and no failure, the 1794
   not supported compressed (ETC2/EAC, item 9; ASTC, not ES 3.0's).
   **Trap:** that run's `Execute Run-M1` did not return although the
   script had ended: the compiler server (started by the library, ended
   by its expunge) was still running; `Avail FLUSH` ended it, but the PC's
   `runpkg` still waited, and the results came with `amictl get -r` (the
   15 MB in 7 s). **`glCopyTexSubImage3D` (2026-10-26, on the A1200):**
   a layer of a 2D array or a slice of a 3D texture from the read
   framebuffer, read as glCopyTexSubImage2D's CPU path reads (`read_region`)
   and given to glTexSubImage3D in the level's format, so levels that take
   bytes only (not float, integer or packed ones). With it ES 3.0's
   remaining texture errors: glTexSubImage3D checks negative sizes first;
   an offset into a bound unpack buffer must be a multiple of the type's
   datum (`unpack_source`); glGenerateMipmap refuses a base level given a
   sized format that is not colour-renderable and filterable (signed
   normalized, 32-bit float, RGB16F, RGB9_E5, SRGB8: `mip_sized_ok`).
   `m8_draw`'s copy into a layer and a slice, the others untouched (121 of
   121 three ways, `ogles2-m8-1-20261026-175952`); dEQP-GLES3 `texture`
   4501 of 5895 and no failure (`ogles2-m8-2-20261026-180106`), `pbo` 54 of
   54, `negative_api` 287 of 314 (`-180025`: the 23 left are transform
   feedback and program binaries, stage C; a multisampled read
   framebuffer's `glReadPixels`, stage C; `redeclaring_gl_frag_depth`, the
   compiler's). **Base levels beyond 0 (2026-10-27, on the A1200):** ES
   3.0 3.8.13 measures a mutable texture's chain from its base level, and
   level 0 need not exist or be of that chain. The GPU copy stays laid out
   from level 0. Such a texture (`chain_base`: ES3 rules, mutable, base
   level b > 0 defined, and level 0 missing, not of b's chain, or its chain
   shorter than b) is sampled through a view (`based_view`): a texture of
   the library's own whose level i is level b + i. It shares the
   texture's RAM copies, is dropped by `before_change` (its GPU copy
   renamed as any texture's) and made again at the next draw, for another
   base level too; its parameters are the texture's, max level less b.
   `textureSize` and the 32-bit return choice read level b. glGenerateMipmap
   makes levels b + 1 to q from the base level (ES3 contexts; the
   immutable texture's base clamped), q also limited by the max level and
   an immutable texture's levels; 2D arrays and 3D textures alike (the TFU
   only from level 0). `faces_at` counts a 2D array's layers per level.
   Not done: rendering into a level of such a texture while level 0 is
   missing (the GPU copy has no level to attach). `m8_draw`'s
   `test_base_levels`: levels 2 and 3 alone, then a 16x16 level 0 not of
   their chain, textureSize there, glGenerateMipmap from base level 1
   with level 0 untouched (`ogles2-m8-1-20261027-*`: 135 of 135 three
   ways; the GLES2 drawing tests as before); dEQP-GLES3's
   `texture.mipmap` 240 of 240 (`ogles2-m8-2-20261027-142634`).
9. **ETC2/EAC** (mandatory in ES 3.0): native in the TMU (texture types
   `RGB8_ETC2`, `RGB8_PUNCHTHROUGH_ALPHA1`, `RGBA8_ETC2_EAC`, `R11_EAC`,
   `SIGNED_R11_EAC`, `RG11_EAC`, `SIGNED_RG11_EAC`; sRGB by the texture
   state's sRGB bit), in ES3 contexts; `GL_COMPRESSED_TEXTURE_FORMATS` grows
   to 15. ETC1, now decoded on the CPU, is sampled natively too, in both
   (`RGB8_ETC2` decodes ETC1): the main plan's 1.x item "native ETC1
   sampling", done here unless `main` does it first.
   **Done (2026-10-25, on the A1200):** the ten ETC2/EAC formats in
   `glCompressedTexImage2D` and `glCompressedTexSubImage2D` (ES3 contexts;
   GLES2 ones `GL_INVALID_ENUM`), kept as their blocks like S3TC
   (`dxt_block_bytes` knows them all, `storage_of` gives the TMU's types:
   R11 (R, 0, 0, 1), RG11 (R, G, 0, 1), RGB8 alpha 1; the sRGB ones set the
   texture state's sRGB bit); `glCompressedTexImage3D` and
   `glCompressedTexSubImage3D` for 2D arrays (a 3D texture is
   `GL_INVALID_OPERATION`, ES 3.0 3.8.6); `GL_COMPRESSED_TEXTURE_FORMATS`
   15 in ES3 contexts (ETC1 first), 5 in GLES2 ones. ETC1 is no longer
   decoded: kept and sampled as `RGB8_ETC2` in both kinds of context, and
   `ogles3/etc1.c`, its host test and CI step are gone (still refused by
   the sub-image entries, as the extension says). `m8_draw`'s solid block
   of each format and a compressed array, a layer replaced
   (`ogles2-m8-1-20261025-211103`: 25, 100, 81 of 81; the smoke test
   passes again, §1); the GLES2 drawing tests as before
   (`ogles2-m7-4-20261025-211548`); every ETC1, ETC2 and EAC case of
   dEQP-GLES3 passes, 492 (`texture.format.compressed`, `texture.wrap`,
   `texture.compressed`, `negative_api`'s; the 322 not supported are ASTC,
   not ES 3.0's: `ogles2-m8-2-20261025-211131`), and dEQP-GLES2's 97 ETC1
   cases with the native sampling (`ogles2-m7-1-20261025-211834`).
10. **Render targets beyond 8 bits:** 16- and 32-bit float, integer, sRGB.
    - Per format the render target's internal type, bpp and clamp, the tile
      size from the largest bpp, the render-target count and MSAA
      (`v3d_choose_tile_size`), tile pools sized from the job's actual tile
      size, and the clear colour in up to three packets (Appendix B.3;
      `job.c`'s `build_render_fbo`). GitHub issue 5 did this for 8-bit and
      16F targets: per target bpp, type and clamp
      (`TileRenderingModeCFGColorEach`), parts 1 and 2, Mesa's tiles down to
      32x16 and pools for them (`fbo.c:1097-1116`, `:1053-1056`). Left:
      128-bit targets
      (part 3; two RGBA32F targets give 32x16 tiles, three or four 16x16,
      and MSAA two steps more, so the pools and the tile table go further),
      the integer and sRGB internal types and their clamps, MSAA.
    - Renderable formats (`fbo.c`): the ES 3.0 colour formats,
      `EXT_color_buffer_float` in ES3 contexts, `EXT_sRGB` in GLES2 contexts
      (`EXT_color_buffer_half_float` is there since issue 5), and the R8 and
      RG8 targets `EXT_texture_rg` makes renderable; renderbuffers in the
      sized ES 3.0 formats, `DEPTH_COMPONENT24` (also as `OES_depth24` in
      GLES2 contexts) and `DEPTH_COMPONENT32F` among them.
    - **Blending as Mesa does it** (Appendix B.3): when every bound colour
      target can be blended in the tile buffer (internal types 8 and 16F),
      the tile buffer blends, through the `BLEND_ENABLES` mask and a
      `BLEND_CFG` per target where they differ: Mesa's `blend_dst_alpha_one`
      makes the destination alpha factor ONE for targets whose format has
      no alpha (its alpha swizzle is 1, `v3dx_state.c:550-551`: R8, RG8,
      RGB8, RGB565, R16F, RG16F, R11F_G11F_B10F, ...). When any bound target
      cannot (32-bit float or integer), the fragment shader blends every
      target (the key's `software_blend`, stage A item 5) and the tile
      buffer blends none, even for an RGBA8 target beside it; integer
      targets are never blended (ES 3.0; the shader skips them).
    - Clears and colours: `glClearBuffer*` (integer values raw); in ES3
      contexts the clear and blend colours are kept unclamped and clamped
      only for fixed-point targets, as Mesa does (`clear.c`,
      `blend.c:771-791`, `get.c:1164-1172`), not when set as now; clears the
      tile buffer cannot do and the blit's textured quad (item 11) draw with
      built-in programs **precompiled for every target kind** (8-bit and 16F
      share variants; 32F, signed and unsigned integer and depth need their
      own), since no compiler may be present, with the occlusion counter off
      while they draw; `glCopyTex*`'s program (`copy_tex_v3dp.h`) as well,
      for copies into the new formats. A framebuffer mixing kinds (RGBA8
      beside R32F) gives every draw `software_blend` and every target's
      format and blend state in the key (`drv/v3d_program.c:693`,
      `:711-735`), which no precompiled variant matches: the built-ins draw
      with blending off, are compiled with `software_blend` 0 and matched
      on the kinds of the targets they write only (to be confirmed on the
      host compiler before item 10 is built: with blending off the two
      write the same values).
    - `glReadPixels` from every target, with each format's
      `GL_IMPLEMENTATION_COLOR_READ_FORMAT` and `_TYPE`: in ES3 contexts a
      float target reads as `GL_FLOAT` (half-float ones as clamped bytes
      only in 1.3, `read_half`); the pack parameters ES 3.0 adds
      (`PACK_ROW_LENGTH`, `_SKIP_ROWS`, `_SKIP_PIXELS`; dEQP-GLES3's
      `read_pixels` sets them, `es3fReadPixelsTests.cpp:341-348`).

    **Done (2026-10-26, on the A1200).** A colour target's format comes
    from one table (`texture.c`, `rt_table`, Mesa's
    `v3dX(get_internal_type_bpp_for_output_format)` and format table):
    output format, internal type and bpp (sRGB, RGB10_A2 and the small
    floats 16F at 64 bits, R16F and RG16F 64 too), clamp (integers to
    their range, sRGB to [0, 1]), kind, channels and bits, and the pipe
    format and swizzle Mesa's fragment key names it by
    (`ogles2_texture_rt`, `struct OGLES2RtFormat`). Colour-renderable:
    GLES2's as before; in ES3 contexts, given a sized internal format
    (ES 3.0 4.4.4; `OGLES2Face.sized_given`), R8, RG8, RGB10_A2,
    SRGB8_ALPHA8, the integer formats but RGB, and
    `EXT_color_buffer_float`'s floats with R11F_G11F_B10F (offered in ES3
    contexts); RGB16F too (`EXT_color_buffer_half_float`). Renderbuffers
    take ES 3.0's sized formats (`ogles2_texture_hidden_sized`, stored as
    glTexStorage2D stores them), `DEPTH_COMPONENT24`,
    `DEPTH_COMPONENT32F` and `DEPTH32F_STENCIL8` (D32F in the tile buffer,
    its stencil an S8 image of its own, as Mesa's separate stencil);
    `glRenderbufferStorageMultisample` (stored single-sampled until stage
    C, `GL_RENDERBUFFER_SAMPLES` what was asked, logged once) and
    `glGetInternalformativ` (4 samples, none for integer formats); a
    32-bit float depth texture as a D32F target. The job: each target's
    internal type, bpp and clamp, the widest target's bpp (128 for RGBA32F
    and the RGBA 32-bit integers) in Mesa's tile sizes down to 16x16, pools
    for them, and each target's clear value packed in its internal type
    (`pack_clear`, the three clear-colour packets; Mesa's
    `v3d_tlb_clear`), a target cleared by the tile buffer not loaded. Draws:
    the fragment key's `f32_color_rb` for 32-bit float and integer targets,
    and with such a target Mesa's software blending (`software_blend`, each
    drawn target's pipe format, swizzle and blend state in the key,
    `vk_targets`), the tile buffer then not blending; a target without
    alpha blends with a destination alpha of 1 (a `BLEND_CFG` of its own,
    Mesa's `blend_dst_alpha_one`). Clears: ES3 contexts keep the clear
    colour unclamped; `glClearBufferiv`, `uiv`, `fv`, `fi` through the tile
    buffer per target; a partial one draws the clear quad confined to its
    draw buffer, but in a framebuffer with a 32-bit float or integer target
    (below) every target's box is filled by the CPU (`ogles2_texture_fill`,
    sRGB encoded) and depth and stencil are drawn by a program that writes
    no colour (`tools/clear_zs`). Reads: the RAM copy of every renderable
    kind is read back from the GPU (`unpack_wide`); `glReadPixels` takes
    ES 3.0's pairs (RGBA/FLOAT, RGBA_INTEGER with INT or UNSIGNED_INT,
    RGB10_A2's packed type), each the buffer's implementation read format.
    Also: `GL_SRC_ALPHA_SATURATE` as a destination factor in ES3 contexts;
    GLES2 contexts refuse ES 3.0's sized formats in glTexImage2D again (as
    1.3; item 8 had let them through). Tests: `m8_draw`'s RGBA32F, RGBA8I
    and R32UI at once (drawn, read, cleared whole and in the scissor box,
    blended in the shader), R8, RG8, SRGB8_ALPHA8, RGB10_A2,
    R11F_G11F_B10F, R16F, RG8 blended with GL_DST_ALPHA, DEPTH32F_STENCIL8
    with glClearBufferfi, rendered 128x128, 129x117 and 99x128 textures
    sampled, an RGBA8 and an R32I target's partial clears beside each
    other (`ogles2-m8-1-20261026-103218`: 25, 100, 103 of 103 three ways);
    the GLES2 drawing tests as before; dEQP-GLES3 (`ogles2-m8-2-20261026-
    103256` to `-104859`): `read_pixels` 48 of 48, `pbo` 54 of 54,
    `color_clear` 19, `fragment_out` 940 of 940, `shaders-builtin_variable`
    29 of 29, `fragment_ops` 3165 of 3174 (the 9 left need item 11's
    framebuffer targets), `texture` 4501 of 5895 and no failure, `fbo` 1157
    of 2075 (blits, layers, invalidation, the draw and read bindings,
    `GL_DEPTH_STENCIL_ATTACHMENT`: item 11; multisampling: stage C),
    `negative_api` 268 of 314 (item 11, transform feedback, program binary
    and `glCopyTexSubImage3D` left); dEQP-GLES2 as before
    (`ogles2-m7-1-20261026-112045` to `-112703`: `fbo` 709 of 709 again,
    `texture` 783 of 807 with the 24 cube map cases of the documented
    deviation, `negative_api` 246, `read_pixels` 8, `fragment_ops` 1923 of
    1923). **A trap that cost a day:** a fragment shader
    writing 16-bit floats into a 32-bit float or integer target (here the
    GLES2 clear quad, in dEQP-GLES3's
    `fbo.render.recreate_color.tex2d_rgba32f_*`) leaves the A1200 drawing
    wrong pixels in every later program until it is switched off; a reboot
    does not help (bisected by groups with `m7-4` after each). The draw
    path now refuses any draw whose fragment variant does not write each
    drawn target at its width (logged once), so neither a GLES2 program nor
    the closest variant of an ES3 one without a compiler can do it. Left:
    GLES2 (format 1) programs cannot draw into 32-bit float or integer
    targets (they get no variant of the width: stage C's request codes);
    (textures in `DEPTH32F_STENCIL8` have their stencil since: item 11's
    "Then"); the blend colour is still clamped when set; the
    built-ins for 32-bit targets are the CPU's fill and the no-colour
    program rather than precompiled variants.
11. **Framebuffers:** separate draw and read framebuffer bindings
    (`GL_DRAW_FRAMEBUFFER`, `GL_READ_FRAMEBUFFER`), `glBlitFramebuffer` in
    Mesa's `v3d_blit` order (`v3d_tlb_blit_fast`, `v3d_tfu_blit`,
    `v3d_tlb_blit`, `v3d_stencil_blit`, then a textured quad,
    `v3d_render_blit`, for scaling, filtering and scissored blits; Appendix
    B.3 gives each one's conditions). The default framebuffer is no
    resource Mesa's paths can take (dEQP-GLES3's 106
    `fbo.blit.default_framebuffer.*` and the scissored blits into it): a
    blit from it goes through `copy.c`'s path (the job finished, the TFU
    into a scratch texture, sampled flipped, `copy.c:9-16`); into its
    colour, a quad drawn in its open job; into its depth and stencil, which
    are neither loaded nor stored but across a mid-frame flush
    (`zs_save`, `job.c:107-114`), the region is drawn into a framebuffer
    object of the context's own over that save and the next job loads it.
    Stencil blits that scale (`fbo.blit.depth_stencil.*_scale`) follow
    `v3d_stencil_blit` (`v3d_blit.c:165-238`): the source's stencil sampled
    as an RGBA8UI (packed with depth) or R8UI texture, the destination's
    stencil drawn as a colour target of that format writing R only, so
    depth/stencil storage (UIF without XOR, `fbo.c:12-15`) gets texture and
    render-target views; scaled depth blits draw `gl_FragDepth` from the
    source with the depth built-in. `glInvalidateFramebuffer` and
    `glInvalidateSubFramebuffer` (as `EXT_discard_framebuffer`),
    `glReadBuffer`, `glDrawBuffers`, `glFramebufferTextureLayer`, the
    `GL_DEPTH_STENCIL_ATTACHMENT` point, ES 3.0's attachment queries
    (`fbo.c:1288-1334`: the default framebuffer's `GL_BACK`, `GL_DEPTH` and
    `GL_STENCIL`; on an empty attachment `OBJECT_NAME` 0 and
    `GL_INVALID_OPERATION` for the rest; the new `*_SIZE`, `COMPONENT_TYPE`,
    `COLOR_ENCODING` and `TEXTURE_LAYER` names; dEQP-GLES3's
    `fbo.api.attachment_query_empty_fbo`; since 2026-10-27 an image
    without storage answers sizes 0 and `COMPONENT_TYPE` `GL_NONE`
    (`att_specified`), and `GL_DEPTH_STENCIL_ATTACHMENT` both its sizes:
    `state_query.fbo`'s 4 failures, `m8_draw`'s attachment queries), and
    ES 3.0's completeness rules
    in ES3 contexts (`fbo.c`'s `status_of`; dEQP-GLES3's checker,
    `es3fFboCompletenessTests.cpp:179-240`): attachments of different sizes
    are complete and drawing covers their common area (no
    `FRAMEBUFFER_INCOMPLETE_DIMENSIONS`); `FRAMEBUFFER_INCOMPLETE_MULTISAMPLE`
    when single- and multisampled attachments mix; depth and stencil
    attachments, if both present, must be the same image, else
    `FRAMEBUFFER_UNSUPPORTED` (1.3 allows a `DEPTH_COMPONENT16` and a
    separate `STENCIL_INDEX8`). GLES2 contexts keep GLES 2.0's rules.

    **Done in part (2026-10-26, on the A1200).** The draw and read
    bindings (`ctx->read_fb`; `GL_FRAMEBUFFER` both, `GL_DRAW_FRAMEBUFFER`
    and `GL_READ_FRAMEBUFFER` one each, in ES3 contexts; names
    glGenFramebuffers did not return are bound as GLES2 allows, as Mesa
    does for ES), each entry on its target's framebuffer; reads
    (glReadPixels, glCopyTex*, the implementation read format) put the read
    binding in the draw binding's place while they run
    (`ogles2_fbo_read_begin`, `_end`), so their code is unchanged;
    `GL_DEPTH_STENCIL_ATTACHMENT` (both points); glFramebufferTextureLayer
    (a 2D array's layer, a 3D texture's slice: `face_gpu`'s address, the
    attachment's `face` 16 bits); glInvalidateFramebuffer as
    EXT_discard_framebuffer for either binding, glInvalidateSubFramebuffer
    checked and kept (as the specification allows); ES 3.0's completeness
    (attachments of different sizes complete, drawing their common area;
    `INCOMPLETE_MULTISAMPLE` from renderbuffers' sample counts; depth and
    stencil one image or `UNSUPPORTED`) and attachment queries (the
    default framebuffer's `GL_BACK`, `GL_DEPTH`, `GL_STENCIL`, the
    depth-stencil point, an empty one's `GL_NONE` and 0, sizes, component
    type, colour encoding, layer); deleting an object detaches it from both
    bindings. glBlitFramebuffer (`blit.c`) does colour on the CPU for every
    format: the source rectangle read back as floats or integers (sRGB
    decoded; the default framebuffer's bitmap too), nearest or bilinear
    per destination pixel with flips, the scissor box, pixels whose sample
    is outside the read framebuffer left alone, each draw buffer written
    (`ogles2_texture_write`: the RAM copy, sRGB encoded, and the GPU copy;
    `ogles2_display_write` for the bitmap), with ES 3.0's errors (integer
    against float, integers or depth with `GL_LINEAR`). `m8_draw`'s read
    and draw bindings, the depth-stencil point, a layer and a slice drawn
    and sampled, invalidation errors, blits scaled, mirrored, RGBA32F
    within the scissor box and from the default framebuffer
    (`ogles2-m8-1-20261026-122633`: 116 of 116 three ways); dEQP-GLES3 `fbo`
    1963 of 2075 (was 1157; `ogles2-m8-2-20261026-122716`),
    `fragment_ops.scissor` 26 of 26 (`ogles2-m8-2-20261026-121255`),
    `negative_api` 272 of 314; dEQP-GLES2's `fbo` 709 of 709 and
    `negative_api` 246 of 246 (`ogles2-m7-1-20261026-121331`, `-121532`).
    **Then (2026-10-26, on the A1200):** depth and stencil blits on the CPU
    (`fbo.c`'s `ogles2_fbo_blit_zs`): the renderbuffers' UIF images read
    and written through a texture view (`v3d_texture_load`, `_store`), byte
    by byte (D24S8's depth its upper three bytes, its stencil the low one;
    `DEPTH32F_STENCIL8`'s stencil its own S8 image), nearest texel with
    flips; the default framebuffer's through the depth and stencil it keeps
    across a mid-frame flush (`job.c`'s `ogles2_job_zs_view`; its rows top
    down), so only once something was drawn or cleared that frame, and not
    with 4x MSAA (logged). A `DEPTH32F_STENCIL8` texture has its stencil
    too: an S8 image per level beside the depth (`texture.c`'s
    `ogles2_texture_s8_surface`, made at the first use as a job's stencil;
    texels given with `glTexImage2D` keep their depth only). Invalidation
    as ES 3.0 programs use it: a draw or clear after it in the same job is
    stored again (`ogles2_job_begin` clears the job's discard mask), and the
    default framebuffer's depth or stencil alone keeps both (one D24S8
    image). A CPU clear of a 32-bit float target renders every open job
    first (a texture attached to two framebuffers). dEQP's
    `fbo.msaa.renderbuffer_resize` read RGBA8 pixels as `uint32_t`, wrong on
    a big-endian machine: `ports/deqp/patches/gles3/0001`. `m8_draw` 120 of
    120 three ways (`ogles2-m8-1-20261026-172503`: a `DEPTH32F_STENCIL8`
    texture's stencil across a read-back and as the stencil only, a
    renderbuffer given new storage while attached); dEQP-GLES3 `fbo` 2032
    of 2075 and none failing (41 not supported: formats ES 3.0 does not make
    renderable, multisampled textures; 2 quality warnings in
    `completeness.samples`; `ogles2-m8-2-20261026-173058`), `fragment_ops`
    3174 of 3174 (`-173806`), `negative_api` 273 of 314 (`-173748`; 287
    with item 8's rest and the blit's multisample errors: a multisampled
    renderbuffer is never drawn into by a blit, and read into the same
    format and rectangle only); dEQP-GLES2's `fbo` 709 of 709 and
    `negative_api` 246 of 246 (`ogles2-m7-1-20261026-175040`, `-175305`);
    `m7-4` after the runs. Left: multisampling (stage C), and
    the GPU paths for blits (Mesa's order above) where the CPU is slow.
12. **Smaller ones:** sync objects (`glFenceSync`, `glClientWaitSync`,
    `glWaitSync`: a fence is the library's job serial, `ctx->job_serial`, done
    when that job has rendered, not the GPU's 8-bit counters;
    `GL_SYNC_FLUSH_COMMANDS_BIT` flushes the open job), occlusion queries
    (`GL_ANY_SAMPLES_PASSED` and `_CONSERVATIVE`: the
    `OCCLUSION_QUERY_COUNTER` packet, read after the job; counters laid out as
    Mesa does, Appendix B.3; `GL_QUERY_RESULT_AVAILABLE` submits the job
    holding the query's last draw, as Mesa flushes before even a non-waiting
    check, `drv/v3d_query_pipe.c:234-240`), primitive restart (fixed index
    only: the draw packets' restart bit; the range scan skips the restart
    index, and the rebasing keeps it as the hardware's restart value of the
    index size, 32-bit 0xffffffff included), `glMapBufferRange` and
    `glFlushMappedBufferRange` (`EXT_map_buffer_range`), `glUnmapBuffer`,
    `glGetBufferPointerv`, `glCopyBufferSubData`, `glGetBufferParameteri64v`;
    `EXT_frag_depth` in GLES2 contexts (the extension string and its test: the
    compiler and the draw already handle depth writes). Until the query
    objects come, `glGetQueryiv(target, GL_CURRENT_QUERY)` answers 0 (no
    query can be active; `state.c`), and `GL_TRANSFORM_FEEDBACK_ACTIVE`
    and `_PAUSED` read false until stage C: the state reset asks for both.
    **Mapping done (2026-10-25, on the A1200):** `glMapBufferRange` (Mesa's
    checks and their order), `glFlushMappedBufferRange`, `glUnmapBuffer`,
    `glGetBufferPointerv`, `glGetBufferParameteri64v` and the mapping's
    `GL_BUFFER_ACCESS_FLAGS`, `_MAP_OFFSET`, `_MAP_LENGTH` (ES3 contexts).
    The mapping is the shadow, as `OES_mapbuffer`'s: what was written goes
    into the copies at the unmap, or at each flush with
    `GL_MAP_FLUSH_EXPLICIT_BIT`; `glBufferSubData` of a mapped buffer is
    `GL_INVALID_OPERATION` in ES3 contexts. `m8_es3`'s reads, writes, state
    and errors (on the A1200: they need `glBufferData`), `m8_draw`'s block
    written through a flushed mapping (`ogles2-m8-1-20261025-141310`).
    **Sync objects and occlusion queries (2026-10-25):** `sync.c`: a fence
    is the open job's serial, else the running render's, else signalled
    at once; signalled when no member has that job open or running;
    `glClientWaitSync` flushes the context's own job (with or without the
    flush bit: else it would wait forever) and waits any timeout out in
    full (another member's open job: `GL_TIMEOUT_EXPIRED`); `glWaitSync`
    validates only (the GPU runs jobs in order); the objects are the share
    group's, a list that checks a name before use. `query.c`: per context;
    the active occlusion query's counter address is in each job's binning
    list from its start (`ctx->oq_addr`, `job.c`) and at
    `glBeginQuery`/`glEndQuery` in the open one, off around the library's
    own copies and quad clears (`ogles2_query_pause`); the word zeroed at
    begin (a counter a job still writes is left to it), read after
    `CachePostDMA` once the query's last job has rendered;
    `GL_QUERY_RESULT_AVAILABLE` submits the context's open job first, as
    Mesa does. `GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN` begins and ends
    and answers 0 until stage C. `m8_draw`'s fences (unsignalled after a
    draw, flushed and waited for, signalled at once with nothing
    outstanding) and queries (a draw passes samples, a triangle off the
    picture none, an empty scissor box nothing drawn and none)
    (`ogles2-m8-1-20261025-184649`: 25, 93, 58 of 58; the GLES2 drawing
    tests as before, `ogles2-m7-4-20261025-184711`); dEQP-GLES3's
    `fence_sync` 10 of 10 and `occlusion_query` 62 of 62
    (`ogles2-m8-2-20261025-184450`, `-184530`). **Two traps:** a counter
    must be a group's first words: the hardware's groups are 16
    consecutive words on a 1024-byte boundary (Mesa's `V3D_OQ_GROUP_SIZE`),
    and an address past a group's 64 bytes is written elsewhere (each
    query's counter is the first word on the first 1 KB boundary of a 2 KB
    block); and the first draw of each pass sets the counter with its
    per-pass state (`draw.c`, `draw_state_configured`), which turned it off
    (now the active query's, `ctx->oq_addr`).
    **`glDrawBuffers` and `glReadBuffer` (item 11's, 2026-10-25):** ES
    3.0's `glDrawBuffers` is `EXT_draw_buffers`' entry; `glReadBuffer` sets
    a framebuffer object's read attachment (`read_buf`, which
    `glReadPixels` and the copies read: `read_attachment`) or the default
    framebuffer's `GL_BACK` or `GL_NONE` (`default_read_none`: reading
    then is `GL_INVALID_OPERATION`), with `GL_READ_BUFFER`. `m8_es3`'s
    errors and queries.
    **Primitive restart done (2026-10-24, on the A1200):**
    `GL_PRIMITIVE_RESTART_FIXED_INDEX` in ES3 contexts (`GL_INVALID_ENUM` in
    GLES2 ones; `OGLES2_CAP_PRIMITIVE_RESTART`); an indexed draw with it
    scans the indices in a loop of its own that skips the restart index
    (the branchless loops of other draws unchanged), writes it as the
    largest index of the type the GPU gets (also when `gl_VertexID` widens
    the indices to 32 bits) and sets the packets' restart bit (bit 31 of
    `INDEXED_PRIM_LIST`'s length). `m8_draw`'s strip ended by 0xFFFF and
    `m8_es3`'s state checks (`ogles2-m8-1-20261024-224815`: 15, 45, 18 of
    18 in each of the three drawing steps); the GLES2 drawing tests as
    before (`ogles2-m7-4-20261024-224826`). With it the vertex attribute
    part of `glu::resetState` passes; the next one, the rasterization
    state, stops at `GL_RASTERIZER_DISCARD` (stage C's;
    `ogles2-m8-2-20261024-224918`, 174 of 174 of `shaders-switch` with
    the patch).
    **Rasterizer discard done (2026-10-24, on the A1200):**
    `GL_RASTERIZER_DISCARD` in ES3 contexts (`OGLES2_CAP_RASTERIZER_DISCARD`):
    `glClear` and the draws do nothing while it is on (without transform
    feedback, stage C, a draw then has no effect; `draw_arrays` returns
    first; the copies' draws clear the caps). `m8_draw`'s clear and draw
    under it; with it the rasterization and multisampling parts of
    `glu::resetState` pass, and the texture part stops at the 2D array and
    3D textures (`ogles2-m8-2-20261024-232639`).
    **`EXT_frag_depth` done (2026-10-26, on the A1200):** listed in both
    kinds of context; the compiler already took `gl_FragDepthEXT` and the
    draw its depth write. `m8_draw`'s GLSL ES 1.00 program (`fragdepth`)
    writes 0.25 and 0.75 against a cleared 0.5 in an object with a depth
    renderbuffer (`ogles2-m8-1-20261026-183449`: 122 of 122 three ways);
    dEQP-GLES3 `shaders-fragdepth` 18 of 18 (`ogles2-m8-2-20261026-183332`).
    With it item 12 is done.
13. **Tests:** `m8_es3` grows per feature (package `m8-1`); dEQP-GLES3
    runs past its first case only once `glu::resetState`
    (`framework/opengl/gluStateReset.cpp`, after every case) raises no GL
    error in an ES 3.0 context (stage A item 6, 2026-10-23): the enables
    `PRIMITIVE_RESTART_FIXED_INDEX` and `RASTERIZER_DISCARD`; the buffer
    targets `COPY_READ`, `COPY_WRITE`, `PIXEL_PACK`, `PIXEL_UNPACK`,
    `UNIFORM` (with `glBindBufferBase` up to `MAX_UNIFORM_BUFFER_BINDINGS`)
    and `TRANSFORM_FEEDBACK`; `glBindVertexArray(0)`, `glBindSampler`,
    `glBindTransformFeedback`, `glDrawBuffers`, `glReadBuffer`; ES 3.0's
    pixel store (`PACK_`/`UNPACK_ROW_LENGTH`, `_SKIP_*`, `UNPACK_IMAGE_HEIGHT`,
    `_SKIP_IMAGES`); `TEXTURE_3D` and `TEXTURE_2D_ARRAY` bindings and the new
    texture parameters (`BASE_LEVEL`, `MAX_LEVEL`, `MIN_LOD`, `MAX_LOD`,
    `COMPARE_MODE`, `COMPARE_FUNC`, the four swizzles, `WRAP_R`);
    `FRAGMENT_SHADER_DERIVATIVE_HINT`; `GL_CURRENT_QUERY` and
    `TRANSFORM_FEEDBACK_ACTIVE` queries. The state alone, before each
    feature works, is the first step that lets the groups below run
    (**done 2026-10-25**: no error in the reset, patch `gles3/0001` gone;
    §1's hand-off lists the parts and the groups run without it);
    then dEQP-GLES3
    groups as their features land (`functional.vertex_array_objects`,
    `vertex_arrays`, `default_vertex_attrib`, `attribute_location`,
    `instanced`, `draw`, `buffer`, `ubo`, `samplers`, `texture` without its
    449 `texture.specification.*pbo*` cases, `fragment_out` (its 940 cases
    make their renderbuffers with `glRenderbufferStorageMultisample` and 0
    samples, `es3fFragmentOutputTests.cpp:281-282`, so that entry comes in
    stage B: 0 samples as `glRenderbufferStorage`, more refused until stage
    C), `fbo` without `fbo.msaa`, the 13 `fbo.completeness.samples` and the
    8 `fbo.invalidate.*msaa*` cases (those need stage C's pixel buffers and
    multisampled renderbuffers), `fence_sync`, `occlusion_query`,
    `primitive_restart`, `read_pixels`, `lifetime` without its 8
    `*transform_feedback*` cases; and the groups that need nothing of stage
    C, about 27,000 cases, so they test the shared code before 2.0 ships:
    `shaders` without its 120 `derivate.*msaa*` cases, `fragment_ops`
    (with 1,152 `blend.fbo_srgb`, sRGB targets that 2.0 offers as
    `EXT_sRGB`), `uniform_api`, `clipping`, `rasterization` without its 24
    `fbo.rbo_multisample_*`, `shader_api` without its 14 `program_binary`,
    `implementation_limits`, `polygon_offset`, `dither`, `color_clear`,
    `depth_stencil_clear`, `flush_finish`, `default_vertex_array_object`),
    from their own package
    (`m8-2`, Appendix B.5); in GLES2 contexts gl4es (`m6-1`) and Quake III
    through gl4es (`m6-2`). dEQP-GLES2 (the cases the extensions change,
    `fbo.completeness.renderable`, `fbo.render`, `state_query`, and its
    whole list) waits until all of ES3 is finished (2026-10-27, §1).

Done when: these dEQP-GLES3 groups pass on the A1200, GLES2 and the speed
figures unchanged; **release 2.0** with the GLES2 extensions (§1).

## 6. Stage C: ES 3.0 complete (2-3 weeks)

1. **Transform feedback:** `glTransformFeedbackVaryings` before the link (the
   varyings and buffer mode go with `V3DGLSL_LINK_ES3`; Mesa makes them the
   binning shader's used outputs, and that shader writes the buffers; its
   transform feedback specs go into the file, §3), `glBeginTransformFeedback`
   and friends, the specs and buffers in the control list, a flush after
   each draw that feeds back (Mesa: without it the GPU may hang), pause and
   resume, the primitives-written query, `GL_RASTERIZER_DISCARD`, and a
   buffer written by transform feedback and read later waiting for it
   (Appendix B.3 has the packets and Mesa's sequence).
   - **ES 3.0's draw rules** while feedback is active and not paused: indexed
     draws are `GL_INVALID_OPERATION` (Mesa, `main/draw_validate.c:510-540`;
     dEQP-GLES3 `es3fNegativeVertexArrayApiTests.cpp:430-462`); the draw's
     primitive mode must be the one `glBeginTransformFeedback` named; a draw
     that would write past the end of a buffer is `GL_INVALID_OPERATION`.
     So feedback never meets primitive restart or index rebasing, and the
     CPU knows the primitives written exactly (the count of the mode's
     primitives times the instances): the query and the next draw's buffer
     offsets come from that count, without Mesa's stall to read the GPU's
     counts back. (Mesa's per-draw offset leaves the instance count out,
     `v3dx_draw.c:1398-1402`, and no dEQP-GLES3 feedback case is instanced:
     the library counts the instances.)
   - **Rasterizer discard** also discards clears (Mesa skips them:
     `glClear` at `main/clear.c:182-183`, `glClearBuffer*` at `:372`, `:392`,
     `:485`, `:585`, `:619` and `:717-718`; dEQP-GLES3's
     `rasterizer_discard.*.clear_*`): the library's clears in the tile list
     (`ogles2_job_clear`) are skipped while it is on.
   **Written, on the host only (2026-10-27; not run on the A1200 yet, which
   was busy):** the compiler: a link request's bindings text carries the
   varyings after a line `XFBV` (the text the hash takes, below the
   bindings), so the port, `v3dglslc-remote`, the PC bridge and `SERVE`
   pass it unchanged; `apply_xfb` calls `glTransformFeedbackVaryings`
   before the link; `capture_tf` reads the driver's layout from
   `v3d_context(...)->prog.bind_vs` after the key-state draws (no Mesa
   patch); `v3dp_write` adds feature bit 0 and the `TRANSFORM_FEEDBACK`
   section (`v3dp/FORMAT.md`: the varyings, the strides, the specs with and
   without point size, the binning shader's outputs); `-b FILE` gives a
   command-line link state (test programs' `<name>.link`, `make
   test-v3dp`, `compare_v3dp.sh`: host and m68k 21 of 21 identical; the
   driver packs each spec's bytes into a `uint16_t`, so `capture_tf` takes
   the bytes, not the m68k's value of them). The binning variants then output the
   varyings, which needs no key logic in the library (Mesa keys them by
   the program, not by whether a draw feeds back). The library: `program.c`
   (`glTransformFeedbackVaryings`, `glGetTransformFeedbackVarying`, the
   program queries as given, as Mesa; `link_state` and the hash's `XFBV`;
   glLinkProgram and glUseProgram refused while an active object uses the
   program); `v3dp.c` reads the section; `xfb.c` (new): the objects, a
   context's own, holding the indexed bindings (`buffer.c` binds through
   `ogles2_xfb_bindings`; refs keep deleted buffers), begin, pause, resume
   and end with ES 3.0's errors, and per draw the specs and
   `TRANSFORM_FEEDBACK_BUFFER`s (the buffer's `words`, offset by the
   vertices written so far), `TRANSFORM_FEEDBACK_FLUSH_AND_COUNT` after,
   and at the binning list's end `PRIMITIVE_COUNTS_FEEDBACK` and the specs
   off; the draws' rules (mode, room, no indexed draw: GL_INVALID_OPERATION)
   and `GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN` counted on the CPU;
   `GL_RASTERIZER_DISCARD` with feedback: both facings off in CFG_BITS.
   `buffer.c`: a buffer transform feedback writes has its `words` current
   (`xfb_job`); every CPU access (sub-data, maps, copies, pixel buffers,
   indices, a draw's arrays before its job is built) renders and waits for
   that job and swaps the words back (`gpu_written`). Tests: `m8_es3`'s
   state and errors (119 of 119 under vamos), `m8_draw`'s `test_xfb` (a
   triangle fed back and read by mapping, the query; with rasterizer
   discard two triangles around a pause). A buffer fed back and read by
   the GPU in the same job: vertex and index reads go through the CPU,
   which renders the job first; a uniform block read by the vertex stage
   waits by Mesa's `FLUSH_TRANSFORM_FEEDBACK_DATA` and
   `WAIT_FOR_TRANSFORM_FEEDBACK` (2026-10-30, the remaining gaps' item 2).
   **On the A1200 (2026-10-27), right the first time:** `m8-1` 27, 132
   (`m8_es3` with the GPU, its transform feedback draws), 139, 139, 139
   (`m8_draw` with `test_xfb`), `ogles2-m8-1-20261027-161353`; `m7-4` 23,
   44, 33, 29 as at 1.3; dEQP-GLES3 with the PC compiling:
   `transform_feedback` 987 passed, 333 "NotSupported" and none failing
   (1320; 5 minutes), `rasterizer_discard` 51 of 51, and the transform
   feedback cases of `state_query` 37 of 37, `negative_api` 10 of 10 and
   `lifetime` 8 of 8 (`ogles2-m8-2-20261027-161555` to `-162246`). The
   333 fail to link on the limits the library gives, which are Mesa's V3D
   driver's (4 separate components, 64 interleaved, 16 vertex inputs), so
   they are "NotSupported" there too (`es3fTransformFeedbackTests.cpp:1035`).
   The whole of `negative_api` then: 307 of 316, its 5 failures stage C's
   (items 2 and 4) and 4 "NotSupported" (`EXT_draw_buffers_indexed`).
2. **Multisampled framebuffer objects:** `glRenderbufferStorageMultisample`
   with samples (stage B's entry, which took 0 only; 4x: storage of twice the
   width and height, the job in 4x mode with the tile size it needs;
   `GL_MAX_SAMPLES` 4; a request for 1 to 4 samples gets 4), resolve by
   `glBlitFramebuffer`: the tile buffer's 4x decimation for whole,
   unscissored, equal boxes of internal types 8 and 16F (Appendix B.3), a
   shader resolve otherwise (ES 3.0 blits honour the scissor: dEQP-GLES3's
   `fragment_ops.scissor.framebuffer_blit_*`). `glGetInternalformativ` gives
   the sample counts per format: 4 for every colour-renderable format but the
   integer and 32-bit float ones, and for every depth and stencil format
   (dEQP-GLES3's `state_query.internal_format` requires `MAX_SAMPLES` of each,
   `es3fInternalFormatQueryTests.cpp:103-117`, `:183-217`), none for the
   32-bit float ones (dEQP-GLES3's minimums allow 0 for RGBA32F, RG32F, R32F,
   RGBA16F and RGB16F, and require 4 for R11F_G11F_B10F, RG16F and R16F,
   `es3fFboTestCase.cpp:281-338`), and integer formats refuse samples in ES
   3.0 (`GL_INVALID_OPERATION`, ES 3.0.0's rule, which Mesa applies in 3.0
   contexts, `main/multisample.c:237-249`).
   **Done (2026-10-27), the resolve on the CPU:** 1 to 4 samples give 4
   (`GL_RENDERBUFFER_SAMPLES` 4, as Mesa's); none for the integer and the
   32-bit float formats (`glGetInternalformativ`, and `GL_INVALID_OPERATION`
   asked with samples). A multisampled renderbuffer's storage, colour (its
   hidden texture) and depth/stencil alike, is twice the width and height:
   every sample, each pixel a 2x2 square of them (Mesa's `msaa_scale` and
   its `txf_ms` lowering). `ogles2_fbo_target` sets the target's `msaa`
   and the tile size two steps smaller (Mesa's `v3d_choose_tile_size`, its
   table to 8x8); the job (`job_msaa`) is in 4x mode in both
   configurations and loads and stores every image with
   `V3D_DECIMATE_MODE_ALL_SAMPLES`; alpha to coverage and the rasterizer's
   four samples follow the job's mode; `GL_SAMPLE_BUFFERS`/`GL_SAMPLES`
   are the draw framebuffer's. `glBlitFramebuffer` resolves on the CPU, as
   its other blits: `blit.c`'s `read_box` reads the read buffer's box at
   twice the size (sRGB decoded to floats) and averages each pixel's four
   samples, as the tile buffer resolves in its 8-bit or 16F type (the
   decimating store, Appendix B.3, would need a whole surface and equal
   boxes; ES 3.0 asks for equal boxes, the scissor box still applies);
   depth and stencil take sample 0 (`zs_side`'s scale). `glReadPixels`
   and the `glCopyTex*` read a multisampled framebuffer as
   `GL_INVALID_OPERATION` (`ogles2_fbo_read_ready`). `m8_draw`'s
   `test_msaa`, 13 checks (an RGBA8 and a D24S8 renderbuffer of 4 samples:
   an edge's pixel half covered after the resolve, a second job over every
   sample kept with alpha to coverage, the errors). On the A1200 right the
   first time: `m8-1` 152 of 152 in each step, `m7-4` as before
   (`ogles2-m8-1-20261027-170300`, `ogles2-m7-4-20261027-170313`);
   dEQP-GLES3 `fbo.msaa` 41 passed and 29 "NotSupported" (8 samples, and
   the 32-bit floats; one is RGBA16F's 2 samples: the library lists only 4,
   as Mesa's V3D driver, so a count above a format's minimum not listed is
   NotSupported, `es3fFboTestCase.cpp:363-376`), `fbo.completeness.samples`
   13 of 13, `fbo.invalidate.*msaa*` 8 of 8,
   `rasterization.fbo.rbo_multisample*` 24 of 24, `negative_api.buffer` 38
   of 38, `state_query.internal_format` 35 of 35, `state_query.rbo` 5 of
   5, `shaders.derivate.*msaa*` 120 of 120 (`ogles2-m8-2-20261027-170352`
   to `-170610`). The `multisample` group needs a 4x default framebuffer
   (`rgba8888d24s8ms4`, the `gles3-multisample` list): item 5.
3. **Pixel buffer objects:** `GL_PIXEL_PACK_BUFFER`, `GL_PIXEL_UNPACK_BUFFER`
   for `glReadPixels` and texture uploads. They use the buffer's CPU copy:
   the library converts pixels on the CPU anyway (stage B item 1 keeps the
   copies in step).
   **Done in stage B** (`buffer.c`'s `ogles2_buffer_pixels`, for
   `glReadPixels` and every upload; dEQP-GLES3's `pbo` 54 of 54, §5 item
   10).
4. **The rest:** `glGetProgramBinary`/`glProgramBinary` (ES3 names),
   `glProgramParameteri`, everything left of Appendix A's ES 3.0 table.
   **Done (2026-10-27):** those three were all that was left: `api.txt`'s
   ES 3.0 block is now `feature GL_ES_VERSION_3_0`, the table has 274
   entries and no stub (`abi_order.txt` appended). The ES3 names are the
   OES functions in ES3 contexts (`program.c`); glProgramBinary, as
   glLinkProgram, refuses a program an active transform feedback uses;
   `GL_PROGRAM_BINARY_RETRIEVABLE_HINT` takes effect at the next link or
   binary, as Mesa's (`shaderapi.c:1452`, `:2566`; dEQP-GLES3
   `state_query.shader.program_binary`); the binary is the `.v3dp` file
   either way. `GL_EXT_conservative_depth` is listed in ES3 contexts: the
   compiler (Mesa, which offers it in ES 3.0) already took it, and dEQP-GLES3
   `negative_api.shader.redeclaring_gl_frag_depth` fails while the library
   does not list it. `m8_es3`'s `program_binary`, 12 checks (131 of 131
   under vamos). On the A1200: `m8-1` 27, 144, 139, 139, 139
   (`ogles2-m8-1-20261027-165553`); dEQP-GLES3 `negative_api.shader` 63 of
   63 and `state_query.shader` 48 of 48 (`ogles2-m8-2-20261027-165644`,
   `-165659`).
5. **dEQP-GLES3's must-pass lists** on the A1200: `gles3-main` (with
   `transform_feedback`, `rasterizer_discard`, `pbo`, `multisample`,
   `negative_api`, `state_query` and what stage B left out) and
   `gles3-multisample` (§3).
6. **SDL:** the SDL2 and SDL3 ports pass ES 3 requests to ogles2 with the
   tag's 30 or 31 (today `OS3_GLES2_Wanted` accepts major version 2 only,
   Appendix B.5); a request for 3.1 on 2.1 is refused by the library and
   the port reports it, and the ports need the 2.1 SDK.
   **Done (2026-10-27):** `OS3_GLES2_Wanted` takes ES 2.x and 3.x; the
   context asks for `OGLES2_CCT_PISTORM_ES_VERSION` 20, 30 or 31 (3.2 and
   later refused by the port); `OGLES2_CCE_UNSUPPORTED` becomes SDL's "this
   ogles2.library has no OpenGL ES 3.x contexts", and a library before 2.0,
   which ignores the tag, is caught by `GL_VERSION` (the context
   destroyed, SDL's error). `gles3test` in both ports (`ports/sdl*/tests`)
   and package `m8-4`: with the ES3 test build ES 3.0 given and its GLSL ES
   3.00 program drawn, 3.2 refused, 2.0 as before, SDL2's testgles2 (513
   fps); with a release build ES 3.0 refused with that message; all
   passing on the A1200, SDL2 and SDL3 (`ogles2-m8-4-20261027-170743`).

Done when: dEQP-GLES3 passes except documented deviations, as dEQP-GLES2
does; **release 2.1** with ES 3.0 contexts.

## 7. Stage D: ES 3.1 (5-7 weeks)

**Begun (2026-10-27): the ground.** `make ES31=1` (its own `B`,
`~/ogles3-build/m68k-es31`) builds a test library whose contexts are ES 3.1
(`OGLES2_ES31_CONTEXTS`; `OGLES2_ES_MAX` 31, so a request for 3.0 gets 3.1
there: ES3=1 builds keep giving 3.0 for dEQP-GLES3), "OpenGL ES 3.1" and
"OpenGL ES GLSL ES 3.10", `ogles2_es31` and `ogles2_es31_entry` beside the
ES 3.0 ones. The compiler already takes GLSL ES 3.10 (`textureGather`
included; compute shaders are item 1's). dEQP-GLES31: `MODULE=gles31
ports/deqp/build.sh` (no `accuracy` or `performance` directories, `tgl45*`
left out; the platform takes ES 3.1 configurations, `glw::initES31`),
package `m8-3` (an ES31 build, its own must-pass group lists from
`gles31-main.txt`; `run_pc.sh --package m8-3`). Its first run stopped at
the first case: `glu::resetState` sets ES 3.1's state, so that state came
first, each piece with its errors and queries (the GPU side with its item):
the `GL_DRAW_INDIRECT_BUFFER`, `GL_DISPATCH_INDIRECT_BUFFER`,
`GL_SHADER_STORAGE_BUFFER` and `GL_ATOMIC_COUNTER_BUFFER` targets, the
storage (32) and atomic counter (16) buffers' indexed bindings (offsets at
4, `buffer.c`'s `ranges`; `glGetIntegeri_v`/`64i_v` through one
`indexed`, and `ogles2_indexed_query` for the rest), `glGetBooleani_v`;
`GL_SAMPLE_MASK` and `glSampleMaski` (one word; the job's `SAMPLE_STATE`
mask takes it with 4x MSAA, `draw.c`); `GL_DEPTH_STENCIL_TEXTURE_MODE`;
the `GL_TEXTURE_2D_MULTISAMPLE` target (bound, swizzle and levels, no
sampler state, base level 0; storage with item 4); `glBindProgramPipeline`
of 0 (pipelines with item 5); the image units (`glBindImageTexture` with
ES 3.1's errors in Mesa's order, 256 units, the `GL_IMAGE_BINDING_*`
queries, a deleted texture unbound); ES 3.1's limits (`state.c`'s
`es31_limits`, `v3dglslc -L`'s; `tests/m8_es31/check_limits.sh`: 44
identical). The table: `api.txt` lists ES 3.1's entries as they come (4
so far). Test `m8_es31` (state-only: 26 of 26 under vamos; under vamos
nothing that uploads or calls `glBufferData`, which read the Pi's timer,
0xF2003004). Then dEQP-GLES31 `info` 6 of 6 and `state_query` as a work
list (311 pass, 288 fail, 732 not supported: ES 3.2's extensions and the
like): `texture_level` 190 (`glGetTexLevelParameter*`, item 4),
`internal_format` 54 (ES 3.1's sample counts, item 4), `vertex_attribute_binding`
24 (item 5), the rest a case or a few each (pipelines, compute,
framebuffer defaults). `compile_bridge.py` turns TCP keepalive on: after
the A1200's reset it waited on a dead link and every compile fell back to
the A1200's own compiler.

**Then (2026-10-27):** item 5's vertex attribute binding (below), item
4's `glGetTexLevelParameter*` and ES 3.1's sample counts, item 6's
framebuffer parameters (state only; drawing without attachments to come).
Package `m8-5` (an ES31 build: `m8_es31` with the GPU, its limits, and
`m8_draw` in a 3.1 context, whose ES 3.1 draws run only there): 47 of 47,
limits identical, 155 of 155. dEQP-GLES31 `vertex_attribute_binding` 31
of 31, `state_query` 556 passed and 43 failed (multisample textures 32,
item 4; compute and separate shader objects the rest).

**Compute (2026-10-27), items 1, 2 and 6 begun.** The compiler writes
compute programs (feature bit 2, stage 5 variants: the common key and prog
data, shared size, local size; `V3DGLSL_LINK_COMPUTE` and
`_COMPILE_COMPUTE`, `.comp` arguments; its default variant from one
dispatch with the blocks bound, `dispatch_key_state`) and storage blocks
(feature bit 1, `STORAGE_BLOCKS`; buffer variables in `UNIFORMS` with
their places, flags2 bit 1, and their top-level arrays in the block);
Mesa patch 0016 lets `prog_cache.c` hash the compute key's odd size on
the 68k; `compare_v3dp.sh` 22 of 22 identical with `es31cs.comp`. Atomic
counters and images are refused before the key-state draw or dispatch
(the driver read their unbound slots: the host compiler crashed). The
library: `ogles2_compile_compute*`, compute shaders in programs (a compute
shader links alone; draws refuse a compute program), the reader's compute
variants and recipe types (`SSBO_OFFSET`, `GET_SSBO_SIZE`,
`NUM_WORK_GROUPS`, `SHARED_OFFSET`), `v3dcore/hw/v3d_csd.c` (the
kernel's CSD registers and clean sequence; completion polled), and
`compute.c`: `glDispatchCompute` and `glDispatchComputeIndirect`
synchronous (the open job rendered first, the dispatch waited for under
the GPU lock after `take_gpu`, so `glMemoryBarrier` and
`glMemoryBarrierByRegion` only check their bits), the configuration words
as `v3d_launch_grid` (one work group a supergroup), the uniform stream
in the context's own GPU memory, storage buffers as their words
(`ogles2_buffer_storage`; `cs_written` makes the CPU and draws copy them
back, as transform feedback's), shared variables for every work group
that can be in memory at once (`shared_groups`: the dispatch's, at most
2^(16 - local index bits)), a dispatch refused (logged) with a storage
block without a buffer or with textures (not yet at this point). Done
since, below: robust storage, image and shared access (Mesa patch 0017),
textures in compute shaders, atomic counters, images. Item 6's program interface queries
(`glGetProgramInterfaceiv`, `glGetProgramResourceIndex`, `_Name`, `iv`,
`_Location`, Mesa's names and properties: unsized arrays named `[0]` with
size 0; a storage block's stages from the stage maps, Mesa leaves its
`stageref` 0). `m8_draw`'s `test_compute` (8 checks: 4 groups of 16 into
a storage buffer, indirect, the errors, the queries): `m8-5` 47 of 47,
163 of 163. dEQP-GLES31 `compute.basic` before the queries: 1 of 41 (the
rest stopped at the missing queries, images and atomic counters failed
to compile). **The A1200's freezes (found 2026-10-27):** after runs with
dispatches the whole machine froze some minutes later, idle (19:49's
`m8-5`, frozen at 20:00; the station's own log, `amictld.log`, shows no
request after), and again within minutes of each warm reset until it was
switched off: what a warm reset keeps (Emu68, below the Amiga's RAM, and
the GPU) was hit, not AmigaOS. The cause: `compute.c` had CFG3's two
supergroup fields swapped (`WGS_PER_SG` is bits 11:8, `BATCHES_PER_SG_M1`
19:12, Mesa's `common/v3d_csd.h`), so each dispatch described 16 work
groups a supergroup of two batches against `CFG4`'s total. Results were
right in the tests, the machine not. Now as Mesa with one work group a
supergroup, and a dispatch of more than 2^32 batches is refused (logged).
After the fix: `m8-5` 47 of 47 and 163 of 163, dEQP-GLES31
`compute.basic` 29 of 41 (the rest images and atomic counters: 8 fail
to compile, 2 not supported), and the A1200 up 20 minutes after them.

**Then (2026-10-27): bounds checks, atomic counters, storage in fragment
shaders.** Mesa patch 0017 (`v3d-robust-storage-shared-images`): a stage
with storage buffers or shared variables gets `robust_storage_access` in
its key, one with images `robust_image_access` (GLES2 keys unchanged), and
V3D's `should_lower_robustness` takes the shared-memory intrinsics too:
`nir_lower_robust_access` drops a storage store out of range (predicated
on `GET_SSBO_SIZE`, the bound range's size) and moves a shared access out
of range to offset 0, inside the work group's array (GL's robust rules:
the memory stays the program's). The library computes no such key: a
draw-time key starts from the program's own variant's bytes. Test
`es31oob.comp`, `m8_draw`'s `test_compute_bounds`. Atomic counters: the
compiler writes them (feature bit 3, `ATOMIC_BUFFERS`; a counter is a
`UNIFORMS` entry with flags2 bit 2, its buffer and offset; Mesa makes each
buffer the stage's storage slot after its blocks, at base + binding, which
the stage's storage map gives as 0x8000 | binding; the base is the linked
program's `num_ssbos`, which the lowering does not raise); the key-state
draw and dispatch bind atomic counter buffers too (unbound, the driver read
a NULL slot: the host compiler crashed); the library takes the range bound
at `GL_ATOMIC_COUNTER_BUFFER` binding b (`ogles2_buffer_atomic`), answers
the `GL_ATOMIC_COUNTER_BUFFER` interface, `GL_ATOMIC_COUNTER_BUFFER_INDEX`,
`GL_ACTIVE_ATOMIC_COUNTER_BUFFERS`; a counter has no location. Storage
buffers and atomic counters in fragment shaders (Mesa's limits give the
fragment stage 16 of each, the vertex stage none): the reader takes the
storage recipe types in fragment variants, `draw.c`'s `draw_storage` the
range (none: size 0 at the zeroed block, every access dropped by the
bounds checks), the buffer marked written by the open job as transform
feedback's are (`ogles2_buffer_storage_draw`; the CPU's next access waits
and copies the words back), and such a job is never left running and
cleans the GPU's caches after its render under the lock (`job_storage`,
`after_render`; Mesa's `needs_flush`). Tests `es31ac.comp`
(`test_atomic_counters`: 64 increments, each value given once) and
`es31frag` (`test_fragment_storage`: 4096 fragments counted, each storing
its count in its pixel's word). `m8-5` 47 of 47, 166 of 166 (before the
fragment test); dEQP-GLES31 `compute` 183 of 195 (the 12 left images:
compile refused, `OES_shader_image_atomic` not offered; the 4
`atomic_counter_*` had run on a compiler from before atomic counters:
`compile_bridge.py` now restarts its compiler when the file changes),
`atomic_counter` 285 of 298 (12 dispatches of thousands of atomic
operations on one counter reset as stuck: the CSD's wait is now a
watchdog on progress, `CURRENT_CFG4`, whole seconds without it); after
it `atomic_counter` 298 of 298, `compute` 187 of 195 (the 8 left
images), `m8-5` 167 of 167.

**Then (2026-10-27): indirect draws, explicit uniform locations,
`glProgramUniform*`.** Item 3: `glDrawArraysIndirect` and
`glDrawElementsIndirect` read the command on the CPU
(`ogles2_buffer_draw_indirect`) and make the direct draw (instances,
base vertex); ES 3.1's errors in Mesa's order (mode and type, vertex
array object 0, an enabled array in client memory, transform feedback
drawing, an offset not a word's `GL_INVALID_VALUE`, no buffer or a command
past its end, a negative offset among them, `GL_INVALID_OPERATION`); a
command with counts past `GLsizei` or a reserved word not 0 draws nothing
(logged). Item 6's explicit locations: the compiler writes Mesa's
`UniformRemapTable` (format 2 section 13, `UNIFORM_LOCATIONS`: per location
the uniform, an inactive explicit one, or none), and the library numbers
locations by it when present (gaps `GL_INVALID_OPERATION`, an inactive
explicit location ignored, an atomic counter's location -1 by name as
Mesa's); so block members now have none, as GL wants. Item 5's
`glProgramUniform*` (33 entries): `glUniform*`'s with the program made the
target for the call. `m8_draw`'s `test_indirect` (6 checks) and
`test_uniform_locations` (5): `m8-5` 178 of 178. **Open:** dEQP-GLES31's
first `draw_indirect` case, `draw_arrays_indirect.first.first_1`, restarts
the A1200 by itself (21:59, 22:31, 22:57, 23:23; no alert recorded, so
below AmigaOS; the disk loses the run's last writes, results included, so
the station's and the library's logs show nothing of it). Its first
program was compiled on the PC at 21:59, then the machine went down. A
run of it on the A1200's own compiler (the bridge had died with the 21:59
crash, unnoticed: `v3dglslc-remote` says "no bridge") had the compiler
busy on that one program for over 15 minutes. `m8_draw`'s own indirect
draws pass; the difference is not known yet. Tools for it: `m8_draw`
skips tests named in `ENV:M8_SKIP`, `cmd/pistat` also prints exec's last
alert; the station returns a job's output only when it ends.
Bisected one case at a time on 2026-10-27 (23:50, the bridge working):
`negative.command_bad_alignment_1` passes, `points.single_attribute` (an
indirect draw of points) passes, `first.first_1` restarted the A1200
again (fifth time). **Where to go on (2026-10-28):** run the other
`draw_arrays_indirect` cases singly (`triangles.*`, the other `first.*`),
then compare `first_1`'s spec (triangles, two buffer attributes, the first
a 4-float array read as vec2, first 1, 1/5/25 primitives, a vertex array
object, a 256x256 window) with `m8_draw`'s `test_indirect` and grow that
test towards it until the A1200 restarts; then the cause. Then dEQP's
`draw_indirect` and `uniform_location` groups, `ssbo`,
`program_interface_query`, and items 2 (images), 4 and 5.
`ports/deqp/run_pc.sh` now never compiles on the A1200 (`v3dglslc-remote
NOFALLBACK`: without the bridge a compile fails) and does not start
without a `compile_bridge.py` process (the bridge had died unnoticed at
21:59, and the A1200's compiler then sat on one program for 20 minutes).
**Then (2026-10-28): `layout(binding)` of samplers, uniform locations'
limit.** The compiler writes the units samplers and images start with
(format 2 section 14, `OPAQUE_UNITS`, from Mesa's storage; `bind_samplers`
now puts back the program's own units after its key-state draws, where it
set 0) and the library starts `sampler_unit` there (the units started at 0,
whatever `layout(binding)` said). `GL_MAX_UNIFORM_LOCATIONS` is 4096 in the
library and in `v3dglslc`'s context (Mesa's 81852 made dEQP's
`uniform_location.min_max` programs' location tables too big to write; a
larger location now fails to compile, as GLSL wants). `m8-5` 47 of 47, 181
of 181; dEQP-GLES31 `uniform_location` 341 of 341 (19 not supported: ES
3.2), `layout_binding` 84 passed, 20 failed (all images, item 2), 64 not
supported (tessellation, and too few uniforms for some negative cases).
**Then (2026-10-28): images (item 2), samplers in compute shaders.** The
compiler binds a 1x1 RGBA8 texture at each image unit the program's stages
read (`Program->sh.ImageUnits`) before its key-state draw or dispatch
(`bind_images`; the code depends on none of it, the format qualifier is the
shader's), and no longer refuses images; the file marks an image uniform
(`UNIFORMS` flags bit 3, its sampler words its image index per stage, its
units `OPAQUE_UNITS`'). The library: recipe types `IMAGE_TMU_CONFIG_P0` (8)
and `IMAGE_WIDTH` to `_ARRAY_SIZE` (22-25) in draws and dispatches;
`texture.c`'s `ogles2_image_state` makes the image's own texture state
(Mesa's `v3d_create_image_view_texture_shader_state`: the unit's level
alone, every layer or the bound one, the unit's format, no swizzle) and
`ogles2_image_size` its sizes; a unit without a usable image (no texture,
level or layer past it, another texel size: ES 3.1 8.22) reads the
fallback with sizes 0, so the bounds checks (Mesa patch 0017) drop every
access. A shader that may store marks the level rendered (the RAM copy is
read back when needed); a draw's job is a storage job (cleaned after its
render), and a texture records the job (`img_serial`), which `sync` renders
and waits for before it reads back. Image uniforms are `K_IMAGE` in
`program.c`: `glGetUniformiv` answers the unit, `glUniform*` is
`GL_INVALID_OPERATION`. `GL_OES_shader_image_atomic` in ES 3.1 contexts
(the compiler has it). Compute dispatches sample textures now (dEQP checks
float images that way): `TMU_CONFIG_P0`/`P1` and `TEXTURE_*` from
`ogles2_texture_state`, the records copied into the dispatch's stream
memory, and the `.v3dw`'s compute variant when a sampler reads 32 bits; a
compute link request (`V3DGLSL_LINK_COMPUTE`) now writes the `.v3dw` too
(the library has no compute source to compile one from later). Uniform
array sizes are 32 bits in the library (a buffer variable's array can pass
65535: `compute.basic.*_large`). `m8_draw`'s `test_images` (`es31img.comp`:
loads an R32UI image, stores RGBA8, `imageSize`, a store past the edge
dropped, the unit queries). `m8-5` 47 of 47, 183 of 183; dEQP-GLES31
`compute` 195 of 195, `layout_binding` 104 of 104 (64 not supported),
`synchronization` 104 of 104, `image_load_store` 618 passed, 4 failed, 125
not supported (texture buffers, `GL_EXT_texture_buffer`, ES 3.2). The 4
were `{2d,cube}.atomic.exchange_r32f_{result,return_value}`, whose values
read back 4097 as 4096 and 16385 as 16384, as through a half float.
**Fixed (2026-10-28):** the exchange was right, the readback was not:
dEQP reads float images with a compute shader's `texture()`, and the
compiler made its key-state textures (the RGBA32F ones that set
`sampler_is_32b`) only for draws (`make_target`), so a compute program's
key dispatch sampled texture 0, Mesa's fallback, and its `.v3dw` held the
16-bit variant again (2D and cube samplers; the other kinds' textures are
made on demand, so `2d_array` and `3d` passed). `dispatch_key_state` makes
them first. `m8_draw`'s `test_images_r32f` (`es31tex32.comp`,
`es31xchg.comp`: an R32F texture of 1, 4097, 8193, 16385 sampled whole,
`imageAtomicExchange`'s returns and stores whole); `image_load_store` 622
of 622. **Trap:** the A1200's program cache keeps a compute program's
`.v3dp` from before a compiler change (no `.v3dw` then): delete
`Stuff:amictld/work/ogles2-m8-3/cache/#?` after such a change.

**Fixed (2026-10-28): the draw_indirect restarts were a double free.**
`m8_indirect` (package `m8-6`: dEQP's draws in a 256x256 window, its
shader `es31di`, random data, an indirect buffer made and deleted per
draw; `ARGS` switch the parts off; stage lines and iterations in
`RAM:deqp-progress.txt` for the watcher) restarted the A1200 within
seconds every time, the alert `0100 0009` (exec, `AN_FreeTwice`). ES 3.1's
attribute binding code released a buffer twice: `glVertexAttribPointer`
(and `glBindVertexBuffer`) released the binding's old buffer after
`vab_refresh` had released the attribute's reference to the same one, so
a buffer deleted while an unbound vertex array object held it (dEQP's
draw tests delete theirs every iteration) was freed, then freed again;
`vab_refresh` could also list a buffer twice (two attributes on one
binding). Now every dropped reference goes into one list, each buffer
once, released after all changed (`vab_refresh`'s `prev`); a transform
feedback object's bindings likewise (`xfb.c`'s `drop_refs`). The bug came
with item 5 (2026-10-27) and touched every context with vertex array
objects. `m8_draw`'s `test_vao_orphans` (50 rounds of it); `m8_indirect`
1500 iterations, no alert. dEQP-GLES31 `draw_indirect` then ran whole but
for `compute_interop.large.drawelements_separate_grid_1000x1000_drawcount_5000`:
5000 draws of 1200 indices in one frame, about 24 MB in the state buffer,
which doubled at every grow and kept every block until the frame ended
(4 + 8 + ... + 64 MB): `GL_OUT_OF_MEMORY`, after which dEQP aborted the
run. `v3d_cl_claim_grow` doubles up to 8 MB blocks now, then stays there
(a new block holds new claims only: nothing is copied). 16
`compute_interop.large` cases need a larger `GL_MAX_SHADER_STORAGE_BLOCK_SIZE`
than Mesa's V3D gives (not supported, as on Mesa). Last,
`negative.client_command_array`: a client pointer with no indirect buffer
bound got `GL_INVALID_VALUE` (not a word's offset: dEQP's array is
aligned on a PC, not always on the 68k) where dEQP expects
`GL_INVALID_OPERATION`; the missing buffer is checked first now (ES 3.1
orders neither). dEQP-GLES31 `draw_indirect` 203 of 203 (18 not
supported), no restart; `debug.negative_coverage.get_error` 430 of 430
again; dEQP-GLES3 `vertex_array_objects` 10 of 10 (package `m8-2`'s
`Run-M1` takes `PROGRESS` and `SOURCES` as `m8-3`'s, so the watcher runs
dEQP-GLES3 too). `m8-1` needed a 1.x compiler in `~/ogles2-build` only to
make `es3old`'s format 1.0 file at each build (the library uses one
compiler for every context); the file is kept in
`tests/a1200/m8-1/oldcache/` now (made once by 1.3.2's host compiler;
`build.sh` checks the sources' SHA-256 sums it was made from). `m8-1`: the
smoke test, `m8_es3` 27 and 144, `m8_draw` 152 of 152 three ways (the
format 1.0 file refused and replaced).

**Before that (parked 2026-10-28):** further runs singly: `triangles.single_attribute`
and `points.single_attribute` pass; `triangles.multiple_attributes` and
`first.first_1` restart the A1200, often but not every time, more often
while the SD card is written (a background `Copy` on Stuff: is enough;
the library's log on the FAT card `AMIGAPC:`, dEQP's in `RAM:`: it passed
twice and crashed once). Not the cause: the depth and stencil save at a
mid-frame flush (probe `Z`, below, still crashed), the library's log
(nothing of the library's written, still crashed), the indirect command
(direct `glDrawArrays` of the same layout in `m8_draw`'s `test_vao2`
passes, under disk load too). The crashing cases' first attribute is 4
floats a vertex read as a `vec2`, a second array 2 floats; dEQP draws 1,
5 and 25 random triangles (many past the screen: clipped) into a 256x256
window, its shader `glsDrawTest`'s (`gl_Position` z 1.0, `gl_PointSize`).
No alert recorded: below AmigaOS (the GPU or Emu68). Next attempt: a test
of exactly that (the window, the shader, random large triangles) to make
it happen on demand, then narrow it. Meanwhile dEQP's `draw_indirect`
runs leave out those cases. New for it: probe `Z` (`ENV:OGLES2/Probe`:
depth and stencil not kept across a mid-frame flush); the sync-logging
builds no longer write their log file inside a bitmap lock
(`ogles2_log_hold`, `ogles2_display_lock`).
`cmd/pistat` (the Pi's temperature, throttling and clocks, through the
firmware only) ruled out heat and power: 51 C, no flags. **Trap:** a
freeze after GPU work that comes back after warm resets needs a power
cycle; the station's log (`Stuff:amictld/amictld.log`) shows when it
stopped.

1. **Compute shaders.** The largest single piece:
   - `v3dcore`: a CSD submission path beside the binning/render one, under
     the same GPU lock (`v3d_gpu_lock.c`): the registers and the start, wait
     and timeout sequence of the kernel's `v3d_csd_job_run`, modelled on
     `v3d_tfu.c` (Appendix B.4), and the cache clean after it; each
     dispatch is waited for under the lock, as the TFU's `run` is
     (`v3d_tfu.c:107-136`), so compute jobs run one after another as in
     Mesa: `CSD_STATUS` bits 1:0 (current and queued dispatch) clear before
     the configuration is written, then the wait until the completed-jobs
     count (8 bits, wrapping) changes, then the clean;
   - the compiler: compute programs in the file (`v3dp_writer.c` accepts
     only vertex and fragment variants now), compiled by a dispatch in the
     fake device (Appendix B.1), and compute variants by key (the compute
     key carries `sampler_is_32b` from the compute stage's textures,
     `v3d_update_compiled_cs`), computed per dispatch as stage A computes
     them per draw;
   - the reader: the compute recipe types (`QUNIFORM_NUM_WORK_GROUPS`,
     `_WORK_GROUP_SIZE`, `QUNIFORM_SHARED_OFFSET`, `_SHARED_SIZE`; GL uses no
     `_WORK_GROUP_BASE`);
   - the library: `glDispatchCompute` (the CSD's configuration words as
     Mesa's `v3d_launch_grid` computes them; nothing dispatched for a zero
     count; a dispatch whose batch count would not fit `CFG4`'s 32 bits,
     over 2^32 batches, is split along z: the shader reads its work group
     id from the dispatch's payload (`nir_to_vir.c:3832-3844`), and whether
     the configuration words' offset fields reach it is unverified; if
     not, compute shaders are compiled with a work group base, Mesa's
     `load_base_workgroup_id` (`QUNIFORM_WORK_GROUP_BASE`, `:3847-3856`, as
     Mesa's Vulkan driver does for its dispatch base), and each part
     writes its base; Mesa's GL driver never splits),
     `glDispatchComputeIndirect` (the CPU reads the counts from the buffer
     bound to `GL_DISPATCH_INDIRECT_BUFFER` once the jobs writing them are
     done, as `v3d_launch_grid` does);
     shared memory per dispatch: the shader's size times the work groups
     that can be in memory at once, computed in 64 bits (Appendix B.4: the
     compiler masks the work-group-in-memory index, so at most 2^(16 -
     local invocation index bits) groups for groups of more than one
     invocation; Mesa allocates size times all work groups in 32 bits);
     `GL_OUT_OF_MEMORY` when the block cannot be had; a dispatch first
     flushes and waits for the jobs that write what it reads (a texture
     rendered to, a buffer fed back) and those that read what it writes, as
     Mesa's `v3d_predraw_check_stage_inputs` does (`drv/v3dx_draw.c:134-200`).
2. **Shader storage buffers, image load/store, atomic counters** (Mesa
   lowers atomic counters to storage buffers: an atomic counter buffer is
   the stage's storage slot `num_ssbos + binding`,
   `st_atom_atomicbuf.c:77-91`, recorded in the file, §3): the recipe types
   for their addresses and sizes (Mesa's `QUNIFORM_SSBO_OFFSET`,
   `_GET_SSBO_SIZE`, `QUNIFORM_IMAGE_*`), the buffers' GPU copies (stage B
   item 1, which also covers CPU writes into a buffer the GPU wrote), the
   `GL_SHADER_STORAGE_BUFFER` and `GL_ATOMIC_COUNTER_BUFFER` targets and
   their indexed bindings, `glBindImageTexture`, `glGetBooleani_v`, the
   image formats (all of ES 3.1's), and `OES_shader_image_atomic` (Mesa
   offers it in every ES 3.1 context, `main/extensions_table.h:488`; it
   gates dEQP-GLES31's image atomic cases,
   `es31fShaderImageLoadStoreTests.cpp:2193-2195`). An image binding gets a
   texture state record of its own: the unit's format, its one level and
   its layers (Mesa's `v3dx_state.c:1372-1394`; the 264
   `image_load_store.*.format_reinterpret` cases bind an image in another
   format than its texture's), not the texture's cached ones.
   - **The cache clean** after a job whose shaders write storage buffers,
     images or atomic counters (the file says which; prog data's
     `tmu_dirty_rcl` is also set by register spills,
     `vir_register_allocate.c:682`, and GLES2 programs that spill must not
     pay for cleans), before any later job may read the memory: such a
     render is not left running (`may_defer`), or the next submitter runs
     the clean under the GPU lock before it submits (`take_gpu`,
     `ogles2_job_finish`); the kernel cleans before it signals completion
     (`v3d_gem.c`).
   - **`glMemoryBarrier` and `glMemoryBarrierByRegion`** end the open job
     when it has such writes (then the clean), whatever the bits: within one
     job all binning comes before any rendering, so a later draw in the same
     job cannot see an earlier draw's stores. Mesa acts on the shader
     buffer and image bits only (`drv/v3d_context.c:94-114`) because it
     tracks each job's writes (`v3dx_draw.c:1200-1220`), which ogles2 does
     not; the CPU-side bits are covered by stage B item 1's waits too.
   - **Image stores mark the texture's RAM copy stale** per level and layer,
     as rendering into a texture does now (`texture.c`'s `rendered`, set
     from `fbo.c:1166-1180`), so renaming, `glGenerateMipmap` and partial
     uploads never use stale texels.
   - **No MMU:** the V3D's MMU is unused (`v3d_regs.h:191-194`), so a store
     outside its buffer or image lands in AmigaOS memory. Programs with
     storage blocks, atomic counters or images get `robust_storage_access`
     and `robust_image_access` in their keys (`v3d_compiler.h:373-376`):
     Mesa's compiler then keeps such accesses inside their buffers and
     images (`should_lower_robustness`, `vir.c:1871-1893`). Mesa sets them
     only for a robust context (`drv/v3d_program.c:594-595`;
     `robust_image_access` never), so a Mesa patch (as 0014) sets both for
     such programs, the library's key computation the same (GLES2 keys
     unchanged), and adds shared memory's intrinsics to that filter (NIR's
     `nir_lower_robust_access` has them; V3D's filter leaves them out). A
     binding with no buffer or image has size 0 at a valid dummy address,
     so the checks drop its stores. What it costs is measured. Local arrays
     indexed with a variable may live in scratch memory, whose stores have
     no bounds check (`nir_lower_vars_to_scratch`, `vir.c:2043`): a risk
     (§8).
3. **Indirect draws:** `glDrawArraysIndirect`, `glDrawElementsIndirect`.
   The library's draws need the vertex count and index range on the CPU:
   it converts and copies the attributes and indices per draw (§2), and its
   buffers' GPU copies are swapped per 32-bit word, which scrambles 16-bit
   indices and 8- and 16-bit attributes. So the library reads the command
   (`DrawArraysIndirectCommand`, 16 bytes; `DrawElementsIndirectCommand`,
   20) from the buffer on the CPU, once the jobs writing it are done (and
   `CachePostDMA`), and makes the direct draw it describes, base vertex and
   instance count included, as `glDispatchComputeIndirect` does (item 1).
   The hardware's indirect packets (Appendix B.4) would need the vertex and
   index data in the GPU's form across whole buffers; they are a later
   optimisation for draws whose attributes and indices are all 32-bit.
   ES 3.1's rules: `GL_INVALID_OPERATION` without a vertex array object
   other than 0, with a client-side array, without a buffer bound to
   `GL_DRAW_INDIRECT_BUFFER`, or with a command outside that buffer;
   `GL_INVALID_VALUE` for an offset that is not a multiple of 4
   (dEQP-GLES31's 13 `draw_indirect.negative` cases, `es31fDrawTests.cpp`).
4. **Textures and samples:** multisample textures
   (`glTexStorage2DMultisample`; `texelFetch` per sample is lowered by
   Mesa's compiler), `glSampleMaski` (the `SAMPLE_STATE` packet),
   `glGetMultisamplefv` (Mesa's 4x positions, Appendix B.4),
   `glGetTexLevelParameter*`, `textureGather`, stencil texturing
   (`GL_DEPTH_STENCIL_TEXTURE_MODE`), and `OES_texture_stencil8`
   (stencil-only textures; an ES 3.1 extension).
   Sample counts in ES 3.1 contexts: 4 for every renderable format but
   RGBA16F, R32F, RG32F and RGBA32F, integer ones included. ES 3.1 drops
   ES 3.0's refusal (`main/multisample.c:237-249`), and dEQP-GLES31's
   `state_query.internal_format` fails a format other than those four
   that offers none (`es31fInternalFormatQueryTests.cpp:113-117`,
   `:150-160`, `:205-216`); Mesa accepts 4 samples for any format
   (`v3d_screen.c:424`). So `GL_MAX_INTEGER_SAMPLES`,
   `_COLOR_TEXTURE_SAMPLES` and `_DEPTH_TEXTURE_SAMPLES` are 4, and
   integer multisampled renderbuffers and textures are built here (4x
   integer targets; a blit resolves them with the shader, taking one sample
   a pixel). The four float formats offer none: dEQP-GLES31's multisample
   texture cases report "not supported" for a count a format does not
   offer (`es31fTextureMultisampleTests.cpp:1235-1239`).
   **Begun (2026-10-27):** `glGetTexLevelParameteriv`/`fv` (target and
   level checked, a cube map's faces, the initial values for a level not
   defined; sizes and component types from a table of the sized formats,
   an unsized level as the sized format it stores, ES 3.0 table 3.2; each
   level keeps its internal format as given, `OGLES2Face.ifmt`, which
   glTexImage* would otherwise lose to the base format); ES 3.1 contexts
   give the integer formats 4 samples (renderbuffers, and
   `glGetInternalformativ` for `GL_TEXTURE_2D_MULTISAMPLE`), the 32-bit
   floats none; a blit resolves an integer format with each pixel's sample
   0 (on the CPU, `blit.c`). `GL_SAMPLE_MASK_VALUE`'s 64-bit query is the
   mask as a signed int, as Mesa's. dEQP-GLES31 `state_query.texture_level`:
   all but the 2D multisample target's.
   **Done (2026-10-28), but D32F_S8's uploaded stencil:**
   - **Multisample textures.** `glTexStorage2DMultisample` (Mesa's error order;
     1 to 4 samples give 4: Mesa's st asks 2 for 1 where there is real MSAA,
     and the compiler's `texelFetch` lowering assumes 4x; formats as
     `glGetInternalformativ`'s, `ogles2_fbo_renderable_format`) stores
     every sample, the level twice the size GL gives (`MS_SHIFT`: the
     sizes `glGetTexLevelParameter*`, `textureSize` and attachments report
     are halved); no sampler state (nearest). Attached at level 0
     (`glFramebufferTexture2D` with `GL_TEXTURE_2D_MULTISAMPLE`), the job
     is 4x and stores every sample, as a 4x renderbuffer's; completeness
     compares the samples and the fixed sample locations (a renderbuffer's
     fixed). `sampler2DMS` and its integer kinds (`OGLES2_TEX_2DMS`, unit
     `unit2dms`; `glUniform1i` takes them); the compiler's key textures
     for them (4 samples, no sampler parameters). `glGetMultisamplefv`
     (the 4x positions, or the centre without samples).
   - **Stencil texturing.** `GL_STENCIL_INDEX` mode on a depth-stencil
     texture: D24S8 read as `RGBA8UI` (its low byte), DEPTH32F_STENCIL8 from
     its S8 image (`R8UI`, one level), (s, 0, 0, 1), nearest, 16-bit
     returns; the base-level view keeps the mode. A DEPTH32F_STENCIL8
     upload's stencil was dropped (its RAM copy holds the float depth only;
     the S8 image was per level of face 0, 2D only): its 3
     `stencil_texturing.format.depth32f_stencil8_*` cases failed. **Fixed
     (2026-10-28):** `keep_stencil` keeps each face's given stencil indices
     (a byte a texel, `OGLES2Face.stencil`) and marks the level's S8 image
     stale; the image has a layer per face (2D arrays and cube maps too,
     `ogles2_fbo_zs_alloc`'s `layers`), filled from the copies (zeros without
     one, `v3d_store_tiled_image`) when made and when stale, and sampled with
     its layers and their stride. Not kept: a draw's stencil outside a later
     `glTexSubImage*` box (the refill writes the whole level from the
     copies). `stencil_texturing` 11 of 11 (3 not supported).
     `OES_texture_stencil8` (stencil-only textures) not offered (ES 3.2).
   - **Gather** needed nothing of the library's (the compiler's P2 bits).
   - `m8_draw`'s `test_ms_texture` (8 checks: errors, queries, a 4x clear
     read by `texelFetch` at samples 0 and 3, completeness with mixed fixed
     locations, sample 0's position). `m8-5` 47 of 47, 191 of 191.
     dEQP-GLES31: `texture.multisample` 55 of 55 (102 not supported:
     multisample 2D arrays, the sample-count limits), `texture.gather` 435
     of 435 (396 `EXT_gpu_shader5`), `stencil_texturing` 8 of 11 (3 above,
     3 `OES_texture_stencil8`), `state_query.texture_level` 190 of 190 (162
     extensions), `multisample` 8 not supported (a multisampled default
     framebuffer), `fbo` 9 passed and 65 failed (all `no_attachments`, item
     6).
5. **Vertex attribute binding** (`glBindVertexBuffer`, `glVertexAttribFormat`,
   `glVertexAttribIFormat`, `glVertexAttribBinding`, `glVertexBindingDivisor`)
   and **separate shader objects** (program pipelines, `glProgramUniform*`).
   Separate shader objects are the awkward one: a `.v3dp` is a linked vertex
   and fragment pair, and the reader refuses anything else (`stages` must be
   0x11). A separable program may hold one stage or both, so format 2 allows a
   file of one stage and records a separable program's interface (§3), which
   `glGetProgramResource*` and pipeline validation need (dEQP-GLES31's 539
   `program_interface_query.program_{input,output}.*separable*` and 80
   `separate_shader.validation` cases). A pipeline links its stages at draw
   time: the interface is matched by location and by name
   (`es31fSeparateShaderTests.cpp:196-206`, `:352-355`), checked by
   `glValidateProgramPipeline` and at the draw, and its variants are compiled
   for the pair when first drawn (stage A's path: `V3DGLSL_COMPILE_VARIANT`
   then sends both programs' sources; the compiler links each with
   `GL_PROGRAM_SEPARABLE`, binds them with `glUseProgramStages`, draws once
   and compiles the key; a one-stage separable program has no link-time
   variants, since the key-state draws need both stages, and the offline
   compiler takes pairs), into a `.v3dx` named by the BLAKE3 of the two
   programs' hashes (vertex, then fragment; 24 hex digits, as a program's).
   Without a compiler a pipeline draws only from a shipped `.v3dx` for its
   pair, a deviation `ogles2.doc` lists.
   **Vertex attribute binding done (2026-10-27):** `struct OGLES2Array`
   keeps what the draws read (buffer, pointer, stride, divisor) and gains
   ES 3.1's split: the attribute's binding index and relative offset, and in
   slot i binding i's buffer, offset, stride and divisor (as many bindings
   as attributes, 16; vertex array objects copy the slots whole, so they
   carry it). `draw.c`'s `vab_refresh` makes an attribute's draw state from
   its binding after any change; glVertexAttribPointer is ES 3.1's format
   plus binding `index` (its stride 0 the packed size there, the given 0
   kept for `GL_VERTEX_ATTRIB_ARRAY_STRIDE`), glVertexAttribDivisor the
   binding's divisor. A binding of stride 0 gives every vertex its first
   element: the draw copies one element and reads it at record stride 0, as
   a current value. The five entries refuse vertex array object 0 and a
   buffer name glGenBuffers did not give (`GL_INVALID_OPERATION`, as Mesa
   for ES 3.1), strides above 2048 and relative offsets above 2047. The
   buffers' references count the bindings too (`in_use`, deletion,
   `vao.c`). The library's clear and copy draws, which borrow attributes 14
   and 15, now clear their integer flag (an integer array there would have
   read the clear's floats as integers). `m8_es31` 13 checks, `m8_draw`'s
   `test_vab` 3 (interleaved through one binding, stride 0, a binding's
   divisor).
   **Separate shader objects (2026-10-28).**
   - **Separable programs.** `glProgramParameteri(GL_PROGRAM_SEPARABLE)` (queried as
     set, used at the next link) and `glCreateShaderProgramv` (Mesa's: the
     program returned even when its shader did not compile, that log its
     own). A separable program may link one stage. Its link state begins with
     the line `SEPA` (`V3DGLSL_SEPA_MARK`), which the hash takes as FORMAT.md's
     pseudo-stage `"SEPA"` after the rest; the compiler request
     `V3DGLSL_LINK_SEPARABLE` (10: vertex and/or fragment, bindings optional;
     the A1200's `v3dglslc-remote` forwards its bindings) links it with
     `GL_PROGRAM_SEPARABLE`. The file's feature bit 0x10 (`V3DP_FEATURE_SEPARABLE`)
     allows stages 0x01 or 0x10. A one-stage program's file has no
     variants and no `.v3dw` (it draws nothing alone: a draw with it in use
     is `GL_INVALID_OPERATION`); its `INTERFACE` is Mesa's resource list, so
     a vertex program's outputs are there for `GL_PROGRAM_OUTPUT`.
   - **Pipeline objects** (the context's own, `struct OGLES2Pipeline`, in
     `program.c`): `glGen`/`Delete`/`Is`/`BindProgramPipeline` (a generated
     name an object once bound or used), `glUseProgramStages` (Mesa's errors:
     the program linked and separable as the parameter is now; a stage the
     program lacks set to none), `glActiveShaderProgram` (`glUniform*`'s
     program when none is in use), `glGetProgramPipelineiv`,
     `glValidateProgramPipeline` and its log, with Mesa's
     `_mesa_validate_program_pipeline` for ES 3.1's stages: a program active
     for some of its stages, one not linked separable, an empty pipeline,
     and the vertex outputs and fragment inputs not matching exactly
     (`validate_io`: by location or by name, type, interpolation (none as
     smooth), precision, no output left over; built-ins not counted).
     Pipelines hold their programs as `glUseProgram` does (`in_use`).
   - **Drawing with a pipeline** (no program in use) needs a valid pipeline
     with a vertex and a fragment program (`ogles2_pipeline_program`). One
     program for both draws as itself; two get a pair program, made at the
     first draw: the vertex program's vertex shader and the fragment
     program's fragment shader (images keep a separable program's sources)
     linked as one separable program with the vertex program's link state,
     so each stage compiles as in its own program and the draws use 1.x's
     and stage A's paths (variants, `.v3dx`) unchanged. Before each draw it
     takes each stage program's constant buffer (the same shader, the same
     layout), its samplers' and images' units (by name, per location) and
     its uniform blocks' bindings. A dispatch with a pipeline runs its
     compute program. **The pair's image (2026-10-28, the plan's design):**
     the first try linked the two shaders as one program, which merges the
     stages' uniforms (a uniform of the same name in both became one, the
     fragment stage's constant buffer then empty: dEQP-GLES31's
     `separate_shader.random` failed 30 of 128). Now each stage is its own
     program's: `ogles2_v3dp_compose` (v3dp.c) makes the pair's image from
     the vertex program's image (constant buffer, state variables,
     attributes, transform feedback, vertex block maps) and the fragment
     program's, their uniforms, uniform and storage blocks, atomic counter
     buffers, interface and units one after the other (the fragment
     program's indices moved past the vertex one's); its hash BLAKE3 of the
     pseudo-stages `"PIPV"` and `"PIPF"` with the two programs' hashes as
     64 hex digits (`V3DP_HASH_PIPV`, `_PIPF`), its layout CRC the two
     programs' mixed, kept in the program cache. Its variants are its
     `.v3dx`'s (shipped, cached, else compiled: `V3DGLSL_LINK_PIPELINE`, 11:
     the compiler links each program separable, the vertex one with its link
     state, draws the key states through a Mesa pipeline of the two,
     `glUseProgramStages`, and writes the variants as a `.v3dx`, its
     `VARIANT_OF` the CRC the library sends: `v3dp_write_pipeline_variants`);
     its draw-time variants the same way (a `COMPILE_VARIANT` whose link
     state begins `PIPE <hash> <hash>`). The image borrows the `.v3dx`'s
     variants and code (`code_borrowed`). The pair program still copies each
     stage program's constant buffer, units and block bindings before a
     draw, now of the same layout by construction. dEQP-GLES31
     `separate_shader` 203 passed, 3 failed (structures compared, below),
     57 not supported (ES 3.2's shader I/O blocks and GLSL).
   - **Interface matching of structures:** Mesa compares a varying's
     outermost structure type; the file's new `INTERFACE_TYPES` section (15)
     gives each interface entry its structure's identity (FNV-1a of its
     name and members' names, types, array sizes and precisions), and
     `interfaces_match` compares them.
   - **A double free (fixed):** deleting a pipeline released each of its
     slots (three stages and the active program), so a program in two of them
     was freed twice once deleted; after some 70 to 120 of dEQP's
     `separate_shader.random` cases exec raised a recoverable alert and the
     A1200 reset (found with the watcher below: the case running each time,
     another one each time).
   - **Watching dEQP runs (2026-10-28):** `tools/amictl/deqp_watch.py` (used by
     `ports/deqp/run_pc.sh`) runs the package's script with `PROGRESS=1`:
     dEQP appends each case's start and end to `RAM:deqp-progress.txt`
     (`ports/deqp/patches/0003-amiga-progress-file.patch`, through AmigaDOS:
     libnix's `getenv` and `fopen("a")` wrote nothing) and the library logs to
     `RAM:ogles2.log`. Every 15 s it asks the station whether it lives (a new
     connection's greeting: its start counter, which a reset raises), reads
     both files on from where it stopped (amictld 1.4's `GETFROM`, path,
     offset and limit) and prints the cases done and their statuses, the last
     one finished, the one running and for how long, and the library's new
     lines that are not compile reports; it keeps both files as they come
     (`live-progress.txt`, `live-ogles2.log`). No answer for 35 s, or a raised
     start counter, is reported with the case running; `run_pc.sh` then exits
     3. The station serves one client at a time, and runpkg's long `WAIT`
     had made it look dead during runs: the watcher alone talks to it, with
     short waits. `compile_bridge.py` connects again after 90 s without a
     request: after a reset its keepalive did not end the dead link under WSL,
     and every compile of the next hour failed "no bridge".
   - **Also:** `GL_COMPUTE_WORK_GROUP_SIZE` (`glGetProgramiv`); buffer
     variables listed as ES 3.1 7.3.1.1 says (Mesa's
     `should_add_buffer_variable`: a top-level array by its element 0 only;
     `GL_BUFFER_VARIABLE`'s count, indices and names, and a storage block's
     active variables); `strchr` in the runtime. Interface queries: a
     separable fragment program's inputs (a vertex program's outputs) have
     their own locations (`GL_LOCATION` and `glGetProgramResourceLocation`:
     the interface's, -1 without an explicit one); an array of blocks is found
     by its name alone (its element 0), and every element of one lists element
     0's members (Mesa's); an array input or output's element `name[i]` has
     its location and i on; transform feedback varyings are named as given
     (no `[0]`). `program_interface_query` after them: 2834 passed, 2 failed:
     `uniform.location.default_block.array.array.{image_2d,iimage_2d_array}`,
     whose arrays of arrays of images crashed the host compiler in the
     key-state dispatch. **Fixed (2026-10-28), Mesa patch 0018:**
     `gl_nir_lower_images` gives an array's alignment as its size, and
     `nir_build_deref_offset` rounds strides with `ALIGN_POT` (powers of
     two only), so `image2D[2][3]`'s `[1][2]` was image 7 of 6 (stride 5)
     and `v3d_write_uniforms` read an unbound slot; alignment 1 now
     (a Mesa driver meets it only when it draws: compiles are lazy there).
     `m8_draw`'s `test_images_aoa` (`es31aoa.comp`); `program_interface_query`
     2836 of 2836 (1913 not supported). dEQP-GLES31 before these: `state_query` 599 of 599
     (732 not supported), `ssbo` 2023 passed, 38 failed (412 before the
     listing: the rest unsized arrays of structures in instance arrays and
     random layouts, "shader execution failed"), `program_interface_query`
     2821 passed, 15 failed (1913 not supported).
6. **GLSL ES 3.10 and queries:** explicit uniform locations and
   `layout(binding)` (from the file, §3), arrays of arrays,
   `glGetProgramInterfaceiv`, `glGetProgramResource*`, everything left of
   Appendix A's ES 3.1 table. All of ES 3.1's state tables (dEQP-GLES31's
   `state_query`, 1,331 cases: limits, indexed bindings,
   `SAMPLE_MASK_VALUE`, `VERTEX_BINDING_*`, `PROGRAM_PIPELINE_BINDING`,
   `TEXTURE_BINDING_2D_MULTISAMPLE`, ...); some limits are tied to others
   (`es31fIntegerStateQueryTests.cpp:458-476`): `MAX_FRAMEBUFFER_WIDTH`
   and `_HEIGHT` at least `MAX_TEXTURE_SIZE` (4096),
   `MAX_FRAMEBUFFER_SAMPLES` at least `MAX_SAMPLES`. ES 3.1's errors
   (dEQP-GLES31's 496 `debug.negative_coverage.get_error` cases: compute
   dispatch limits and programs, indirect offsets and ranges, indexed
   query ranges, `glMemoryBarrierByRegion`'s bits, multisample textures,
   atomic counters, images, ...). **Framebuffers without attachments**
   (`glFramebufferParameteri`, `glGetFramebufferParameteriv`): the job takes
   its size and samples from the default parameters, has one render target
   and stores none (`STORE_TILE_BUFFER_GENERAL` with buffer NONE, as Mesa,
   `v3dx_rcl.c:314-321`); today such a framebuffer cannot be drawn
   (`fbo.c:1117`, `job.c:848-850`; dEQP-GLES31's 72 `fbo.no_attachments`
   cases). **Done (2026-10-28):** such a framebuffer is complete in ES 3.1
   when its default width and height are not 0 (else still
   `GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT`); `ogles2_fb_update`
   gives it its default size, `ogles2_fbo_samples` 4 for default samples
   of 1 to 4 (the job then 4x), and the job, with no target drawn, stores
   buffer NONE (the render list's existing case). dEQP-GLES31 `fbo` 74 of
   74 (44 not supported: cube map arrays, ES 3.2's sRGB write control).
7. **dEQP-GLES31's must-pass lists** on the A1200 (package `m8-3`),
   `gles31-main` and `gles31-multisample`; the ES 3.2 extensions' groups
   report "not supported" (§3). **Groups so far (2026-10-28, watched):**
   `debug` 430 of 430 in `negative_coverage.get_error` (68 not supported;
   the whole group 428 passed, 2 failed before the two fixes: a depth or
   stencil `glBlitFramebuffer` within one framebuffer is
   `GL_INVALID_OPERATION`, as is reading from a framebuffer whose read
   buffer is `GL_NONE`; 1121 cases need `GL_KHR_debug`, which the library
   lacks), `fbo` 74 of 74 again; `shaders.builtin_functions` 1603 of 1603
   (two hours; 1342 not supported: tessellation 812, geometry shaders 416,
   `EXT_gpu_shader5` 108, `OES_texture_storage_multisample_2d_array` 6),
   `helper_invocation` 60 of 60 (20 not supported: more samples than 4),
   `builtin_constants` 31 of 31, `arrays` 8 of 8, `functions` 2 of 2,
   `builtin_var` 6 of 6, `default_vertex_array_object` 1 of 1; wholly not
   supported: `implicit_conversions` (2068: GLSL ES 3.2 and
   `EXT_shader_implicit_conversions`), `srgb_texture_decode` (21:
   `EXT_texture_sRGB_decode`, `_R8`, `_RG8`). The watcher also prints the
   A1200's free memory (Avail) each report: 1.62 GB to 1.61 GB over the
   two hours, no leak to speak of. `ssbo` again: 2060 of 2061 (the 37
   failures of unsized arrays of structures and random layouts gone with
   the changes since), the last `layout.random.all_shared_buffer.36`,
   refused "uniform recipe too long: 7983": the library's cap was 4096,
   now `nrecipe`'s 65535 (a dispatch's stream grows to fit); its group 50
   of 50. `image_load_store` 622 of 622 (above); `stencil_texturing` 11 of
   11 once D32F_S8's uploaded stencil was kept (item 4); `fbo` 74 of 74.
   The groups not run before: `texture` 490 of 490 (2103 not supported:
   cube map arrays, texture buffers, border clamp and the like),
   `tessellation_geometry_interaction` 1 of 1 (30 not supported); wholly
   not supported (ES 3.2 and extensions the library does not offer):
   `sample_shading` 28, `shaders.sample_variables` 207,
   `shaders.multisample_interpolation` 195, `shaders.framebuffer_fetch` 44,
   `blend_equation_advanced` 102, `android_extension_pack` 56,
   `primitive_bounding_box` 227, `geometry_shading` 207, `tessellation`
   406, `copy_image` 12,395. Every group of `gles31-main` has now run on the
   A1200 at least once; `draw_indirect` 203 of 203 once its double free
   was found (above). **`GL_KHR_debug` (2026-10-28, the developer's call):**
   `ogles3/debug_khr.c`, offered in every context version (Mesa's way):
   the 11 `KHR` entries (appended to the table), `GL_DEBUG_OUTPUT` (off: no
   context is a debug one) and `_SYNCHRONOUS` (messages are always given
   in the call), a log of 64 messages of at most 256 characters, the
   program's callback (a C function, arguments on the stack, called from
   the calling task; a message made inside it is dropped), filters as
   controls per debug group (newest first, from the top group down, else
   the default: all but low severity), 64 groups with their push and pop
   messages, labels of at most 256 characters in one list per share group
   (by identifier and name; the container objects' also by context; a
   `glDelete*` drops its names' labels, a shader's or program's at its
   real free; a sync object's by address). Every GL error is a message
   (`ogles2_error`, only while output is on): source API, type error, its
   enum the id, high severity, the error's name as text. The generated
   `<libraries/ogles2_dispatch.h>` includes `<GLES2/gl2ext.h>` for
   `GLDEBUGPROCKHR` (the header probe passes in every order). +8.2 KB
   (429,056 bytes). `m8_es31`'s `khr_debug` (11 checks); `m8-5` 58 of 58,
   204 of 204. dEQP-GLES31 `debug` 1405 of 1405 (was 428: the
   `negative_coverage.callbacks` and `.log` cases, filters, groups, labels,
   state queries), 214 not supported (ES 3.2 and extensions not offered:
   `EXT_texture_sRGB_decode`, tessellation, `OES_sample_variables`, ...).

Done when: dEQP-GLES31 passes except documented deviations, as GLES2 and
GLES3 do; `GL_VERSION` "OpenGL ES 3.1 ogles2.library 2.2"; **release 2.2**.

## 8. Risks

| Risk | Effect | Answer |
|---|---|---|
| The library's key computation differs from Mesa's | GLES2 draws miss their variants: compiles, or the closest variant, where 1.3 drew right | 1.x's matching kept for the fields it covers; computed keys checked against `v3dglslc`'s; Quake III from a fresh install compiles nothing (stage A) |
| Buffers with two copies (CPU and GPU) get out of step | wrong data in uniform buffers or after transform feedback | one rule for which copy is current, every CPU access synchronised (stage B item 1), tested by dEQP-GLES3's `buffer`, `ubo` and `transform_feedback` |
| GPU-written data used by the CPU or as vertices, indices or indirect commands | a full stall and a swap at every use (feedback ping-pong, draws built by compute) | correct first; the hardware's indirect packets and direct use of 32-bit GPU copies later (stage D item 3) |
| A shader store outside its buffer or image, with no MMU | AmigaOS memory overwritten | robust storage and image access, and shared memory, through a Mesa patch (stage D item 2); the V3D's MMU, unused today, would contain it (not planned) |
| A local array indexed out of range in scratch memory (any GLSL version) | AmigaOS memory overwritten | undefined behaviour in GLSL ES, as in 1.x; a Mesa patch clamping scratch offsets considered in stage D, its cost measured; `ogles2.doc` says so |
| Draw-time variants: a state change mid-game waits for the compiler | a stall of about 0.1 s, once per new state | the cache keeps them; programs can ship their `.v3dx` (stage A) |
| No compiler installed, or an old one, and a variant missing | the closest variant, or for some states no draw | logged with the program's hash; programs ship their variants; `ogles2.doc` says so |
| More variant keys: more compiled variants per program (software blending keys carry formats and blend state) | bigger cache files, longer first starts | variants only for states actually drawn, not precompiled for every state |
| GLSL ES 3.x compiles may be slower on the 68k | longer first starts | the offline compiler, shipped binaries, the cache, as with GLES2 |
| ES3 state checks slow GLES2 draws | released programs get slower | Quake III and glmark2 timed at each stage's end against 1.x (§3); ES3 checks only in ES3 contexts or where an ES3 feature is in use |
| `main` and `gles3` number the same thing | two entries, tags or request codes with one number | `main`'s numbers first; `gles3`'s renumbered at each merge until released; format 2 provisional until 2.1 (§1, §3) |
| ES3 programs' files reach a 1.x or older 2.x library | wrong drawing | format 2: 1.x refuses them at the header; 2.x readers refuse unknown feature bits (§3) |
| Cached files from an older compiler | a built-in limit compiled with an old value | the installer clears `OGLES2Cache:` when the compiler's output changes (§3) |
| Texture memory: 1.3 keeps a RAM copy of every level (`texture.c`'s `shadow`, for `glGenerateMipmap` and renaming) | 3D and array textures take twice their size, in RAM and GPU memory | measured in stage B; immutable textures (`glTexStorage*`) may drop the copy where nothing needs it |
| Library and compiler size, memory | a bigger `ogles2.library` (240,312 bytes at 1.3.1); a `v3dglslc` above today's 19 MB | measured per stage |
| A 2.x library with a 1.x compiler in `LIBS:` | no ES3 shaders | the info log says so; `Install-ogles2` replaces the compiler with the library (§3); GLES2 programs served as by 1.3 |
| GLES2 regressions from shared code (`job.c`, `draw.c`, `buffer.c`, `texture.c`, `fbo.c`, the reader) | breaks released programs | the GLES2 regression set at each stage's end; `main` stays releasable |
| dEQP-GLES3/31 on a big-endian CPU | false failures from dEQP itself | the GLES2 port needed three big-endian fixes in dEQP (patches 0001-0003: delibs' CPU, the ETC1 `.pkm` loader, the point-size check's pixel read); the GLES3 and GLES31 modules use more of the framework (texture formats, ETC2 and EAC references, buffer read-backs), so failures are checked for that cause before the library is blamed, and fixes join `ports/deqp/patches` |
| dEQP-GLES3/31 runs: 6 hours and more, large result logs | slow progress; `amictld` stalls on large replies | fix the stall before stage B's runs; runs split by group |
| Compute and storage writes: cache coherency | wrong results, rarely | the kernel's clean sequence and Mesa's waits followed exactly, also after deferred renders (Appendix B.4, stage D item 2); dEQP-GLES31's `synchronization`, `ssbo`, `image_load_store` |
| A compute job that hangs | the GPU stops for every program | the kernel's rule: a job is stuck only while its batch counter stops changing; then the GPU reset `ogles2_device_reset` already does (a whole-GPU reset, which covers the CSD) |
| ES3 work needs Mesa patches | the 1.x compiler built from a patched tree | a Mesa tree of its own for this work from stage A (§3) |
| `main` and `gles3` drift apart | painful merges | merge `main` into `gles3` after each `main` release, and before each stage ends |

## 9. Order and checkpoints

| Stage | Contents | Estimate | Checkpoint |
|---|---|---|---|
| (1.4) | GLES2 contexts refuse GLSL ES 3.x; the `OGLES2_VERSION` and hash-order texts (§1) | days | on `main` |
| A | ES3 contexts (test builds), format 2, ES3 link state, flat/centroid, `gl_VertexID`, variants by key | 3-4 weeks | `m8_es3` (`m8-1`); dEQP-GLES2, the regression set and speed unchanged |
| B | GPU buffer copies, buffers in full, VAOs, instancing, vertex formats, UBOs, samplers, textures, ETC2, render targets and blending, framebuffers, blit, sync, queries | 5-6 weeks | the dEQP-GLES3 groups; **release 2.0** (GLES2 extensions) |
| C | transform feedback, MSAA FBOs, PBOs, the rest | 2-3 weeks | dEQP-GLES3 complete; **release 2.1** (ES 3.0 contexts) |
| D | compute, SSBOs, images, atomics, indirect, MS textures, sample mask, gather, attribute binding, SSO, framebuffers without attachments | 5-7 weeks | dEQP-GLES31 complete; **release 2.2** (ES 3.1) |

15-20 weeks, about 3.5-4.5 months, at the pace of M7's extensions; the
dEQP-GLES3/31 runs on the A1200 add their own hours per stage. Before stage
B's first dEQP runs: `amictld`'s large-reply stall (§3).

## 10. Open decisions

- The context tag's name and values (`OGLES2_CCT_PISTORM_ES_VERSION`, 20,
  30, 31, "this version or later", §3), provisionally
  `OGLES2_CCT_PISTORM_MIN + 6`, the next free one; fixed by 2.0, which
  knows it.
- The release split (§1): 2.0 after B with GLES2 extensions, ES3 contexts in
  2.1 after C, ES 3.1 in 2.2 (recommended: stage A and B's changes to
  shared code reach users while they are still small to bisect, gl4es gains
  `EXT_texture_rg`, `OES_depth24` and `EXT_frag_depth`, and no half ES 3.0
  is ever offered; format 2 is not frozen before 2.1); or one release after
  C, which is then 2.0, and what this plan says of 2.0 and 2.1 applies to
  it.
- `EXT_occlusion_query_boolean` and `EXT_shadow_samplers` in GLES2 contexts:
  stage B builds both features, but Quake III's GLES2 renderer looks for
  both (§1) and would take other paths with them; not in 2.0
  (recommended), later with Quake III timed.
- `EXT_sRGB_write_control` in ES3 contexts from 2.1 (SDL3's GLES2 renderer
  looks for it, `src/render/opengles2/SDL_render_gles2.c:2442`; turning
  sRGB writes off is the render target's format, RGBA8 instead of
  SRGB8_ALPHA8): recommended, small.
- Geometry shaders (`GL_EXT_geometry_shader`) after stage D, or not at all
  (recommended: only if a program asks; dEQP-GLES31 has 207 cases in
  `geometry_shading` and about 1,100 more that name geometry shaders in
  other groups: 741 in `shaders`, 175 in `program_interface_query`, 100 in
  `primitive_bounding_box`, 55 in `state_query`, 31 in
  `tessellation_geometry_interaction`).

## Appendix A: the ES 3.0 and 3.1 commands by stage

From `gl.xml`'s `GL_ES_VERSION_3_0` (104) and `GL_ES_VERSION_3_1` (68)
features; each command once.

**ES 3.0** (stage A 18, B 71, C 14, and one already in 1.3):

| Stage | Group | Commands |
|---|---|---|
| A | queries (2) | `glGetStringi`, `glGetInteger64v` |
| A | unsigned and non-square uniforms (15) | `glUniform1ui`, `glUniform2ui`, `glUniform3ui`, `glUniform4ui`, `glUniform1uiv`, `glUniform2uiv`, `glUniform3uiv`, `glUniform4uiv`, `glGetUniformuiv`, `glUniformMatrix2x3fv`, `glUniformMatrix3x2fv`, `glUniformMatrix2x4fv`, `glUniformMatrix4x2fv`, `glUniformMatrix3x4fv`, `glUniformMatrix4x3fv` |
| A | fragment outputs (1) | `glGetFragDataLocation` |
| B | vertex array objects (4) | `glBindVertexArray`, `glDeleteVertexArrays`, `glGenVertexArrays`, `glIsVertexArray` |
| B | instancing (3) | `glDrawArraysInstanced`, `glDrawElementsInstanced`, `glVertexAttribDivisor` |
| B | integer attributes (7) | `glVertexAttribIPointer`, `glVertexAttribI4i`, `glVertexAttribI4ui`, `glVertexAttribI4iv`, `glVertexAttribI4uiv`, `glGetVertexAttribIiv`, `glGetVertexAttribIuiv` |
| B | uniform buffers (10) | `glBindBufferRange`, `glBindBufferBase`, `glGetIntegeri_v`, `glGetInteger64i_v`, `glGetUniformIndices`, `glGetActiveUniformsiv`, `glGetUniformBlockIndex`, `glGetActiveUniformBlockiv`, `glGetActiveUniformBlockName`, `glUniformBlockBinding` |
| B | sampler objects (10) | `glGenSamplers`, `glDeleteSamplers`, `glIsSampler`, `glBindSampler`, `glSamplerParameteri`, `glSamplerParameteriv`, `glSamplerParameterf`, `glSamplerParameterfv`, `glGetSamplerParameteriv`, `glGetSamplerParameterfv` |
| B | textures (7) | `glTexImage3D`, `glTexSubImage3D`, `glCopyTexSubImage3D`, `glCompressedTexImage3D`, `glCompressedTexSubImage3D`, `glTexStorage2D`, `glTexStorage3D` |
| B | render targets and framebuffers (10) | `glClearBufferiv`, `glClearBufferuiv`, `glClearBufferfv`, `glClearBufferfi`, `glDrawBuffers`, `glReadBuffer`, `glBlitFramebuffer`, `glInvalidateFramebuffer`, `glInvalidateSubFramebuffer`, `glFramebufferTextureLayer` |
| B | sync objects (6) | `glFenceSync`, `glIsSync`, `glDeleteSync`, `glClientWaitSync`, `glWaitSync`, `glGetSynciv` |
| B | occlusion queries (7) | `glGenQueries`, `glDeleteQueries`, `glIsQuery`, `glBeginQuery`, `glEndQuery`, `glGetQueryiv`, `glGetQueryObjectuiv` |
| B | buffers (6) | `glMapBufferRange`, `glFlushMappedBufferRange`, `glUnmapBuffer`, `glGetBufferPointerv`, `glCopyBufferSubData`, `glGetBufferParameteri64v` |
| B | renderbuffer storage (1; samples from stage C) | `glRenderbufferStorageMultisample` |
| 1.3 | already in the table (AmigaOS 4's entry) (1) | `glDrawRangeElements` |
| C | transform feedback (10) | `glBeginTransformFeedback`, `glEndTransformFeedback`, `glTransformFeedbackVaryings`, `glGetTransformFeedbackVarying`, `glBindTransformFeedback`, `glDeleteTransformFeedbacks`, `glGenTransformFeedbacks`, `glIsTransformFeedback`, `glPauseTransformFeedback`, `glResumeTransformFeedback` |
| C | internal format queries (1) | `glGetInternalformativ` |
| C | program binaries (3) | `glGetProgramBinary`, `glProgramBinary`, `glProgramParameteri` |

**ES 3.1** (all stage D):

| Stage | Group | Commands |
|---|---|---|
| D | compute (2) | `glDispatchCompute`, `glDispatchComputeIndirect` |
| D | storage, images, barriers (4) | `glBindImageTexture`, `glGetBooleani_v`, `glMemoryBarrier`, `glMemoryBarrierByRegion` |
| D | indirect draws (2) | `glDrawArraysIndirect`, `glDrawElementsIndirect` |
| D | multisample textures, sample mask, level queries (5) | `glTexStorage2DMultisample`, `glGetMultisamplefv`, `glSampleMaski`, `glGetTexLevelParameteriv`, `glGetTexLevelParameterfv` |
| D | vertex attribute binding (5) | `glBindVertexBuffer`, `glVertexAttribFormat`, `glVertexAttribIFormat`, `glVertexAttribBinding`, `glVertexBindingDivisor` |
| D | separate shader objects (43) | `glUseProgramStages`, `glActiveShaderProgram`, `glCreateShaderProgramv`, `glBindProgramPipeline`, `glDeleteProgramPipelines`, `glGenProgramPipelines`, `glIsProgramPipeline`, `glValidateProgramPipeline`, `glGetProgramPipelineiv`, `glGetProgramPipelineInfoLog`, `glProgramUniform1i`, `glProgramUniform2i`, `glProgramUniform3i`, `glProgramUniform4i`, `glProgramUniform1ui`, `glProgramUniform2ui`, `glProgramUniform3ui`, `glProgramUniform4ui`, `glProgramUniform1f`, `glProgramUniform2f`, `glProgramUniform3f`, `glProgramUniform4f`, `glProgramUniform1iv`, `glProgramUniform2iv`, `glProgramUniform3iv`, `glProgramUniform4iv`, `glProgramUniform1uiv`, `glProgramUniform2uiv`, `glProgramUniform3uiv`, `glProgramUniform4uiv`, `glProgramUniform1fv`, `glProgramUniform2fv`, `glProgramUniform3fv`, `glProgramUniform4fv`, `glProgramUniformMatrix2fv`, `glProgramUniformMatrix3fv`, `glProgramUniformMatrix4fv`, `glProgramUniformMatrix2x3fv`, `glProgramUniformMatrix3x2fv`, `glProgramUniformMatrix2x4fv`, `glProgramUniformMatrix4x2fv`, `glProgramUniformMatrix3x4fv`, `glProgramUniformMatrix4x3fv` |
| D | program interface queries (5) | `glGetProgramInterfaceiv`, `glGetProgramResourceIndex`, `glGetProgramResourceName`, `glGetProgramResourceiv`, `glGetProgramResourceLocation` |
| D | framebuffers without attachments (2) | `glFramebufferParameteri`, `glGetFramebufferParameteriv` |

2.0's GLES2 extensions add 18 suffixed entries: `OES_vertex_array_object`
(4), `EXT_instanced_arrays` (3), `OES_texture_3D` (6), `EXT_texture_storage`
(`glTexStorage2DEXT`, and `glTexStorage3DEXT` with `OES_texture_3D`: ES 2.0
has no 1D textures, and the `glTextureStorage*EXT` forms need
`EXT_direct_state_access`), `EXT_map_buffer_range` (2), and
`OES_draw_elements_base_vertex`'s `glDrawElementsInstancedBaseVertexOES`
(with instancing: stage B). ES3 contexts add its
`glDrawRangeElementsBaseVertexOES` (built in stage B, so already in 2.0's
table, where it refuses in GLES2 contexts; usable with 2.1's ES3 contexts,
§3). `OES_depth24` and `EXT_frag_depth` add no commands.

## Appendix B: research for the implementation

Gathered 2026-10-18 and 19. Paths: `mesa/` is `~/mesa-build/mesa/` (the pinned
commit with patches 0001-0014), `drv/` is `mesa/src/gallium/drivers/v3d/`,
`cle` is `mesa/src/broadcom/cle/v3d_packet.xml` (V3D 4.2 is version 42 in
it), `kernel` is Linux's `drivers/gpu/drm/v3d/`, `cts` is `~/vk-gl-cts/`.
Line numbers are those of these trees on that day; the names are what to
search for.

### B.1 The compiler (`tools/v3dglslc`, Mesa's front end and V3D driver)

- **How variants are captured now.** Patch 0009 adds
  `v3d_compiled_variant_hook()` (stage, key, key size, prog data, QPU code
  and its size; `drv/v3d_program.c:466-470`), called after each `v3d_compile`
  while it is set; it also bypasses the driver's in-memory and disk caches.
  The writer's `variant_hook` (`v3dp/v3dp_writer.c:259-312`) keeps up to 64
  variants, drops byte-identical ones, and accepts only vertex
  (`sizeof(struct v3d_vs_key)`, kind 0, or 1 when `is_coord`) and fragment
  (kind 4) shaders:
  geometry and compute set `capture_failed`. Patch 0014 forces key fields
  with a global (`v3d_force_alpha_to_coverage`, read in
  `v3d_update_compiled_fs`); `serve()` maps request codes to write modes at
  `v3dglslc.c:500`. A global flag and a real draw is the only way to steer a
  key today.
- **Compiling an exact key.** `v3d_get_compiled_shader()` (context, key, key
  size, uncompiled shader) is declared `static` (`drv/v3d_program.c:42-45`;
  the definition at `:472-476` lacks the word but keeps that linkage), so the
  patch adds an exported wrapper. Its cache hashes the key bytes (BLAKE3 with
  the uncompiled shader's hash) and compares them with `memcmp`: a key built
  from the file must be zeroed first, padding included, then filled field by
  field. Key sizes: `struct v3d_vs_key`, `struct v3d_fs_key`, and the plain
  `struct v3d_key` for compute. The uncompiled shaders are
  `v3d_context(st->pipe)->prog.bind_vs`, `bind_fs` and `bind_compute` after
  one draw or dispatch (gallium's V3D has no threaded-context wrapper, so
  `st->pipe` is the V3D context). A variant depends only on the key, the
  uncompiled shader's NIR and the screen's compiler. (`v3d_compile()` is
  exported, `mesa/src/broadcom/compiler/v3d_compiler.h:1111`, but would bypass
  the driver's uniform and prog-data handling.)
- **Key fields and their sources** (`v3d_setup_shared_key`,
  `v3d_update_compiled_fs` `drv/v3d_program.c:636-776`, `_vs` `:891-998`):
  - common: `sampler_is_32b` bit *i* when the bound view's format returns
    32 bits (`v3d_get_tex_return_size`); `robust_uniform_access` and
    `robust_storage_access` from the context's robust-buffer flag
    (`drv/v3d_program.c:594-595`), `robust_image_access` never (all 0
    today; stage D's patch sets the storage and image ones, stage D item
    2); `null_descriptor` 0;
  - fragment: `is_points`/`is_lines` from the primitive and polygon mode;
    `line_smoothing` (lines, smoothing on, no MSAA); `msaa`,
    `sample_alpha_to_coverage`, `sample_alpha_to_one` from the rasterizer and
    blend state when the job is multisampled (any attachment with more than
    one sample), else `ignore_sample_mask` 1; `swap_color_rb` always 0 at this
    commit; `can_earlyz_with_discard` (discard, no depth or stencil writes, no
    occlusion query); `software_blend`, which is
    `framebuffer_soft_blend || blend->use_software` (`drv/v3d_program.c:693`),
    where `framebuffer_soft_blend` is set when any bound colour buffer's
    format cannot be blended in the tile buffer (`v3d_fb_needs_soft_blend`,
    `drv/v3dx_state.c:506-536`), whether blending is on or not; `cbufs` one
    bit per bound buffer; `color_fmt[i]` format and swizzle only with a logic
    op or software blending, `blend[i]` only with software blending
    (`drv/v3d_program.c:695-738`); `logicop_func` the blend state's logic op
    or `PIPE_LOGICOP_COPY` (12; 0 is CLEAR, and `v3d_nir_lower_logic_ops.c`
    would make the shader write zeros, `:61-62`; COPY skips the pass,
    `:385-386`); `f32_color_rb` for 32-bit float channel 0, 16-bit normalized,
    signed normalized and pure integer formats (not RGBA16F); `norm_16`,
    `snorm`; `point_sprite_mask`, `point_coord_upper_left` (points);
    `ucp_enables`; `has_gs`;
  - vertex: `used_outputs`/`num_used_outputs` from the fragment variant's
    `input_slots`/`num_inputs` (so the library takes them from the fragment
    variant it chose); `per_vertex_point_size`; `va_swap_rb_mask` for BGRA
    and BGR10A2 vertex formats; `clamp_color` 0; the binning variant
    (`is_coord`) outputs only the transform feedback varyings (none without
    transform feedback), after X, Y, Z, W, Xs, Ys and the point size;
  - compute: the plain key, from the compute stage's textures
    (`v3d_update_compiled_cs`, `drv/v3d_program.c:1008-1029`).
- **Interface information after the link**
  (`mesa/src/mesa/main/shader_types.h`): - uniform blocks:
  `prog->data->UniformBlocks[NumUniformBlocks]` (`gl_uniform_block`: `name`,
  `Uniforms[]`, `Binding`, `UniformBufferSize`, `stageref`, `_Packing`,
  `_RowMajor`); member offsets and strides in `UniformStorage[]` entries with
  `block_index >= 0` (`offset`, `array_stride`, `matrix_stride`, `row_major`;
  for storage blocks also `top_level_array_size` and `_stride`). **Per
  stage:** the shader reads block *i* of its own list,
  `prog->sh.UniformBlocks[i]`, as `QUNIFORM_UBO_ADDR` unit *i* + 1
  (`mesa/src/broadcom/compiler/nir_to_vir.c:568-577`,
  `mesa/src/mesa/state_tracker/st_atom_constbuf.c:301-328`), and the program's
  list appends each stage's blocks in stage order
  (`gl_nir_link_uniform_blocks.c:263-340`), so a stage's order is not the
  program's: the file records the map per stage (§3); - storage blocks:
  `ShaderStorageBlocks[]`, the same structure, and the same per-stage map;
  each stage's `info.num_ssbos`; - atomic counter buffers:
  `data->AtomicBuffers[]` (`Binding`, `MinimumSize`, `Uniforms`,
  `StageReferences`), `UniformStorage::atomic_buffer_index`; lowered to
  storage buffers at slot `num_ssbos + Binding` (`st_glsl_to_nir.cpp:352-364`,
  `st_atom_atomicbuf.c:77-91`); - fragment outputs: `ProgramResourceList[]`
  entries of type `GL_PROGRAM_OUTPUT` (`gl_shader_variable`: `location`
  relative to `FRAG_RESULT_DATA0`, `index`, `component`); a separable
  program's inputs and outputs are `GL_PROGRAM_INPUT`/`GL_PROGRAM_OUTPUT`
  entries the same way; - transform feedback:
  `prog->last_vert_prog->sh.LinkedTransformFeedback` (`Outputs[]`:
  `OutputRegister`, `OutputBuffer`, `NumComponents`, `DstOffset`,
  `ComponentOffset`; `Varyings[]`: `name`, `Type`, `BufferIndex`, `Size`,
  `Offset`; `Buffers[4]`: `Stride` in words); the linker's input is
  `prog->TransformFeedback` (`BufferMode`, `VaryingNames`, `NumVarying`),
  which the request must set before the link; - explicit uniform locations:
  `prog->UniformRemapTable` (a `struct range_remap`, looked up with
  `util_range_remap`), `NumExplicitUniformLocations`,
  `gl_uniform_storage::remap_location`; - `layout(binding)`: samplers and
  images in the uniform storage's initial value
  (`gl_nir_link_uniform_initializers.c:60-61`), blocks in
  `gl_uniform_block::Binding`, atomics in `gl_active_atomic_buffer::Binding`.
  **Trap:** `v3dglslc`'s `bind_samplers` sets every sampler uniform and resets
  them afterwards (`v3dglslc.c:265-293`, called at `:309` and `:352`) before
  the file is written: the initial bindings must be read before the key-state
  draws; - **the key-state draws:** `bind_samplers` binds textures only for
  `sampler2D`, `samplerCube` and `sampler2DRect` (`:275`), and
  `draw_key_states` (`:299`) draws every program into one RGBA8 target
  (`make_target`), and one writing `gl_FragData[1]` or up also into 2, 3 and 4
  RGBA8 targets (`:327-346`). Programs need a texture of the right kind for
  every sampler type: `sampler3D` already in 2.0's GLES2 contexts
  (`OES_texture_3D`'s directive compiles in GLSL ES 1.00; tested 2026-10-19,
  and the compiler then wrote no `.v3dw`, since it counts only the three kinds
  as samplers), then 2D array, shadow, integer and unsigned ones (an integer
  texture for an `isampler`, so `sampler_is_32b` comes out as real draws give
  it); and ES3 programs need targets matching the fragment outputs' types (an
  integer output into an integer target): a variant drawn into RGBA8 for an
  integer output is one no real draw uses; - compute: the shader's
  `info.workgroup_size[3]`, `shared_size`; prog data
  `struct v3d_compute_prog_data` (`local_size[3]`, `shared_size`,
  `can_use_supergroups`) besides the common `threads`, `single_seg`,
  `has_control_barrier`, `spill_size`.
- **Transform feedback specs.** The state tracker turns the linked info into
  `pipe_stream_output_info` (`get_stream_output_info_from_nir`,
  `mesa/src/mesa/state_tracker/st_program.c:773-806`); the driver's
  `v3d_set_transform_feedback_outputs` (`drv/v3d_program.c:79-182`) packs
  16-bit `TRANSFORM_FEEDBACK_OUTPUT_DATA_SPEC`s (at most 16, each at most 16
  values; first value at VPM offset 6, `tf_specs_psiz` one later for a
  written point size) into the uncompiled shader: `num_tf_specs`,
  `tf_specs[16]`, `tf_specs_psiz[16]`, `stream_output.stride[4]`. The
  compiler reads them from `prog.bind_vs` after a draw (it includes
  `v3d_context.h`): no Mesa patch for this.
- **Compute variants:** `v3d_update_compiled_cs` (`drv/v3d_program.c:1008`)
  compiles with the plain key on `launch_grid`; the fake device accepts
  `SUBMIT_CSD`, so a `glDispatchCompute(1, 1, 1)` in the compiler triggers
  the compile (unverified end to end).
- **GLSL limits.** The parser copies `ctx->Const` at every compile, so
  `v3dglslc` may set it after creating the context (it does,
  `v3dglslc.c:604-610`). Built-ins and their sources: `gl_MaxVertexAttribs`
  (`Program[VS].MaxAttribs`, 16), `gl_MaxVertexOutputVectors` and
  `gl_MaxFragmentInputVectors` (`Program[].MaxOutputComponents/4`,
  `MaxInputComponents/4`: 16), `gl_Max*TextureImageUnits` (set to 16 a stage
  and 32 combined; 48 combined from 2.0, §2), `gl_MaxDrawBuffers` (4),
  `gl_Min/MaxProgramTexelOffset` (-8, 7), `gl_MaxImageUnits`,
  `gl_Max*ImageUniforms`, `gl_MaxCombinedShaderOutputResources`,
  `gl_Max*AtomicCounters` and `*AtomicCounterBuffers`,
  `gl_MaxAtomicCounterBindings`, `gl_MaxAtomicCounterBufferSize`,
  `gl_MaxComputeWorkGroupCount` (65535) and `Size` (256),
  `gl_MaxComputeUniformComponents`, `gl_MaxComputeTextureImageUnits` (set to
  16, as the other stages). Checked by the compiler and linker, not built-ins:
  `MaxComputeWorkGroupInvocations` (256), `MaxComputeSharedMemorySize`
  (32768), `Program[].MaxShaderStorageBlocks` (fragment and compute share
  their slots with atomic counter buffers; vertex 0),
  `MaxCombinedShaderStorageBlocks`, `MaxShaderStorageBufferBindings`,
  `Program[].MaxUniformBlocks`, `MaxCombinedUniformBlocks`,
  `MaxUniformBufferBindings` (at least 36 for ES 3.1, §2),
  `MaxUniformBlockSize`, `MaxTransformFeedbackBuffers` (4),
  `...InterleavedComponents` (64), `...SeparateComponents` (4),
  `MaxUserAssignableUniformLocations` (at least 1024 for ES 3.1), `MaxVarying`
  (16). Sources: `mesa/src/mesa/state_tracker/st_extensions.c`. Stage A prints
  them all from the compiler once, and the library's queries are set from that
  list.

### B.2 The library: where each change lands

- **Context and queries:** `known_tag` (`context.c:22-45`, unknown tags
  logged at `:84-87`), `ogles2_glGetString` (`:297-327`),
  `ogles2_unimplemented` (`:332`); limits in `state.c`'s `lookup`
  (`:546-790`, at most 8 values, `struct value` at `:544`), then
  `ogles2_texture_query` (`texture.c:679-702`), `ogles2_buffer_query`,
  `ogles2_fbo_query` (`fbo.c:1337`); clear and blend colours clamped at
  `state.c:157-160`, `:435`; defines in `ogles3_internal.h`
  (`OGLES2_MAX_VERTEX_ATTRIBS` 16, `_TEXTURE_UNITS` 32, `_STAGE_SAMPLERS` 16,
  `_DRAW_BUFFERS` 4, `_IMAGE_ATTRIBS` 64); `struct OGLES2Context`
  (`ogles3_internal.h:442-533`; `share_lock` must stay at offset 4);
  `struct OGLES2Share` (`:61-76`). `OGLES2_CCT_PISTORM_MIN + 6` is free
  (`include/libraries/ogles2.h:68`).
- **Draws** (`draw.c`): `ogles2_glDrawArrays` (`:1710`), `draw_elements`
  (`:1743`), the core `draw_arrays` (`:1445-1663`: variant choice
  `:1464-1535`, uniform upload `write_uniforms` `:493-567`, `ubo_copies`
  `:362` (the default block's little-endian copy for `QUNIFORM_UBO_ADDR`
  unit 0), `spill_area` `:389`, `texture_states` `:462`), the attribute
  record `attr_record` (`:817-826`: divisor bytes always 0, "read as
  int/uint" never set), `copy_array` (`:744`, float, fixed, short, byte),
  `constant_attrib` (`:794-808`), `default_attribs` (`:608-624`),
  `shader_record` (`:831-960`), `emit_state` (`:1090-1324`: one
  `BLEND_ENABLES 0x0F` and `BLEND_CFG` at `:1266-1272`; the "zero all"
  flat, non-perspective and centroid packets, transform feedback specs off
  and occlusion counter 0 at `:1305-1310`), `draw_packets` (`:1342`:
  `VERTEX_ARRAY_PRIMS` from vertex 0 or `INDEX_BUFFER_SETUP` +
  `INDEXED_PRIM_LIST`, restart off); the indices are scanned for their range
  (`:1795-1837`) and copied rebased to the lowest one, 16- and 32-bit
  swapped (`:1601-1625`). The command writers exist only for some packets
  (`v3dcore/include/v3d_commands.h`); the opcodes of the instanced,
  indirect, base vertex, transform feedback and occlusion packets are in
  `v3d_hw.h`.
- **Jobs** (`job.c`): `ogles2_job_begin` (`:175-258`, the tile size at
  `:210-219`, from the framebuffer object's target; `TileBinningModeCfg` with
  its bpp, `:238`), `ogles2_job_clear` (`:268-297`, the colour packed to 8
  bits, and kept as floats for a 16F target), `build_render` for the default
  framebuffer (`:300-439`) and `build_render_fbo` (`:514-659`: per target
  32-bit type 8 or 64-bit 16F, `TileRenderingModeCFGColorEach` at `:627`; no
  MSAA; `clear_colors`, parts 1 and 2, `:482-501`), `may_defer` and `take_gpu`
  (`:749-797`), `ogles2_job_flush` (`:808-1008`; a framebuffer object without
  GPU memory drops the job at `:848-850`), the depth/stencil save across
  flushes `zs_save` (`:115-161`).
- **Textures and framebuffers:** `struct OGLES2Texture` (`texture.c:58-92`),
  `OGLES2TexState` (`:99-110`, 2D, cube and rectangle units only), the copy
  classes (`:716-720`), `complete` (`:1152-1170`), `storage_of`
  (`:1188-1246`), `pack`/`pack_wide`, `ogles2_texture_state` (`:2741-2897`:
  the record cache at `:2765-2771`, no wrap R, compare fixed to NEVER, 32-bit
  float and depth textures forced to nearest at `:2846`, `unfilterable_type`),
  renaming `before_change` (`:231-274`), the `rendered` mark of a level drawn
  into (`:53`, set from `fbo.c:1166-1180`), the TFU path `store_tfu`
  (`:1517-1543`), `ogles2_glCompressedTexImage2D` (`:2436-2484`, ETC1 decoded
  at `:2472`), `tex_image` (2D, rectangle and cube only, `:2072`),
  `ogles2_texture_renderable` (`:1718-1734`: RGBA8, 565, 4444, 5551, and
  half-float RGBA), `ogles2_texture_half` (`:1736`), `read_half` (`:1841`),
  the scratch texture for copies from the default framebuffer
  (`ogles2_texture_scratch`, `:1930`); `copy.c` (`glCopyTex*` on the GPU),
  `ogles2_draw_copy` (`draw.c:1951`), the context's own framebuffer object for
  copies (`ogles2_fbo_copy_target`, `fbo.c:312`); `fbo.c`:
  `struct OGLES2Renderbuffer`/`Attachment`/`Framebuffer` (`:69-100`),
  renderbuffer formats (`:166-190`), `status_of` (`:878-919`),
  `ogles2_fb_update` (`:938`), the pools (`pools`, `:1035-1077`),
  `ogles2_fbo_target` (`:1079`; the widest target and the tile size at
  `:1097-1116`, size 0 refused at `:1117`), the attachment queries
  (`:1288-1334`; component type at `:1247`).
- **Buffers** (`buffer.c`): `struct OGLES2Buffer` (`:56-66`, `data` in the
  68k's byte order, `copy[8]`), `glDeleteBuffers` (`:199-238`), the target and
  usage checks (`bound`, `:275-283`; `:256`, `:293`, `:297`, `:390`, `:426`,
  `:461`, `:479`, `:500`), `buffer_data` (`:285-335`), `patch_copies`
  (`:351-381`), `glMapBufferOES` (`:455`, write-only, the CPU copy),
  `ogles2_buffer_copy` (`:576-634`).
- **Programs:** `struct OGLES2Program`, `OGLES2Image`, `OGLES2Variant`
  (`ogles3_internal.h:181-364`; a variant keeps only `per_vertex_point_size`,
  `is_points`, `is_lines`, `cbufs` of its key); `program_hash`
  (`program.c:677-700`: vertex, fragment, then "BIND"); `load_image`
  (`:913-955`, the lookup that stops at a refused file at `:926`),
  `extra_image` (`:987-1028`), `bind_image` (uniform locations,
  `program.c:1088-1121`), `glLinkProgram` (`:1134-1192`, the sources kept at
  `:1172-1173`), program binaries (`:1361-1438`), `set_uniform` and
  `type_shape` (`:1580-1684`), `glUniformMatrix*fv` (`:1789-1817`),
  `glCompileShader` (`:402-454`, no `#version` check); `compiler.c`:
  `compiler_where` (`:28`), the server start (60 s), `request` (`:208-265`, no
  time limit; a running server is used at `:237`), the request functions
  (`:267-308`); `v3dp.c`: `ogles2_v3dp_load` (`:160-533`; major 1 only at
  `:179`, the validated Mesa commits at `:21`, 64 sections at `:169` and
  `:193`, matrix columns at `:344-345`), `recipe_ok` (`:138-145`),
  `ogles2_image_variant` (`:565-592`).
- **GPU** (`v3dcore/hw/`): the lock (`v3d_gpu_lock.c`), binning and render
  submission with bounded waits (`v3d_submit_timeout.c`; the queue registers
  in `v3d_hw.c:89-118`; 8-bit frame counters), `v3d_invalidate_caches`
  (`v3d_hw.c:16-36`, before binning and rendering, `job.c:884`, `:915`), the
  TFU's `run` (`v3d_tfu.c:107-136`), memory from `AllocVec` with bus address
  = CPU address, aligned to 64 bytes (`v3d_mem_allocvec.c:45`, `:81-98`; no
  MMU: its registers are defined but unused, `v3d_regs.h:191-194`),
  `ogles2_device_reset` (`device.c:243`, a whole-GPU reset). **Register
  byte order:** most registers are written as natural values through
  `LE32` (the TFU's, `v3d_tfu.c:118-125`, `v3d_regs.h:75-96`): the CSD's
  follow that; `L2TCACTL` is written raw with pre-swapped constants
  (`V3D_L2TCACTL_L2TFLS` 0x01000000, `v3d_regs.h:54-61`, `v3d_hw.c:20`): the
  cache clean follows that, so TMUWCF (bit 8) is raw 0x00010000 and
  `L2TFLS | FLM_CLEAN` (0x5) raw 0x05000000, and reads of it are compared
  the same way (derived from the existing constant; checked on the A1200
  in stage D). **CPU caches:** `CachePreDMA` or `CacheClearE` after the CPU
  writes what the GPU reads (`job.c:95`, `:682`, `draw.c:219`, `:788`,
  `texture.c:1528`), and `CachePostDMA` before the CPU reads what the GPU
  wrote (`display.c:503`, `:524`, `texture.c:1541`). **Job serials:**
  `OGLES2LibBase->serial`, handed out per job (`job.c:248-250`), unique
  across contexts.
- **Generator:** `gen/gen_ogles2.py` (`read_gl`, `resolve_order`
  `:141-164`, which exits when `abi_order.txt` lacks an entry unless
  `--append` is given, `implemented` by a regex over `ogles3/*.c`, stubs
  calling `ogles2_unimplemented`, `client/procaddr.c`: thunks and a sorted
  name table in the client), `gen/verify_table.py`; the client's
  `OGLES2Open` (`client/ogles2_open.c:43-70`: `OpenLibrary` with the
  compiled-in `OGLES2_VERSION`, the ABI and size checks at `:60`).
- **Release:** `build_release.sh` (`VERSION` `:42`; the SDK from `include/`
  and the generated headers), `Install-ogles2` (the library `:20-33`, the
  compiler `:38-53`), `ogles2.doc` (EXTENSIONS `:73`, LIMITS `:113`,
  deviations `:183`, `OGLES2Open` and `OGLES2_VERSION` `:210-246`,
  `aglCreateContext2` `:265`), `OGLES2_LIB_VERSION` and `_REVISION`
  (`ogles3_internal.h:21-23`).

### B.3 The GPU for ES 3.0 (Mesa's V3D driver, version 42)

- **Draw packets** (`cle` 562-647): `INDEXED_PRIM_LIST` (32),
  `INDEXED_INSTANCED_PRIM_LIST` (34: number of instances, instance length,
  restart enable, index type 0/1/2 for 8/16/32 bits), `VERTEX_ARRAY_PRIMS`
  (36), `VERTEX_ARRAY_INSTANCED_PRIMS` (38), the indirect ones (33, 37),
  `BASE_VERTEX_BASE_INSTANCE` (43, for the next draw only), `INDEX_BUFFER_SETUP`
  (44). Mesa uses the instanced packets when the instance count is above 1
  (`drv/v3dx_draw.c:1322`, `:1354`). The instance count is 32 bits.
- **Attribute record** (`GL_SHADER_STATE_ATTRIBUTE_RECORD`, `cle` 1473, 16
  bytes): vec size (0 = 4), type (half float 1, float 2, fixed 3, byte 4,
  short 5, int 6, int 2_10_10_10 7), signed, normalized, read as int/uint,
  values read by the coordinate and the vertex shader, instance divisor (16
  bits; Mesa clamps to 0xffff), stride, maximum index (32 bits; Mesa
  writes 0xffffff). Mesa fills it in `v3d_vertex_state_create`
  (`drv/v3dx_state.c:358-429`). Rules: at least one attribute read by both
  shaders, a dummy attribute when none is bound (GFXH-930,
  `v3dx_draw.c:849-866`). Integer attributes: the driver's
  `is_format_supported` lists no pure integer vertex formats
  (`drv/v3d_screen.c:431-489`), yet `v3d_vertex_state_create` sets "read as
  int/uint" from the format (`v3dx_state.c:387`) and gives integer
  attributes an integer default w of 1 (`:440-456`), and Vulkan's V3D
  driver offers them (`mesa/src/broadcom/vulkan/v3dv_formats.c`): the
  record does them. Missing from the list as well, and converted by
  `u_vbuf`: unsigned 32-bit values read as float (R32 UNORM/USCALED) and
  three-component half floats (`u_vbuf.c:212-277`, `:294-306`).
- **Primitive restart:** the indexed packets' restart bit; fixed index only
  (Mesa draws without restart for other indices, `v3dx_draw.c:1139-1146`).
- **Varying flags:** `FLAT_SHADE_FLAGS` (98), `NON_PERSPECTIVE_FLAGS` (100),
  `CENTROID_FLAGS` (89), each 24 varyings at an offset with actions for the
  lower and higher ones, and their "zero all" packets (97, 99, 88); Mesa's
  `emit_varying_flags` writes them from prog data's flag words
  (`drv/v3dx_emit.c:126-208`, `:621-643`).
- **Transform feedback:** `TRANSFORM_FEEDBACK_SPECS` (74, enable and count,
  then the 16-bit specs), `TRANSFORM_FEEDBACK_BUFFER` (73: address, size in
  words, number), `FLUSH_TRANSFORM_FEEDBACK_DATA` (75),
  `WAIT_FOR_TRANSFORM_FEEDBACK` (14), `TRANSFORM_FEEDBACK_FLUSH_AND_COUNT`
  (31, after every draw that feeds back: without it the GPU may hang,
  `v3dx_draw.c:1382-1386`), `PRIMITIVE_COUNTS_FEEDBACK` (72, at the end of
  the binning list, with the specs disabled after it, `v3dx_job.c:34-71`).
  The buffer address is the binding's offset plus the vertices written so
  far times the stride (`v3dx_emit.c:680-711`). Pause stores the counts and
  continues from them (`v3d_set_stream_output_targets`, `v3dx_state.c:1272`);
  Mesa's primitives written come from the stored counts
  (`v3d_job.c:523-550`). Rasterizer discard: both facing enables off in
  `CFG_BITS` and no rendering for the job. A buffer read in the same job
  after it was written: flush and wait packets
  (`v3d_emit_wait_for_tf_if_needed`, `v3dx_draw.c:290-336`).
- **Occlusion queries:** `OCCLUSION_QUERY_COUNTER` (92, an address; 0 turns
  it off); the counter is zeroed by the CPU at the start and read after the
  job; both "any samples" targets answer "non-zero"; Mesa lays counters out
  in groups of 16 consecutive 32-bit words, each group aligned to 1024
  bytes (its comment, `drv/v3d_query_pipe.c:38-44`).
- **Render targets** (`get_internal_type_bpp_for_output_format`,
  `drv/v3dx_format_table.c:221-342`): 8-bit formats 32 bpp (type 8, or 8I
  and 8UI for the integer ones); sRGB, RGB10_A2, R11G11B10F and the 16-bit
  float ones type 16F, 64 bpp, RG16F and R16F included ("so the TLB doesn't
  throw away the alpha"; sRGB is converted at load and store); RGBA16I,
  RGBA16UI and RGB10_A2UI 64 bpp, the RG and R 16-bit integer ones 32;
  32-bit ones 128, 64, 32 bpp by channel count; 16-bit normalized formats
  are emulated as 16-bit integer ones. Clamp: normalized for sRGB, integer
  for integer formats, none otherwise. The render configuration
  (`drv/v3dx_rcl.c:719-923`): `TILE_RENDERING_MODE_CFG_COMMON` (maximum bpp,
  render-target count, 4x mode, depth type), per target the clear colour in
  `CLEAR_COLORS_PART1`, `PART2` from 64 bpp, `PART3` at 128 bpp or for a
  UIF pad (`:854`), then
  `TILE_RENDERING_MODE_CFG_COLOR` (each target's bpp, type and clamp), the
  depth/stencil clear last. Clear colours are clamped and packed per type
  on the CPU (`v3d_tlb_clear`, `v3dx_draw.c:1663-1771`). The tile size
  (`v3d_choose_tile_size`, `mesa/src/broadcom/common/v3d_util.c:122-206`)
  steps down from 64x64 with more targets, MSAA and the largest bpp
  (`:185-199`).
- **Blending** (`drv/v3dx_emit.c:95-125`, `:339-341`, `:525-569`): the tile
  buffer blends only internal types 8 and 16F
  (`v3d_format_supports_tlb_resolve_and_blend`, `drv/v3d_formats.c:148`);
  one bound target of another type makes `framebuffer_soft_blend`, which
  switches the tile buffer's blending off for all targets (`CFG_BITS`'
  blend enable 0, `BLEND_ENABLES` with mask 0, no `BLEND_CFG`) and has the
  shader blend
  (the key's `software_blend`; integer targets are skipped by the shader's
  blend lowering). With tile-buffer blending, `BLEND_ENABLES` carries the
  per-target mask and `BLEND_CFG` is sent per target where they differ,
  `blend_dst_alpha_one` making DST_ALPHA a factor of ONE for formats
  without alpha (`v3dx_state.c:539-551`, `v3dx_emit.c:539`). Mesa's state
  tracker turns blending off for integer draw buffers
  (`st_atom_blend.c:178-183`, `:289`).
- **Texture state** (`TEXTURE_SHADER_STATE`, `cle` 1592-1631): base and max
  level, swizzle (0 zero, 1 one, 2-5 R-A), texture type, width, height and
  depth (14 bits each), array stride (64-byte units), sRGB bit; set in
  `drv/v3dx_state.c:895-1029` (3D: depth; arrays: layer count). Sampler
  (`SAMPLER_STATE`, `cle` 1709): wrap S, T and R, compare function, min and
  max LOD, anisotropy, border mode. The TMU parameters (`v3d_tex.c`): P0
  holds the texture state address and the returned words, P1 the sampler
  address and the 32-bit output flag (from the format's return size), P2
  the operation, offsets, gather mode and component. Formats
  (`v3dx_format_table.c:61-209`): ETC2/EAC as in stage B item 9, all 16-bit
  return; `RGB9_E5` texture only; `R11F_G11F_B10F` renderable; 8-bit
  signed normalized textures, not renderable; depth `DEPTH24_X8`,
  `DEPTH_COMP32F`, `DEPTH_COMP16` (32-bit return); integer texture types
  96-114 (8 and 16-bit ones return 16 bits, 32-bit ones 32).
- **Blits** (`drv/v3d_blit.c`): `v3d_tlb_blit_fast` (colour, a job still
  open that wrote the whole source: an extra store), `v3d_tfu_blit` (whole
  surface, same format, no scaling), `v3d_tlb_blit` (tile-aligned boxes;
  colour, depth, stencil; MSAA either side), `v3d_stencil_blit`,
  `v3d_render_blit` (a textured quad). The tile-buffer paths need the same
  render-target format (different formats only if neither is emulated in
  the shader), no scissor, equal boxes (`check_tlb_blit_ok`, `:345-399`); a
  resolve needs internal type 8 or 16F (the same condition as blending).
  MSAA resolve: `STORE_TILE_BUFFER_GENERAL` with 4x decimation
  (`v3dx_rcl.c:157-168`).
- **MSAA objects:** 4x mode in both binning and rendering configuration,
  double-buffer off, smaller tiles; multisampled storage is one level at
  twice the width and height (`drv/v3d_resource.c:616-648`), stored with
  all samples; `rasterizer_oversample_mode` and `SAMPLE_STATE` (91) for the
  sample mask (`v3dx_emit.c:324-334`, `:730-738`). Mesa accepts 4 samples
  for any format it supports (`v3d_screen.c:424`); ES 3.0 contexts refuse
  integer formats with samples (`main/multisample.c:237-249`).

### B.4 The GPU for ES 3.1

- **CSD registers** (`kernel/v3d_regs.h:407-478`, core registers, V3D 4.x
  offsets): `V3D_CSD_STATUS` 0x900 (completed jobs in bits 11:4, active 3:2,
  current and queued dispatch bits 1 and 0), `V3D_CSD_QUEUED_CFG0`-`6`
  0x904-0x91c, `V3D_CSD_CURRENT_CFG0`-`6` 0x920-0x938, `V3D_CSD_CURRENT_ID0`/`1`
  0x93c/0x940; the interrupt bit `V3D_INT_CSDDONE` is bit 7 on 4.x. ogles2's
  `v3d_regs.h` has none of them yet; they are written through `LE32`
  (B.2).
- **Configuration words** (`mesa/src/broadcom/common/v3d_csd.h:27-41`,
  filled in `v3d_launch_grid`, `drv/v3dx_draw.c:1486-1563`): CFG0-2 the work
  group count of x, y, z in bits 31:16 (offsets in 15:0, 0 in GL); CFG3
  work groups per supergroup (bits 11:8, 0 = 16), batches per supergroup
  minus one (19:12) and the work group size (7:0, 256 written as 0); CFG4
  the number of batches minus one; CFG5 the shader address with the
  propagate-NaNs (bit 2, V3D before 7.1), single-segment (bit 1) and
  threading (bit 0, set when the shader runs 4 threads,
  `v3dx_draw.c:1535-1540`) flags; CFG6 the uniforms address. The supergroup
  choice is `v3d_csd_choose_workgroups_per_supergroup` (`v3d_util.c:33-99`);
  batches per supergroup = round-up(work groups per supergroup x size /
  16).
- **Start and wait** (`kernel/v3d_sched.c`, `v3d_csd_job_run`): nothing is
  dispatched when a count is 0; invalidate the caches (as ogles2 does
  before binning); write CFG1-CFG6, then CFG0, which starts the job;
  one dispatch can be queued behind the current one (`CSD_STATUS` bits 0
  and 1), and ogles2 writes only when both are clear; completion is the
  completed-jobs counter (8 bits, wrapping) changing (Mesa's simulator polls
  it, `mesa/src/broadcom/simulator/v3dx_simulator.c:208-249`). Timeout: the
  kernel treats a job as hung only when `CURRENT_CFG4` (batches left) has
  not changed since the last check (`v3d_csd_job_timedout`).
- **Cache clean** (`kernel/v3d_gem.c`, `v3d_clean_caches`), after a CSD job
  and after a binning/render job whose shaders wrote memory, before the job
  counts as done: wait until `L2TCACTL.L2TFLS` is clear (GFXH-1897); write
  `L2TCACTL = TMUWCF` (bit 8) and wait for it to clear; write
  `L2TFLS | FLM_CLEAN<<1` (FLM bits 2:1, clean = 2) and wait for `L2TFLS` to
  clear (raw values in B.2). ogles2 does only the invalidation
  (`v3d_invalidate_caches`: L2T flush and the slice caches). Mesa marks such
  jobs by prog data's `tmu_dirty_rcl` (set for any TMU write, spills included)
  and makes a later job reading the written buffers wait
  (`drv/v3d_job.c:206-213`, `v3dx_draw.c:1192-1198`); compute jobs run one
  after another. `glMemoryBarrier`: Mesa submits the jobs with TMU writes for
  the shader buffer and image bits (`drv/v3d_context.c:94-114`).
- **Indirect:** `glDispatchComputeIndirect` maps the 12 bytes on the CPU
  after the writers finish (`v3dx_draw.c:1462-1479`); the plan reads
  indirect draw commands the same way (stage D item 3). For the later
  optimisation, the hardware's indirect draws: the packets (33: mode, index
  type, record count, restart, address, stride in 4-byte units; 37: mode,
  count, address, stride) read GL's `DrawArraysIndirectCommand` and
  `DrawElementsIndirectCommand` as they are (Mesa passes the GL buffer
  straight to them); `INDEX_BUFFER_SETUP` points at the whole index buffer,
  so `firstIndex` counts from its start; the binning waits for the jobs that
  wrote the buffer, and double buffering is off (`v3dx_draw.c:1154-1198`,
  `:1305-1353`, `:1406`).
- **Storage and images in shaders**
  (`mesa/src/broadcom/compiler/nir_to_vir.c:502-725`): TMU general reads and
  writes (`TMUD` data, then the address to `TMUAU` with a configuration
  word: operation, per-pixel bit, type), atomic operations as TMU operations
  (add, sub, xchg, cmpxchg, min/max, and, or, xor; `cle` 87-100), `TMUWT`
  after stores, the barrier as a TMU flush then the `SYNCB` barrier.
  Uniform values (`drv/v3d_uniforms.c`): `QUNIFORM_SSBO_OFFSET` the
  buffer's address plus its offset, `_GET_SSBO_SIZE` its size,
  `QUNIFORM_IMAGE_TMU_CONFIG_P0` the image's texture state address (unit in
  the data word's top byte), `QUNIFORM_IMAGE_WIDTH`/`HEIGHT`/`DEPTH` the
  level's size, `_ARRAY_SIZE` the layers, `QUNIFORM_NUM_WORK_GROUPS` and
  `_WORK_GROUP_SIZE` the dispatch's, `QUNIFORM_SHARED_OFFSET` the shared
  memory's address, `_SHARED_SIZE` the size per work group. Robust access:
  the key's `robust_storage_access` and `robust_image_access`
  (`v3d_compiler.h:373-376`).
- **Shared memory:** the shader addresses
  `SHARED_OFFSET + wg_in_mem x shared_size`, where `wg_in_mem` comes from
  the payload and, for work
  groups of more than one invocation, is masked to 16 - local invocation
  index bits (those are `ffs(npot(max(size, 64))) - 1`, 6 to 8;
  `nir_to_vir.c:4905-4925`): so the block needs
  `shared_size x min(work groups, 2^(16 - bits))` bytes, at most 32 KB x
  1024 = 32 MB, and for
  one-invocation groups `shared_size x min(work groups, 65536)`. Mesa
  allocates `shared_size x num_wgs` in 32 bits (`v3dx_draw.c:1542-1550`),
  which can overflow; zero-initialising it assumes whole 4 KB pages
  (`vir.c:817-829`). Spills: `qpu_count x 4 x spill_size`
  (`drv/v3d_program.c:547-561`). Image formats: every ES 3.1 one
  (`drv/v3d_screen.c:525-540`); storage buffer offsets aligned to 4.
- **Multisample textures and samples:** each pixel a 2x2 quad (texture
  state with twice the width and height); `texelFetch` per sample is
  lowered to a plain fetch (`v3d_nir_lower_txf_ms.c`); `SAMPLE_STATE` (91):
  coverage and a 4-bit mask; sample positions for 4x
  (`drv/v3d_context.c:361-375`): (0.375, 0.125), (0.875, 0.375), (0.125,
  0.625), (0.625, 0.875).
- **Gather and stencil texturing:** gather mode and component in P2
  (`v3d_tex.c:258-263`; the result reordered by the compiler); stencil of a
  D24S8 texture read as `RGBA8UI` with swizzle XXXX
  (`v3dx_format_table.c:152`), of D32F_S8 from its separate R8UI stencil.
- **Framebuffers without attachments:** a store of buffer NONE in the
  render list (`v3dx_rcl.c:314-321`).

### B.5 Tests and ports

- **dEQP port** (`ports/deqp`): `build.sh` copies `framework`,
  `modules/glshared`, `modules/gles2` and `data/gles2` (`:65`), defines
  `DEQP_SUPPORT_GLES2` (`:99`), lists the framework sources (`:112-164`) and
  the module's (`:165-166`), links `deqp-gles2` (`:193`). GLES3 and GLES31
  are separate programs from `modules/gles3` (entry
  `tes3TestPackageEntry.cpp`; data `data/gles3` and
  `external/graphicsfuzz/data/gles3/graphicsfuzz`) and `modules/gles31`
  (`tes31TestPackageEntry.cpp`, `data/gles31`); `tgl45es3*` and `tgl45es31*`
  are desktop GL's and stay out (unverified whether they would build). The
  platform `src/tcuAmigaPlatform.cpp` refuses any API but ES 2.0 (`:101`),
  sets its tags (`:115-118`; it already accepts 4 samples, `:108-110`) and
  calls `glw::initES20` (`:127`): ES3 needs the version tag and
  `initES30`/`initES31`, which the CTS has. `caselists.sh` reads
  `gles2-main.txt` only (`:10`), `run_groups.py` runs package
  `ogles2-m7-1` only (`:20`): both are to take the module, the list and the
  package as arguments. (Done for ES 3.0 in stage A item 6, 2026-10-23:
  `MODULE=gles3` for `build.sh` and `caselists.sh`, `--package=` for
  `run_groups.py`, package `m8-2`; ES 3.1 adds `gles31` the same way.) The must-pass configurations
  (`cts/external/openglcts/data/gl_cts/data/mustpass/gles/aosp_mustpass/main/mustpass.xml`):
  `main` with `rgba8888d24s8ms0` and `multisample` with `rgba8888d24s8ms4`,
  256x256, on any OS.
- **Test packages:** a test is `tests/<mN_name>/<name>.c` with a Makefile
  rule and an entry in `all`; a package is `tests/a1200/<name>/` (`build.sh`,
  `Run-M1`, `ReadMe.txt`, `textfiles`, `notes-template.txt`), built by
  `tests/a1200/build_package.sh <name>`; `m8-1` (this work's own tests,
  `m8_es3`, from stage A) starts as a copy of `m7-4`, with its `libs`
  assigned first (§3); `m8-2` runs dEQP-GLES3 (stage B on) and `m8-3`
  dEQP-GLES31 (stage D), as `m7-1` runs dEQP-GLES2.
- **SDL ports:** `OS3_GLES2_Wanted` accepts only profile ES with major
  version 2 (`ports/sdl2/src/video/amigaos3/SDL_os3opengles2.c:52-57`, the
  same file in `ports/sdl3` `:53-56`), so an ES 3 request goes to MiniGL or
  fails; the context's tags are built in `OS3_GLES2_CreateContext` (SDL2
  `:168-173`, SDL3 `:175-180`). SDL3's GLES2 renderer looks for
  `GL_EXT_sRGB_write_control` (`src/render/opengles2/SDL_render_gles2.c:2442`
  in the port's sources).
- **gl4es** (`~/gl4es`, the port's pinned sources): the GLES extensions it
  probes are in `src/glx/hardext.c` (`OES_depth24` `:327`,
  `OES_texture_stencil8` `:335`, `EXT_texture_rg` `:338`, the float and
  half-float ones only with its `floattex` option `:339-343`,
  `EXT_frag_depth` `:377`); `src/gl/gles.h` only declares the others.
