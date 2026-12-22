// Looking through a camera (M15 slice 9d, lookthrough.h): which camera the view follows, its nominal or
// realised model and pose, the resolution steps it is captured at, and how a recording is shown.

#include "editorplan.h"
#include "lookthrough.h"
#include "selection.h"

#include <lain/core/length.h>
#include <lain/core/uri.h>
#include <lain/image/color.h>
#include <lain/image/image.h>
#include <lain/image/imageview.h>
#include <lain/render/renderer.h>
#include <lain/render/target.h>
#include <lain/render/testing/gpu.h>
#include <lain/render/testing/testcameras.h> // one strongly distorted camera per distortion model
#include <lain/rigplan/realisation.h>
#include <lain/rigplan/sensor.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace rp = lain::rigplan;
namespace image = lain::image;
using rigplan::LookChoice;
using rigplan::LookModel;
using rigplan::Selected;
using rigplan::Selection;

static rp::RigPlan plan()
{
	return editorplan::plan(lain::core::Uri{"/assets/chair.obj"});
}

TEST_CASE("the view looks through the camera selected last, and a pin keeps it", "[rigplan][lookthrough]")
{
	rp::RigPlan p = plan();
	LookChoice choice;
	rigplan::follow(choice, p, Selection::object(Selected::Box, editorplan::boxId));
	CHECK_FALSE(choice.camera); // nothing to look through until a camera is selected

	rigplan::follow(choice, p, Selection::object(Selected::Camera, editorplan::cam1Id));
	CHECK(choice.camera == editorplan::cam1Id);
	rigplan::follow(choice, p, Selection::object(Selected::Board, editorplan::boardId));
	CHECK(choice.camera == editorplan::cam1Id); // selecting something else keeps it
	rigplan::follow(choice, p, Selection::object(Selected::Camera, editorplan::cam2Id));
	CHECK(choice.camera == editorplan::cam2Id);

	choice.pinned = true;
	rigplan::follow(choice, p, Selection::object(Selected::Camera, editorplan::cam1Id));
	CHECK(choice.camera == editorplan::cam2Id); // pinned, it stays

	// A camera the plan no longer has is let go of, and the pin with it.
	p.cameras.pop_back();
	rigplan::follow(choice, p, Selection::object(Selected::Camera, editorplan::cam1Id));
	CHECK_FALSE(choice.pinned);
	CHECK(choice.camera == editorplan::cam1Id);
	p.cameras.clear();
	rigplan::follow(choice, p, Selection::nothing());
	CHECK_FALSE(choice.camera);
}

TEST_CASE("Realised is the camera realise() builds, or its refusal; Nominal works on a plan with a problem", "[rigplan][lookthrough]")
{
	rp::RigPlan p = plan();
	p.scales.intrinsic = 1.0; // the installation follows, locked
	// So cam1's pose is drawn too, as well as its model.
	p.cameras.front().tolerance.offset = lain::core::Length::from<lain::core::Length::Millimetres>(5.0);
	p.cameras.front().tolerance.panDegrees = 0.5;
	REQUIRE(rp::check(p).empty());
	const rp::RealisationResult drawn = rp::realise(p);
	REQUIRE(drawn.realisation);
	const rp::RealisedCamera& truth = drawn.realisation->cameras.front();
	REQUIRE(truth.id == editorplan::cam1Id);

	const rigplan::LookThrough realised = rigplan::lookThrough(p, editorplan::cam1Id, LookModel::Realised);
	REQUIRE(realised.ready());
	CHECK(realised.name == "cam1");
	REQUIRE(realised.model);
	CHECK(*realised.model == truth.model);
	CHECK(realised.planFromCamera.translation() == truth.planFromCamera.translation());
	CHECK(realised.planFromCamera.rotation() == truth.planFromCamera.rotation());
	CHECK(realised.realisation);
	CHECK(realised.recorder);

	// The nominal camera is another: the plan's draws moved the realised one.
	const rigplan::LookThrough nominal = rigplan::lookThrough(p, editorplan::cam1Id, LookModel::Nominal);
	REQUIRE(nominal.ready());
	REQUIRE(nominal.model);
	CHECK(*nominal.model != *realised.model);
	CHECK(nominal.planFromCamera.translation() != realised.planFromCamera.translation());
	CHECK_FALSE(nominal.realisation);

	// cam1 on its pole's axis, inside the pole: realise() refuses the plan, and Realised says why rather
	// than fall back. Nominal still looks through it, and through cam2.
	p.cameras.front().offset = {0.0, 0.0, 1.5};
	const rp::RealisationResult refused = rp::realise(p);
	REQUIRE_FALSE(refused.realisation);
	const rigplan::LookThrough none = rigplan::lookThrough(p, editorplan::cam1Id, LookModel::Realised);
	CHECK_FALSE(none.ready());
	CHECK_FALSE(none.model);
	REQUIRE(none.problems.size() == refused.diagnostics.size());
	for (std::size_t i = 0; i < none.problems.size(); ++i)
		CHECK(none.problems[i] == refused.diagnostics[i].detail);
	CHECK(rigplan::lookThrough(p, editorplan::cam1Id, LookModel::Nominal).ready());
	CHECK(rigplan::lookThrough(p, editorplan::cam2Id, LookModel::Nominal).ready());

	// A camera that is not there cannot be looked through either way.
	CHECK_FALSE(rigplan::lookThrough(p, editorplan::boxId, LookModel::Nominal).ready());
}

