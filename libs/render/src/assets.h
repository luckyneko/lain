#pragma once

// A renderer's copies on its device of the meshes and textures it has drawn. Private to lain::render.

#include <lain/image/image.h>
#include <lain/mesh/mesh.h>

#include <archimedes/acmBuffer.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmTexture.h>

#include <map>
#include <memory>
#include <string>

namespace lain::render::detail
{
	// A mesh as the device holds it: Vertex records and 32-bit indices.
	struct MeshBuffers
	{
		acm::Buffer vertices;
		acm::Buffer indices;
	};

	// Each mesh and texture copied once, the first time it is asked for, and found again by its address: an
	// asset is immutable while a shared_ptr<const> names it, and a weak pointer tells a living source from
	// another that has come to stand where a dead one was.
	class Assets
	{
	public:
		explicit Assets(acm::Device& device);

		// The device's first refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		// `source` on the device, checked (mesh::validate) and copied when it is new. nullptr, with why in
		// `problem`, when it is not a usable mesh or the device refuses it. Good until the next prune().
		const MeshBuffers* mesh(const std::shared_ptr<const mesh::Mesh>& source, std::string& problem);

		// The same for a texture: 8-bit sRGB RGBA with its mip levels, which the device decodes to linear
		// light before it filters. Any other format is converted to it first.
		const acm::Texture* texture(const std::shared_ptr<const image::Image>& source, std::string& problem);

		// Fills the binding of a material that has no texture. No shader uses what it holds.
		const acm::Texture& noTexture() const { return m_noTexture; }

		// How many meshes and textures it holds copies of.
		std::size_t size() const { return m_meshes.size() + m_textures.size(); }

		// Lets go of every copy whose source nothing else holds any more.
		void prune();

	private:
		template <typename Source, typename Copy>
		struct Held
		{
			std::weak_ptr<const Source> source;
			Copy copy;
		};

		acm::Device* m_device;
		std::map<const mesh::Mesh*, Held<mesh::Mesh, MeshBuffers>> m_meshes;
		std::map<const image::Image*, Held<image::Image, acm::Texture>> m_textures;
		acm::Texture m_noTexture;
		acm::Error m_error;
	};
} // namespace lain::render::detail
