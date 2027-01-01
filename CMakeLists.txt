cmake_minimum_required(VERSION 3.21)

project(NCM_OUI VERSION 0.2.2 LANGUAGES C CXX)

if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    # 静态 CRT、无 RTTI、无 C++ 异常
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/W4 /utf-8)
    add_compile_definitions(UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

enable_testing()

set(NCM_CORE_SOURCES
    core/util/ncm_util.c
    core/json/ncm_json.c
    core/crypto/ncm_crypto.c
    core/ncm/ncm.c
    core/tag/ncm_tag.c
    core/plan/ncm_plan.c
    core/net/ncm_http.c
    core/lyrics/ncm_lyrics.c
    core/cover/ncm_cover.c
    core/probe/ncm_probe.c
    core/update/ncm_update.c
    core/convert/ncm_convert.c
    core/convert/ncm_session.c
)

# ---------------- core（纯 C11 静态库） ----------------
add_library(ncm_oui_core STATIC ${NCM_CORE_SOURCES})
set_property(TARGET ncm_oui_core PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_include_directories(ncm_oui_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ncm_oui_core PUBLIC winhttp shell32)
target_compile_definitions(ncm_oui_core PRIVATE NCM_CURRENT_VERSION="${PROJECT_VERSION}")

# ---------------- DLL（NCM-OUI-Core.dll，导出公开 C API） ----------------
add_library(ncm_oui_core_dll SHARED ${NCM_CORE_SOURCES})
set_target_properties(ncm_oui_core_dll PROPERTIES OUTPUT_NAME "NCM-OUI-Core")
set_property(TARGET ncm_oui_core_dll PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_include_directories(ncm_oui_core_dll PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ncm_oui_core_dll PRIVATE winhttp shell32)
target_compile_definitions(ncm_oui_core_dll PRIVATE NCM_OUI_BUILD_DLL NCM_CURRENT_VERSION="${PROJECT_VERSION}")
target_link_options(ncm_oui_core_dll PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF /LTCG>)

# ---------------- CLI（NCM-OUI-CLI.exe，静态链接 core） ----------------
add_executable(ncm_oui_cli cli/main.c)
set_target_properties(ncm_oui_cli PROPERTIES OUTPUT_NAME "NCM-OUI-CLI")
set_property(TARGET ncm_oui_cli PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_link_libraries(ncm_oui_cli PRIVATE ncm_oui_core advapi32)
target_link_options(ncm_oui_cli PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF /LTCG>)

# ---------------- GUI（NCM-OUI.exe，C++17 Win32 + Direct2D 自绘） ----------------
add_executable(ncm_oui_gui WIN32
    gui/main.cpp
    gui/app.cpp
    gui/app_draw.cpp
    gui/config.cpp
    gui/ui.cpp
    gui/app.rc
)
set_target_properties(ncm_oui_gui PROPERTIES OUTPUT_NAME "NCM-OUI")
target_compile_definitions(ncm_oui_gui PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 NCM_CURRENT_VERSION="${PROJECT_VERSION}")
target_compile_options(ncm_oui_gui PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR- /EHs-c->)
set_property(TARGET ncm_oui_gui PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_link_libraries(ncm_oui_gui PRIVATE ncm_oui_core d2d1 dwrite user32 gdi32 shell32 ole32 advapi32 psapi imm32 dwmapi)
target_link_options(ncm_oui_gui PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF /LTCG>)

# ---------------- 测试 ----------------
add_executable(ncm_core_tests tests/core/test_main.c)
target_link_libraries(ncm_core_tests PRIVATE ncm_oui_core)
add_test(NAME core_tests COMMAND ncm_core_tests)

add_executable(dll_demo tests/dll-demo.c)
target_include_directories(dll_demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(dll_demo PRIVATE ncm_oui_core_dll)
add_test(NAME dll_demo COMMAND dll_demo WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# 对拍辅助工具（非产品 CLI，仅用于 tests/compare.ps1）
add_executable(ncm_fixture_runner tests/fixture_runner.c)
target_link_libraries(ncm_fixture_runner PRIVATE ncm_oui_core)

# 合成测试样本打包工具（非产品工具，仅用于生成 FLAC/WAV 等离线样本）
add_executable(ncm_fixture_pack tests/fixture_pack.c)
target_link_libraries(ncm_fixture_pack PRIVATE ncm_oui_core)

# ---------------- Phase 0 PoC ----------------
add_executable(win32_d2d_poc WIN32 poc/win32_d2d_poc.cpp)
target_compile_options(win32_d2d_poc PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR->)
target_link_libraries(win32_d2d_poc PRIVATE d2d1 dwrite user32 gdi32 psapi shell32)
set_property(TARGET win32_d2d_poc PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_link_options(win32_d2d_poc PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF /LTCG>)
