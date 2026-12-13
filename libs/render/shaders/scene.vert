#version 450
#extension GL_GOOGLE_include_directive : require

// A scene's surfaces (lain::render, ADR-0028): a mesh's vertices into the world, then through the
// view's pinhole into clip space. The blocks here must match blocks.h's.

#include "frame.glsl"
#include "object.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;

layout(location = 0) out vec3 worldPosition;
layout(location = 1) out vec3 worldNormal;
layout(location = 2) out vec2 uv;

void main()
{
	const Frame frame = frames[push.view];
	const Object object = objects[push.object];
	const vec4 world = object.worldFromMesh * vec4(inPosition, 1.0);
	worldPosition = world.xyz;
	worldNormal = mat3(object.normalFromMesh) * inNormal;
	uv = inUv;
	gl_Position = offPlane(frame, frame.clipFromWorld * world);
}
