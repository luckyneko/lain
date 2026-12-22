#include "viewing.h"

#include <cstddef>
#include <cstdint>

namespace rigplan
{
	namespace math = lain::math;
	namespace rp = lain::rigplan;

	// Where `instance` places its mesh's point `p`.
	static math::Vec3d placed(const lain::render::Instance& instance, const math::Vec3f& p)
	{
		return math::Vec3d(instance.worldFromMesh * math::Vec4d(math::Vec3d(p), 1.0));
	}

	// A box growing to hold what it is given.
	struct GrowingBounds
	{
		std::optional<Bounds> bounds;

		void add(const math::Vec3d& point)
		{
			if (!bounds)
				bounds = Bounds{point, point};
			bounds->lower = math::min(bounds->lower, point);
			bounds->upper = math::max(bounds->upper, point);
		}

		void add(const lain::render::Instance& instance)
		{
			if (!instance.mesh)
				return;
			for (const math::Vec3f& p : instance.mesh->positions)
				add(placed(instance, p));
		}

		void addPath(const rp::Path& path)
		{
			for (const rp::PathKey& key : path.keys)
				add(key.position);
		}
	};

	std::optional<Bounds> boundsOfEverything(const rp::RigPlan& plan, const rp::NominalLayout& layout, const rp::SceneResult& scene)
	{
		GrowingBounds grow;
		for (const rp::SceneInstance& drawn : scene.instances)
			grow.add(drawn.instance);
		for (const rp::NominalLayout::Camera& camera : layout.cameras)
		{
			if (camera.planFromCamera)
				grow.add(camera.planFromCamera->translation());
		}
		for (const rp::NominalLayout::Light& light : layout.lights)
		{
			if (light.planFromLight)
				grow.add(light.planFromLight->translation());
		}
		for (const rp::NominalLayout::Mount& mount : layout.mounts)
		{
			if (mount.planFromMount)
				grow.add(mount.planFromMount->translation());
		}
		for (const rp::BoardMover& board : plan.boards)
			grow.addPath(board.path);
		for (const rp::Prop& prop : plan.props)
		{
			if (prop.path)
				grow.addPath(*prop.path);
		}
		return grow.bounds;
	}

	// Whether the scene instance drawing `owner` is part of what `selection` names.
	static bool owns(const Selection& selection, const rp::SceneOwner& owner)
	{
		switch (owner.object)
		{
			case rp::SceneObject::Room:
				return selection.kind == Selected::Room;
			case rp::SceneObject::Plane:
				return selection.kind == Selected::Plane && selection.id == owner.id;
			case rp::SceneObject::Box:
				return selection.kind == Selected::Box && selection.id == owner.id;
			case rp::SceneObject::Prop:
				return (selection.kind == Selected::Prop || selection.kind == Selected::Key) && selection.id == owner.id;
			case rp::SceneObject::Board:
				return (selection.kind == Selected::Board || selection.kind == Selected::Key) && selection.id == owner.id;
			case rp::SceneObject::Pole:
				return selection.kind == Selected::Mount && selection.id == owner.id;
		}
		return false;
	}

