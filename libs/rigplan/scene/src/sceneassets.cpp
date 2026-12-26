#include "lain/rigplan/scene/sceneassets.h"

#include "assetkeys.h"
#include "boardsheet.h"
#include "heldassets.h"
#include "planmeshes.h"
#include "scenebuild.h"
#include "surfaces.h"

#include <lain/image/convert.h>
#include <lain/image/procedural.h>
#include <lain/io/image/load.h>
#include <lain/io/mesh/load.h>
#include <lain/log/log.h>
#include <lain/string/format.h>

#include <algorithm>
#include <exception>
#include <optional>
#include <set>
#include <utility>
#include <variant>

namespace lain::rigplan
{
	struct SceneAssets::State
	{
		// A job that made nothing, so it is not tried again while the plan still asks for the same thing.
		struct Failure
		{
			std::string key; // the job's
			std::vector<std::string> problems;
		};

		detail::HeldAssets held;
		std::vector<Failure> failures; // one a key, in the order they were kept
	};

	SceneAssets::SceneAssets()
		: m(std::make_unique<State>())
	{
	}

	SceneAssets::SceneAssets(SceneAssets&& other) noexcept = default;
	SceneAssets& SceneAssets::operator=(SceneAssets&& other) noexcept = default;
	SceneAssets::~SceneAssets() = default;

	// What `plan` needs a job to make, whether or not `held` has it yet, in the order the jobs run. One
	// walk serves the jobs and the dropping, so the two cannot disagree about what the plan needs.
	struct Needed
	{
		std::vector<std::pair<core::Uri, std::string>> pictures; // with the first owner to name each
		std::vector<std::pair<detail::Bake, std::string>> bakes; // with its surface's owner
		std::vector<const Prop*> props;
		std::vector<const BoardMover*> boards;
	};

	static Needed neededBy(const RigPlan& plan, const detail::HeldAssets& held)
	{
		Needed needed;
		std::set<core::Uri> pictures;
		std::set<std::string> bakes;
		const auto picture = [&](const core::Uri& uri, const std::string& owner)
		{
			if (pictures.insert(uri).second)
				needed.pictures.emplace_back(uri, owner);
		};
		for (const detail::Surface& surface : detail::surfacesOf(plan))
		{
			if (const auto* texture = std::get_if<ImageTexture>(&surface.material->surface))
				picture(texture->image, surface.owner);
			else if (const auto* procedural = std::get_if<image::ProceduralTexture>(&surface.material->surface))
			{
				const detail::Bake bake = detail::bakeOf(*procedural, surface);
				if (bakes.insert(detail::bakeKey(bake)).second)
					needed.bakes.emplace_back(bake, surface.owner);
			}
		}
		for (const Prop& prop : plan.props)
		{
			needed.props.push_back(&prop);
			// The pictures a prop's materials name are known once its mesh is read.
			const std::shared_ptr<const mesh::MeshClip> clip = held.prop(prop.id);
			if (!clip)
				continue;
			const std::string owner = string::format("prop '{}'", prop.name);
			for (const mesh::Mesh& frame : clip->frames)
			{
				for (const mesh::Material& material : frame.materials)
				{
					if (material.diffuseTexture)
						picture(*material.diffuseTexture, owner);
				}
			}
		}
		for (const BoardMover& board : plan.boards)
			needed.boards.push_back(&board);
		return needed;
	}

	// The picture at `uri`, or, added to `problems`, why not. `owner` is what names it.
	static std::shared_ptr<const image::Image> readPicture(const core::Uri& uri, const std::string& owner, std::vector<std::string>& problems)
	{
		std::optional<image::Image> loaded = io::image::load(uri);
		if (!loaded)
		{
			problems.push_back(string::format("{}: the picture {} did not load", owner, uri));
			return nullptr;
		}
		if (loaded->colorSpace() == image::ColorSpace::Unspecified)
		{
			log::warn("rigplan: the picture {} states no colour space, so it is taken as sRGB", uri);
			loaded->setColorSpace(image::ColorSpace::sRGB);
		}
		return std::make_shared<const image::Image>(image::convert(*loaded, image::PixelFormat::RGBA8, image::ColorSpace::sRGB));
	}

