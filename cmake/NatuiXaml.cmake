# Helper for compiling MAUI-compatible .xaml files via host natui-xamlc into strongly-typed C++.
function(natui_add_xaml target)
  cmake_parse_arguments(XAML "" "XAML_FILE;OUTPUT_DIR;NAMESPACE;CLASS_NAME" "" ${ARGN})
  if(NOT XAML_XAML_FILE)
    message(FATAL_ERROR "natui_add_xaml: XAML_FILE is required")
  endif()
  if(NOT XAML_OUTPUT_DIR)
    set(XAML_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated_xaml")
  endif()

  get_filename_component(_xaml_abs "${XAML_XAML_FILE}" ABSOLUTE)
  get_filename_component(_xaml_stem "${XAML_XAML_FILE}" NAME_WE)
  set(_out_hpp "${XAML_OUTPUT_DIR}/${_xaml_stem}.xaml.hpp")
  set(_out_cpp "${XAML_OUTPUT_DIR}/${_xaml_stem}.xaml.cpp")

  file(MAKE_DIRECTORY "${XAML_OUTPUT_DIR}")

  set(_xamlc_cmd "${NATUI_XAMLC_COMMAND}")
  if(NOT _xamlc_cmd)
    message(FATAL_ERROR "natui_add_xaml: NATUI_XAMLC_COMMAND is not defined")
  endif()

  set(_extra_args "")
  if(XAML_NAMESPACE)
    list(APPEND _extra_args "--namespace" "${XAML_NAMESPACE}")
  endif()
  if(XAML_CLASS_NAME)
    list(APPEND _extra_args "--class" "${XAML_CLASS_NAME}")
  endif()

  add_custom_command(
    OUTPUT "${_out_hpp}" "${_out_cpp}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${XAML_OUTPUT_DIR}"
    COMMAND "${_xamlc_cmd}" --input "${_xaml_abs}" --out-hpp "${_out_hpp}" --out-cpp "${_out_cpp}" ${_extra_args}
    DEPENDS "${_xaml_abs}" "${NATUI_XAMLC_DEPENDS}"
    COMMENT "AOT compiling XAML: ${XAML_XAML_FILE}"
    VERBATIM)

  target_sources(${target} PRIVATE "${_out_cpp}" "${_out_hpp}")
  target_include_directories(${target} PRIVATE "${XAML_OUTPUT_DIR}")
endfunction()
