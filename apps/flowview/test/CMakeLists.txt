# flowview unit tests (Catch2). Driver-free — no window, no device — but for test_textures.cpp's cases,
# which draw through a real gui::Context and are opt-in behind LAIN_GUI_SMOKE=1, as lain::gui's windowed
# cases are. The flowview they test is the app's own: both test executables link flowview-tested, the
# objects the app links (../CMakeLists.txt), so test_panes.cpp draws the real menu bar and canvas in a
# headless ImGui frame, as rigplan's tests draw its panes.

add_executable(test-flowview
	test_session.cpp
	test_groupnav.cpp
	test_canvasids.cpp
	test_clibinders.cpp
	test_camerafiles.cpp
	test_graphio.cpp
	test_mapscene.cpp
	test_loopscene.cpp
	test_pinkey.cpp
	test_framepattern.cpp
	test_sweep.cpp
	test_valueviews.cpp
	test_catalog.cpp
	test_clone.cpp
	test_payloadscene.cpp
	test_validation.cpp
	test_runner.cpp
	test_runpolicy.cpp
	test_freshness.cpp
	test_runmode.cpp
	test_examples.cpp
	test_cameravertical.cpp
	test_textures.cpp
	test_panes.cpp
	"${CMAKE_CURRENT_SOURCE_DIR}/../examples/src/examples.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/../examples/src/camerafootage.cpp"
)

target_compile_features(test-flowview PRIVATE cxx_std_17)
target_include_directories(test-flowview PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../examples/src")
# The committed examples, which test_examples loads, runs and compares with what the builder writes.
target_compile_definitions(test-flowview PRIVATE LAIN_FLOWVIEW_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../examples")
# Whether this build has a camera backend, so should OFFER the camera kinds: the catalog test holds the
# capability rule to the configuration, both ways, so a build that offers none when it should (or any
# when it cannot) fails rather than quietly passing. Asked of the plugin target: the option alone says
# nothing on a platform with no prebuilt.
if(TARGET lain::camera::opencv)
	target_compile_definitions(test-flowview PRIVATE LAIN_EXPECT_CAMERA_BACKEND=1)
else()
	target_compile_definitions(test-flowview PRIVATE LAIN_EXPECT_CAMERA_BACKEND=0)
endif()
# ... and whether it can refine a rig, which both registration kinds need besides OpenCV's backends.
if(TARGET lain::camera::ceres)
	target_compile_definitions(test-flowview PRIVATE LAIN_EXPECT_CAMERA_REFINER=1)
else()
	target_compile_definitions(test-flowview PRIVATE LAIN_EXPECT_CAMERA_REFINER=0)
endif()
# lain::camera::testing: the camera vertical's footage and truths, the camera tests' own.
target_link_libraries(test-flowview PRIVATE flowview-tested lain::camera::testing lain::testing lain::warnings Catch2::Catch2WithMain)
# The windowed gate reads an env var via std::getenv, which MSVC flags C4996 under /WX.
target_compile_definitions(test-flowview PRIVATE $<$<CXX_COMPILER_ID:MSVC>:_CRT_SECURE_NO_WARNINGS>)
# The windowed cases need a driver, and on macOS the loader finds none unless the vendored MoltenVK ICD
# sits beside the executable. No-op elsewhere.
acm_stage_vulkan_runtime(test-flowview)

# catch_discover_tests RUNS this executable at build time to enumerate its cases, so on Windows a
# missing FFmpeg DLL fails the BUILD rather than the test — stage them beside it.
if(TARGET lain::io::video::ffmpeg)
	lain_ffmpeg_stage_runtime(test-flowview)
endif()
if(TARGET lain::camera::opencv)
	lain_opencv_stage_runtime(test-flowview)
endif()

lain_discover_tests(test-flowview TEST_PREFIX "(flowview) " ${LAIN_TEST_DL_PATHS})

# The synthetic-capture vertical (WORK.md M15 slice 7): the committed example rig plan rendered with
# lain::rigplan::capture on every kind of device the machine offers, then registered and scored through
# flowview's committed register.json and compare-rigs.json, as a user runs them. It renders, so unlike
# test-flowview it needs a device; and it draws M9's board, so it is built only where a board renderer
# is. The flowview it runs is the app's own (flowview-tested, ../CMakeLists.txt).
if(TARGET lain::camera::opencv)
	add_executable(test-flowview-capture
		test_capturevertical.cpp
	)
	target_compile_features(test-flowview-capture PRIVATE cxx_std_17)
	target_compile_definitions(test-flowview-capture PRIVATE
		LAIN_FLOWVIEW_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../examples"
	)
	target_link_libraries(test-flowview-capture PRIVATE
		flowview-tested
		lain::rigplan::testing # the committed rig plan, rendered whole
		lain::render::testing # the devices a [gpu] case draws on
		lain::io::mesh::codecs							 # the meshes a rig plan names, as rigplan render registers them
		lain::testing lain::warnings Catch2::Catch2WithMain
	)

	lain_test_on_devices(test-flowview-capture)
	if(TARGET lain::io::video::ffmpeg)
		lain_ffmpeg_stage_runtime(test-flowview-capture)
	endif()
	lain_opencv_stage_runtime(test-flowview-capture)

	catch_discover_tests(test-flowview-capture TEST_PREFIX "(flowview::capture) " ${LAIN_TEST_DL_PATHS})
endif()
