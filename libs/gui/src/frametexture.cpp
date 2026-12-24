#include "lain/gui/frametexture.h"

#include "lain/gui/context.h"
#include "standins.h"

#include <utility>

namespace lain::gui
{
	FrameTexture::FrameTexture(Context& context, FrameTextureProvider provider)
		: m_provider(context.watch(std::move(provider)))
	{
	}

	FrameTexture::operator ImTextureRef() const
	{
		return detail::standInOf(m_provider.get());
	}
} // namespace lain::gui
