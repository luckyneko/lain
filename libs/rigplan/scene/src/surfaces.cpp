#include "surfaces.h"

#include "lain/rigplan/scene/sceneassets.h"

#include <lain/core/random.h>
#include <lain/string/format.h>

#include <algorithm>
#include <cmath>

namespace lain::rigplan::detail
{
	std::vector<Surface> surfacesOf(const RigPlan& plan)
	{
		const math::Vec3d X{1.0, 0.0, 0.0}, Y{0.0, 1.0, 0.0}, Z{0.0, 0.0, 1.0};
		std::vector<Surface> surfaces;
		if (plan.room)
		{
			const Room& room = *plan.room;
			const double cx = room.centre.x, cy = room.centre.y;
			const double sx = room.size.x, sy = room.size.y, sz = room.size.z;
			auto add = [&](const char* name, const RoomSurface& s, math::Vec3d centre, math::Vec3d facing, math::Vec3d up, double w, double h)
			{
				if (s.present)
					surfaces.push_back({{SceneObject::Room, core::Uuid{}}, string::format("the room's {}", name), string::format("room/{}", name), centre, facing, up, w, h, &s.material});
			};
			// Each faces in. A floor reads with north at its top seen from above, a ceiling seen from below.
			add("floor", room.floor, {cx, cy, 0.0}, Z, Y, sx, sy);
			add("ceiling", room.ceiling, {cx, cy, sz}, -Z, Y, sx, sy);
			add("north wall", room.north, {cx, cy + sy / 2, sz / 2}, -Y, Z, sx, sz);
			add("south wall", room.south, {cx, cy - sy / 2, sz / 2}, Y, Z, sx, sz);
			add("east wall", room.east, {cx + sx / 2, cy, sz / 2}, -X, Z, sy, sz);
			add("west wall", room.west, {cx - sx / 2, cy, sz / 2}, X, Z, sy, sz);
		}

		for (const Plane& plane : plan.planes)
		{
			// Turned as a camera is: at rest it faces a camera at rest, whose up is the plan's +Z.
			const math::RigidTransformd pose = mountFromPlacement(plane.centre, plane.aim);
			surfaces.push_back({{SceneObject::Plane, plane.id}, string::format("plane '{}'", plane.name), plane.id.toString(), plane.centre, pose.rotate({0.0, 0.0, -1.0}), pose.rotate({0.0, -1.0, 0.0}), plane.size.x, plane.size.y, &plane.material});
		}

		for (const Box& box : plan.boxes)
		{
			const math::Quatd yaw = math::angleAxis(math::radians(box.yawDegrees), Z);
			const math::Vec3d h = box.size / 2.0;
			const math::Vec3d c = box.centre;
			auto add = [&](const char* face, math::Vec3d centre, math::Vec3d facing, math::Vec3d up, double w, double height)
			{
				surfaces.push_back({{SceneObject::Box, box.id}, string::format("box '{}'", box.name), string::format("{}/{}", box.id.toString(), face), centre, facing, up, w, height, &box.material});
			};
			// Each faces out, the sides reading upright, the top with the box's +Y at its top.
			add("+x", c + yaw * math::Vec3d{h.x, 0.0, 0.0}, yaw * X, Z, box.size.y, box.size.z);
			add("-x", c - yaw * math::Vec3d{h.x, 0.0, 0.0}, -(yaw * X), Z, box.size.y, box.size.z);
			add("+y", c + yaw * math::Vec3d{0.0, h.y, 0.0}, yaw * Y, Z, box.size.x, box.size.z);
			add("-y", c - yaw * math::Vec3d{0.0, h.y, 0.0}, -(yaw * Y), Z, box.size.x, box.size.z);
			add("+z", c + math::Vec3d{0.0, 0.0, h.z}, Z, yaw * Y, box.size.x, box.size.y);
			add("-z", c - math::Vec3d{0.0, 0.0, h.z}, -Z, yaw * Y, box.size.x, box.size.y);
		}
		return surfaces;
	}

	// The material's seed mixed with the surface's identity, FNV-1a then one SplitMix64 step, so the
	// same on every platform and different for every surface.
	static std::uint64_t surfaceSeed(std::uint64_t seed, const std::string& identity)
	{
		std::uint64_t hash = 1469598103934665603ull;
		for (const unsigned char c : identity)
		{
			hash ^= c;
			hash *= 1099511628211ull;
		}
		return core::splitMix64(seed ^ hash, 1);
	}

	Bake bakeOf(const image::ProceduralTexture& texture, const Surface& surface)
	{
		const double density =
			std::min({kBakedTexelsPerCell / texture.cell, kMaxBakedTexels / surface.width, kMaxBakedTexels / surface.height});
		const auto texels = [&](double metres)
		{ return std::clamp(int(std::ceil(metres * density)), 1, kMaxBakedTexels); };
		return {surfaceSeed(texture.seed, surface.identity), texture.cell, density, texels(surface.width), texels(surface.height)};
	}
} // namespace lain::rigplan::detail
