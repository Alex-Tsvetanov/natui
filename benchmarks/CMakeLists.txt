if(benchmark_FOUND)
  add_executable(natui_alloc_bench
    alloc_bench.cpp
  )
  target_link_libraries(natui_alloc_bench PRIVATE natui::natui benchmark::benchmark)
  natui_apply_cxx_standard(natui_alloc_bench)
  natui_apply_warnings(natui_alloc_bench)
endif()
