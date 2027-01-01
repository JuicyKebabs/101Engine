# Optional CPU file conversion. The core 101Renderer target never links Assimp,
# DirectXTex, Framework or ImGui as a consequence of this helper existing.
file(GLOB_RECURSE RENDERER_ASSETS_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
)

add_library(101RendererAssets STATIC ${RENDERER_ASSETS_SOURCES})

target_include_directories(101RendererAssets PUBLIC include PRIVATE
    "${CMAKE_SOURCE_DIR}/third_party/Assimp/include"
    "${CMAKE_SOURCE_DIR}/third_party/DirectX/DirectXTex/include"
    "${CMAKE_SOURCE_DIR}/third_party/DirectX/DXC/include")

target_compile_definitions(101RendererAssets PRIVATE NOMINMAX)

target_link_libraries(101RendererAssets PUBLIC 101Renderer PRIVATE
    Renderer::DxCompiler
    bcrypt
    "$<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/third_party/Assimp/lib/Debug/assimp-vc145-mtd.lib>"
    "$<$<CONFIG:Release>:${CMAKE_SOURCE_DIR}/third_party/Assimp/lib/Release/assimp-vc145-mt.lib>"
    "$<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/third_party/DirectX/DirectXTex/lib/Debug/DirectXTex_Debug.lib>"
    "$<$<CONFIG:Release>:${CMAKE_SOURCE_DIR}/third_party/DirectX/DirectXTex/lib/Release/DirectXTex_Release.lib>"
    windowscodecs ole32)

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/ShaderVariantTests.cpp")
    add_executable(RendererShaderVariantTests tests/ShaderVariantTests.cpp)
    target_link_libraries(RendererShaderVariantTests PRIVATE 101RendererAssets)
    add_test(NAME Renderer.ShaderVariants COMMAND RendererShaderVariantTests)
endif()
