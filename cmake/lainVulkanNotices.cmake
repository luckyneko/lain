# The Vulkan stack's notices for --licenses (lainNotices.cmake): one for each component archimedes
# supplied, from what it exports of them (ACM_VULKAN_COMPONENTS, documented in
# extern/archimedes/cmake/acmVulkanNotices.cmake). Include it after acm_require_vulkan_runtime(), which
# fills the list. A component this build's consumer supplied itself is not in it, and its notice is the
# consumer's.

include(lainNotices)

# A function, so that what the loop sets stays out of the including scope.
function(_lain_register_vulkan_notices)
	foreach(_id IN LISTS ACM_VULKAN_COMPONENTS)
		# Apache-2.0's text is too long to print, so where it is the only licence the files are staged.
		set(_stage "")
		if(ACM_${_id}_SPDX STREQUAL "Apache-2.0")
			set(_stage STAGE)
		endif()

		# lain_register_notice takes the licence files relative to one directory: the first one's.
		set(_source_dir "")
		set(_files "")
		if(ACM_${_id}_LICENSES)
			list(GET ACM_${_id}_LICENSES 0 _first)
			get_filename_component(_source_dir "${_first}" DIRECTORY)
			foreach(_license IN LISTS ACM_${_id}_LICENSES)
				file(RELATIVE_PATH _file "${_source_dir}" "${_license}")
				list(APPEND _files "${_file}")
			endforeach()
		endif()

		string(TOLOWER "${_id}" _notice_id)
		lain_register_notice(${_notice_id} NAME "${ACM_${_id}_NAME}" VERSION "${ACM_${_id}_VERSION}" SPDX "${ACM_${_id}_SPDX}"
			SOURCE_DIR "${_source_dir}" FILES ${_files} ${_stage}
			PACKAGE_DIR "${ACM_${_id}_PACKAGE_DIR}" PACKAGE_VERSION "${ACM_${_id}_VERSION}"
			DETAILS ${ACM_${_id}_NOTICE})
	endforeach()
endfunction()
_lain_register_vulkan_notices()
