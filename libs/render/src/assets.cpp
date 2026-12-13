#include "assets.h"

#include "blocks.h"

#include <lain/image/convert.h>
#include <lain/string/format.h>

#include <archimedes/acmDeviceInfo.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <tuple>
#include <utility>

namespace lain::render::detail
{
	// What the device keeps a texture as (renderer.h): 8-bit sRGB RGBA, which it decodes to linear light
	// before it filters.
	static bool stored(const image::Image& texture)
	{
		return texture.pixelFormat() == image::PixelFormat::RGBA8 && texture.colorSpace() == image::ColorSpace::sRGB;
	}

	// Orders materials by value, and their textures by pointer, so a device scene keeps one copy of each.
	// Every value is finite once the scene was checked, so it is a strict weak order.
	struct MaterialOrder
	{
		bool operator()(const Material& a, const Material& b) const
		{
			const auto values = [](const Material& m)
			{ return std::make_tuple(m.diffuse.r, m.diffuse.g, m.diffuse.b, m.specular.r, m.specular.g, m.specular.b, m.shininess); };
			if (values(a) != values(b))
				return values(a) < values(b);
			return std::less<const image::Image*>{}(a.texture.get(), b.texture.get());
		}
	};

	template <typename Key, typename Copy>
	static void pruneCopies(std::map<const Key*, Copy>& copies)
	{
		for (auto at = copies.begin(); at != copies.end();)
		{
			if (at->second.source.expired())
				at = copies.erase(at);
			else
				++at;
		}
	}

	// The copy of `source` in `copies`, if it is a copy of this very source.
	template <typename Key, typename Held>
	static auto heldCopy(const std::map<const Key*, Held>& copies, const std::shared_ptr<const Key>& source) -> decltype(&copies.begin()->second.copy)
	{
		const auto at = copies.find(source.get());
		if (at == copies.end() || at->second.source.expired())
			return nullptr;
		return &at->second.copy;
	}

	// The device's refusal of `what`, as a problem.
	static std::string refusal(const std::string& what, const acm::Error& error)
	{
		return string::format("the device refused {}: {}", what, error.message());
	}

	AssetCache::AssetCache(acm::Device& device)
		: m_device(&device)
	{
	}

	AssetCache::~AssetCache()
	{
		for (Rays& rays : m_rays)
		{
			if (rays.building)
				task::waitAll(*rays.building);
		}
	}

	std::uint32_t AssetCache::maxTileSide() const
	{
		// A tile is a texture drawn whole as a render target, so the framebuffer and viewport bound it too.
		const acm::DeviceLimits& limits = m_device->deviceInfo().limits;
		return std::min({limits.maxImageDimension2D, limits.maxFramebufferWidth, limits.maxFramebufferHeight, limits.maxViewportDimensions[0],
						 limits.maxViewportDimensions[1]});
	}

	Renderer::DeviceCopies AssetCache::held() const
	{
		const std::size_t rayTables = std::size_t(std::count_if(m_rays.begin(), m_rays.end(), [](const Rays& rays)
																{ return rays.copy != nullptr; }));
		return {m_meshes.size(), m_textures.size(), rayTables};
	}

	void AssetCache::prune()
	{
		pruneCopies(m_meshes);
		pruneCopies(m_textures);
		for (auto at = m_rays.begin(); at != m_rays.end();)
		{
			if (at->model.expired() && (!at->building || at->building->complete()))
				at = m_rays.erase(at);
			else
				++at;
		}
	}

	AssetCache::Rays& AssetCache::raysFor(const ModelLens& lens)
	{
		for (Rays& rays : m_rays)
		{
			if (rays.address == lens.model.get() && !rays.model.expired() && rays.settings == lens.settings)
				return rays;
		}
		prune();
		Rays& rays = m_rays.emplace_back();
		rays.model = lens.model;
		rays.address = lens.model.get();
		rays.settings = lens.settings;
		CaptureSettings built = lens.settings;
		built.maxTileSide = std::min(built.maxTileSide, maxTileSide());
		rays.building.emplace(task::async([model = *lens.model, built]()
										  { return RayTable::build(model, built); }));
		return rays;
	}

