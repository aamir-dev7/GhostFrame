# compile_ghostframe_dll: the runtime and its C ABI as ghostframe_core.dll (llm-wiki/library/06, milestone M7).
# runtime/** is compiled for the library (CE_BUILDING_LIBRARY); common/** and the role-host units the
# runtime shares (DR-15) reuse the product's x64 objects. runtime/api/ghostframe_core.def fixes the export
# table, and the built DLL is checked against include/ghostframe/ghostframe.h before it is placed.

GHOSTFRAME_DEF_FILE = os.path.join(PROJECT_ROOT, "runtime", "api", "ghostframe_core.def")
GHOSTFRAME_SDK_HEADERS = ("ghostframe.h", "ghostframe.hpp")

# Role-host code the runtime calls (DR-15: compiled into both GhostFrame.exe and ghostframe_core.dll). The
# entry points are the M7 exceptions in tools/module_boundaries.json (InjectionManager, TakeScreenshot,
# startup/elevation and PawnIO setup) and, since phase 2, the role entries the thread host runs
# (ghostframe/roles/role_entries.h: the inject, media and logger roles), and since 11 part 6 the role-host
# dispatcher with every process host (ghostframe/app/role_host.h), which ce_role_host_main runs when a client's
# own executable hosts the helpers (CE_FEATURE_SELF_ROLE_HOST), and the window heartbeat's Present trace feed
# (ghostframe/display_timing/present_progress_feed.h); the rest is their link closure. A unit missing here fails the DLL link with an undefined symbol, never
# silently.
GHOSTFRAME_ROLE_HOST_SOURCES = (
    "ghostframe/app/gpu_load_sampler.cpp",
    "ghostframe/app/host_metrics.cpp",
    "ghostframe/app/mediaengine_loader.cpp",
    "ghostframe/app/role_configuration.cpp",
    "ghostframe/app/role_host.cpp",
    "ghostframe/app/windows_gpu_scheduling.cpp",
    "ghostframe/diagnostics/dump_helper.cpp",
    "ghostframe/diagnostics/dump_helper_fault_neighborhood.cpp",
    "ghostframe/diagnostics/dump_helper_wow64_stacks.cpp",
    "ghostframe/diagnostics/logger_process_host.cpp",
    "ghostframe/diagnostics/logger_ring_source.cpp",
    "ghostframe/diagnostics/logger_service.cpp",
    "ghostframe/display_timing/display_stall_trace_sealer.cpp",
    "ghostframe/display_timing/display_timing_compositor.cpp",
    "ghostframe/display_timing/display_timing_refresh.cpp",
    "ghostframe/display_timing/display_timing_service.cpp",
    "ghostframe/display_timing/display_timing_service_events.cpp",
    "ghostframe/display_timing/display_timing_session_reclaim.cpp",
    "ghostframe/display_timing/display_timing_startup.cpp",
    "ghostframe/display_timing/present_progress_feed.cpp",
    "ghostframe/elevation/elevation_client.cpp",
    "ghostframe/elevation/elevation_integration.cpp",
    "ghostframe/elevation/elevation_removal.cpp",
    "ghostframe/elevation/elevation_runtime.cpp",
    "ghostframe/elevation/elevation_setup.cpp",
    "ghostframe/elevation/startup_autostart.cpp",
    "ghostframe/elevation/startup_control.cpp",
    "ghostframe/elevation/startup_preferences.cpp",
    "ghostframe/injection/inject_config.cpp",
    "ghostframe/injection/inject_config_publication.cpp",
    "ghostframe/injection/inject_lifecycle.cpp",
    "ghostframe/injection/inject_main.cpp",
    "ghostframe/injection/inject_process_host.cpp",
    "ghostframe/injection/injection.cpp",
    "ghostframe/injection/injection_inject.cpp",
    "ghostframe/injection/injection_manager.cpp",
    "ghostframe/injection/injection_ota_watchdog.cpp",
    "ghostframe/injection/injection_process_exit.cpp",
    "ghostframe/injection/injection_runtime_exclusion.cpp",
    "ghostframe/injection/injection_security.cpp",
    "ghostframe/injection/injection_startup_launch.cpp",
    "ghostframe/injection/injection_wmi_events.cpp",
    "ghostframe/injection/process_start_etw.cpp",
    "ghostframe/injection/process_start_poll.cpp",
    "ghostframe/media/dxgi_dup_capture.cpp",
    "ghostframe/media/frame_submission_d3d11.cpp",
    "ghostframe/media/frame_submission_inject.cpp",
    "ghostframe/media/inject_source_read.cpp",
    "ghostframe/media/media_gpu_priority_claims.cpp",
    "ghostframe/media/media_main.cpp",
    "ghostframe/media/media_main_encoder_00_session.cpp",
    "ghostframe/media/media_main_encoder_00_session_diagnostics.cpp",
    "ghostframe/media/media_main_encoder_00_session_shutdown.cpp",
    "ghostframe/media/media_main_encoder_01_loop_start.cpp",
    "ghostframe/media/media_main_encoder_04_loop_wgc_target.cpp",
    "ghostframe/media/media_main_encoder_04_loop_wgc_target_pop.cpp",
    "ghostframe/media/media_main_encoder_04_loop_wgc_target_stats.cpp",
    "ghostframe/media/media_main_encoder_05a_loop_wgc_select.cpp",
    "ghostframe/media/media_main_encoder_05b_loop_wgc_select_uniform.cpp",
    "ghostframe/media/media_main_encoder_05c_loop_inject_select.cpp",
    "ghostframe/media/media_main_encoder_05d_loop_inject_horizon.cpp",
    "ghostframe/media/media_main_encoder_06_loop_startup.cpp",
    "ghostframe/media/media_main_encoder_06_loop_startup_inject.cpp",
    "ghostframe/media/media_main_encoder_06_loop_startup_warmup_sync.cpp",
    "ghostframe/media/media_main_encoder_07_loop_emit.cpp",
    "ghostframe/media/media_main_encoder_08_loop_encode.cpp",
    "ghostframe/media/media_main_encoder_09_loop_health.cpp",
    "ghostframe/media/media_main_encoder_10_mux_budget.cpp",
    "ghostframe/media/media_main_encoder_content_delay.cpp",
    "ghostframe/media/media_main_encoder_inject_display_timing.cpp",
    "ghostframe/media/media_main_priority.cpp",
    "ghostframe/media/media_main_recording.cpp",
    "ghostframe/media/media_main_start.cpp",
    "ghostframe/media/media_main_start_loop.cpp",
    "ghostframe/media/media_main_start_shutdown.cpp",
    "ghostframe/media/media_main_start_targets.cpp",
    "ghostframe/media/media_main_start_targets_config.cpp",
    "ghostframe/media/media_main_threads_inject.cpp",
    "ghostframe/media/media_main_threads_wgc.cpp",
    "ghostframe/media/media_main_wgc.cpp",
    "ghostframe/media/media_main_window.cpp",
    "ghostframe/media/media_process_host.cpp",
    "ghostframe/media/media_role_context.cpp",
    "ghostframe/media/media_role_entry.cpp",
    "ghostframe/media/media_session_state.cpp",
    "ghostframe/media/process_loopback_worker_host.cpp",
    "ghostframe/media/recording_recovery_role.cpp",
    "ghostframe/media/screen_grab_privacy_runtime.cpp",
    "ghostframe/media/screenshot.cpp",
    "ghostframe/media/screenshot_encoding.cpp",
    "ghostframe/media/screenshot_hdr_encoding.cpp",
    "ghostframe/media/status_overlay_sync.cpp",
    "ghostframe/media/wgc_border_access.cpp",
    "ghostframe/media/wgc_capture.cpp",
    "ghostframe/media/wgc_capture_duplication.cpp",
    "ghostframe/media/wgc_capture_frame.cpp",
    "ghostframe/media/wgc_capture_frame_pump.cpp",
    "ghostframe/media/wgc_capture_helpers.cpp",
    "ghostframe/media/wgc_capture_impl_format.cpp",
    "ghostframe/media/wgc_capture_impl_gpu_timing.cpp",
    "ghostframe/media/wgc_capture_impl_pool.cpp",
    "ghostframe/media/wgc_capture_init.cpp",
    "ghostframe/media/wgc_capture_pool.cpp",
    "ghostframe/media/wgc_capture_pool_budget.cpp",
    "ghostframe/media/wgc_capture_queue.cpp",
    "ghostframe/media/wgc_capture_raii_guards.cpp",
    "ghostframe/media/wgc_capture_retained_yuv.cpp",
    "ghostframe/media/wgc_capture_session.cpp",
    "ghostframe/media/wgc_capture_state.cpp",
    "ghostframe/media/wgc_capture_stats.cpp",
    "ghostframe/sensors/clr_interop.cpp",
    "ghostframe/sensors/native_sensors.cpp",
    "ghostframe/sensors/pawnio_driver.cpp",
    "ghostframe/sensors/pawnio_setup.cpp",
    "ghostframe/sensors/pawnio_setup_core.cpp",
    "ghostframe/sensors/pawnio_workers.cpp",
    "ghostframe/sensors/sensor_bridge_host.cpp",
    "ghostframe/sensors/sensor_bridge_lhm.cpp",
    "ghostframe/sensors/sensor_broker.cpp",
    "ghostframe/sensors/sensor_plugin.cpp",
    "ghostframe/sensors/sensor_service.cpp",
)


