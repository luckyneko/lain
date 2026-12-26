#include "inspector.h"

#include "../appcontext.h"
#include "../edits.h"
#include "fields.h"

#include <lain/camera/board/pattern.h>
#include <lain/gui/gui.h>
#include <lain/image/colorspace.h>
#include <lain/rigplan/rigplan.h>
#include <lain/rigplan/specification.h>
#include <lain/string/format.h>

#include <algorithm>
#include <string>
#include <variant>
#include <vector>

namespace rigplan
{
	using namespace lain;
	namespace rp = lain::rigplan;

	template <typename T>
	static T* byId(std::vector<T>& items, const core::Uuid& id)
	{
		const auto found = std::find_if(items.begin(), items.end(), [&](const T& item)
										{ return item.id == id; });
		return found != items.end() ? &*found : nullptr;
	}

	template <typename T>
	static T* byName(std::vector<T>& items, const std::string& name)
	{
		const auto found = std::find_if(items.begin(), items.end(), [&](const T& item)
										{ return item.name == name; });
		return found != items.end() ? &*found : nullptr;
	}

	template <typename T>
	static std::vector<std::string> namesOf(const std::vector<T>& items)
	{
		std::vector<std::string> names;
		for (const T& item : items)
			names.push_back(item.name);
		return names;
	}

	// The name field: committed when editing ends, through edits.h's rename, so a camera's name stays a
	// folder's and a specification's references follow it. A refusal is said, and the field shows the
	// name the plan still has from the next frame.
	//
	// `self` is what is renamed, never simply what is selected: a board's editor shows while one of its
	// keys is selected, and a key has no name.
	static void name(AppContext& ctx, const Selection& self, const std::string& current)
	{
		std::string text = current;
		gui::InputText("Name", &text);
		if (!gui::IsItemDeactivatedAfterEdit() || text == current)
			return;
		const EditResult result = rename(ctx.document.plan, self, text);
		if (result.changed())
		{
			if (ctx.selection == self)
				ctx.selection = *result.selection; // a specification is selected by its name
		}
		else if (!result.refusal.empty())
			ctx.note(result.refusal, true);
	}

	static void heading(const char* text)
	{
		gui::Spacing();
		gui::SeparatorText(text);
	}

