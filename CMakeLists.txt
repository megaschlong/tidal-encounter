cmake_minimum_required(VERSION 3.22)
project(quiet-galaxy VERSION 5.11.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Quick Qml ShaderTools)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)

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
set(svert_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/star.vert.qsb")
set(sfrag_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/star.frag.qsb")
set(skybgv_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/skybg.vert.qsb")
set(skybgf_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/skybg.frag.qsb")
set(skystv_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/skystar.vert.qsb")
set(skystf_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/skystar.frag.qsb")
set(nvert_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/nebula.vert.qsb")
set(nfrag_qsb "${CMAKE_CURRENT_BINARY_DIR}/qsb/nebula.frag.qsb")
add_custom_command(OUTPUT "${pvert_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${pvert_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle.vert"
    DEPENDS shaders/particle.vert VERBATIM)
add_custom_command(OUTPUT "${pfrag_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${pfrag_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle.frag"
    DEPENDS shaders/particle.frag VERBATIM)
# One-pixel stars, drawn as GPU vertex-pull points
add_custom_command(OUTPUT "${svert_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${svert_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/star.vert"
    DEPENDS shaders/star.vert VERBATIM)
add_custom_command(OUTPUT "${sfrag_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${sfrag_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/star.frag"
    DEPENDS shaders/star.frag VERBATIM)
# Fast background sky (baked haze + far galaxies + GPU vertex-pull sky stars)
add_custom_command(OUTPUT "${skybgv_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${skybgv_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skybg.vert"
    DEPENDS shaders/skybg.vert VERBATIM)
add_custom_command(OUTPUT "${skybgf_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${skybgf_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skybg.frag"
    DEPENDS shaders/skybg.frag shaders/skyfield.glsl VERBATIM)
add_custom_command(OUTPUT "${skystv_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${skystv_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skystar.vert"
    DEPENDS shaders/skystar.vert shaders/skyfield.glsl VERBATIM)
add_custom_command(OUTPUT "${skystf_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${skystf_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skystar.frag"
    DEPENDS shaders/skystar.frag VERBATIM)
# The nebula's node is small enough for the renderer to merge into a batch,
# which needs the batchable vertex shader variant (-b).
add_custom_command(OUTPUT "${nvert_qsb}"
    COMMAND Qt6::qsb -b --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${nvert_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/nebula.vert"
    DEPENDS shaders/nebula.vert VERBATIM)
add_custom_command(OUTPUT "${nfrag_qsb}"
    COMMAND Qt6::qsb --glsl "100 es,120,150" --hlsl 50 --msl 12
        -o "${nfrag_qsb}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/nebula.frag"
    DEPENDS shaders/nebula.frag VERBATIM)

# Native C++17 3D N-body physics QML plugin (org.saxon.galaxy)
add_library(galaxysimplugin SHARED
    sim/SimEngine.h
    sim/SimEngine.cpp
    sim/Satellites.cpp
    sim/VecMath.h
    sim/AudioCapture.h
    sim/AudioCapture.cpp
    sim/AudioPulse.h
    sim/AudioPulse.cpp
    sim/SkyRenderer.h
    sim/SkyRenderer.cpp
    sim/WindowNebula.h
    sim/WindowNebula.cpp
    sim/GalaxySimItem.h
    sim/GalaxySimItem.cpp
    sim/Plugin.cpp
)
target_compile_options(galaxysimplugin PRIVATE -O3)
target_link_libraries(galaxysimplugin PRIVATE Qt6::Quick Qt6::Qml PkgConfig::PIPEWIRE)
qt_add_resources(galaxysimplugin "galaxysim_shaders"
    PREFIX "/galaxysim"
    BASE "${CMAKE_CURRENT_BINARY_DIR}/qsb"
    FILES "${pvert_qsb}" "${pfrag_qsb}" "${svert_qsb}" "${sfrag_qsb}"
          "${skybgv_qsb}" "${skybgf_qsb}" "${skystv_qsb}" "${skystf_qsb}"
          "${nvert_qsb}" "${nfrag_qsb}"
)

# Put the plugin inside the wallpaper package (contents/ui/sim), where Galaxy.qml
# imports it by relative path. That way the package is complete on its own and a
# KDE Store install ("Get New Plugins...") brings the simulation with it.
set(GALAXY_PLUGIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/package/contents/ui/sim")
add_custom_command(TARGET galaxysimplugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${GALAXY_PLUGIN_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:galaxysimplugin>" "${GALAXY_PLUGIN_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/sim/qmldir" "${GALAXY_PLUGIN_DIR}/qmldir"
)

# Standalone preview/capture tool
qt_add_executable(galaxy-preview tools/preview.cpp)
target_link_libraries(galaxy-preview PRIVATE Qt6::Quick)
# --frame-log reads the GPU's timestamps through QRhi, whose header ships with
# Qt's private modules; without them the option only counts frames.
find_package(Qt6 QUIET OPTIONAL_COMPONENTS GuiPrivate)
if(TARGET Qt6::GuiPrivate)
    target_link_libraries(galaxy-preview PRIVATE Qt6::GuiPrivate)
    target_compile_definitions(galaxy-preview PRIVATE GALAXY_GPU_TIMING)
endif()
add_dependencies(galaxy-preview galaxysimplugin galaxy-sky-shader)

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "$ENV{HOME}/.local" CACHE PATH "Installation prefix" FORCE)
endif()
include(GNUInstallDirs)
install(DIRECTORY package/ DESTINATION "${CMAKE_INSTALL_DATADIR}/plasma/wallpapers/org.saxon.galaxy")
install(TARGETS galaxy-preview RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
