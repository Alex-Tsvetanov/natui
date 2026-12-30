include("${CMAKE_SOURCE_DIR}/build/parity_gen/sources.cmake")

set(_natui_reloc_parity_srcs "")
foreach(_src IN LISTS NATUI_PARITY_GENERATED_SRCS)
  get_filename_component(_fname "${_src}" NAME)
  list(APPEND _natui_reloc_parity_srcs "${CMAKE_SOURCE_DIR}/build/parity_gen/${_fname}")
endforeach()

if(NATUI_BACKEND STREQUAL "android")
  add_library(natui_android_parity SHARED EXCLUDE_FROM_ALL
    parity_android_entry.cpp
    ${_natui_reloc_parity_srcs}
  )
  target_include_directories(natui_android_parity PRIVATE
    "${CMAKE_SOURCE_DIR}/build/parity_gen"
  )
  target_link_libraries(natui_android_parity PRIVATE natui::natui log android)
  target_link_options(natui_android_parity PRIVATE
    -Wl,-u,JNI_OnLoad
    -Wl,-u,JNI_OnUnload
    -Wl,-u,Java_dev_natui_NatuiBridge_nativeOnClick
    -Wl,-u,Java_dev_natui_NatuiBridge_nativeOnTextChanged
    -Wl,-u,Java_dev_natui_NatuiBridge_nativeInvokePosted
    -Wl,-u,Java_dev_natui_testhost_NatuiInstrumentation_nativeRunParity)
  natui_apply_cxx_standard(natui_android_parity)
  natui_apply_warnings(natui_android_parity)
else()
  if(NATUI_PLATFORM_VARIANT STREQUAL "maccatalyst" OR NATUI_PLATFORM_VARIANT STREQUAL "ios_sim")
    if(NATUI_PLATFORM_VARIANT STREQUAL "maccatalyst")
      set(_natui_parity_plist "${CMAKE_CURRENT_SOURCE_DIR}/catalyst_info.plist")
    else()
      set(_natui_parity_plist "${CMAKE_CURRENT_SOURCE_DIR}/ios_info.plist")
    endif()
    add_executable(natui_parity_runner EXCLUDE_FROM_ALL MACOSX_BUNDLE
      parity_capture_runner.cpp
      catalyst_runner_main.mm
      ${_natui_reloc_parity_srcs}
    )
    set_source_files_properties(catalyst_runner_main.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set_target_properties(natui_parity_runner PROPERTIES
      MACOSX_BUNDLE_INFO_PLIST "${_natui_parity_plist}")
    target_compile_definitions(natui_parity_runner PRIVATE NATUI_PARITY_EXTERNAL_MAIN=1)
  else()
    add_executable(natui_parity_runner EXCLUDE_FROM_ALL
      parity_capture_runner.cpp
      ${_natui_reloc_parity_srcs}
    )
  endif()
  target_include_directories(natui_parity_runner PRIVATE
    "${CMAKE_SOURCE_DIR}/build/parity_gen"
  )
  target_link_libraries(natui_parity_runner PRIVATE natui::natui)
  natui_apply_cxx_standard(natui_parity_runner)
  natui_apply_warnings(natui_parity_runner)
  natui_apply_sanitizers(natui_parity_runner)
endif()
