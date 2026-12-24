#include "document.h"

#include <lain/camera/distortion.h>
#include <lain/core/length.h>
#include <lain/core/uri.h>
#include <lain/io/data/load.h>
#include <lain/io/data/save.h>
#include <lain/rigplan/serialize/rigplan.h>
#include <lain/string/format.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <system_error>
#include <utility>

namespace rigplan
{
	using lain::core::Length;
	namespace fs = std::filesystem;
	namespace rp = lain::rigplan;

	// One count for every document, so that no two plans share a revision (Document::revision).
	static std::uint64_t nextRevision()
	{
		static std::atomic<std::uint64_t> last{0};
		return ++last;
	}

	// Whether two plans, as values, are one: Value's ==, but that a NaN is the NaN it is. Under == a plan
	// holding one would be another plan every time it was looked at.
	static bool same(const lain::data::Value& a, const lain::data::Value& b)
	{
		using Value = lain::data::Value;
		if (a.type() != b.type())
			return false;
		switch (a.type())
		{
			case Value::Type::Double:
				return a == b || (std::isnan(*a.asDouble()) && std::isnan(*b.asDouble()));
			case Value::Type::Array:
				return std::equal(a.asArray()->begin(), a.asArray()->end(), b.asArray()->begin(), b.asArray()->end(), same);
			case Value::Type::Object:
				return std::equal(a.asObject()->begin(), a.asObject()->end(), b.asObject()->begin(), b.asObject()->end(),
								  [](const auto& x, const auto& y)
								  { return x.first == y.first && same(x.second, y.second); });
			default:
				return a == b;
		}
	}

	Document::Document(rp::RigPlan plan, fs::path path)
		: plan(std::move(plan))
		, m_path(std::move(path))
		, m_seen(rp::rigPlanToValue(this->plan))
		, m_revision(nextRevision())
		, m_problems(rp::check(this->plan))
	{
		m_history.reset(m_seen);
	}

	void Document::look()
	{
		lain::data::Value now = rp::rigPlanToValue(plan);
		if (same(now, m_seen))
			return;
		m_seen = std::move(now);
		m_revision = nextRevision();
		m_problems = rp::check(plan);
		m_dirty = true;
		m_unrecorded = true;
	}

	void Document::settle(bool gesture)
	{
		look();
		if (gesture || !m_unrecorded)
			return;
		m_history.push(m_seen);
		m_unrecorded = false;
	}

	// The plan a snapshot holds. A snapshot is this build's own rigPlanToValue, so it always reads back;
	// one that did not would be a bug in the document's reader or writer, and the plan is left as it was.
	bool Document::restore(const lain::data::Value& state)
	{
		lain::data::StrictRead<rp::RigPlan> read = rp::rigPlanFromValue(state);
		if (!read.value)
			return false;
		plan = std::move(*read.value);
		look();
		m_unrecorded = false; // the step itself is history already
		return true;
	}

	bool Document::undo()
	{
		settle(false);
		return m_history.canUndo() && restore(m_history.undo());
	}

	bool Document::redo()
	{
		settle(false);
		return m_history.canRedo() && restore(m_history.redo());
	}

	std::vector<std::string> Document::save(const fs::path& path)
	{
		look(); // what is written is what was seen, so the next settle finds nothing unsaved
		const fs::path absolute = fs::absolute(path);
		lain::data::Value value = m_seen;
		rp::relativizePaths(value, absolute.parent_path());
		if (!lain::io::data::save(lain::core::Uri::fromPath(absolute), value))
			return {lain::string::format("{}: could not be written", absolute.string())};
		m_path = absolute;
		m_dirty = false;
		return {};
	}

