set(_natui_hosting_sources app.cpp)

if(NATUI_BACKEND STREQUAL "headless")
  list(APPEND _natui_hosting_sources ../platform/headless/headless_backend.cpp)
elseif(NATUI_BACKEND STREQUAL "apple_uikit")
  list(APPEND _natui_hosting_sources ../platform/apple_uikit/uikit_backend.mm)
elseif(NATUI_BACKEND STREQUAL "linux_gtk4")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(NATUI_GTK4 REQUIRED gtk4)
  list(APPEND _natui_hosting_sources ../platform/linux_gtk4/gtk4_backend.cpp)
elseif(NATUI_BACKEND STREQUAL "android")
  list(APPEND _natui_hosting_sources ../platform/android/android_backend.cpp)
elseif(NATUI_BACKEND STREQUAL "windows")
  if(NATUI_PLATFORM_VARIANT STREQUAL "mingw_probe")
    list(APPEND _natui_hosting_sources ../platform/windows/mingw_probe_backend.cpp)
  else()
    list(APPEND _natui_hosting_sources ../platform/windows/winui3_backend.cpp)
  endif()
endif()

add_library(natui_hosting STATIC ${_natui_hosting_sources})
add_library(natui::hosting ALIAS natui_hosting)

target_link_libraries(natui_hosting PUBLIC natui_os natui_layout)

if(NATUI_BACKEND STREQUAL "apple_uikit")
  set_source_files_properties(../platform/apple_uikit/uikit_backend.mm PROPERTIES
    COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(natui_hosting PRIVATE
    "-framework UIKit"
    "-framework Foundation"
    "-framework CoreGraphics"
    "-framework CoreImage"
    "-framework CoreText"
    "-framework QuartzCore"
    "-framework WebKit")
elseif(NATUI_BACKEND STREQUAL "linux_gtk4")
  target_include_directories(natui_hosting PRIVATE ${NATUI_GTK4_INCLUDE_DIRS})
  target_compile_options(natui_hosting PRIVATE ${NATUI_GTK4_CFLAGS_OTHER})
  target_link_libraries(natui_hosting PRIVATE ${NATUI_GTK4_LINK_LIBRARIES})
elseif(NATUI_BACKEND STREQUAL "android")
  target_link_libraries(natui_hosting PRIVATE log android)
elseif(NATUI_BACKEND STREQUAL "windows")
  if(NATUI_PLATFORM_VARIANT STREQUAL "mingw_probe")
    target_link_libraries(natui_hosting PRIVATE user32)
  else()
    target_link_libraries(natui_hosting PRIVATE user32 gdi32 comctl32 d2d1 d3d11 dwrite windowscodecs ole32 urlmon)
  endif()
endif()

natui_apply_cxx_standard(natui_hosting)
natui_apply_warnings(natui_hosting)
natui_apply_sanitizers(natui_hosting)
natui_apply_clang_tidy(natui_hosting)

if(NATUI_INSTALL)
  install(TARGETS natui_hosting EXPORT natuiTargets)
endif()
