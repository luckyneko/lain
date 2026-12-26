# lain::rigplan::scene tests (Catch2). test_scene.cpp checks the scene on the CPU, writing a picture
# and a mesh clip to scratch paths where an asset must load; test_scenerender.cpp draws one on the first
# device archimedes ranks, and SKIPs where there is none. test_scenecast.cpp asks the still scene what
# a camera's ray met, on the CPU. test_distancecube.cpp fills a camera's distance cube by hand, and
# test_visibility.cpp counts the visibility map over distances it casts on the CPU, and once over what a
# distance render (render::Target::Kind::Distance) draws.

add_executable(test-rigplan-scene
	test_scene.cpp
	test_sceneassets.cpp
	test_scenerender.cpp
	test_scenecast.cpp
	test_visibility.cpp
	test_distancecube.cpp
)

target_compile_features(test-rigplan-scene PRIVATE cxx_std_17)
target_link_libraries(test-rigplan-scene PRIVATE
	lain::rigplan::scene
	lain::io::image lain::io::image::codecs lain::io::mesh lain::io::mesh::codecs
	lain::rigplan::testing # the rig plan the rigplan tests share, and what a camera's ray met (test_scenecast.cpp)
	lain::render::testing  # the devices the render cases draw on
	lain::testing lain::warnings Catch2::Catch2WithMain
)

lain_test_on_devices(test-rigplan-scene)

catch_discover_tests(test-rigplan-scene TEST_PREFIX "(rigplan::scene) " ${LAIN_TEST_DL_PATHS})

# A board mover, drawn by a stand-in board renderer: an executable of its own, since a renderer
# registry only grows and test-rigplan-scene's must stay empty (a board with no renderer is named).
add_executable(test-rigplan-scene-board
	test_sceneboard.cpp
)
target_compile_features(test-rigplan-scene-board PRIVATE cxx_std_17)
target_link_libraries(test-rigplan-scene-board PRIVATE
	lain::rigplan::scene lain::rigplan::testing lain::render::testing lain::testing lain::warnings Catch2::Catch2WithMain
)
lain_test_on_devices(test-rigplan-scene-board)
catch_discover_tests(test-rigplan-scene-board TEST_PREFIX "(rigplan::scene) " ${LAIN_TEST_DL_PATHS})
