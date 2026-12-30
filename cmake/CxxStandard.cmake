# Probes C++26 preview support where the compiler + standard library cleanly accept it,
# falling back cleanly to C++23 where C++26 preview breaks system/SDK headers.
include(CheckCXXSourceCompiles)

function(natui_configure_cxx_standard)
  if(DEFINED NATUI_CXX_STANDARD_CONFIGURED)
    return()
  endif()

  set(_natui_probe_src "
    #include <cstdint>
    #include <expected>
    #include <format>
    #include <string_view>
    #include <variant>
    int main() {
      std::expected<int, int> ok{42};
      return ok.value_or(0) == 42 ? 0 : 1;
    }
  ")

  set(_natui_std 23)
  set(_natui_flag "")

  if(NATUI_PREFER_CXX26)
    if(MSVC)
      set(CMAKE_REQUIRED_FLAGS "/std:c++latest /EHsc")
      check_cxx_source_compiles("${_natui_probe_src}" NATUI_HAS_CXX26_PREVIEW)
      unset(CMAKE_REQUIRED_FLAGS)
      if(NATUI_HAS_CXX26_PREVIEW)
        set(_natui_std 26)
        set(_natui_flag "/std:c++latest")
      endif()
    else()
      set(CMAKE_REQUIRED_FLAGS "-std=c++2c")
      check_cxx_source_compiles("${_natui_probe_src}" NATUI_HAS_CXX26_PREVIEW)
      unset(CMAKE_REQUIRED_FLAGS)
      if(NATUI_HAS_CXX26_PREVIEW)
        set(_natui_std 26)
        set(_natui_flag "-std=c++2c")
      endif()
    endif()
  endif()

  set(CMAKE_CXX_STANDARD 23 CACHE STRING "" FORCE)
  set(CMAKE_CXX_STANDARD_REQUIRED ON CACHE BOOL "" FORCE)
  set(CMAKE_CXX_EXTENSIONS OFF CACHE BOOL "" FORCE)
  set(NATUI_EFFECTIVE_CXX_STANDARD "${_natui_std}" CACHE INTERNAL "Effective C++ standard (26 preview or 23 fallback)")
  set(NATUI_CXX26_PREVIEW_FLAG "${_natui_flag}" CACHE INTERNAL "Compiler flag for C++26 preview when enabled")

  if(_natui_std EQUAL 26)
    message(STATUS "natui C++ standard: C++26 preview (${_natui_flag})")
  else()
    message(STATUS "natui C++ standard: C++23 fallback")
  endif()
  set(NATUI_CXX_STANDARD_CONFIGURED TRUE CACHE INTERNAL "")
endfunction()

function(natui_apply_cxx_standard target)
  if(NATUI_CXX26_PREVIEW_FLAG)
    target_compile_options(${target} PRIVATE
      $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${NATUI_CXX26_PREVIEW_FLAG}>)
  endif()
endfunction()
