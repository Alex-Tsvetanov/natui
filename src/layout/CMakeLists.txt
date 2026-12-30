add_library(natui_layout STATIC
  layout_engine.cpp
)
add_library(natui::layout ALIAS natui_layout)
target_link_libraries(natui_layout PUBLIC natui_ui)
natui_apply_cxx_standard(natui_layout)
natui_apply_warnings(natui_layout)
natui_apply_sanitizers(natui_layout)
natui_apply_clang_tidy(natui_layout)
natui_configure_target_speed(natui_layout)
if(NATUI_INSTALL)
  install(TARGETS natui_layout EXPORT natuiTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
