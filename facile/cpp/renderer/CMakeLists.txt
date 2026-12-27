add_library(facile_renderer
  src/renderer.cpp
  src/world.cpp
)
target_include_directories(facile_renderer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

find_package(Vulkan REQUIRED)
find_program(FACILE_GLSLC glslc HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
target_include_directories(facile_renderer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
foreach(stage terrain.vert terrain.frag sky.vert sky.frag menu_blur.vert menu_blur.frag)
  set(src "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${stage}")
  set(dst "${CMAKE_CURRENT_BINARY_DIR}/${stage}.inc")
  add_custom_command(OUTPUT "${dst}"
    COMMAND "${FACILE_GLSLC}" -O -mfmt=c "${src}" -o "${dst}"
    DEPENDS "${src}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world.glsl" VERBATIM)
  set_source_files_properties("${dst}" PROPERTIES HEADER_FILE_ONLY TRUE)
  target_sources(facile_renderer PRIVATE "${dst}")
endforeach()

# SDL3 is shipped with Vulkan SDK on Windows in this environment; also honor standalone SDL3.
if(DEFINED ENV{VULKAN_SDK})
  list(APPEND CMAKE_PREFIX_PATH "$ENV{VULKAN_SDK}")
  list(APPEND CMAKE_PREFIX_PATH "$ENV{VULKAN_SDK}/cmake")
endif()
if(DEFINED ENV{SDL3_DIR})
  list(APPEND CMAKE_PREFIX_PATH "$ENV{SDL3_DIR}")
endif()
find_package(SDL3 REQUIRED)

target_link_libraries(facile_renderer
  PUBLIC
    facile_core
    Vulkan::Vulkan
    SDL3::SDL3
)

add_executable(facile_renderer_demo
  examples/renderer_demo.cpp
)
target_link_libraries(facile_renderer_demo PRIVATE facile_renderer)
