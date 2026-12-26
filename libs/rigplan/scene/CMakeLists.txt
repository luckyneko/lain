# lain::rigplan::scene — a rig plan as lain::render draws it (WORK.md M15 slice 3c): its assets loaded
# once, and its realisation at a frame turned into a render scene; and the visibility map counted over
# what of it never moves (slice 9g). A separate target, so lain::rigplan
# stays free of the GPU and of io; libs/rigplan adds it only where lain::render, which it needs, was
# built.
#
# Its namespace is lain::rigplan, as lain::rigplan::serialize's is, and its headers are
# <lain/rigplan/scene/...>.

add_library(rigplan-scene STATIC
	src/sceneassets.cpp
	src/surfaces.cpp
	src/assetkeys.cpp
	src/planmeshes.cpp
	src/boardsheet.cpp
	src/heldassets.cpp
	src/scenebuild.cpp
	src/scene.cpp
	src/distancecube.cpp
	src/visibility.cpp
)
add_library(lain::rigplan::scene ALIAS rigplan-scene)

target_compile_features(rigplan-scene PUBLIC cxx_std_17)
target_include_directories(rigplan-scene PUBLIC include)
target_link_libraries(rigplan-scene
	PUBLIC lain::rigplan lain::render lain::mesh lain::image
	PRIVATE lain::io::image lain::io::mesh # the pictures and meshes a plan names
	PRIVATE lain::log					   # the untagged picture taken as sRGB
	PRIVATE lain::string lain::warnings
)

if(LAIN_BUILD_TESTING)
	add_subdirectory(test)
endif()
