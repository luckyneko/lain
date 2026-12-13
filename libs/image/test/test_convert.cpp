// Unit tests for image-level conversions — format convert, sRGB<->linear, premultiply,
// and the tracked-tag transitions. Enforcement's bail path is release-only (it asserts in
// debug), so it is guarded by NDEBUG.

#include "lain/image/color.h"
#include "lain/image/convert.h"
#include "lain/image/imageview.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>

using Catch::Approx;
using namespace lain::image;

TEST_CASE("convert changes base type and carries the tags", "[convert]")
{
	Image src(1, 1, PixelFormat::RGBA8, ColorSpace::Linear, AlphaMode::Straight);
	src.as<ColorRGBA8>()(0, 0) = ColorRGBA8(255, 0, 128, 255);

	const Image f = convert(src, PixelFormat::RGBA32F);
	REQUIRE(f.pixelFormat() == PixelFormat::RGBA32F);
	REQUIRE(f.colorSpace() == ColorSpace::Linear);
	REQUIRE(f.alphaMode() == AlphaMode::Straight);

	const ColorRGBAf p = f.as<ColorRGBAf>()(0, 0);
	REQUIRE(p.r == Approx(1.0f));
	REQUIRE(p.b == Approx(128.0f / 255.0f));
	REQUIRE(p.a == Approx(1.0f));
}

TEST_CASE("convert RGB->RGBA adds opaque Straight alpha", "[convert]")
{
	Image rgb(1, 1, PixelFormat::RGB8);
	rgb.as<ColorRGB8>()(0, 0) = ColorRGB8(10, 20, 30);

	const Image rgba = convert(rgb, PixelFormat::RGBA8);
	REQUIRE(rgba.alphaMode() == AlphaMode::Straight);
	const ColorRGBA8 p = rgba.as<ColorRGBA8>()(0, 0);
	REQUIRE(p.r == 10);
	REQUIRE(p.a == 255);
}

TEST_CASE("convert RGB->Gray uses luminance (in linear space)", "[convert]")
{
	Image rgb(1, 1, PixelFormat::RGB8, ColorSpace::Linear);
	rgb.as<ColorRGB8>()(0, 0) = ColorRGB8(255, 255, 255);

	const Image gray = convert(rgb, PixelFormat::Gray8);
	REQUIRE(gray.valid());
	REQUIRE(gray.pixelFormat() == PixelFormat::Gray8);
	REQUIRE(gray.as<ColorGray8>()(0, 0)[0] == 255); // white -> full luminance
}

TEST_CASE("convert GrayAlpha<->RGBA maps luminance and carries alpha", "[convert]")
{
	// GrayAlpha -> RGBA replicates the gray channel to RGB and keeps alpha.
	Image ga(1, 1, PixelFormat::GrayAlpha8, ColorSpace::Linear, AlphaMode::Straight);
	ga.as<ColorGrayAlpha8>()(0, 0) = ColorGrayAlpha8(128, 200);

	const Image rgba = convert(ga, PixelFormat::RGBA8);
	REQUIRE(rgba.pixelFormat() == PixelFormat::RGBA8);
	const ColorRGBA8 p = rgba.as<ColorRGBA8>()(0, 0);
	REQUIRE(p.r == 128);
	REQUIRE(p.g == 128);
	REQUIRE(p.b == 128);
	REQUIRE(p.a == 200);

	// RGB -> GrayAlpha computes luminance (linear-only) and an opaque Straight alpha.
	Image rgb(1, 1, PixelFormat::RGB8, ColorSpace::Linear);
	rgb.as<ColorRGB8>()(0, 0) = ColorRGB8(255, 255, 255);

	const Image out = convert(rgb, PixelFormat::GrayAlpha8);
	REQUIRE(out.pixelFormat() == PixelFormat::GrayAlpha8);
	REQUIRE(out.alphaMode() == AlphaMode::Straight);
	const ColorGrayAlpha8 g = out.as<ColorGrayAlpha8>()(0, 0);
	REQUIRE(g[0] == 255); // white -> full luminance
	REQUIRE(g[1] == 255); // opaque
}

TEST_CASE("convert between color spaces round-trips and flips the tag", "[convert]")
{
	Image s(1, 1, PixelFormat::RGB32F, ColorSpace::sRGB);
	s.as<ColorRGBf>()(0, 0) = ColorRGBf(0.5f, 0.5f, 0.5f);

	const Image lin = convert(s, ColorSpace::Linear);
	REQUIRE(lin.colorSpace() == ColorSpace::Linear);
	REQUIRE(lin.as<ColorRGBf>()(0, 0).r == Approx(0.2140f).margin(0.001)); // sRGB 0.5 -> ~0.214

	const Image back = convert(lin, ColorSpace::sRGB);
	REQUIRE(back.colorSpace() == ColorSpace::sRGB);
	REQUIRE(back.as<ColorRGBf>()(0, 0).r == Approx(0.5f).margin(0.001));
}

