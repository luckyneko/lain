#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

// An overlay's grid: its lines blended over what is already drawn, with alpha their coverage, so it is
// transparent between them, in the target's encoding. Its point at a pixel is where that pixel's own
// centre ray meets its plane, as the scene's distance there is where the same ray meets a surface, so
// it is compared with no slope (overlay.glsl): a surface lying on its plane is the same distance, and
// one even a little in front of it hides it.

#include "frame.glsl"
#include "grid.glsl"
#include "overlay.glsl"

// How much of this pixel the nearest line along each axis covers, 0 to 1, for coordinates counted in
// lines: a line is 1 px wide, falling off over a pixel each side, so it is anti-aliased whatever its
// angle. Where an axis's lines come closer than a few pixels apart they alias into moire, so they fade
// out first, each axis by its own spacing on screen.
float gridLineCoverage(vec2 coordinate)
{
	const vec2 perPixel = max(fwidth(coordinate), vec2(1e-6));
	const vec2 pixels = abs(fract(coordinate - 0.5) - 0.5) / perPixel; // pixels to the nearest line
	const vec2 fade = 1.0 - smoothstep(0.15, 0.3, perPixel);
	const vec2 covered = (1.0 - min(pixels, 1.0)) * fade;
	return max(covered.x, covered.y);
}

// `grid` at world point `p` on its plane: its colour in rgb, and in a how much of this pixel its lines
// cover. It takes derivatives, so it must be called in uniform control flow.
vec4 gridAt(Grid grid, vec3 p)
{
	const vec3 offset = p - grid.origin.xyz;
	const vec2 metres = vec2(dot(offset, grid.u.xyz), dot(offset, grid.v.xyz));
	const vec2 lines = metres / grid.origin.w;
	const float minor = gridLineCoverage(lines);
	const float major = grid.minor.w > 0.5 ? gridLineCoverage(lines / grid.minor.w) : 0.0;
	const bool inside = abs(metres.x) <= grid.u.w && abs(metres.y) <= grid.v.w;
	const vec3 colour = major >= minor ? grid.major.rgb : grid.minor.rgb;
	return vec4(colour, inside ? max(minor, major) : 0.0);
}

layout(location = 0) in vec3 worldPosition;
layout(location = 1) flat in uint gridIndex;

layout(location = 0) out vec4 outColour;

void main()
{
	const Frame frame = frames[push.view];
	const vec4 lines = gridAt(grids[gridIndex], worldPosition);
	const float drawn = shown(distance(worldPosition, frame.eye.xyz), ivec2(gl_FragCoord.xy), 0.0);
	outColour = vec4(forTarget(frame, lines.rgb), lines.a * drawn);
}
