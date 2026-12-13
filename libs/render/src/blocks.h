#pragma once

// What lain::render's shaders read, as the host writes it: their blocks, std430 for the storage buffers
// and std140 for the uniforms, their push constants, and a mesh's vertex. Each must match its
// declaration in shaders/ exactly. Private to lain::render.

#include <lain/math/types.h>

#include <cstdint>

namespace lain::render::detail
{
	// One view of a scene (frame.glsl's Frame): a pinhole camera's constants. A drawing reads the view its
	// push constants name, so a capture's tiles, each a view, are drawn from one buffer of them.
	struct FrameConstants
	{
		float clipFromWorld[16];
		float eye[4];
		float ambient[4];
		float cameraAxis[4]; // the camera's +Z in clip space: clipFromCamera's third column
		std::uint32_t lightCount;
		std::uint32_t encode; // 1: lain's sRGB curve, for a display
		float extent[2];	  // the target's size in pixels
	};
	static_assert(sizeof(FrameConstants) == 128, "a Frame is 128 bytes under std430");

	// One instance of a scene (scene.vert's Object).
	struct ObjectConstants
	{
		float worldFromMesh[16];
		float normalFromMesh[16];
		std::uint32_t flags;
		std::uint32_t padding[3];
	};
	static_assert(sizeof(ObjectConstants) == 144, "an Object is 144 bytes under std430");
	inline constexpr std::uint32_t kHasNormals = 1u;

	// One material (scene.frag's MaterialBlock), std140.
	struct MaterialConstants
	{
		float diffuse[4];  // w: 1 when the material has a texture
		float specular[4]; // w: Blinn-Phong's exponent
	};

	struct LightConstants
	{
		float position[4];
		float direction[4];
		float radiance[4];
		float cone[4];
	};
	static_assert(sizeof(LightConstants) == 64, "a Light is 64 bytes under std430");

	// What a drawing of a scene or an overlay pushes (frame.glsl's Push): the view it is of, and for a
	// surface, its instance.
	struct ScenePush
	{
		std::uint32_t view;
		std::uint32_t object;
	};

	// An overlay's marks (strokes.vert, grid.glsl).
	struct StrokeConstants
	{
		float from[4]; // w: its width in pixels
		float to[4];
		float colour[4]; // linear light
	};
	static_assert(sizeof(StrokeConstants) == 48, "a Stroke is 48 bytes under std430");

	struct GridConstants
	{
		float origin[4]; // w: metres between lines
		float u[4];		 // a unit axis; w: the extent along it
		float v[4];		 // a unit axis; w: the extent along it
		float minor[4];	 // linear light; w: every how many lines a major one is, 0 for none
		float major[4];	 // linear light
	};
	static_assert(sizeof(GridConstants) == 80, "a Grid is 80 bytes under std430");

	// A capture's tile (capture.comp's Tile), one of a ray table's.
	struct TileConstants
	{
		float face[4];			// focal length, principal point x and y
		std::int32_t texels[4]; // the tile's first texel column and row, then its last
		std::int32_t open[4];	// its left, top, right and bottom edges, 1 when open
		std::int32_t pixels[4]; // the camera pixels it serves: first column and row, then end
		std::int32_t rule[4];	// its face's axis, 1 when faces are chosen by major axis, s, the image's width
	};
	static_assert(sizeof(TileConstants) == 80, "a Tile is 80 bytes under std430");

	// A band of a ray table (capture.comp's Band), std140.
	struct BandConstants
	{
		std::int32_t rows[4]; // the band's first camera row, then its end
	};

	// What a remap pushes (capture.comp's Push): the tile it adds.
	struct RemapPush
	{
		std::uint32_t tile;
	};

	// What a resolve pushes (resolve.vert's and resolve.frag's Push): the band it draws, and how.
	struct ResolvePush
	{
		std::uint32_t first;   // the band's first camera row
		std::uint32_t end;	   // and its end
		std::uint32_t width;   // the camera's image
		std::uint32_t height;  //
		std::uint32_t samples; // s, so each sum is divided by s * s
		std::uint32_t encode;  // 1: lain's sRGB curve, opaque, for a display
	};

	struct Vertex
	{
		float position[3];
		float normal[3];
		float uv[2];
	};

	// `m` as GLSL reads a mat4: column by column.
	inline void copyMatrix(const math::Mat4d& m, float (&out)[16])
	{
		for (math::length_t c = 0; c < 4; ++c)
		{
			for (math::length_t r = 0; r < 4; ++r)
				out[4 * c + r] = float(m[c][r]);
		}
	}
} // namespace lain::render::detail
