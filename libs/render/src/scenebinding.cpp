#include "scenebinding.h"

#include <lain/string/format.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace lain::render::detail
{
	// Makes `set` a surface's descriptor set for `material` of `scene`, reading `views`. Returns the
	// device's refusal, or nothing.
	static acm::Error sceneSet(acm::Device& device, const SceneProgram& program, const DeviceScene& scene, std::size_t material,
							   const acm::Buffer& views, acm::DescriptorSet& set)
	{
		set = device.createDescriptorSet(program.layout());
		if (!set.valid())
			return set.error();
		const std::optional<std::size_t>& texture = scene.materialTextures[material];
		for (const acm::Error& error : {set.setBuffer(0, views), set.setBuffer(1, scene.objects), set.setBuffer(2, scene.materials[material]),
										set.setTexture(3, texture ? scene.textures[*texture] : scene.white, program.sampler()),
										set.setBuffer(4, scene.lights)})
		{
			if (error)
				return error;
		}
		return {};
	}

	std::vector<std::string> SceneBinding::bind(acm::Device& device, const SceneProgram& program, std::shared_ptr<const DeviceScene> scene,
												const std::vector<FrameConstants>& views)
	{
		if (views.size() > m_capacity)
		{
			// Grown to what is asked, at least twice what was: a capture's views are its tiles.
			const std::size_t capacity = std::max(views.size(), 2 * m_capacity);
			m_capacity = 0;
			m_scene.reset();
			m_sets.clear();
			m_views = device.createBuffer(capacity * sizeof(FrameConstants), acm::BufferUsage::Storage);
			if (!m_views.valid())
				return {"the device refused the views' constants: " + m_views.error().message()};
			m_capacity = capacity;
		}
		// m_scene holds its scene, so another is never at its address.
		if (m_scene != scene)
		{
			m_sets.clear();
			m_scene.reset();
			for (std::size_t i = 0; i < scene->materials.size(); ++i)
			{
				acm::DescriptorSet set;
				if (const acm::Error error = sceneSet(device, program, *scene, i, m_views, set))
				{
					m_sets.clear();
					return {string::format("the device refused material {}'s descriptors: {}", i, error.message())};
				}
				m_sets.push_back(std::move(set));
			}
			m_scene = std::move(scene);
		}
		if (const acm::Error error = m_views.write(views.data(), views.size() * sizeof(FrameConstants)))
			return {"the device refused the views' constants: " + error.message()};
		return {};
	}

	acm::Error SceneBinding::record(acm::CommandBuffer& cmd, const acm::Pipeline& pipeline, std::uint32_t view) const
	{
		const DeviceScene& scene = *m_scene;
		if (acm::Error error = cmd.bindPipeline(pipeline))
			return error;
		// Each call checked before the draw: a refused one records nothing, and archimedes' draw does not
		// check what was bound or pushed before it.
		for (const DeviceScene::Draw& draw : scene.draws)
		{
			const ScenePush push{view, draw.object};
			if (acm::Error error = cmd.bindDescriptorSet(pipeline, m_sets[draw.material]))
				return error;
			if (acm::Error error = cmd.pushConstants(pipeline, &push, sizeof(push)))
				return error;
			if (acm::Error error = cmd.bindVertexBuffer(scene.meshes[draw.mesh].vertices))
				return error;
			if (acm::Error error = cmd.bindIndexBuffer(scene.meshes[draw.mesh].indices))
				return error;
			if (acm::Error error = cmd.drawIndexed(draw.indexCount, 1, draw.firstIndex, 0, 0))
				return error;
		}
		return {};
	}

	FrameConstants frameConstants(const DeviceScene& scene, const Camera& camera, const Pinhole& pinhole, bool encode)
	{
		FrameConstants frame{};
		const math::Mat4d clip = pinhole.clipFromCamera(camera.depth());
		copyMatrix(clip * camera.worldFromCamera().inverse().matrix(), frame.clipFromWorld);
		for (math::length_t r = 0; r < 4; ++r)
			frame.cameraAxis[r] = float(clip[2][r]);
		const math::Vec3d& eye = camera.eye();
		frame.eye[0] = float(eye.x);
		frame.eye[1] = float(eye.y);
		frame.eye[2] = float(eye.z);
		frame.eye[3] = 1.0f;
		frame.ambient[0] = scene.ambient.r;
		frame.ambient[1] = scene.ambient.g;
		frame.ambient[2] = scene.ambient.b;
		frame.lightCount = scene.lightCount;
		frame.encode = encode ? 1u : 0u;
		frame.extent[0] = float(pinhole.image.width);
		frame.extent[1] = float(pinhole.image.height);
		return frame;
	}
} // namespace lain::render::detail
