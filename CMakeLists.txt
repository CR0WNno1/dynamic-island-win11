cmake_minimum_required(VERSION 3.20)
project(DynamicIsland LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /permissive- /Zc:__cplusplus /Zc:throwingNew)
else()
    message(FATAL_ERROR "MSVC + Windows 10 SDK (10.0.19041+) required")
endif()

# Find fxc.exe for shader compilation
find_program(ATRIUM_FXC fxc
    HINTS "$ENV{WindowsSdkVerBinPath}/x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
    REQUIRED)

set(shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/shaders)
set(shader_out ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${shader_out})
set(shader_headers)

function(island_shader source profile entry variable header)
    add_custom_command(
        OUTPUT ${shader_out}/${header}
        COMMAND ${ATRIUM_FXC} /nologo /O3 /WX /T ${profile} /E ${entry} /Vn ${variable} /Fh ${shader_out}/${header} ${shader_dir}/${source}
        DEPENDS ${shader_dir}/${source}
        COMMENT "fxc ${source} ${entry}"
        VERBATIM)
    set(shader_headers ${shader_headers} ${shader_out}/${header} PARENT_SCOPE)
endfunction()

# Shader compilation
island_shader(glass.hlsl vs_5_0 VS g_GlassVS glass_vs.h)
island_shader(glass.hlsl ps_5_0 PS g_GlassPS glass_ps.h)
island_shader(glass.hlsl ps_5_0 PSBasic g_GlassBasicPS glass_basic_ps.h)
island_shader(compare.hlsl cs_5_0 CS g_CompareCS compare_cs.h)
island_shader(backdrop_edge.hlsl ps_5_0 PS g_BackdropEdgePS backdrop_edge_ps.h)
island_shader(backdrop_hdr.hlsl ps_5_0 PS g_BackdropHdrPS backdrop_hdr_ps.h)

add_custom_target(island_shaders DEPENDS ${shader_headers})

add_executable(${PROJECT_NAME} WIN32
    main.cpp
    gpu.cpp
    capture.cpp
    glass_renderer.cpp
)

add_dependencies(${PROJECT_NAME} island_shaders)

target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${shader_out})
target_compile_definitions(${PROJECT_NAME} PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)

target_link_libraries(${PROJECT_NAME} PRIVATE
    d3d11 dxgi dxguid dcomp d2d1 dwrite shcore
    user32 gdi32 shell32 ole32 dwmapi
    version propsys shlwapi xmllite oleaut32 uuid imm32
    powrprof wlanapi windowscodecs winhttp setupapi taskschd
    iphlpapi pdh advapi32 comctl32
    windowsapp
    shcore
)

# Debug info for Release and RelWithDebInfo
target_compile_options(${PROJECT_NAME} PRIVATE
    $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/Zi>
)
target_link_options(${PROJECT_NAME} PRIVATE
    /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup
    $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/DEBUG>
)