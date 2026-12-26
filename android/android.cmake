# The Android build (arm64-v8a), included by the top CMakeLists.txt before anything else is added. android/build_apk.py
# configures it with the NDK's toolchain file and packs the APK; docs: android/README.md.
#
# What it sets for every file:
# - sse2neon: the game's and the runtime's SSE intrinsics through ARM's NEON, as PS2Recomp's own top CMakeLists.txt does
#   (this project adds its libraries directly). SSE2NEON_PRECISE_MINMAX: _mm_min_ps / _mm_max_ps return the second operand
#   when either is NaN, as on x86 (the PS2's clamps count on it).
# - no fused multiply-add of its own (-ffp-contract=off): Clang joins a * b + c into one rounding on ARM by default; the
#   PC's build never does (x86-64's baseline has no such instruction), and the PS2 rounds twice as well.
# - char signed, as on x86 (ARM's is unsigned).
# - no strict aliasing and wrapping signed overflow: what MSVC gives the PC's build.
if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "The Android build is for arm64-v8a only (ANDROID_ABI is ${ANDROID_ABI})")
endif()

include(FetchContent)
FetchContent_Declare(sse2neon
    GIT_REPOSITORY https://github.com/DLTcollab/sse2neon.git
    GIT_TAG v1.9.1
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR not-a-cmake-project)
FetchContent_MakeAvailable(sse2neon)
include_directories("${sse2neon_SOURCE_DIR}")
add_compile_definitions(USE_SSE2NEON SSE2NEON_PRECISE_MINMAX=1)
set(TF_ANDROID_CPU "armv8.2-a+crypto" CACHE STRING "-march of the Android build (any 64-bit phone with Vulkan 1.3 has it)")
add_compile_options("-march=${TF_ANDROID_CPU}" -ffp-contract=off -fsigned-char -fno-strict-aliasing -fwrapv
    -fno-stack-protector -Wno-error=format-security -Wno-format-security)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# (line tables alone in the objects: a crash's addresses still name their lines, a fraction of the disk)
string(REPLACE "-g " "-g1 " CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO} ")
string(REPLACE "-g " "-g1 " CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO} ")
