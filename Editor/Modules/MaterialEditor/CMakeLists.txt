file(GLOB_RECURSE MATERIAL_EDITOR_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

add_executable(101MaterialEditor WIN32
    ${MATERIAL_EDITOR_SOURCES}
    "${CMAKE_SOURCE_DIR}/Config/Windows/101Engine.manifest"
)

target_link_libraries(101MaterialEditor PRIVATE 101EditorCore ole32)
add_dependencies(101MaterialEditor EngineShaderAssets)

add_custom_command(TARGET 101MaterialEditor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Debug/assimp-vc145-mtd.dll>
        $<$<CONFIG:Release>:${CMAKE_SOURCE_DIR}/third_party/Assimp/bin/Release/assimp-vc145-mt.dll>
        "$<TARGET_FILE_DIR:101MaterialEditor>"
    VERBATIM
)
