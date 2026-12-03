# Compiling shader files owned by Framework.
set(FRAMEWORK_SHADER_DIRECTORY "${CMAKE_BINARY_DIR}/Framework/shaders")
set(FRAMEWORK_SKINNING_SHADER "${FRAMEWORK_SHADER_DIRECTORY}/SkinnedMeshVS.cso")
set(FRAMEWORK_SKINNING_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../shaders/SkinnedMeshVS.hlsl")
set(FRAMEWORK_SKINNING_COMMON "${CMAKE_SOURCE_DIR}/Renderer/shaders/Common.hlsli")

renderer_compile_shader("${FRAMEWORK_SKINNING_SHADER}" "${FRAMEWORK_SKINNING_SOURCE}" vs_6_0 main 2018
    DEPENDS "${FRAMEWORK_SKINNING_COMMON}")

add_custom_target(FrameworkShaderAssets DEPENDS "${FRAMEWORK_SKINNING_SHADER}")
