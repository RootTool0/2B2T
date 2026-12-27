add_library(facile_server
  src/server.cpp
  src/lan_transport.cpp
)
target_include_directories(facile_server
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(facile_server PUBLIC facile_core facile_world facile_protocol)
if(WIN32)
  target_link_libraries(facile_server PUBLIC ws2_32)
endif()
