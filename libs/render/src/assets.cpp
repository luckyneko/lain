#include "assets.h"

#include "blocks.h"

#include <lain/image/convert.h>
#include <lain/string/format.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace lain::render::detail
{
	// `source`'s entry in `copies`, or nullptr when it has none.
	template <typename Copies, typename Source>
	static auto find(Copies& copies, const std::shared_ptr<const Source>& source) -> decltype(&copies.begin()->second.copy)
	{
		const auto at = copies.find(source.get());
		return at == copies.end() || at->second.source.expired() ? nullptr : &at->second.copy;
	}

	template <typename Copies>
	static void pruneCopies(Copies& copies)
	{
		for (auto at = copies.begin(); at != copies.end();)
			at = at->second.source.expired() ? copies.erase(at) : std::next(at);
	}

	static std::vector<Vertex> verticesOf(const mesh::Mesh& mesh)
	{
		std::vector<Vertex> vertices(mesh.positions.size());
		for (std::size_t v = 0; v < vertices.size(); ++v)
		{
			const math::Vec3f& p = mesh.positions[v];
			const math::Vec3f n = mesh.normals.empty() ? math::Vec3f{0.0f} : mesh.normals[v];
			const math::Vec2f t = mesh.uvs.empty() ? math::Vec2f{0.0f} : mesh.uvs[v];
			vertices[v] = Vertex{{p.x, p.y, p.z}, {n.x, n.y, n.z}, {t.x, t.y}};
		}
		return vertices;
	}

	Assets::Assets(acm::Device& device)
		: m_device(&device)
		, m_noTexture(device.createTexture(acm::Format::R8G8B8A8_Unorm, acm::Extent2D{1, 1}))
	{
		const std::uint8_t white[4] = {255, 255, 255, 255};
		m_error = m_noTexture.valid() ? m_noTexture.upload(white, sizeof(white)) : m_noTexture.error();
	}

	const MeshBuffers* Assets::mesh(const std::shared_ptr<const mesh::Mesh>& source, std::string& problem)
	{
		if (const MeshBuffers* held = find(m_meshes, source))
			return held;
		const std::vector<std::string> invalid = mesh::validate(*source);
		if (!invalid.empty())
		{
			problem = "a mesh: " + invalid.front();
			return nullptr;
		}
		const std::vector<Vertex> vertices = verticesOf(*source);
		const std::size_t vertexBytes = vertices.size() * sizeof(Vertex);
		const std::size_t indexBytes = source->indices.size() * sizeof(std::uint32_t);
		MeshBuffers copy{m_device->createBuffer(vertexBytes, acm::BufferUsage::Vertex), m_device->createBuffer(indexBytes, acm::BufferUsage::Index)};
		acm::Error error = copy.vertices.valid() ? copy.vertices.write(vertices.data(), vertexBytes) : copy.vertices.error();
		if (!error)
			error = copy.indices.valid() ? copy.indices.write(source->indices.data(), indexBytes) : copy.indices.error();
		if (error)
		{
			problem = "the device refused a mesh: " + error.message();
			return nullptr;
		}
		return &(m_meshes[source.get()] = {source, std::move(copy)}).copy;
	}

	const acm::Texture* Assets::texture(const std::shared_ptr<const image::Image>& source, std::string& problem)
	{
		if (const acm::Texture* held = find(m_textures, source))
			return held;
		image::Image converted;
		if (source->pixelFormat() != image::PixelFormat::RGBA8 || source->colorSpace() != image::ColorSpace::sRGB)
		{
			converted = image::convert(*source, image::PixelFormat::RGBA8, image::ColorSpace::sRGB);
			if (!converted.valid())
			{
				problem = "a texture could not be converted to 8-bit sRGB";
				return nullptr;
			}
		}
		const image::Image& pixels = converted.valid() ? converted : *source;
		acm::TextureConfig config;
		config.mipmapped = true;
		acm::Texture copy = m_device->createTexture(acm::Format::R8G8B8A8_Srgb, acm::Extent2D{std::uint32_t(pixels.width()), std::uint32_t(pixels.height())}, config);
		if (const acm::Error error = copy.valid() ? copy.upload(pixels.data(), pixels.byteSize()) : copy.error())
		{
			problem = "the device refused a texture: " + error.message();
			return nullptr;
		}
		return &(m_textures[source.get()] = {source, std::move(copy)}).copy;
	}

	void Assets::prune()
	{
		pruneCopies(m_meshes);
		pruneCopies(m_textures);
	}
} // namespace lain::render::detail
