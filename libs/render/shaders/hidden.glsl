// What every mark of a Draw (lain::render::Draw) shares, for its fragment shader: the one rule that hides
// a mark behind the scene. Needs GL_EXT_samplerless_texture_functions.
//
// A mark is not depth tested by the device. Its samples would be, each against the surface at that
// sample, and a 1 px line on a surface seen obliquely then loses up to three quarters of its coverage
// to the very surface it lies on (its depth is the same across its width, the surface's is not). So
// the scene's distances are drawn first, one sample a pixel (distance.frag), and a mark compares its
// own distance from the eye with the scene's at the pixel it stands for, with a tolerance.

#include "mark.glsl"

// The scene's distance from the eye along each pixel's centre ray, or infinity where it shows nothing.
layout(set = 0, binding = 2) uniform texture2D distances;

// How far behind the scene a mark may lie and still be drawn, as a share of the scene's distance: what
// two drawings of one surface by different triangles differ by is a few millionths of it, and a mark a
// millimetre in front of a surface two metres away is ten times this.
const float kRelativeSlack = 1e-3;

float sceneDistance(ivec2 pixel)
{
	return texelFetch(distances, clamp(pixel, ivec2(0), textureSize(distances, 0) - 1), 0).r;
}

// Whether `mark`, `markDistance` from the eye, standing for the scene's pixel `pixel` from up to
// `offset` pixels away, is in front of what the scene shows there or on it, or always shown: 1 drawn, 0 hidden. The
// scene's distance may change by its slope times `offset` between the pixel's centre and the mark's own
// point; its slope is read from its neighbours, the smaller step each way, so a silhouette beside the
// pixel does not count as a slope across it.
float shown(Mark mark, float markDistance, ivec2 pixel, float offset)
{
	const float here = sceneDistance(pixel);
	if (isinf(here) || mark.second.w > 0.5)
		return 1.0; // nothing there to hide it, or it is never hidden
	const float left = sceneDistance(pixel + ivec2(-1, 0));
	const float right = sceneDistance(pixel + ivec2(1, 0));
	const float up = sceneDistance(pixel + ivec2(0, -1));
	const float down = sceneDistance(pixel + ivec2(0, 1));
	const float slope = max(min(abs(here - left), abs(right - here)), min(abs(here - up), abs(down - here)));
	// No slope where the mark's point is the pixel's own: a slope may be infinite (a sliver between two
	// silhouettes), and infinity times nothing is not nothing.
	const float slack = (offset > 0.0 ? slope * offset : 0.0) + kRelativeSlack * here;
	return markDistance <= here + slack ? 1.0 : 0.0;
}
