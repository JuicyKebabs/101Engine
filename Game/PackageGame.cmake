cmake_minimum_required(VERSION 3.20)

if(NOT CONFIG STREQUAL "Release")
    message(FATAL_ERROR "Build 101GamePackage with the Release configuration.")
endif()

string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef package_id)
set(package "${PACKAGE_ROOT}/101Game-${CONFIG}-${package_id}")
set(staging "${package}.staging")

if(EXISTS "${staging}" OR EXISTS "${package}")
    message(FATAL_ERROR "Package directory already exists: ${package}")
endif()

file(MAKE_DIRECTORY "${staging}/shaders/MeshVariants")
file(COPY "${PROJECT_DIR}/project.101" "${PROJECT_DIR}/asset" DESTINATION "${staging}")
file(COPY "${RENDERER_SHADERS}/" DESTINATION "${staging}/shaders")
file(COPY
    "${PROJECT_DIR}/FrameWork/shaders/MeshVariants/"
    DESTINATION "${staging}/shaders/MeshVariants")
file(COPY
    "${PROJECT_DIR}/Renderer/shaders/Common.hlsli"
    DESTINATION "${staging}/shaders/MeshVariants")

file(COPY
    "${FRAMEWORK_DLL}" "${RENDERER_DLL}" "${GAME_CODE_DLL}" "${DXC_DLL}" "${DXIL_DLL}" "${BAKER}"
    "${PROJECT_DIR}/third_party/Assimp/bin/Release/assimp-vc145-mt.dll"
    DESTINATION "${staging}")
configure_file("${GAME}" "${staging}/101Game.exe" COPYONLY)

get_filename_component(baker_name "${BAKER}" NAME)
set(staged_baker "${staging}/${baker_name}")
execute_process(COMMAND "${staged_baker}" "${staging}" RESULT_VARIABLE bake_result)

if(NOT bake_result STREQUAL "0")
    message(FATAL_ERROR "Shader variant generation failed (${bake_result}). Staging directory: ${staging}")
endif()

file(REMOVE "${staged_baker}" "${staging}/dxil.dll")
file(RENAME "${staging}" "${package}")

message(STATUS "Game package: ${package}")
