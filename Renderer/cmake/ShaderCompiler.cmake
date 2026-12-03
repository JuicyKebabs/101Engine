include_guard(GLOBAL)

function(renderer_find_dxc)
    # Use the Windows SDK selected by the Visual Studio generator.
    set(sdk_root "$ENV{CMAKE_WINDOWS_KITS_10_DIR}")
    if(NOT sdk_root)
        set(sdk_root "$ENV{WindowsSdkDir}")
    endif()
    if(NOT sdk_root)
        set(sdk_root "C:/Program Files (x86)/Windows Kits/10")
    endif()
    file(TO_CMAKE_PATH "${sdk_root}" sdk_root)

    set(sdk_version "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
    set(bin_dir "${sdk_root}/bin/${sdk_version}/x64")
    set(include_dir "${sdk_root}/Include/${sdk_version}/um")
    set(import_lib "${sdk_root}/Lib/${sdk_version}/um/x64/dxcompiler.lib")

    foreach(required_file IN ITEMS
        "${bin_dir}/dxc.exe" "${bin_dir}/dxcompiler.dll" "${bin_dir}/dxil.dll"
        "${import_lib}" "${include_dir}/dxcapi.h")
        if(NOT EXISTS "${required_file}")
            message(FATAL_ERROR "Selected Windows SDK is missing a DXC component: ${required_file}")
        endif()
    endforeach()

    add_executable(Renderer::Dxc IMPORTED GLOBAL)
    set_target_properties(Renderer::Dxc PROPERTIES
        IMPORTED_LOCATION "${bin_dir}/dxc.exe")

    add_library(Renderer::DxCompiler SHARED IMPORTED GLOBAL)
    set_target_properties(Renderer::DxCompiler PROPERTIES
        IMPORTED_LOCATION "${bin_dir}/dxcompiler.dll"
        IMPORTED_IMPLIB "${import_lib}"
        INTERFACE_INCLUDE_DIRECTORIES "${include_dir}")
endfunction()

function(renderer_compile_shader output source profile entry hlsl_version)
    cmake_parse_arguments(PARSE_ARGV 5 SHADER "" "HEADER;SYMBOL" "DEPENDS")
    get_filename_component(output_dir "${output}" DIRECTORY)
    set(output_dirs "${output_dir}")
    set(outputs "${output}")
    set(header_options)
    if(SHADER_HEADER)
        get_filename_component(header_dir "${SHADER_HEADER}" DIRECTORY)
        list(APPEND output_dirs "${header_dir}")
        list(APPEND outputs "${SHADER_HEADER}")
        set(header_options -Fh "${SHADER_HEADER}" -Vn "${SHADER_SYMBOL}")
    endif()

    add_custom_command(
        OUTPUT ${outputs}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${output_dirs}
        COMMAND "$<TARGET_FILE:Renderer::Dxc>" -nologo -HV "${hlsl_version}"
            -T "${profile}" -E "${entry}" -Fo "${output}" ${header_options} "${source}"
        DEPENDS "${source}" ${SHADER_DEPENDS}
            Renderer::Dxc Renderer::DxCompiler "$<TARGET_FILE_DIR:Renderer::Dxc>/dxil.dll"
        VERBATIM)
endfunction()
