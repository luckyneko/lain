#version 450
#extension GL_GOOGLE_include_directive : require

// The resolve of a picture drawn through a ray table (ADR-0028): each pixel the mean of its rays, its sum
// divided by s x s. Linear light with alpha its coverage, or for a display, through lain's sRGB curve and
// opaque.

#include "encode.glsl"
#include "resolve.glsl"

layout(std430, set = 0, binding = 0) readonly buffer Sums
{
	vec4 sums[]; // the band's pixels, each the sum of its rays' blends
};

layout(location = 0) out vec4 outColour;

void main()
{
	const ivec2 pixel = ivec2(gl_FragCoord.xy);
	const vec4 mean = sums[(pixel.y - int(push.first)) * int(push.width) + pixel.x] / float(push.samples * push.samples);
	outColour = push.encode != 0u ? vec4(srgbEncoded(mean.rgb), 1.0) : mean;
}
