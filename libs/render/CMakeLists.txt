# lain::render — the raster renderer over archimedes (WORK.md M15, ADR-0028): a scene of meshes,
# materials and lights, seen by a camera of any lain::camera model, into a target that holds light, how
# far it sees, or a display a pane shows, with a list of marks drawn over it. It knows nothing of rig
# plans; a rig plan's realisation at one frame is turned into a scene elsewhere.
#
# Its GLSL is compiled at build time and embedded by archimedes' acm_embed_shaders, so nothing is
# staged beside an executable that links it.

add_library(render STATIC
	src/checks.cpp
	src/camera.cpp
	src/draw.cpp
	src/target.cpp
	src/view.cpp
	src/raytable.cpp
	src/modelrays.cpp
	src/assets.cpp
	src/sceneprogram.cpp
	src/markprogram.cpp
	src/remapprogram.cpp
	src/scenedrawing.cpp
	src/markdrawing.cpp
	src/remapdrawing.cpp
	src/renderer.cpp
)
add_library(lain::render ALIAS render)

acm_embed_shaders(render NAMESPACE lain::render SHADERS
	shaders/scene.vert
	shaders/scene.frag
	shaders/distance.frag
	shaders/line.vert
	shaders/line.frag
	shaders/triangle.vert
	shaders/triangle.frag
	shaders/grid.vert
	shaders/grid.frag
	shaders/remap.comp
	shaders/resolve.vert
	shaders/resolve.frag
	INCLUDES shaders/frame.glsl shaders/encode.glsl shaders/object.glsl shaders/mark.glsl shaders/hidden.glsl shaders/resolve.glsl shaders/shared.glsl
)

target_compile_features(render PUBLIC cxx_std_17)
target_include_directories(render PUBLIC include)
target_link_libraries(render
	PUBLIC archimedes  # acm::Device, which a renderer is made on (renderer.h)
	PUBLIC lain::camera # what a scene is seen through (camera.h)
	PUBLIC lain::image lain::math lain::mesh
	PRIVATE lain::string lain::task lain::warnings # lain::task: a model's ray table is built on the process pool (src/modelrays.h)
)

if(LAIN_BUILD_TESTING)
	add_subdirectory(testing) # what tests drawing through the renderer share (testing/CMakeLists.txt)
	add_subdirectory(test)
endif()
