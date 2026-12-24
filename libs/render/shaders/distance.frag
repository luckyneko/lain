#version 450
#extension GL_GOOGLE_include_directive : require

// How far the view's centre is from each surface it sees (lain::render::Target::Kind::Distance,
// ADR-0028): what a host measures with, and what a Draw's marks are hidden by (hidden.glsl). Along the
// ray, not z, so it means the same whichever way the view is turned. From the world position scene.vert
// hands on, interpolated perspective-correctly, so a texel's value is where its centre's ray meets the
// surface. The blocks here must match blocks.h's.

#include "frame.glsl"

layout(location = 0) in vec3 worldPosition;

layout(location = 0) out float outDistance;

void main()
{
	outDistance = distance(worldPosition, frames[push.view].eye.xyz);
}
