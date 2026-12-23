# lain::rigplan — rig design's model (WORK.md M15, ADR-0029): the specifications a rig is built from,
# the rig plan, and the realisation a synthetic capture renders. Everything that decides what a
# capture MEANS lives here, with no GPU and no document format: serialization is lain::rigplan::
# serialize's, rendering lain::render's.

# The target is lain_rigplan, not rigplan, since apps/rigplan is the executable of that name.
add_library(lain_rigplan STATIC
	src/specification.cpp
	src/rigplan.cpp
	src/realisation.cpp
	src/environment.cpp
	src/sensor.cpp
	src/mover.cpp
	src/truth.cpp
)
add_library(lain::rigplan ALIAS lain_rigplan)

target_compile_features(lain_rigplan PUBLIC cxx_std_17)
target_include_directories(lain_rigplan PUBLIC include)
target_link_libraries(lain_rigplan
	PUBLIC lain::camera lain::core lain::image lain::math lain::media
	PRIVATE lain::string lain::warnings
)

# The sensor model's codes must be the same on every machine (ADR-0029), so its arithmetic is one IEEE
# operation at a time: no fused multiply-add, which clang emits for a * b + c on arm64 and not on
# x86-64. MSVC's default /fp:precise does not contract.
set_source_files_properties(src/sensor.cpp PROPERTIES
	COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-ffp-contract=off>"
)

add_subdirectory(serialize) # rig plans and catalogues as documents

# What draws a rig plan, only where the renderer was built: the root adds libs/render before this
# directory, so its target can be asked for here.
if(TARGET lain::render)
	add_subdirectory(scene)   # a rig plan as a render scene, and the visibility map
	add_subdirectory(capture) # a rig plan's synthetic capture written to disk
endif()

# testing links scene and capture, and asks for no renderer: the root builds one wherever it builds tests.
if(LAIN_BUILD_TESTING)
	add_subdirectory(testing) # what tests of rig plans share (testing/CMakeLists.txt)
	add_subdirectory(test)
endif()
