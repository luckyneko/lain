#include "planmeshes.h"

#include <lain/math/types.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <utility>
#include <variant>

namespace lain::rigplan::detail
{
	// Where a surface's material puts its texture at (s, t), metres from its corner along across and up:
	// a picture once every tile, upright from the side the surface faces; a procedural surface its own
	// bake, covering it from its corner, so texel (i, j) is proceduralGrey at ((i + 0.5) / d, (j + 0.5) / d)
	// metres along across and up (the renderer reads OBJ's v upward, so v runs down from 1 to put row j at
	// t = j / d); a flat colour nowhere.
	static std::function<math::Vec2f(double, double)> uvOf(const Surface& surface)
	{
		if (const auto* image = std::get_if<ImageTexture>(&surface.material->surface))
		{
			const math::Vec2d tile = image->tile;
			return [tile](double s, double t)
			{ return math::Vec2f{float(s / tile.x), float(t / tile.y)}; };
		}
		if (const auto* procedural = std::get_if<image::ProceduralTexture>(&surface.material->surface))
		{
			const Bake bake = bakeOf(*procedural, surface);
			return [bake](double s, double t)
			{ return math::Vec2f{float(s * bake.texelsPerMetre / bake.width), float(1 - t * bake.texelsPerMetre / bake.height)}; };
		}
		return [](double, double)
		{ return math::Vec2f{0.0f}; };
	}

	std::shared_ptr<const mesh::Mesh> surfaceMesh(const Surface& surface)
	{
		const math::Vec3d across = math::cross(surface.up, surface.facing);
		const math::Vec3d origin = surface.centre - across * (surface.width / 2) - surface.up * (surface.height / 2);
		const std::function<math::Vec2f(double, double)> uvAt = uvOf(surface);
		mesh::Mesh mesh;
		const std::pair<double, double> corners[4] = {{0.0, 0.0}, {surface.width, 0.0}, {surface.width, surface.height}, {0.0, surface.height}};
		for (const auto& [s, t] : corners)
		{
			mesh.positions.push_back(math::Vec3f{origin + across * s + surface.up * t});
			mesh.normals.push_back(math::Vec3f{surface.facing});
			mesh.uvs.push_back(uvAt(s, t));
		}
		mesh.indices = {0, 1, 2, 0, 2, 3};
		mesh.parts = {{0, 0, 6}};
		mesh.materials = {mesh::Material{}};
		return std::make_shared<const mesh::Mesh>(std::move(mesh));
	}

	std::shared_ptr<const mesh::Mesh> poleMesh(const Pole& pole)
	{
		constexpr int segments = 32;
		const float radius = float(pole.diameter / 2);
		const float height = float(pole.height);
		mesh::Mesh mesh;
		for (int i = 0; i < segments; ++i)
		{
			const double angle = 2 * 3.14159265358979323846 * i / segments;
			const math::Vec3f out{float(std::cos(angle)), float(std::sin(angle)), 0.0f};
			mesh.positions.push_back(out * radius);
			mesh.positions.push_back(out * radius + math::Vec3f{0.0f, 0.0f, height});
			mesh.normals.push_back(out);
			mesh.normals.push_back(out);
		}
		const auto top = std::uint32_t(mesh.positions.size());
		mesh.positions.push_back({0.0f, 0.0f, height});
		mesh.normals.push_back({0.0f, 0.0f, 1.0f});
		for (int i = 0; i < segments; ++i)
		{
			mesh.positions.push_back(mesh.positions[std::size_t(2 * i + 1)]);
			mesh.normals.push_back({0.0f, 0.0f, 1.0f});
		}
		for (std::uint32_t i = 0; i < segments; ++i)
		{
			const std::uint32_t next = (i + 1) % segments;
			const std::uint32_t side[6] = {2 * i, 2 * next, 2 * next + 1, 2 * i, 2 * next + 1, 2 * i + 1};
			mesh.indices.insert(mesh.indices.end(), std::begin(side), std::end(side));
			const std::uint32_t cap[3] = {top, top + 1 + i, top + 1 + next};
			mesh.indices.insert(mesh.indices.end(), std::begin(cap), std::end(cap));
		}
		mesh.uvs.assign(mesh.positions.size(), math::Vec2f{0.0f});
		mesh.parts = {{0, 0, std::uint32_t(mesh.indices.size())}};
		mesh.materials = {mesh::Material{}};
		return std::make_shared<const mesh::Mesh>(std::move(mesh));
	}
} // namespace lain::rigplan::detail