def get_llvm_dlltool_exe() -> str:
    """Resolve the host-native llvm-dlltool that writes the MSVC import library."""
    if not IS_LINUX:
        return os.path.join(MSYS2_DIR, "clang64", "bin", "llvm-dlltool.exe")
    for executable in ["llvm-dlltool"] + [f"llvm-dlltool-{version}" for version in range(22, 13, -1)]:
        resolved = shutil.which(executable)
        if resolved:
            return resolved
    raise RuntimeError("llvm-dlltool is required for the ghostframe import library; install the 'llvm' package")


def ghostframe_object(object_root: str, source: str) -> str:
    return os.path.join(object_root, os.path.splitext(os.path.relpath(source, PROJECT_ROOT))[0] + ".o").replace(
        "\\", "/"
    )


# Run in a child interpreter: the DLL's static initializers must not run inside the build process.
GHOSTFRAME_LOAD_CHECK = r"""
import ctypes, pathlib, re, sys
header = pathlib.Path(sys.argv[2]).read_text(encoding="utf-8")
major = int(re.search(r"CE_API_VERSION_MAJOR (\d+)u", header).group(1))
minor = int(re.search(r"CE_API_VERSION_MINOR (\d+)u", header).group(1))
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
kernel32.LoadLibraryW.restype = ctypes.c_void_p
kernel32.FreeLibrary.argtypes = [ctypes.c_void_p]
module = kernel32.LoadLibraryW(sys.argv[1])
if not module:
    sys.exit(f"ghostframe_core.dll does not load (error {ctypes.get_last_error()})")
dll = ctypes.WinDLL(sys.argv[1], handle=module)
dll.ce_api_version.restype = ctypes.c_uint32
dll.ce_version_string.restype = ctypes.c_char_p
version = dll.ce_api_version()
if version != (major << 16 | minor) or not dll.ce_version_string():
    sys.exit(f"ghostframe_core.dll reports API version {version:#x}, the header declares {major}.{minor}")
# The first-run config template (IDR_DEFAULT_CONFIG 104, RT_RCDATA 10): a runtime in a client's process creates
# config.ini from the DLL's own copy.
kernel32.FindResourceW.restype = ctypes.c_void_p
kernel32.FindResourceW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
if not kernel32.FindResourceW(module, ctypes.c_void_p(104), ctypes.c_void_p(10)):
    sys.exit("ghostframe_core.dll does not embed the default config template")
if not kernel32.FreeLibrary(module):
    sys.exit("ghostframe_core.dll does not unload")
"""


