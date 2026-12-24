# lain_add_codec_aggregator(<medium>)
#
# Defines lain::io::<medium>::codecs (target io-<medium>-codecs) for a medium of lain::io ("image",
# "data", "mesh", "video"): one target that links every codec plugin the build enabled for it and
# generates register<Medium>Codecs(), which calls each plugin's registerCodec().
#
# Membership is build-discovered. A plugin that is built appends its alias to the global property
# LAIN_<MEDIUM>_CODECS, and each entry is both the link target and the namespace: "lain::io::image::png"
# gives #include <lain/io/image/png/register.h> and a call to lain::io::image::png::registerCodec(). So
# call this after the plugins' add_subdirectory guards. With none built the aggregator still is, and its
# function does nothing.
#
# The calling directory holds the header that declares the function,
# include/lain/io/<medium>/codecs.h.
function(lain_add_codec_aggregator medium)
	string(TOUPPER "${medium}" _upper)
	string(SUBSTRING "${_upper}" 0 1 _initial)
	string(SUBSTRING "${medium}" 1 -1 _rest)

	# The names registercodecs.cpp.in substitutes.
	set(LAIN_CODEC_MEDIUM "${medium}")
	set(LAIN_CODEC_MEDIUM_TITLE "${_initial}${_rest}")
	set(LAIN_CODEC_PROPERTY "LAIN_${_upper}_CODECS")
	set(LAIN_CODEC_INCLUDES "")
	set(LAIN_CODEC_CALLS "")
	get_property(_codecs GLOBAL PROPERTY ${LAIN_CODEC_PROPERTY})
	foreach(_codec IN LISTS _codecs)
		string(REPLACE "::" "/" _path "${_codec}")
		string(APPEND LAIN_CODEC_INCLUDES "#include <${_path}/register.h>\n")
		string(APPEND LAIN_CODEC_CALLS "\t\t${_codec}::registerCodec();\n")
	endforeach()

	set(_source "${CMAKE_CURRENT_BINARY_DIR}/register${medium}codecs.cpp")
	configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/registercodecs.cpp.in" "${_source}" @ONLY)

	add_library(io-${medium}-codecs STATIC "${_source}")
	add_library(lain::io::${medium}::codecs ALIAS io-${medium}-codecs)
	target_compile_features(io-${medium}-codecs PUBLIC cxx_std_17)
	target_include_directories(io-${medium}-codecs PUBLIC include)
	target_link_libraries(io-${medium}-codecs
		PUBLIC lain::io::${medium}
		PRIVATE ${_codecs} lain::warnings
	)
endfunction()
