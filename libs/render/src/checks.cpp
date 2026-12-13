#include "checks.h"

#include <lain/math/finite.h>
#include <lain/string/format.h>

#include <cmath>
#include <cstddef>
#include <optional>

namespace lain::render::detail
{
	std::vector<std::string> materialProblems(const Material& material)
	{
		std::vector<std::string> problems;
		if (!usableColour(material.diffuse) || !usableColour(material.specular))
			problems.push_back("a colour is negative or not finite");
		if (!std::isfinite(material.shininess) || material.shininess < 0)
			problems.push_back("its shininess is negative or not finite");
		if (material.texture && !material.texture->valid())
			problems.push_back("its texture is empty");
		else if (material.texture && material.texture->colorSpace() == image::ColorSpace::Unspecified)
			problems.push_back("its texture does not say what colour space its values are in");
		return problems;
	}

	std::vector<std::string> lightProblems(const Light& light)
	{
		std::vector<std::string> problems;
		if (!math::isFinite(light.position))
			problems.push_back("its position is not finite");
		if (!usableColour(light.colour) || !std::isfinite(light.intensity) || light.intensity < 0)
			problems.push_back("its colour or intensity is negative or not finite");
		if (const std::optional<Light::Cone>& cone = light.cone)
		{
			if (!math::isFinite(cone->direction) || math::length(cone->direction) <= 0)
				problems.push_back("its cone has no direction");
			if (!(cone->innerDegrees >= 0 && cone->innerDegrees < cone->outerDegrees && cone->outerDegrees <= 180))
				problems.push_back(
					string::format("its cone is {} to {} degrees, not 0 <= inner < outer <= 180", cone->innerDegrees, cone->outerDegrees));
		}
		return problems;
	}

	std::vector<std::string> instanceProblems(const Instance& instance, bool checkMesh)
	{
		std::vector<std::string> problems;
		const std::shared_ptr<const mesh::Mesh>& mesh = instance.mesh;
		if (!mesh)
		{
			problems.push_back("its mesh is missing");
		}
		else
		{
			if (checkMesh)
			{
				for (const std::string& problem : mesh::validate(*mesh))
					problems.push_back("its mesh: " + problem);
			}
			if (instance.materials.size() != mesh->materials.size())
				problems.push_back(string::format("it gives {} materials for the {} of its mesh", instance.materials.size(), mesh->materials.size()));
		}
		for (std::size_t m = 0; m < instance.materials.size(); ++m)
		{
			for (const std::string& problem : materialProblems(instance.materials[m]))
				problems.push_back(string::format("its material {}: {}", m, problem));
		}
		if (!math::isFinite(instance.worldFromMesh))
			problems.push_back("its transform is not finite");
		return problems;
	}

	std::vector<std::string> depthProblems(const DepthRange& depth)
	{
		if (std::isfinite(depth.nearPlane) && std::isfinite(depth.farPlane) && depth.nearPlane > 0 && depth.nearPlane < depth.farPlane)
			return {};
		return {"the depth range is not 0 < near < far"};
	}

	std::vector<std::string> strokeProblems(const Stroke& stroke)
	{
		std::vector<std::string> problems;
		if (!math::isFinite(stroke.from) || !math::isFinite(stroke.to))
			problems.push_back("an end is not finite");
		if (!usableColour(stroke.colour))
			problems.push_back("its colour is negative or not finite");
		if (!(std::isfinite(stroke.width) && stroke.width > 0))
			problems.push_back("its width is not positive and finite");
		return problems;
	}

	std::vector<std::string> gridProblems(const Grid& grid)
	{
		std::vector<std::string> problems;
		if (!math::isFinite(grid.origin))
			problems.push_back("the grid's origin is not finite");
		const auto unit = [](const math::Vec3d& v)
		{ return math::isFinite(v) && std::abs(math::length(v) - 1.0) <= 1e-9; };
		if (!unit(grid.u) || !unit(grid.v) || std::abs(math::dot(grid.u, grid.v)) > 1e-9)
			problems.push_back("the grid's axes are not unit length and at right angles");
		if (!(std::isfinite(grid.spacing) && grid.spacing > 0))
			problems.push_back("the grid's spacing is not positive and finite");
		if (!(math::isFinite(grid.extent) && grid.extent.x > 0 && grid.extent.y > 0))
			problems.push_back("the grid's extent is not positive and finite");
		if (!usableColour(grid.minorColour) || !usableColour(grid.majorColour))
			problems.push_back("a grid colour is negative or not finite");
		return problems;
	}

	std::vector<std::string> captureProblems(const CaptureSettings& settings)
	{
		std::vector<std::string> problems;
		if (settings.samples == 0)
			problems.push_back("a capture needs at least one ray a pixel");
		if (!(std::isfinite(settings.oversampling) && settings.oversampling >= 1))
			problems.push_back("a capture's intermediate image must be at least as fine as its camera (oversampling of 1 or more)");
		if (!(std::isfinite(settings.interpolationTolerance) && settings.interpolationTolerance > 0))
			problems.push_back("a capture's interpolation tolerance must be positive and finite");
		if (settings.maxTileSide < kMinTileSide)
			problems.push_back(string::format("a capture's tiles must be at least {} texels a side", kMinTileSide));
		return problems;
	}
} // namespace lain::render::detail
