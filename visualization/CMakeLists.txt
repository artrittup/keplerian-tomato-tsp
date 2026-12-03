find_package(OpenGL REQUIRED)
find_package(glfw3 3.4 CONFIG REQUIRED)

set(KTTSP_GLAD_SOURCE_DIR "" CACHE PATH "Directory containing the GLAD 2 OpenGL 3.3 core loader")
if(NOT KTTSP_GLAD_SOURCE_DIR OR
   NOT EXISTS "${KTTSP_GLAD_SOURCE_DIR}/src/gl.c" OR
   NOT EXISTS "${KTTSP_GLAD_SOURCE_DIR}/include/glad/gl.h")
    message(FATAL_ERROR "Set KTTSP_GLAD_SOURCE_DIR to the generated GLAD 2 loader. See docs/opengl-setup.md.")
endif()

enable_language(C)
add_library(kttsp_glad STATIC "${KTTSP_GLAD_SOURCE_DIR}/src/gl.c")
target_include_directories(kttsp_glad SYSTEM PUBLIC "${KTTSP_GLAD_SOURCE_DIR}/include")

add_executable(kttsp_visualization_smoke Smoke.cpp)
target_compile_features(kttsp_visualization_smoke PRIVATE cxx_std_17)
target_link_libraries(kttsp_visualization_smoke PRIVATE glfw kttsp_glad OpenGL::GL)

if(BUILD_TESTING)
    add_test(NAME opengl_visualization_smoke COMMAND kttsp_visualization_smoke --verify)
    set_tests_properties(opengl_visualization_smoke PROPERTIES LABELS graphics TIMEOUT 20)
endif()
