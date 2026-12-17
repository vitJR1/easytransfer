cmake_minimum_required(VERSION 3.20)
project(easytransfer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: a single .exe with no VC++ redistributable dependency.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)
set(COMMON_DEFS UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
set(COMMON_OPTS /utf-8 /W3 /permissive- /EHsc)

# --- core: network, protocol, transfers (no UI) -------------------------------
add_library(etcore STATIC
    src/core/util.cpp
    src/core/settings_store.cpp
    src/net/socket.cpp
    src/net/protocol.cpp
    src/net/netinfo.cpp
    src/net/discovery.cpp
    src/transfer/model.cpp
    src/transfer/paths.cpp
    src/transfer/sender.cpp
    src/transfer/receiver.cpp
    src/transfer/service.cpp
)
target_include_directories(etcore PUBLIC src)
target_compile_definitions(etcore PUBLIC ${COMMON_DEFS})
target_compile_options(etcore PRIVATE ${COMMON_OPTS})
target_link_libraries(etcore PUBLIC ws2_32 iphlpapi shell32 ole32)

# --- application ---------------------------------------------------------------
add_executable(easytransfer WIN32
    src/app/main.cpp
    src/ui/ui.cpp
    src/ui/ui_window.cpp
    src/ui/ui_theme.cpp
    src/ui/page_devices.cpp
    src/ui/page_transfers.cpp
    src/ui/page_settings.cpp
    src/ui/popups.cpp
    src/ui/shell.cpp
    assets/easytransfer.rc
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_impl_win32.cpp
    ${IMGUI_DIR}/imgui_impl_dx11.cpp
)
target_include_directories(easytransfer PRIVATE src ${IMGUI_DIR})
target_compile_definitions(easytransfer PRIVATE IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS)
target_compile_options(easytransfer PRIVATE ${COMMON_OPTS})
target_link_libraries(easytransfer PRIVATE etcore d3d11 d3dcompiler dxgi dwmapi)
target_link_options(easytransfer PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>)

# --- tests ---------------------------------------------------------------------
add_executable(easytransfer_tests
    tests/test_main.cpp
    tests/test_paths.cpp
    tests/test_protocol.cpp
    tests/test_transfer.cpp
)
target_compile_options(easytransfer_tests PRIVATE ${COMMON_OPTS})
target_link_libraries(easytransfer_tests PRIVATE etcore)
