#include "scenedrawing.h"

#include "buffers.h"

#include <cmath>
#include <map>
#include <utility>

namespace lain::render::detail
{
	static ObjectConstants constantsOf(const Instance& instance)
	{
		ObjectConstants constants{};
		copyMatrix(instance.worldFromMesh, constants.worldFromMesh);
		// The inverse transpose keeps a scaled mesh's normals normal. A flattened mesh has none.
		const math::Mat3d linear{instance.worldFromMesh};
		const bool invertible = std::abs(math::determinant(linear)) > 0;
		copyMatrix(math::Mat4d{invertible ? math::transpose(math::inverse(linear)) : math::Mat3d{1.0}}, constants.normalFromMesh);
		constants.flags = instance.mesh->normals.empty() ? 0u : std::uint32_t(kHasNormals);
		return constants;
	}

	static MaterialConstants constantsOf(const Material& material)
	{
		return {
			{material.diffuse.r, material.diffuse.g, material.diffuse.b, material.texture ? 1.0f : 0.0f},
			{material.specular.r, material.specular.g, material.specular.b, material.shininess},
		};
	}

	static LightConstants constantsOf(const Light& light)
	{
		LightConstants constants{};
		copyVector(light.position, light.innerDegrees < 180 ? 1.0 : 0.0, constants.position);
		copyVector(math::normalize(light.direction), 0.0, constants.direction);
		copyVector(math::Vec3d{light.colour.r, light.colour.g, light.colour.b} * light.intensity, 0.0, constants.radiance);
		constants.cone[0] = float(std::cos(math::radians(light.innerDegrees)));
		constants.cone[1] = float(std::cos(math::radians(light.outerDegrees)));
		return constants;
	}

	SceneDrawing::SceneDrawing(acm::Device& device, const SceneProgram& program, Assets& assets, const Scene& scene, const std::vector<FrameConstants>& views)
		: m_program(&program)
	{
		std::vector<ObjectConstants> objects;
		std::vector<MaterialConstants> materials;
		std::vector<LightConstants> lights;
		std::vector<acm::Texture> textures;				  // each set's
		std::map<const image::Image*, std::size_t> setOf; // the set that reads each; nullptr's reads no texture
		for (const Instance& instance : scene.instances)
		{
			const std::uint32_t object = std::uint32_t(objects.size());
			objects.push_back(constantsOf(instance));
			m_error = assets.mesh(instance.mesh, m_meshes.emplace_back());
			if (m_error)
				return;
			for (const mesh::Part& part : instance.mesh->parts)
			{
				const Material material = part.material < instance.materials.size() ? instance.materials[part.material] : Material{};
				const auto [set, added] = setOf.emplace(material.texture.get(), textures.size());
				if (added)
				{
					textures.push_back(assets.noTexture());
					if (material.texture)
						m_error = assets.texture(material.texture, textures.back());
					if (m_error)
						return;
				}
				m_parts.push_back({object, set->second, part.firstIndex, part.indexCount});
				materials.push_back(constantsOf(material));
			}
		}
		for (const Light& light : scene.lights)
			lights.push_back(constantsOf(light));

		acm::Buffer objectBuffer, materialBuffer, lightBuffer;
		keepFirst(m_error, {makeBuffer(device, acm::BufferUsage::Storage, views, m_views), makeBuffer(device, acm::BufferUsage::Storage, objects, objectBuffer),
							makeBuffer(device, acm::BufferUsage::Storage, materials, materialBuffer), makeBuffer(device, acm::BufferUsage::Storage, lights, lightBuffer)});
		for (const acm::Texture& texture : textures)
		{
			acm::DescriptorSet set = device.createDescriptorSet(program.layout());
			keepFirst(m_error, {set.error(), set.setBuffer(0, m_views), set.setBuffer(1, objectBuffer), set.setBuffer(2, materialBuffer),
								set.setTexture(3, texture, program.sampler()), set.setBuffer(4, lightBuffer)});
			m_sets.push_back(std::move(set));
		}
		if (m_error)
			m_error = acm::Error("the device refused the scene: " + m_error.message());
	}

	void SceneDrawing::record(acm::CommandBuffer& cmd, Target::Kind kind, std::uint32_t view) const
	{
		const acm::Pipeline& pipeline = m_program->pipeline(kind);
		cmd.bindPipeline(pipeline);
		for (std::size_t p = 0; p < m_parts.size(); ++p)
		{
			const Part& part = m_parts[p];
			const ScenePush push{view, part.object, std::uint32_t(p)};
			cmd.bindDescriptorSet(pipeline, m_sets[part.set]);
			cmd.pushConstants(pipeline, &push, sizeof(push));
			cmd.bindVertexBuffer(m_meshes[part.object].vertices);
			cmd.bindIndexBuffer(m_meshes[part.object].indices);
			cmd.drawIndexed(part.indexCount, 1, part.firstIndex);
		}
	}
} // namespace lain::render::detail
