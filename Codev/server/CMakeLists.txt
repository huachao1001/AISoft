cmake_minimum_required(VERSION 3.22)
project(CodevServer LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(SQLite3 REQUIRED)
if(NOT TARGET protocol)
  add_subdirectory(../protocol protocol)
endif()

add_executable(codev-server src/main.cpp src/accounts.cpp src/relay.cpp)
target_link_libraries(codev-server PRIVATE protocol SQLite::SQLite3)
embed_frp(codev-server frps)