def compile_ghostframe_dll(env, clang_exe, cflags, ffmpeg_cflags, link_flags, common_objs) -> str:
    """Build ghostframe_core.dll plus its SDK files (headers, .def, import libraries) under BIN_DIR/sdk; returns the
    clang/MinGW import library GhostFrame.exe links.

    `link_flags` are the product executable's library and LTO/sanitizer flags, so the runtime links
    against exactly what it links against inside GhostFrame.exe.
    """
    log("Compiling ghostframe_core.dll x64...")
    object_root = os.path.join(OBJ_DIR, "ghostframe_x64")
    runtime_pairs = [(source, ghostframe_object(object_root, source)) for source in module_sources("runtime")]
    # The product's only compile of runtime/ (the executable reaches the runtime through this DLL), so these are the
    # compile_commands.json entries clangd and clang-tidy read for it.
    parallel_compile(env, clang_exe, cflags + ffmpeg_cflags + ["-DCE_BUILDING_LIBRARY"], runtime_pairs)
    product_root = os.path.join(OBJ_DIR, "x64")
    role_host_objs = [
        ghostframe_object(product_root, os.path.join(PROJECT_ROOT, source)) for source in GHOSTFRAME_ROLE_HOST_SOURCES
    ]

    sdk_lib_dir = os.path.join(BIN_DIR, "sdk", "lib")
    os.makedirs(sdk_lib_dir, exist_ok=True)
    dll = os.path.join(BIN_DIR, "ghostframe_core.dll")
    linked_dll = os.path.join(object_root, "ghostframe_core.dll")
    temp_implib = os.path.join(object_root, "libghostframe_core.dll.a")
    ldflags: List[str] = ["-shared", "-static", "-static-libgcc", "-static-libstdc++"]
    ldflags.extend(LD_OPT_FLAGS)
    ldflags.extend(get_x64_linker_flags(clang_exe))
    # The .def is the export list; nothing else may be exported automatically.
    ldflags.extend(["-Wl,--exclude-all-symbols", f"-Wl,--out-implib,{temp_implib}"])
    ldflags.extend(link_flags)
    # -mwindows adds GDI for the executable; the desktop overlay's GDI calls need it named here.
    ldflags.append("-lgdi32")
    # Named for the placed DLL: the image's debug record carries the bare PDB name.
    append_windows_pdb_linker_flag(ldflags, dll)
    # The first-run config template: config.cpp loads it from the package binary, so the DLL embeds it too.
    resource_obj = os.path.join(object_root, "ghostframe.res.o").replace("\\", "/")
    resource_dir = os.path.dirname(GHOSTFRAME_DEF_FILE)
    run_command([get_windres_exe("x64"), os.path.join(resource_dir, "ghostframe_core.rc"), "-o", resource_obj], env=env,
                cwd=resource_dir)
    log("Linking ghostframe_core.dll x64...")
    objects = [obj for _, obj in runtime_pairs] + role_host_objs + common_objs + [resource_obj]
    command = [clang_exe] + objects + [GHOSTFRAME_DEF_FILE] + ldflags + ["-o", linked_dll]
    required = [linked_dll, temp_implib] + ([pdb_path_for_binary(dll)] if IS_WINDOWS else [])
    run_cached_link(
        command,
        env,
        linked_dll,
        required_outputs=required,
        execute_command=prepare_command_with_response_file(command, os.path.join(object_root, "ghostframe_link.rsp")),
    )

    # The header is the ABI: a missing export fails GetProcAddress at the client, an extra one widens it.
    run_command(
        [
            sys.executable,
            os.path.join(PROJECT_ROOT, "tools", "check_ghostframe_exports.py"),
            "--def",
            GHOSTFRAME_DEF_FILE,
            "--dll",
            linked_dll,
            "--tool",
            get_llvm_readobj_exe(),
        ],
        env=env,
        cwd=PROJECT_ROOT,
    )
    # Loadable with only its import closure, reports the header's API version and unloads again.
    if IS_WINDOWS:
        header = os.path.join(PROJECT_ROOT, "include", "ghostframe", "ghostframe.h")
        run_command([sys.executable, "-I", "-c", GHOSTFRAME_LOAD_CHECK, linked_dll, header], env=env)
    if not safe_copy_file(linked_dll, dll):
        log("ERROR: Failed to place ghostframe_core.dll (destination may be locked)")
        sys.exit(1)
    record_verification_artifact("ghostframe_dll", dll)

    # SDK: the shipped headers, the export list and import libraries for clang/MinGW and MSVC linkers.
    sdk_include_dir = os.path.join(BIN_DIR, "sdk", "include", "ghostframe")
    os.makedirs(sdk_include_dir, exist_ok=True)
    for header in GHOSTFRAME_SDK_HEADERS:
        source = os.path.join(PROJECT_ROOT, "include", "ghostframe", header)
        if not safe_copy_file(source, os.path.join(sdk_include_dir, header)):
            raise RuntimeError(f"Cannot stage SDK header {header}")
    if not safe_copy_file(os.path.join(PROJECT_ROOT, "sdk", "README.md"), os.path.join(BIN_DIR, "sdk", "README.md")):
        raise RuntimeError("Cannot stage the SDK readme")
    if not safe_copy_file(GHOSTFRAME_DEF_FILE, os.path.join(sdk_lib_dir, "ghostframe_core.def")):
        raise RuntimeError("Cannot stage ghostframe_core.def")
    if not safe_copy_file(temp_implib, os.path.join(sdk_lib_dir, "libghostframe_core.dll.a")):
        raise RuntimeError("Cannot stage libghostframe_core.dll.a")
    run_command(
        [
            get_llvm_dlltool_exe(),
            "-m",
            "i386:x86-64",
            "-d",
            GHOSTFRAME_DEF_FILE,
            "-D",
            "ghostframe_core.dll",
            "-l",
            os.path.join(sdk_lib_dir, "ghostframe_core.lib"),
        ],
        env=env,
    )
    stage_cmake_package(os.path.join(BIN_DIR, "sdk"))
    build_headless_sample(env, clang_exe, os.path.join(BIN_DIR, "sdk"))
    log("Built ghostframe_core.dll and its SDK files (headers, ghostframe_core.def, import libraries, CMake package, sample)")
    return temp_implib


