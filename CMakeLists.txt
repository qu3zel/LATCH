cmake_minimum_required(VERSION 3.16)
project(LATCH LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(LATCH_SOURCES
  src/main.cpp
  src/core/json.cpp
  src/core/lock_scanner.cpp
  src/core/unlock_actions.cpp
  src/core/selftest.cpp
  src/ui/d2d_renderer.cpp
  src/ui/themed_dialogs.cpp
  src/ui/main_window.cpp
)
if(MSVC)
  list(APPEND LATCH_SOURCES res/app.rc)
else()
  list(APPEND LATCH_SOURCES res/icon.rc)
endif()

add_executable(LATCH WIN32 ${LATCH_SOURCES})
target_compile_definitions(LATCH PRIVATE UNICODE _UNICODE)
target_link_libraries(LATCH PRIVATE
  d2d1 dwrite dwmapi windowscodecs ole32 oleaut32 shell32 shlwapi uuid user32 gdi32 advapi32 rstrtmgr psapi)

if(MSVC)
  target_compile_options(LATCH PRIVATE /utf-8 /W3 /EHsc)
  set_property(TARGET LATCH PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_options(LATCH PRIVATE /MANIFEST:NO)
else()
  target_compile_options(LATCH PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
  target_link_options(LATCH PRIVATE -municode -static -s)
endif()
