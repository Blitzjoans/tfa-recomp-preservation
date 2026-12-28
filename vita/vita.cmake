# The PS Vita build (Cortex-A9, VitaSDK's GCC), included by the top CMakeLists.txt before anything else is added.
# vita/build_vpk.py configures it with VitaSDK's toolchain file and packs the VPK; docs: vita/README.md.
#
# What it sets for every file (as android/android.cmake, whose reasons hold here too):
# - sse2neon, with x86's minimum and maximum; no fused multiply-add (the A9 has none that GCC would use, said all the
#   same); char signed; no strict aliasing; signed overflow wraps.
# - vita/include/vita_prefix.h before everything: what newlib leaves out.
# - TF_VITA_LEAN_RUNTIME: the lean code's own calls, checkpoints and memory accesses (vita/include/ps2_lean_vita.h).
# - PS2X_RAM_32MB: main RAM is the PS2's 32 MB (the PC's 256 MB do not fit), with the scratchpad behind it in one block.
include(FetchContent)
FetchContent_Declare(sse2neon
    GIT_REPOSITORY https://github.com/DLTcollab/sse2neon.git
    GIT_TAG v1.9.1
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR not-a-cmake-project)
FetchContent_MakeAvailable(sse2neon)
include_directories("${sse2neon_SOURCE_DIR}" "${CMAKE_CURRENT_LIST_DIR}/include")
add_compile_definitions(USE_SSE2NEON SSE2NEON_PRECISE_MINMAX=1 SSE2NEON_ALLOC_DEFINED PS2X_RAM_32MB=1 TF_VITA_LEAN_RUNTIME=1 _GNU_SOURCE)
add_compile_options(-mcpu=cortex-a9 -mfpu=neon -mthumb -ffp-contract=off -fsigned-char -fno-strict-aliasing -fwrapv
    -fno-stack-protector -ffunction-sections -fdata-sections -Wno-psabi
    "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include \"${CMAKE_CURRENT_LIST_DIR}/include/vita_prefix.h\">")
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE OFF)
enable_language(ASM)

# SDL3 from vitasdk's packages (its own CMake files name the system libraries it wants)
find_package(SDL3 CONFIG REQUIRED)
include("${VITASDK}/share/vita.cmake" REQUIRED)
