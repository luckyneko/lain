#include "heldassets.h"

#include <iterator>
#include <utility>

namespace lain::rigplan::detail
{
	std::shared_ptr<const mesh::Mesh> HeldAssets::mesh(const std::string& key) const
	{
		const auto found = m_meshes.find(key);
		return found == m_meshes.end() ? nullptr : found->second;
	}

	std::shared_ptr<const image::Image> HeldAssets::texture(const std::string& key) const
	{
		const auto found = m_textures.find(key);
		return found == m_textures.end() ? nullptr : found->second;
	}

	std::shared_ptr<const mesh::MeshClip> HeldAssets::prop(const core::Uuid& id) const
	{
		const auto found = m_props.find(id);
		return found == m_props.end() ? nullptr : found->second.asset;
	}

	const BoardSheet* HeldAssets::board(const core::Uuid& id) const
	{
		const auto found = m_boards.find(id);
		return found == m_boards.end() ? nullptr : &found->second.asset;
	}

	bool HeldAssets::propIs(const core::Uuid& id, const std::string& key) const
	{
		const auto found = m_props.find(id);
		return found != m_props.end() && found->second.from == key;
	}

	bool HeldAssets::boardIs(const core::Uuid& id, const std::string& key) const
	{
		const auto found = m_boards.find(id);
		return found != m_boards.end() && found->second.from == key;
	}

	void HeldAssets::keepMesh(const std::string& key, std::shared_ptr<const mesh::Mesh> mesh)
	{
		m_meshes[key] = std::move(mesh);
	}

	void HeldAssets::keepTexture(const std::string& key, std::shared_ptr<const image::Image> texture)
	{
		m_textures[key] = std::move(texture);
	}

	void HeldAssets::keepProp(const core::Uuid& id, const std::string& key, std::shared_ptr<const mesh::MeshClip> clip)
	{
		m_props[id] = {std::move(clip), key};
	}

	void HeldAssets::keepBoard(const core::Uuid& id, const std::string& key, BoardSheet sheet)
	{
		m_boards[id] = {std::move(sheet), key};
	}

	void HeldAssets::keepOnly(const std::set<std::string>& keys, const std::set<core::Uuid>& owners)
	{
		const auto prune = [](auto& map, const auto& keep)
		{
			for (auto it = map.begin(); it != map.end();)
				it = keep.count(it->first) == 0 ? map.erase(it) : std::next(it);
		};
		prune(m_meshes, keys);
		prune(m_textures, keys);
		prune(m_props, owners);
		prune(m_boards, owners);
	}
} // namespace lain::rigplan::detail
