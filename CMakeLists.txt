cmake_minimum_required(VERSION 3.22)
project(quiet-galaxy VERSION 5.0.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Quick Qml ShaderTools)

# Compile sky fragment shader into the Plasma wallpaper package
set(sky_qsb "${CMAKE_CURRENT_SOURCE_DIR}/package/contents/ui/sky.frag.qsb")
add_custom_command(OUTPUT "${sky_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${sky_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.frag"
    DEPENDS shaders/sky.frag VERBATIM)
add_custom_target(galaxy-sky-shader ALL DEPENDS "${sky_qsb}")

# Compile particle shaders for the C++ Qt Quick Scene Graph physics plugin
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/qsb")
set(pvert_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/particle.vert.qsb")
set(pfrag_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/particle.frag.qsb")
add_custom_command(OUTPUT "${pvert_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${pvert_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle.vert"
    DEPENDS shaders/particle.vert VERBATIM)
add_custom_command(OUTPUT "${pfrag_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${pfrag_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle.frag"
    DEPENDS shaders/particle.frag VERBATIM)

# Native C++17 3D N-body physics QML plugin (org.saxon.galaxy)
add_library(galaxysimplugin SHARED
    sim/SimEngine.h
    sim/SimEngine.cpp
    sim/Satellites.cpp
    sim/VecMath.h
    sim/GalaxySimItem.h
    sim/GalaxySimItem.cpp
    sim/Plugin.cpp
)
target_compile_options(galaxysimplugin PRIVATE -O3)
target_link_libraries(galaxysimplugin PRIVATE Qt6::Quick Qt6::Qml)
qt_add_resources(galaxysimplugin "galaxysim_shaders"
    PREFIX "/galaxysim"
    BASE "${CMAKE_CURRENT_BINARY_DIR}/qsb"
    FILES "${pvert_qsb}" "${pfrag_qsb}"
)

# Install plugin + qmldir to user QML import path so plasmashell loads it natively
set(qml_plugin_dir "$ENV{HOME}/.local/lib64/qml/org/saxon/galaxy")
add_custom_command(TARGET galaxysimplugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${qml_plugin_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:galaxysimplugin>" "${qml_plugin_dir}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/sim/qmldir" "${qml_plugin_dir}/qmldir"
)

# Standalone preview/capture tool
qt_add_executable(galaxy-preview tools/preview.cpp)
target_link_libraries(galaxy-preview PRIVATE Qt6::Quick)
add_dependencies(galaxy-preview galaxysimplugin galaxy-sky-shader)

install(DIRECTORY package/ DESTINATION "$ENV{HOME}/.local/share/plasma/wallpapers/org.saxon.galaxy")
install(TARGETS galaxy-preview RUNTIME DESTINATION "$ENV{HOME}/.local/bin")
