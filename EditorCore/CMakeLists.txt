set(IMGUI_SOURCES
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_draw.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_tables.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_widgets.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/imgui_demo.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/misc/cpp/imgui_stdlib.cpp
    ${CMAKE_SOURCE_DIR}/third_party/ImGui/backends/imgui_impl_win32.cpp
)

set(IMGUI_NODE_EDITOR_DIR
    "${CMAKE_SOURCE_DIR}/third_party/ImGuiNodeEditor"
)

set(IMGUI_NODE_EDITOR_SOURCES
    "${IMGUI_NODE_EDITOR_DIR}/crude_json.cpp"
    "${IMGUI_NODE_EDITOR_DIR}/imgui_canvas.cpp"
    "${IMGUI_NODE_EDITOR_DIR}/imgui_node_editor.cpp"
    "${IMGUI_NODE_EDITOR_DIR}/imgui_node_editor_api.cpp"
)

file(GLOB_RECURSE EDITOR_CORE_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
)

add_library(101EditorCore STATIC
    ${EDITOR_CORE_FILES}
    ${IMGUI_SOURCES}
    ${IMGUI_NODE_EDITOR_SOURCES})

target_include_directories(101EditorCore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${IMGUI_NODE_EDITOR_DIR}"
)

target_link_libraries(101EditorCore PUBLIC
    101Framework
    101Renderer
    PRIVATE winmm
)
