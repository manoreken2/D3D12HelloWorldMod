cmake_minimum_required(VERSION 3.20)

project(HelloTextureMod LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "HelloTextureMod requires MSVC (Visual Studio).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# NuGet packages restored from packages.config of the original HelloTexture sample.
# Override with -DNUGET_PACKAGES=<path> if your global package folder differs.
if(NOT DEFINED NUGET_PACKAGES)
    set(NUGET_PACKAGES "$ENV{USERPROFILE}/.nuget/packages")
endif()

set(D3D12_PACKAGE_DIR "${NUGET_PACKAGES}/microsoft.direct3d.d3d12/1.618.3/build/native")
set(DXC_PACKAGE_DIR   "${NUGET_PACKAGES}/microsoft.direct3d.dxc/1.8.2505.32/build/native")

if(NOT EXISTS "${D3D12_PACKAGE_DIR}/include/d3d12.h")
    message(FATAL_ERROR "Microsoft.Direct3D.D3D12 package not found under ${D3D12_PACKAGE_DIR}")
endif()
if(NOT EXISTS "${DXC_PACKAGE_DIR}/bin/x64/dxc.exe")
    message(FATAL_ERROR "Microsoft.Direct3D.DXC package not found under ${DXC_PACKAGE_DIR}")
endif()

add_executable(HelloTextureMod WIN32
    D3D12HelloTexture.cpp
    D3D12HelloTexture.h
    DXSample.cpp
    DXSample.h
    DXSampleHelper.h
    Halton.h
    Main.cpp
    Win32Application.cpp
    Win32Application.h
    shaders.hlsl
)

set_target_properties(HelloTextureMod PROPERTIES
    DISABLE_PRECOMPILE_HEADERS ON
)

# shaders.hlsl is compiled by dxc in a POST_BUILD step; keep Visual Studio from
# treating it as an FXC item (which would fail looking for a "main" entry point).
set_source_files_properties(shaders.hlsl PROPERTIES VS_TOOL_OVERRIDE "None")

target_include_directories(HelloTextureMod PRIVATE
    "${D3D12_PACKAGE_DIR}"
    "${D3D12_PACKAGE_DIR}/include"
    "${D3D12_PACKAGE_DIR}/include/d3dx12"
    "${DXC_PACKAGE_DIR}/include"
)

target_compile_definitions(HelloTextureMod PRIVATE
    WIN32
    WIN32_LEAN_AND_MEAN
    _WINDOWS
    UNICODE
    _UNICODE
    $<$<CONFIG:Debug>:_DEBUG>
    $<$<NOT:$<CONFIG:Debug>>:NDEBUG>
)

target_compile_options(HelloTextureMod PRIVATE /W3 /MP)

target_link_libraries(HelloTextureMod PRIVATE
    d3d12.lib
    dxgi.lib
    d3dcompiler.lib
    dxguid.lib
)

# Compile shaders next to the executable (D3D12HelloTexture reads them from the exe directory).
set(DXC_EXE "${DXC_PACKAGE_DIR}/bin/x64/dxc.exe")
add_custom_command(TARGET HelloTextureMod POST_BUILD
    COMMAND "${DXC_EXE}" -nologo -Tvs_6_0 -E"SceneVS" -Zi -Qembed_debug
            -Fo"$<TARGET_FILE_DIR:HelloTextureMod>/shaders_SceneVS.cso" "${CMAKE_CURRENT_SOURCE_DIR}/shaders.hlsl"
    COMMAND "${DXC_EXE}" -nologo -Tps_6_0 -E"ScenePS" -Zi -Qembed_debug
            -Fo"$<TARGET_FILE_DIR:HelloTextureMod>/shaders_ScenePS.cso" "${CMAKE_CURRENT_SOURCE_DIR}/shaders.hlsl"
    COMMAND "${DXC_EXE}" -nologo -Tvs_6_0 -E"PresentVS" -Zi -Qembed_debug
            -Fo"$<TARGET_FILE_DIR:HelloTextureMod>/shaders_PresentVS.cso" "${CMAKE_CURRENT_SOURCE_DIR}/shaders.hlsl"
    COMMAND "${DXC_EXE}" -nologo -Tps_6_0 -E"PresentPS" -Zi -Qembed_debug
            -Fo"$<TARGET_FILE_DIR:HelloTextureMod>/shaders_PresentPS.cso" "${CMAKE_CURRENT_SOURCE_DIR}/shaders.hlsl"
    COMMENT "Compiling shaders.hlsl"
)

# Copy the Agility SDK runtime (D3D12Core.dll / debug layer) to .\D3D12\
set(D3D12_RUNTIME_DIR "${D3D12_PACKAGE_DIR}/bin/x64")
add_custom_command(TARGET HelloTextureMod POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:HelloTextureMod>/D3D12"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${D3D12_RUNTIME_DIR}/D3D12Core.dll"
            "$<TARGET_FILE_DIR:HelloTextureMod>/D3D12/D3D12Core.dll"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${D3D12_RUNTIME_DIR}/d3d12SDKLayers.dll"
            "$<TARGET_FILE_DIR:HelloTextureMod>/D3D12/d3d12SDKLayers.dll"
    COMMENT "Copying D3D12 Agility SDK runtime"
)
