include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

function(natui_install_and_export)
  install(DIRECTORY "${CMAKE_SOURCE_DIR}/include/natui"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

  install(EXPORT natuiTargets
    FILE natuiTargets.cmake
    NAMESPACE natui::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/natui")

  configure_package_config_file(
    "${CMAKE_SOURCE_DIR}/cmake/natuiConfig.cmake.in"
    "${CMAKE_BINARY_DIR}/natuiConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/natui")

  write_basic_package_version_file(
    "${CMAKE_BINARY_DIR}/natuiConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)

  install(FILES
    "${CMAKE_BINARY_DIR}/natuiConfig.cmake"
    "${CMAKE_BINARY_DIR}/natuiConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/natui")
endfunction()
