file(GLOB_RECURSE RENDERER_SANDBOX_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

add_executable(RendererSandbox WIN32
    ${RENDERER_SANDBOX_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/../Config/Windows/101Engine.manifest"
)


target_compile_definitions(RendererSandbox
    PRIVATE
        NOMINMAX
)

target_link_libraries(RendererSandbox
    PRIVATE
        101RendererAssets
        user32
)

set(SANDBOX_SHADER_OUTPUTS)
foreach(shader TriangleVS TrianglePS)
    if(shader STREQUAL "TriangleVS")
        set(profile vs_6_0)
    else()
        set(profile ps_6_0)
    endif()

    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.hlsl")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/shaders/${shader}.cso")
    renderer_compile_shader("${output}" "${source}" "${profile}" main 2018)
    list(APPEND SANDBOX_SHADER_OUTPUTS "${output}")
endforeach()

add_custom_target(RendererSandboxShaderAssets
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:RendererSandbox>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SANDBOX_SHADER_OUTPUTS} "$<TARGET_FILE_DIR:RendererSandbox>/shaders"
    DEPENDS ${SANDBOX_SHADER_OUTPUTS}
    VERBATIM)

add_dependencies(RendererSandbox RendererSandboxShaderAssets EngineShaderAssets)

add_custom_command(TARGET RendererSandbox POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<IF:$<CONFIG:Debug>,${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Debug/assimp-vc145-mtd.dll,${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Release/assimp-vc145-mt.dll>"
        "$<TARGET_FILE_DIR:RendererSandbox>"
    VERBATIM)

if(BUILD_TESTING)
    add_executable(RendererMeshVariantTests
        tests/MeshVariantTests.cpp
        "${CMAKE_SOURCE_DIR}/Editor/Modules/SceneEditor/src/Rendering/EditorSelectionPassShaders.cpp")
    target_compile_definitions(RendererMeshVariantTests PRIVATE NOMINMAX)
    target_link_libraries(RendererMeshVariantTests PRIVATE 101RendererAssets)
    add_dependencies(RendererMeshVariantTests RendererSandbox)
    add_test(NAME Renderer.MeshVariants
        COMMAND RendererMeshVariantTests "$<TARGET_FILE_DIR:RendererSandbox>/shaders"
            "${CMAKE_SOURCE_DIR}/Editor/Modules/SceneEditor/shaders")
endif()
