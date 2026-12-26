# The F1 menu's logo: the game's own (ARMADALOGO), made from the player's own disc by tools/make_menu_logo.py into the build
# folder (never into the repository) and compiled into src/menu_logo.cpp. Without the disc's files (or Python with Pillow) the
# menu shows the word TRANSFORMERS, as before; the next configure after the disc is extracted makes it. Included from
# CMakeLists.txt after the TransformersRecomp target exists.

set(TF_GAME_DIR "${CMAKE_SOURCE_DIR}/game" CACHE PATH "The disc's extracted files (build.ps1 extracts them there)")
set(TF_LOGO_DIR "${CMAKE_CURRENT_BINARY_DIR}/tf_logo")
set(TF_LOGO "${TF_LOGO_DIR}/menu_logo.inc")
find_program(TF_LOGO_PYTHON NAMES python python3)

if(TF_LOGO_PYTHON AND EXISTS "${TF_GAME_DIR}/TFA.ZIP")
    # (written only when it changes: the same disc gives the same file, nothing is compiled again)
    execute_process(
        COMMAND "${TF_LOGO_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/make_menu_logo.py" --game "${TF_GAME_DIR}" --out "${TF_LOGO}"
        RESULT_VARIABLE tf_logo_result
        OUTPUT_VARIABLE tf_logo_out
        ERROR_VARIABLE tf_logo_err
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_STRIP_TRAILING_WHITESPACE)
    if(NOT tf_logo_result EQUAL 0)
        message(STATUS "TransformersRecomp: no menu logo (${tf_logo_out}${tf_logo_err})")
    endif()
endif()

if(EXISTS "${TF_LOGO}")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/menu_logo.cpp" PROPERTIES
        COMPILE_DEFINITIONS "TF_MENU_LOGO_FILE=\"${TF_LOGO}\""
        OBJECT_DEPENDS "${TF_LOGO}"
        SKIP_UNITY_BUILD_INCLUSION ON)
    message(STATUS "TransformersRecomp: menu logo from the disc (${TF_LOGO})")
endif()
