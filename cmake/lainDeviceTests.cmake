# lain_test_on_devices(<test>)
#
# Stages the drivers a test that draws needs beside it: MoltenVK on macOS, without which the loader finds
# none, and archimedes' CPU device (SwiftShader) wherever it is available. Where the CPU driver is staged,
# LAIN_EXPECT_CPU_DEVICE makes a missing CPU device fail the test's cases rather than skip them (gpu.h in
# lain::render::testing), so a build whose staging broke cannot pass by drawing nothing.
#
# A test with nothing to say about the CPU device calls archimedes' acm_stage_vulkan_runtime alone.
function(lain_test_on_devices test)
	acm_stage_vulkan_runtime(${test})
	if(ACM_SWIFTSHADER_ICD)
		target_compile_definitions(${test} PRIVATE LAIN_EXPECT_CPU_DEVICE)
	endif()
endfunction()
