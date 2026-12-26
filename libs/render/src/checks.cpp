#include "checks.h"

#include <lain/math/finite.h>
#include <lain/string/format.h>

#include <cmath>
#include <cstddef>
#include <variant>

namespace lain::render::detail
{
	static bool usableColour(const image::ColorRGBf& c)
	{
		return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && c.r >= 0 && c.g >= 0 && c.b >= 0;
	}

	static std::string materialProblem(const Material& material)
	{
		if (!usableColour(material.diffuse) || !usableColour(material.specular))
			return "a colour is negative or not finite";
		if (!std::isfinite(material.shininess) || material.shininess < 0)
			return "its shininess is negative or not finite";
		if (material.texture && !material.texture->valid())
			return "its texture is empty";
		if (material.texture && material.texture->colorSpace() == image::ColorSpace::Unspecified)
			return "its texture does not say what colour space its values are in";
		return {};
	}

	static std::string instanceProblem(const Instance& instance)
	{
		if (!instance.mesh)
			return "its mesh is missing";
		if (!math::isFinite(instance.worldFromMesh))
			return "its transform is not finite";
		for (std::size_t m = 0; m < instance.materials.size(); ++m)
		{
			const std::string problem = materialProblem(instance.materials[m]);
			if (!problem.empty())
				return string::format("its material {}: {}", m, problem);
		}
		return {};
	}

	static std::string lightProblem(const Light& light)
	{
		if (!math::isFinite(light.position))
			return "its position is not finite";
		if (!usableColour(light.colour) || !std::isfinite(light.intensity) || light.intensity < 0)
			return "its colour or intensity is negative or not finite";
		if (!math::isFinite(light.direction) || !(math::length(light.direction) > 0))
			return "it has no direction";
		if (!(light.innerDegrees >= 0 && light.innerDegrees <= light.outerDegrees && light.outerDegrees <= 180))
			return string::format("it shines from {} to {} degrees, not 0 <= inner <= outer <= 180", light.innerDegrees, light.outerDegrees);
		return {};
	}

	static std::string markProblem(const Draw::Mark& mark)
	{
		for (const math::Vec3d& point : mark.points)
		{
			if (!math::isFinite(point))
				return "a point is not finite";
		}
		const image::ColorRGBAf& c = mark.colour;
		if (!usableColour(image::ColorRGBf{c.r, c.g, c.b}) || !(c.a >= 0 && c.a <= 1))
			return "its colour is negative or not finite, or its alpha is not 0 to 1";
		if (mark.shape == Draw::Mark::Shape::Line && !(std::isfinite(mark.width) && mark.width > 0))
			return "its width is not positive and finite";
		if (mark.shape == Draw::Mark::Shape::Grid)
		{
			if (!(std::isfinite(mark.spacing) && mark.spacing > 0))
				return "its spacing is not positive and finite";
			if (mark.points[1] == mark.points[0] || mark.points[2] == mark.points[0])
				return "it has no extent";
		}
		return {};
	}

	std::string cameraProblem(const Camera& camera)
	{
		if (!math::isFinite(camera.worldFromCamera))
			return "the camera's pose is not finite";
		if (!(camera.nearPlane > 0 && camera.nearPlane < camera.farPlane && std::isfinite(camera.farPlane)))
			return string::format("the camera sees from {} m to {} m, not 0 < near < far", camera.nearPlane, camera.farPlane);
		return {};
	}

	std::string sceneProblem(const Scene& scene)
	{
		for (std::size_t i = 0; i < scene.instances.size(); ++i)
		{
			const std::string problem = instanceProblem(scene.instances[i]);
			if (!problem.empty())
				return string::format("the scene's instance {}: {}", i, problem);
		}
		for (std::size_t l = 0; l < scene.lights.size(); ++l)
		{
			const std::string problem = lightProblem(scene.lights[l]);
			if (!problem.empty())
				return string::format("the scene's light {}: {}", l, problem);
		}
		if (!usableColour(scene.ambient) || !usableColour(scene.background))
			return "the scene's ambient or background colour is negative or not finite";
		return {};
	}

	std::string drawProblem(const Draw& draw)
	{
		for (std::size_t m = 0; m < draw.marks().size(); ++m)
		{
			const std::string problem = markProblem(draw.marks()[m]);
			if (!problem.empty())
				return string::format("mark {} drawn over the scene: {}", m, problem);
		}
		return {};
	}

	// Why `camera`'s picture with `draw` cannot go into `target`, whatever the scene.
	static std::string pairingProblem(const Target& target, const Camera& camera, const Draw& draw)
	{
		if (target.samples() == 0)
			return "the target takes no samples a pixel";
		if (distorted(camera) && target.kind() == Target::Kind::Distance)
			return "distances are not drawn through a distorted camera yet";
		if (distorted(camera) && !draw.marks().empty())
			return "marks are not drawn over what a distorted camera sees yet";
		if (target.kind() == Target::Kind::Distance && !draw.marks().empty())
			return "marks are not surfaces, so none is drawn into a target of distances";
		return {};
	}

	std::string renderProblem(const Target& target, const Scene& scene, const Camera& camera, const Draw& draw)
	{
		std::string problem = cameraProblem(camera);
		if (problem.empty())
			problem = pairingProblem(target, camera, draw);
		if (problem.empty())
			problem = sceneProblem(scene);
		if (problem.empty())
			problem = drawProblem(draw);
		return problem;
	}

	bool distorted(const Camera& camera)
	{
		return !std::holds_alternative<camera::NoDistortion>(camera.model.distortion());
	}
} // namespace lain::render::detail
