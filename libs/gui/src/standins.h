#pragma once

#include <lain/gui/frametexture.h> // FrameTextureProvider

#include <imgui.h> // ImTextureID / ImDrawData

#include <cstddef>
#include <functional>
#include <optional>

namespace lain::gui::detail
{
	// The texture id the stand-in of a FrameTexture holding `provider` carries: the provider's address,
	// and ImTextureID_Invalid for none.
	ImTextureID standInOf(const FrameTextureProvider* provider);

	// Puts resolve(id) in place of every draw command's texture id that `resolve` answers (a
	// FrameTexture's stand-in), and leaves the rest alone: ImGui's own font atlas, a gui::Texture, an id
	// `resolve` does not know. A command that carries a callback, or names a texture ImGui manages
	// (ImTextureData), is never offered. Returns how many commands it changed. Context::render runs it on
	// each frame's draw data.
	std::size_t resolveStandIns(ImDrawData& data, const std::function<std::optional<ImTextureID>(ImTextureID)>& resolve);
} // namespace lain::gui::detail
