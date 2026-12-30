add_library(natui_core STATIC
  dispatcher.cpp
  format_string.cpp
  resource_dictionary.cpp
  schema.cpp
  sparse_property_store.cpp
  style.cpp
  version.cpp
)
add_library(natui::core ALIAS natui_core)
target_include_directories(natui_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
natui_apply_cxx_standard(natui_core)
natui_apply_warnings(natui_core)
natui_apply_sanitizers(natui_core)
natui_apply_clang_tidy(natui_core)
natui_configure_target_speed(natui_core)
if(NATUI_INSTALL)
  install(TARGETS natui_core EXPORT natuiTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
