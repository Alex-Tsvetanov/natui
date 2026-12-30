# Sanitizers covering BOTH CXX and OBJCXX (never exported into installed consumer targets).
option(NATUI_ENABLE_ASAN_UBSAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(NATUI_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(NATUI_ENABLE_MSAN "Enable MemorySanitizer (Linux/Clang only)" OFF)

add_library(natui_sanitizers INTERFACE)

if(NOT MSVC)
  target_compile_options(natui_sanitizers INTERFACE
    $<$<AND:$<COMPILE_LANGUAGE:CXX,OBJCXX>,$<NOT:$<CONFIG:Release,MinSizeRel>>>:-g>
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fno-omit-frame-pointer>)
  add_compile_options($<$<AND:$<COMPILE_LANGUAGE:CXX,OBJCXX>,$<CONFIG:Release,MinSizeRel>>:-g0>)
endif()

if(NATUI_ENABLE_ASAN_UBSAN)
  target_compile_options(natui_sanitizers INTERFACE
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-O1>
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fsanitize=address,undefined>
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fsanitize-address-use-after-scope>
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fno-sanitize-recover=all>)
  target_link_options(natui_sanitizers INTERFACE -fsanitize=address,undefined)
  message(STATUS "natui sanitizers: ASan + UBSan (CXX + OBJCXX)")
endif()

if(NATUI_ENABLE_TSAN)
  target_compile_options(natui_sanitizers INTERFACE
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-O1>
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fsanitize=thread>)
  target_link_options(natui_sanitizers INTERFACE -fsanitize=thread)
  message(STATUS "natui sanitizers: TSan (CXX + OBJCXX)")
endif()

if(NATUI_ENABLE_MSAN)
  target_compile_options(natui_sanitizers INTERFACE
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-O1>
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fsanitize=memory>
    $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fsanitize-memory-track-origins=2>)
  target_link_options(natui_sanitizers INTERFACE -fsanitize=memory)
  message(STATUS "natui sanitizers: MSan")
endif()

function(natui_apply_sanitizers target)
  # Use LINK_ONLY/BUILD_INTERFACE so installed static archives never leak sanitizer runtime flags.
  target_link_libraries(${target} PRIVATE $<BUILD_INTERFACE:natui_sanitizers>)
endfunction()