	rp::RigPlan newPlan()
	{
		// The specifications the rig plan tests place their cameras with (lain/rigplan/testing/testplan.h), so
		// a new plan's first camera is one whose behaviour is already known.
		rp::RigPlan plan;
		rp::SensorSpecification sensor;
		sensor.name = "hd";
		sensor.image = {1280, 720};
		sensor.pixelPitch = Length::from<Length::Micrometres>(2.0);
		sensor.principalPointTolerance = Length::from<Length::Micrometres>(20.0);
		plan.specifications.sensors.push_back(sensor);

		rp::LensSpecification lens;
		lens.name = "4mm";
		lens.focalLength = Length::from<Length::Millimetres>(4.0);
		lens.distortion = lain::camera::BrownConrady5{-0.05, 0.01, 0.0, 0.0, 0.0};
		lens.focalLengthTolerance = 0.01;
		lens.distortionTolerance = 0.1;
		plan.specifications.lenses.push_back(lens);

		plan.specifications.cameras.push_back({"hd-4mm", "hd", "4mm"});

		rp::LightSpecification spot;
		spot.name = "flood";
		spot.kind = rp::LightKind::Spot;
		plan.specifications.lights.push_back(spot);

		plan.room = rp::Room{}; // 8 x 6 x 3 m, every surface a flat grey
		return plan;
	}

	Document newDocument()
	{
		return Document(newPlan());
	}

	lain::data::StrictRead<rp::RigPlan> readPlan(const fs::path& path)
	{
		const fs::path absolute = fs::absolute(path);
		std::optional<lain::data::Value> value = lain::io::data::load(lain::core::Uri::fromPath(absolute));
		if (!value)
			return {std::nullopt, {lain::string::format("{}: could not be read as a document", absolute.string())}};
		rp::resolvePaths(*value, absolute.parent_path());
		lain::data::StrictRead<rp::RigPlan> read = rp::rigPlanFromValue(*value);
		for (std::string& problem : read.problems)
			problem = lain::string::format("{}: {}", absolute.string(), problem);
		return read;
	}

	lain::data::StrictRead<Document> openDocument(const fs::path& path)
	{
		lain::data::StrictRead<rp::RigPlan> read = readPlan(path);
		if (!read.value)
			return {std::nullopt, std::move(read.problems)};
		return {Document(std::move(*read.value), fs::absolute(path)), {}};
	}

	lain::data::StrictRead<rp::Specifications> readCatalogue(const fs::path& path)
	{
		const fs::path absolute = fs::absolute(path);
		std::error_code error;
		if (!fs::exists(absolute, error))
			return {std::nullopt, {lain::string::format("{}: there is no catalogue there", absolute.string())}};
		std::optional<lain::data::Value> value = lain::io::data::load(lain::core::Uri::fromPath(absolute));
		if (!value)
			return {std::nullopt, {lain::string::format("{}: could not be read as a document", absolute.string())}};
		lain::data::StrictRead<rp::Specifications> read = rp::catalogueFromValue(*value);
		for (std::string& problem : read.problems)
			problem = lain::string::format("{}: {}", absolute.string(), problem);
		return read;
	}

	SaveOutResult saveCatalogue(const fs::path& path, const rp::Specifications& specifications, SpecificationKind kind, const std::string& name,
								std::optional<ClashAnswer> answer)
	{
		const fs::path absolute = fs::absolute(path);
		const lain::data::StrictRead<rp::Specifications> read = readCatalogue(absolute);
		std::error_code error;
		if (!read.value && fs::exists(absolute, error))
		{
			SaveOutResult refused;
			refused.refusal = lain::string::format("{} is not a catalogue this build reads, so it is left as it is: {}", absolute.string(),
												   read.problems.empty() ? std::string("it does not read") : read.problems.front());
			return refused;
		}
		SaveOutResult result = saveOut(read.value.value_or(rp::Specifications{}), specifications, kind, name, answer);
		if (result.outcome != SaveOutResult::Outcome::Saved)
			return result;
		if (!lain::io::data::save(lain::core::Uri::fromPath(absolute), rp::catalogueToValue(result.catalogue)))
		{
			SaveOutResult failed;
			failed.refusal = lain::string::format("{}: could not be written", absolute.string());
			return failed;
		}
		return result;
	}
} // namespace rigplan
