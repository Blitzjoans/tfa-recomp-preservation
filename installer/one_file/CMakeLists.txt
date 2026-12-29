# one_file.exe: what unpacks and opens the setup (one_file.cpp). It needs nothing installed.
#     cmake -S installer/one_file -B out/one_file && cmake --build out/one_file --config Release
cmake_minimum_required(VERSION 3.20)
cmake_policy(SET CMP0091 NEW)
project(tf_one_file LANGUAGES CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# (the number in EDITION, in the file's own details)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../../EDITION" TF_EDITION LIMIT_COUNT 1)
string(REPLACE "." "," TF_EDITION_NUMBERS "${TF_EDITION}")
configure_file(one_file.rc.in one_file.rc @ONLY)

add_executable(one_file WIN32 one_file.cpp "${CMAKE_CURRENT_BINARY_DIR}/one_file.rc" one_file.manifest)
target_compile_definitions(one_file PRIVATE UNICODE _UNICODE)
target_compile_options(one_file PRIVATE /utf-8 /W4 /EHsc /O2)
target_link_libraries(one_file PRIVATE user32 gdi32 shell32)
target_link_options(one_file PRIVATE /MANIFESTUAC:level='asInvoker' /Brepro)
