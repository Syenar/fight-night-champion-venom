target_include_directories(rexgpu-xenos BEFORE PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/include-overlay-0"
    "${CMAKE_CURRENT_LIST_DIR}/include-overlay-1"
    "${CMAKE_CURRENT_LIST_DIR}/include-overlay-2"
    "${CMAKE_CURRENT_LIST_DIR}/include-overlay-3")
set_source_files_properties(d3d12/render_target_cache.cpp PROPERTIES INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_LIST_DIR}/per-file-include-0;${CMAKE_CURRENT_LIST_DIR}/per-file-include-1;${CMAKE_CURRENT_LIST_DIR}/per-file-include-2")
set_source_files_properties(d3d12/texture_cache.cpp PROPERTIES INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_LIST_DIR}/per-file-include-0")
# Venom v0.1.7 depth-based SBS: build these objects exactly like the qualified
# research objects (phase j, phase 2 DIBR, -O1, same forced-include target header).
set_source_files_properties(d3d12/command_processor.cpp PROPERTIES
    COMPILE_DEFINITIONS "VENOM_SBS_DEPTH_PHASE=2")
set_source_files_properties(d3d12/command_processor.cpp d3d12/render_target_cache.cpp
    d3d12/texture_cache.cpp d3d12/deferred_command_list.cpp PROPERTIES
    SKIP_PRECOMPILE_HEADERS ON
    COMPILE_FLAGS "-O1 -Xclang -include -Xclang \"${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/rexgpu-xenos.dir/cmake_pch.hxx\"")
