if(_NATUI_MACCATALYST_TOOLCHAIN_INCLUDED)
  return()
endif()
set(_NATUI_MACCATALYST_TOOLCHAIN_INCLUDED TRUE)

set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_SYSTEM_PROCESSOR arm64)

execute_process(COMMAND xcrun --sdk macosx --show-sdk-path
  OUTPUT_VARIABLE _natui_macos_sdk OUTPUT_STRIP_TRAILING_WHITESPACE)
set(_natui_ioss "${_natui_macos_sdk}/System/iOSSupport")

set(CMAKE_OSX_SYSROOT "${_natui_macos_sdk}" CACHE STRING "macOS SDK for Mac Catalyst" FORCE)
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "" FORCE)

set(_natui_macabi_target "arm64-apple-ios26.0-macabi")
set(_natui_macabi_compile
  "-target ${_natui_macabi_target} -isystem ${_natui_ioss}/usr/include -iframework ${_natui_ioss}/System/Library/Frameworks")
set(_natui_macabi_link
  "-target ${_natui_macabi_target} -L${_natui_ioss}/usr/lib -F${_natui_ioss}/System/Library/Frameworks")

foreach(_lang C CXX OBJC OBJCXX)
  string(APPEND CMAKE_${_lang}_FLAGS_INIT " ${_natui_macabi_compile}")
endforeach()
foreach(_kind EXE SHARED MODULE)
  string(APPEND CMAKE_${_kind}_LINKER_FLAGS_INIT " ${_natui_macabi_link}")
endforeach()
