cmake_minimum_required(VERSION 3.20)
project(LyricBar VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MINGW)
    add_compile_options(-Wall -Wextra -Wno-unused-parameter -finput-charset=UTF-8 -fexec-charset=UTF-8)
    set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
    add_link_options(-static-libgcc -static-libstdc++)
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_link_options(-s)
    endif()
endif()

add_compile_definitions(
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)

# Core library (parsers, util, providers, SMTC) so tests can link cleanly
add_library(lyricbar_core STATIC
    src/util/text.cpp
    src/util/json.cpp
    src/util/config.cpp
    src/lyrics/parser.cpp
    src/providers/http_client.cpp
    src/providers/lyrics_fetcher.cpp
    src/media/smtc_client.cpp
    src/media/spotify_api.cpp
)

target_include_directories(lyricbar_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(lyricbar_core PUBLIC
    winhttp
    ole32
    oleaut32
    runtimeobject
    shlwapi
    shell32
    bcrypt
)

# Main GUI executable
add_executable(LyricBar WIN32
    src/main.cpp
    src/app.cpp
    src/ui/renderer.cpp
    src/ui/taskbar_window.cpp
    src/ui/tray_icon.cpp
    src/resource.rc
)

if(MINGW)
    target_link_options(LyricBar PRIVATE -municode)
endif()

target_link_libraries(LyricBar PRIVATE
    lyricbar_core
    d2d1
    dwrite
    windowscodecs
    dwmapi
    gdi32
    user32
    comctl32
    advapi32
    -Wl,-Bstatic
    winpthread
    -Wl,-Bdynamic
)

# Unit tests
enable_testing()
add_executable(lyricbar_tests
    tests/test_lyrics.cpp
)
target_link_libraries(lyricbar_tests PRIVATE lyricbar_core)
add_test(NAME LyricBarUnitTests COMMAND lyricbar_tests)