# GhostFrameConfigVersion.cmake: generated from the header so the package version cannot drift from CE_API_VERSION.
# Same major and an equal or older requested minor are compatible; x64 only.
GHOSTFRAME_CMAKE_VERSION_TEMPLATE = """# Generated by the GhostFrame build from include/ghostframe/ghostframe.h (CE_API_VERSION).
set(PACKAGE_VERSION "{major}.{minor}")
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(PACKAGE_VERSION_UNSUITABLE TRUE)
elseif(PACKAGE_FIND_VERSION_MAJOR AND NOT PACKAGE_FIND_VERSION_MAJOR EQUAL {major})
    set(PACKAGE_VERSION_COMPATIBLE FALSE)
elseif(PACKAGE_FIND_VERSION VERSION_GREATER PACKAGE_VERSION)
    set(PACKAGE_VERSION_COMPATIBLE FALSE)
else()
    set(PACKAGE_VERSION_COMPATIBLE TRUE)
    if(PACKAGE_FIND_VERSION VERSION_EQUAL PACKAGE_VERSION)
        set(PACKAGE_VERSION_EXACT TRUE)
    endif()
endif()
"""


def ghostframe_api_version(header_text: str) -> tuple:
    major = re.search(r"#define CE_API_VERSION_MAJOR (\d+)u", header_text)
    minor = re.search(r"#define CE_API_VERSION_MINOR (\d+)u", header_text)
    if not major or not minor:
        raise RuntimeError("ghostframe.h declares no CE_API_VERSION_MAJOR/MINOR")
    return int(major.group(1)), int(minor.group(1))


