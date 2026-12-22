#pragma once

// A camera model made ready to be drawn through (ADR-0028). Private to lain::render: a renderer builds
// one the first time it draws through a model (ModelRays), and its own tests read one to know what a
// picture's rays see.

#include "view.h"

#include <lain/camera/cameramodel.h>
#include <lain/camera/cubeface.h>
#include <lain/math/rigidtransform.h>
#include <lain/math/types.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lain::render::detail
{
	struct RayTableResult;

	// How finely a table is built. A renderer uses these; the tests build others.
	struct RayTableSettings
	{
		// How much finer the intermediate image is than the camera at the pixel where it is coarsest: 2 is
		// two texels a pixel there, so its bilinear blend blurs by no more than half a pixel's width.
		double oversampling = 2;
		// How far, in pixels, an interpolated ray may land from where the model puts it before the table is
		// refused, for an image kToleranceWidth pixels wide or more. A narrower image is allowed more, in
		// proportion: that is how the error grows as a picture is made smaller, so a camera looked through at
		// an eighth of its resolution is drawn where it is at its full one.
		double tolerance = 0.01;
		std::uint32_t maxTileSide = 4096; // a tile's largest side, in texels: the least every Vulkan device draws
	};
	inline constexpr double kToleranceWidth = 640;

	// One camera model made ready to be drawn through (ADR-0028; CONTEXT.md, "Ray table"): lain's own
	// unprojection at every pixel corner, and the intermediate image a picture is remapped from, its
	// faces cut into tiles, fine enough for the settings. Immutable once built.
	class RayTable
	{
	public:
		// A pinhole face at a camera's optical centre, turned to look along an axis of its frame
		// (camera::CubeFace), whose texels hold what the camera's rays see. A picture draws its table's
		// faces, tile by tile, and remaps them.
		//
		// A direction lands on it at focal * (x / z, y / z) + principalPoint, with (x, y, z) the direction
		// in the face's frame, and its texel (i, j) is centred at face coordinate (i, j), as lain's pixels
		// are. It draws the texels from first to last, inclusive, both ways.
		class Face
		{
		public:
			Face() = default;
			// `nearScale` is the cosine of the widest angle off the axis of any ray it serves: its near
			// plane is measured along its own axis, so it is drawn with the camera's near plane times this.
			Face(camera::CubeFace axis, double focal, const math::Vec2d& principalPoint, const math::Vec2i& first, const math::Vec2i& last,
				 double nearScale)
				: m_axis(axis)
				, m_focal(focal)
				, m_principalPoint(principalPoint)
				, m_first(first)
				, m_last(last)
				, m_nearScale(nearScale)
			{
			}

			camera::CubeFace axis() const { return m_axis; }
			double focal() const { return m_focal; }							   // texels per unit of the face's plane, the same both ways
			const math::Vec2d& principalPoint() const { return m_principalPoint; } // where the face's axis lands
			const math::Vec2i& first() const { return m_first; }
			const math::Vec2i& last() const { return m_last; }
			double nearScale() const { return m_nearScale; }

			// The texels it draws, first to last.
			camera::ImageGeometry size() const { return {std::uint32_t(m_last.x - m_first.x + 1), std::uint32_t(m_last.y - m_first.y + 1)}; }

			// Where camera-frame direction `d` lands on it, in its texel coordinates. `d` must lie in front
			// of it.
			math::Vec2d texel(const math::Vec3d& d) const;

			// Its texels from `first` to `last`, inclusive, seen from a camera at `worldFromCamera` between
			// `nearPlane` and `farPlane`: a view turned by cameraFromFace(axis()), with intrinsics {focal,
			// focal, principalPoint} moved to `first`, and its near plane pulled in by nearScale(). So the
			// view's pixel (i, j) holds what the face's texel first + (i, j) sees.
			View view(const math::RigidTransformd& worldFromCamera, double nearPlane, double farPlane, const math::Vec2i& first, const math::Vec2i& last) const;

		private:
			camera::CubeFace m_axis = camera::CubeFace::Front;
			double m_focal = 0;
			math::Vec2d m_principalPoint{0.0};
			math::Vec2i m_first{0};
			math::Vec2i m_last{0};
			double m_nearScale = 1;
		};

		// A rectangle of one face, drawn as one raster pass. It draws texels first to last, inclusive,
		// both ways, at most RayTableSettings::maxTileSide a side. A sub-sample at face coordinate (u, v)
		// belongs to it when floor(u) and floor(v) lie in [first, last), so all four texels its bilinear
		// blend reads are drawn. A side on the face's edge is open and takes everything beyond, so the
		// tiles of a face partition its whole plane.
		struct Tile
		{
			std::size_t face = 0; // into faces()
			math::Vec2i first{0};
			math::Vec2i last{0};
			bool openLeft = false;
			bool openTop = false;
			bool openRight = false;
			bool openBottom = false;
			// The camera pixels [pixelFirst, pixelEnd) any of whose sub-samples it may take: what a remap
			// visits for it. Empty when no ray of the image reaches it.
			math::Vec2i pixelFirst{0};
			math::Vec2i pixelEnd{0};

			// Whether a sub-sample at face coordinate `texel` belongs to it.
			bool accepts(const math::Vec2d& texel) const;
		};

		// The model's ray table, built on the CPU, on any thread, or why not: a pixel corner has no ray, the
		// corners interpolate the model worse than the settings' tolerance, or its intermediate image would
		// be too large.
		static RayTableResult build(const camera::CameraModel& model, const RayTableSettings& settings = {});

		const camera::CameraModel& model() const { return m_model; }

		// The unit ray through every pixel corner, (width + 1) x (height + 1) of them row by row: corner
		// (i, j) is at pixel coordinate (i - 0.5, j - 0.5). As floats, since that is what a remap reads.
		const std::vector<math::Vec3f>& corners() const { return m_corners; }

		// How far, in pixels, the worst pixel centre's interpolated ray projects from that centre.
		double interpolationError() const { return m_interpolationError; }

		const std::vector<Face>& faces() const { return m_faces; }
		const std::vector<Tile>& tiles() const { return m_tiles; } // a face's after another's, each face's in rows

		// Whether a ray's face is chosen by camera::cubeFaceOf, among the cube's faces, or the one front
		// face takes every ray: whichever needed fewer texels.
		bool cube() const { return m_cube; }

		// The ray through (u, v), unit length: the bilinear blend of the corner directions of the pixel
		// (u, v) lies in, as a remap blends them. (u, v) must lie inside the image.
		math::Vec3d direction(double u, double v) const;

		// The face a remap gives direction `d` to (an index into faces()), or none when that is a face
		// this table lacks, which no ray of the image is.
		std::optional<std::size_t> faceOf(const math::Vec3d& d) const;

		// The camera rows a band of a ray table holds at this width, on the device. A band's corners (one
		// row more than its pixels) and its pixels' sums each fit 2^27 bytes, as 16 bytes apiece, which is
		// the least maxStorageBufferRange every Vulkan device has.
		static std::uint32_t bandRowsFor(std::uint32_t width);

	private:
		explicit RayTable(camera::CameraModel model);

		// build()'s steps, in order, each reading what the ones before it made. The first three return why
		// there is no table, or empty.
		std::string castCorners();
		std::string checkInterpolation(double tolerance);
		std::string chooseFaces(double oversampling);
		void cutTiles(std::uint32_t maxSide);
		void findServedPixels();

		std::size_t cornerRow() const { return std::size_t(m_model.image().width) + 1; }

		camera::CameraModel m_model;
		std::vector<math::Vec3f> m_corners;
		double m_interpolationError = 0;
		std::vector<Face> m_faces;
		std::vector<Tile> m_tiles;
		bool m_cube = false;
	};

	// A build's outcome: the ray table, or why not.
	struct RayTableResult
	{
		std::shared_ptr<const RayTable> table;
		std::string problem; // empty exactly when there is a table
	};
} // namespace lain::render::detail
