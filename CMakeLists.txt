# Clouds.asi: a 32-bit Windows DLL (MSVC or clang-cl, x86).
cmake_minimum_required(VERSION 3.20)
project(Clouds CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")  # the C runtime in the plugin: no DLLs needed
add_library(Clouds SHARED src/main.cpp)
set_target_properties(Clouds PROPERTIES SUFFIX ".asi")
target_compile_options(Clouds PRIVATE /O2 /GS- /W3)