	// A mover's keys: frame, position and aim, a row each. A row's # selects that key, which the
	// Viewport shows (slice 8f) and the gizmo moves; a frame is held between its neighbours', so the
	// keys stay in frame order. Below, a key one frame after the last, where it stands.
	static void keyTable(AppContext& ctx, const core::Uuid& mover, rp::Path& path)
	{
		const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
		if (gui::BeginTable("keys", 8, flags))
		{
			gui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed);
			for (const char* column : {"Frame", "X", "Y", "Z", "Pan", "Tilt", "Roll"})
				gui::TableSetupColumn(column);
			gui::TableHeadersRow();
			for (std::size_t k = 0; k < path.keys.size(); ++k)
			{
				rp::PathKey& key = path.keys[k];
				gui::PushID(int(k));
				gui::TableNextRow();
				gui::TableNextColumn();
				const Selection self = Selection::keyOf(mover, k);
				if (gui::Selectable(std::to_string(k).c_str(), ctx.selection == self))
					ctx.selection = self;
				gui::TableNextColumn();
				gui::SetNextItemWidth(-1.0f);
				std::uint64_t frame = key.frame;
				const std::uint64_t lowest = k == 0 ? 0 : path.keys[k - 1].frame + 1;
				const std::uint64_t highest = k + 1 < path.keys.size() ? path.keys[k + 1].frame - 1 : std::uint64_t(1) << 31;
				if (gui::DragScalar("##frame", ImGuiDataType_U64, &frame, 0.2f, &lowest, &highest, "%llu", ImGuiSliderFlags_AlwaysClamp))
					key.frame = std::size_t(frame);
				for (double* metres : {&key.position.x, &key.position.y, &key.position.z})
				{
					gui::TableNextColumn();
					gui::SetNextItemWidth(-1.0f);
					gui::PushID(metres);
					fields::number("##m", *metres, 0.005, "%.3f");
					gui::PopID();
				}
				for (double* degrees : {&key.aim.panDegrees, &key.aim.tiltDegrees, &key.aim.rollDegrees})
				{
					gui::TableNextColumn();
					gui::SetNextItemWidth(-1.0f);
					gui::PushID(degrees);
					fields::number("##deg", *degrees, 0.25, "%.1f");
					gui::PopID();
				}
				gui::PopID();
			}
			gui::EndTable();
		}
		if (gui::Button("Add key") && !path.keys.empty())
		{
			// Keyed where the last one stands, which is where the path holds its mover after it.
			ctx.apply(setKey(ctx.document.plan, Selection::keyOf(mover, path.keys.size() - 1), path.keys.back().frame + 1));
		}
		if (gui::IsItemHovered())
			gui::SetTooltip("A key one frame after the last, where the last one stands. Delete one with Edit > Delete.");
	}

	static void plan(AppContext& ctx)
	{
		rp::RigPlan& p = ctx.document.plan;
		heading("Timeline");
		fields::count("Frames", p.timeline.frames, 1);
		fields::count("Rate numerator", p.timeline.rate.numerator, 0, 1000000);
		fields::count("Rate denominator", p.timeline.rate.denominator, 1, 1000000);
		if (gui::IsItemHovered())
			gui::SetTooltip("Frames per second as a fraction; a numerator of 0 leaves the rate unspecified");

		heading("Realisation");
		fields::seed("Seed", p.seed);
		fields::number("Intrinsic scale", p.scales.intrinsic, 0.005, 0.0, 1.0, "%.3f");
		gui::Checkbox("Installation follows intrinsic", &p.scales.locked);
		gui::BeginDisabled(p.scales.locked);
		fields::number("Installation scale", p.scales.installation, 0.005, 0.0, 1.0, "%.3f");
		gui::EndDisabled();
		fields::number("Noise scale", p.scales.noise, 0.005, 0.0, 1.0, "%.3f");

		heading("Reference");
		std::string current = "(the first camera)";
		for (const rp::PlacedCamera& c : p.cameras)
		{
			if (p.reference && c.id == *p.reference)
				current = c.name;
		}
		if (gui::BeginCombo("Reference camera", current.c_str()))
		{
			if (gui::Selectable("(the first camera)", !p.reference) && p.reference)
				setReference(p, Selection::nothing());
			for (const rp::PlacedCamera& c : p.cameras)
			{
				gui::PushID(c.id.toString().c_str());
				const bool selected = p.reference && *p.reference == c.id;
				if (gui::Selectable(c.name.c_str(), selected) && !selected)
					setReference(p, Selection::object(Selected::Camera, c.id));
				gui::PopID();
			}
			gui::EndCombo();
		}
	}

	static void room(rp::Room& room)
	{
		fields::metres("Centre", room.centre);
		fields::metres("Size", room.size);
		const std::pair<const char*, rp::RoomSurface*> surfaces[] = {{"Floor", &room.floor}, {"Ceiling", &room.ceiling}, {"North wall", &room.north}, {"South wall", &room.south}, {"East wall", &room.east}, {"West wall", &room.west}};
		for (const auto& [label, surface] : surfaces)
		{
			gui::PushID(label);
			if (gui::CollapsingHeader(label))
			{
				gui::Checkbox("Present", &surface->present);
				gui::BeginDisabled(!surface->present);
				fields::material(surface->material);
				gui::EndDisabled();
			}
			gui::PopID();
		}
	}

	static void mount(AppContext& ctx, rp::Mount& mount)
	{
		name(ctx, Selection::object(Selected::Mount, mount.id), mount.name);
		fields::identity(mount.id);
		if (auto* pole = std::get_if<rp::Pole>(&mount.kind))
		{
			gui::TextDisabled("A pole, standing on the floor");
			fields::metres("Floor", pole->floor);
			fields::number("Height", pole->height, 0.01, 0.01, 100.0, "%.3f m");
			fields::number("Diameter", pole->diameter, 0.001, 0.001, 10.0, "%.3f m");
		}
		else
		{
			gui::TextDisabled("A fixed point, with no geometry of its own");
			fields::metres("Position", std::get<rp::FixedPoint>(mount.kind).position);
		}
		fields::degrees("Yaw", mount.yawDegrees);
		heading("Tolerance");
		fields::millimetres("Position tolerance", mount.tolerance.position);
		fields::degrees("Yaw tolerance", mount.tolerance.yawDegrees);
	}

	static void camera(AppContext& ctx, rp::PlacedCamera& camera)
	{
		rp::RigPlan& p = ctx.document.plan;
		name(ctx, Selection::object(Selected::Camera, camera.id), camera.name);
		fields::identity(camera.id);
		fields::pick("Specification", camera.camera, namesOf(p.specifications.cameras));
		fields::pickMount("Mount", camera.mount, p);
		heading("Placement, in its mount's frame");
		fields::metres("Offset", camera.offset);
		fields::aim(camera.aim);
		heading("Tolerance");
		gui::PushID("tolerance");
		fields::millimetres("Offset tolerance", camera.tolerance.offset);
		fields::degrees("Pan tolerance", camera.tolerance.panDegrees);
		fields::degrees("Tilt tolerance", camera.tolerance.tiltDegrees);
		fields::degrees("Roll tolerance", camera.tolerance.rollDegrees);
		gui::PopID();
		heading("Reference");
		const bool reference = p.reference ? *p.reference == camera.id : !p.cameras.empty() && p.cameras.front().id == camera.id;
		bool chosen = p.reference && *p.reference == camera.id;
		if (gui::Checkbox("The rig's reference camera", &chosen))
			setReference(p, chosen ? Selection::object(Selected::Camera, camera.id) : Selection::nothing());
		if (reference && !chosen)
			gui::TextDisabled("It is, as the plan's first camera");
	}

	static void light(AppContext& ctx, rp::PlacedLight& light)
	{
		rp::RigPlan& p = ctx.document.plan;
		name(ctx, Selection::object(Selected::Light, light.id), light.name);
		fields::identity(light.id);
		fields::pick("Specification", light.light, namesOf(p.specifications.lights));
		fields::pickMount("Mount", light.mount, p);
		heading("Placement, in its mount's frame");
		fields::metres("Offset", light.offset);
		fields::aim(light.aim);
	}

	static void plane(AppContext& ctx, rp::Plane& plane)
	{
		name(ctx, Selection::object(Selected::Plane, plane.id), plane.name);
		fields::identity(plane.id);
		fields::metres("Centre", plane.centre);
		fields::aim(plane.aim);
		fields::metres("Size", plane.size);
		heading("Material");
		fields::material(plane.material);
	}

	static void box(AppContext& ctx, rp::Box& box)
	{
		name(ctx, Selection::object(Selected::Box, box.id), box.name);
		fields::identity(box.id);
		fields::metres("Centre", box.centre);
		fields::metres("Size", box.size);
		fields::degrees("Yaw", box.yawDegrees);
		heading("Material");
		fields::material(box.material);
	}

	static void prop(AppContext& ctx, rp::Prop& prop)
	{
		name(ctx, Selection::object(Selected::Prop, prop.id), prop.name);
		fields::identity(prop.id);
		fields::file("Mesh", prop.mesh, "Choose a mesh", fields::meshFilters());
		gui::Checkbox("A mesh clip", &prop.clip);
		if (gui::IsItemHovered())
			gui::SetTooltip("A numbered run of meshes its Mesh names by a pattern (shot.<frame:04>.obj), played on a loop");
		if (prop.clip)
		{
			fields::count("Clip rate numerator", prop.clipRate.numerator, 0, 1000000);
			fields::count("Clip rate denominator", prop.clipRate.denominator, 1, 1000000);
		}
		fields::choice("Up axis", prop.up);
		fields::number("Metres per unit", prop.unitMetres, 0.001, 1e-6, 1e6, "%.4f");

		bool moves = prop.path.has_value();
		if (gui::Checkbox("Moves along a path", &moves))
		{
			if (moves)
				prop.path = rp::Path{{rp::PathKey{0, prop.position, rp::Aim{prop.yawDegrees, 0.0, 0.0}}}};
			else
			{
				prop.path.reset();
				ctx.selection = Selection::object(Selected::Prop, prop.id); // no key of it to stay selected
			}
		}
		if (prop.path)
		{
			heading("Path");
			keyTable(ctx, prop.id, *prop.path);
		}
		else
		{
			fields::metres("Position", prop.position);
			fields::degrees("Yaw", prop.yawDegrees);
		}
	}

	static void board(AppContext& ctx, rp::BoardMover& board)
	{
		name(ctx, Selection::object(Selected::Board, board.id), board.name);
		fields::identity(board.id);
		heading("Pattern");
		fields::choice("Dictionary", board.pattern.dictionary);
		fields::count("Squares across", board.pattern.squaresX, 2, 100);
		fields::count("Squares down", board.pattern.squaresY, 2, 100);
		fields::number("Marker to square", board.pattern.markerToSquare, 0.005, 0.05, 0.95, "%.3f");
		fields::count("First marker id", board.pattern.firstMarkerId, 0, 100000);
		fields::choice("Layout", board.pattern.layout);
		heading("The printed board");
		gui::InputText("Printed identity", &board.instance.identity);
		fields::millimetres("Square", board.instance.squareLength.value);
		fields::number("Margin", board.margin, 0.001, 0.0, 1.0, "%.3f m");
		fields::count("Pixels a square", board.pixelsPerSquare, 4, 1000);
		fields::number("Backing", board.backing, 0.0005, 0.0001, 0.1, "%.4f m");
		heading("Path");
		keyTable(ctx, board.id, board.path);
	}

	static void sensor(AppContext& ctx, rp::SensorSpecification& sensor)
	{
		name(ctx, Selection::specificationOf(SpecificationKind::Sensor, sensor.name), sensor.name);
		fields::count("Width", sensor.image.width, 1, 65536);
		fields::count("Height", sensor.image.height, 1, 65536);
		fields::micrometres("Pixel pitch", sensor.pixelPitch);
		fields::micrometres("Principal point tolerance", sensor.principalPointTolerance);
		heading("Body, in the camera's frame");
		fields::metres("Size", sensor.body.size, 0.001);
		fields::metres("Optical centre", sensor.body.opticalCentre, 0.001);
		heading("Sensor model");
		rp::SensorModel& model = sensor.sensorModel;
		fields::number("Gain", model.gain, 0.01, 1e-6, 1e6, "%.3f");
		fields::number("Full well", model.fullWellElectrons, 10.0, 1.0, 1e9, "%.0f e-");
		fields::number("Read noise", model.readNoiseElectrons, 0.05, 0.0, 1e6, "%.2f e-");
		fields::count("ADC bits", model.adcBits, 1, 16);
		fields::choice("Channels", model.channels);
		fields::choice("Format", model.output.format);
		fields::count("Bits", model.output.bits, 8, 16);
		fields::choice("Curve", model.output.curve);
		bool quality = model.output.quality.has_value();
		if (gui::Checkbox("Quality", &quality))
		{
			model.output.quality = quality ? std::optional<std::uint8_t>(90) : std::nullopt;
		}
		if (model.output.quality)
		{
			std::uint32_t q = *model.output.quality;
			gui::SameLine();
			fields::count("##quality", q, 1, 100);
			model.output.quality = std::uint8_t(q);
		}
		for (const std::string& problem : rp::sensorModelProblems(model))
			gui::TextColored(ImVec4(0.9f, 0.7f, 0.25f, 1.0f), "%s", problem.c_str());
	}

	static void lens(AppContext& ctx, rp::LensSpecification& lens)
	{
		name(ctx, Selection::specificationOf(SpecificationKind::Lens, lens.name), lens.name);
		fields::millimetres("Focal length", lens.focalLength);
		fields::percent("Focal length tolerance", lens.focalLengthTolerance, 0.99);
		heading("Distortion");
		fields::distortion(lens.distortion);
		fields::percent("Distortion tolerance", lens.distortionTolerance);
	}

	static void cameraSpecification(AppContext& ctx, rp::CameraSpecification& spec)
	{
		rp::Specifications& s = ctx.document.plan.specifications;
		name(ctx, Selection::specificationOf(SpecificationKind::Camera, spec.name), spec.name);
		fields::pick("Sensor", spec.sensor, namesOf(s.sensors));
		fields::pick("Lens", spec.lens, namesOf(s.lenses));
		// What the pair makes, as every camera of it is drawn and captured nominally.
		const rp::SensorSpecification* sensor = rp::findSensor(s, spec.sensor);
		const rp::LensSpecification* lens = rp::findLens(s, spec.lens);
		if (sensor && lens)
		{
			const camera::ModelResult model = rp::nominalModel(*sensor, *lens);
			if (model.model)
				gui::TextDisabled("Nominal model: %s", model.model->toString().c_str());
			for (const camera::ModelDiagnostic& d : model.diagnostics)
				gui::TextColored(ImVec4(0.9f, 0.7f, 0.25f, 1.0f), "%s", d.detail.c_str());
		}
	}

	static void lightSpecification(AppContext& ctx, rp::LightSpecification& spec)
	{
		name(ctx, Selection::specificationOf(SpecificationKind::Light, spec.name), spec.name);
		fields::choice("Kind", spec.kind);
		fields::number("Intensity", spec.intensity, 0.01, 0.0, 1e6, "%.3f");
		fields::colour("Colour", spec.colour);
		if (spec.kind == rp::LightKind::Spot)
		{
			fields::number("Inner cone", spec.innerConeDegrees, 0.25, 0.0, 180.0, "%.1f°");
			fields::number("Outer cone", spec.outerConeDegrees, 0.25, 0.0, 180.0, "%.1f°");
		}
	}

	// The editor `selection` names, or a word that it has none.
	static void edit(AppContext& ctx)
	{
		rp::RigPlan& p = ctx.document.plan;
		const Selection selection = ctx.selection;
		switch (selection.kind)
		{
			case Selected::Nothing:
				gui::TextDisabled("Select something in the Outliner.");
				return;
			case Selected::Plan:
				plan(ctx);
				return;
			case Selected::Room:
				if (p.room)
					room(*p.room);
				return;
			case Selected::Mount:
				if (rp::Mount* m = byId(p.mounts, selection.id))
					mount(ctx, *m);
				return;
			case Selected::Camera:
				if (rp::PlacedCamera* c = byId(p.cameras, selection.id))
					camera(ctx, *c);
				return;
			case Selected::Light:
				if (rp::PlacedLight* l = byId(p.lights, selection.id))
					light(ctx, *l);
				return;
			case Selected::Plane:
				if (rp::Plane* pl = byId(p.planes, selection.id))
					plane(ctx, *pl);
				return;
			case Selected::Box:
				if (rp::Box* b = byId(p.boxes, selection.id))
					box(ctx, *b);
				return;
			case Selected::Prop:
			case Selected::Key:
				// A key is edited in its mover's table, with its row marked.
				if (rp::Prop* pr = byId(p.props, selection.id))
				{
					prop(ctx, *pr);
					return;
				}
				[[fallthrough]];
			case Selected::Board:
				if (rp::BoardMover* b = byId(p.boards, selection.id))
					board(ctx, *b);
				return;
			case Selected::Specification:
				switch (selection.specification)
				{
					case SpecificationKind::Sensor:
						if (rp::SensorSpecification* s = byName(p.specifications.sensors, selection.name))
							sensor(ctx, *s);
						return;
					case SpecificationKind::Lens:
						if (rp::LensSpecification* l = byName(p.specifications.lenses, selection.name))
							lens(ctx, *l);
						return;
					case SpecificationKind::Camera:
						if (rp::CameraSpecification* c = byName(p.specifications.cameras, selection.name))
							cameraSpecification(ctx, *c);
						return;
					case SpecificationKind::Light:
						if (rp::LightSpecification* l = byName(p.specifications.lights, selection.name))
							lightSpecification(ctx, *l);
						return;
				}
				return;
		}
	}

	void InspectorPane::draw(AppContext& ctx)
	{
		if (gui::Begin("Inspector"))
		{
			gui::PushItemWidth(gui::GetContentRegionAvail().x * 0.6f);
			edit(ctx);
			gui::PopItemWidth();
		}
		gui::End();
	}
} // namespace rigplan
