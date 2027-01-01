cmake_minimum_required(VERSION 3.21)

project(NCM_OUI VERSION 0.2.0 LANGUAGES C CXX)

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

# ---------------- core（纯 C11 静态库） ----------------
add_library(ncm_oui_core STATIC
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
set_property(TARGET ncm_oui_core PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_include_directories(ncm_oui_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ncm_oui_core PUBLIC winhttp shell32)
target_compile_definitions(ncm_oui_core PRIVATE NCM_CURRENT_VERSION="${PROJECT_VERSION}")

# ---------------- 测试 ----------------
add_executable(ncm_core_tests tests/core/test_main.c)
target_link_libraries(ncm_core_tests PRIVATE ncm_oui_core)
add_test(NAME core_tests COMMAND ncm_core_tests)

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
