#include "scenedrawing.h"

#include <cmath>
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
		constants.flags = instance.mesh->normals.empty() ? 0u : kHasNormals;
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

	bool SceneDrawing::textureSet(Assets& assets, const std::shared_ptr<const image::Image>& source, std::size_t& set)
	{
		const auto [at, added] = m_setOf.emplace(source.get(), m_textures.size());
		set = at->second;
		if (!added)
			return true;
		const acm::Texture* texture = source ? assets.texture(source, m_problem) : &assets.noTexture();
		if (!texture)
			return false;
		m_textures.push_back(*texture);
		return true;
	}

	bool SceneDrawing::addInstance(Assets& assets, const Instance& instance, std::vector<MaterialConstants>& materials)
	{
		const MeshBuffers* mesh = assets.mesh(instance.mesh, m_problem);
		if (!mesh)
			return false;
		const std::uint32_t object = std::uint32_t(m_meshes.size()); // each instance adds one mesh
		m_meshes.push_back(*mesh);
		for (const mesh::Part& of : instance.mesh->parts)
		{
			const Material material = of.material < instance.materials.size() ? instance.materials[of.material] : Material{};
			Part part;
			part.mesh = object;
			part.object = object;
			part.material = std::uint32_t(materials.size());
			part.firstIndex = of.firstIndex;
			part.indexCount = of.indexCount;
			if (!textureSet(assets, material.texture, part.set))
				return false;
			materials.push_back(constantsOf(material));
			m_parts.push_back(part);
		}
		return true;
	}

	SceneDrawing::SceneDrawing(acm::Device& device, const SceneProgram& program, Assets& assets, const Scene& scene, const std::vector<FrameConstants>& views)
	{
		std::vector<ObjectConstants> objects;
		std::vector<MaterialConstants> materials;
		std::vector<LightConstants> lights;
		for (const Instance& instance : scene.instances)
		{
			if (!addInstance(assets, instance, materials))
				return;
			objects.push_back(constantsOf(instance));
		}
		for (const Light& light : scene.lights)
			lights.push_back(constantsOf(light));

		acm::Error error;
		m_views = storageOf(device, views, error);
		const acm::Buffer objectBuffer = storageOf(device, objects, error);
		const acm::Buffer materialBuffer = storageOf(device, materials, error);
		const acm::Buffer lightBuffer = storageOf(device, lights, error);
		for (const acm::Texture& texture : m_textures)
		{
			acm::DescriptorSet set = device.createDescriptorSet(program.layout());
			for (const acm::Error& refused : {set.error(), set.setBuffer(0, m_views), set.setBuffer(1, objectBuffer), set.setBuffer(2, materialBuffer),
											  set.setTexture(3, texture, program.sampler()), set.setBuffer(4, lightBuffer)})
			{
				if (!error)
					error = refused;
			}
			m_sets.push_back(std::move(set));
		}
		if (error)
			m_problem = "the device refused the scene: " + error.message();
	}

	void SceneDrawing::record(acm::CommandBuffer& cmd, const acm::Pipeline& pipeline, std::uint32_t view) const
	{
		cmd.bindPipeline(pipeline);
		for (const Part& part : m_parts)
		{
			const ScenePush push{view, part.object, part.material};
			cmd.bindDescriptorSet(pipeline, m_sets[part.set]);
			cmd.pushConstants(pipeline, &push, sizeof(push));
			cmd.bindVertexBuffer(m_meshes[part.mesh].vertices);
			cmd.bindIndexBuffer(m_meshes[part.mesh].indices);
			cmd.drawIndexed(part.indexCount, 1, part.firstIndex);
		}
	}
} // namespace lain::render::detail
