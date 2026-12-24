# The serialization codec plugins + the generated aggregator.
#
# Each <fmt>/ subdir is a swappable codec satellite that, when its opt-out option is on, appends its
# alias-target/namespace to the global LAIN_DATA_CODECS list. lain_add_codec_aggregator() then generates
# lain::io::data::codecs — one target that links the enabled set and exposes registerDataCodecs().
# Membership is build-discovered, so a new plugins/io/data/<fmt>/ folder joins the aggregator with no
# edit here beyond its add_subdirectory guard. Mirrors plugins/io/image.

option(LAIN_IO_DATA_JSON "Build the JSON data codec plugin (nlohmann/json)" ON)
if(LAIN_IO_DATA_JSON)
	add_subdirectory(json)
endif()
add_feature_info(LAIN_IO_DATA_JSON "TARGET lain::io::data::json" "JSON data codec (nlohmann/json)")

include(lainCodecAggregator)
lain_add_codec_aggregator(data)

if(LAIN_BUILD_TESTING)
	add_subdirectory(test)
endif()
