cmake_minimum_required(VERSION 3.16)
project(RestoRaider VERSION 1.0.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()

# Core tests build and run on any OS.
add_executable(test_core tests/test_core.cpp)
add_test(NAME core COMMAND test_core)

if(WIN32)
  add_executable(RestoRaider WIN32 win/main.cpp res/RestoRaider.rc)
  set_source_files_properties(res/RestoRaider.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/res/RestoRaider.ico;${CMAKE_SOURCE_DIR}/res/RestoRaider.manifest;${CMAKE_SOURCE_DIR}/res/resource.h")
  target_include_directories(RestoRaider PRIVATE res)
  target_link_libraries(RestoRaider PRIVATE user32 gdi32 comctl32 shell32 advapi32)
  if(MSVC)
    set_property(TARGET RestoRaider test_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")  # static CRT: no redistributable needed
    target_compile_options(RestoRaider PRIVATE /W4 /permissive-)
    target_compile_options(test_core PRIVATE /W4)
    # RestoRaider.rc embeds the app manifest; do not generate a second one.
    target_link_options(RestoRaider PRIVATE /MANIFEST:NO)
  endif()
endif()
