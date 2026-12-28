# The game's program on the Vita (transformers/CMakeLists.txt includes this): an executable of the lean code, this folder's
# sources and the function table as a table (android/function_table.py).
add_executable(TransformersRecomp)
file(GLOB _tf_vita_sources CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/vita/*.cpp" "${CMAKE_SOURCE_DIR}/vita/*.S")
set_source_files_properties(${_tf_vita_sources} "${CMAKE_SOURCE_DIR}/android/glfw_none.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_sources(TransformersRecomp PRIVATE ${_tf_vita_sources} "${CMAKE_SOURCE_DIR}/android/glfw_none.cpp")
FetchContent_GetProperties(raylib SOURCE_DIR _tf_raylib_dir) # (the runtime's CMakeLists.txt has it)
target_include_directories(TransformersRecomp PRIVATE "${_tf_raylib_dir}/src/external/glfw/include")
target_link_libraries(TransformersRecomp PRIVATE SDL3::SDL3-static)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(_tf_function_table "${CMAKE_CURRENT_BINARY_DIR}/register_functions_table.cpp")
add_custom_command(OUTPUT "${_tf_function_table}"
    COMMAND Python3::Interpreter "${CMAKE_SOURCE_DIR}/android/function_table.py" "${TF_REGISTER_FUNCTIONS}" "${_tf_function_table}"
    DEPENDS "${TF_REGISTER_FUNCTIONS}" "${CMAKE_SOURCE_DIR}/android/function_table.py" VERBATIM)
set(TF_REGISTER_FUNCTIONS "${_tf_function_table}")
# (--pic-veneer: the program is larger than a call reaches, and the linker's own long jumps must hold wherever the console
# loads it. The C library's: vita_main.cpp's own way in, its threads' stacks, its current folder.)
# (-u: the main thread's stack size, which only vita-elf-create reads, by its name: --gc-sections would drop it)
target_link_options(TransformersRecomp PRIVATE -Wl,-u,sceUserMainThreadStackSize -Wl,-u,_newlib_heap_size_user -Wl,--gc-sections -Wl,--pic-veneer -Wl,--wrap=main -Wl,--wrap=pthread_create -Wl,--wrap=getcwd
    "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/TransformersRecomp.map"
    # (the runtime is optimised as one at the link, with several processes: build_vpk.py names their make)
    -flto=8 -fno-strict-aliasing -fsigned-char -ffp-contract=off)
target_link_libraries(TransformersRecomp PRIVATE SceKernelModulemgr_stub SceSysmem_stub SceProcessmgr_stub SceLibKernel_stub
    SceAudio_stub SceCtrl_stub SceDisplay_stub ScePower_stub SceIofilemgr_stub
    # (whole: the C++ library only knows its functions by weak names, which take nothing out of an archive - it then says the
    # program has no threads)
    -Wl,--whole-archive pthread -Wl,--no-whole-archive)
