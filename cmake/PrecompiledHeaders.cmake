option(NATUI_USE_PCH "Enable precompiled headers for faster builds" ON)
option(NATUI_UNITY_BUILD "Enable CMake unity builds" OFF)

function(natui_configure_target_speed target)
  if(NATUI_UNITY_BUILD)
    set_target_properties(${target} PROPERTIES UNITY_BUILD ON)
  endif()
endfunction()
