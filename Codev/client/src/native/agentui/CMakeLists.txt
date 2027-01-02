cmake_minimum_required(VERSION 3.20)
project(CodevAgentUI LANGUAGES CXX)

set(AIPY "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../AiPy" CACHE PATH "AiPy SDK root")
add_library(agentui_pylib STATIC
  module.cpp
  chat_preview.cpp
  file_tree_view.cpp
  fn_audio_waveform.cpp
  fn_background.cpp
  fn_chat_preview.cpp
  fn_clipboard.cpp
  fn_attachments.cpp
  fn_file_tree.cpp
  fn_measure_text.cpp
  fn_picture_panel.cpp
  fn_present.cpp
  fn_svg.cpp
  fn_video_frame.cpp
)
target_include_directories(agentui_pylib PRIVATE
  "${AIPY}/include"
  "${AIPY}/src/libs/ui/include"
  "${AIPY}/src/libs/ui/src"
)
target_compile_features(agentui_pylib PRIVATE cxx_std_17)
target_compile_definitions(agentui_pylib PRIVATE NOMINMAX)
target_compile_options(agentui_pylib PRIVATE /utf-8 /W4 /permissive- /GL- /Zc:__cplusplus)
set_property(TARGET agentui_pylib PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