	std::optional<Bounds> boundsOfSelection(const rp::RigPlan& plan, const rp::NominalLayout& layout, const rp::SceneResult& scene,
											const Selection& selection)
	{
		if (selection.kind == Selected::Nothing || selection.kind == Selected::Plan || selection.kind == Selected::Specification)
			return boundsOfEverything(plan, layout, scene);

		GrowingBounds grow;
		for (const rp::SceneInstance& drawn : scene.instances)
		{
			if (owns(selection, drawn.owner))
				grow.add(drawn.instance);
		}
		// What has no instance of its own: a camera, a light, a fixed point, a key, and what a mount carries.
		for (std::size_t i = 0; i < plan.cameras.size() && i < layout.cameras.size(); ++i)
		{
			const bool chosen = (selection.kind == Selected::Camera && selection.id == plan.cameras[i].id) ||
								(selection.kind == Selected::Mount && selection.id == plan.cameras[i].mount);
			if (chosen && layout.cameras[i].planFromCamera)
				grow.add(layout.cameras[i].planFromCamera->translation());
		}
		for (std::size_t i = 0; i < plan.lights.size() && i < layout.lights.size(); ++i)
		{
			const bool chosen = (selection.kind == Selected::Light && selection.id == plan.lights[i].id) ||
								(selection.kind == Selected::Mount && selection.id == plan.lights[i].mount);
			if (chosen && layout.lights[i].planFromLight)
				grow.add(layout.lights[i].planFromLight->translation());
		}
		for (const rp::NominalLayout::Mount& mount : layout.mounts)
		{
			if (selection.kind == Selected::Mount && selection.id == mount.id && mount.planFromMount)
				grow.add(mount.planFromMount->translation());
		}
		if (selection.kind == Selected::Key)
		{
			const rp::Path* path = pathOf(plan, selection.id);
			if (path && selection.key < path->keys.size())
				grow.add(path->keys[selection.key].position);
		}
		else if (selection.kind == Selected::Board || selection.kind == Selected::Prop)
		{
			if (const rp::Path* path = pathOf(plan, selection.id))
				grow.addPath(*path);
		}
		if (!grow.bounds)
			return std::nullopt;

		// Half a metre across at least, about its centre.
		Bounds& b = *grow.bounds;
		const math::Vec3d centre = (b.lower + b.upper) / 2.0;
		const math::Vec3d half = math::max((b.upper - b.lower) / 2.0, math::Vec3d{0.25});
		return Bounds{centre - half, centre + half};
	}

	std::vector<bool> cutawayMask(const rp::RigPlan& plan, const rp::SceneResult& scene, const math::Vec3d& eye)
	{
		std::vector<bool> hidden(scene.instances.size(), false);
		if (!plan.room)
			return hidden;
		const math::Vec3d inside{plan.room->centre.x, plan.room->centre.y, plan.room->size.z / 2.0};
		for (std::size_t i = 0; i < scene.instances.size(); ++i)
		{
			if (scene.instances[i].owner.object != rp::SceneObject::Room)
				continue;
			const lain::render::Instance& instance = scene.instances[i].instance;
			if (!instance.mesh)
				continue;
			const lain::mesh::Mesh& mesh = *instance.mesh;
			if (mesh.indices.size() < 3)
				continue;
			// The surface's plane, from its first triangle; whichever way it winds, the room's inside and the
			// eye on opposite sides of it is the eye outside the surface.
			const auto at = [&](std::uint32_t index)
			{ return placed(instance, mesh.positions[index]); };
			const math::Vec3d a = at(mesh.indices[0]);
			const math::Vec3d n = math::cross(at(mesh.indices[1]) - a, at(mesh.indices[2]) - a);
			hidden[i] = math::dot(eye - a, n) * math::dot(inside - a, n) < 0.0;
		}
		return hidden;
	}

	rp::SceneResult cutaway(const rp::RigPlan& plan, const rp::SceneResult& scene, const math::Vec3d& eye)
	{
		const std::vector<bool> hidden = cutawayMask(plan, scene, eye);
		rp::SceneResult shown;
		for (std::size_t i = 0; i < scene.instances.size(); ++i)
		{
			if (!hidden[i])
				shown.instances.push_back(scene.instances[i]);
		}
		shown.lights = scene.lights;
		shown.problems = scene.problems;
		return shown;
	}

	void drawFloorGrid(lain::render::Draw& draw, const rp::RigPlan& plan)
	{
		math::Vec3d origin{0.0};
		math::Vec2d extent{20.0};
		if (plan.room && plan.room->size.x > 0.0 && plan.room->size.y > 0.0) // a room of no floor is check()'s to report
		{
			origin = {plan.room->centre.x, plan.room->centre.y, 0.0};
			extent = {plan.room->size.x / 2.0, plan.room->size.y / 2.0};
		}
		const math::RigidTransformd planFromGrid{math::Quatd{1.0, 0.0, 0.0, 0.0}, origin};
		draw.grid(planFromGrid, extent, 0.1, {0.25f, 0.25f, 0.25f, 1.0f});
		draw.grid(planFromGrid, extent, 1.0, {0.5f, 0.5f, 0.5f, 1.0f});
	}
} // namespace rigplan
