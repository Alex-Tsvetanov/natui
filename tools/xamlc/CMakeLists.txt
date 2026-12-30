add_library(natui_xamlc_lib STATIC
  markup.cpp
  parser.cpp
  emitter.cpp
)
target_include_directories(natui_xamlc_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(natui_xamlc_lib PUBLIC natui_core natui_gfx pugixml::pugixml)
natui_apply_cxx_standard(natui_xamlc_lib)
natui_apply_warnings(natui_xamlc_lib)
natui_apply_sanitizers(natui_xamlc_lib)
natui_apply_clang_tidy(natui_xamlc_lib)

add_executable(natui_xamlc main.cpp)
set_target_properties(natui_xamlc PROPERTIES OUTPUT_NAME natui-xamlc)
target_link_libraries(natui_xamlc PRIVATE natui_xamlc_lib)
natui_apply_cxx_standard(natui_xamlc)
natui_apply_warnings(natui_xamlc)
natui_apply_sanitizers(natui_xamlc)
natui_apply_clang_tidy(natui_xamlc)
