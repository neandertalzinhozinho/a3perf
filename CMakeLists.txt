cmake_minimum_required(VERSION 3.20)
project(a3perf VERSION 0.9.29 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Localized MSVC can report zero Ninja include dependencies.
# Keep all translation units sharing the scheduler layout in sync.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    set_property(SOURCE src/dll/plugin_entry.cpp src/dll/dynsim_runtime.cpp
                 src/dll/culling_runtime.cpp tests/test_phase6_dynsim_autovd.cpp
                 APPEND PROPERTY OBJECT_DEPENDS
                 "${CMAKE_CURRENT_SOURCE_DIR}/src/common/include/a3perf/owner_evaluation.hpp")
    set_property(SOURCE src/common/src/usens_schedule.cpp src/dll/rv4_engine_hooks.cpp
                 tests/test_rv4_hooks.cpp APPEND PROPERTY OBJECT_DEPENDS
                 "${CMAKE_CURRENT_SOURCE_DIR}/src/common/include/a3perf/usens_schedule.hpp")
    set_property(SOURCE src/dll/rv4_engine_hooks.cpp tests/test_rv4_hooks.cpp
                 APPEND PROPERTY OBJECT_DEPENDS
                 "${CMAKE_CURRENT_SOURCE_DIR}/src/common/include/a3perf/vis_batch.hpp")
    set_property(SOURCE src/dll/rv4_engine_hooks.cpp tests/test_main_thread_profiler.cpp
                 APPEND PROPERTY OBJECT_DEPENDS
                 "${CMAKE_CURRENT_SOURCE_DIR}/src/common/include/a3perf/present_wait_timer.hpp")
endif()

