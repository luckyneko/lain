#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

// A Draw's grids: their lines blended over what is already drawn, with alpha their coverage, so a grid is
// transparent between them, in the target's encoding. Its point at a pixel is where that pixel's own
// centre ray meets its plane, as the scene's distance there is where the same ray meets a surface, so
// it is compared with no slope (hidden.glsl): a surface lying on its plane is the same distance, and
// one even a little in front of it hides it.

#include "frame.glsl"
#include "mark.glsl"
#include "hidden.glsl"

// How much of this pixel the nearest line along each axis covers, 0 to 1, for coordinates counted in
// lines: a line is 1 px wide, falling off over a pixel each side, so it is anti-aliased whatever its
// angle. Where an axis's lines come closer than a few pixels apart they alias into moire, so they fade
// out first, each axis by its own spacing on screen. It takes derivatives, so it must be called in
// uniform control flow.
float gridLineCoverage(vec2 coordinate)
{
	const vec2 perPixel = max(fwidth(coordinate), vec2(1e-6));
	const vec2 pixels = abs(fract(coordinate - 0.5) - 0.5) / perPixel; // pixels to the nearest line
	const vec2 fade = 1.0 - smoothstep(0.15, 0.3, perPixel);
	const vec2 covered = (1.0 - min(pixels, 1.0)) * fade;
	return max(covered.x, covered.y);
}

layout(location = 0) in vec3 worldPosition;
layout(location = 1) flat in uint markIndex;

layout(location = 0) out vec4 outColour;

void main()
{
	const Frame frame = frames[push.view];
	const Mark mark = marks[markIndex];
	const vec3 offset = worldPosition - mark.first.xyz;
	const vec3 x = normalize(mark.second.xyz - mark.first.xyz);
	const vec3 y = normalize(mark.third.xyz - mark.first.xyz);
	const float covered = gridLineCoverage(vec2(dot(offset, x), dot(offset, y)) / mark.first.w);
	const float drawn = shown(mark, distance(worldPosition, frame.eye.xyz), ivec2(gl_FragCoord.xy), 0.0);
	outColour = vec4(forTarget(frame, mark.colour.rgb), mark.colour.a * covered * drawn);
}
