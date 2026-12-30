add_library(natui_gfx STATIC
  color.cpp
  path.cpp
  svg_document.cpp
  svg_path_parser.cpp
)
add_library(natui::gfx ALIAS natui_gfx)
target_link_libraries(natui_gfx PUBLIC natui_core)
natui_apply_cxx_standard(natui_gfx)
natui_apply_warnings(natui_gfx)
natui_apply_sanitizers(natui_gfx)
natui_apply_clang_tidy(natui_gfx)
natui_configure_target_speed(natui_gfx)
if(NATUI_INSTALL)
  install(TARGETS natui_gfx EXPORT natuiTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
