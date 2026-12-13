#include "lain/render/target.h"

#include "kinds.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>

#include <cstring>

namespace lain::render
{
	struct Target::State
	{
		acm::Device* device = nullptr;
		Kind kind = Kind::Light;
		camera::ImageGeometry size;
		acm::Texture texture;
		acm::RenderTarget target;
		std::vector<std::string> problems;
	};

	Target::Target(acm::Device& device, Kind kind, const camera::ImageGeometry& size)
		: m(std::make_unique<State>())
	{
		m->device = &device;
		m->kind = kind;
		m->size = size;
		if (size.width == 0 || size.height == 0)
		{
			m->problems.push_back("the target is empty");
			return;
		}
		m->texture = device.createTexture(detail::formatOf(kind), acm::Extent2D{size.width, size.height});
		if (!m->texture.valid())
		{
			m->problems.push_back("the device refused the target's texture: " + m->texture.error().message());
			return;
		}
		m->target = device.createRenderTarget(m->texture, detail::configOf(device, kind));
		if (!m->target.valid())
			m->problems.push_back("the device refused the target: " + m->target.error().message());
	}

	Target::Target(Target&&) noexcept = default;
	Target& Target::operator=(Target&&) noexcept = default;
	Target::~Target() = default;

	bool Target::valid() const
	{
		return m && m->problems.empty(); // false once moved from
	}

	const std::vector<std::string>& Target::problems() const
	{
		return m->problems;
	}

	Target::Kind Target::kind() const
	{
		return m->kind;
	}

	camera::ImageGeometry Target::size() const
	{
		return m->size;
	}

	const acm::Texture& Target::texture() const
	{
		return m->texture;
	}

	const acm::RenderTarget& Target::renderTarget() const
	{
		return m->target;
	}

	// The picture `kind` reads back as, of `size`.
	static image::Image pictureOf(Target::Kind kind, const camera::ImageGeometry& size)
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
		if (!valid())
			return {};
		acm::Device& device = *m->device;
		image::Image picture = pictureOf(m->kind, m->size);
		acm::Buffer readback = device.createBuffer(picture.byteSize(), acm::BufferUsage::TransferDst);
		if (!readback.valid())
			return {};
		// A drawing leaves the picture ready to sample, and so does this.
		const acm::Error submitted = device.submitSync(
			[&](acm::CommandBuffer& cmd)
			{
				cmd.transitionImage(m->texture, acm::ImageLayout::ShaderReadOnly, acm::ImageLayout::TransferSrc);
				cmd.copyTextureToBuffer(m->texture, readback);
				cmd.transitionImage(m->texture, acm::ImageLayout::TransferSrc, acm::ImageLayout::ShaderReadOnly);
			});
		if (submitted)
			return {};
		const void* mapped = readback.map();
		if (!mapped)
			return {};
		std::memcpy(picture.data(), mapped, picture.byteSize());
		readback.unmap();
		return picture;
	}
} // namespace lain::render
