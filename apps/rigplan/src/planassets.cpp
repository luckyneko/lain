#include "planassets.h"

#include "document.h"

namespace rigplan
{
	void PlanAssets::poll()
	{
		if (m_jobs.collect(m_assets))
		{
			++m_assetsRevision;
			m_collected = true;
		}
	}

	void PlanAssets::update(const Document& document, bool gesture)
	{
		const bool changed = document.revision() != m_planRevision;
		if (changed)
		{
			m_planRevision = document.revision();
			// The surfaces' and poles' meshes at once (the plan alone decides them); everything slower on
			// the pool, below.
			m_assets.update(document.plan);
		}
		m_jobs.post(document.plan, m_assets, changed || m_collected, gesture);
		m_collected = false;
	}
} // namespace rigplan
