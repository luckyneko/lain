#include "lain/render/target.h"

#include "kinds.h"

namespace lain::render
{
	struct Target::State
	{
		acm::Device* device = nullptr;
		Kind kind = Kind::Light;
		std::uint32_t samples = 1;
		acm::RenderTarget picture;
	};

	Target::Target(acm::Device& device, Kind kind, std::uint32_t samples)
		: m(std::make_shared<State>())
	{
		m->device = &device;
		m->kind = kind;
		m->samples = samples;
	}

	Target::Kind Target::kind() const
	{
		return m->kind;
	}

	std::uint32_t Target::samples() const
	{
		return m->samples;
	}

	const acm::RenderTarget& Target::picture() const
	{
		return m->picture;
	}

	acm::Error Target::resize(const camera::ImageGeometry& size)
	{
		const acm::Extent2D extent{size.width, size.height};
		const acm::Extent2D held = m->picture.extent();
		if (m->picture.valid() && held.width == extent.width && held.height == extent.height)
			return {};
		const acm::Texture texture = m->device->createTexture(detail::formatOf(m->kind), extent);
		if (!texture.valid())
			return texture.error();
		const acm::RenderTarget picture = m->device->createRenderTarget(texture, detail::configOf(*m->device, m->kind));
		if (!picture.valid())
			return picture.error();
		m->picture = picture;
		return {};
	}

	// The picture `kind` reads back as.
	static image::Image pictureOf(Target::Kind kind, const acm::Extent2D& size)
	{
		const int width = int(size.width);
		const int height = int(size.height);
		switch (kind)
		{
			case Target::Kind::Distance:
				return image::Image(width, height, image::PixelFormat::Gray32F);
			case Target::Kind::Display:
				return image::Image(width, height, image::PixelFormat::RGBA8, image::ColorSpace::sRGB, image::AlphaMode::Straight);
			case Target::Kind::Light:
				break;
		}
		return image::Image(width, height, image::PixelFormat::RGBA32F, image::ColorSpace::Linear, image::AlphaMode::Straight);
	}

	image::Image Target::read() const
	{
		if (!m->picture.valid())
			return {};
		image::Image picture = pictureOf(m->kind, m->picture.extent());
		if (m->picture.texture().download(picture.data(), picture.byteSize()))
			return {};
		return picture;
	}
} // namespace lain::render
