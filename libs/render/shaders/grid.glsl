// An overlay's grids (lain::render::Grid), read at binding 1 by grid.vert and grid.frag. Must match
// blocks.h's GridConstants.

struct Grid
{
	vec4 origin; // w: metres between lines
	vec4 u;		 // a unit axis of its plane; w: the extent along it
	vec4 v;		 // the other; w: the extent along it
	vec4 minor;	 // linear light; w: every how many lines a major one is, 0 for none
	vec4 major;	 // linear light
};

layout(std430, set = 0, binding = 1) readonly buffer Grids
{
	Grid grids[];
};
