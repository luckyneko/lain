#include "assets.h"

#include "blocks.h"
#include "buffers.h"

#include <lain/image/convert.h>

#include <cstddef>
#include <cstdint>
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

	acm::Error Assets::mesh(const std::shared_ptr<const mesh::Mesh>& source, MeshBuffers& buffers)
	{
		if (const MeshBuffers* held = find(m_meshes, source))
		{
			buffers = *held;
			return {};
		}
		const std::vector<std::string> invalid = mesh::validate(*source);
		if (!invalid.empty())
			return acm::Error("a mesh: " + invalid.front());
		MeshBuffers copy;
		acm::Error error = makeBuffer(*m_device, acm::BufferUsage::Vertex, verticesOf(*source), copy.vertices);
		if (!error)
			error = makeBuffer(*m_device, acm::BufferUsage::Index, source->indices, copy.indices);
		if (error)
			return acm::Error("the device refused a mesh: " + error.message());
		buffers = copy;
		m_meshes[source.get()] = {source, std::move(copy)};
		return {};
	}

	acm::Error Assets::texture(const std::shared_ptr<const image::Image>& source, acm::Texture& texture)
	{
		if (const acm::Texture* held = find(m_textures, source))
		{
			texture = *held;
			return {};
		}
		image::Image converted;
		if (source->pixelFormat() != image::PixelFormat::RGBA8 || source->colorSpace() != image::ColorSpace::sRGB)
		{
			converted = image::convert(*source, image::PixelFormat::RGBA8, image::ColorSpace::sRGB);
			if (!converted.valid())
				return acm::Error("a texture could not be converted to 8-bit sRGB");
		}
		const image::Image& pixels = converted.valid() ? converted : *source;
		acm::TextureConfig config;
		config.mipmapped = true;
		acm::Texture copy = m_device->createTexture(acm::Format::R8G8B8A8_Srgb, acm::Extent2D{std::uint32_t(pixels.width()), std::uint32_t(pixels.height())}, config);
		if (const acm::Error error = copy.valid() ? copy.upload(pixels.data(), pixels.byteSize()) : copy.error())
			return acm::Error("the device refused a texture: " + error.message());
		texture = copy;
		m_textures[source.get()] = {source, std::move(copy)};
		return {};
	}

	void Assets::prune()
	{
		pruneCopies(m_meshes);
		pruneCopies(m_textures);
	}
} // namespace lain::render::detail
