#pragma once

#include "lain/data/data.h"
#include "lain/data/strict.h"
#include "lain/data/value.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// What every versioned document shares, whatever it holds — a camera model's, a rig's, a rig plan's:
// a version number first, then the body.
namespace lain::data
{
	// {version, ...body}: the version first, so a reader meets it before anything it might not
	// understand. `body` must be an object.
	Value versionedDocument(std::uint32_t version, Value body);

	// Why `document` cannot be read at all as a `kind` document ("camera-model", "rig") no newer than
	// `newest`: it is not an object, or it has no version, or a newer one. Empty when it can be read.
	std::vector<std::string> versionProblems(const Value& document, const char* kind, std::uint32_t newest);

	// The strict read of a versioned document's body, as fromValueStrict is of a document with no version:
	// versionProblems, then the body read with fromValue, then shapeDifferences between the whole document
	// and the body written back as one, so anything fromValue passed over is a problem named by its path.
	// The version is no member of T, which is why fromValueStrict cannot read such a document. `kind` names
	// the document in a problem, as in versionProblems.
	template <typename T>
	StrictRead<T> readStrictly(const Value& document, const char* kind, std::uint32_t newest)
	{
		StrictRead<T> result;
		result.problems = versionProblems(document, kind, newest);
		if (!result.problems.empty())
			return result;
		std::optional<T> body = fromValue<T>(document);
		if (!body)
		{
			result.problems.push_back(std::string("the document does not have a ") + kind + " document's shape");
			return result;
		}
		result.problems = shapeDifferences(document, versionedDocument(newest, toValue(*body)));
		if (result.problems.empty())
			result.value = std::move(body);
		return result;
	}
} // namespace lain::data
