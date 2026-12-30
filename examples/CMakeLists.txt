add_executable(natui_counter_cpp
  counter_cpp/main.cpp
)
target_link_libraries(natui_counter_cpp PRIVATE natui::natui)
if(NATUI_DEVFLOW)
  target_link_libraries(natui_counter_cpp PRIVATE natui::devflow)
endif()
natui_apply_cxx_standard(natui_counter_cpp)
natui_apply_warnings(natui_counter_cpp)
natui_apply_sanitizers(natui_counter_cpp)

if(NATUI_XAMLC_COMMAND)
  add_executable(natui_counter_xaml
    counter_xaml/main.cpp
  )
  natui_add_xaml(natui_counter_xaml
    XAML_FILE "${CMAKE_CURRENT_SOURCE_DIR}/counter_xaml/CounterPage.xaml"
    NAMESPACE natui::examples
    CLASS_NAME CounterPage
  )
  target_link_libraries(natui_counter_xaml PRIVATE natui::natui)
  if(NATUI_DEVFLOW)
    target_link_libraries(natui_counter_xaml PRIVATE natui::devflow)
  endif()
  natui_apply_cxx_standard(natui_counter_xaml)
  natui_apply_warnings(natui_counter_xaml)
  natui_apply_sanitizers(natui_counter_xaml)
endif()

add_executable(natui_gallery
  gallery/main.cpp
)
target_link_libraries(natui_gallery PRIVATE natui::natui)
if(NATUI_DEVFLOW)
  target_link_libraries(natui_gallery PRIVATE natui::devflow)
endif()
if(NATUI_XAMLC_COMMAND)
  natui_add_xaml(natui_gallery
    XAML_FILE "${CMAKE_CURRENT_SOURCE_DIR}/gallery/DashboardPage.xaml"
    NAMESPACE natui::examples
    CLASS_NAME DashboardPage
  )
  target_compile_definitions(natui_gallery PRIVATE NATUI_GALLERY_HAS_XAML=1)
endif()
natui_apply_cxx_standard(natui_gallery)
natui_apply_warnings(natui_gallery)
natui_apply_sanitizers(natui_gallery)
