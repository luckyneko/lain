#pragma once

#include <archimedes/acmTexture.h> // acm::Texture (what a provider answers)
#include <imgui.h>				   // ImTextureRef

#include <cstdint>
#include <functional>
#include <memory>

namespace lain::gui
{
	class Context;

	// What a frame-resolved texture is drawn from: the texture for one frame in flight, by the index
	// acm::Renderer::render hands that frame's callbacks (below acm::Renderer::MaxFramesInFlight). It
	// answers a texture a fragment shader can sample, in shader-read layout by the time the frame's
	// draw pass runs (a render::Target's is, once Renderer::render has recorded that frame's pre-pass), or
	// an invalid texture for "nothing to show", which draws transparent.
	using FrameTextureProvider = std::function<acm::Texture(std::uint32_t frame)>;

	// A texture a pane shows but did not upload, which can differ from one frame in flight to the
	// next: a pane's picture is drawn only once the frame's pre-pass records it, after the UI was built, and
	// its render::Target holds another texture whenever the pane was resized. So what a pane draws is a
	// STAND-IN, and Context::render(cmd, frameIndex) asks the provider for that frame's texture and puts its
	// descriptor where the stand-in was, just before ImGui records the frame. A texture replaced in
	// between (a view resized, so its target holds another) is the one drawn, never the one there was
	// when the UI was built.
	//
	// Move-only. Made with the Context whose frames show it, which watches its provider from then on
	// (Context::frameTexture() makes one too); drawn with gui::Image(frameTexture, size). It holds no
	// Context, as a gui::Texture holds none: a stand-in whose handle has died draws transparent, and a
	// handle that outlives its Context is harmless.
	class FrameTexture
	{
	public:
		FrameTexture() = default;
		FrameTexture(Context& context, FrameTextureProvider provider);
		FrameTexture(FrameTexture&&) noexcept = default;
		FrameTexture& operator=(FrameTexture&&) noexcept = default;
		FrameTexture(const FrameTexture&) = delete;
		FrameTexture& operator=(const FrameTexture&) = delete;
		~FrameTexture() = default;

		bool valid() const { return m_provider != nullptr; }

		// The stand-in, for gui::Image: the address of this handle's own provider, so it is unique while
		// the handle lives, and names nothing a driver made. Invalid for an empty handle.
		operator ImTextureRef() const;

	private:
		std::shared_ptr<const FrameTextureProvider> m_provider;
	};
} // namespace lain::gui
