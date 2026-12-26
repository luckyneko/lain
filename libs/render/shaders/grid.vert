#version 450
#extension GL_GOOGLE_include_directive : require

// A Draw's grids (lain::render::Draw): each a quad on its plane over its extent, six vertices, from the
// mark's own record, so it needs no vertex buffer. Not depth tested: what hides it is the scene's
// distances (hidden.glsl).

#include "frame.glsl"
#include "mark.glsl"

layout(location = 0) out vec3 worldPosition;
layout(location = 1) flat out uint markIndex;

void main()
{
	const Frame frame = frames[push.view];
	const vec2 corners[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
	const vec2 corner = corners[gl_VertexIndex % 6];
	markIndex = uint(gl_VertexIndex) / 6u;
	const Mark mark = marks[markIndex];
	worldPosition = mark.first.xyz + corner.x * (mark.second.xyz - mark.first.xyz) + corner.y * (mark.third.xyz - mark.first.xyz);
	gl_Position = offPlane(frame, frame.clipFromWorld * vec4(worldPosition, 1.0));
}
