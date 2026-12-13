#pragma once

// What a renderer copies to the device to draw (Renderer's rule): each mesh and texture once, held
// while its source lives, a scene's placements, materials and lights whenever it differs from the scenes
// drawn lately, and the ray table of each camera model drawn through, built on the task pool and held
// while the model lives. Private to lain::render.

#include "lain/render/camera.h"
#include "lain/render/renderer.h"
#include "lain/render/scene.h"
#include "raytable.h"

#include <lain/camera/cameramodel.h>
#include <lain/image/image.h>
#include <lain/mesh/mesh.h>
#include <lain/task/task.h>

#include <archimedes/acmBuffer.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmTexture.h>

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lain::render::detail
{
	// A mesh as the device holds it.
	struct MeshBuffers
	{
		acm::Buffer vertices;
		acm::Buffer indices;
	};

	// One scene on the device, ready to draw from any camera. Its meshes and textures are the cache's
	// copies, shared with every other scene that names them; its materials are its own, one per distinct
	// material however many instances share it. Immutable once made, so it is shared by every target that
	// draws it.
	struct DeviceScene
	{
		std::vector<MeshBuffers> meshes;
		std::vector<acm::Texture> textures;
		acm::Texture white;	 // fills the binding of a material without a texture
		acm::Buffer objects; // an ObjectConstants per instance
		acm::Buffer lights;	 // a LightConstants per light, and one when there is none
		std::vector<acm::Buffer> materials;
		std::vector<std::optional<std::size_t>> materialTextures; // per material, its texture's index

		// One draw per part of each instance, in the scene's order.
		struct Draw
		{
			std::size_t mesh;
			std::size_t material;
			std::uint32_t object; // its instance's index into objects
			std::uint32_t firstIndex;
			std::uint32_t indexCount;
		};
		std::vector<Draw> draws;

		image::ColorRGBf ambient;
		image::ColorRGBf background;
		std::uint32_t lightCount = 0;
	};

	// A ray table on the device (ADR-0028): what every capture through it reads and none writes. Its
	// corners in bands, each within the least storage buffer every device binds, and its tiles' constants,
	// with the table itself, whose faces and tiles a capture's views are made from.
	struct DeviceRayTable
	{
		std::shared_ptr<const RayTable> source;

		struct Band
		{
			std::uint32_t first = 0; // its first camera row
			std::uint32_t end = 0;	 // and its end
			acm::Buffer corners;	 // (end - first + 1) x (width + 1) vec4s
			acm::Buffer constants;	 // its BandConstants
		};
		std::vector<Band> bands;
		acm::Buffer tiles;			 // a TileConstants per tile of the table
		acm::Extent2D largest{1, 1}; // its largest tile, which a capture's intermediate image holds
		std::uint32_t width = 0;	 // the camera's image
		std::uint32_t height = 0;	 //
		std::uint32_t samples = 0;	 // s, its rays a side per pixel
	};

	// The renderer's copies on its device, of the assets its scenes and cameras name, by the address of
	// each source: an asset is immutable while a shared_ptr<const> names it, so its address names it, and
	// a weak pointer tells a living source from another that has come to stand at a dead one's address.
	// It lets go of a copy when it next brings something new to the device after the last thing holding
	// the copy's source has let go of it.
	//
	// A camera model is a source too: the cache builds its ray table, at the settings a lens asks for,
	// with tiles no larger than the device draws, on the task pool the first time the lens is asked about,
	// and keeps it, and its refusal, while the model lives.
	class AssetCache
	{
	public:
		explicit AssetCache(acm::Device& device);
		AssetCache(const AssetCache&) = delete;
		AssetCache& operator=(const AssetCache&) = delete;
		// Waits for any ray table it is still building, so nothing it started outlives it.
		~AssetCache();

		// The largest tile side, in texels, its device draws: the least of the device's largest texture,
		// framebuffer and viewport sides.
		std::uint32_t maxTileSide() const;

		// `scene` on the device: the one of a scene drawn lately that equals it, or one made against the
		// copies the cache holds, once `scene` is checked. Or why not.
		struct SceneResult
		{
			std::shared_ptr<const DeviceScene> scene;
			std::vector<std::string> problems;
		};
		SceneResult upload(const Scene& scene);

		// `lens` names a model in each of these three (Camera::problems says when it does not).

		// Whether `lens`'s ray table is built, or refused, without waiting: when it is not, its build is
		// started on the task pool, if it had not been.
		bool ready(const ModelLens& lens);

		// `lens`'s ray table built, waiting for it (and running other pool work meanwhile): why it was
		// refused, or empty.
		std::vector<std::string> prepare(const ModelLens& lens);

		// `lens`'s ray table on the device, built and copied the first time it is drawn. Or why not: its
		// build's refusal, or the device's.
		struct DeviceRayTableResult
		{
			std::shared_ptr<const DeviceRayTable> table;
			std::vector<std::string> problems;
		};
		DeviceRayTableResult upload(const ModelLens& lens);

		Renderer::DeviceCopies uploaded() const { return m_uploaded; }
		Renderer::DeviceCopies held() const;

	private:
		template <typename Source, typename Copy>
		struct Held
		{
			std::weak_ptr<const Source> source;
			Copy copy;
		};

		// One model's ray table at the settings a lens asked for: being built, built (and copied to the
		// device once drawn), or refused.
		struct Rays
		{
			std::weak_ptr<const camera::CameraModel> model;
			const camera::CameraModel* address = nullptr; // what a lens naming the same model points at
			CaptureSettings settings;					  // as the lens asked, before the device's tile side
			std::optional<task::Handle<RayTableResult>> building;
			std::shared_ptr<const RayTable> table;
			std::vector<std::string> problems; // why it was refused
			std::shared_ptr<const DeviceRayTable> copy;
		};

		// `lens`'s entry: the one for its model and settings, or a new one, its build started.
		Rays& raysFor(const ModelLens& lens);
		// Takes in `rays`' build once it has finished, waiting for it when `wait`.
		static void collect(Rays& rays, bool wait);
		std::vector<std::string> copyToDevice(Rays& rays);

		// Lets go of every copy whose source nothing else holds, and every ray table whose model nothing
		// does, once its build has finished.
		void prune();
		std::vector<std::string> meshOnDevice(const std::shared_ptr<const mesh::Mesh>& source, MeshBuffers& out);
		std::vector<std::string> textureOnDevice(const std::shared_ptr<const image::Image>& source, acm::Texture& out);
		SceneResult make(const Scene& scene);

		acm::Device* m_device;
		std::map<const mesh::Mesh*, Held<mesh::Mesh, MeshBuffers>> m_meshes;
		std::map<const image::Image*, Held<image::Image, acm::Texture>> m_textures;
		std::list<Rays> m_rays; // a list, so an entry stays where it is while others are pruned
		acm::Texture m_white;	// made at the first scene

		// The scenes drawn lately, the latest first, each with its copy: one drawn again unchanged is drawn
		// from it. Each holds its assets, so they stay on the device while it is here.
		struct Drawn
		{
			Scene scene;
			std::shared_ptr<const DeviceScene> copy;
		};
		std::vector<Drawn> m_drawn;
		static constexpr std::size_t kDrawn = 4;

		Renderer::DeviceCopies m_uploaded;
	};
} // namespace lain::render::detail
