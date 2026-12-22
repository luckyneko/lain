#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

// A Draw's triangles, in their own colours, unlit, blended in the target's encoding. Its point at a pixel
// is where that pixel's own centre ray meets it, so it is compared with no slope (hidden.glsl).

#include "frame.glsl"
#include "mark.glsl"
#include "hidden.glsl"

layout(location = 0) in vec3 worldPosition;
layout(location = 1) flat in uint markIndex;

layout(location = 0) out vec4 outColour;

void main()
{
	const Frame frame = frames[push.view];
	const Mark mark = marks[markIndex];
	const float drawn = shown(mark, distance(worldPosition, frame.eye.xyz), ivec2(gl_FragCoord.xy), 0.0);
	outColour = vec4(forTarget(frame, mark.colour.rgb), mark.colour.a * drawn);
}
