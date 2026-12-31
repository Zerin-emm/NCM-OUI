cmake_minimum_required(VERSION 3.21)

project(NCM_OUI VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    # 静态 CRT、无 RTTI、无 C++ 异常（Direct2D/DirectWrite 头文件仍要求 C++ 编译）
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/W4 /utf-8)
    add_compile_definitions(UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

# Phase 0：Win32 + Direct2D/DirectWrite 自绘空窗 PoC（体积 / 内存 / 启动基线）
add_executable(win32_d2d_poc WIN32 poc/win32_d2d_poc.cpp)
target_compile_options(win32_d2d_poc PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR- /EHs-c->)
target_link_libraries(win32_d2d_poc PRIVATE d2d1 dwrite user32 gdi32 psapi shell32)
set_property(TARGET win32_d2d_poc PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
target_link_options(win32_d2d_poc PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF /LTCG>)
