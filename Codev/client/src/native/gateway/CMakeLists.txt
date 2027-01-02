cmake_minimum_required(VERSION 3.22)
project(CodevGateway LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The combined Windows build already provides this target.
if(NOT TARGET protocol)
  add_subdirectory(../../../../protocol protocol)
endif()

add_executable(codev-gateway main.cpp config.cpp agent.cpp client.cpp channel.cpp model_access.cpp models.cpp files.cpp turn_stream.cpp)
target_link_libraries(codev-gateway PRIVATE protocol)
embed_frp(codev-gateway frpc)
if(WIN32)
  target_link_libraries(codev-gateway PRIVATE shell32)
endif()
