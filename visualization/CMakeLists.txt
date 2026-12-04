add_library(kttsp_orbit_scene STATIC OrbitScene.cpp MissionTimeline.cpp)
target_include_directories(kttsp_orbit_scene PRIVATE ../include)

if(BUILD_TESTING)
    add_executable(mission_timeline_tests MissionTimelineTests.cpp)
    target_link_libraries(mission_timeline_tests PRIVATE kttsp_orbit_scene)
    add_test(NAME mission_timeline COMMAND mission_timeline_tests)
endif()

if(KTTSP_ENABLE_ORBIT_EXPORTER)
    add_executable(kttsp_export_orbits ExportOrbits.cpp MissionExport.cpp ../src/Problem.cpp)
    target_link_libraries(kttsp_export_orbits PRIVATE kttsp_orbit_scene solution_evaluator solution_file
                                                     Keplerian_toolbox::keplerian_toolbox)
    if(WIN32)
        copy_pykep_runtime(kttsp_export_orbits)
    endif()
    if(BUILD_TESTING)
        add_test(NAME orbit_scene_reference COMMAND "${CMAKE_COMMAND}"
            "-DEXPORTER=$<TARGET_FILE:kttsp_export_orbits>"
            "-DINSTANCE=${PROJECT_SOURCE_DIR}/data/easy.kttsp"
            "-DSCENE=${CMAKE_CURRENT_BINARY_DIR}/easy-reference-test.orbits"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/TestOrbitExport.cmake")
        add_test(NAME mission_scene_reference COMMAND "${CMAKE_COMMAND}"
            "-DEXPORTER=$<TARGET_FILE:kttsp_export_orbits>"
            "-DINSTANCE=${PROJECT_SOURCE_DIR}/data/easy.kttsp"
            "-DSOLUTION=${PROJECT_SOURCE_DIR}/tests/fixtures/cpu-easy-fragment-seed7-earliest.sol"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/mission-reference-test"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/TestMissionExport.cmake")
    endif()
endif()

if(NOT KTTSP_ENABLE_OPENGL_VISUALIZATION)
    return()
endif()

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
add_executable(kttsp_orbit_viewer MissionView.cpp Hud.cpp)
target_link_libraries(kttsp_orbit_viewer PRIVATE kttsp_orbit_scene glfw kttsp_glad OpenGL::GL)

set(KTTSP_IMGUI_SOURCE_DIR "" CACHE PATH "Optional local Dear ImGui 1.92.9b source for the mission interface")
if(KTTSP_IMGUI_SOURCE_DIR)
    file(STRINGS "${KTTSP_IMGUI_SOURCE_DIR}/imgui.h" imgui_version
         REGEX "^#define IMGUI_VERSION[ 	]+\"1[.]92[.]9b\"$")
    if(NOT imgui_version)
        message(FATAL_ERROR "Use pinned Dear ImGui 1.92.9b for KTTSP_IMGUI_SOURCE_DIR")
    endif()
    set(imgui "${KTTSP_IMGUI_SOURCE_DIR}")
    add_library(kttsp_imgui STATIC "${imgui}/imgui.cpp" "${imgui}/imgui_draw.cpp"
        "${imgui}/imgui_tables.cpp" "${imgui}/imgui_widgets.cpp"
        "${imgui}/backends/imgui_impl_glfw.cpp" "${imgui}/backends/imgui_impl_opengl3.cpp")
    target_include_directories(kttsp_imgui SYSTEM PUBLIC "${imgui}" "${imgui}/backends")
    target_link_libraries(kttsp_imgui PRIVATE glfw OpenGL::GL ${CMAKE_DL_LIBS})
    target_sources(kttsp_orbit_viewer PRIVATE MissionInterface.cpp)
    target_compile_definitions(kttsp_orbit_viewer PRIVATE KTTSP_HAS_MISSION_INTERFACE)
    target_link_libraries(kttsp_orbit_viewer PRIVATE kttsp_imgui)
endif()

if(BUILD_TESTING)
    add_test(NAME opengl_visualization_smoke COMMAND kttsp_visualization_smoke --verify)
    set_tests_properties(opengl_visualization_smoke PROPERTIES LABELS graphics TIMEOUT 20)
    set(KTTSP_ORBIT_TEST_SCENE "" CACHE FILEPATH "Optional exported ESA easy scene for interactive-desktop CTest")
    if(KTTSP_ORBIT_TEST_SCENE)
        add_test(NAME opengl_orbit_viewer COMMAND kttsp_orbit_viewer "${KTTSP_ORBIT_TEST_SCENE}" --verify)
        set_tests_properties(opengl_orbit_viewer PROPERTIES LABELS graphics TIMEOUT 20)
    endif()
    set(KTTSP_MISSION_TEST_SCENE "" CACHE FILEPATH "Optional exported ESA easy mission scene for graphics CTest")
    if(KTTSP_MISSION_TEST_SCENE)
        add_test(NAME opengl_mission_transfers COMMAND kttsp_orbit_viewer "${KTTSP_MISSION_TEST_SCENE}" --verify)
        set_tests_properties(opengl_mission_transfers PROPERTIES LABELS graphics TIMEOUT 30)
        if(KTTSP_IMGUI_SOURCE_DIR)
            add_test(NAME opengl_mission_interface COMMAND kttsp_orbit_viewer "${KTTSP_MISSION_TEST_SCENE}" --verify-interface)
            set_tests_properties(opengl_mission_interface PROPERTIES LABELS graphics TIMEOUT 30)
        endif()
    endif()
endif()
