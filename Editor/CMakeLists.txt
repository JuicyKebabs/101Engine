# Editor

set(IMGUIZMO_SOURCE_DIR "${CMAKE_SOURCE_DIR}/third_party/ImGuizmo/src")

set(IMGUI_SOURCES
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_draw.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_tables.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_widgets.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_demo.cpp
	${CMAKE_SOURCE_DIR}/third_party/ImGui/misc/cpp/imgui_stdlib.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/backends/imgui_impl_win32.cpp
)

file(GLOB_RECURSE EDITOR_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

add_executable(101Editor WIN32
    ${EDITOR_SOURCES}
    ${IMGUI_SOURCES}
    "${IMGUIZMO_SOURCE_DIR}/ImGuizmo.cpp"
    ${CMAKE_SOURCE_DIR}/Config/Windows/101Engine.manifest
)

target_compile_definitions(101Editor PRIVATE
    ENGINE_BUILD_CONFIGURATION="$<CONFIG>"
)

target_include_directories(101Editor PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    "${IMGUIZMO_SOURCE_DIR}"
)

add_custom_command(TARGET 101Editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Debug/assimp-vc145-mtd.dll>
        $<$<CONFIG:Release>:${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Release/assimp-vc145-mt.dll>
        $<TARGET_FILE_DIR:101Editor>
)

add_custom_command(TARGET 101Editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:101Framework>
        $<TARGET_FILE_DIR:101Editor>
)

target_link_libraries(101Editor PRIVATE 101EditorCore 101Framework shell32 ole32)
add_dependencies(101Editor GameCode)

add_custom_command(TARGET 101Editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:GameCode>
        $<TARGET_FILE_DIR:101Editor>
)

# Editor private shader compile
set(EDITOR_SHADER_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(EDITOR_SHADER_OUTPUTS "")

foreach(EDITOR_SHADER EditorVS EditorPS SolidMaskPS AlphaMask OutlinePS Collider PickingVS PickingSolidPS PickingTexturePS)
    set(entry main)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${EDITOR_SHADER}.hlsl")
    if(EDITOR_SHADER MATCHES "^Picking")
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Picking.hlsl")
        set(entry "${EDITOR_SHADER}")
    endif()

    if(EDITOR_SHADER STREQUAL "EditorVS" OR EDITOR_SHADER STREQUAL "PickingVS")
        set(profile vs_6_0)
    else()
        set(profile ps_6_0)
    endif()

    set(output_name "${EDITOR_SHADER}")
    if(EDITOR_SHADER STREQUAL "SolidMaskPS" OR EDITOR_SHADER STREQUAL "OutlinePS")
        string(REGEX REPLACE "PS$" "" output_name "${output_name}")
    endif()

    set(EDITOR_SHADER_OUTPUT "${EDITOR_SHADER_DIRECTORY}/${output_name}.cso")
    renderer_compile_shader("${EDITOR_SHADER_OUTPUT}" "${source}" "${profile}" "${entry}" 2018
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/EditorCommon.hlsli"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/EditorSelectionId.hlsli"
                "${CMAKE_SOURCE_DIR}/Renderer/shaders/Common.hlsli")

    list(APPEND EDITOR_SHADER_OUTPUTS "${EDITOR_SHADER_OUTPUT}")
endforeach()

add_custom_target(EditorShaderAssets
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:101Editor>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${EDITOR_SHADER_OUTPUTS}
        "$<TARGET_FILE_DIR:101Editor>/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/EditorMeshSelection.hlsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/EditorSelectionId.hlsli"
        "$<TARGET_FILE_DIR:101Editor>/shaders"
    DEPENDS ${EDITOR_SHADER_OUTPUTS}
    VERBATIM
)

add_dependencies(101Editor EditorShaderAssets EngineShaderAssets)
