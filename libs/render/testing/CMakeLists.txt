# lain::render::testing — what tests that draw through lain::render share, header-only: the devices a
# [gpu] case draws on (gpu.h), one strongly distorted camera per distortion model (testcameras.h), a
# small scene with an undistorted camera seeing it and what a picture's pixel holds (testscene.h), and a
# renderer on that device with a scene drawn and read back (rendered.h). One target, so a test names what
# it uses by its <lain/render/testing/...> path instead of reaching into libs/render/test by directory.
#
# Built with the tests only, so every header may assert through Catch2. LAIN_EXPECT_CPU_DEVICE (gpu.h)
# stays each executable's own (lain_test_on_devices), since it is true only of one that stages the CPU
# driver beside itself.

add_library(render-testing INTERFACE)
add_library(lain::render::testing ALIAS render-testing)

target_compile_features(render-testing INTERFACE cxx_std_17)
target_include_directories(render-testing INTERFACE include)
target_link_libraries(render-testing
	INTERFACE lain::render							# a scene, a camera seeing it, and what draws them
	INTERFACE lain::camera lain::image lain::mesh	# the cameras, colours and meshes they are made of
	INTERFACE archimedes							# the devices a [gpu] case draws on (gpu.h)
	INTERFACE Catch2::Catch2
)