	void AssetCache::collect(Rays& rays, bool wait)
	{
		if (!rays.building)
			return;
		if (wait)
			task::waitAll(*rays.building);
		else if (!rays.building->complete())
			return;
		RayTableResult built;
		try
		{
			rays.building->get(&built);
		}
		catch (const std::exception& e)
		{
			built.problems = {string::format("building the model's ray table failed: {}", e.what())};
		}
		rays.building.reset();
		rays.table = std::move(built.table);
		rays.problems = std::move(built.problems);
	}

	bool AssetCache::ready(const ModelLens& lens)
	{
		Rays& rays = raysFor(lens);
		collect(rays, false);
		return !rays.building;
	}

	std::vector<std::string> AssetCache::prepare(const ModelLens& lens)
	{
		Rays& rays = raysFor(lens);
		collect(rays, true);
		return rays.problems;
	}

	AssetCache::DeviceRayTableResult AssetCache::upload(const ModelLens& lens)
	{
		Rays& rays = raysFor(lens);
		collect(rays, true);
		if (!rays.table)
			return {nullptr, rays.problems};
		if (!rays.copy)
		{
			prune();
			if (std::vector<std::string> problems = copyToDevice(rays); !problems.empty())
				return {nullptr, std::move(problems)};
		}
		return {rays.copy, {}};
	}

