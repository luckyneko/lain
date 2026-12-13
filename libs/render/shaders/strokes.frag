#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

// An overlay's strokes, in their own colours, unlit: each pixel covered by how near its centre lies to
// the segment on screen, a full pixel at the stroke's half width falling to none a pixel further, with
// round ends. Hidden where the scene is nearer than the segment's point nearest the pixel on screen
// (overlay.glsl), compared at the pixel that point falls in. Blended in the target's encoding.

#include "frame.glsl"
#include "overlay.glsl"

layout(location = 0) flat in vec4 ends;
layout(location = 1) flat in vec4 fromWorld;
layout(location = 2) flat in vec4 toWorld;
layout(location = 3) flat in vec4 colourAndWidth;

layout(location = 0) out vec4 outColour;

void main()
{
	const Frame frame = frames[push.view];
	const vec2 a = ends.xy;
	const vec2 b = ends.zw;
	const vec2 ab = b - a;
	const float lengthSquared = dot(ab, ab);
	const float t = lengthSquared > 0.0 ? clamp(dot(gl_FragCoord.xy - a, ab) / lengthSquared, 0.0, 1.0) : 0.0;
	const vec2 nearest = a + t * ab;
	const float coverage = clamp(0.5 * colourAndWidth.a + 0.5 - distance(gl_FragCoord.xy, nearest), 0.0, 1.0);
	// The segment's point at `nearest`: t of the way along it on screen is s of the way in the world,
	// undoing the perspective divide by each end's w. Not interpolated across the quad, which reaches
	// past the segment's ends, so would put a point near one end farther along than it is.
	const float s = t * fromWorld.w / mix(toWorld.w, fromWorld.w, t);
	const vec3 point = mix(fromWorld.xyz, toWorld.xyz, s);
	// That point lies within half a pixel of its pixel's centre each way, where the scene's distance
	// differs from the point's by at most a pixel's slope.
	const float drawn = shown(distance(point, frame.eye.xyz), ivec2(floor(nearest)), 1.0);
	outColour = vec4(forTarget(frame, colourAndWidth.rgb), coverage * drawn);
}
