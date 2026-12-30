add_library(natui_ui STATIC
  blueprint.cpp
  collection_view.cpp
  node.cpp
)
add_library(natui::ui ALIAS natui_ui)
target_link_libraries(natui_ui PUBLIC natui_core natui_gfx)
natui_apply_cxx_standard(natui_ui)
natui_apply_warnings(natui_ui)
natui_apply_sanitizers(natui_ui)
natui_apply_clang_tidy(natui_ui)
natui_configure_target_speed(natui_ui)
if(NATUI_INSTALL)
  install(TARGETS natui_ui EXPORT natuiTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
