# lain::image tests (Catch2). Pure unit — no driver, no sleeps.

add_executable(test-image
	test_image.cpp
	test_color.cpp
	test_colormath.cpp
	test_transfercurve.cpp
	test_imageview.cpp
	test_traverse.cpp
	test_convert.cpp
	test_operations.cpp
	test_procedural.cpp
)

target_compile_features(test-image PRIVATE cxx_std_17)
target_link_libraries(test-image PRIVATE lain::image lain::warnings Catch2::Catch2WithMain)

catch_discover_tests(test-image TEST_PREFIX "(image) ")

# What converting an image costs in memory, counted by replacing the global aligned operator new and
# delete, which every image's buffer goes through: a replacement is the whole program's, so it is an
# executable of its own.
add_executable(test-image-memory test_convertmemory.cpp)
target_compile_features(test-image-memory PRIVATE cxx_std_17)
target_link_libraries(test-image-memory PRIVATE lain::image lain::warnings Catch2::Catch2WithMain)
catch_discover_tests(test-image-memory TEST_PREFIX "(image) ")
