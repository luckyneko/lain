# lain::render tests (Catch2). test_camera.cpp, test_scene.cpp and test_raytable.cpp are pure CPU
# checks. test_renderer.cpp, test_distance.cpp, test_record.cpp and test_capture.cpp draw on every kind
# of device the machine offers (gpu.h): its hardware GPU, and archimedes' CPU device (SwiftShader)
# staged beside the test. They go through the public headers, but for what is private to lain::render
# (src/) and has a rule of its own: a value's checks, a view's clip space, the copies of assets, and the
# ray table, whose own rays test_capture.cpp casts to know what a picture must show.

add_executable(test-render
	test_camera.cpp
	test_scene.cpp
	test_renderer.cpp
	test_distance.cpp
	test_record.cpp
	test_raytable.cpp
	test_capture.cpp
)

target_compile_features(test-render PRIVATE cxx_std_17)
target_include_directories(test-render PRIVATE ../src) # raytable.h, assets.h, ...
target_link_libraries(test-render PRIVATE lain::render lain::camera lain::render::testing lain::task lain::testing lain::warnings Catch2::Catch2WithMain)

# On macOS the loader finds no driver unless the vendored MoltenVK ICD sits beside the executable.
acm_stage_vulkan_runtime(test-render)
# Where the CPU driver is staged beside it, a missing CPU device fails the cases rather than skipping
# them (gpu.h), so a build whose staging broke cannot pass by drawing nothing.
if(ACM_SWIFTSHADER_ICD)
	target_compile_definitions(test-render PRIVATE LAIN_EXPECT_CPU_DEVICE)
endif()

catch_discover_tests(test-render TEST_PREFIX "(render) " ${LAIN_TEST_DL_PATHS})
