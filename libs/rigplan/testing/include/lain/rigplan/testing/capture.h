#pragma once

#include <lain/rigplan/capture/capture.h>
#include <lain/rigplan/realisation.h>
#include <lain/rigplan/rigplan.h>
#include <lain/rigplan/scene/sceneassets.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace lain::rigplan::testing
{
	// `plan`'s synthetic capture written into `options.out` on `device`, as `rigplan render` writes one,
	// and required whole: no problem, every camera's every frame, and capture.json.
	inline void renderCapture(const RigPlan& plan, acm::Device& device, const CaptureOptions& options)
	{
		const CaptureReport written = writeCapture(plan, device, options);
		INFO("capture problems: " << written.problems.size() << (written.problems.empty() ? "" : ", the first " + written.problems.front()));
		REQUIRE(written.problems.empty());
		REQUIRE(written.framesWritten == plan.cameras.size() * plan.timeline.frames);
		REQUIRE(std::filesystem::exists(options.out / "capture.json"));
	}

	// What a capture of a rig plan was rendered from: the one build the capture shows, which holds the
	// plan as captured (capturedPlan: its seed and scales the options'; realise() is deterministic in the
	// plan), and that plan's assets, exactly as writeCapture makes them. So a test asks what a pixel of the
	// capture shows (scenecast.h) without a device.
	struct CaptureScene
	{
		Realisation realisation;
		SceneAssets assets;
	};

	// The same as a capture of `plan` under `options` is rendered from, required whole.
	inline CaptureScene captureScene(const RigPlan& plan, const CaptureOptions& options = {})
	{
		CaptureScene out;
		RealisationResult drawn = realise(capturedPlan(plan, options));
		INFO("realisation problems: " << drawn.diagnostics.size() << (drawn.diagnostics.empty() ? "" : ", the first " + drawn.diagnostics.front().detail));
		REQUIRE(drawn.realisation.has_value());
		out.realisation = std::move(*drawn.realisation);
		out.assets = SceneAssets::load(out.realisation.plan);
		const std::vector<std::string> problems = out.assets.problems();
		INFO("asset problems: " << problems.size() << (problems.empty() ? "" : ", the first " + problems.front()));
		REQUIRE(problems.empty());
		return out;
	}
} // namespace lain::rigplan::testing
