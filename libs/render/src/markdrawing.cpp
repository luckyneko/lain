#include "markdrawing.h"

#include "blocks.h"
#include "scenedrawing.h"

namespace lain::render::detail
{
	static MarkConstants constantsOf(const Draw::Mark& mark)
	{
		MarkConstants constants{};
		copyVector(mark.points[0], mark.shape == Draw::Mark::Shape::Grid ? mark.spacing : double(mark.width), constants.first);
		copyVector(mark.points[1], mark.depth == Draw::Depth::OnTop ? 1.0 : 0.0, constants.second);
		copyVector(mark.points[2], 0.0, constants.third);
		copyVector(math::Vec3d{mark.colour.r, mark.colour.g, mark.colour.b}, mark.colour.a, constants.colour);
		return constants;
	}

	// How many vertices draw one mark of `shape`: a quad's two triangles, or its one.
	static std::uint32_t verticesOf(Draw::Mark::Shape shape)
	{
		return shape == Draw::Mark::Shape::Triangle ? 3 : 6;
	}

	MarkDrawing::MarkDrawing(acm::Device& device, const MarkProgram& program, const Draw& draw, const acm::Buffer& views, std::uint32_t view,
							 const acm::Texture& distances)
		: m_view(view)
	{
		std::vector<MarkConstants> records;
		for (const Draw::Mark& mark : draw.marks())
		{
			if (m_runs.empty() || m_runs.back().shape != mark.shape)
				m_runs.push_back({mark.shape, std::uint32_t(records.size()), 0});
			++m_runs.back().count;
			records.push_back(constantsOf(mark));
		}
		acm::Error error;
		const acm::Buffer marks = storageOf(device, records, error);
		m_set = device.createDescriptorSet(program.layout());
		for (const acm::Error& refused : {m_set.error(), m_set.setBuffer(0, views), m_set.setBuffer(1, marks), m_set.setSampledImage(2, distances)})
		{
			if (!error)
				error = refused;
		}
		if (error)
			m_problem = "the device refused the marks drawn over the scene: " + error.message();
	}

	void MarkDrawing::record(acm::CommandBuffer& cmd, const MarkProgram& program, Target::Kind kind) const
	{
		const ScenePush push{m_view, 0, 0}; // the rest is a surface's
		for (const Run& run : m_runs)
		{
			const acm::Pipeline& pipeline = program.pipeline(run.shape, kind);
			const std::uint32_t vertices = verticesOf(run.shape);
			cmd.bindPipeline(pipeline);
			cmd.bindDescriptorSet(pipeline, m_set);
			cmd.pushConstants(pipeline, &push, sizeof(push));
			cmd.draw(vertices * run.count, 1, vertices * run.first);
		}
	}
} // namespace lain::render::detail
