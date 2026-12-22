# lain::render tests (Catch2). test_camera.cpp, test_scene.cpp and test_raytable.cpp are pure CPU
# checks. test_renderer.cpp, test_distance.cpp, test_record.cpp, test_draw.cpp and test_capture.cpp draw
# on every kind of device the machine offers (gpu.h): its hardware GPU, and archimedes' CPU device
# (SwiftShader) staged beside the test. They go through the public headers, but for what is private to
# lain::render (src/) and has a rule of its own: a value's checks, a view's clip space, the copies of
# assets, and the ray table, whose own rays test_capture.cpp casts to know what a picture must show.

add_executable(test-render
	test_camera.cpp
	test_scene.cpp
	test_renderer.cpp
	test_distance.cpp
	test_record.cpp
	test_draw.cpp
	test_raytable.cpp
	test_capture.cpp
)

target_compile_features(test-render PRIVATE cxx_std_17)
target_include_directories(test-render PRIVATE ../src) # raytable.h, assets.h, ...
target_link_libraries(test-render PRIVATE lain::render lain::camera lain::render::testing lain::task lain::testing lain::warnings Catch2::Catch2WithMain)

lain_test_on_devices(test-render)

catch_discover_tests(test-render TEST_PREFIX "(render) " ${LAIN_TEST_DL_PATHS})
