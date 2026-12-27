cmake_minimum_required(VERSION 3.25)
project(sdl_for_n VERSION 0.1.0 LANGUAGES NONE)

include(CTest)

set(SDLN_BACKENDS "2;3" CACHE STRING "SDL backends to build: 2, 3, or 2;3")
option(SDLN_FETCH_SDL "Download and build SDL when no linkable library is installed" ON)
option(SDLN_BUILD_EXAMPLES "Build the N examples" ON)
find_program(NLANG_EXECUTABLE NAMES nlang HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../build"
    DOC "Path to the N compiler")
if(NOT NLANG_EXECUTABLE)
    message(FATAL_ERROR "nlang not found. Set -DNLANG_EXECUTABLE=/path/to/nlang")
endif()
execute_process(COMMAND "${NLANG_EXECUTABLE}" --version
    RESULT_VARIABLE sdln_compiler_result OUTPUT_VARIABLE sdln_compiler_version
    OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT sdln_compiler_result EQUAL 0 OR NOT sdln_compiler_version MATCHES "nlang ([0-9.]+)")
    message(FATAL_ERROR "Cannot determine the nlang version")
endif()
if(CMAKE_MATCH_1 VERSION_LESS "0.0.4.1")
    message(FATAL_ERROR "nlang 0.0.4.1 or newer is required for nested namespace calls")
endif()
message(STATUS "N compiler: ${sdln_compiler_version}")

