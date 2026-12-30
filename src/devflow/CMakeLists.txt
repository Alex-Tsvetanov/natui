add_library(natui_devflow STATIC
  agent.cpp
)
add_library(natui::devflow ALIAS natui_devflow)

target_link_libraries(natui_devflow PUBLIC natui_ui)
if(WIN32)
  target_link_libraries(natui_devflow PRIVATE ws2_32 bcrypt)
endif()

target_compile_definitions(natui_devflow PUBLIC NATUI_DEVFLOW_ENABLED=1)

natui_apply_cxx_standard(natui_devflow)
natui_apply_warnings(natui_devflow)
natui_apply_sanitizers(natui_devflow)
natui_apply_clang_tidy(natui_devflow)
# Debug-only invariant: NEVER install or export natui_devflow into natuiTargets.
