# SPDX-License-Identifier: MIT
foreach(target IN ITEMS ogles3_resident ogles3_v3dcore)
    file(GLOB_RECURSE target_assembly "${build_dir}/CMakeFiles/${target}.dir/*.s")
    if(NOT target_assembly)
        message(FATAL_ERROR "No compiler assembly for ${target}")
    endif()
    list(APPEND assembly ${target_assembly})
endforeach()

foreach(check IN ITEMS check_fpconv check_mulshift)
    execute_process(COMMAND "${python}" "${source_dir}/tools/${check}.py" ${assembly}
        RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${check} failed")
    endif()
endforeach()
