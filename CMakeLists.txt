cmake_minimum_required(VERSION 3.20)
project(NyxESP CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

file(GLOB_RECURSE SOURCES "${CMAKE_SOURCE_DIR}/*.cpp")
message(STATUS "Sources: ${SOURCES}")

add_executable(NyxESP WIN32 ${SOURCES})
target_link_libraries(NyxESP PRIVATE user32 gdi32 advapi32)
target_compile_options(NyxESP PRIVATE $<$<CONFIG:Release>:/O2 /MT>)
