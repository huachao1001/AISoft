cmake_minimum_required(VERSION 3.22)
project(CodevRemote LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Build both network components against one copy of the shared protocol.
# client/build_dist.py builds the AiPy extension in a separate MSVC build tree.
add_subdirectory(protocol)
add_subdirectory(client/src/native/gateway gateway)
add_subdirectory(server)
