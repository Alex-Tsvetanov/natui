add_library(natui_os STATIC
  boundaries.cpp
)
add_library(natui::os ALIAS natui_os)

target_link_libraries(natui_os PUBLIC natui_ui)

natui_apply_cxx_standard(natui_os)
natui_apply_warnings(natui_os)
natui_apply_sanitizers(natui_os)
natui_apply_clang_tidy(natui_os)

if(NATUI_INSTALL)
  install(TARGETS natui_os EXPORT natuiTargets)
endif()
