#include "lain/camera/board/specification.h"

#include <lain/string/format.h>

#include <string>
#include <utility>
#include <vector>

namespace lain::camera::board
{
	// Everything wrong with an instance, whatever pattern it was printed from.
	static std::vector<SpecificationDiagnostic> problemsOf(const Instance& instance)
	{
		std::vector<SpecificationDiagnostic> problems;
		const auto problem = [&problems](SpecificationProblem kind, std::string detail)
		{ problems.push_back({kind, std::move(detail)}); };

		if (instance.identity.empty())
			problem(SpecificationProblem::NoIdentity, "a board instance needs an identity");

		const MeasuredLength& square = instance.squareLength;
		if (square.value <= core::Length{})
			problem(SpecificationProblem::NonPositiveLength,
					"the square length is " + std::to_string(square.value.as<core::Length::Millimetres>()) + " mm");
		if (square.lowerBound && *square.lowerBound > square.value)
			problem(SpecificationProblem::BoundsDoNotContainValue, "the lower bound is above the measured square length");
		if (square.upperBound && *square.upperBound < square.value)
			problem(SpecificationProblem::BoundsDoNotContainValue, "the upper bound is below the measured square length");
		return problems;
	}

	SpecificationResult Specification::create(const Pattern& pattern, const Instance& instance)
	{
		SpecificationResult result;
		result.diagnostics = problemsOf(instance);
		if (result.diagnostics.empty())
			result.specification = Specification{pattern, instance};
		return result;
	}

	SpecificationResult Specification::create(const PatternParameters& pattern, const Instance& instance)
	{
		const PatternResult created = Pattern::create(pattern);
		if (created.pattern)
			return create(*created.pattern, instance);

		SpecificationResult result;
		for (const PatternDiagnostic& diagnostic : created.diagnostics)
			result.diagnostics.push_back({SpecificationProblem::InvalidPattern, diagnostic.detail});
		for (SpecificationDiagnostic& diagnostic : problemsOf(instance))
			result.diagnostics.push_back(std::move(diagnostic));
		return result;
	}

	core::Length Specification::markerLength() const
	{
		return m_instance.squareLength.value * m_pattern.parameters().markerToSquare;
	}

	std::optional<math::Vec3d> Specification::cornerPosition(std::uint32_t id) const
	{
		if (id >= m_pattern.cornerCount())
			return std::nullopt;
		// Row by row from the top left, the first inner corner one square in from each edge.
		const std::uint32_t across = m_pattern.parameters().squaresX - 1;
		const double square = m_instance.squareLength.value.metres();
		return math::Vec3d{double(id % across + 1) * square, double(id / across + 1) * square, 0.0};
	}

	std::string Specification::toString() const
	{
		const PatternParameters& p = m_pattern.parameters();
		std::string text = lain::string::format("ChArUco {}x{} {}", p.squaresX, p.squaresY, name(p.dictionary));
		if (p.firstMarkerId != 0)
			text += lain::string::format(" from marker {}", p.firstMarkerId);
		if (p.layout == CharucoLayout::Legacy)
			text += " (legacy layout)";
		// Eight hex digits tell two patterns apart at a glance; the whole digest is in the pattern.
		return text + lain::string::format(", '{}', {:g} mm squares, pattern {}", m_instance.identity,
										   m_instance.squareLength.value.as<core::Length::Millimetres>(),
										   m_pattern.fingerprint().toString().substr(0, 8));
	}
} // namespace lain::camera::board
