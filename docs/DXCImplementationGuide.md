# 101Engine FXC → DXC 移行実装資料

- 対象は 2026-11-30 時点の `f2295a3`。実装方針は [移行計画](DXCMigrationPlan.md) に対応する。
- 掲載差分をリポジトリのルートにまとめて適用する。各差分は同じ基点に対する変更で、CMake と Renderer をそろえてから構成する。
- DXC の取得元は Visual Studio が選択した Windows SDK。検証環境は SDK `10.0.26100.0`、x64。DXIL のターゲットは SM 6.0、HLSL 言語モードは 2018 を指定する。 [Visual Studio が選択する Windows SDK](https://cmake.org/cmake/help/latest/variable/CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION.html)

`dxc.exe` が外部アセット用の `.cso` と組み込み用の配列ヘッダーを生成する。Renderer は組み込み配列または外部ファイルのバイト列を同じ `RegisterShader` の経路に渡し、リフレクション結果を既存のメタデータへ変換する。バイト列の所有者は登録時のコピー先である `ShaderContent` で、PSO 作成にはそのポインターと長さを渡す。 [DXC の CreateReflection](https://learn.microsoft.com/en-us/windows/win32/api/dxcapi/nf-dxcapi-idxcutils-createreflection)

## 1. DXC の検出、生成、配置

Renderer は自分の `CMakeLists.txt` から `Renderer/cmake/ShaderCompiler.cmake` を読み込み、DXC の検出・リンクと組み込みシェーダーの生成を定義する。親プロジェクトは `add_subdirectory(Renderer)` で組み込める。組み込み 5 本を生成する `RendererBuiltinShaders` は `101Renderer` の依存先で、アプリ用の残り 4 本は利用側が `RendererShaderAssets` を要求したときに生成する。

Framework・Editor・Sandbox は、Renderer が提供する `renderer_compile_shader` に各自の HLSL、プロファイル、エントリ、言語バージョンを渡す。101Engine のルートで定義する `EngineShaderAssets` が共通の `.cso` をコピーし、コピー先は Game または Sandbox の出力ディレクトリから決める。 [CMake のインポート実行ターゲット](https://cmake.org/cmake/help/latest/command/add_executable.html#imported-executables) · [CMake のインポートライブラリ](https://cmake.org/cmake/help/latest/command/add_library.html#imported-libraries)

Renderer のビルドでは `dxcompiler.dll` を Renderer DLL と同じ場所へ配置する。101Engine の構成では、この場所をアプリ実行ファイルと共有する。別の場所へ配置する場合は、利用側が `$<TARGET_FILE:101Renderer>` と `$<TARGET_FILE:Renderer::DxCompiler>` をアプリ実行先へコピーする。`dxil.dll` は SDK の DXC でのコンパイル時に使用する。 [DXIL の検証と実行](https://github.com/microsoft/DirectXShaderCompiler/wiki/Running-Shaders)

```diff
diff --git a/CMakeLists.txt b/CMakeLists.txt
index d6de6db..3ac19ab 100644
--- a/CMakeLists.txt
+++ b/CMakeLists.txt
@@ -25,6 +25,21 @@ add_subdirectory(Renderer)
 if(ENGINE101_BUILD_ENGINE OR ENGINE101_BUILD_RENDERER_SANDBOX)
     add_subdirectory(RendererAssets)
     include("${CMAKE_CURRENT_SOURCE_DIR}/FrameWork/cmake/FrameworkShaderAssets.cmake")
+
+    # Application executables share the per-configuration runtime directory.
+    if(ENGINE101_BUILD_ENGINE)
+        set(runtime_shader_directory "$<TARGET_FILE_DIR:101Game>/shaders")
+    else()
+        set(runtime_shader_directory "$<TARGET_FILE_DIR:RendererSandbox>/shaders")
+    endif()
+    add_custom_target(EngineShaderAssets
+        COMMAND ${CMAKE_COMMAND} -E make_directory "${runtime_shader_directory}"
+        COMMAND ${CMAKE_COMMAND} -E copy_directory
+            "${CMAKE_BINARY_DIR}/Renderer/shaders" "${runtime_shader_directory}"
+        COMMAND ${CMAKE_COMMAND} -E copy_if_different
+            "${FRAMEWORK_SKINNING_SHADER}" "${runtime_shader_directory}"
+        VERBATIM)
+    add_dependencies(EngineShaderAssets RendererShaderAssets FrameworkShaderAssets)
 endif()
 
 # Renderer専用実行環境
diff --git a/Editor/CMakeLists.txt b/Editor/CMakeLists.txt
index 20d45de..ce34d0b 100644
--- a/Editor/CMakeLists.txt
+++ b/Editor/CMakeLists.txt
@@ -45,7 +45,7 @@ add_custom_command(TARGET 101Editor POST_BUILD
         $<TARGET_FILE_DIR:101Editor>
 )
 
-target_link_libraries(101Editor PRIVATE 101Framework d3dcompiler shell32 ole32)
+target_link_libraries(101Editor PRIVATE 101Framework shell32 ole32)
 add_dependencies(101Editor GameCode)
 
 add_custom_command(TARGET 101Editor POST_BUILD
@@ -54,66 +54,33 @@ add_custom_command(TARGET 101Editor POST_BUILD
         $<TARGET_FILE_DIR:101Editor>
 )
 
-# Runtime shaders resolve from the executable directory, independent of cwd.
-add_dependencies(101Editor RendererShaderAssets)
-add_custom_command(TARGET 101Editor POST_BUILD
-    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:101Renderer> $<TARGET_FILE_DIR:101Editor>
-    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_BINARY_DIR}/Renderer/shaders" "$<TARGET_FILE_DIR:101Editor>/shaders"
-)
-
 # Editor private shader compile
 set(EDITOR_SHADER_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shaders")
 set(EDITOR_SHADER_OUTPUTS "")
 
 foreach(EDITOR_SHADER EditorVS EditorPS SolidMaskPS AlphaMask OutlinePS Collider PickingVS PickingSolidPS PickingTexturePS)
-    set(EDITOR_SHADER_ENTRY main)
-    set(EDITOR_SHADER_SOURCE
-    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${EDITOR_SHADER}.hlsl")
-
+    set(entry main)
+    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${EDITOR_SHADER}.hlsl")
     if(EDITOR_SHADER MATCHES "^Picking")
-    set(EDITOR_SHADER_SOURCE
-        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Picking.hlsl")
-    set(EDITOR_SHADER_ENTRY "${EDITOR_SHADER}")
+        set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Picking.hlsl")
+        set(entry "${EDITOR_SHADER}")
     endif()
 
     if(EDITOR_SHADER STREQUAL "EditorVS" OR EDITOR_SHADER STREQUAL "PickingVS")
-        set(EDITOR_SHADER_PROFILE vs_5_0)
+        set(profile vs_6_0)
     else()
-        set(EDITOR_SHADER_PROFILE ps_5_0)
+        set(profile ps_6_0)
     endif()
 
-    if(EDITOR_SHADER STREQUAL "SolidMaskPS")
-        set(EDITOR_SHADER_FILE "SolidMask")
-    elseif(EDITOR_SHADER STREQUAL "OutlinePS")
-        set(EDITOR_SHADER_FILE "Outline")
-    else()
-        set(EDITOR_SHADER_FILE "${EDITOR_SHADER}")
+    set(output_name "${EDITOR_SHADER}")
+    if(EDITOR_SHADER STREQUAL "SolidMaskPS" OR EDITOR_SHADER STREQUAL "OutlinePS")
+        string(REGEX REPLACE "PS$" "" output_name "${output_name}")
     endif()
 
-    set(EDITOR_SHADER_SOURCE
-        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${EDITOR_SHADER}.hlsl")
-        if(EDITOR_SHADER MATCHES "^Picking")
-            set(EDITOR_SHADER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Picking.hlsl")
-        endif()
-    set(EDITOR_SHADER_OUTPUT
-        "${EDITOR_SHADER_DIRECTORY}/${EDITOR_SHADER_FILE}.cso")
-
-    add_custom_command(
-        OUTPUT "${EDITOR_SHADER_OUTPUT}"
-        COMMAND ${CMAKE_COMMAND} -E make_directory
-            "${EDITOR_SHADER_DIRECTORY}"
-        COMMAND "${RENDERER_FXC}"
-            /nologo
-            /T ${EDITOR_SHADER_PROFILE}
-            /E ${EDITOR_SHADER_ENTRY}
-            /Fo "${EDITOR_SHADER_OUTPUT}"
-            "${EDITOR_SHADER_SOURCE}"
-        DEPENDS
-            "${EDITOR_SHADER_SOURCE}"
-            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/EditorCommon.hlsli"
-            "${CMAKE_SOURCE_DIR}/Renderer/shaders/Common.hlsli"
-        VERBATIM
-    )
+    set(EDITOR_SHADER_OUTPUT "${EDITOR_SHADER_DIRECTORY}/${output_name}.cso")
+    renderer_compile_shader("${EDITOR_SHADER_OUTPUT}" "${source}" "${profile}" "${entry}" 2018
+        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/EditorCommon.hlsli"
+            "${CMAKE_SOURCE_DIR}/Renderer/shaders/Common.hlsli")
 
     list(APPEND EDITOR_SHADER_OUTPUTS "${EDITOR_SHADER_OUTPUT}")
 endforeach()
@@ -123,13 +90,9 @@ add_custom_target(EditorShaderAssets
         "$<TARGET_FILE_DIR:101Editor>/shaders"
     COMMAND ${CMAKE_COMMAND} -E copy_if_different
         ${EDITOR_SHADER_OUTPUTS}
-        "${FRAMEWORK_SKINNING_SHADER}"
         "$<TARGET_FILE_DIR:101Editor>/shaders"
     DEPENDS ${EDITOR_SHADER_OUTPUTS}
-    "${FRAMEWORK_SKINNING_SHADER}"
     VERBATIM
 )
 
-add_dependencies(EditorShaderAssets FrameworkShaderAssets)
-
-add_dependencies(101Editor EditorShaderAssets)
+add_dependencies(101Editor EditorShaderAssets EngineShaderAssets)
diff --git a/FrameWork/cmake/FrameworkShaderAssets.cmake b/FrameWork/cmake/FrameworkShaderAssets.cmake
index 7eb554d..075b5bf 100644
--- a/FrameWork/cmake/FrameworkShaderAssets.cmake
+++ b/FrameWork/cmake/FrameworkShaderAssets.cmake
@@ -4,14 +4,7 @@ set(FRAMEWORK_SKINNING_SHADER "${FRAMEWORK_SHADER_DIRECTORY}/SkinnedMeshVS.cso")
 set(FRAMEWORK_SKINNING_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../shaders/SkinnedMeshVS.hlsl")
 set(FRAMEWORK_SKINNING_COMMON "${CMAKE_SOURCE_DIR}/Renderer/shaders/Common.hlsli")
 
-add_custom_command(
-    OUTPUT "${FRAMEWORK_SKINNING_SHADER}"
-    COMMAND ${CMAKE_COMMAND} -E make_directory "${FRAMEWORK_SHADER_DIRECTORY}"
-    COMMAND "${RENDERER_FXC}" /nologo /T vs_5_0 /E main
-        /Fo "${FRAMEWORK_SKINNING_SHADER}" "${FRAMEWORK_SKINNING_SOURCE}"
-    DEPENDS
-        "${FRAMEWORK_SKINNING_SOURCE}"
-        "${FRAMEWORK_SKINNING_COMMON}"
-    VERBATIM)
+renderer_compile_shader("${FRAMEWORK_SKINNING_SHADER}" "${FRAMEWORK_SKINNING_SOURCE}" vs_6_0 main 2018
+    DEPENDS "${FRAMEWORK_SKINNING_COMMON}")
 
 add_custom_target(FrameworkShaderAssets DEPENDS "${FRAMEWORK_SKINNING_SHADER}")
diff --git a/Game/CMakeLists.txt b/Game/CMakeLists.txt
index be3df1b..e7e650b 100644
--- a/Game/CMakeLists.txt
+++ b/Game/CMakeLists.txt
@@ -35,20 +35,4 @@ target_include_directories(101Game PRIVATE
 
 target_link_libraries(101Game PRIVATE 101Framework)
 
-# Runtime shaders resolve from the executable directory, independent of cwd.
-add_dependencies(101Game RendererShaderAssets)
-
-add_custom_target(GameFrameworkShaderAssets
-    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:101Game>/shaders"
-    COMMAND ${CMAKE_COMMAND} -E copy_if_different
-        "${FRAMEWORK_SKINNING_SHADER}" "$<TARGET_FILE_DIR:101Game>/shaders"
-    VERBATIM)
-
-add_dependencies(GameFrameworkShaderAssets FrameworkShaderAssets)
-
-add_dependencies(101Game GameFrameworkShaderAssets)
-
-add_custom_command(TARGET 101Game POST_BUILD
-    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:101Renderer> $<TARGET_FILE_DIR:101Game>
-    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_BINARY_DIR}/Renderer/shaders" "$<TARGET_FILE_DIR:101Game>/shaders"
-)
+add_dependencies(101Game EngineShaderAssets)
diff --git a/Renderer/CMakeLists.txt b/Renderer/CMakeLists.txt
index f9b1eed..db3c370 100644
--- a/Renderer/CMakeLists.txt
+++ b/Renderer/CMakeLists.txt
@@ -1,3 +1,6 @@
+include(cmake/ShaderCompiler.cmake)
+renderer_find_dxc()
+
 add_library(101Renderer SHARED
     src/Renderer.cpp
     src/Backend/ApiResult.cpp
@@ -38,6 +41,9 @@ add_library(101Renderer SHARED
     src/Resource/TextureReadbackRegistry.cpp
 )
 
+target_compile_features(101Renderer PUBLIC cxx_std_20)
+target_compile_options(101Renderer PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
+
 # ディレクトリのインクルード
 target_include_directories(101Renderer
     # 自身と利用側に利用経路を公開
@@ -63,78 +69,81 @@ target_link_libraries(101Renderer
         d3d12
         dxgi
         dxguid
-        d3dcompiler
+        Renderer::DxCompiler
 )
 
+# Stage the Renderer DLL dependency alongside the Renderer binary.
+add_custom_target(RendererDxcRuntime
+    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:101Renderer>"
+    COMMAND ${CMAKE_COMMAND} -E copy_if_different
+        "$<TARGET_FILE:Renderer::DxCompiler>" "$<TARGET_FILE_DIR:101Renderer>"
+    VERBATIM)
+add_dependencies(101Renderer RendererDxcRuntime)
+
 if(BUILD_TESTING)
     add_executable(RendererFrameSubmissionTests tests/FrameSubmissionTests.cpp)
     target_compile_definitions(RendererFrameSubmissionTests PRIVATE NOMINMAX)
     target_link_libraries(RendererFrameSubmissionTests PRIVATE 101Renderer user32)
+    target_include_directories(RendererFrameSubmissionTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
     add_test(NAME Renderer.FrameSubmission COMMAND RendererFrameSubmissionTests)
 endif()
 
 
-# Shader compilation is an external build step, available with Engine disabled.
-file(GLOB RENDERER_SDK_BIN_DIRS "C:/Program Files (x86)/Windows Kits/10/bin/*/x64")
-list(SORT RENDERER_SDK_BIN_DIRS COMPARE NATURAL ORDER DESCENDING)
-
-find_program(
-    RENDERER_FXC fxc.exe PATHS
-    ${RENDERER_SDK_BIN_DIRS}
-    "$ENV{WindowsSdkDir}/bin/$ENV{WindowsSDKVersion}/x64")
-
-if(NOT RENDERER_FXC)
-    message(FATAL_ERROR "FXC is required to compile Renderer shader assets")
-endif()
-
 set(RENDERER_SHADER_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shaders")
-set(RENDERER_SHADER_OUTPUTS "")
+set(RENDERER_GENERATED_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
+set(RENDERER_SHADER_INPUTS
+    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Common.hlsli"
+    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/MaterialParams.hlsli"
+    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/DisplayTransform.hlsli")
+set(RENDERER_BUILTIN_SHADER_OUTPUTS)
+set(RENDERER_SHADER_OUTPUTS)
+
+foreach(shader IN ITEMS MeshVS FullscreenVS ColorPS TexturePS ExtraPS LitPS DisplayPS)
+    if(shader MATCHES "VS$")
+        set(profile vs_6_0)
+    else()
+        set(profile ps_6_0)
+    endif()
 
-foreach(RENDERER_SHADER MeshVS FullscreenVS ColorPS TexturePS ExtraPS LitPS DisplayPS)
-    if(RENDERER_SHADER STREQUAL "MeshVS" OR RENDERER_SHADER STREQUAL "FullscreenVS")
-        set(RENDERER_SHADER_PROFILE vs_5_0)
+    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.hlsl")
+    set(output "${RENDERER_SHADER_DIRECTORY}/${shader}.cso")
+    set(header_options)
+    if(shader MATCHES "^(MeshVS|FullscreenVS|DisplayPS)$")
+        set(header "${RENDERER_GENERATED_DIRECTORY}/Builtin${shader}.h")
+        set(header_options HEADER "${header}" SYMBOL "Builtin${shader}")
+        list(APPEND RENDERER_BUILTIN_SHADER_OUTPUTS "${output}" "${header}")
     else()
-        set(RENDERER_SHADER_PROFILE ps_5_0)
+        list(APPEND RENDERER_SHADER_OUTPUTS "${output}")
     endif()
 
-    set(RENDERER_SHADER_OUTPUT "${RENDERER_SHADER_DIRECTORY}/${RENDERER_SHADER}.cso")
+    renderer_compile_shader("${output}" "${source}" "${profile}" main 2018
+        ${header_options} DEPENDS ${RENDERER_SHADER_INPUTS})
+endforeach()
 
-    add_custom_command(
-        OUTPUT "${RENDERER_SHADER_OUTPUT}"
-        COMMAND ${CMAKE_COMMAND} -E make_directory "${RENDERER_SHADER_DIRECTORY}"
-        COMMAND "${RENDERER_FXC}" /nologo /T ${RENDERER_SHADER_PROFILE} /E main /Fo "${RENDERER_SHADER_OUTPUT}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${RENDERER_SHADER}.hlsl"
-        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${RENDERER_SHADER}.hlsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Common.hlsli" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/DisplayTransform.hlsli" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/MaterialParams.hlsli"
-        VERBATIM)
+foreach(shader IN ITEMS FallbackVS FallbackPS)
+    if(shader STREQUAL "FallbackVS")
+        set(profile vs_6_0)
+    else()
+        set(profile ps_6_0)
+    endif()
 
-    list(APPEND RENDERER_SHADER_OUTPUTS "${RENDERER_SHADER_OUTPUT}")
-    
+    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.hlsl")
+    set(output "${RENDERER_GENERATED_DIRECTORY}/${shader}.cso")
+    set(header "${RENDERER_GENERATED_DIRECTORY}/Builtin${shader}.h")
+    renderer_compile_shader("${output}" "${source}" "${profile}" main 2018
+        HEADER "${header}" SYMBOL "Builtin${shader}")
+    list(APPEND RENDERER_BUILTIN_SHADER_OUTPUTS "${output}" "${header}")
 endforeach()
 
+add_custom_target(RendererBuiltinShaders DEPENDS ${RENDERER_BUILTIN_SHADER_OUTPUTS})
+add_dependencies(101Renderer RendererBuiltinShaders)
+
 add_custom_target(RendererShaderAssets DEPENDS ${RENDERER_SHADER_OUTPUTS})
+add_dependencies(RendererShaderAssets RendererBuiltinShaders)
+
 if(BUILD_TESTING)
     add_executable(RendererGeometryDataTests tests/GeometryDataTests.cpp)
     target_compile_definitions(RendererGeometryDataTests PRIVATE NOMINMAX)
     target_link_libraries(RendererGeometryDataTests PRIVATE 101Renderer)
     add_test(NAME Renderer.GeometryData COMMAND RendererGeometryDataTests)
 endif()
-
-# Embed the private GPU programs so Renderer initialization has no asset path.
-file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Common.hlsli" COMMON)
-file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/MaterialParams.hlsli" MATERIAL_PARAMS)
-file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/MeshVS.hlsl" BUILTIN_MESH)
-string(REPLACE "#include \"Common.hlsli\"" "${COMMON}" BUILTIN_MESH "${BUILTIN_MESH}")
-string(REPLACE "#include \"MaterialParams.hlsli\"" "${MATERIAL_PARAMS}" BUILTIN_MESH "${BUILTIN_MESH}")
-file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/FullscreenVS.hlsl" BUILTIN_FULLSCREEN)
-file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/DisplayTransform.hlsli" DISPLAY_FUNCTIONS)
-file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/DisplayPS.hlsl" BUILTIN_DISPLAY)
-string(REPLACE "#include \"DisplayTransform.hlsli\"" "${DISPLAY_FUNCTIONS}" BUILTIN_DISPLAY "${BUILTIN_DISPLAY}")
-
-configure_file(src/BuiltinShaderSources.h.in generated/BuiltinShaderSources.h @ONLY)
-
-set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
-    shaders/Common.hlsli
-    shaders/MaterialParams.hlsli
-    shaders/MeshVS.hlsl
-    shaders/FullscreenVS.hlsl
-    shaders/DisplayTransform.hlsli
-    shaders/DisplayPS.hlsl)
diff --git a/Renderer/cmake/ShaderCompiler.cmake b/Renderer/cmake/ShaderCompiler.cmake
new file mode 100644
index 0000000..329f80e
--- /dev/null
+++ b/Renderer/cmake/ShaderCompiler.cmake
@@ -0,0 +1,59 @@
+include_guard(GLOBAL)
+
+function(renderer_find_dxc)
+    # Use the Windows SDK selected by the Visual Studio generator.
+    set(sdk_root "$ENV{CMAKE_WINDOWS_KITS_10_DIR}")
+    if(NOT sdk_root)
+        set(sdk_root "$ENV{WindowsSdkDir}")
+    endif()
+    if(NOT sdk_root)
+        set(sdk_root "C:/Program Files (x86)/Windows Kits/10")
+    endif()
+    file(TO_CMAKE_PATH "${sdk_root}" sdk_root)
+
+    set(sdk_version "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
+    set(bin_dir "${sdk_root}/bin/${sdk_version}/x64")
+    set(include_dir "${sdk_root}/Include/${sdk_version}/um")
+    set(import_lib "${sdk_root}/Lib/${sdk_version}/um/x64/dxcompiler.lib")
+
+    foreach(required_file IN ITEMS
+        "${bin_dir}/dxc.exe" "${bin_dir}/dxcompiler.dll" "${bin_dir}/dxil.dll"
+        "${import_lib}" "${include_dir}/dxcapi.h")
+        if(NOT EXISTS "${required_file}")
+            message(FATAL_ERROR "Selected Windows SDK is missing a DXC component: ${required_file}")
+        endif()
+    endforeach()
+
+    add_executable(Renderer::Dxc IMPORTED GLOBAL)
+    set_target_properties(Renderer::Dxc PROPERTIES
+        IMPORTED_LOCATION "${bin_dir}/dxc.exe")
+
+    add_library(Renderer::DxCompiler SHARED IMPORTED GLOBAL)
+    set_target_properties(Renderer::DxCompiler PROPERTIES
+        IMPORTED_LOCATION "${bin_dir}/dxcompiler.dll"
+        IMPORTED_IMPLIB "${import_lib}"
+        INTERFACE_INCLUDE_DIRECTORIES "${include_dir}")
+endfunction()
+
+function(renderer_compile_shader output source profile entry hlsl_version)
+    cmake_parse_arguments(PARSE_ARGV 5 SHADER "" "HEADER;SYMBOL" "DEPENDS")
+    get_filename_component(output_dir "${output}" DIRECTORY)
+    set(output_dirs "${output_dir}")
+    set(outputs "${output}")
+    set(header_options)
+    if(SHADER_HEADER)
+        get_filename_component(header_dir "${SHADER_HEADER}" DIRECTORY)
+        list(APPEND output_dirs "${header_dir}")
+        list(APPEND outputs "${SHADER_HEADER}")
+        set(header_options -Fh "${SHADER_HEADER}" -Vn "${SHADER_SYMBOL}")
+    endif()
+
+    add_custom_command(
+        OUTPUT ${outputs}
+        COMMAND ${CMAKE_COMMAND} -E make_directory ${output_dirs}
+        COMMAND "$<TARGET_FILE:Renderer::Dxc>" -nologo -HV "${hlsl_version}"
+            -T "${profile}" -E "${entry}" -Fo "${output}" ${header_options} "${source}"
+        DEPENDS "${source}" ${SHADER_DEPENDS}
+            Renderer::Dxc Renderer::DxCompiler "$<TARGET_FILE_DIR:Renderer::Dxc>/dxil.dll"
+        VERBATIM)
+endfunction()
diff --git a/RendererSandbox/CMakeLists.txt b/RendererSandbox/CMakeLists.txt
index 5f5cba2..3680fb1 100644
--- a/RendererSandbox/CMakeLists.txt
+++ b/RendererSandbox/CMakeLists.txt
@@ -18,19 +18,14 @@ target_link_libraries(RendererSandbox
 set(SANDBOX_SHADER_OUTPUTS)
 foreach(shader TriangleVS TrianglePS)
     if(shader STREQUAL "TriangleVS")
-        set(profile vs_5_0)
+        set(profile vs_6_0)
     else()
-        set(profile ps_5_0)
+        set(profile ps_6_0)
     endif()
 
     set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.hlsl")
     set(output "${CMAKE_CURRENT_BINARY_DIR}/shaders/${shader}.cso")
-    add_custom_command(
-        OUTPUT "${output}"
-        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
-        COMMAND "${RENDERER_FXC}" /nologo /T ${profile} /E main /Fo "${output}" "${source}"
-        DEPENDS "${source}"
-        VERBATIM)
+    renderer_compile_shader("${output}" "${source}" "${profile}" main 2018)
     list(APPEND SANDBOX_SHADER_OUTPUTS "${output}")
 endforeach()
 
@@ -40,15 +35,7 @@ add_custom_target(RendererSandboxShaderAssets
     DEPENDS ${SANDBOX_SHADER_OUTPUTS}
     VERBATIM)
 
-add_dependencies(RendererSandbox RendererSandboxShaderAssets)
-
-add_dependencies(RendererSandboxShaderAssets RendererShaderAssets FrameworkShaderAssets)
-add_custom_command(TARGET RendererSandboxShaderAssets POST_BUILD
-    COMMAND ${CMAKE_COMMAND} -E copy_if_different
-        "${FRAMEWORK_SKINNING_SHADER}"
-        "${CMAKE_BINARY_DIR}/Renderer/shaders/LitPS.cso"
-        "$<TARGET_FILE_DIR:RendererSandbox>/shaders"
-    VERBATIM)
+add_dependencies(RendererSandbox RendererSandboxShaderAssets EngineShaderAssets)
 
 add_custom_command(TARGET RendererSandbox POST_BUILD
     COMMAND ${CMAKE_COMMAND} -E copy_if_different
```

## 2. Renderer の登録処理とデバイス検査

組み込み HLSL のバイト配列は DLL 内で有効で、登録関数に渡す `std::span` はその配列を借りる。`CreateShaderReflection` は登録時と VS / PS 接続検証時で共有するため、DXIL コンテナーにリフレクション情報を保持する。DXC の COM オブジェクトは `ComPtr` が管理し、リフレクション取得に失敗した場合はステージと HRESULT を返す。本実装の登録ポリシーは VS / PS とも厳密に SM 6.0 で、デバイスの起動条件は SM 6.0 以上。 [Shader Model の照会](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_shader_model)

```diff
diff --git a/Renderer/shaders/FallbackPS.hlsl b/Renderer/shaders/FallbackPS.hlsl
new file mode 100644
index 0000000..9fca67d
--- /dev/null
+++ b/Renderer/shaders/FallbackPS.hlsl
@@ -0,0 +1,6 @@
+Texture2D BaseTexture : register(t0);
+SamplerState LinearWrap : register(s0);
+float4 main(float4 position : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET
+{
+    return BaseTexture.Sample(LinearWrap, uv);
+}
diff --git a/Renderer/shaders/FallbackVS.hlsl b/Renderer/shaders/FallbackVS.hlsl
new file mode 100644
index 0000000..22550ac
--- /dev/null
+++ b/Renderer/shaders/FallbackVS.hlsl
@@ -0,0 +1,26 @@
+cbuffer RendererView : register(b1)
+{
+    row_major float4x4 view;
+    row_major float4x4 projection;
+    float4 cameraPosition;
+    row_major float4x4 shadowViewProjection;
+    float4 shadowInformation;
+};
+cbuffer RendererObject : register(b4)
+{
+    row_major float4x4 world;
+    row_major float4x4 normalMatrix;
+    float4 tint;
+};
+struct Output
+{
+    float4 position : SV_POSITION;
+    float2 uv : TEXCOORD0;
+};
+Output main(float3 position : POSITION, float2 uv : TEXCOORD0)
+{
+    Output output;
+    output.position = mul(mul(mul(float4(position, 1), world), view), projection);
+    output.uv = uv;
+    return output;
+}
diff --git a/Renderer/src/Backend/Device.cpp b/Renderer/src/Backend/Device.cpp
index 345a8eb..a1caa11 100644
--- a/Renderer/src/Backend/Device.cpp
+++ b/Renderer/src/Backend/Device.cpp
@@ -123,6 +123,20 @@ Result Device::Initialize(const RendererConfiguration& configuration)
 		return MakeApiFailure("D3D12CreateDevice", hr);
 	}
 
+	D3D12_FEATURE_DATA_SHADER_MODEL shaderModel{};
+	shaderModel.HighestShaderModel = D3D_SHADER_MODEL_6_0;
+	hr = device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel));
+
+	if (FAILED(hr))
+	{
+		return MakeApiFailure("CheckFeatureSupport (Shader Model 6.0 required)", hr);
+	}
+
+	if (shaderModel.HighestShaderModel < D3D_SHADER_MODEL_6_0)
+	{
+		return {false, "Shader Model 6.0 is required by 101Renderer."};
+	}
+
 	// Move ownership of all created resources to member variables
 	m_factory = std::move(factory);
 	m_adapter = std::move(adapter);
diff --git a/Renderer/src/BuiltinShaderSources.h.in b/Renderer/src/BuiltinShaderSources.h.in
deleted file mode 100644
index 964d83a..0000000
--- a/Renderer/src/BuiltinShaderSources.h.in
+++ /dev/null
@@ -1,10 +0,0 @@
-#pragma once
-
-// CMake embeds source into the Renderer DLL; runtime asset paths are irrelevant
-// to its private display/shadow infrastructure. User bytecode is still explicit.
-namespace rendering::detail
-{
-inline constexpr char BuiltinMeshShader[] = R"HLSL(@BUILTIN_MESH@)HLSL";
-inline constexpr char BuiltinFullscreenShader[] = R"HLSL(@BUILTIN_FULLSCREEN@)HLSL";
-inline constexpr char BuiltinDisplayShader[] = R"HLSL(@BUILTIN_DISPLAY@)HLSL";
-}
diff --git a/Renderer/src/DrawSystem.cpp b/Renderer/src/DrawSystem.cpp
index 6d5a6d7..ede2524 100644
--- a/Renderer/src/DrawSystem.cpp
+++ b/Renderer/src/DrawSystem.cpp
@@ -2,14 +2,13 @@
 // Command preparation lives in DrawCommandPreparation.cpp; native PSO creation belongs to Backend.
 
 #include "DrawSystem.h"
+#include "Backend/ApiResult.h"
 #include "Backend/PipelineGpu.h"
 #include "Math/Finite.h"
 #include "Failure.h"
 
 #include <algorithm>
 #include <cmath>
-#include <d3dcompiler.h>
-#include <d3d12shader.h>
 #include <cctype>
 #include <memory>
 #include <type_traits>
@@ -77,21 +76,20 @@ Result ValidateShaderLink(const ShaderContent& vertex, const ShaderContent* pixe
 		return {};
 	}
 
-	// Use D3DReflect to obtain shader reflection interfaces for both vertex and pixel shaders.
 	Microsoft::WRL::ComPtr<ID3D12ShaderReflection> vertexReflection;
-	auto vsHr = D3DReflect(vertex.bytecode.data(), vertex.bytecode.size(), IID_PPV_ARGS(&vertexReflection));
+	const HRESULT vertexResult = CreateShaderReflection(vertex.bytecode, vertexReflection);
 
-	if (FAILED(vsHr))
+	if (FAILED(vertexResult))
 	{
-		return {false, "ValidateShaderLink: Vertex shader reflection failed."};
+		return backend::MakeApiFailure("ValidateShaderLink: CreateShaderReflection (vertex DXIL)", vertexResult);
 	}
 
 	Microsoft::WRL::ComPtr<ID3D12ShaderReflection> pixelReflection;
-	auto psHr = D3DReflect(pixel->bytecode.data(), pixel->bytecode.size(), IID_PPV_ARGS(&pixelReflection));
+	const HRESULT pixelResult = CreateShaderReflection(pixel->bytecode, pixelReflection);
 
-	if (FAILED(psHr))
+	if (FAILED(pixelResult))
 	{
-		return {false, "ValidateShaderLink: Pixel shader reflection failed."};
+		return backend::MakeApiFailure("ValidateShaderLink: CreateShaderReflection (pixel DXIL)", pixelResult);
 	}
 
 	// Retrieve the shader descriptions for both vertex and pixel shaders.
diff --git a/Renderer/src/DrawSystem.h b/Renderer/src/DrawSystem.h
index 60e483a..39e56dd 100644
--- a/Renderer/src/DrawSystem.h
+++ b/Renderer/src/DrawSystem.h
@@ -114,7 +114,7 @@ public:
 	TextureHandle fallbackTexture;
 	MaterialHandle fallbackMaterial;
 
-	Result RegisterBuiltinShader(const char* source, ShaderStage stage, ShaderHandle& handle);
+	Result RegisterBuiltinShader(std::span<const std::byte> bytecode, ShaderStage stage, ShaderHandle& handle);
 
 	//------------------------------------------------------
 	// Resource registration.
diff --git a/Renderer/src/FallbackResources.cpp b/Renderer/src/FallbackResources.cpp
index 35028f3..cd96dd0 100644
--- a/Renderer/src/FallbackResources.cpp
+++ b/Renderer/src/FallbackResources.cpp
@@ -1,39 +1,20 @@
 // Missing project assets must still be visible even when no external file exists.
 // These registrations are private Renderer residents, never Scene-owned handles.
 #include "DrawSystem.h"
-#include "Failure.h"
+#include "BuiltinFallbackVS.h"
+#include "BuiltinFallbackPS.h"
 
 #include <array>
-#include <cstring>
-#include <d3dcompiler.h>
 
 namespace rendering::detail
 {
 
-Result DrawResources::RegisterBuiltinShader(const char* source, ShaderStage stage, ShaderHandle& handle)
+Result DrawResources::RegisterBuiltinShader(
+	std::span<const std::byte> bytecode, ShaderStage stage, ShaderHandle& handle)
 {
-	Microsoft::WRL::ComPtr<ID3DBlob> bytecode;
-	Microsoft::WRL::ComPtr<ID3DBlob> errors;
-	const char* profile = stage == ShaderStage::Vertex ? "vs_5_0" : "ps_5_0";
-	const HRESULT compiled = D3DCompile(source, std::strlen(source), "RendererBuiltin", nullptr, nullptr, "main",
-										profile, D3DCOMPILE_ENABLE_STRICTNESS, 0, &bytecode, &errors);
-
-	if (FAILED(compiled))
-	{
-		std::string message = "Cannot compile Renderer built-in Shader.";
-
-		if (errors)
-		{
-			message.append(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
-		}
-
-		return Fail(message);
-	}
-
 	ShaderDesc description;
 	description.stage = stage;
-	description.bytecode =
-		std::span(static_cast<const std::byte*>(bytecode->GetBufferPointer()), bytecode->GetBufferSize());
+	description.bytecode = bytecode;
 	ResourceRegistrationResult<ShaderHandle> registration = Register(description);
 
 	if (!registration.result.IsSuccess())
@@ -115,45 +96,9 @@ Result DrawResources::InitializeFallbacks()
 
 	fallbackTexture = textureRegistration.handle;
 
-	const char* vertexSource = R"(
-cbuffer RendererView : register(b1)
-{
-    row_major float4x4 view;
-    row_major float4x4 projection;
-    float4 cameraPosition;
-    row_major float4x4 shadowViewProjection;
-    float4 shadowInformation;
-};
-cbuffer RendererObject : register(b4)
-{
-    row_major float4x4 world;
-    row_major float4x4 normalMatrix;
-    float4 tint;
-};
-struct Output
-{
-    float4 position : SV_POSITION;
-    float2 uv : TEXCOORD0;
-};
-Output main(float3 position : POSITION, float2 uv : TEXCOORD0)
-{
-    Output output;
-    output.position = mul(mul(mul(float4(position, 1), world), view), projection);
-    output.uv = uv;
-    return output;
-}
-)";
-	const char* pixelSource = R"(
-Texture2D BaseTexture : register(t0);
-SamplerState LinearWrap : register(s0);
-float4 main(float4 position : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET
-{
-    return BaseTexture.Sample(LinearWrap, uv);
-}
-)";
-
 	ShaderHandle vertexShader;
-	Result prepared = RegisterBuiltinShader(vertexSource, ShaderStage::Vertex, vertexShader);
+	Result prepared = RegisterBuiltinShader(
+		std::as_bytes(std::span{BuiltinFallbackVS}), ShaderStage::Vertex, vertexShader);
 
 	if (!prepared.IsSuccess())
 	{
@@ -161,7 +106,8 @@ float4 main(float4 position : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET
 	}
 
 	ShaderHandle pixelShader;
-	prepared = RegisterBuiltinShader(pixelSource, ShaderStage::Pixel, pixelShader);
+	prepared = RegisterBuiltinShader(
+		std::as_bytes(std::span{BuiltinFallbackPS}), ShaderStage::Pixel, pixelShader);
 
 	if (!prepared.IsSuccess())
 	{
diff --git a/Renderer/src/Resource/ShaderData.cpp b/Renderer/src/Resource/ShaderData.cpp
index 8553514..46f81c9 100644
--- a/Renderer/src/Resource/ShaderData.cpp
+++ b/Renderer/src/Resource/ShaderData.cpp
@@ -1,10 +1,9 @@
 #include "ShaderData.h"
+#include "Backend/ApiResult.h"
 #include "ShaderCommonInputs.h"
 #include "Failure.h"
 
-#include <d3dcompiler.h>
-#include <d3d12shader.h>
-#include <wrl/client.h>
+#include <dxcapi.h>
 #include <algorithm>
 #include <cmath>
 #include <cstring>
@@ -535,6 +534,24 @@ Result ReflectColorOutputs(ID3D12ShaderReflection& reflection, const D3D12_SHADE
 
 } // namespace
 
+HRESULT CreateShaderReflection(
+	std::span<const std::byte> bytecode,
+	Microsoft::WRL::ComPtr<ID3D12ShaderReflection>& reflection)
+{
+	Microsoft::WRL::ComPtr<IDxcUtils> utils;
+	const HRESULT created = DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils));
+
+	if (FAILED(created))
+	{
+		return created;
+	}
+
+	DxcBuffer buffer{};
+	buffer.Ptr = bytecode.data();
+	buffer.Size = bytecode.size();
+	return utils->CreateReflection(&buffer, IID_PPV_ARGS(reflection.ReleaseAndGetAddressOf()));
+}
+
 Result ReflectShader(const ShaderDesc& desc, ShaderContent& output)
 {
 	if (desc.bytecode.empty())
@@ -551,11 +568,14 @@ Result ReflectShader(const ShaderDesc& desc, ShaderContent& output)
 	// Generate a shader reflection object from the compiled bytecode
 	//--------------------------------------------------------------------
 	Microsoft::WRL::ComPtr<ID3D12ShaderReflection> reflection;
-	HRESULT hr = D3DReflect(desc.bytecode.data(), desc.bytecode.size(), IID_PPV_ARGS(&reflection));
+	const HRESULT hr = CreateShaderReflection(desc.bytecode, reflection);
 
 	if (FAILED(hr))
 	{
-		return {false, "ReflectShader: D3DReflect failed."};
+		const char* operation = desc.stage == ShaderStage::Vertex
+			? "CreateShaderReflection (vertex DXIL)"
+			: "CreateShaderReflection (pixel DXIL)";
+		return backend::MakeApiFailure(operation, hr);
 	}
 
 	// Get the reflected shader description
@@ -573,9 +593,9 @@ Result ReflectShader(const ShaderDesc& desc, ShaderContent& output)
 		return {false, "ReflectShader: shader stage mismatch."};
 	}
 
-	if (D3D12_SHVER_GET_MAJOR(shader.Version) != 5 || D3D12_SHVER_GET_MINOR(shader.Version) != 0)
+	if (D3D12_SHVER_GET_MAJOR(shader.Version) != 6 || D3D12_SHVER_GET_MINOR(shader.Version) != 0)
 	{
-		return {false, "ReflectShader: shader version is not 5.0."};
+		return {false, "ReflectShader: shader version is not 6.0."};
 	}
 
 	ShaderContent candidate; // Temporal storage. Copied to output only if successful.
diff --git a/Renderer/src/Resource/ShaderData.h b/Renderer/src/Resource/ShaderData.h
index 451788e..f7ac151 100644
--- a/Renderer/src/Resource/ShaderData.h
+++ b/Renderer/src/Resource/ShaderData.h
@@ -1,5 +1,9 @@
 #pragma once
 
+#include <d3d12shader.h>
+#include <wrl/client.h>
+
+#include <span>
 #include <string_view>
 
 #include "Renderer/DrawTypes.h"
@@ -22,6 +26,10 @@ struct ShaderContent
 	ShaderMetadata metadata;         // Metadata describing the shader's resources, constants, and inputs.
 };
 
+HRESULT CreateShaderReflection(
+	std::span<const std::byte> bytecode,
+	Microsoft::WRL::ComPtr<ID3D12ShaderReflection>& reflection);
+
 // Construct ShaderContent by reflecting the given shader bytecode and populating the metadata.
 Result ReflectShader(const ShaderDesc& desc, ShaderContent& output);
 
diff --git a/Renderer/src/SceneOutputResources.cpp b/Renderer/src/SceneOutputResources.cpp
index 24fcb78..8b86673 100644
--- a/Renderer/src/SceneOutputResources.cpp
+++ b/Renderer/src/SceneOutputResources.cpp
@@ -1,5 +1,7 @@
 #include "SceneOutputResources.h"
-#include "BuiltinShaderSources.h"
+#include "BuiltinDisplayPS.h"
+#include "BuiltinFullscreenVS.h"
+#include "BuiltinMeshVS.h"
 #include "FrameRenderer.h"
 #include "Failure.h"
 
@@ -22,7 +24,8 @@ Result SceneOutputResources::Initialize(backend::Backend& backend, DrawResources
 	//----- Built-in Shaders and Pipelines ------
 
 	ShaderHandle fullscreenVertex;
-	result = draws.RegisterBuiltinShader(BuiltinFullscreenShader, ShaderStage::Vertex, fullscreenVertex);
+	result = draws.RegisterBuiltinShader(
+		std::as_bytes(std::span{BuiltinFullscreenVS}), ShaderStage::Vertex, fullscreenVertex);
 
 	if (!result.IsSuccess())
 	{
@@ -30,7 +33,8 @@ Result SceneOutputResources::Initialize(backend::Backend& backend, DrawResources
 	}
 
 	ShaderHandle displayPixel;
-	result = draws.RegisterBuiltinShader(BuiltinDisplayShader, ShaderStage::Pixel, displayPixel);
+	result = draws.RegisterBuiltinShader(
+		std::as_bytes(std::span{BuiltinDisplayPS}), ShaderStage::Pixel, displayPixel);
 
 	if (!result.IsSuccess())
 	{
@@ -52,7 +56,8 @@ Result SceneOutputResources::Initialize(backend::Backend& backend, DrawResources
 	m_displayPipeline = displayRegistration.handle;
 
 	ShaderHandle shadowVertex;
-	result = draws.RegisterBuiltinShader(BuiltinMeshShader, ShaderStage::Vertex, shadowVertex);
+	result = draws.RegisterBuiltinShader(
+		std::as_bytes(std::span{BuiltinMeshVS}), ShaderStage::Vertex, shadowVertex);
 
 	if (!result.IsSuccess())
 	{
```

## 3. 登録の回帰テストと利用手順

`Renderer.FrameSubmission` に DXIL の VS が登録できることと、そのバイトコードを PS として登録すると拒否されることを追加する。既存テストは Renderer の初期化時に、表示・影・フォールバック用シェーダーの登録経路も通る。

```diff
diff --git a/README.md b/README.md
index ec3efc3..dcf1d4a 100644
--- a/README.md
+++ b/README.md
@@ -4,12 +4,14 @@ DirectX 12を使用したゲームエンジンです。シーン編集用のEdit
 
 ## 必要な環境
 
-- Windowsの64ビット環境、DirectX 12に対応したGPU
+- Windowsの64ビット環境、DirectX 12 と Shader Model 6.0 に対応した GPU
 - Visual Studio 2026
   - 「C++によるデスクトップ開発」
-  - Windows SDK（シェーダーコンパイラの`fxc.exe`を含む）
+  - Windows SDK（x64 の DXC を含む。動作確認済みは `10.0.26100.0`）
   - C++ CMake tools for Windows（CMake 4.2以降）
 
+FXC 版から移行する場合は、新しいビルドディレクトリで再構成し、`.cso` を生成し直してください。配布時は、生成された `shaders` ディレクトリと `dxcompiler.dll` を実行ファイルの近くに配置します。
+
 外部ライブラリのヘッダーと必要なライブラリファイルは、`third_party`に同梱しています。
 
 ## ビルド・実行手順
diff --git a/Renderer/tests/FrameSubmissionTests.cpp b/Renderer/tests/FrameSubmissionTests.cpp
index f191387..49587e3 100644
--- a/Renderer/tests/FrameSubmissionTests.cpp
+++ b/Renderer/tests/FrameSubmissionTests.cpp
@@ -3,6 +3,7 @@
 
 #include "Renderer/Renderer.h"
 #include "Renderer/Win32WindowOutputDesc.h"
+#include "BuiltinFullscreenVS.h"
 
 #include <Windows.h>
 #include <intrin.h>
@@ -308,6 +309,23 @@ struct TestWindow
 	}
 };
 
+void VerifyDxilShaderRegistration(rendering::Renderer& renderer)
+{
+	using namespace rendering;
+
+	ShaderDesc description;
+	description.stage = ShaderStage::Vertex;
+	description.bytecode = std::as_bytes(std::span{BuiltinFullscreenVS});
+
+	const auto registered = renderer.RegisterShader(description);
+	Check(registered.result);
+	Check(renderer.DestroyShader(registered.handle));
+
+	description.stage = ShaderStage::Pixel;
+	Require(!renderer.RegisterShader(description).result.IsSuccess(),
+			"A DXIL vertex shader was accepted as a pixel shader.");
+}
+
 void VerifyFrameSubmission()
 {
 	using namespace rendering;
@@ -329,6 +347,7 @@ void VerifyFrameSubmission()
 	Check(renderer.Initialize(configuration));
 	CheckSkipped(renderer);
 
+	VerifyDxilShaderRegistration(renderer);
 	VerifyStructuredBufferLifecycle(renderer);
 
 	Win32WindowOutputDesc outputDescription{};
```

## 適用と確認

リポジトリのルートで次の PowerShell コードを実行すると、この資料の 3 個の `diff` ブロックを抽出し、適用可能かを確認できる。

```powershell
$guide = (Get-Content -Raw docs/DXCImplementationGuide.md).Replace("`r`n", "`n")
$blocks = [regex]::Matches($guide, '(?ms)^```diff\n(.*?)^```$')
if ($blocks.Count -ne 3) { throw 'Expected three diff blocks.' }
$patchFile = Join-Path ([IO.Path]::GetTempPath()) "101Engine-DXC-$PID.patch"
$diff = ($blocks | ForEach-Object { $_.Groups[1].Value }) -join ''
[IO.File]::WriteAllText($patchFile, $diff)
git apply --check $patchFile
```

確認に成功したら、同じ PowerShell セッションから差分を適用し、新しいビルドディレクトリで構成する。`cmake` と `ctest` は Visual Studio 2026 に同梱される版を使う。

```powershell
git apply $patchFile
cmake -S . -B build-dxc -G 'Visual Studio 18 2026' -A x64
cmake --build build-dxc --config Debug --target 101Editor 101Game RendererSandbox RendererFrameSubmissionTests
ctest --test-dir build-dxc -C Debug --output-on-failure -R '^Renderer\.FrameSubmission$'
```

アプリでの表示確認は [移行計画の受け入れ条件](DXCMigrationPlan.md#実装後の受け入れ条件) を参照。DXC の実行時依存を配布する場合は、選択した SDK の再配布用ファイルと付随する条件を確認する。 [DXC の配布物](https://github.com/microsoft/DirectXShaderCompiler/wiki/Releases)

### 別プロジェクトからの組み込み

差分適用後の `Renderer` ディレクトリを単独でコピーし、その親に次の `CMakeLists.txt` を置く。Visual Studio の x64 構成で `RendererFrameSubmissionTests` をビルドし、`Renderer.FrameSubmission` を実行する。

```cmake
cmake_minimum_required(VERSION 3.20)
project(RendererConsumer LANGUAGES CXX)
include(CTest)
add_subdirectory(Renderer)
```

## 更新版の検証結果

| 確認項目 | 結果 |
|---|---|
| 掲載差分 | 現行リポジトリで `git apply --check --whitespace=error` に成功。3 個の差分を抽出して一時コピーに適用した。 |
| Renderer の独立ビルド | `Renderer` ディレクトリと上記の親 `CMakeLists.txt` だけを用意し、Visual Studio 2026 x64 の Release 構成でビルド。組み込み 5 本が生成され、`Renderer.FrameSubmission` が通過した。 |
| 101Engine 側の生成と配置 | 全アプリを含む構成で外部 `.cso` 19 本、Engine 無効の Sandbox 構成で 10 本を生成・配置した。どちらも Release のシェーダーターゲットで確認した。 |

今回の再検証は CMake の依存関係とシェーダーの配置が対象。アプリ実行ファイルのビルド結果は以下の初版検証に記録している。

## 初版の検証結果

| 確認項目 | 結果 |
|---|---|
| 掲載差分 | 現行リポジトリで `git apply --check` に成功。Markdown から抽出した差分を別の一時コピーに適用して以下を検証。 |
| HLSL とリフレクション | SDK `10.0.26100.0` の DXC で全 21 エントリを生成。移行後の `ReflectShader` は全 21 エントリを受理し、各エントリのステージ不一致、SM 5.0 DXBC、破損データを拒否。 |
| Renderer の起動とフレーム送信 | Debug でビルドした `RendererFrameSubmissionTests.exe` を、`101Renderer.dll` と `dxcompiler.dll` だけを添えた一時ディレクトリで実行し、成功。組み込みシェーダーの登録と追加したステージ不一致の検査を含む。 |
| ルートの Renderer 専用構成 | Engine と Sandbox を無効にした Release 構成で、`Renderer.FrameSubmission` と `Renderer.GeometryData` が成功。 |
| シェーダー単体の更新 | Engine を無効にした Sandbox 構成で `LitPS.hlsl` のリソース名を変更。`EngineShaderAssets` だけの再ビルドで生成先と実行先の `.cso` が両方更新され、ハッシュが一致した。 |
| アプリのビルドと配置 | `101Editor`、`101Game`、`RendererSandbox` を Release でビルド。外部 `.cso` 19 本と `dxcompiler.dll` の配置を確認し、`dxil.dll` の配置なしで上記の Renderer テスト 2 件が通過した。`101Game` と `RendererSandbox` は Debug ビルドも成功。 |

一時ディレクトリでの Visual Studio 検証では、MSBuild のファイル追跡と CMake のビルド時再構成を無効にした。アプリの Release 検証には一時コピーで集約ターゲットと `/MP8` を使用し、`CMAKE_CXX_FLAGS` の上書きで `/EHsc` に関する警告 `C4530` が出た。掲載差分のビルド設定には検証用の指定を含めていない。Editor の Debug ビルド、アプリ画面の目視比較、SM 6.0 非対応機での起動試験は未確認。
