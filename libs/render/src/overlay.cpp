#include "lain/render/overlay.h"

#include "checks.h"

#include <lain/string/format.h>

#include <cstddef>

namespace lain::render
{
	std::vector<std::string> Overlay::problems() const
	{
		std::vector<std::string> problems;
		for (std::size_t s = 0; s < strokes.size(); ++s)
		{
			for (const std::string& problem : detail::strokeProblems(strokes[s]))
				problems.push_back(string::format("stroke {}: {}", s, problem));
		}
		for (std::size_t g = 0; g < grids.size(); ++g)
		{
			for (const std::string& problem : detail::gridProblems(grids[g]))
				problems.push_back(string::format("grid {}: {}", g, problem));
		}
		return problems;
	}
} // namespace lain::render
