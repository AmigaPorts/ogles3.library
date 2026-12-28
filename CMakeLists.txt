# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.14)
project(ogles3.library VERSION 1.1.0 LANGUAGES C ASM)

set(CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CPM-init)

if(NOT TARGET rtg3d)
    CPMGetPackage(rtg3d.library)
endif()

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${PROJECT_SOURCE_DIR}/install" CACHE PATH "Install path" FORCE)
endif()

option(OGLES3_BUILD_TESTS "Build the 68k ABI and smoke test programs" ON)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
include(NvidiaProgram)

sfdc(sfd/ogles3_lib.sfd)
target_include_directories(ogles3 INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_BINARY_DIR}/gen/include)

set(frontend_sources
    ogles3/library.c ogles3/log.c ogles3/context.c ogles3/nvidia_target.c ogles3/nvidia_draw.c ogles3/nvidia_batch.c ogles3/nvidia_compiler.c ogles3/nvidia_cache.c ogles3/device.c ogles3/runtime.c
    ogles3/state.c ogles3/display.c ogles3/job.c ogles3/frame.c ogles3/program.c
    ogles3/draw.c ogles3/v3dp.c ogles3/blake3.c ogles3/texture.c ogles3/buffer.c
    ogles3/convert.c ogles3/texels.c ogles3/compiler.c ogles3/fbo.c ogles3/copy.c ogles3/share.c ogles3/debug.c
    ogles3/debug_khr.c ogles3/gles2_ext.c ogles3/variant_key.c ogles3/vao.c
    ogles3/sync.c ogles3/query.c ogles3/blit.c ogles3/xfb.c ogles3/compute.c
    ogles3/rtg_owner.c ogles3/rtg_draw.c ogles3/rtg_program.c
)
set(gen "${CMAKE_CURRENT_BINARY_DIR}/gen")
set(generated
    "${gen}/include/libraries/ogles3_dispatch.h" "${gen}/include/proto/ogles3.h"
    "${gen}/ogles3/ogles2_api.h" "${gen}/ogles3/dispatch_table.c" "${gen}/ogles3/stubs.c"
    "${gen}/client/agl_gen.c" "${gen}/client/procaddr.c" "${gen}/tests/abi_layout.c"
)
add_custom_command(OUTPUT ${generated}
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/gen/gen_ogles2.py"
        --out "${gen}" --impl-dir "${PROJECT_SOURCE_DIR}/ogles3"
    DEPENDS gen/gen_ogles2.py gen/api.txt gen/agl.txt gen/abi_order.txt gen/khronos/gl.xml ${frontend_sources}
    VERBATIM
)
add_custom_target(ogles3_generate DEPENDS ${generated})
add_dependencies(ogles3 ogles3_generate)

set(cpu -m68020 -m68881 -mcrt=clib2)
if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION VERSION_LESS 7)
    # The upstream GCC 6 toolchain can remove the truncation in float-to-int conversions.
    list(APPEND cpu -fbbb=abcfhilmnprsz0)
endif()

add_library(ogles3_v3dcore STATIC
    v3dcore/hw/v3d_assembler.c v3dcore/hw/v3d_clbuf.c v3dcore/hw/v3d_commands.c
    v3dcore/hw/v3d_context.c v3dcore/hw/v3d_device.c v3dcore/hw/v3d_frame.c
    v3dcore/hw/v3d_hw.c v3dcore/hw/v3d_mem_allocvec.c v3dcore/hw/v3d_submit_timeout.c
    v3dcore/hw/v3d_texture.c v3dcore/hw/v3d_debug.c v3dcore/hw/v3d_gpu_lock.c
    v3dcore/hw/v3d_tfu.c v3dcore/hw/v3d_csd.c
)
target_include_directories(ogles3_v3dcore PUBLIC v3dcore/include PRIVATE v3dcore/hw)
target_compile_definitions(ogles3_v3dcore PRIVATE MGLV3D_NO_LOGGING)
set_source_files_properties(v3dcore/hw/v3d_debug.c PROPERTIES COMPILE_DEFINITIONS DEBUG)
target_compile_options(ogles3_v3dcore PRIVATE ${cpu} -std=c99 -O2 -fno-strict-aliasing
    -fno-builtin-cos -fno-builtin-sin -finline-functions -save-temps=obj)

add_executable(ogles3_resident
    ogles3/start.s ${frontend_sources} "${gen}/ogles3/dispatch_table.c" "${gen}/ogles3/stubs.c"
)
add_dependencies(ogles3_resident ogles3_generate ogles3)
target_compile_definitions(ogles3_resident PRIVATE OGLES3_ES3_CONTEXTS OGLES3_ES31_CONTEXTS)
target_compile_options(ogles3_resident PRIVATE ${cpu} "$<$<COMPILE_LANGUAGE:C>:-save-temps=obj>" -ffreestanding -O3 -fomit-frame-pointer -fno-strict-aliasing)
target_include_directories(ogles3_resident PRIVATE include "${gen}/include" ogles3 "${gen}/ogles3" v3dcore/hw)
target_link_options(ogles3_resident PRIVATE ${cpu} -nostdlib -nostartfiles -nodefaultlibs
    "-Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/ogles3.library.map")
target_link_libraries(ogles3_resident PRIVATE rtg3d ogles3 ogles3_v3dcore ogles_nvidia_program gcc)