def stage_cmake_package(sdk_root) -> None:
    """Stage sdk/lib/cmake/ghostframe: the package config and its version file (from the header)."""
    package_dir = os.path.join(sdk_root, "lib", "cmake", "ghostframe")
    os.makedirs(package_dir, exist_ok=True)
    if not safe_copy_file(os.path.join(PROJECT_ROOT, "sdk", "cmake", "GhostFrameConfig.cmake"),
                          os.path.join(package_dir, "GhostFrameConfig.cmake")):
        raise RuntimeError("Cannot stage GhostFrameConfig.cmake")
    with open(os.path.join(PROJECT_ROOT, "include", "ghostframe", "ghostframe.h"), encoding="utf-8") as header:
        major, minor = ghostframe_api_version(header.read())
    with open(os.path.join(package_dir, "GhostFrameConfigVersion.cmake"), "w", encoding="utf-8", newline="\n") as out:
        out.write(GHOSTFRAME_CMAKE_VERSION_TEMPLATE.format(major=major, minor=minor))


def is_frontend_source(source: str) -> bool:
    return os.path.relpath(source, PROJECT_ROOT).replace("\\", "/").startswith("frontend/")


# What a frontend object may not reach (M7 acceptance): the logging and the internals of the role host image, which
# in controller mode stay uninitialized because the app talks to the runtime in ghostframe_core.dll only.
FRONTEND_FORBIDDEN_SYMBOLS = ("Log_", "ce::engine::", "ce::runtime::", "ce::capi::")


