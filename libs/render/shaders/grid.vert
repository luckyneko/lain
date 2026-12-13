#version 450
#extension GL_GOOGLE_include_directive : require

// An overlay's grids (lain::render::Grid): each a quad on its plane over its extent, six vertices an
// instance, from the grid's own record alone, so it needs no vertex buffer. Not depth tested: what hides
// it is the scene's distances (overlay.glsl). Must match blocks.h's GridConstants.

#include "frame.glsl"
#include "grid.glsl"

layout(location = 0) out vec3 worldPosition;
layout(location = 1) flat out uint gridIndex;

void main()
{
	const Frame frame = frames[push.view];
	const vec2 corners[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
	const vec2 corner = corners[gl_VertexIndex];
	const Grid grid = grids[gl_InstanceIndex];
	worldPosition = grid.origin.xyz + corner.x * grid.u.w * grid.u.xyz + corner.y * grid.v.w * grid.v.xyz;
	gridIndex = uint(gl_InstanceIndex);
	gl_Position = offPlane(frame, frame.clipFromWorld * vec4(worldPosition, 1.0));
}
