# lain::render — the raster renderer over archimedes (WORK.md M15, ADR-0028): a render scene of
# meshes, materials and lights, seen by a camera (a pinhole, or a camera model through its ray table) into a
# target that holds light, how far it sees (for the visibility map), or a display a pane shows with an
# overlay of strokes and grids over it. It knows nothing of rig plans; a rig plan's realisation at one
# frame is turned into a render scene elsewhere.
#
# Its GLSL is compiled at build time and embedded by archimedes' acm_embed_shaders, so nothing is
# staged beside an executable that links it.

add_library(render STATIC
	src/checks.cpp
	src/scene.cpp
	src/camera.cpp
	src/overlay.cpp
	src/raytable.cpp
	src/target.cpp
	src/assets.cpp
	src/sceneprogram.cpp
	src/markprogram.cpp
	src/captureprogram.cpp
	src/scenebinding.cpp
	src/markbinding.cpp
	src/capturebinding.cpp
	src/renderer.cpp
)
add_library(lain::render ALIAS render)

acm_embed_shaders(render NAMESPACE lain::render SHADERS
	shaders/scene.vert
	shaders/scene.frag
	shaders/distance.frag
	shaders/strokes.vert
	shaders/strokes.frag
	shaders/grid.vert
	shaders/grid.frag
	shaders/capture.comp
	shaders/resolve.vert
	shaders/resolve.frag
	INCLUDES shaders/frame.glsl shaders/encode.glsl shaders/object.glsl shaders/grid.glsl shaders/overlay.glsl shaders/resolve.glsl
)

target_compile_features(render PUBLIC cxx_std_17)
target_include_directories(render PUBLIC include)
target_link_libraries(render
	PUBLIC archimedes  # acm::Device, which a renderer is made on (renderer.h)
	PUBLIC lain::camera # a pinhole's intrinsics and image, and a capture's camera model (camera.h)
	PUBLIC lain::image lain::math lain::mesh
	PRIVATE lain::string lain::task lain::warnings # lain::task: a model's ray table is built on the process pool (src/assets.h)
)

if(LAIN_BUILD_TESTING)
	add_subdirectory(testing) # what tests drawing through the renderer share (testing/CMakeLists.txt)
	add_subdirectory(test)
endif()