# Verify the unstripped Hunk's relocations before producing the installed binary.
set_target_properties(ogles3_resident PROPERTIES OUTPUT_NAME ogles3.library.debug)
set(ogles3_binary "${CMAKE_CURRENT_BINARY_DIR}/Libs/ogles3.library")
add_custom_command(OUTPUT "${ogles3_binary}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/Libs"
    COMMAND "${CMAKE_COMMAND}" "-Dpython=${Python3_EXECUTABLE}"
        "-Dbuild_dir=${CMAKE_CURRENT_BINARY_DIR}" "-Dsource_dir=${PROJECT_SOURCE_DIR}"
        -P "${PROJECT_SOURCE_DIR}/cmake/check_assembly.cmake"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/gen/verify_table.py"
        "$<TARGET_FILE:ogles3_resident>" "${PROJECT_SOURCE_DIR}/gen/abi_order.txt"
    COMMAND "${CMAKE_STRIP}" -o "${ogles3_binary}" "$<TARGET_FILE:ogles3_resident>"
    DEPENDS ogles3_resident cmake/check_assembly.cmake tools/check_fpconv.py tools/check_mulshift.py
        gen/verify_table.py gen/abi_order.txt
    VERBATIM
)
add_custom_target(ogles3.library ALL DEPENDS "${ogles3_binary}")

add_library(ogles3_client STATIC
    client/ogles3_open.c client/agl.c client/lvo.s "${gen}/client/agl_gen.c" "${gen}/client/procaddr.c"
)
add_dependencies(ogles3_client ogles3_generate)
set_target_properties(ogles3_client PROPERTIES OUTPUT_NAME ogles3)
target_compile_options(ogles3_client PRIVATE ${cpu} -O3 -fomit-frame-pointer -fno-strict-aliasing)
target_include_directories(ogles3_client PUBLIC include "${gen}/include")

add_executable(OGLES3Log cmd/OGLES3Log.c)
target_compile_options(OGLES3Log PRIVATE ${cpu})
target_link_options(OGLES3Log PRIVATE ${cpu})
target_link_libraries(OGLES3Log PRIVATE ogles3_client)

if(OGLES3_BUILD_TESTS)
    foreach(test IN ITEMS abi_layout abi_probe smoke async clear raster)
        if(test STREQUAL "abi_layout")
            add_executable(ogles3_${test} "${gen}/tests/abi_layout.c")
        else()
            add_executable(ogles3_${test} "tests/${test}/${test}.c")
        endif()
        target_compile_options(ogles3_${test} PRIVATE ${cpu})
        target_link_options(ogles3_${test} PRIVATE ${cpu})
        target_link_libraries(ogles3_${test} PRIVATE ogles3_client)
    endforeach()
endif()

# The native compiler and its notices are distributed together in the upstream release.
set(release_archive "${PROJECT_SOURCE_DIR}/release/dist/ogles3-1.1.lha")
set(release_stage "${CMAKE_CURRENT_BINARY_DIR}/release")
set(compiler "${release_stage}/ogles3/Libs/v3dglslc3")
set(mesa_licences "${release_stage}/ogles3/licences/Mesa")
add_custom_command(OUTPUT "${compiler}" "${mesa_licences}/ReadMe"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${release_stage}"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${release_stage}"
        "${CMAKE_COMMAND}" -E tar xf "${release_archive}" ogles3/Libs/v3dglslc3 ogles3/licences/Mesa
    DEPENDS "${release_archive}"
    VERBATIM
)
add_custom_target(ogles3_shader_compiler ALL DEPENDS "${compiler}" "${mesa_licences}/ReadMe")

CPMGetPackage(GM206Compiler)
install(PROGRAMS "${ogles3_binary}" "${compiler}" "${GM206Compiler_SOURCE_DIR}/Libs/gm206glslc" DESTINATION Libs)
install(DIRECTORY "${GM206Compiler_SOURCE_DIR}/licences/" DESTINATION Developer/ogles3/licences/gm206glslc)
install(DIRECTORY "${mesa_licences}" DESTINATION Developer/ogles3/licences)
install(TARGETS OGLES3Log RUNTIME DESTINATION C)
install(TARGETS ogles3_client ARCHIVE DESTINATION SDK/lib)
install(FILES sfd/ogles3_lib.sfd DESTINATION Developer/sfd)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/include/" DESTINATION Developer/include)
install(FILES sfd/ogles3_lib.sfd DESTINATION SDK/sfd)
install(DIRECTORY include/ "${gen}/include/" DESTINATION SDK/include)
install(FILES release/ogles3.doc release/GettingStarted.txt DESTINATION SDK/doc)
install(FILES LICENSE DESTINATION Developer/ogles3)
install(DIRECTORY licences/ DESTINATION Developer/ogles3/licences)

add_executable(RTGGLES3Check tests/rtg_owner.c)
target_compile_options(RTGGLES3Check PRIVATE ${cpu})
target_link_options(RTGGLES3Check PRIVATE ${cpu})
target_link_libraries(RTGGLES3Check PRIVATE rtg3d ogles3_client)

add_executable(RTGGLES3Pixels tests/rtg_pixels.c)
target_compile_options(RTGGLES3Pixels PRIVATE ${cpu})
target_link_options(RTGGLES3Pixels PRIVATE ${cpu})
target_link_libraries(RTGGLES3Pixels PRIVATE ogles3_client)

add_executable(RTGGLES3NamedPixels EXCLUDE_FROM_ALL tests/rtg_named_pixels.c)
target_compile_options(RTGGLES3NamedPixels PRIVATE ${cpu})
target_link_options(RTGGLES3NamedPixels PRIVATE ${cpu})
target_link_libraries(RTGGLES3NamedPixels PRIVATE ogles3_client)
