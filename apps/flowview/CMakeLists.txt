# flowview — the lain::flow inspector. A thin lain::app client over lain::gui. Links
# lain::flow-example for the smoke scene and archimedes for the GPU texture readback the
# cli-mode dump performs. Vulkan::Loader resolves archimedes' vk* symbols for the
# executable. gui-mode (default) opens a window with the inspector; cli-mode (--headless)
# needs no window and dumps the graph.

# Every source of flowview's but main.cpp, compiled ONCE into an object library that the app and its two
# test executables (test/) link, as rigplan-tested is, so the tests run the one flowview the app is and
# the two cannot drift. An OBJECT library, so every object is linked whether or not something names it.
# Its link libraries are what these sources need, PUBLIC so each consumer inherits them. Driver-free
# unless a window is opened: the panes draw with ImGui, which a headless ImGui frame runs in the tests.
add_library(flowview-tested OBJECT
	src/flowviewapp.cpp
	src/mainwindow.cpp
	src/appcontext.cpp
	src/groupnav.cpp
	src/groupedit.cpp
	src/validation.cpp
	src/session.cpp
	src/previewcache.cpp
	src/runner.cpp
	src/runpolicy.cpp
	src/freshness.cpp
	src/valueviews.cpp
	src/imagecanvas.cpp
	src/imageview.cpp
	src/sequenceview.cpp
	src/panes/menubar.cpp
	src/panes/issuespane.cpp
	src/panes/previewpane.cpp
	src/panes/interfacepane.cpp
	src/panes/inspectorpane.cpp
	src/panes/graphpane.cpp
	src/panes/valuesave.cpp
	src/panes/canvasstate.cpp
	src/panes/statusbar.cpp
	src/canvasids.cpp
	src/parameditors.cpp
	src/scene.cpp
	src/graphio.cpp
	src/framepattern.cpp
	src/runmode.cpp
	src/clibinders.cpp
	src/camerafiles.cpp
	src/canvasstyle.cpp
	src/dump.cpp
)
target_compile_features(flowview-tested PUBLIC cxx_std_17)
target_include_directories(flowview-tested PUBLIC src)
target_link_libraries(flowview-tested
	PUBLIC lain::app lain::core lain::data lain::gui lain::flow lain::flow-example lain::image
		   lain::io lain::io::sequence lain::media::serialize lain::io::image lain::io::image::codecs lain::io::video::codecs
		   lain::flow::serialize lain::io::data::codecs # graph <-> data::Value <-> json
		   lain::camera::flow lain::camera::backends # camera node kinds, and the backends that run them
		   lain::camera::serialize # camera models as files: --imported model.json, and a model output
		   lain::editor # undo, recents, the session file, the unsaved-changes guard
		   lain::string lain::log archimedes Vulkan::Loader
	PRIVATE lain::warnings
)

add_executable(flowview src/main.cpp)
target_compile_features(flowview PRIVATE cxx_std_17)
target_link_libraries(flowview PRIVATE flowview-tested lain::warnings)

# Stage the vendored MoltenVK ICD next to the binary (macOS; no-op elsewhere) so
# acm::useStagedVulkanRuntime() finds it and acm::Instance creation succeeds without a
# system Vulkan install or a hand-set VK_ICD_FILENAMES. Without this the loader finds no
# driver, the instance is invalid, and gui-mode trips GLFW's null-instance assert.
acm_stage_vulkan_runtime(flowview)

# Same problem, other dependency: Windows has no rpath, so with the FFmpeg plugin built its DLLs
# must sit beside the executable or flowview will not start. The video test executables already
# stage them; flowview links lain::io::video::codecs too and was missing it. Asked of the plugin
# TARGET, not the option: the option is only what was wanted, and a platform with no prebuilt
# builds no plugin (and defines no staging function) however it is set.
if(TARGET lain::io::video::ffmpeg)
	lain_ffmpeg_stage_runtime(flowview)
endif()
# And the OpenCV DLLs, for the camera backend.
if(TARGET lain::camera::opencv)
	lain_opencv_stage_runtime(flowview)
endif()

# And the loader itself, for the same reason: on Windows it is vulkan-1.dll, which the executable
# resolves by name from its own directory. DL_PATHS answers this for the test binaries; an app that
# ships has to carry it.
if(WIN32)
	add_custom_command(TARGET flowview POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:Vulkan::Loader>" "$<TARGET_FILE_DIR:flowview>"
		COMMENT "Staging the Vulkan loader beside flowview")
endif()

# flowview-examples writes the example documents in examples/, and with --data the data sets they
# read. It is BUILT with everything, so every platform keeps compiling it, but only RUN through
# `examples` (documents) or `examples-data` (documents and data), which mirror `format`: commit what
# they wrote. The example test holds the committed documents to what this builds, as `format-check`
# holds sources to the formatter. With --camera-footage <folder> it draws the camera examples' footage
# instead (`camera-footage`, into the build folder), which is never committed.
add_executable(flowview-examples
	examples/src/main.cpp
	examples/src/examples.cpp
	examples/src/datagen.cpp
	examples/src/camerafootage.cpp
	src/graphio.cpp
	src/scene.cpp
)
target_compile_features(flowview-examples PRIVATE cxx_std_17)
target_include_directories(flowview-examples PRIVATE src examples/src)
# The footage is drawn by lain::camera::testing's synthetic footage and textured scene, the camera
# verticals' own, through camerafootage.cpp, which the verticals compile too. Only the headers that need
# no test framework, since this is built with the apps whether or not the tests are.
target_link_libraries(flowview-examples
	PRIVATE lain::core lain::data lain::flow lain::flow-example lain::flow::serialize lain::image lain::io
			lain::io::sequence lain::media::serialize lain::io::image lain::io::image::codecs lain::io::video::codecs
			lain::io::data::codecs lain::camera::flow lain::camera::backends lain::camera::serialize
			lain::camera::testing lain::task
			lain::string lain::log lain::warnings
)
if(TARGET lain::io::video::ffmpeg)
	lain_ffmpeg_stage_runtime(flowview-examples)
endif()
if(TARGET lain::camera::opencv)
	lain_opencv_stage_runtime(flowview-examples)
endif()

add_custom_target(examples
	COMMAND flowview-examples "${CMAKE_CURRENT_SOURCE_DIR}/examples"
	COMMENT "Writing the example documents in apps/flowview/examples"
	VERBATIM)
add_custom_target(examples-data
	COMMAND flowview-examples "${CMAKE_CURRENT_SOURCE_DIR}/examples" --data
	COMMENT "Writing the example documents and their data in apps/flowview/examples"
	VERBATIM)
add_custom_target(camera-footage
	COMMAND flowview-examples --camera-footage "${CMAKE_BINARY_DIR}/camera-footage"
	COMMENT "Drawing the camera examples' footage in ${CMAKE_BINARY_DIR}/camera-footage"
	VERBATIM)

if(LAIN_BUILD_TESTING)
	add_subdirectory(test)
endif()
