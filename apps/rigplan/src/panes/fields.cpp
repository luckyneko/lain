#include "fields.h"

#include <lain/gui/gui.h>
#include <lain/io/image/load.h> // readerRegistry: what a picture can be
#include <lain/io/mesh/load.h>	// readerRegistry: what a mesh can be

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace rigplan::fields
{
	using namespace lain;
	namespace rp = lain::rigplan;

	// Runs `widget`, an ImGui widget over the `N` numbers at `values`, and puts back each that it leaves not
	// finite: ImGui reads a typed "nan", "inf" or "1e999" as the number it names, bounds or none, and a plan
	// holds none of them (a document cannot, and one written with them would not open again). Whether the
	// widget edited them.
	template <std::size_t N, typename T, typename Widget>
	static bool keepFinite(T* values, Widget&& widget)
	{
		std::array<T, N> before;
		std::copy_n(values, N, before.begin());
		if (!widget())
			return false;
		for (std::size_t i = 0; i < N; ++i)
		{
			if (!std::isfinite(values[i]))
				values[i] = before[i];
		}
		return true;
	}

	// The drag field every double of a plan is edited through: `N` of them in a row, held to `minimum` and
	// `maximum` where it has them. Whether it edited one. A typed number is held to them here and not by
	// ImGui, which would make a typed "inf" the bound before keepFinite saw it.
	template <std::size_t N = 1>
	static bool drag(const char* label, double* values, double speed, const char* format, const double* minimum = nullptr,
					 const double* maximum = nullptr)
	{
		const bool edited = keepFinite<N>(values, [&]
										  {
											  if constexpr (N == 1)
												  return gui::DragScalar(label, ImGuiDataType_Double, values, float(speed), minimum, maximum, format);
											  else
												  return gui::DragScalarN(label, ImGuiDataType_Double, values, int(N), float(speed), minimum, maximum, format); });
		for (std::size_t i = 0; edited && i < N; ++i)
		{
			if (minimum)
				values[i] = std::max(values[i], *minimum);
			if (maximum)
				values[i] = std::min(values[i], *maximum);
		}
		return edited;
	}

	void metres(const char* label, double& value, double speed)
	{
		drag(label, &value, speed, "%.3f m");
	}

	void metres(const char* label, math::Vec2d& value, double speed)
	{
		drag<2>(label, &value.x, speed, "%.3f m");
	}

	void metres(const char* label, math::Vec3d& value, double speed)
	{
		drag<3>(label, &value.x, speed, "%.3f m");
	}

	void degrees(const char* label, double& value)
	{
		drag(label, &value, 0.25, "%.2f°");
	}

	void aim(rp::Aim& aim)
	{
		degrees("Pan", aim.panDegrees);
		degrees("Tilt", aim.tiltDegrees);
		degrees("Roll", aim.rollDegrees);
	}

	// `value` in the unit `Unit`, edited as a double and kept to the nanometre.
	template <typename Unit>
	static void length(const char* label, core::Length& value, double speed, const char* format)
	{
		double shown = value.as<Unit>();
		if (drag(label, &shown, speed, format))
			value = core::Length::from<Unit>(shown);
	}

	void millimetres(const char* label, core::Length& value)
	{
		length<core::Length::Millimetres>(label, value, 0.01, "%.3f mm");
	}

	void micrometres(const char* label, core::Length& value)
	{
		length<core::Length::Micrometres>(label, value, 0.01, "%.3f um");
	}

	void percent(const char* label, double& fraction, double maximum)
	{
		double shown = fraction * 100.0;
		const double lowest = 0.0;
		const double highest = maximum * 100.0;
		if (drag(label, &shown, 0.05, "%.2f %%", &lowest, &highest))
			fraction = shown / 100.0;
	}

	void number(const char* label, double& value, double speed, double minimum, double maximum, const char* format)
	{
		drag(label, &value, speed, format, &minimum, &maximum);
	}

	void number(const char* label, double& value, double speed, const char* format)
	{
		drag(label, &value, speed, format);
	}

	void count(const char* label, std::uint32_t& value, std::uint32_t minimum, std::uint32_t maximum)
	{
		gui::DragScalar(label, ImGuiDataType_U32, &value, 0.1f, &minimum, &maximum, "%u", ImGuiSliderFlags_AlwaysClamp);
	}

	void count(const char* label, std::size_t& value, std::size_t minimum)
	{
		std::uint64_t shown = value;
		const std::uint64_t lowest = minimum;
		const std::uint64_t highest = std::numeric_limits<std::uint32_t>::max();
		if (gui::DragScalar(label, ImGuiDataType_U64, &shown, 0.1f, &lowest, &highest, "%llu", ImGuiSliderFlags_AlwaysClamp))
			value = std::size_t(shown);
	}

	void seed(const char* label, std::uint64_t& value)
	{
		gui::InputScalar(label, ImGuiDataType_U64, &value);
	}

	void colour(const char* label, image::ColorRGBf& value)
	{
		keepFinite<3>(&value.r, [&]
					  { return gui::ColorEdit3(label, &value.r, ImGuiColorEditFlags_Float); });
	}

	void pick(const char* label, std::string& value, const std::vector<std::string>& names)
	{
		if (gui::BeginCombo(label, value.c_str()))
		{
			for (const std::string& name : names)
			{
				const bool selected = name == value;
				if (gui::Selectable(name.c_str(), selected) && !selected)
					value = name;
				if (selected)
					gui::SetItemDefaultFocus();
			}
			gui::EndCombo();
		}
	}

	void pickMount(const char* label, core::Uuid& value, const rp::RigPlan& plan)
	{
		std::string current = "(none)";
		for (const rp::Mount& mount : plan.mounts)
		{
			if (mount.id == value)
				current = mount.name;
		}
		if (gui::BeginCombo(label, current.c_str()))
		{
			for (const rp::Mount& mount : plan.mounts)
			{
				gui::PushID(mount.id.toString().c_str()); // two mounts may share a name
				const bool selected = mount.id == value;
				if (gui::Selectable(mount.name.c_str(), selected) && !selected)
					value = mount.id;
				gui::PopID();
			}
			gui::EndCombo();
		}
	}

	void file(const char* label, core::Uri& value, const std::string& title, const std::vector<gui::FileFilter>& filters)
	{
		gui::PushID(label);
		// Committed when editing ends, so a half-typed path is never read as the file.
		std::string text = value.toString();
		gui::SetNextItemWidth(gui::GetContentRegionAvail().x * 0.65f);
		gui::InputText("##uri", &text);
		if (gui::IsItemDeactivatedAfterEdit() && text != value.toString())
			value = core::Uri{text};
		gui::SameLine();
		if (gui::Button("Pick..."))
		{
			if (const auto picked = gui::openFile(title, gui::lastDirectory(), filters))
				value = core::Uri::fromPath(*picked);
		}
		gui::SameLine();
		gui::TextUnformatted(label);
		gui::PopID();
	}

	template <typename Factory>
	static std::vector<gui::FileFilter> filtersOf(const char* name, const Factory& registry)
	{
		std::vector<std::string> patterns;
		for (const std::string& key : registry.keys())
			patterns.push_back("*." + key);
		return {{name, std::move(patterns)}, {"All files", {"*"}}};
	}

	std::vector<gui::FileFilter> pictureFilters()
	{
		return filtersOf("Pictures", io::image::readerRegistry());
	}

	std::vector<gui::FileFilter> meshFilters()
	{
		return filtersOf("Meshes", io::mesh::readerRegistry());
	}

	void material(rp::Material& material)
	{
		static const char* const kKinds[] = {"Colour", "Picture", "Procedural"};
		int kind = int(material.surface.index());
		if (gui::Combo("Surface", &kind, kKinds, 3) && kind != int(material.surface.index()))
		{
			if (kind == 0)
				material.surface = rp::SolidColour{};
			else if (kind == 1)
				material.surface = rp::ImageTexture{};
			else
				material.surface = image::ProceduralTexture{};
		}
		if (auto* solid = std::get_if<rp::SolidColour>(&material.surface))
			colour("Colour", solid->colour);
		else if (auto* picture = std::get_if<rp::ImageTexture>(&material.surface))
		{
			file("Picture", picture->image, "Choose a picture", pictureFilters());
			metres("Tile", picture->tile);
		}
		else if (auto* procedural = std::get_if<image::ProceduralTexture>(&material.surface))
		{
			seed("Seed", procedural->seed);
			number("Cell", procedural->cell, 0.001, 0.001, 10.0, "%.3f m");
		}
		colour("Specular", material.specular);
		number("Shininess", material.shininess, 0.5, 0.0, 10000.0, "%.1f");
	}

	// The model combo: every alternative of camera::Distortion, by its display name. A new model starts
	// with every coefficient zero, which is the model's own idea of no distortion.
	template <std::size_t... I>
	static void distortionModel(camera::Distortion& value, std::index_sequence<I...>)
	{
		const std::string current(std::visit([](const auto& model)
											 { return std::decay_t<decltype(model)>::kDisplayName; }, value));
		if (gui::BeginCombo("Model", current.c_str()))
		{
			const auto option = [&](auto model)
			{
				using Model = decltype(model);
				const bool selected = std::holds_alternative<Model>(value);
				if (gui::Selectable(std::string(Model::kDisplayName).c_str(), selected) && !selected)
					value = Model::fromCoefficients(typename Model::template Coefficients<double>{});
			};
			(option(std::variant_alternative_t<I, camera::Distortion>{}), ...);
			gui::EndCombo();
		}
	}

	void distortion(camera::Distortion& value)
	{
		distortionModel(value, std::make_index_sequence<std::variant_size_v<camera::Distortion>>{});
		std::visit(
			[&](auto& model)
			{
				using Model = std::decay_t<decltype(model)>;
				auto coefficients = model.coefficients();
				bool edited = false;
				for (std::size_t i = 0; i < coefficients.size(); ++i)
				{
					const std::string name(Model::kCoefficientNames[i]);
					edited |= drag(name.c_str(), &coefficients[i], 0.0005, "%.6f");
				}
				if (edited)
					model = Model::fromCoefficients(coefficients);
			},
			value);
	}

	void identity(const core::Uuid& id)
	{
		gui::TextDisabled("%s", id.toString().c_str());
		if (gui::IsItemHovered())
			gui::SetTooltip("Its identity: what its draws are keyed by, so a copy draws as another unit (ADR-0029)");
	}
} // namespace rigplan::fields
