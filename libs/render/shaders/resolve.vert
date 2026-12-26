#version 450
#extension GL_GOOGLE_include_directive : require

// The resolve of a picture drawn through a ray table (ADR-0028): a quad over the band's rows of the
// target, edge to edge, from the push alone, so it needs no vertex buffer. Its edges lie on pixel edges,
// so it covers each of the band's pixels whole and no other.

#include "resolve.glsl"

void main()
{
	const vec2 corners[6] = vec2[](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0));
	const vec2 corner = corners[gl_VertexIndex];
	const float top = 2.0 * float(push.first) / float(push.height) - 1.0;
	const float bottom = 2.0 * float(push.end) / float(push.height) - 1.0;
	gl_Position = vec4(mix(-1.0, 1.0, corner.x), mix(top, bottom, corner.y), 0.0, 1.0);
}
