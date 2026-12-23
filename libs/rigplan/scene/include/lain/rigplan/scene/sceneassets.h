#pragma once

#include <lain/rigplan/realisation.h>
#include <lain/rigplan/rigplan.h>
#include <lain/rigplan/scene/scene.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lain::rigplan
{
	class SceneAssets;

	// How finely a procedural texture is baked: this many texels to its finest noise cell, which is two
	// across the narrowest soft edge of its discs (a tenth of a cell wide). Capped so that no baked
	// side is longer than kMaxBakedTexels, which every device lain renders on can hold. Measured enough
	// (M15 slice 4d, test-camera-capture): doubling it moves a capture by under half a grey level and
	// changes how many of its SIFT features the exact texture also gives by at most 4%.
	inline constexpr double kBakedTexelsPerCell = 20;
	inline constexpr int kMaxBakedTexels = 8192;

	// What one asset job made, or why it made nothing: for SceneAssets::keep, which is all a host does
	// with one.
	struct AssetOutcome
	{
		std::string key;						// its job's
		std::function<void(SceneAssets&)> keep; // adds what it made; empty when it made nothing
		std::vector<std::string> problems;		// why it made nothing, each naming its owner and file
	};

	// One piece of the work of loading a rig plan's assets: a picture or a prop's mesh to read, a
	// procedural surface to bake, a board to draw. It runs on any thread and reads only what it captured,
	// never the plan or the assets, so both may change while it runs. What its work throws is an outcome
	// that made nothing, saying so.
	struct AssetJob
	{
		std::string key;  // what it makes, unique among the jobs a plan needs at once
		std::string what; // for a person: "baking the room's floor"
		std::function<AssetOutcome()> run;
	};

	// What a rig plan draws, read, baked and built once, and the scenes drawn of it. It holds each prop's
	// mesh (a clip of one) or mesh clip, each picture a material or a mesh's material names, each
	// procedural surface baked to its extent, each board drawn, and the meshes the plan's own geometry
	// makes: its flat surfaces and its poles. Every frame's scene names these by the same pointers, so a
	// renderer copies none of them to the device again from one frame to the next: a frame costs what
	// moved. Every texture is held as a renderer keeps it, 8-bit sRGB RGBA (render::Renderer), converted
	// by the job that read, baked or drew it, so a host that draws on its frame loop pays the copy alone
	// when one lands.
	//
	// A host that can wait calls load(). One that cannot (an editor) calls update() whenever its plan
	// changes, runs the jobs missing() lists where it likes, and gives each outcome to keep().
	//
	// Made by default it is the assets of nothing. One moved from may only be assigned to or destroyed.
	class SceneAssets
	{
	public:
		SceneAssets();
		SceneAssets(SceneAssets&& other) noexcept;
		SceneAssets& operator=(SceneAssets&& other) noexcept;
		~SceneAssets();

		// Every asset `plan` draws, its paths absolute (a document's are resolved when it is read): its
		// geometry, then every missing asset's job run on the calling thread, in missing()'s order, until
		// nothing is missing. A prop whose mesh or clip will not load, a picture that will not, or a board
		// the board renderer will not draw (a build with none is the commonest) is one of problems(), and
		// the rest still loads. A rig plan with a board holds it in any build; only drawing it needs a
		// renderer, and a capture is refused rather than drawn without the board, whose ground truth would
		// then describe corners its pixels lack. A picture that states no colour space is taken as sRGB, as
		// the web takes one, with a warning in the log, since the renderer refuses an untagged texture.
		static SceneAssets load(const RigPlan& plan);

		// Brings the assets up to `plan` but for the work of a job. The surfaces' and poles' meshes it draws
		// are made at once: they are small, and resizing a room or a box changes them every frame of a drag.
		// One whose every number stands keeps the mesh it had. What `plan` no longer draws is dropped, and
		// so are the failures of jobs it no longer needs.
		void update(const RigPlan& plan);

		// The jobs that would make what `plan` draws and these lack, in the order load() runs them: the
		// surfaces' pictures, the pictures loaded props' materials name, the bakes, the props' meshes, the
		// boards. An asset made from what has since changed (a prop's file, a board's pattern) is lacking;
		// one whose job failed is not, until update() forgets the failure.
		std::vector<AssetJob> missing(const RigPlan& plan) const;

		// Keeps what a job made, replacing what was made before for the same owner, or remembers why it made
		// nothing.
		void keep(AssetOutcome outcome);

		// Why each job that failed made nothing, each naming its owner and file, in the order they were kept.
		std::vector<std::string> problems() const;

		// `realisation` at capture frame `frame`, its rig plan as built, as a render scene in the plan frame:
		//   * the room's present surfaces, each facing in, and the planes and boxes, each a rectangle per
		//     face whose picture reads upright from the side it faces (a floor's with north at its top);
		//   * each prop's mesh, or the frame of its clip the capture frame shows (mesh::clipFrame), placed
		//     by planFromProp at that frame, its file's own materials mapped one for one (MTL's Kd, map_Kd,
		//     Ks, Ns);
		//   * each board's sheet at planFromBoard: its print white under its raster, its back plain white;
		//   * each pole, a cylinder from the floor to its top at its realised mount, a matte mid grey;
		//   * each light, its specification's kind, colour, intensity and cone at its realised pose.
		// A picture repeats every tile, in metres; a procedural texture is baked once per surface at the
		// surface's own extent, so it reads proceduralGrey at each point of it, in metres from the
		// surface's corner, with its seed mixed with the surface's identity so that no two surfaces of one
		// material repeat each other (a targetless method would match them as one). A rig plan states no
		// ambient light: what lights it is its lights.
		//
		// What the assets lack is a problem naming it. A surface or a pole is drawn only from a mesh made from
		// what the plan says now, so one edited since update() is left out, never drawn as it was. A prop or
		// a board is drawn as last made while a newer one is on its way, and left out when there is none. A
		// surface whose picture or bake is lacking is drawn a matte mid grey, as is a prop's material whose
		// picture is, so a surface waiting on its asset never reads as a lit white one. A mount or light the
		// realisation holds no pose for, which realise() never leaves, is a problem too and is not drawn.
		SceneResult renderScene(const Realisation& realisation, std::size_t frame) const;

		// The same, of `plan` as it was meant, for an editor: its mounts and lights where nominalLayout()
		// puts them. A pole whose mount, or a light that, has no pose there is not drawn, since check()
		// already says why.
		SceneResult renderScene(const RigPlan& plan, std::size_t frame) const;

		// What of `plan` never moves, as it was meant, for the visibility map (visibility.h): the room's
		// present surfaces, the planes, the boxes, the poles, and each prop with neither a path nor a clip.
		// A board, a prop with a path (even one of a single key) and a clip prop, whose shape changes, are
		// left out. Every instance is drawn in one plain material, untextured, and the scene holds no light,
		// since a distance pass reads none, so it needs no picture or bake: only the meshes. A mesh the
		// assets lack is a problem, and the scene is incomplete until they have it.
		SceneResult staticScene(const RigPlan& plan) const;

		// The same, of one build of a rig plan (realise()): its poles at their realised mounts. What a
		// capture of that build shows behind its movers, for a test asking what a camera's ray met in the
		// still scene (a feature the board or a walking figure carried is no point of it).
		SceneResult staticScene(const Realisation& realisation) const;

	private:
		struct State;
		std::unique_ptr<State> m;
	};
} // namespace lain::rigplan
