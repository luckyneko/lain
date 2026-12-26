#include "lain/camera/cameramodel.h"

#include "lain/camera/projection.h"

#include <lain/string/format.h>

#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace lain::camera
{
	// --- file-local helpers (named static, not an anonymous namespace) ----------

	static std::string describe(double value)
	{
		return std::to_string(value);
	}

	// Every coefficient of a distortion model, by name, in the model's order: what the finiteness
	// check names and what toString shows.
	static std::vector<std::pair<std::string_view, double>> namedCoefficients(const Distortion& distortion)
	{
		const std::vector<std::string_view> names = coefficientNames(modelOf(distortion));
		const std::vector<double> values = coefficients(distortion);
		std::vector<std::pair<std::string_view, double>> named;
		for (std::size_t i = 0; i < names.size(); ++i)
			named.emplace_back(names[i], values[i]);
		return named;
	}

	// --- CameraModel ------------------------------------------------------------

	ModelResult CameraModel::create(const CameraModelParameters& parameters)
	{
		ModelResult result;
		const auto problem = [&result](ModelProblem kind, std::string detail)
		{ result.diagnostics.push_back({kind, std::move(detail)}); };

		const ImageGeometry& image = parameters.image;
		const Intrinsics& k = parameters.intrinsics;
		if (image.width == 0 || image.height == 0)
			problem(ModelProblem::EmptyImage,
					"image is " + std::to_string(image.width) + "x" + std::to_string(image.height));

		const std::pair<const char*, double> pinhole[] = {{"fx", k.fx}, {"fy", k.fy}, {"cx", k.cx}, {"cy", k.cy}};
		for (const auto& [name, value] : pinhole)
		{
			if (!std::isfinite(value))
				problem(ModelProblem::NonFiniteParameter, std::string(name) + " is " + describe(value));
		}
		for (const auto& [name, value] : namedCoefficients(parameters.distortion))
		{
			if (!std::isfinite(value))
				problem(ModelProblem::NonFiniteParameter, std::string(name) + " is " + describe(value));
		}
		for (const auto& [name, value] : {std::pair<const char*, double>{"fx", k.fx}, {"fy", k.fy}})
		{
			if (std::isfinite(value) && value <= 0)
				problem(ModelProblem::NonPositiveFocalLength, std::string(name) + " is " + describe(value));
		}
		// The fold test needs finite numbers and an image to have corners, so it runs only on
		// parameters that passed everything above.
		if (!result.diagnostics.empty())
			return result;

		CameraModel model{parameters, std::visit([](const auto& d)
												 { return d.domain(); }, parameters.distortion)};

		// Every corner of the image must have a ray: a distortion that folds inside the image leaves
		// part of it with none, or with two, and no downstream use of the model survives that.
		const double right = double(image.width) - 0.5;
		const double bottom = double(image.height) - 0.5;
		const std::pair<double, double> corners[] = {{-0.5, -0.5}, {right, -0.5}, {-0.5, bottom}, {right, bottom}};
		for (const auto& [u, v] : corners)
		{
			if (!unproject(model, u, v).ok())
				problem(ModelProblem::FoldsInsideImage,
						"the distortion has no ray at image corner (" + describe(u) + ", " + describe(v) + ")");
		}
		if (!result.diagnostics.empty())
			return result;

		result.model = std::move(model);
		return result;
	}

	ModelResult CameraModel::pinhole(const ImageGeometry& image, double verticalFovDegrees)
	{
		// Asked here, since at 180 degrees rounding leaves a focal length that is tiny but positive.
		if (!(verticalFovDegrees > 0 && verticalFovDegrees < 180))
		{
			ModelResult refused;
			refused.diagnostics.push_back({ModelProblem::NonPositiveFocalLength,
										   lain::string::format("a vertical field of view of {} degrees is not between 0 and 180", verticalFovDegrees)});
			return refused;
		}
		CameraModelParameters parameters;
		parameters.image = image;
		Intrinsics& k = parameters.intrinsics;
		k.fx = k.fy = double(image.height) / (2.0 * std::tan(math::radians(verticalFovDegrees) / 2.0));
		// Pixel (0, 0) is the first pixel's centre, so the middle of the image is half a pixel back.
		k.cx = (double(image.width) - 1.0) / 2.0;
		k.cy = (double(image.height) - 1.0) / 2.0;
		return create(parameters);
	}

	bool CameraModel::operator==(const CameraModel& rhs) const
	{
		const Intrinsics& a = intrinsics();
		const Intrinsics& b = rhs.intrinsics();
		return image() == rhs.image() && a.fx == b.fx && a.fy == b.fy && a.cx == b.cx && a.cy == b.cy &&
			   modelOf(distortion()) == modelOf(rhs.distortion()) &&
			   coefficients(distortion()) == coefficients(rhs.distortion());
	}

	std::string CameraModel::toString() const
	{
		const ImageGeometry& image = m_parameters.image;
		const Intrinsics& k = m_parameters.intrinsics;
		std::string text = lain::string::format("{}, {}x{}, fx {:.6g} fy {:.6g}, cx {:.6g} cy {:.6g}",
												displayName(m_parameters.distortion), image.width, image.height, k.fx,
												k.fy, k.cx, k.cy);
		const std::vector<std::pair<std::string_view, double>> named = namedCoefficients(m_parameters.distortion);
		for (std::size_t i = 0; i < named.size(); ++i)
			text += lain::string::format("{}{} {:.6g}", i == 0 ? ", " : " ", named[i].first, named[i].second);
		return text;
	}

	// --- free functions ---------------------------------------------------------

	ModelResult scaled(const CameraModel& model, const ImageGeometry& image)
	{
		CameraModelParameters parameters = model.parameters();
		const double sx = double(image.width) / double(model.image().width);
		const double sy = double(image.height) / double(model.image().height);
		Intrinsics& k = parameters.intrinsics;
		// u + 0.5 is a pixel coordinate's distance from the image's left edge, which is what scales.
		k.fx *= sx;
		k.fy *= sy;
		k.cx = (k.cx + 0.5) * sx - 0.5;
		k.cy = (k.cy + 0.5) * sy - 0.5;
		parameters.image = image;
		return CameraModel::create(parameters);
	}

	Applicability applicability(const CameraModel& model, const ImageGeometry& footage)
	{
		return model.image() == footage ? Applicability::Unknown : Applicability::Incompatible;
	}

	std::optional<math::Vec2d> project(const CameraModel& model, const math::Vec3d& point)
	{
		const Projection<double> pixel = project(model, point.x, point.y, point.z);
		if (!pixel.ok())
			return std::nullopt;
		return math::Vec2d{pixel.u, pixel.v};
	}

	std::optional<math::Vec3d> unproject(const CameraModel& model, const math::Vec2d& pixel)
	{
		const Unprojection<double> ray = unproject(model, pixel.x, pixel.y);
		if (!ray.ok())
			return std::nullopt;
		return math::Vec3d{ray.x, ray.y, ray.z};
	}

	bool contains(const CameraModel& model, double u, double v)
	{
		const ImageGeometry& image = model.image();
		return u >= -0.5 && v >= -0.5 && u < double(image.width) - 0.5 && v < double(image.height) - 0.5;
	}
} // namespace lain::camera