TEST_CASE("the scene looked through is the capture's: uncut, lit by the plan alone", "[rigplan][lookthrough]")
{
	const rp::RigPlan p = plan();
	rp::SceneAssets assets;
	assets.update(p);
	const rigplan::LookThrough look = rigplan::lookThrough(p, editorplan::cam1Id, LookModel::Nominal);
	const rp::SceneResult scene = rigplan::lookThroughScene(p, look, assets, 3);
	const rp::SceneResult expected = assets.renderScene(p, 3);
	CHECK(scene.instances.size() == expected.instances.size());
	CHECK(scene.scene().ambient.r == 0.0f);
	CHECK(scene.lights.size() == p.lights.size());
}

TEST_CASE("the scene looked through as Realised is the build's, its pole where the build put it", "[rigplan][lookthrough]")
{
	rp::RigPlan p = plan();
	p.scales.intrinsic = 1.0; // the installation follows, locked
	for (rp::Mount& mount : p.mounts)
		mount.tolerance.position = lain::core::Length::from<lain::core::Length::Millimetres>(50.0);
	const rp::RealisationResult drawn = rp::realise(p);
	REQUIRE(drawn.realisation);
	rp::SceneAssets assets;
	assets.update(p);

	const rp::SceneResult built = rigplan::lookThroughScene(p, rigplan::lookThrough(p, editorplan::cam1Id, LookModel::Realised), assets, 0);
	const rp::SceneResult meant = rigplan::lookThroughScene(p, rigplan::lookThrough(p, editorplan::cam1Id, LookModel::Nominal), assets, 0);
	REQUIRE(built.instances.size() == meant.instances.size());
	std::size_t poles = 0;
	for (std::size_t i = 0; i < built.instances.size(); ++i)
	{
		const rp::SceneOwner& owner = built.instances[i].owner;
		if (owner.object != rp::SceneObject::Pole)
			continue;
		++poles;
		for (const rp::RealisedMount& mount : drawn.realisation->mounts)
		{
			if (mount.id == owner.id)
				CHECK(built.instances[i].instance.worldFromMesh == mount.planFromMount.matrix());
		}
		CHECK(built.instances[i].instance.worldFromMesh != meant.instances[i].instance.worldFromMesh);
	}
	CHECK(poles > 0);
}

TEST_CASE("the step is the largest of 1/1 to 1/8 that fits the pane", "[rigplan][lookthrough]")
{
	const lain::camera::ImageGeometry hd{1920, 1080};
	CHECK(rigplan::lookDivisor(hd, 2560, 1440) == 1);
	CHECK(rigplan::lookDivisor(hd, 1920, 1080) == 1);
	CHECK(rigplan::lookDivisor(hd, 1919, 1080) == 2);
	CHECK(rigplan::lookDivisor(hd, 960, 540) == 2);
	CHECK(rigplan::lookDivisor(hd, 600, 400) == 4);
	CHECK(rigplan::lookDivisor(hd, 240, 135) == 8);
	CHECK(rigplan::lookDivisor(hd, 10, 10) == 8); // even an eighth does not fit: an eighth, never less

	const lain::camera::CameraModel model = *lain::camera::CameraModel::create(lain::render::testing::strongCamera(1)).model;
	const lain::camera::ModelResult quarter = rigplan::modelAtDivisor(model, 4);
	REQUIRE(quarter.model);
	CHECK(quarter.model->image() == lain::camera::ImageGeometry{160, 120});
}

