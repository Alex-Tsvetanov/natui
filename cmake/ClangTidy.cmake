option(NATUI_ENABLE_CLANG_TIDY "Run clang-tidy over C++ and Obj-C++ library sources" OFF)

if(NATUI_ENABLE_CLANG_TIDY)
  find_program(NATUI_CLANG_TIDY_EXE NAMES clang-tidy
    HINTS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin /opt/homebrew/bin)
  if(NATUI_CLANG_TIDY_EXE)
    message(STATUS "natui clang-tidy: ${NATUI_CLANG_TIDY_EXE}")
  else()
    message(FATAL_ERROR "NATUI_ENABLE_CLANG_TIDY=ON but clang-tidy was not found")
  endif()
endif()

function(natui_apply_clang_tidy target)
  if(NATUI_ENABLE_CLANG_TIDY AND NATUI_CLANG_TIDY_EXE)
    set_target_properties(${target} PROPERTIES
      CXX_CLANG_TIDY "${NATUI_CLANG_TIDY_EXE}"
      OBJCXX_CLANG_TIDY "${NATUI_CLANG_TIDY_EXE}")
  endif()
endfunction()
