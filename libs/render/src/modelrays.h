#pragma once

// The one ray table a renderer holds: built on the task pool, then copied to its device. Private to
// lain::render.

#include "raytable.h"

#include <lain/camera/cameramodel.h>
#include <lain/task/task.h>

#include <archimedes/acmBuffer.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmTypes.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace lain::render::detail
{
	// A ray table on the device (ADR-0028): what every picture through it reads and none writes. Its corners
	// in bands, each within the least storage buffer every device binds, its tiles' constants, and the
	// faces and tiles a picture's views are made from.
	struct DeviceRayTable
	{
		struct Band
		{
			std::uint32_t first = 0; // its first camera row
			std::uint32_t end = 0;	 // and its end
			acm::Buffer corners;	 // (end - first + 1) x (width + 1) vec4s
		};

		std::vector<RayTable::Face> faces;
		std::vector<RayTable::Tile> tiles;
		camera::ImageGeometry image;
		std::vector<Band> bands;
		acm::Buffer tileConstants;	 // a TileConstants per tile
		acm::Extent2D largest{1, 1}; // its largest tile, which the intermediate image must hold
	};

	// The ray table of the camera model drawn through last (ADR-0028). Asking for another model's lets it
	// go, and a build that failed is remembered as one that worked is, so neither is made twice for a model
	// that stays. Let go while waiting, it is off the device before the next is put there; otherwise a host's
	// command buffer that drew through it holds it until begun again, and the two are there together.
	class ModelRays
	{
	public:
		explicit ModelRays(acm::Device& device);
		ModelRays(const ModelRays&) = delete;
		ModelRays& operator=(const ModelRays&) = delete;
		// Waits for a build it started, so nothing of it outlives it.
		~ModelRays();

		// Whether `model`'s build is over, started when the model is not the one held: then table() is its
		// table, or error() why there can be none. False while it is still being built, which `wait` rules
		// out, running other pool work meanwhile. One build runs at a time: while another model's is not
		// finished, this one's waits its turn. So two models asked for by turns without waiting may never be
		// served: a build that finishes is dropped by whichever asks first.
		bool ready(const camera::CameraModel& model, bool wait);

		// For the model last found ready.
		const acm::Error& error() const { return m_error; }
		const std::shared_ptr<const DeviceRayTable>& table() const { return m_table; } // nullptr when error() is set

	private:
		// Whether no build is running any more, waiting for one when `wait`.
		bool finished(bool wait);
		// Takes in the build that has finished.
		void collect();
		// Drops the table held, and when `wait` waits for the device to have freed it.
		void letGo(bool wait);

		acm::Device* m_device;
		std::optional<camera::CameraModel> m_model;
		std::optional<task::Handle<RayTableResult>> m_building;
		std::shared_ptr<const DeviceRayTable> m_table;
		acm::Error m_error;
	};
} // namespace lain::render::detail
