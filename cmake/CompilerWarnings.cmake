# Strict compiler warnings as errors (never exported into consumer targets).
add_library(natui_warnings INTERFACE)

if(MSVC)
  target_compile_options(natui_warnings INTERFACE
    $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /utf-8 /bigobj /permissive- /Zc:__cplusplus /Zc:preprocessor>)
else()
  target_compile_options(natui_warnings INTERFACE
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-Wall -Wextra -Wpedantic -Werror>)
endif()

function(natui_apply_warnings target)
  target_link_libraries(${target} PRIVATE $<BUILD_INTERFACE:natui_warnings>)
endfunction()
