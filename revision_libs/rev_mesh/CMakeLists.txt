cmake_minimum_required(VERSION 3.20)
project(rev_mesh)

add_library(rev_mesh STATIC
    src/mesh.cpp
    src/mesh_shadow.cpp
)

target_include_directories(rev_mesh PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(rev_mesh PRIVATE
    opengl32
    rev_shader
    rev_runtime
)

if(HIMYM_3D_PIPELINE STREQUAL "HIGH_DETAIL")
    target_compile_definitions(rev_mesh PRIVATE HIMYM_HIGH_DETAIL_RENDER)
endif()

if(HIMYM_CRINKLER_EXECUTABLE)
    target_compile_definitions(rev_mesh PRIVATE HIMYM_CRINKLER_BUILD)
endif()

# Size optimization
if(MSVC)
    target_compile_options(rev_mesh PRIVATE /W4)
else()
    target_compile_options(rev_mesh PRIVATE -Wall -Wextra)
endif()
