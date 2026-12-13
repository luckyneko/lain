#version 450
#extension GL_GOOGLE_include_directive : require

// An overlay's strokes (lain::render::Overlay): each segment a quad of six vertices, read from a storage
// buffer by index, since an overlay changes every frame and a vertex buffer is written through a
// staging copy that waits for the device. The quad lies across the segment on screen, its width plus a
// pixel of fade each side, and as far past each end: the device's own lines are 1 px wide on MoltenVK
// and SwiftShader whatever is asked, and are depth tested per sample, which an overlay is not
// (overlay.glsl). Must match blocks.h's StrokeConstants.

#include "frame.glsl"

struct Stroke
{
	vec4 from;	 // in the world; w: its width in pixels
	vec4 to;	 // in the world
	vec4 colour; // linear light
};

layout(std430, set = 0, binding = 1) readonly buffer Strokes
{
	Stroke strokes[];
};

layout(location = 0) flat out vec4 ends;		   // the segment's ends on screen, in pixels: xy and zw
layout(location = 1) flat out vec4 fromWorld;	   // its first end in the world; w: that end's clip w
layout(location = 2) flat out vec4 toWorld;		   // its other end in the world; w: that end's clip w
layout(location = 3) flat out vec4 colourAndWidth; // rgb: linear light; a: its width in pixels

// `clip` on screen, in pixels from the top-left corner, as gl_FragCoord counts them.
vec2 onScreen(Frame frame, vec4 clip)
{
	return (clip.xy / clip.w * 0.5 + 0.5) * frame.extent;
}

void main()
{
	const Frame frame = frames[push.view];
	const Stroke stroke = strokes[gl_VertexIndex / 6];
	vec3 a = stroke.from.xyz;
	vec3 b = stroke.to.xyz;
	vec4 clipA = frame.clipFromWorld * vec4(a, 1.0);
	vec4 clipB = frame.clipFromWorld * vec4(b, 1.0);
	colourAndWidth = vec4(stroke.colour.rgb, stroke.from.w);

	// Cut at the near plane (clip z = 0), where w is the near distance and never 0: a segment wholly
	// behind it draws nothing, and one that crosses it is drawn from where it does.
	if (clipA.z < 0.0 && clipB.z < 0.0)
	{
		gl_Position = vec4(0.0, 0.0, -1.0, 1.0); // a point outside the view: the quad has no area
		ends = vec4(0.0);
		fromWorld = vec4(a, 1.0);
		toWorld = vec4(b, 1.0);
		return;
	}
	if (clipA.z < 0.0)
	{
		const float t = clipA.z / (clipA.z - clipB.z);
		clipA = mix(clipA, clipB, t);
		a = mix(a, b, t);
	}
	else if (clipB.z < 0.0)
	{
		const float t = clipB.z / (clipB.z - clipA.z);
		clipB = mix(clipB, clipA, t);
		b = mix(b, a, t);
	}

	const vec2 screenA = onScreen(frame, clipA);
	const vec2 screenB = onScreen(frame, clipB);
	ends = vec4(screenA, screenB);
	fromWorld = vec4(a, clipA.w);
	toWorld = vec4(b, clipB.w);
	const vec2 along = length(screenB - screenA) > 1e-6 ? normalize(screenB - screenA) : vec2(1.0, 0.0);
	const vec2 across = vec2(-along.y, along.x);
	const float reach = 0.5 * stroke.from.w + 1.0; // half its width, and a pixel of fade

	// Two triangles over the corners A-, B-, B+ and A-, B+, A+, each end's reaching past it.
	const int corner = gl_VertexIndex % 6;
	const bool atB = corner == 1 || corner == 2 || corner == 4;
	const float side = (corner == 0 || corner == 1 || corner == 3) ? -1.0 : 1.0;
	vec4 clip = atB ? clipB : clipA;
	const vec2 offset = reach * (side * across + (atB ? along : -along)); // in pixels
	clip.xy += offset * 2.0 / frame.extent * clip.w;
	gl_Position = clip;
}
