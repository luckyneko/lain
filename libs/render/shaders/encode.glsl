// Linear light through the sRGB curve (lain::image's), clamped to what 8-bit UNORM holds: what ImGui
// composes as sRGB-encoded, so a display's shaders write it themselves.

vec3 srgbEncoded(vec3 linear)
{
	const vec3 c = clamp(linear, 0.0, 1.0);
	return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, 12.92 * c, lessThanEqual(c, vec3(0.0031308)));
}
