# The mesh codec plugins + the generated aggregator (WORK.md M15 slice 2c).
#
# Each <fmt>/ subdir is a swappable codec satellite that, when its opt-out option is on, appends its
# alias-target/namespace to the global LAIN_MESH_CODECS list. lain_add_codec_aggregator() then generates
# lain::io::mesh::codecs — one target that links the enabled set and exposes registerMeshCodecs().
# Membership is build-discovered, so a new plugins/io/mesh/<fmt>/ folder joins the aggregator with no
# edit here beyond its add_subdirectory guard. Mirrors plugins/io/data.

option(LAIN_IO_MESH_OBJ "Build the OBJ / MTL mesh codec plugin (tinyobjloader)" ON)
if(LAIN_IO_MESH_OBJ)
	add_subdirectory(obj)
endif()
add_feature_info(LAIN_IO_MESH_OBJ "TARGET lain::io::mesh::obj" "OBJ / MTL mesh codec (tinyobjloader)")

include(lainCodecAggregator)
lain_add_codec_aggregator(mesh)

if(LAIN_BUILD_TESTING)
	add_subdirectory(test)
endif()