	std::vector<std::string> AssetCache::meshOnDevice(const std::shared_ptr<const mesh::Mesh>& source, MeshBuffers& out)
	{
		if (const MeshBuffers* held = heldCopy(m_meshes, source))
		{
			out = *held;
			return {};
		}
		const mesh::Mesh& mesh = *source;
		std::vector<Vertex> vertices(mesh.positions.size());
		for (std::size_t v = 0; v < vertices.size(); ++v)
		{
			const math::Vec3f& p = mesh.positions[v];
			const math::Vec3f n = mesh.normals.empty() ? math::Vec3f{0.0f} : mesh.normals[v];
			const math::Vec2f t = mesh.uvs.empty() ? math::Vec2f{0.0f} : mesh.uvs[v];
			vertices[v] = Vertex{{p.x, p.y, p.z}, {n.x, n.y, n.z}, {t.x, t.y}};
		}
		MeshBuffers buffers;
		buffers.vertices = m_device->createBuffer(vertices.size() * sizeof(Vertex), acm::BufferUsage::Vertex);
		buffers.indices = m_device->createBuffer(mesh.indices.size() * sizeof(std::uint32_t), acm::BufferUsage::Index);
		for (const acm::Error& error : {buffers.vertices.error(), buffers.indices.error()})
		{
			if (error)
				return {refusal("a mesh", error)};
		}
		for (const acm::Error& error : {buffers.vertices.write(vertices.data(), vertices.size() * sizeof(Vertex)),
										buffers.indices.write(mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t))})
		{
			if (error)
				return {refusal("a mesh", error)};
		}
		m_meshes[source.get()] = {source, buffers};
		++m_uploaded.meshes;
		out = std::move(buffers);
		return {};
	}

	std::vector<std::string> AssetCache::textureOnDevice(const std::shared_ptr<const image::Image>& source, acm::Texture& out)
	{
		if (const acm::Texture* held = heldCopy(m_textures, source))
		{
			out = *held;
			return {};
		}
		image::Image converted;
		if (!stored(*source))
			converted = image::convert(*source, image::PixelFormat::RGBA8, image::ColorSpace::sRGB);
		const image::Image& pixels = stored(*source) ? *source : converted;
		if (!pixels.valid())
			return {"a texture could not be converted to 8-bit sRGB"};
		acm::Texture texture = m_device->createTexture(acm::Format::R8G8B8A8_Srgb, acm::Extent2D{std::uint32_t(pixels.width()), std::uint32_t(pixels.height())},
													   acm::TextureConfig{true, false});
		const acm::Error error = texture.valid() ? texture.upload(pixels.data(), pixels.byteSize()) : texture.error();
		if (error)
			return {refusal("a texture", error)};
		m_textures[source.get()] = {source, texture};
		++m_uploaded.textures;
		out = std::move(texture);
		return {};
	}

	// `scene` on the device: its meshes and textures the cache's copies, its materials one buffer each
	// however many instances share one, its instances' constants and its lights written afresh.
	AssetCache::SceneResult AssetCache::make(const Scene& scene)
	{
		acm::Device& device = *m_device;
		auto gpu = std::make_shared<DeviceScene>();
		gpu->ambient = scene.ambient;
		gpu->background = scene.background;
		gpu->lightCount = std::uint32_t(scene.lights.size());

		// Only fills the binding of a material with no texture: the shader does not use what it samples.
		if (!m_white.valid())
		{
			const std::uint8_t white[4] = {255, 255, 255, 255};
			m_white = device.createTexture(acm::Format::R8G8B8A8_Unorm, acm::Extent2D{1, 1});
			const acm::Error error = m_white.valid() ? m_white.upload(white, sizeof(white)) : m_white.error();
			if (error)
			{
				m_white.reset();
				return {nullptr, {refusal("the white texture", error)}};
			}
		}
		gpu->white = m_white;

		// Each asset's index in the device scene, which is its index among the scene's distinct ones.
		std::map<const mesh::Mesh*, std::size_t> meshIndex;
		std::map<const image::Image*, std::size_t> textureIndex;
		std::map<Material, std::size_t, MaterialOrder> materialIndex;
		std::vector<std::string> problems;

		const auto meshOf = [&](const std::shared_ptr<const mesh::Mesh>& source) -> std::optional<std::size_t>
		{
			if (const auto known = meshIndex.find(source.get()); known != meshIndex.end())
				return known->second;
			MeshBuffers buffers;
			problems = meshOnDevice(source, buffers);
			if (!problems.empty())
				return std::nullopt;
			meshIndex.emplace(source.get(), gpu->meshes.size());
			gpu->meshes.push_back(std::move(buffers));
			return gpu->meshes.size() - 1;
		};

		const auto textureOf = [&](const std::shared_ptr<const image::Image>& source) -> std::optional<std::size_t>
		{
			if (const auto known = textureIndex.find(source.get()); known != textureIndex.end())
				return known->second;
			acm::Texture texture;
			problems = textureOnDevice(source, texture);
			if (!problems.empty())
				return std::nullopt;
			textureIndex.emplace(source.get(), gpu->textures.size());
			gpu->textures.push_back(std::move(texture));
			return gpu->textures.size() - 1;
		};

		const auto materialOf = [&](const Material& material) -> std::optional<std::size_t>
		{
			if (const auto known = materialIndex.find(material); known != materialIndex.end())
				return known->second;
			std::optional<std::size_t> texture;
			if (material.texture)
			{
				texture = textureOf(material.texture);
				if (!texture)
					return std::nullopt;
			}
			const MaterialConstants constants{
				{material.diffuse.r, material.diffuse.g, material.diffuse.b, texture ? 1.0f : 0.0f},
				{material.specular.r, material.specular.g, material.specular.b, material.shininess},
			};
			acm::Buffer buffer = device.createBuffer(sizeof(constants), acm::BufferUsage::Uniform);
			const acm::Error error = buffer.valid() ? buffer.write(&constants, sizeof(constants)) : buffer.error();
			if (error)
			{
				problems = {refusal("a material", error)};
				return std::nullopt;
			}
			materialIndex.emplace(material, gpu->materials.size());
			gpu->materials.push_back(std::move(buffer));
			gpu->materialTextures.push_back(texture);
			return gpu->materials.size() - 1;
		};

		// The instances' constants in one buffer, which a draw indexes by its instance, and one draw per
		// part of each.
		const std::vector<Instance>& instances = scene.instances;
		std::vector<ObjectConstants> objects(std::max<std::size_t>(instances.size(), 1), ObjectConstants{});
		for (std::size_t i = 0; i < instances.size(); ++i)
		{
			const Instance& instance = instances[i];
			const mesh::Mesh& mesh = *instance.mesh;
			const std::optional<std::size_t> uploadedMesh = meshOf(instance.mesh);
			if (!uploadedMesh)
				return {nullptr, std::move(problems)};
			ObjectConstants& constants = objects[i];
			copyMatrix(instance.worldFromMesh, constants.worldFromMesh);
			const math::Mat3d linear{instance.worldFromMesh};
			const double det = math::determinant(linear);
			const math::Mat3d normal = std::abs(det) > 0 ? math::transpose(math::inverse(linear)) : math::Mat3d{1.0};
			copyMatrix(math::Mat4d{normal}, constants.normalFromMesh);
			constants.flags = mesh.normals.empty() ? 0u : kHasNormals;
			for (const mesh::Part& part : mesh.parts)
			{
				const std::optional<std::size_t> material = materialOf(instance.materials[part.material]);
				if (!material)
					return {nullptr, std::move(problems)};
				gpu->draws.push_back({*uploadedMesh, *material, std::uint32_t(i), part.firstIndex, part.indexCount});
			}
		}
		gpu->objects = device.createBuffer(objects.size() * sizeof(ObjectConstants), acm::BufferUsage::Storage);
		const acm::Error objectsWritten =
			gpu->objects.valid() ? gpu->objects.write(objects.data(), objects.size() * sizeof(ObjectConstants)) : gpu->objects.error();
		if (objectsWritten)
			return {nullptr, {refusal("the instances' constants", objectsWritten)}};

		const std::vector<Light>& lights = scene.lights;
		std::vector<LightConstants> packed(std::max<std::size_t>(lights.size(), 1), LightConstants{});
		for (std::size_t i = 0; i < lights.size(); ++i)
		{
			const Light& light = lights[i];
			const bool spot = light.cone.has_value();
			const math::Vec3d axis = spot ? math::normalize(light.cone->direction) : math::Vec3d{0.0, 0.0, 1.0};
			const double inner = spot ? light.cone->innerDegrees : 0.0;
			const double outer = spot ? light.cone->outerDegrees : 0.0;
			const math::Vec3d& at = light.position;
			const image::ColorRGBf& colour = light.colour;
			const double intensity = light.intensity;
			const double radians = 3.14159265358979323846 / 180;
			packed[i] = LightConstants{
				{float(at.x), float(at.y), float(at.z), spot ? 1.0f : 0.0f},
				{float(axis.x), float(axis.y), float(axis.z), 0.0f},
				{float(colour.r * intensity), float(colour.g * intensity), float(colour.b * intensity), 0.0f},
				{float(std::cos(inner * radians)), float(std::cos(outer * radians)), 0.0f, 0.0f},
			};
		}
		gpu->lights = device.createBuffer(packed.size() * sizeof(LightConstants), acm::BufferUsage::Storage);
		const acm::Error lightsWritten =
			gpu->lights.valid() ? gpu->lights.write(packed.data(), packed.size() * sizeof(LightConstants)) : gpu->lights.error();
		if (lightsWritten)
			return {nullptr, {refusal("the lights", lightsWritten)}};
		return {std::move(gpu), {}};
	}

	AssetCache::SceneResult AssetCache::upload(const Scene& scene)
	{
		for (std::size_t i = 0; i < m_drawn.size(); ++i)
		{
			if (m_drawn[i].scene == scene)
			{
				std::rotate(m_drawn.begin(), m_drawn.begin() + std::ptrdiff_t(i), m_drawn.begin() + std::ptrdiff_t(i) + 1);
				return {m_drawn.front().copy, {}};
			}
		}
		std::vector<std::string> problems = scene.problems();
		if (!problems.empty())
			return {nullptr, std::move(problems)};

		prune();
		SceneResult made = make(scene);
		if (!made.scene)
			return made;
		m_drawn.insert(m_drawn.begin(), Drawn{scene, made.scene});
		if (m_drawn.size() > kDrawn)
			m_drawn.pop_back();
		return made;
	}

	std::vector<std::string> AssetCache::copyToDevice(Rays& rays)
	{
		const RayTable& table = *rays.table;
		acm::Device& device = *m_device;
		auto gpu = std::make_shared<DeviceRayTable>();
		gpu->source = rays.table;
		const auto refused = [&](const std::string& what, const acm::Error& error) -> std::vector<std::string>
		{ return {refusal(what, error)}; };
		const std::uint32_t width = table.model().image().width;
		const std::uint32_t height = table.model().image().height;
		const std::uint32_t samples = table.settings().samples;
		gpu->width = width;
		gpu->height = height;
		gpu->samples = samples;

		// The largest tile, which bounds the intermediate image every tile is drawn into in turn.
		for (const RayTable::Tile& tile : table.tiles())
		{
			gpu->largest.width = std::max(gpu->largest.width, std::uint32_t(tile.last.x - tile.first.x + 1));
			gpu->largest.height = std::max(gpu->largest.height, std::uint32_t(tile.last.y - tile.first.y + 1));
		}

		// Every tile's constants, which a remap reads by the tile it pushes.
		std::vector<TileConstants> tiles(std::max<std::size_t>(table.tiles().size(), 1), TileConstants{});
		for (std::size_t t = 0; t < table.tiles().size(); ++t)
		{
			const RayTable::Tile& tile = table.tiles()[t];
			const RayTable::Face& face = table.faces()[tile.face];
			tiles[t] = TileConstants{
				{float(face.focal()), float(face.principalPoint().x), float(face.principalPoint().y), 0.0f},
				{tile.first.x, tile.first.y, tile.last.x, tile.last.y},
				{tile.openLeft ? 1 : 0, tile.openTop ? 1 : 0, tile.openRight ? 1 : 0, tile.openBottom ? 1 : 0},
				{tile.pixelFirst.x, tile.pixelFirst.y, tile.pixelEnd.x, tile.pixelEnd.y},
				{std::int32_t(face.axis()), table.cube() ? 1 : 0, std::int32_t(samples), std::int32_t(width)},
			};
		}
		gpu->tiles = device.createBuffer(tiles.size() * sizeof(TileConstants), acm::BufferUsage::Storage);
		if (!gpu->tiles.valid())
			return refused("the tiles' constants", gpu->tiles.error());
		if (const acm::Error error = gpu->tiles.write(tiles.data(), tiles.size() * sizeof(TileConstants)))
			return refused("the tiles' constants", error);

		// The corners in bands, each within the least storage buffer every device binds.
		const std::size_t row = std::size_t(width) + 1;
		const std::uint32_t bandRows = RayTable::bandRowsFor(width);
		for (std::uint32_t first = 0; first < height; first += bandRows)
		{
			DeviceRayTable::Band band;
			band.first = first;
			band.end = std::min(first + bandRows, height);
			const std::size_t corners = (std::size_t(band.end - band.first) + 1) * row;
			std::vector<float> values(4 * corners, 1.0f);
			for (std::size_t c = 0; c < corners; ++c)
			{
				const math::Vec3f& d = table.corners()[std::size_t(band.first) * row + c];
				values[4 * c + 0] = d.x;
				values[4 * c + 1] = d.y;
				values[4 * c + 2] = d.z;
			}
			const std::string name = string::format("band {} of the ray table", gpu->bands.size());
			band.corners = device.createBuffer(values.size() * sizeof(float), acm::BufferUsage::Storage);
			if (!band.corners.valid())
				return refused(name, band.corners.error());
			if (const acm::Error error = band.corners.write(values.data(), values.size() * sizeof(float)))
				return refused(name, error);
			const BandConstants constants{{std::int32_t(band.first), std::int32_t(band.end), 0, 0}};
			band.constants = device.createBuffer(sizeof(constants), acm::BufferUsage::Uniform);
			if (!band.constants.valid())
				return refused(name + "'s constants", band.constants.error());
			if (const acm::Error error = band.constants.write(&constants, sizeof(constants)))
				return refused(name + "'s constants", error);
			gpu->bands.push_back(std::move(band));
		}
		rays.copy = std::move(gpu);
		++m_uploaded.rayTables;
		return {};
	}
} // namespace lain::render::detail
