#include "lain/rigplan/scene/scene.h"

namespace lain::rigplan
{
	render::Scene SceneResult::scene() const
	{
		render::Scene drawn;
		for (const SceneInstance& placed : instances)
			drawn.instances.push_back(placed.instance);
		drawn.lights = lights;
		return drawn;
	}
} // namespace lain::rigplan
