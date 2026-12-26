#include "scenebuild.h"

#include "assetkeys.h"
#include "surfaces.h"

#include <lain/image/image.h>
#include <lain/math/types.h>
#include <lain/mesh/mesh.h>
#include <lain/string/format.h>

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace lain::rigplan::detail
{
	// A surface waiting on its asset: a matte mid grey, never the white a missing texture leaves.
	static constexpr image::ColorRGBf kAwaited{0.5f, 0.5f, 0.5f};

	// `material` for every material `mesh` names: a surface drawn plain, or in one colour throughout.
	static std::vector<render::Material> throughout(const mesh::Mesh& mesh, const render::Material& material)
	{
		return std::vector<render::Material>(mesh.materials.size(), material);
	}

	// `plan`'s scene, its mounts and lights where `mounts` and `lights` have them: a realisation's, or the
	// nominal layout's. One without a pose is not drawn.
	static SceneResult buildScene(const RigPlan& plan, const Poses& mounts, const Poses& lights, const HeldAssets& assets, std::size_t frame,
								  Drawn drawn)
	{
		SceneResult result;
		const bool still = drawn == Drawn::Static;

		// Every surface of a static scene is drawn plain: a distance pass reads no material.
		const render::Material plain;
		const image::ColorRGBf white{1.0f, 1.0f, 1.0f};

		auto picture = [&](const core::Uri& uri, const std::string& owner) -> std::shared_ptr<const image::Image>
		{
			std::shared_ptr<const image::Image> held = assets.texture(pictureKey(uri));
			if (!held)
				result.problems.push_back(string::format("{}: the assets hold no picture {}", owner, uri));
			return held;
		};
		auto place = [&](render::Instance instance, SceneOwner owner)
		{ result.instances.push_back({owner, std::move(instance)}); };

		for (const Surface& surface : surfacesOf(plan))
		{
			const std::shared_ptr<const mesh::Mesh> mesh = assets.mesh(meshKey(surface));
			if (!mesh)
			{
				result.problems.push_back(string::format("{}: the assets hold no mesh for it", surface.owner));
				continue;
			}
			if (still)
			{
				place(render::Instance{mesh, math::Mat4d{1.0}, throughout(*mesh, plain)}, surface.object);
				continue;
			}
			render::Material material;
			if (const auto* colour = std::get_if<SolidColour>(&surface.material->surface))
			{
				material = render::Material{colour->colour};
			}
			else
			{
				std::shared_ptr<const image::Image> texture;
				if (const auto* image = std::get_if<ImageTexture>(&surface.material->surface))
				{
					texture = picture(image->image, surface.owner);
				}
				else
				{
					texture = assets.texture(bakeKey(bakeOf(std::get<image::ProceduralTexture>(surface.material->surface), surface)));
					if (!texture)
						result.problems.push_back(string::format("{}: the assets hold no bake of its procedural texture", surface.owner));
				}
				material = texture ? render::Material{white, texture} : render::Material{kAwaited};
			}
			material.specular = surface.material->specular;
			material.shininess = float(surface.material->shininess);
			place(render::Instance{mesh, math::Mat4d{1.0}, throughout(*mesh, material)}, surface.object);
		}

		for (const Prop& prop : plan.props)
		{
			if (still && (prop.path || prop.clip))
				continue; // it moves, or changes shape
			const std::string owner = string::format("prop '{}'", prop.name);
			const std::shared_ptr<const mesh::MeshClip> clip = assets.prop(prop.id);
			if (!clip)
			{
				result.problems.push_back(string::format("{}: the assets hold no mesh for it", owner));
				continue;
			}
			const std::size_t shown = mesh::clipFrame(*clip, frame, plan.timeline.rate);
			std::shared_ptr<const mesh::Mesh> mesh(clip, &clip->frames[shown]); // shares the clip's lifetime, copies nothing
			if (still)
			{
				std::vector<render::Material> materials = throughout(*mesh, plain);
				place(render::Instance{std::move(mesh), planFromProp(prop, frame), std::move(materials)}, {SceneObject::Prop, prop.id});
				continue;
			}
			std::vector<render::Material> materials;
			for (const mesh::Material& own : mesh->materials)
			{
				// MTL multiplies Kd by map_Kd, as the renderer does.
				std::shared_ptr<const image::Image> texture = own.diffuseTexture ? picture(*own.diffuseTexture, owner) : nullptr;
				const bool awaited = own.diffuseTexture && !texture;
				render::Material material{awaited ? kAwaited : own.diffuse, std::move(texture)};
				material.specular = own.specular;
				material.shininess = own.shininess;
				materials.push_back(std::move(material));
			}
			place(render::Instance{std::move(mesh), planFromProp(prop, frame), std::move(materials)}, {SceneObject::Prop, prop.id});
		}

		for (const BoardMover& board : plan.boards)
		{
			if (still)
				break; // a board is a mover
			const BoardSheet* drawing = assets.board(board.id);
			if (!drawing)
			{
				result.problems.push_back(string::format("board '{}': the assets hold no drawing of it", board.name));
				continue;
			}
			const math::Mat4d planFromSheet = planFromBoard(board, frame).matrix();
			place(render::Instance{drawing->print, planFromSheet, throughout(*drawing->print, render::Material{white, drawing->raster})},
				  {SceneObject::Board, board.id});
			place(render::Instance{drawing->back, planFromSheet, throughout(*drawing->back, render::Material{white})}, {SceneObject::Board, board.id});
		}

		// Each pole, floor to top at its mount (CONTEXT.md, "Mount"): real geometry, occluding what is
		// behind it. A pole states no material yet, so it is a matte mid grey.
		for (const Mount& mount : plan.mounts)
		{
			const auto* pole = std::get_if<Pole>(&mount.kind);
			if (!pole)
				continue;
			const math::RigidTransformd* planFromMount = findPose(mounts, mount.id);
			if (!planFromMount)
				continue;
			const std::shared_ptr<const mesh::Mesh> mesh = assets.mesh(meshKey(*pole));
			if (!mesh)
			{
				result.problems.push_back(string::format("pole '{}': the assets hold no mesh for it", mount.name));
				continue;
			}
			const render::Material grey = still ? plain : render::Material{{0.5f, 0.5f, 0.5f}};
			place(render::Instance{mesh, planFromMount->matrix(), throughout(*mesh, grey)}, {SceneObject::Pole, mount.id});
		}

		for (const PlacedLight& placed : plan.lights)
		{
			if (still)
				break; // a distance pass reads no light
			const math::RigidTransformd* planFromLight = findPose(lights, placed.id);
			if (!planFromLight)
				continue;
			const LightSpecification* specification = findLight(plan.specifications, placed.light);
			if (!specification)
			{
				result.problems.push_back(string::format("light '{}': no specification '{}'", placed.name, placed.light));
				continue;
			}
			render::Light light{planFromLight->translation(), specification->colour, specification->intensity};
			if (specification->kind == LightKind::Spot)
			{
				light.direction = planFromLight->rotate({0.0, 0.0, 1.0}); // camera-frame axes: it shines along +Z
				light.innerDegrees = specification->innerConeDegrees;
				light.outerDegrees = specification->outerConeDegrees;
			}
			result.lights.push_back(light);
		}
		return result;
	}

	SceneResult realisedScene(const Realisation& realisation, const HeldAssets& assets, std::size_t frame, Drawn drawn)
	{
		const RigPlan& plan = realisation.plan;
		SceneResult result = buildScene(plan, realisation.mounts, realisation.lights, assets, frame, drawn);
		for (const Mount& mount : plan.mounts)
		{
			if (!findPose(realisation.mounts, mount.id))
				result.problems.push_back(string::format("mount '{}': the realisation holds no pose for it", mount.name));
		}
		for (const PlacedLight& light : plan.lights)
		{
			if (!findPose(realisation.lights, light.id))
				result.problems.push_back(string::format("light '{}': the realisation holds no pose for it", light.name));
		}
		return result;
	}

	SceneResult nominalScene(const RigPlan& plan, const HeldAssets& assets, std::size_t frame, Drawn drawn)
	{
		const NominalLayout layout = nominalLayout(plan);
		return buildScene(plan, layout.mounts, layout.lights, assets, frame, drawn);
	}
} // namespace lain::rigplan::detail
