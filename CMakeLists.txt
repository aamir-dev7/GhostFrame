cmake_minimum_required(VERSION 3.24)
set(CMAKE_C_COMPILER_TARGET "x86_64-pc-windows-msvc")
set(CMAKE_CXX_COMPILER_TARGET "x86_64-pc-windows-msvc")
project(GhostFrame LANGUAGES C CXX RC)
string(REPLACE "-Xlinker /MANIFEST:EMBED" "" CMAKE_CXX_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")
string(REPLACE "-Xlinker /MANIFEST:EMBED" "" CMAKE_C_LINK_EXECUTABLE "${CMAKE_C_LINK_EXECUTABLE}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Force MSVC dynamic CRT (-MD) matching vcpkg x64-windows-static-md
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
set(CMAKE_SHARED_LIBRARY_PREFIX "")

set(VCPKG_ROOT "C:/vcpkg/installed/x64-windows-static-md" CACHE PATH "vcpkg installed triplet root")
set(GF_BIN_DIR "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${GF_BIN_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${GF_BIN_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

foreach(_cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_cfg}" _CFGU)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_CFGU} "${GF_BIN_DIR}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_CFGU} "${GF_BIN_DIR}")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_CFGU} "${CMAKE_BINARY_DIR}/lib")
endforeach()

add_compile_definitions(
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS
    _WINSOCKAPI_
    CE_PRODUCTION_BUILD=1
)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(
        --target=x86_64-pc-windows-msvc
        -Wno-unused-function
        -Wno-unused-parameter
        -Wno-missing-field-initializers
        -Wno-microsoft-exception-spec
        -Wno-deprecated-declarations
        -Wno-macro-redefined
        -Wno-switch
        -Wno-writable-strings
        -fms-extensions
        -fms-compatibility
    )
    add_link_options(
        --target=x86_64-pc-windows-msvc
        -fuse-ld=lld
        "LINKER:/DYNAMICBASE"
        "LINKER:/HIGHENTROPYVA"
        "LINKER:/NXCOMPAT"
    )

# Control Flow Guard: instrument every function and emit the load-config
# table lld-link uses to validate indirect calls. /FIXED:NO keeps the image
# relocatable so ASLR stays effective even when a target sets /FIXED.
add_compile_options(-Xclang -cfguard)
add_link_options("LINKER:/guard:cf" "LINKER:/FIXED:NO" "SHELL:-Xlinker /SECTION:.reloc,DR" "LINKER:/INCREMENTAL:NO")
endif()

include_directories(
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_BINARY_DIR}/generated/include"
    "${CMAKE_BINARY_DIR}/vendor_inc"
    "${VCPKG_ROOT}/include"
)
link_directories("${VCPKG_ROOT}/lib")

set(GF_WEBVIEW2_LIB "${VCPKG_ROOT}/lib/WebView2LoaderStatic.lib")
if(NOT EXISTS "${GF_WEBVIEW2_LIB}")
    file(GLOB _WV2_CANDIDATES "C:/vcpkg/buildtrees/webview2/src/*/build/native")
    if(_WV2_CANDIDATES)
        list(GET _WV2_CANDIDATES 0 _WV2_ROOT)
        include_directories("${_WV2_ROOT}/include")
        set(GF_WEBVIEW2_LIB "${_WV2_ROOT}/x64/WebView2LoaderStatic.lib")
    endif()
endif()

if(NOT EXISTS "${VCPKG_ROOT}/include/vulkan/vk_layer.h")
    file(GLOB _VK_HDR_CANDIDATES "C:/vcpkg/buildtrees/vulkan-headers/src/*/include")
    if(_VK_HDR_CANDIDATES)
        list(GET _VK_HDR_CANDIDATES 0 _VK_HDR_ROOT)
        include_directories("${_VK_HDR_ROOT}")
    endif()
endif()

# zlib's static library name depends on the build system: upstream/MSVC
# "zs.lib", vcpkg/CMake "libzs.lib", MinGW "z". Resolve whatever exists.
find_library(GF_ZLIB_LIB NAMES zs libzs zlib z PATHS "${VCPKG_ROOT}/lib" NO_DEFAULT_PATH)
if(NOT GF_ZLIB_LIB)
    find_library(GF_ZLIB_LIB NAMES zs libzs zlib z)