	static std::shared_ptr<const image::Image> drawBake(const detail::Bake& bake)
	{
		const image::ProceduralTexture mixed{bake.seed, bake.cell};
		return std::make_shared<const image::Image>(image::convert(image::bakeProceduralTexture(mixed, bake.width, bake.height, bake.texelsPerMetre),
																   image::PixelFormat::RGBA8, image::ColorSpace::sRGB));
	}

	// `prop`'s mesh, as a clip of one, or its mesh clip; or, added to `problems`, why not.
	static std::shared_ptr<const mesh::MeshClip> readProp(const Prop& prop, std::vector<std::string>& problems)
	{
		std::optional<mesh::MeshClip> read;
		if (prop.clip)
			read = io::mesh::loadClip(prop.mesh, prop.clipRate);
		else if (std::optional<mesh::Mesh> one = io::mesh::load(prop.mesh))
			read = mesh::MeshClip{{std::move(*one)}, media::FrameRate{}};
		if (!read)
		{
			problems.push_back(string::format("prop '{}': its mesh {} did not load", prop.name, prop.mesh));
			return nullptr;
		}
		return std::make_shared<const mesh::MeshClip>(std::move(*read));
	}

	SceneAssets SceneAssets::load(const RigPlan& plan)
	{
		SceneAssets assets;
		assets.update(plan);
		// Each round either makes or fails every job it lists, and only a prop read in it can name a picture
		// the next round needs, so this ends.
		for (std::vector<AssetJob> jobs = assets.missing(plan); !jobs.empty(); jobs = assets.missing(plan))
		{
			for (const AssetJob& job : jobs)
				assets.keep(job.run());
		}
		return assets;
	}

	void SceneAssets::update(const RigPlan& plan)
	{
		std::set<std::string> keys; // of everything the plan draws
		std::set<core::Uuid> owners;
		for (const detail::Surface& surface : detail::surfacesOf(plan))
		{
			const std::string key = detail::meshKey(surface);
			if (!m->held.mesh(key))
				m->held.keepMesh(key, detail::surfaceMesh(surface));
			keys.insert(key);
		}
		for (const Mount& mount : plan.mounts)
		{
			const auto* pole = std::get_if<Pole>(&mount.kind);
			if (!pole)
				continue;
			const std::string key = detail::meshKey(*pole);
			if (!m->held.mesh(key))
				m->held.keepMesh(key, detail::poleMesh(*pole));
			keys.insert(key);
		}

		const Needed needed = neededBy(plan, m->held);
		for (const auto& [uri, owner] : needed.pictures)
			keys.insert(detail::pictureKey(uri));
		for (const auto& [bake, owner] : needed.bakes)
			keys.insert(detail::bakeKey(bake));
		for (const Prop* prop : needed.props)
		{
			keys.insert(detail::propKey(*prop));
			owners.insert(prop->id);
		}
		for (const BoardMover* board : needed.boards)
		{
			keys.insert(detail::boardKey(*board));
			owners.insert(board->id);
		}

		m->held.keepOnly(keys, owners);
		m->failures.erase(std::remove_if(m->failures.begin(), m->failures.end(), [&](const State::Failure& failure)
										 { return keys.count(failure.key) == 0; }),
						  m->failures.end());
	}

