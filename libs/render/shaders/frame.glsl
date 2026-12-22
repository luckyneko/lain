// The views every drawing of a scene or of marks reads at binding 0, and which one this drawing is
// seen from, pushed with it. An undistorted camera's drawing has one view; a ray table's has one a tile, so
// all its tiles are drawn from one buffer. Must match blocks.h's FrameConstants and ScenePush.

#include "encode.glsl"

struct Frame
{
	mat4 clipFromWorld;
	vec4 eye; // the camera's centre, in the world
	vec4 ambient;
	vec4 cameraAxis; // the camera's +Z in clip space, for offPlane()
	uint lightCount;
	uint encode; // 1: write lain's sRGB curve, for a display; 0: linear light
	vec2 extent; // the target's size in pixels, for a line's width in pixels
};

layout(std430, set = 0, binding = 0) readonly buffer Frames
{
	Frame frames[];
};

layout(push_constant) uniform Push
{
	uint view;	   // which of frames this drawing is seen from
	uint object;   // for a surface, which instance it is (object.glsl)
	uint material; // and which of scene.frag's materials
}
push;

// Linear light as `frame`'s target holds it: through the sRGB curve for a display, or unchanged.
vec3 forTarget(Frame frame, vec3 linear)
{
	return frame.encode == 0u ? linear : srgbEncoded(linear);
}

// `clip` moved off the camera's own plane when it lies almost in it. Such a vertex is never seen (the
// near plane clips it), but the CPU device (SwiftShader) then draws its triangle's depth wrong, and the
// surface hides everything behind it: measured with a floor reaching the camera's plane, it failed
// wherever |w| was under about 1e-5 of the vertex's |x| or |y|, wider surfaces failing further from
// the plane. Moved along the camera's axis to |w| = 1e-4 of that, ten times clear, it draws as every
// other device draws it. The move is a real one in the world, of at most 2e-4 of the vertex's clip |x|
// or |y| in metres: a few millimetres for a vertex 10 m from the axis, which the camera cannot see.
vec4 offPlane(Frame frame, vec4 clip)
{
	const float least = 1e-4 * max(abs(clip.x), abs(clip.y));
	if (abs(clip.w) >= least)
		return clip;
	const float target = clip.w < 0.0 ? -least : least;
	return clip + frame.cameraAxis * (target - clip.w);
}