endif()
if(NOT GF_ZLIB_LIB)
    set(GF_ZLIB_LIB "")
endif()

set(GF_FFMPEG_LIBS
    avformat.lib
    avcodec.lib
    swresample.lib
    swscale.lib
    avutil.lib
    vpx.lib
    dav1d.lib
    ${GF_ZLIB_LIB}
    vpl.lib
    secur32.lib
    ncrypt.lib
    crypt32.lib
    strmiids.lib
    mfplat.lib
    mfuuid.lib
    ws2_32.lib
    bcrypt.lib
    ole32.lib
    user32.lib
)

# -----------------------------------------------------------------------------
# 1. common (static object pool, excluding scanner.cpp which is hook-only)
# -----------------------------------------------------------------------------
file(GLOB_RECURSE COMMON_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/common/*.cpp")
list(FILTER COMMON_SOURCES EXCLUDE REGEX ".*/scanner\\.cpp$")

add_library(gf_common OBJECT ${COMMON_SOURCES})

# -----------------------------------------------------------------------------
# 2. ghostframe_media.dll (MediaEngine + FFmpeg + NVENC + WASAPI)
# -----------------------------------------------------------------------------
file(GLOB_RECURSE MEDIAENGINE_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/mediaengine/*.cpp")
add_library(ghostframe_media SHARED
    ${MEDIAENGINE_SOURCES}
    $<TARGET_OBJECTS:gf_common>
)
target_compile_definitions(ghostframe_media PRIVATE MEDIAENGINE_EXPORTS)
target_link_libraries(ghostframe_media PRIVATE
    ${GF_FFMPEG_LIBS}
    mfreadwrite.lib
    mf.lib
    speexdsp.lib
    shlwapi.lib psapi.lib d3d11.lib dxgi.lib mmdevapi.lib
    version.lib winmm.lib uuid.lib setupapi.lib cfgmgr32.lib advapi32.lib gdi32.lib
)

# -----------------------------------------------------------------------------
# 3. ghostframe_core.dll (Runtime C API + Role Host)
# -----------------------------------------------------------------------------
file(GLOB_RECURSE RUNTIME_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/runtime/*.cpp")
file(GLOB_RECURSE GF_HOST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/ghostframe/app/*.cpp"
    "${CMAKE_SOURCE_DIR}/ghostframe/diagnostics/*.cpp"
    "${CMAKE_SOURCE_DIR}/ghostframe/display_timing/*.cpp"
    "${CMAKE_SOURCE_DIR}/ghostframe/elevation/*.cpp"
    "${CMAKE_SOURCE_DIR}/ghostframe/injection/*.cpp"
    "${CMAKE_SOURCE_DIR}/ghostframe/media/*.cpp"
    "${CMAKE_SOURCE_DIR}/ghostframe/sensors/*.cpp"
)
# main_entry.cpp defines WinMain for GhostFrame.exe; exclude from core DLL
list(FILTER GF_HOST_SOURCES EXCLUDE REGEX ".*/main_entry\\.cpp$")

add_library(ghostframe_core SHARED
    ${RUNTIME_SOURCES}
    ${GF_HOST_SOURCES}
    $<TARGET_OBJECTS:gf_common>
    "${CMAKE_SOURCE_DIR}/runtime/api/ghostframe_core.def"
    "${CMAKE_SOURCE_DIR}/runtime/api/ghostframe_core.rc"
)
target_compile_definitions(ghostframe_core PRIVATE CE_BUILDING_LIBRARY)
target_link_libraries(ghostframe_core PRIVATE
    ghostframe_media
    ${GF_FFMPEG_LIBS}
    d3d11.lib dxgi.lib shell32.lib shlwapi.lib psapi.lib winmm.lib avrt.lib
    runtimeobject.lib ole32.lib oleaut32.lib uuid.lib windowscodecs.lib
    dbghelp.lib wbemuuid.lib wintrust.lib pdh.lib version.lib ntdll.lib
    advapi32.lib tdh.lib gdi32.lib taskschd.lib
)
target_link_options(ghostframe_core PRIVATE "LINKER:/DELAYLOAD:ghostframe_media.dll")
target_link_libraries(ghostframe_core PRIVATE delayimp.lib)

# -----------------------------------------------------------------------------
# 4. GhostFrame.exe (Main Desktop App + Tray + WebView2 UI)
# -----------------------------------------------------------------------------
file(GLOB_RECURSE FRONTEND_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/frontend/*.cpp")
set_source_files_properties(
    "${CMAKE_SOURCE_DIR}/ghostframe/ghostframe.rc"
    "${CMAKE_SOURCE_DIR}/runtime/api/ghostframe_core.rc"
    "${CMAKE_SOURCE_DIR}/elevationservice/service.rc"
    PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/ghostframe/config.ini.template"
)
# The manifest is embedded through the .rc: without this dependency an edited
# manifest silently does not reach GhostFrame.exe.
set_property(SOURCE "${CMAKE_SOURCE_DIR}/ghostframe/ghostframe.rc" APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/ghostframe/ghostframe.manifest")
add_executable(GhostFrame WIN32
    ${FRONTEND_SOURCES}
    "${CMAKE_SOURCE_DIR}/ghostframe/app/main_entry.cpp"
    ${GF_HOST_SOURCES}
    $<TARGET_OBJECTS:gf_common>
    "${CMAKE_SOURCE_DIR}/ghostframe/ghostframe.rc"
)
target_link_libraries(GhostFrame PRIVATE
    ghostframe_core
    ghostframe_media
    ${GF_FFMPEG_LIBS}
    "${GF_WEBVIEW2_LIB}"
    d3d11.lib dxgi.lib shell32.lib shlwapi.lib psapi.lib winmm.lib avrt.lib
    runtimeobject.lib ole32.lib oleaut32.lib uuid.lib windowscodecs.lib
    dbghelp.lib wbemuuid.lib wintrust.lib pdh.lib version.lib ntdll.lib
    advapi32.lib tdh.lib gdi32.lib dwmapi.lib comctl32.lib uxtheme.lib taskschd.lib delayimp.lib winhttp.lib bcrypt.lib
)
target_link_options(GhostFrame PRIVATE
    "LINKER:/DELAYLOAD:ghostframe_media.dll"
    "LINKER:/DELAYLOAD:ghostframe_core.dll"
)

# -----------------------------------------------------------------------------
# 5. ghostframe_hook_x64.dll (DX8/9/10/11/12/OpenGL capture + overlay hook)
# -----------------------------------------------------------------------------
file(GLOB_RECURSE HOOK_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/hook/*.cpp")
list(FILTER HOOK_SOURCES EXCLUDE REGEX ".*/hook/vulkan_layer/.*")
add_library(ghostframe_hook_x64 SHARED
    ${HOOK_SOURCES}
    "${CMAKE_SOURCE_DIR}/common/platform/scanner.cpp"
    $<TARGET_OBJECTS:gf_common>
)
target_compile_definitions(ghostframe_hook_x64 PRIVATE
    VK_NO_PROTOTYPES
    BUILDING_GHOSTFRAME_HOOK
)
target_link_libraries(ghostframe_hook_x64 PRIVATE
    d3d9.lib d3d10.lib d3d11.lib d3d12.lib d3dcompiler.lib dxgi.lib dxguid.lib
    opengl32.lib ws2_32.lib ole32.lib uuid.lib winmm.lib user32.lib gdi32.lib
    version.lib pdh.lib psapi.lib avrt.lib dbghelp.lib bcrypt.lib ntdll.lib advapi32.lib
)

# -----------------------------------------------------------------------------
# 6. VK_LAYER_GhostFrame_overlay.dll + VK_LAYER_GhostFrame_gate.dll
# -----------------------------------------------------------------------------
set(VK_LAYER_SOURCES
    hook/vulkan_layer/layer_main.cpp
    hook/vulkan_layer/layer_participation.cpp
    hook/vulkan_layer/vulkan_layer.cpp
    hook/vulkan_layer/vulkan_layer_state.cpp
    hook/vulkan_layer/vulkan_prerender_topology.cpp
    hook/vulkan_layer/vulkan_layer_hooks.cpp
    hook/vulkan_layer/vulkan_layer_capabilities.cpp
    hook/vulkan_layer/vulkan_final_output_capture.cpp
    hook/vulkan_layer/vulkan_layer_present.cpp
    hook/vulkan_layer/vulkan_queue_depth_pacing.cpp
    hook/vulkan_layer/vulkan_flip_metering_bridge.cpp
    hook/vulkan_layer/vulkan_layer_swapchain.cpp
    hook/vulkan_layer/vulkan_reflex_limiter.cpp
    hook/vulkan_layer/layer_ipc.cpp
    hook/vulkan_layer/layer_format_mapping.cpp
    hook/vulkan_layer/layer_renderer_bootstrap.cpp
    hook/vulkan_layer/layer_overlay.cpp
    hook/vulkan_layer/layer_overlay_compute.cpp
    hook/vulkan_layer/layer_overlay_queue.cpp
    hook/vulkan_layer/layer_overlay_render.cpp
    hook/vulkan_layer/layer_capture.cpp
    hook/vulkan_layer/layer_capture_d3d11_interop.cpp
    hook/vulkan_layer/layer_capture_textures.cpp
    hook/vulkan_layer/layer_capture_state.cpp
    hook/vulkan_layer/layer_capture_frame.cpp
    hook/vulkan_layer/layer_capture_capture.cpp
    hook/vulkan_layer/layer_bridge.cpp
    hook/vulkan_layer/layer_wsi_surface_bridge.cpp
    hook/vulkan_layer/layer_hooks.cpp
    common/platform/build_identity.cpp
    common/platform/secure_dll_loading.cpp
    common/logging/direct_log_file_sink.cpp
    hook/fg/fg_detection.cpp
    hook/fg/fg_interposer_status.cpp
    hook/runtime/ipc_client.cpp
    hook/metrics/system_metrics.cpp
    hook/metrics/system_metrics_gpu.cpp
    hook/metrics/performance_metrics.cpp
    hook/pacing/pacing_health_telemetry.cpp
    hook/present/present_callback_association.cpp
    hook/present/present_stage_cost_report.cpp
    hook/overlay/overlay_metrics_publisher.cpp
    hook/metrics/perf_logger.cpp
    hook/overlay/custom_overlay.cpp
    hook/overlay/overlay_cpu_raster.cpp
    hook/overlay/custom_overlay_vk.cpp
    hook/overlay/custom_overlay_vk_render.cpp
    hook/overlay/custom_font.cpp
    hook/overlay/overlay_adapter.cpp
    hook/overlay/overlay_adapter_render.cpp
    hook/overlay/overlay_adapter_graph.cpp
    hook/overlay/overlay_adapter_render_frame.cpp
    hook/overlay/overlay_panel.cpp
    hook/overlay/overlay_panel_layouts.cpp
    hook/overlay/overlay_panel_strip.cpp
    hook/overlay/overlay_panel_draw.cpp
    hook/overlay/cached_overlay_renderer.cpp
    hook/capture/screenshot_hook.cpp
    hook/capture/screenshot_worker.cpp
)
add_library(VK_LAYER_GhostFrame_overlay SHARED ${VK_LAYER_SOURCES})
target_include_directories(VK_LAYER_GhostFrame_overlay PRIVATE "${CMAKE_SOURCE_DIR}/hook/vulkan_layer")
target_compile_definitions(VK_LAYER_GhostFrame_overlay PRIVATE
    VK_NO_PROTOTYPES
    IMGUI_IMPL_VULKAN_NO_PROTOTYPES
    VK_USE_PLATFORM_WIN32_KHR
    VK_LAYER_GHOSTFRAME_OVERLAY
)
target_link_libraries(VK_LAYER_GhostFrame_overlay PRIVATE
    gdi32.lib user32.lib pdh.lib dxgi.lib shcore.lib winmm.lib version.lib
)

add_library(VK_LAYER_GhostFrame_gate SHARED
    hook/vulkan_layer/layer_gate.cpp
    hook/vulkan_layer/layer_participation.cpp
)
target_include_directories(VK_LAYER_GhostFrame_gate PRIVATE "${CMAKE_SOURCE_DIR}/hook/vulkan_layer")
target_compile_definitions(VK_LAYER_GhostFrame_gate PRIVATE
    VK_NO_PROTOTYPES
    VK_USE_PLATFORM_WIN32_KHR
    VK_LAYER_GHOSTFRAME_OVERLAY
)

# -----------------------------------------------------------------------------
# 7. ghostframe_elevation_service.exe
# -----------------------------------------------------------------------------
file(GLOB ELEVATION_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/elevationservice/*.cpp")
add_executable(ghostframe_elevation_service WIN32
    ${ELEVATION_SOURCES}
    ghostframe/sensors/sensor_plugin.cpp
    $<TARGET_OBJECTS:gf_common>
    elevationservice/service.rc
)
target_compile_definitions(ghostframe_elevation_service PRIVATE CE_ELEVATION_SERVICE=1 UNICODE _UNICODE)
target_link_libraries(ghostframe_elevation_service PRIVATE
    advapi32.lib bcrypt.lib ole32.lib oleaut32.lib shell32.lib user32.lib
    uuid.lib tdh.lib winmm.lib dbghelp.lib shlwapi.lib psapi.lib version.lib
    wintrust.lib ws2_32.lib runtimeobject.lib
)

# -----------------------------------------------------------------------------
# 8. Installer & Uninstaller
# -----------------------------------------------------------------------------
set(INSTALLER_COMMON
    installer/main.cpp installer/util.cpp installer/version.cpp
    installer/process_control.cpp installer/registration.cpp installer/shortcuts.cpp
    installer/integration.cpp installer/files.cpp installer/engine_uninstall.cpp
    installer/ui_theme.cpp installer/ui_pages.cpp installer/ui_results.cpp installer/ui_wizard.cpp
    installer/hardware_summary.cpp
)
add_executable(GhostFrame_uninstall WIN32
    ${INSTALLER_COMMON}
    installer/setup.rc
)
target_compile_definitions(GhostFrame_uninstall PRIVATE CE_UNINSTALLER=1 UNICODE _UNICODE)
target_link_libraries(GhostFrame_uninstall PRIVATE user32.lib gdi32.lib advapi32.lib shell32.lib ole32.lib uuid.lib userenv.lib dxgi.lib)

add_executable(ghostframe_setup_stub WIN32
    ${INSTALLER_COMMON}
    installer/payload.cpp installer/engine_install.cpp installer/ui_preview.cpp
    installer/setup.rc
)
target_compile_definitions(ghostframe_setup_stub PRIVATE UNICODE _UNICODE)
target_link_libraries(ghostframe_setup_stub PRIVATE user32.lib gdi32.lib advapi32.lib shell32.lib ole32.lib uuid.lib userenv.lib dxgi.lib)

# The setup stub and the uninstaller run before the VC++ runtime exists on a
# clean PC (the runtime is only inside their own payload), so they use the
# static CRT. Their sources are compiled per target, so no object is shared
# between a /MT and a /MD binary.
set_target_properties(GhostFrame_uninstall ghostframe_setup_stub PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")

# Deploy the redistributable CRT app-local next to the runtime binaries: an
# installed or portable copy then starts on a PC that never installed the
# VC++ 2015-2022 redistributable. vcvars provides VCToolsRedistDir.
if(DEFINED ENV{VCToolsRedistDir})
    file(GLOB GF_CRT_REDIST_DLLS "$ENV{VCToolsRedistDir}/x64/Microsoft.VC*.CRT/*.dll")
    foreach(_crt ${GF_CRT_REDIST_DLLS})
        add_custom_command(TARGET GhostFrame POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_crt}" "$<TARGET_FILE_DIR:GhostFrame>")
    endforeach()
endif()

# -----------------------------------------------------------------------------
# 9. Policy tests (pure headers: no GPU, runtime or services needed)
# -----------------------------------------------------------------------------
enable_testing()
add_executable(ghostframe_policy_tests tests/policy_tests.cpp installer/hardware_summary.cpp)
target_link_libraries(ghostframe_policy_tests PRIVATE dxgi.lib)
add_test(NAME ghostframe_policy_tests COMMAND ghostframe_policy_tests)
