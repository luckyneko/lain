#pragma once

#include "lain/render/types.h"

#include <lain/image/color.h>

#include <string>
#include <vector>

namespace lain::render
{
	// What a renderer draws (ADR-0028; CONTEXT.md, "Render scene"): its instances, meshes placed in a
	// world with the materials their surfaces show, drawn in order; the lights that light them; the
	// ambient light every surface reflects whatever lights it; and the background a pixel no surface
	// covers shows. It knows nothing of where a scene came from; a rig plan's realisation at one frame is
	// turned into one, and so could anything else that wants a picture.
	//
	// World coordinates are metres, in whatever axes the scene's author chose: a camera states where it
	// is in the same axes, so the renderer needs no convention of its own. Colours and light are linear
	// RGB.
	//
	// A plain value, built and then drawn: a host makes a new one whenever what it shows changes (each
	// frame of a capture, each edit in an editor) rather than editing one it drew, and a renderer tells
	// what changed by comparing it with the scenes it drew last.
	//
	// Everything a scene draws it holds by value or by shared pointer, never by an index into another
	// list: a mesh and a texture are held shared and immutable, since one loaded asset backs every
	// frame's scene and a mesh clip's frames are swapped in without a copy. A renderer keeps one device
	// copy of each mesh and texture however many instances, and however many scenes, name it.
	struct Scene
	{
		std::vector<Instance> instances;
		std::vector<Light> lights;
		image::ColorRGBf ambient{0.0f, 0.0f, 0.0f};
		image::ColorRGBf background{0.0f, 0.0f, 0.0f};

		// Why it cannot be drawn, numbered by instance and light: an instance's mesh missing or not usable
		// (mesh::validate, each mesh once however many instances share it), not one material for each of
		// its mesh's, or its transform not finite; a material's colour or shininess negative or not
		// finite, or its texture empty or not saying what colour space its values are in; a light's
		// position not finite, its colour or intensity negative or not finite, or a cone with no direction
		// or that is not 0 <= inner < outer <= 180 degrees; and an ambient light or a background that is
		// negative or not finite. Empty when it can be; a scene with nothing in it can, and draws its
		// background.
		std::vector<std::string> problems() const;

		// The same instances in the same order, the same lights, ambient light and background: what a
		// renderer draws the same.
		bool operator==(const Scene& rhs) const
		{
			return instances == rhs.instances && lights == rhs.lights && ambient == rhs.ambient && background == rhs.background;
		}
		bool operator!=(const Scene& rhs) const { return !(*this == rhs); }
	};
} // namespace lain::render
