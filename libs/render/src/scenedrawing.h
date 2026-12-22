#pragma once

// A scene on the device for one render. Private to lain::render.

#include "assets.h"
#include "blocks.h"
#include "lain/render/scene.h"
#include "sceneprogram.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lain::render::detail
{
	// `records` in a new storage buffer, for one render to read; the first refusal goes into `error`. An
	// empty list makes a buffer of one zeroed record, since a buffer cannot be empty.
	template <typename Record>
	acm::Buffer storageOf(acm::Device& device, const std::vector<Record>& records, acm::Error& error)
	{
		const std::vector<Record> none(1, Record{});
		const std::vector<Record>& held = records.empty() ? none : records;
		const std::size_t bytes = held.size() * sizeof(Record);
		acm::Buffer buffer = device.createBuffer(bytes, acm::BufferUsage::Storage);
		const acm::Error refused = buffer.valid() ? buffer.write(held.data(), bytes) : buffer.error();
		if (!error)
			error = refused;
		return buffer;
	}

	// Everything one render's surfaces are drawn from: the copies of its meshes and textures, which outlive
	// it (Assets), and its instances, materials, lights and views, written afresh. A value made for one
	// render; what it recorded, the command buffer keeps.
	class SceneDrawing
	{
	public:
		// `scene`, already found drawable (sceneProblem), seen from each of `views`. When it cannot be put on
		// the device, problem() says why.
		SceneDrawing(acm::Device& device, const SceneProgram& program, Assets& assets, const Scene& scene, const std::vector<FrameConstants>& views);

		const std::string& problem() const { return m_problem; }
		const acm::Buffer& views() const { return m_views; }

		// Draws every surface through `pipeline`, one of the program's, seen from view `view`, into the
		// rendering scope that is open.
		void record(acm::CommandBuffer& cmd, const acm::Pipeline& pipeline, std::uint32_t view) const;

	private:
		// One part of one instance.
		struct Part
		{
			std::size_t mesh = 0; // in m_meshes
			std::size_t set = 0;  // in m_sets
			std::uint32_t object = 0;
			std::uint32_t material = 0;
			std::uint32_t firstIndex = 0;
			std::uint32_t indexCount = 0;
		};

		// Finds `instance`'s mesh and textures, and adds its parts and their materials.
		bool addInstance(Assets& assets, const Instance& instance, std::vector<MaterialConstants>& materials);
		// The set that reads `source`, or no texture when it is null. Its place in m_sets.
		bool textureSet(Assets& assets, const std::shared_ptr<const image::Image>& source, std::size_t& set);

		std::vector<MeshBuffers> m_meshes;
		std::vector<Part> m_parts;
		std::map<const image::Image*, std::size_t> m_setOf;
		std::vector<acm::Texture> m_textures; // each set's
		std::vector<acm::DescriptorSet> m_sets;
		acm::Buffer m_views;
		std::string m_problem;
	};
} // namespace lain::render::detail