TEST_CASE("convert between BT709 and Linear round-trips and flips the tag", "[convert]")
{
	Image s(1, 1, PixelFormat::RGB32F, ColorSpace::BT709);
	s.as<ColorRGBf>()(0, 0) = ColorRGBf(0.5f, 0.5f, 0.5f);

	const Image lin = convert(s, ColorSpace::Linear);
	REQUIRE(lin.colorSpace() == ColorSpace::Linear);
	REQUIRE(lin.as<ColorRGBf>()(0, 0).r == Approx(0.2596f).margin(0.001)); // BT709 0.5 -> ~0.260

	const Image back = convert(lin, ColorSpace::BT709);
	REQUIRE(back.colorSpace() == ColorSpace::BT709);
	REQUIRE(back.as<ColorRGBf>()(0, 0).r == Approx(0.5f).margin(0.001));
}

TEST_CASE("BT709 decodes differently from sRGB", "[convert]")
{
	// The load-bearing case for the enumerator existing at all: the same encoded value lands
	// ~20% apart in linear light. Decoded footage tagged sRGB would be silently wrong in every
	// blend, which is exactly what this refuses to allow.
	Image bt(1, 1, PixelFormat::RGB32F, ColorSpace::BT709);
	bt.as<ColorRGBf>()(0, 0) = ColorRGBf(0.5f, 0.5f, 0.5f);
	Image sr(1, 1, PixelFormat::RGB32F, ColorSpace::sRGB);
	sr.as<ColorRGBf>()(0, 0) = ColorRGBf(0.5f, 0.5f, 0.5f);

	const float fromBt = convert(bt, ColorSpace::Linear).as<ColorRGBf>()(0, 0).r;
	const float fromSrgb = convert(sr, ColorSpace::Linear).as<ColorRGBf>()(0, 0).r;
	REQUIRE(fromBt != Approx(fromSrgb).margin(0.01));
	REQUIRE(fromBt > fromSrgb); // Rec.709 is the lighter encoding of the two
}

TEST_CASE("convert between sRGB and BT709 composes through Linear", "[convert]")
{
	// Neither direction has a curve of its own — both spaces only know how to reach linear
	// light — so this pairing works only because convert composes.
	Image s(1, 1, PixelFormat::RGB32F, ColorSpace::sRGB);
	s.as<ColorRGBf>()(0, 0) = ColorRGBf(0.5f, 0.5f, 0.5f);

	const Image bt = convert(s, ColorSpace::BT709);
	REQUIRE(bt.colorSpace() == ColorSpace::BT709);
	// sRGB 0.5 -> linear ~0.214 -> BT709 encodes ~0.450; the value MOVES (a no-op relabel
	// would leave it at 0.5, which is precisely the mislabel this guards against).
	REQUIRE(bt.as<ColorRGBf>()(0, 0).r == Approx(0.4502f).margin(0.001));

	const Image back = convert(bt, ColorSpace::sRGB);
	REQUIRE(back.colorSpace() == ColorSpace::sRGB);
	REQUIRE(back.as<ColorRGBf>()(0, 0).r == Approx(0.5f).margin(0.001));
}

TEST_CASE("convert to the same color space is a no-op", "[convert]")
{
	Image s(1, 1, PixelFormat::RGB32F, ColorSpace::Linear);
	s.as<ColorRGBf>()(0, 0) = ColorRGBf(0.5f, 0.5f, 0.5f);
	const Image same = convert(s, ColorSpace::Linear);
	REQUIRE(same.colorSpace() == ColorSpace::Linear);
	REQUIRE(same.as<ColorRGBf>()(0, 0).r == Approx(0.5f)); // unchanged, no transfer applied
}

TEST_CASE("convert between alpha modes round-trips and flips the tag", "[convert]")
{
	Image img(1, 1, PixelFormat::RGBA32F, ColorSpace::Linear, AlphaMode::Straight);
	img.as<ColorRGBAf>()(0, 0) = ColorRGBAf(1.0f, 0.5f, 0.0f, 0.5f);

	const Image pm = convert(img, AlphaMode::Premultiplied);
	REQUIRE(pm.alphaMode() == AlphaMode::Premultiplied);
	const ColorRGBAf p = pm.as<ColorRGBAf>()(0, 0);
	REQUIRE(p.r == Approx(0.5f));  // 1.0 * 0.5
	REQUIRE(p.g == Approx(0.25f)); // 0.5 * 0.5
	REQUIRE(p.a == Approx(0.5f));  // alpha unchanged

	const Image un = convert(pm, AlphaMode::Straight);
	REQUIRE(un.alphaMode() == AlphaMode::Straight);
	REQUIRE(un.as<ColorRGBAf>()(0, 0).r == Approx(1.0f));
	REQUIRE(un.as<ColorRGBAf>()(0, 0).g == Approx(0.5f));
}

