
cmake_minimum_required(VERSION 3.20)

project(IllusionLab3D LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# GLFW library
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(external/glfw)

# GLAD library
add_library(glad STATIC
    external/glad/generated/src/gl.c
)
target_include_directories(glad PUBLIC
    external/glad/generated/include
)

# OpenGL
find_package(OpenGL REQUIRED)

# Dear ImGui library
# Expected layout:
# external/imgui/
#   imgui.cpp, imgui_draw.cpp, imgui_tables.cpp, imgui_widgets.cpp
#   imgui.h, imconfig.h, imgui_internal.h, ...
#   backends/imgui_impl_glfw.cpp, backends/imgui_impl_glfw.h
#   backends/imgui_impl_opengl3.cpp, backends/imgui_impl_opengl3.h
add_library(imgui STATIC
    external/imgui/imgui.cpp
    external/imgui/imgui_draw.cpp
    external/imgui/imgui_tables.cpp
    external/imgui/imgui_widgets.cpp
    external/imgui/backends/imgui_impl_glfw.cpp
    external/imgui/backends/imgui_impl_opengl3.cpp
)

target_include_directories(imgui PUBLIC
    external/imgui
    external/imgui/backends
)

target_link_libraries(imgui PUBLIC
    glfw
    OpenGL::GL
)

# Main application
add_executable(IllusionLab3D
    src/main.cpp
    src/Camera.cpp
)

target_include_directories(IllusionLab3D PRIVATE
    include
    external/glm
    external/imgui
    external/imgui/backends
)

target_link_libraries(IllusionLab3D PRIVATE
    glfw
    glad
    imgui
    OpenGL::GL
)
