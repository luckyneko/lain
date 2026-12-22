#version 450
#extension GL_GOOGLE_include_directive : require

// A Draw's triangles (lain::render::Draw), three vertices each, from the mark's own record, so they need
// no vertex buffer. Not depth tested: what hides one is the scene's distances (hidden.glsl).

#include "frame.glsl"
#include "mark.glsl"

layout(location = 0) out vec3 worldPosition;
layout(location = 1) flat out uint markIndex;

void main()
{
	const Frame frame = frames[push.view];
	markIndex = uint(gl_VertexIndex) / 3u;
	const Mark mark = marks[markIndex];
	const int corner = gl_VertexIndex % 3;
	worldPosition = corner == 0 ? mark.first.xyz : corner == 1 ? mark.second.xyz : mark.third.xyz;
	gl_Position = offPlane(frame, frame.clipFromWorld * vec4(worldPosition, 1.0));
}
