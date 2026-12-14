# Game

file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

add_executable(101Game WIN32
    ${GAME_SOURCES}
    ${CMAKE_SOURCE_DIR}/Config/Windows/101Engine.manifest
)

add_custom_command(TARGET 101Game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Debug/assimp-vc145-mtd.dll>
        $<$<CONFIG:Release>:${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Release/assimp-vc145-mt.dll>
        $<TARGET_FILE_DIR:101Game>
)

add_custom_command(TARGET 101Game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:101Framework>
        $<TARGET_FILE_DIR:101Game>
)

add_custom_command(TARGET 101Game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:GameCode>
        $<TARGET_FILE_DIR:101Game>
)

target_include_directories(101Game PRIVATE
    ${CMAKE_SOURCE_DIR}/Framework/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(101Game PRIVATE 101Framework)

add_dependencies(101Game EngineShaderAssets)

# Compile a Game executable that reads only the baked shader variants.
add_executable(101GameDistribution WIN32 EXCLUDE_FROM_ALL
    ${GAME_SOURCES}
    "${CMAKE_SOURCE_DIR}/Config/Windows/101Engine.manifest")

target_include_directories(101GameDistribution PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(101GameDistribution PRIVATE 101Framework)
target_compile_definitions(101GameDistribution PRIVATE ENGINE101_PACKAGED_SHADER_VARIANTS)

add_executable(ShaderVariantBaker EXCLUDE_FROM_ALL tools/ShaderVariantBaker.cpp)
target_link_libraries(ShaderVariantBaker PRIVATE 101Framework)

# Stage one asset snapshot, bake against it, then publish the complete folder.
add_custom_target(101GamePackage
    COMMAND "${CMAKE_COMMAND}"
        "-DCONFIG=$<CONFIG>"
        "-DPROJECT_DIR=${CMAKE_SOURCE_DIR}"
        "-DPACKAGE_ROOT=${CMAKE_BINARY_DIR}/packages"
        "-DRENDERER_SHADERS=${CMAKE_BINARY_DIR}/Renderer/shaders"
        "-DGAME=$<TARGET_FILE:101GameDistribution>"
        "-DBAKER=$<TARGET_FILE:ShaderVariantBaker>"
        "-DFRAMEWORK_DLL=$<TARGET_FILE:101Framework>"
        "-DRENDERER_DLL=$<TARGET_FILE:101Renderer>"
        "-DGAME_CODE_DLL=$<TARGET_FILE:GameCode>"
        "-DDXC_DLL=$<TARGET_FILE:Renderer::DxCompiler>"
        "-DDXIL_DLL=$<TARGET_FILE_DIR:Renderer::Dxc>/dxil.dll"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/PackageGame.cmake"
    DEPENDS 101GameDistribution ShaderVariantBaker GameCode RendererShaderAssets
    VERBATIM)
