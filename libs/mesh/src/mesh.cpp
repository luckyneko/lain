#include "lain/mesh/mesh.h"

#include <lain/math/finite.h>
#include <lain/string/format.h>

#include <cassert>
#include <cmath>

namespace lain::mesh
{
	// The distance along `ray` to where it meets the triangle (a, b, c), from either side, or none: one it
	// meets behind its origin or edge on is none. Moller-Trumbore.
	static std::optional<double> hitTriangle(const math::Ray3d& ray, const math::Vec3d& a, const math::Vec3d& b, const math::Vec3d& c)
	{
		constexpr double kSlack = 1e-9;
		const math::Vec3d ab = b - a;
		const math::Vec3d ac = c - a;
		const math::Vec3d p = math::cross(ray.direction, ac);
		const double det = math::dot(ab, p);
		if (std::abs(det) < 1e-12)
			return std::nullopt; // edge on
		const double inverse = 1.0 / det;
		const math::Vec3d s = ray.origin - a;
		const double u = math::dot(s, p) * inverse;
		if (u < -kSlack || u > 1.0 + kSlack)
			return std::nullopt;
		const math::Vec3d q = math::cross(s, ab);
		const double v = math::dot(ray.direction, q) * inverse;
		if (v < -kSlack || u + v > 1.0 + kSlack)
			return std::nullopt;
		const double t = math::dot(ac, q) * inverse;
		return t > 0.0 ? std::optional<double>(t) : std::nullopt;
	}

	std::optional<double> hit(const Mesh& mesh, const math::Mat4d& worldFromMesh, const math::Ray3d& ray)
	{
		const auto placed = [&](std::uint32_t index)
		{ return math::Vec3d(worldFromMesh * math::Vec4d(math::Vec3d(mesh.positions[index]), 1.0)); };
		std::optional<double> nearest;
		for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
		{
			const std::optional<double> t = hitTriangle(ray, placed(mesh.indices[i]), placed(mesh.indices[i + 1]), placed(mesh.indices[i + 2]));
			if (t && (!nearest || *t < *nearest))
				nearest = t;
		}
		return nearest;
	}

	std::vector<std::string> validate(const Mesh& mesh)
	{
		std::vector<std::string> problems;
		const std::size_t vertices = mesh.positions.size();
		if (vertices == 0 || mesh.indices.empty())
			problems.push_back("the mesh has no triangles");
		if (!mesh.normals.empty() && mesh.normals.size() != vertices)
			problems.push_back(string::format("the mesh has {} normals for {} vertices", mesh.normals.size(), vertices));
		if (!mesh.uvs.empty() && mesh.uvs.size() != vertices)
			problems.push_back(string::format("the mesh has {} texture coordinates for {} vertices", mesh.uvs.size(), vertices));
		if (mesh.indices.size() % 3 != 0)
			problems.push_back(string::format("the mesh has {} indices, which is not whole triangles", mesh.indices.size()));
		for (std::size_t i = 0; i < mesh.indices.size(); ++i)
		{
			if (mesh.indices[i] >= vertices)
			{
				problems.push_back(string::format("index {} names vertex {} of {}", i, mesh.indices[i], vertices));
				break; // one is enough to say the indices are broken
			}
		}
		for (std::size_t v = 0; v < vertices; ++v)
		{
			if (!math::isFinite(mesh.positions[v]))
			{
				problems.push_back(string::format("vertex {} has a position that is not finite", v));
				break;
			}
		}

		// The parts tile the indices: in order, each whole triangles, together every index once.
		std::size_t next = 0;
		for (std::size_t k = 0; k < mesh.parts.size(); ++k)
		{
			const Part& part = mesh.parts[k];
			if (part.firstIndex != next || part.indexCount % 3 != 0)
				problems.push_back(string::format("part {} does not continue the parts before it in whole triangles", k));
			if (part.material >= mesh.materials.size())
				problems.push_back(string::format("part {} names material {} of {}", k, part.material, mesh.materials.size()));
			next = std::size_t(part.firstIndex) + part.indexCount;
		}
		if (next != mesh.indices.size())
			problems.push_back(string::format("the parts cover {} of the mesh's {} indices", next, mesh.indices.size()));
		return problems;
	}

	std::size_t clipFrame(const MeshClip& clip, std::size_t captureFrame, media::FrameRate captureRate)
	{
		assert(!clip.frames.empty());
		const std::size_t count = clip.frames.size();
		if (!captureRate.specified() || !clip.rate.specified())
			return captureFrame % count;
		// The capture frame's time, captureFrame / captureRate seconds, in clip frames, rounded half up:
		// (captureFrame * capture.den * clip.num) / (capture.num * clip.den), all in integers.
		const std::uint64_t numerator = std::uint64_t(captureFrame) * captureRate.denominator * clip.rate.numerator;
		const std::uint64_t denominator = std::uint64_t(captureRate.numerator) * clip.rate.denominator;
		const std::uint64_t nearest = (2 * numerator + denominator) / (2 * denominator);
		return std::size_t(nearest % count);
	}
} // namespace lain::mesh
