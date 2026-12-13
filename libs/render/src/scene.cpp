#include "lain/render/scene.h"

#include "checks.h"

#include <lain/string/format.h>

#include <set>

namespace lain::render
{
	std::vector<std::string> Scene::problems() const
	{
		std::vector<std::string> problems;
		std::set<const mesh::Mesh*> checked;
		for (std::size_t i = 0; i < instances.size(); ++i)
		{
			const bool checkMesh = checked.insert(instances[i].mesh.get()).second;
			for (const std::string& problem : detail::instanceProblems(instances[i], checkMesh))
				problems.push_back(string::format("instance {}: {}", i, problem));
		}
		for (std::size_t l = 0; l < lights.size(); ++l)
		{
			for (const std::string& problem : detail::lightProblems(lights[l]))
				problems.push_back(string::format("light {}: {}", l, problem));
		}
		if (!detail::usableColour(ambient) || !detail::usableColour(background))
			problems.push_back("the ambient light or the background is negative or not finite");
		return problems;
	}
} // namespace lain::render
