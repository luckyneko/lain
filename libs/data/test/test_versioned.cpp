// Versioned documents: the version first, whether a reader can read one at all, and the strict read of
// one's body.

#include <lain/data/data.h>
#include <lain/data/value.h>
#include <lain/data/versioned.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

using lain::data::Value;

namespace versioneddemo
{
	struct Sensor
	{
		std::string name;
		std::uint32_t width = 0;
	};
	LAIN_SERIALIZE(Sensor, name, width)
} // namespace versioneddemo

static Value body()
{
	Value v = Value::object();
	v.set("name", Value(std::string("hd")));
	v.set("width", Value(std::uint64_t{1280}));
	return v;
}

TEST_CASE("a versioned document puts its version first, then the body in order", "[data][versioned]")
{
	const Value document = lain::data::versionedDocument(3, body());
	std::vector<std::string> keys;
	for (const auto& entry : *document.asObject())
		keys.push_back(entry.first);
	REQUIRE(keys == std::vector<std::string>{"version", "name", "width"});
	REQUIRE(document.find("version")->asUInt64() == std::uint64_t{3});
}

TEST_CASE("a document no newer than the reader can be read", "[data][versioned]")
{
	REQUIRE(lain::data::versionProblems(lain::data::versionedDocument(1, body()), "rig", 1).empty());
	REQUIRE(lain::data::versionProblems(lain::data::versionedDocument(1, body()), "rig", 2).empty());
}

TEST_CASE("a document that is not an object, has no version, or a newer one cannot be read", "[data][versioned]")
{
	using Problems = std::vector<std::string>;
	REQUIRE(lain::data::versionProblems(Value(std::uint64_t{1}), "rig", 1) == Problems{"a rig document is an object"});
	REQUIRE(lain::data::versionProblems(body(), "rig", 1) == Problems{"the document has no version"});
	REQUIRE(lain::data::versionProblems(lain::data::versionedDocument(2, body()), "rig", 1) ==
			Problems{"the document is version 2, newer than this build reads (1)"});

	Value textVersion = body();
	textVersion.set("version", Value(std::string("1"))); // a version is a number, not text that looks like one
	REQUIRE(lain::data::versionProblems(textVersion, "rig", 1) == Problems{"the document has no version"});
}

TEST_CASE("a versioned document's body reads strictly", "[data][versioned]")
{
	using Problems = std::vector<std::string>;
	const auto read = [](const Value& document)
	{ return lain::data::readStrictly<versioneddemo::Sensor>(document, "sensor", 2); };

	SECTION("a whole document gives its body, at the newest version or an older one")
	{
		for (std::uint32_t version : {1u, 2u})
		{
			const lain::data::StrictRead<versioneddemo::Sensor> sensor = read(lain::data::versionedDocument(version, body()));
			CHECK(sensor.problems.empty());
			REQUIRE(sensor.value.has_value());
			CHECK(sensor.value->name == "hd");
			CHECK(sensor.value->width == 1280);
		}
	}
	SECTION("a document that cannot be read says why, and nothing else")
	{
		const auto newer = read(lain::data::versionedDocument(3, Value::object()));
		CHECK_FALSE(newer.value.has_value());
		CHECK(newer.problems == Problems{"the document is version 3, newer than this build reads (2)"});
	}
	SECTION("what the tolerant read passes over is a problem")
	{
		Value extra = body();
		extra.set("hieght", Value(std::uint64_t{720}));
		const auto unknown = read(lain::data::versionedDocument(2, extra));
		CHECK_FALSE(unknown.value.has_value());
		CHECK(unknown.problems == Problems{"'hieght' is not a known key"});

		Value nameless = Value::object();
		nameless.set("width", Value(std::uint64_t{1280}));
		const auto missing = read(lain::data::versionedDocument(2, nameless));
		CHECK_FALSE(missing.value.has_value());
		CHECK(missing.problems == Problems{"'name' is missing"});
	}
	SECTION("a body its type cannot be read from at all is a problem naming the kind")
	{
		// A map of texts reads whole or not at all, and the version is a number.
		const auto texts =
			lain::data::readStrictly<std::map<std::string, std::string>>(lain::data::versionedDocument(2, body()), "sensor", 2);
		CHECK_FALSE(texts.value.has_value());
		CHECK(texts.problems == Problems{"the document does not have a sensor document's shape"});
	}
}
