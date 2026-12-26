// The resolve of a picture drawn through a ray table (ADR-0028): one band of the camera's rows, pushed,
// which resolve.vert covers and resolve.frag fills from the band's sums. Must match blocks.h's ResolvePush.

layout(push_constant) uniform Push
{
	uint first;	  // the band's first camera row
	uint end;	  // and its end
	uint width;	  // the camera's image
	uint height;  //
	uint samples; // s: each pixel's sum is of s x s rays
	uint encode;  // 1: a display, lain's sRGB curve and opaque; 0: linear light with coverage
}
push;