file(GLOB_RECURSE sdln_modules CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/n/*.n")
file(GLOB sdln_demo_modules CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/examples/demo/*.n")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin" "${CMAKE_CURRENT_BINARY_DIR}/tmp")

function(sdln_find_backend major)
    if(NOT major MATCHES "^[23]$")
        message(FATAL_ERROR "SDLN_BACKENDS accepts only 2 and 3")
    endif()
    set(dependency "")
    find_library(SDL${major}_LIBRARY
        NAMES SDL${major} SDL${major}-2.0 libSDL${major}.so.0 libSDL${major}-2.0.so.0
        PATHS /usr/lib /lib /usr/local/lib
        PATH_SUFFIXES aarch64-linux-gnu x86_64-linux-gnu
    )
    set(library "${SDL${major}_LIBRARY}")
    if(library)
        get_filename_component(runtime_dir "${library}" DIRECTORY)
    else()
        if(major STREQUAL "2")
            find_package(SDL2 2.0.18 QUIET CONFIG)
        else()
            find_package(SDL3 3.2 QUIET CONFIG)
        endif()
        if(TARGET SDL${major}::SDL${major})
            set(dependency SDL${major}::SDL${major})
            set(library "$<TARGET_LINKER_FILE:${dependency}>")
            set(runtime_dir "$<TARGET_FILE_DIR:${dependency}>")
        endif()
    endif()
    if(NOT library)
        if(NOT SDLN_FETCH_SDL)
            message(FATAL_ERROR "SDL${major} not found. Set SDL${major}_LIBRARY or enable SDLN_FETCH_SDL.")
        endif()
        enable_language(C)
        include(FetchContent)
        set(SDL_SHARED ON CACHE BOOL "" FORCE)
        set(SDL_STATIC OFF CACHE BOOL "" FORCE)
        set(SDL_TEST OFF CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        if(major STREQUAL "2")
            set(release "SDL2-2.32.4")
            set(checksum "f15b478253e1ff6dac62257ded225ff4e7d0c5230204ac3450f1144ee806f934")
        else()
            set(release "SDL3-3.2.20")
            set(checksum "467600ae090dd28616fa37369faf4e3143198ff1da37729b552137e47f751a67")
        endif()
        set(url "https://www.libsdl.org/release/${release}.tar.gz")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/${release}.tar.gz")
            set(url "${CMAKE_CURRENT_SOURCE_DIR}/vendor/${release}.tar.gz")
        endif()
        FetchContent_Declare(sdln_sdl${major}
            URL "${url}" URL_HASH "SHA256=${checksum}" DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(sdln_sdl${major})
        set(dependency SDL${major}::SDL${major})
        set(library "$<TARGET_LINKER_FILE:${dependency}>")
        set(runtime_dir "$<TARGET_FILE_DIR:${dependency}>")
    endif()

    set(link_dir "${CMAKE_CURRENT_BINARY_DIR}/sdl${major}-lib")
    file(MAKE_DIRECTORY "${link_dir}")
    if(WIN32)
        set(link_name SDL${major}.lib)
        set(link_command copy_if_different)
    else()
        set(link_name libSDL${major}.so)
        set(link_command create_symlink)
    endif()
    add_custom_target(sdl${major}_link_library
        COMMAND "${CMAKE_COMMAND}" -E ${link_command} "${library}" "${link_dir}/${link_name}"
        DEPENDS ${dependency}
        VERBATIM
    )
    set(sdln_${major}_link_dir "${link_dir}" PARENT_SCOPE)
    set(sdln_${major}_runtime_dir "${runtime_dir}" PARENT_SCOPE)
    message(STATUS "SDL${major}: ${library}")
endfunction()

function(sdln_program name source major)
    set(executable "${CMAKE_CURRENT_BINARY_DIR}/bin/${name}")
    set(extra_args "")
    if(WIN32)
        string(APPEND executable ".exe")
    elseif(UNIX)
        list(APPEND extra_args --link-arg "-Wl,-rpath,'${sdln_${major}_runtime_dir}'")
    endif()
    add_custom_command(OUTPUT "${executable}"
        COMMAND "${CMAKE_COMMAND}" -E env
            "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}/tmp"
            "TEMP=${CMAKE_CURRENT_BINARY_DIR}/tmp"
            "TMP=${CMAKE_CURRENT_BINARY_DIR}/tmp"
            "${NLANG_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/n"
            -L "${sdln_${major}_link_dir}" "${CMAKE_CURRENT_SOURCE_DIR}/${source}"
            -o "${executable}" ${extra_args}
        DEPENDS "${NLANG_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/${source}"
            ${sdln_modules} ${ARGN} sdl${major}_link_library
        VERBATIM
    )
    add_custom_target(${name} ALL DEPENDS "${executable}")
    if(name MATCHES "_test$")
        add_test(NAME ${name} COMMAND "${executable}")
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_RENDER_DRIVER=software"
            TIMEOUT 30
        )
        if(WIN32)
            set_tests_properties(${name} PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${sdln_${major}_runtime_dir}")
        endif()
    endif()
endfunction()

foreach(major IN LISTS SDLN_BACKENDS)
    sdln_find_backend(${major})
    if(SDLN_BUILD_EXAMPLES)
        sdln_program(sdl${major}_hello examples/sdl${major}_hello.n ${major})
    endif()
    if(BUILD_TESTING)
        sdln_program(sdl${major}_test tests/sdl${major}_test.n ${major})
    endif()
endforeach()
if(SDLN_BUILD_EXAMPLES AND "3" IN_LIST SDLN_BACKENDS)
    sdln_program(sdl3_moving_box examples/sdl3_moving_box.n 3)
    foreach(demo IN ITEMS 3d sand graphs)
        sdln_program(sdl3_${demo} examples/sdl3_${demo}.n 3 ${sdln_demo_modules})
        if(BUILD_TESTING)
            add_test(NAME sdl3_${demo}_smoke
                COMMAND "${CMAKE_CURRENT_BINARY_DIR}/bin/sdl3_${demo}${CMAKE_EXECUTABLE_SUFFIX}")
            set_tests_properties(sdl3_${demo}_smoke PROPERTIES
                ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_RENDER_DRIVER=software;SDLN_DEMO_FRAMES=12"
                TIMEOUT 30)
            if(WIN32)
                set_tests_properties(sdl3_${demo}_smoke PROPERTIES
                    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${sdln_3_runtime_dir}")
            endif()
        endif()
    endforeach()
endif()

install(DIRECTORY n/ DESTINATION share/sdl-for-n/n)
install(FILES README.md docs/API.md DESTINATION share/doc/sdl-for-n)
