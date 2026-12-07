cmake_minimum_required(VERSION 3.20)
project(101Engine)

include(CTest)

# Stage1: 101FrameworkをDLL化したため、ランタイムライブラリを動的(/MD, /MDd)に変更
# Debug   -> MultiThreadedDebugDLL (/MDd)
# Release -> MultiThreadedDLL      (/MD)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Keep Japanese comments and source literals independent of the host code page.
add_compile_options("$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

option(ENGINE101_BUILD_ENGINE "Build Framework, GamecCode, Editor, and Game" ON)
option(ENGINE101_BUILD_RENDERER_SANDBOX "Build RendererSandbox" ON)

add_subdirectory(Renderer)

if(ENGINE101_BUILD_ENGINE OR ENGINE101_BUILD_RENDERER_SANDBOX)
    add_subdirectory(RendererAssets)
    include("${CMAKE_CURRENT_SOURCE_DIR}/FrameWork/cmake/FrameworkShaderAssets.cmake")

    # Application executables share the per-configuration runtime directory.
    if(ENGINE101_BUILD_ENGINE)
        set(runtime_shader_directory "$<TARGET_FILE_DIR:101Game>/shaders")
    else()
        set(runtime_shader_directory "$<TARGET_FILE_DIR:RendererSandbox>/shaders")
    endif()
    add_custom_target(EngineShaderAssets
        COMMAND ${CMAKE_COMMAND} -E make_directory "${runtime_shader_directory}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_BINARY_DIR}/Renderer/shaders" "${runtime_shader_directory}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FRAMEWORK_SKINNING_SHADER}" "${runtime_shader_directory}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/FrameWork/shaders/MeshVariants" "${runtime_shader_directory}/MeshVariants"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/Renderer/shaders/Common.hlsli" "${runtime_shader_directory}/MeshVariants/Common.hlsli"
        VERBATIM)
    add_dependencies(EngineShaderAssets RendererShaderAssets FrameworkShaderAssets)
endif()

# Renderer専用実行環境
if(ENGINE101_BUILD_RENDERER_SANDBOX)
    add_subdirectory(RendererSandbox)
endif()

# Engine実行環境
if(ENGINE101_BUILD_ENGINE)
    add_subdirectory(Framework)
    add_subdirectory(Game/GameCode)
    add_subdirectory(Editor)
    add_subdirectory(Game)

    # テスト環境の追加
    if(BUILD_TESTING)
        add_subdirectory(Tests)
    endif()
endif()
