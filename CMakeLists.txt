cmake_minimum_required(VERSION 3.20)

project(nesemu VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

function(nes_set_msvc_options target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4
            /WX
            /permissive-
            /utf-8
            /EHsc
            /MP
        )
        target_compile_definitions(${target_name} PRIVATE
            UNICODE
            _UNICODE
            _CRT_SECURE_NO_WARNINGS
        )
    endif()
endfunction()

# ---------------------------------------------------------------------------
# nescore: platform-independent emulator core (STL + stdint only, no Win32).
# ---------------------------------------------------------------------------
add_library(nescore STATIC
    src/core/cpu.cpp
    src/core/ppu.cpp
    src/core/cartridge.cpp
    src/core/bus.cpp
    src/core/nes.cpp
    src/core/demo_rom.cpp
)

target_include_directories(nescore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

nes_set_msvc_options(nescore)

# ---------------------------------------------------------------------------
# nes_tests: console test runner (core only, no GUI libraries).
# ---------------------------------------------------------------------------
add_executable(nes_tests
    tests/main.cpp
    tests/test_cpu.cpp
    tests/test_ppu.cpp
    tests/test_rom.cpp
)

target_link_libraries(nes_tests PRIVATE nescore)
nes_set_msvc_options(nes_tests)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME nes_tests COMMAND nes_tests)
endif()

# ---------------------------------------------------------------------------
# nesemu: Win32 GUI executable (only on Windows hosts).
# ---------------------------------------------------------------------------
if(WIN32)
    add_executable(nesemu WIN32
        src/platform/main.cpp
        src/platform/win32_window.cpp
    )

    target_link_libraries(nesemu PRIVATE
        nescore
        user32
        gdi32
        comdlg32
        shell32
    )

    nes_set_msvc_options(nesemu)
    target_compile_definitions(nesemu PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0A00
    )

    set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT nesemu)
endif()