# Match Intercept static CRT (/MT in Release, /MTd in Debug) so DLL/EXE have zero VC++ redist dependency
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Fonte Ãºnica de versÃ£o: project(VERSION) -> header gerado + VERSIONINFO (.rc) de exe/dll.
set(A3PERF_VERSION ${PROJECT_VERSION})
set(A3PERF_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set(A3PERF_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set(A3PERF_VERSION_PATCH ${PROJECT_VERSION_PATCH})
configure_file(
    "${CMAKE_SOURCE_DIR}/src/common/include/a3perf/version.hpp.in"
    "${CMAKE_BINARY_DIR}/generated/a3perf/version.hpp" @ONLY)
configure_file(
    "${CMAKE_SOURCE_DIR}/src/launcher/a3perf_launcher.rc.in"
    "${CMAKE_BINARY_DIR}/generated/a3perf_launcher.rc" @ONLY)
configure_file(
    "${CMAKE_SOURCE_DIR}/src/dll/a3perf_x64.rc.in"
    "${CMAKE_BINARY_DIR}/generated/a3perf_x64.rc" @ONLY)

if(MSVC)
    add_compile_options(/W4 /MP /EHsc /permissive- /utf-8)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

# ---------------------------------------------------------------------------
# Third-party paths
# ---------------------------------------------------------------------------
set(THIRD_PARTY_DIR "${CMAKE_SOURCE_DIR}/third_party")
set(INTERCEPT_ROOT  "${THIRD_PARTY_DIR}/intercept")
set(INTERCEPT_LIB   "${INTERCEPT_ROOT}/build/win64/intercept_client/intercept_client.lib")
set(IMGUI_DIR       "${THIRD_PARTY_DIR}/imgui")
set(MINHOOK_DIR     "${THIRD_PARTY_DIR}/minhook")
set(JSON_DIR        "${THIRD_PARTY_DIR}/json")

# ---------------------------------------------------------------------------
# Third-party static libraries: Dear ImGui (DX11 + Win32) & MinHook (x64)
# ---------------------------------------------------------------------------
add_library(imgui_dx11 STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_win32.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_dx11.cpp"
)
target_include_directories(imgui_dx11 PUBLIC
    "${IMGUI_DIR}"
    "${IMGUI_DIR}/backends"
)
if(MSVC)
    target_compile_options(imgui_dx11 PRIVATE /W0)
endif()

add_library(minhook STATIC
    "${MINHOOK_DIR}/src/buffer.c"
    "${MINHOOK_DIR}/src/hook.c"
    "${MINHOOK_DIR}/src/trampoline.c"
    "${MINHOOK_DIR}/src/hde/hde64.c"
)
target_include_directories(minhook PUBLIC "${MINHOOK_DIR}/include")
target_include_directories(minhook PRIVATE "${MINHOOK_DIR}/src" "${MINHOOK_DIR}/src/hde")
if(MSVC)
    target_compile_options(minhook PRIVATE /W0)
endif()

# ---------------------------------------------------------------------------
# a3perf_common (static library shared by DLL, Launcher, and Tests)
# ---------------------------------------------------------------------------
add_library(a3perf_common STATIC
    src/common/src/logger.cpp
    src/common/src/cpu_telemetry.cpp
    src/common/src/cpu_topology.cpp
    src/common/src/config.cpp
    src/common/src/ipc.cpp
    src/common/src/job_system.cpp
    src/common/src/hc_balancer.cpp
    src/common/src/process_manager.cpp
    src/common/src/culling_engine.cpp
    src/common/src/dyn_sim_engine.cpp
    src/common/src/spatial_offload.cpp
    src/common/src/injector.cpp
    src/common/src/main_thread_profiler.cpp
    src/common/src/rv4_controller.cpp
    src/common/src/usens_schedule.cpp
)
target_include_directories(a3perf_common PUBLIC
    "${CMAKE_SOURCE_DIR}/src/common/include"
    "${CMAKE_BINARY_DIR}/generated"
    "${JSON_DIR}/include"
)
target_link_libraries(a3perf_common PUBLIC
    ntdll
)

# ---------------------------------------------------------------------------
# a3perf_x64.dll (Intercept plugin + DX11 ImGui Overlay)
# ---------------------------------------------------------------------------
add_library(a3perf_x64 SHARED
    "${CMAKE_BINARY_DIR}/generated/a3perf_x64.rc"
    src/dll/dllmain.cpp
    src/dll/plugin_entry.cpp
    src/dll/dx11_hook.cpp
    src/dll/overlay_ui.cpp
    src/dll/rv4_engine_hooks.cpp
    src/dll/hc_runtime.cpp
    src/dll/culling_runtime.cpp
    src/dll/dynsim_runtime.cpp
    src/dll/sqf_offload.cpp
)
set_target_properties(a3perf_x64 PROPERTIES
    OUTPUT_NAME "a3perf_x64"
    PREFIX ""
    SUFFIX ".dll"
)
target_include_directories(a3perf_x64 PRIVATE
    "${INTERCEPT_ROOT}/src/client/headers"
    "${INTERCEPT_ROOT}/src/client/headers/shared"
    "${INTERCEPT_ROOT}/src/client/headers/client"
    "${INTERCEPT_ROOT}/src/client/headers/client/sqf"
)
target_compile_definitions(a3perf_x64 PRIVATE
    INTERCEPT_NO_THREAD_SAFETY
)
if(MSVC)
    target_compile_options(a3perf_x64 PRIVATE /external:I "${INTERCEPT_ROOT}/src/client/headers" /external:W0)
endif()
target_link_libraries(a3perf_x64 PRIVATE
    a3perf_common
    imgui_dx11
    minhook
    d3d11
    dxgi
    "${INTERCEPT_LIB}"
)

# ---------------------------------------------------------------------------
# a3perf_launcher.exe (Win32 + DX11 + Dear ImGui Companion App)
# ---------------------------------------------------------------------------
add_executable(a3perf_launcher WIN32
    "${CMAKE_BINARY_DIR}/generated/a3perf_launcher.rc"
    src/launcher/main.cpp
    src/launcher/launcher_ui.cpp
)
target_link_libraries(a3perf_launcher PRIVATE
    a3perf_common
    imgui_dx11
    d3d11
    dxgi
    shell32
)

# ---------------------------------------------------------------------------
# Automated Tests
# ---------------------------------------------------------------------------
enable_testing()

add_executable(test_phase1_telemetry tests/test_phase1_telemetry.cpp)
target_link_libraries(test_phase1_telemetry PRIVATE a3perf_common)
add_test(NAME Phase1_Telemetry COMMAND test_phase1_telemetry)

add_executable(test_phase2_jobs_ipc tests/test_phase2_jobs_ipc.cpp)
target_link_libraries(test_phase2_jobs_ipc PRIVATE a3perf_common)
add_test(NAME Phase2_Jobs_IPC COMMAND test_phase2_jobs_ipc)

add_executable(test_phase3_dx11_harness tests/test_phase3_dx11_harness.cpp)
target_link_libraries(test_phase3_dx11_harness PRIVATE a3perf_common d3d11 dxgi)
add_dependencies(test_phase3_dx11_harness a3perf_x64 a3perf_launcher)
add_test(NAME Phase3_DX11_Overlay_And_Launcher COMMAND test_phase3_dx11_harness)

add_executable(test_phase4_hc_orchestrator tests/test_phase4_hc_orchestrator.cpp)
target_link_libraries(test_phase4_hc_orchestrator PRIVATE a3perf_common)
add_test(NAME Phase4_HC_Orchestrator COMMAND test_phase4_hc_orchestrator)

add_executable(test_phase5_culling tests/test_phase5_culling.cpp)
target_link_libraries(test_phase5_culling PRIVATE a3perf_common)
add_test(NAME Phase5_Culling COMMAND test_phase5_culling)

add_executable(test_phase6_dynsim_autovd tests/test_phase6_dynsim_autovd.cpp)
target_link_libraries(test_phase6_dynsim_autovd PRIVATE a3perf_common)
add_test(NAME Phase6_DynSim_AutoVD COMMAND test_phase6_dynsim_autovd)

add_executable(test_phase7_sqf_offload tests/test_phase7_sqf_offload.cpp)
target_link_libraries(test_phase7_sqf_offload PRIVATE a3perf_common)
add_test(NAME Phase7_SQF_Offload COMMAND test_phase7_sqf_offload)

add_executable(test_injector tests/test_injector.cpp)
target_link_libraries(test_injector PRIVATE a3perf_common)
add_dependencies(test_injector a3perf_x64)
add_test(NAME Phase8_External_Injector COMMAND test_injector)

add_executable(test_main_thread_profiler tests/test_main_thread_profiler.cpp)
target_link_libraries(test_main_thread_profiler PRIVATE a3perf_common)
add_test(NAME Phase9_MainThread_Profiler COMMAND test_main_thread_profiler)

add_executable(test_rv4_hooks tests/test_rv4_hooks.cpp)
target_link_libraries(test_rv4_hooks PRIVATE a3perf_common)
add_test(NAME Phase10_RV4_Engine_Hooks COMMAND test_rv4_hooks)