#ifdef NDEBUG
TEST_CASE("convert to Gray on a non-linear image bails (release)", "[convert]")
{
	Image rgb(1, 1, PixelFormat::RGB8, ColorSpace::sRGB); // not Linear
	rgb.as<ColorRGB8>()(0, 0) = ColorRGB8(255, 255, 255);
	const Image gray = convert(rgb, PixelFormat::Gray8);
	REQUIRE_FALSE(gray.valid());
}
#endif

#ifdef NDEBUG
TEST_CASE("convert to Gray on a BT709 image bails (release)", "[convert]")
{
	// Luminance is only "brightness" in linear light, so BT709 must trip the same guard sRGB
	// does — a new space joins the enforced set, it does not get waved through it.
	Image rgb(1, 1, PixelFormat::RGB8, ColorSpace::BT709);
	rgb.as<ColorRGB8>()(0, 0) = ColorRGB8(255, 255, 255);
	REQUIRE_FALSE(convert(rgb, PixelFormat::Gray8).valid());
}
#endif

// An image of `format` whose every sample differs from its neighbours: bytes for the integer formats,
// and for the float ones values from 0 to a little past 1, so the curve is asked of all of them.
static Image patterned(PixelFormat format, ColorSpace space)
{
	Image img(37, 23, format, space);
	const PixelFormatDescriptor d = formatDescriptor(format);
	const std::size_t samples = img.byteSize() / d.bytesPerChannel();
	for (std::size_t i = 0; i < samples; ++i)
	{
		const std::uint32_t v = std::uint32_t(i * 2654435761u);
		if (d.channelType == ChannelType::F32)
		{
			const float f = float(v % 1100u) / 1000.0f;
			std::memcpy(img.data() + i * 4, &f, 4);
		}
		else if (d.bytesPerChannel() == 2)
		{
			const std::uint16_t h = std::uint16_t(v >> 7);
			std::memcpy(img.data() + i * 2, &h, 2);
		}
		else
			img.data()[i] = std::uint8_t(v >> 11);
	}
	return img;
}

TEST_CASE("convert to a format and a space at once is the two, the space's in float", "[convert]")
{
	// Its curve is undone in the source's own channels rather than in RGBA32F's, which costs a quarter
	// of the memory for a grey bake (test_convertmemory.cpp); nothing it makes may move for that.
	for (const PixelFormat format : {PixelFormat::Gray8, PixelFormat::Gray16, PixelFormat::Gray32F, PixelFormat::GrayAlpha8,
									 PixelFormat::GrayAlpha16, PixelFormat::GrayAlpha32F, PixelFormat::RGB8, PixelFormat::RGB16,
									 PixelFormat::RGB32F, PixelFormat::RGBA8, PixelFormat::RGBA16, PixelFormat::RGBA32F})
	{
		for (const ColorSpace space : {ColorSpace::Linear, ColorSpace::sRGB, ColorSpace::BT709})
		{
			INFO("format " << int(format) << ", space " << int(space));
			const Image source = patterned(format, space);
			const Image widened = convert(source, PixelFormat::RGBA32F);
			const Image before = convert(convert(widened, ColorSpace::sRGB), PixelFormat::RGBA8);
			const Image now = convert(source, PixelFormat::RGBA8, ColorSpace::sRGB);
			REQUIRE(now.pixelFormat() == PixelFormat::RGBA8);
			CHECK(now.colorSpace() == ColorSpace::sRGB);
			CHECK(now.width() == source.width());
			REQUIRE(now.byteSize() == before.byteSize());
			CHECK(std::memcmp(now.data(), before.data(), before.byteSize()) == 0);
		}
	}
}

TEST_CASE("convert to the format and space an image is already in gives it back unchanged", "[convert]")
{
	const Image stored = patterned(PixelFormat::RGBA8, ColorSpace::sRGB);
	const Image again = convert(stored, PixelFormat::RGBA8, ColorSpace::sRGB);
	REQUIRE(again.byteSize() == stored.byteSize());
	CHECK(std::memcmp(again.data(), stored.data(), stored.byteSize()) == 0);
	CHECK(again.colorSpace() == ColorSpace::sRGB);

	// In the space already, only its format changes.
	const Image grey = patterned(PixelFormat::Gray8, ColorSpace::sRGB);
	const Image rgba = convert(grey, PixelFormat::RGBA8, ColorSpace::sRGB);
	const Image byFormat = convert(grey, PixelFormat::RGBA8);
	REQUIRE(rgba.byteSize() == byFormat.byteSize());
	CHECK(std::memcmp(rgba.data(), byFormat.data(), byFormat.byteSize()) == 0);
}
