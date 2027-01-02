cmake_minimum_required(VERSION 3.20)
project(AgentClientUI LANGUAGES CXX)

# build_dist.py uses MSVC for the AiPy extension. The gateway has its own
# MinGW build tree so that local-only builds need no network dependencies.
add_subdirectory(agentui)
set_target_properties(agentui_pylib PROPERTIES
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
