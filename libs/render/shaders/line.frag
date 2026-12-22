#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

// A Draw's lines, in their own colours, unlit: each pixel covered by how near its centre lies to
// the segment on screen, a full pixel at the line's half width falling to none a pixel further, with
// round ends. Hidden where the scene is nearer than the segment's point nearest the pixel on screen
// (hidden.glsl), compared at the pixel that point falls in. Blended in the target's encoding.

#include "frame.glsl"
#include "mark.glsl"
#include "hidden.glsl"

layout(location = 0) flat in vec4 ends;
layout(location = 1) flat in vec4 fromWorld;
layout(location = 2) flat in vec4 toWorld;
layout(location = 3) flat in uint markIndex;

layout(location = 0) out vec4 outColour;

void main()
{
	const Frame frame = frames[push.view];
	const Mark mark = marks[markIndex];
	const vec2 a = ends.xy;
	const vec2 b = ends.zw;
	const vec2 ab = b - a;
	const float lengthSquared = dot(ab, ab);
	const float t = lengthSquared > 0.0 ? clamp(dot(gl_FragCoord.xy - a, ab) / lengthSquared, 0.0, 1.0) : 0.0;
	const vec2 nearest = a + t * ab;
	const float coverage = clamp(0.5 * mark.first.w + 0.5 - distance(gl_FragCoord.xy, nearest), 0.0, 1.0);
	// The segment's point at `nearest`: t of the way along it on screen is s of the way in the world,
	// undoing the perspective divide by each end's w. Not interpolated across the quad, which reaches
	// past the segment's ends, so would put a point near one end farther along than it is.
	const float s = t * fromWorld.w / mix(toWorld.w, fromWorld.w, t);
	const vec3 point = mix(fromWorld.xyz, toWorld.xyz, s);
	// That point lies within half a pixel of its pixel's centre each way, where the scene's distance
	// differs from the point's by at most a pixel's slope.
	const float drawn = shown(mark, distance(point, frame.eye.xyz), ivec2(floor(nearest)), 1.0);
	outColour = vec4(forTarget(frame, mark.colour.rgb), mark.colour.a * coverage * drawn);
}
