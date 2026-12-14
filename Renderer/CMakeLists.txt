include(cmake/ShaderCompiler.cmake)
renderer_find_dxc()

add_library(101Renderer SHARED
    src/Renderer.cpp
    src/Backend/ApiResult.cpp
    src/Backend/Backend.cpp
    src/Backend/Device.cpp
    src/Backend/CommandQueue.cpp
    src/Backend/CommandContext.cpp
    src/Backend/DescriptorHeap.cpp
    src/Backend/SwapChain.cpp
    src/Backend/TextureReadbackTransfer.cpp
    src/Math/Math.cpp
    src/Resource/GeometryCpuData.cpp
    src/Resource/TextureCpuData.cpp
    src/Backend/Buffer.cpp
    src/Backend/GeometryGpuData.cpp
    src/Backend/TextureGpuData.cpp
    src/Backend/FrameResources.cpp
    src/Graph/RenderPass.cpp
    src/Graph/RenderGraph.cpp
    src/Graph/RenderPassContext.cpp
    src/Graph/GraphExecutor.cpp
    src/FrameRenderer.cpp
    src/FrameDrawContext.cpp
    src/Resource/ShaderData.cpp
    src/DrawSystem.cpp
    src/DrawCommandPreparation.cpp
    src/FallbackResources.cpp
    src/SceneOutputResources.cpp
    src/Graph/FrameTextureResolver.cpp
    src/Graph/FrameResourceBindings.cpp
    src/Backend/RenderTargetTextureGpuData.cpp
    src/Resource/RenderTargetTextureRegistry.cpp
    src/Backend/DepthTexture.cpp
    src/Backend/DrawPacket.cpp
    src/Backend/PipelineGpu.cpp
    src/Backend/StructuredBufferGpuData.cpp
    src/Resource/BufferRegistry.cpp
    src/Resource/TextureReadbackRegistry.cpp
)

target_compile_features(101Renderer PUBLIC cxx_std_20)
target_compile_options(101Renderer PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

# ディレクトリのインクルード
target_include_directories(101Renderer
    # 自身と利用側に利用経路を公開
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    # Renderer内部でのみ使用
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/directX/d3dx12"
)

# プリプロセッサ定義
target_compile_definitions(101Renderer
    PRIVATE
        RENDERER_BUILD_DLL
        NOMINMAX
)

# ライブラリのリンク
target_link_libraries(101Renderer
    PRIVATE
        d3d12
        dxgi
        dxguid
        Renderer::DxCompiler
)

# Stage the Renderer DLL dependency alongside the Renderer binary.
add_custom_target(RendererDxcRuntime
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:101Renderer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:Renderer::DxCompiler>" "$<TARGET_FILE_DIR:101Renderer>"
    VERBATIM)
add_dependencies(101Renderer RendererDxcRuntime)

if(BUILD_TESTING)
    add_executable(RendererFrameSubmissionTests tests/FrameSubmissionTests.cpp)
    target_compile_definitions(RendererFrameSubmissionTests PRIVATE NOMINMAX)
    target_link_libraries(RendererFrameSubmissionTests PRIVATE 101Renderer user32)
    target_include_directories(RendererFrameSubmissionTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    add_test(NAME Renderer.FrameSubmission COMMAND RendererFrameSubmissionTests)
endif()


set(RENDERER_SHADER_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(RENDERER_GENERATED_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(RENDERER_SHADER_INPUTS
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Common.hlsli"
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/MaterialParams.hlsli"
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/DisplayTransform.hlsli")
set(RENDERER_BUILTIN_SHADER_OUTPUTS)
set(RENDERER_SHADER_OUTPUTS)

foreach(shader IN ITEMS MeshVS FullscreenVS ColorPS TexturePS ExtraPS LitPS DisplayPS)
    if(shader MATCHES "VS$")
        set(profile vs_6_0)
    else()
        set(profile ps_6_0)
    endif()

    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.hlsl")
    set(output "${RENDERER_SHADER_DIRECTORY}/${shader}.cso")
    set(header_options)
    if(shader MATCHES "^(MeshVS|FullscreenVS|DisplayPS)$")
        set(header "${RENDERER_GENERATED_DIRECTORY}/Builtin${shader}.h")
        set(header_options HEADER "${header}" SYMBOL "Builtin${shader}")
        list(APPEND RENDERER_BUILTIN_SHADER_OUTPUTS "${output}" "${header}")
    else()
        list(APPEND RENDERER_SHADER_OUTPUTS "${output}")
    endif()

    renderer_compile_shader("${output}" "${source}" "${profile}" main 2018
        ${header_options} DEPENDS ${RENDERER_SHADER_INPUTS})
endforeach()

foreach(shader IN ITEMS FallbackVS FallbackPS)
    if(shader STREQUAL "FallbackVS")
        set(profile vs_6_0)
    else()
        set(profile ps_6_0)
    endif()

    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.hlsl")
    set(output "${RENDERER_GENERATED_DIRECTORY}/${shader}.cso")
    set(header "${RENDERER_GENERATED_DIRECTORY}/Builtin${shader}.h")
    renderer_compile_shader("${output}" "${source}" "${profile}" main 2018
        HEADER "${header}" SYMBOL "Builtin${shader}" DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Common.hlsli")
    list(APPEND RENDERER_BUILTIN_SHADER_OUTPUTS "${output}" "${header}")
endforeach()

add_custom_target(RendererBuiltinShaders DEPENDS ${RENDERER_BUILTIN_SHADER_OUTPUTS})
add_dependencies(101Renderer RendererBuiltinShaders)

add_custom_target(RendererShaderAssets DEPENDS ${RENDERER_SHADER_OUTPUTS})
add_dependencies(RendererShaderAssets RendererBuiltinShaders)

if(BUILD_TESTING)
    add_executable(RendererGeometryDataTests tests/GeometryDataTests.cpp)
    target_compile_definitions(RendererGeometryDataTests PRIVATE NOMINMAX)
    target_link_libraries(RendererGeometryDataTests PRIVATE 101Renderer)
    add_test(NAME Renderer.GeometryData COMMAND RendererGeometryDataTests)
endif()
