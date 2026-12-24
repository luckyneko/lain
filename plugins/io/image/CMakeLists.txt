# The image codec plugins + the generated aggregator.
#
# Each <fmt>/ subdir is a swappable codec satellite that, when its opt-out option is on,
# appends its alias-target/namespace to the global LAIN_IMAGE_CODECS list.
# lain_add_codec_aggregator() then generates lain::io::image::codecs — one target that links the
# enabled set and exposes registerImageCodecs(). The membership is build-discovered, so a new
# plugins/io/image/<fmt>/ folder joins the aggregator with no edit here beyond its add_subdirectory
# guard.

option(LAIN_IO_IMAGE_PNG "Build the PNG image codec plugin (libpng)" ON)
if(LAIN_IO_IMAGE_PNG)
	add_subdirectory(png)
endif()

option(LAIN_IO_IMAGE_TIFF "Build the TIFF image codec plugin (libtiff)" ON)
if(LAIN_IO_IMAGE_TIFF)
	add_subdirectory(tiff)
endif()

option(LAIN_IO_IMAGE_JPEG "Build the JPEG image codec plugin (stb_image)" ON)
if(LAIN_IO_IMAGE_JPEG)
	add_subdirectory(jpeg)
endif()

add_feature_info(LAIN_IO_IMAGE_PNG "TARGET lain::io::image::png" "PNG image codec (libpng)")
add_feature_info(LAIN_IO_IMAGE_TIFF "TARGET lain::io::image::tiff" "TIFF image codec (libtiff)")
add_feature_info(LAIN_IO_IMAGE_JPEG "TARGET lain::io::image::jpeg" "JPEG image codec (stb_image)")

include(lainCodecAggregator)
lain_add_codec_aggregator(image)

if(LAIN_BUILD_TESTING)
	add_subdirectory(test)
endif()
