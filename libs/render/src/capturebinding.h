#pragma once

// What one target needs to be drawn through a ray table (ADR-0028): the intermediate image each tile is
// drawn into in turn, and per band of the table the sums its pixels gather, with the descriptor sets
// that remap tiles into them and resolve them into the target. A renderer keeps one for each target it
// draws a capture into. Private to lain::render.

#include "assets.h"
#include "captureprogram.h"
#include "lain/render/target.h"
#include "raytable.h"
#include "scenebinding.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmRenderTarget.h>
#include <archimedes/acmTexture.h>

#include <memory>
#include <string>
#include <vector>

namespace lain::render::detail
{
	class CaptureBinding
	{
	public:
		// Ready to draw through `table`: made again when it was made for another, and every sum then set
		// to nothing, since each tile adds what it sees. It holds the table until it is bound to another,
		// so what a recording through it reads stays on the device. Returns why not, or empty.
		std::vector<std::string> bind(acm::Device& device, const CaptureProgram& program, std::shared_ptr<const DeviceRayTable> table);

		// Records the capture of `scene`, bound to its views a tile each, through `surfaces`, and its
		// resolve into `target` through `program`, in `cmd` outside any rendering scope: each tile drawn
		// into the intermediate image and added to the sums of the pixels it serves, then each pixel's sum
		// divided by its rays. Returns the first refusal, or nothing.
		acm::Error record(acm::CommandBuffer& cmd, const CaptureProgram& program, const acm::Pipeline& surfaces, const SceneBinding& scene,
						  const RayTable& table, const image::ColorRGBf& background, const Target& target) const;

	private:
		struct Band
		{
			acm::Buffer sums;			// RGBA32F a pixel of its rows: what the tiles added
			acm::DescriptorSet remap;	// what capture.comp reads and adds to
			acm::DescriptorSet resolve; // what resolve.frag reads
		};

		std::shared_ptr<const DeviceRayTable> m_table;
		acm::Texture m_intermediate;
		acm::RenderTarget m_intermediateTarget;
		std::vector<Band> m_bands; // one per band of m_table
	};
} // namespace lain::render::detail
