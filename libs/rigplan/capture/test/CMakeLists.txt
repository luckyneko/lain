# lain::rigplan::capture tests (Catch2). The [gpu] cases write a capture on every kind of device the
# machine offers (gpu.h); the refusal and estimate cases need none. Boards are drawn by a stand-in
# renderer (standinboard.h), so the cases are the same in every build.

add_executable(test-rigplan-capture
	test_capture.cpp
)

target_compile_features(test-rigplan-capture PRIVATE cxx_std_17)
target_link_libraries(test-rigplan-capture PRIVATE
	lain::rigplan::capture lain::rigplan::serialize lain::camera::serialize
	lain::io::image lain::io::image::codecs lain::io::data lain::io::data::codecs lain::io::sequence
	lain::rigplan::testing # the rig plan the rigplan tests share, and the stand-in board renderer
	lain::render::testing  # the devices the cases draw on
	lain::string lain::testing lain::warnings Catch2::Catch2WithMain
)

lain_test_on_devices(test-rigplan-capture)

catch_discover_tests(test-rigplan-capture TEST_PREFIX "(rigplan::capture) " ${LAIN_TEST_DL_PATHS})