TEST_CASE("a camera that is captured whole is shown at every step", "[rigplan][lookthrough][gpu]")
{
	// Through every distortion model, strongly: a ray table's error in pixels grows as its picture shrinks,
	// and the pane's coarsest step must not be refused for it.
	acm::Device& device = lain::render::testing::device();
	lain::render::Renderer renderer(device);
	lain::render::Target light(device, lain::render::Target::Kind::Light);
	for (int i = 0; i < lain::render::testing::kStrongModelCount; ++i)
	{
		const lain::camera::CameraModel model = *lain::camera::CameraModel::create(lain::render::testing::strongCamera(i)).model;
		for (const std::uint32_t divisor : {1u, 2u, 4u, 8u})
		{
			const lain::camera::ModelResult at = rigplan::modelAtDivisor(model, divisor);
			REQUIRE(at.model);
			const lain::render::Result drawn = renderer.render(light, {}, lain::render::Camera{*at.model});
			INFO("model " << i << " at 1/" << divisor << ": " << drawn.reason);
			CHECK(drawn.drawn());
		}
	}
}

// A light of one grey on every pixel, linear, as a capture returns it.
static image::Image greyLight(float value)
{
	image::Image light(4, 2, image::PixelFormat::RGBA32F, image::ColorSpace::Linear);
	auto view = light.as<image::ColorRGBAf>();
	for (int y = 0; y < 2; ++y)
	{
		for (int x = 0; x < 4; ++x)
			view(x, y) = image::ColorRGBAf(value, value, value, 1.0f);
	}
	return light;
}

// lain::image's sRGB encoding of linear light, as an 8-bit code.
static int srgbCode(double linear)
{
	const double encoded = linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
	return int(std::lround(encoded * 255.0));
}

TEST_CASE("the display decodes a recording by its own curve, and shows it in sRGB", "[rigplan][lookthrough]")
{
	// Whatever the curve, depth and channels a sensor records with, the picture shown is the light it
	// recorded, in sRGB: to within a code, since the ADC and the output each quantise.
	for (const image::ColorSpace curve : {image::ColorSpace::Linear, image::ColorSpace::sRGB, image::ColorSpace::BT709})
	{
		for (const std::uint32_t bits : {8u, 16u})
		{
			for (const rp::SensorChannels channels : {rp::SensorChannels::Rgb, rp::SensorChannels::Grey})
			{
				rp::SensorModel sensor;
				sensor.output.curve = curve;
				sensor.output.bits = bits;
				sensor.output.format = bits == 16 ? rp::OutputFormat::Tiff : rp::OutputFormat::Png;
				sensor.channels = channels;
				const std::optional<rp::Recorder> recorder = rp::Recorder::create(sensor);
				REQUIRE(recorder);
				for (const float value : {0.05f, 0.18f, 0.5f, 0.9f})
				{
					INFO("curve " << int(curve) << ", " << bits << " bits, channels " << int(channels) << ", light " << value);
					const image::Image shown = rigplan::displayed(*recorder, greyLight(value));
					REQUIRE(shown.valid());
					CHECK(shown.pixelFormat() == image::PixelFormat::RGBA8);
					CHECK(shown.colorSpace() == image::ColorSpace::sRGB);
					CHECK(shown.width() == 4);
					const auto pixel = shown.as<image::ColorRGBA8>()(2, 1);
					const int expected = srgbCode(double(value));
					CHECK(std::abs(int(pixel.r) - expected) <= 1);
					CHECK(std::abs(int(pixel.g) - expected) <= 1);
					CHECK(std::abs(int(pixel.b) - expected) <= 1);
					CHECK(pixel.a == 255);
				}
			}
		}
	}
	// What is not a capture's light shows nothing.
	CHECK_FALSE(rigplan::displayed(*rp::Recorder::create({}), image::Image{}).valid());
}
