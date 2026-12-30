if(GTest_FOUND)
  add_executable(natui_core_tests
    core/core_and_allocation_tests.cpp
    gfx/gfx_adversarial_tests.cpp
    layout/layout_and_reconcile_tests.cpp
    os/os_boundaries_tests.cpp
  )
  target_link_libraries(natui_core_tests PRIVATE natui::natui GTest::gtest_main)
  natui_apply_cxx_standard(natui_core_tests)
  natui_apply_warnings(natui_core_tests)
  natui_apply_sanitizers(natui_core_tests)
  natui_register_test_binary(natui_core_tests)

  if(NATUI_DEVFLOW)
    add_executable(natui_devflow_tests
      devflow/devflow_tests.cpp
      devflow/devflow_security_tests.cpp
    )
    target_link_libraries(natui_devflow_tests PRIVATE natui::natui natui::devflow GTest::gtest_main)
    natui_apply_cxx_standard(natui_devflow_tests)
    natui_apply_warnings(natui_devflow_tests)
    natui_apply_sanitizers(natui_devflow_tests)
    natui_register_test_binary(natui_devflow_tests)
  endif()

  if(NATUI_XAMLC_COMMAND AND TARGET natui_xamlc_lib)
    add_executable(natui_xamlc_tests
      xamlc/xamlc_tests.cpp
      xamlc/xamlc_security_tests.cpp
    )
    natui_add_xaml(natui_xamlc_tests
      XAML_FILE "${CMAKE_CURRENT_SOURCE_DIR}/xamlc/CounterPage.xaml"
      NAMESPACE natui::tests
      CLASS_NAME CounterPage
    )
    target_link_libraries(natui_xamlc_tests PRIVATE natui::natui natui_xamlc_lib GTest::gtest_main)
    natui_apply_cxx_standard(natui_xamlc_tests)
    natui_apply_warnings(natui_xamlc_tests)
    natui_apply_sanitizers(natui_xamlc_tests)
    natui_register_test_binary(natui_xamlc_tests)
  endif()

  if(NATUI_BACKEND STREQUAL "headless")
    add_executable(natui_platform_tests platform/headless_hosting_tests.cpp)
    target_include_directories(natui_platform_tests PRIVATE "${CMAKE_SOURCE_DIR}/examples/gallery")
    target_link_libraries(natui_platform_tests PRIVATE natui::natui GTest::gtest_main)
    if(NATUI_DEVFLOW)
      target_link_libraries(natui_platform_tests PRIVATE natui::devflow)
    endif()
    natui_apply_cxx_standard(natui_platform_tests)
    natui_apply_warnings(natui_platform_tests)
    natui_apply_sanitizers(natui_platform_tests)
    natui_register_test_binary(natui_platform_tests)
  elseif(NATUI_BACKEND STREQUAL "apple_uikit")
    add_executable(natui_platform_tests platform/apple_uikit_tests.mm)
    set_source_files_properties(platform/apple_uikit_tests.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(natui_platform_tests PRIVATE natui::natui GTest::gtest_main "-framework UIKit")
    natui_apply_cxx_standard(natui_platform_tests)
    natui_apply_warnings(natui_platform_tests)
    natui_apply_sanitizers(natui_platform_tests)
    natui_register_test_binary(natui_platform_tests)
  elseif(NATUI_BACKEND STREQUAL "linux_gtk4")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NATUI_TEST_GTK4 REQUIRED gtk4)
    add_executable(natui_platform_tests platform/gtk4_tests.cpp)
    target_include_directories(natui_platform_tests PRIVATE ${NATUI_TEST_GTK4_INCLUDE_DIRS})
    target_compile_options(natui_platform_tests PRIVATE ${NATUI_TEST_GTK4_CFLAGS_OTHER})
    target_link_libraries(natui_platform_tests PRIVATE natui::natui GTest::gtest_main ${NATUI_TEST_GTK4_LINK_LIBRARIES})
    natui_apply_cxx_standard(natui_platform_tests)
    natui_apply_warnings(natui_platform_tests)
    natui_apply_sanitizers(natui_platform_tests)
    natui_register_test_binary(natui_platform_tests)
  elseif(NATUI_BACKEND STREQUAL "android")
    add_library(natui_android_tests SHARED
      platform/android_widget_tests.cpp
      "${CMAKE_SOURCE_DIR}/src/platform/android/testhost/android_test_entry.cpp"
      core/core_and_allocation_tests.cpp
      gfx/gfx_adversarial_tests.cpp
      layout/layout_and_reconcile_tests.cpp
      os/os_boundaries_tests.cpp
    )
    target_link_libraries(natui_android_tests PRIVATE natui::natui GTest::gtest log android)
    target_link_options(natui_android_tests PRIVATE
      -Wl,-u,JNI_OnLoad
      -Wl,-u,JNI_OnUnload
      -Wl,-u,Java_dev_natui_NatuiBridge_nativeOnClick
      -Wl,-u,Java_dev_natui_NatuiBridge_nativeOnTextChanged
      -Wl,-u,Java_dev_natui_NatuiBridge_nativeInvokePosted)
    natui_apply_cxx_standard(natui_android_tests)
    natui_apply_warnings(natui_android_tests)
    natui_register_test_binary(natui_android_tests)
  elseif(NATUI_BACKEND STREQUAL "windows" AND NOT NATUI_PLATFORM_VARIANT STREQUAL "mingw_probe")
    add_executable(natui_platform_tests platform/windows_tests.cpp)
    target_link_libraries(natui_platform_tests PRIVATE
      natui::natui GTest::gtest_main user32 gdi32 comctl32 windowscodecs ole32)
    natui_apply_cxx_standard(natui_platform_tests)
    natui_apply_warnings(natui_platform_tests)
    natui_apply_sanitizers(natui_platform_tests)
    natui_register_test_binary(natui_platform_tests)
  endif()
elseif(NATUI_BACKEND STREQUAL "windows" AND NATUI_PLATFORM_VARIANT STREQUAL "mingw_probe")
  add_executable(natui_mingw_probe platform/mingw_probe_tests.cpp)
  target_link_libraries(natui_mingw_probe PRIVATE natui::natui)
  if(NATUI_DEVFLOW)
    target_link_libraries(natui_mingw_probe PRIVATE natui::devflow)
  endif()
  natui_apply_cxx_standard(natui_mingw_probe)
  natui_apply_warnings(natui_mingw_probe)
  natui_register_test_binary(natui_mingw_probe)
endif()
