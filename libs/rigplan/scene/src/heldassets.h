#pragma once

// The assets a rig plan's scenes are drawn from, once made. Private to lain::rigplan::scene.

#include "boardsheet.h"

#include <lain/core/uuid.h>
#include <lain/image/image.h>
#include <lain/mesh/mesh.h>

#include <map>
#include <memory>
#include <set>
#include <string>

namespace lain::rigplan::detail
{
	// Each asset under what it was made from (assetkeys.h), so one asked for by what the plan says now is
	// the one the plan now means, or is not held. A prop's and a board's are found by their owner instead,
	// since they are drawn as last made while a newer one is on its way, and say what they were made from
	// when asked.
	class HeldAssets
	{
	public:
		// The mesh of a surface or a pole (meshKey), or null.
		std::shared_ptr<const mesh::Mesh> mesh(const std::string& key) const;
		// A picture (pictureKey) or a bake (bakeKey), or null.
		std::shared_ptr<const image::Image> texture(const std::string& key) const;
		// The prop's mesh, a clip of one, or its mesh clip, as last read, or null.
		std::shared_ptr<const mesh::MeshClip> prop(const core::Uuid& id) const;
		// The board as last drawn, or null. Good until the assets change.
		const BoardSheet* board(const core::Uuid& id) const;

		// Whether the prop's mesh, or the board's drawing, was made from what `key` says (propKey, boardKey).
		bool propIs(const core::Uuid& id, const std::string& key) const;
		bool boardIs(const core::Uuid& id, const std::string& key) const;

		void keepMesh(const std::string& key, std::shared_ptr<const mesh::Mesh> mesh);
		void keepTexture(const std::string& key, std::shared_ptr<const image::Image> texture);
		// In place of what the prop or the board had.
		void keepProp(const core::Uuid& id, const std::string& key, std::shared_ptr<const mesh::MeshClip> clip);
		void keepBoard(const core::Uuid& id, const std::string& key, BoardSheet sheet);

		// Drops every mesh and texture whose key is not in `keys`, and every prop and board not in `owners`.
		void keepOnly(const std::set<std::string>& keys, const std::set<core::Uuid>& owners);

	private:
		template <typename Asset>
		struct Made
		{
			Asset asset;
			std::string from; // its key
		};

		std::map<std::string, std::shared_ptr<const mesh::Mesh>> m_meshes;
		std::map<std::string, std::shared_ptr<const image::Image>> m_textures;
		std::map<core::Uuid, Made<std::shared_ptr<const mesh::MeshClip>>> m_props;
		std::map<core::Uuid, Made<BoardSheet>> m_boards;
	};
} // namespace lain::rigplan::detail
