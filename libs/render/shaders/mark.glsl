// The marks of a Draw (lain::render::Draw), whatever their shapes, read at binding 1. A mark's shader
// draws those of one shape. Must match blocks.h's MarkConstants.

struct Mark
{
	vec4 first;	 // w: a line's width in pixels, or a grid's metres between lines
	vec4 second; // w: 1 when it is always shown
	vec4 third;
	vec4 colour; // linear light, and how opaque it is
};

layout(std430, set = 0, binding = 1) readonly buffer Marks
{
	Mark marks[];
};