	std::vector<AssetJob> SceneAssets::missing(const RigPlan& plan) const
	{
		std::vector<AssetJob> jobs;
		// Lists a job, unless it has failed already: `make` does its work on whatever thread runs it, given
		// where to say why it made nothing, and `store` puts what it made among the assets held.
		const auto add = [&](const std::string& key, std::string what, auto make, auto store)
		{
			if (std::any_of(m->failures.begin(), m->failures.end(), [&](const State::Failure& failure)
							{ return failure.key == key; }))
				return;
			jobs.push_back({key, std::move(what), [key, make, store]()
							{
								AssetOutcome outcome{key, {}, {}};
								try
								{
									if (auto made = make(outcome.problems))
									{
										outcome.keep = [made = std::move(made), store](SceneAssets& assets)
										{ store(assets.m->held, made); };
									}
								}
								catch (const std::exception& e)
								{
									outcome.problems = {string::format("{}: {}", key, e.what())};
								}
								return outcome;
							}});
		};

		const Needed needed = neededBy(plan, m->held);
		const auto storeTexture = [](const std::string& key)
		{
			return [key](detail::HeldAssets& held, const std::shared_ptr<const image::Image>& texture)
			{ held.keepTexture(key, texture); };
		};
		for (const auto& [uri, owner] : needed.pictures)
		{
			const std::string key = detail::pictureKey(uri);
			if (m->held.texture(key))
				continue;
			add(
				key, string::format("reading {}", uri), [uri = uri, owner = owner](std::vector<std::string>& problems)
				{ return readPicture(uri, owner, problems); },
				storeTexture(key));
		}
		for (const auto& [bake, owner] : needed.bakes)
		{
			const std::string key = detail::bakeKey(bake);
			if (m->held.texture(key))
				continue;
			add(
				key, string::format("baking {}", owner), [bake = bake](std::vector<std::string>&)
				{ return drawBake(bake); },
				storeTexture(key));
		}
		for (const Prop* prop : needed.props)
		{
			const std::string key = detail::propKey(*prop);
			if (m->held.propIs(prop->id, key))
				continue;
			add(
				key, string::format("reading {}", prop->mesh), [prop = *prop](std::vector<std::string>& problems)
				{ return readProp(prop, problems); },
				[key, id = prop->id](detail::HeldAssets& held, const std::shared_ptr<const mesh::MeshClip>& clip)
				{ held.keepProp(id, key, clip); });
		}
		for (const BoardMover* board : needed.boards)
		{
			const std::string key = detail::boardKey(*board);
			if (m->held.boardIs(board->id, key))
				continue;
			add(
				key, string::format("drawing board '{}'", board->name), [board = *board](std::vector<std::string>& problems)
				{ return detail::drawBoard(board, problems); },
				[key, id = board->id](detail::HeldAssets& held, const std::optional<detail::BoardSheet>& sheet)
				{ held.keepBoard(id, key, *sheet); });
		}
		return jobs;
	}

	void SceneAssets::keep(AssetOutcome outcome)
	{
		const auto failed = std::find_if(m->failures.begin(), m->failures.end(), [&](const State::Failure& failure)
										 { return failure.key == outcome.key; });
		if (outcome.keep)
		{
			outcome.keep(*this);
			if (failed != m->failures.end())
				m->failures.erase(failed);
		}
		else if (failed != m->failures.end())
			failed->problems = std::move(outcome.problems);
		else
			m->failures.push_back({std::move(outcome.key), std::move(outcome.problems)});
	}

	std::vector<std::string> SceneAssets::problems() const
	{
		std::vector<std::string> all;
		for (const State::Failure& failure : m->failures)
			all.insert(all.end(), failure.problems.begin(), failure.problems.end());
		return all;
	}

	SceneResult SceneAssets::renderScene(const Realisation& realisation, std::size_t frame) const
	{
		return detail::realisedScene(realisation, m->held, frame, detail::Drawn::Everything);
	}

	SceneResult SceneAssets::renderScene(const RigPlan& plan, std::size_t frame) const
	{
		return detail::nominalScene(plan, m->held, frame, detail::Drawn::Everything);
	}

	SceneResult SceneAssets::staticScene(const RigPlan& plan) const
	{
		return detail::nominalScene(plan, m->held, 0, detail::Drawn::Static);
	}

	SceneResult SceneAssets::staticScene(const Realisation& realisation) const
	{
		return detail::realisedScene(realisation, m->held, 0, detail::Drawn::Static);
	}
} // namespace lain::rigplan