def verify_frontend_uses_only_the_c_api(frontend_objs) -> None:
    """Fail when a frontend object references the image's logging or runtime internals instead of the C API."""
    if not frontend_objs:
        raise RuntimeError("No frontend objects to check")
    nm = os.path.join(os.path.dirname(get_llvm_readobj_exe()), "llvm-nm.exe" if IS_WINDOWS else "llvm-nm")
    offenders = []
    for obj in frontend_objs:
        result = subprocess.run([nm, "--undefined-only", "-C", "-j", obj], capture_output=True, text=True)
        if result.returncode != 0:
            raise RuntimeError(f"llvm-nm failed on {obj}: {result.stderr.strip()[:200]}")
        for symbol in result.stdout.splitlines():
            if any(symbol.startswith(prefix) for prefix in FRONTEND_FORBIDDEN_SYMBOLS):
                offenders.append(f"{os.path.relpath(obj, OBJ_DIR)}: {symbol}")
    if offenders:
        raise RuntimeError("frontend objects reach past the C API:\n  " + "\n  ".join(offenders[:20]))
    log(f"Frontend objects reference only the C API ({len(frontend_objs)} objects checked)")


def build_headless_sample(env, clang_exe, sdk_root) -> None:
    """Stage samples/headless into the SDK and build it as a client would: CMake, find_package(ghostframe) (M8).

    Only the staged SDK is visible to this build (CMAKE_PREFIX_PATH): a declaration a client needs that the
    shipped headers lack, an export the import library misses, or a broken package config fails here. The
    executable stays in the build tree (build/samples); it is not shipped.
    """
    staged_dir = os.path.join(sdk_root, "samples", "headless")
    os.makedirs(staged_dir, exist_ok=True)
    for name in ("main.c", "CMakeLists.txt"):
        if not safe_copy_file(os.path.join(PROJECT_ROOT, "samples", "headless", name), os.path.join(staged_dir, name)):
            raise RuntimeError(f"Cannot stage the headless sample's {name}")
    if not IS_WINDOWS:
        log("Skipping the headless sample build on a non-Windows host")
        return
    tools_dir = os.path.dirname(clang_exe)
    build_dir = os.path.join(BUILD_DIR, "samples", "headless-cmake")
    output_dir = os.path.join(BUILD_DIR, "samples")
    if os.path.isdir(build_dir) and not safe_remove_tree(build_dir):
        raise RuntimeError("Cannot clear the headless sample build directory")
    os.makedirs(build_dir, exist_ok=True)
    run_command(
        [
            os.path.join(tools_dir, "cmake.exe"),
            "-S",
            staged_dir,
            "-B",
            build_dir,
            "-G",
            "Ninja",
            f"-DCMAKE_MAKE_PROGRAM={os.path.join(tools_dir, 'ninja.exe')}",
            f"-DCMAKE_C_COMPILER={os.path.join(tools_dir, 'clang.exe')}",
            "-DCMAKE_C_FLAGS=-Werror",
            "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_PREFIX_PATH={sdk_root}",
            f"-DCMAKE_RUNTIME_OUTPUT_DIRECTORY={output_dir}",
        ],
        env=env,
        cwd=build_dir,
    )
    run_command([os.path.join(tools_dir, "cmake.exe"), "--build", build_dir], env=env, cwd=build_dir)
    output = os.path.join(output_dir, "headless.exe")
    if not os.path.isfile(output):
        raise RuntimeError("The headless sample's CMake build produced no headless.exe")
    record_verification_artifact("ghostframe_headless_sample", output)
