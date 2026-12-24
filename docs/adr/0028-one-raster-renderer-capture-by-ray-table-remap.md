# One raster renderer; a capture render is a remap through lain's own camera model

---
Status: accepted (designed 2026-10-21, Milestone 15; its Decision and Consequences rewritten 2026-12-24 as
the library stands). How it came to that, with the dates and measurements, is in WORK.md: Milestone 15's
slices 3, 4, 8 and 9, and its `lain::render` sections from 2026-12-05 to 2026-12-22.
---

Milestone 15's rig design app needs two kinds of image. The **viewport** is the designer's own
view of a rig plan: interactive, a pinhole, a preview. A **capture render** is what one placed
camera records, and it becomes a synthetic capture's pixels, scored against that capture's ground
truth. A capture render must therefore project through the realised lain camera model exactly as
calibration and registration do, all six distortion models included. GPU rasterisation cannot do
that directly, because a triangle's edges are straight and distortion bends them.

## Decision

**One GPU raster renderer, `lain::render` over archimedes, draws both views. The viewport is rasterised
directly. A capture render rasterises the same scene into an intermediate image and remaps it through a ray
table that lain's own `unproject` builds on the CPU. The camera model is never ported to a shader.**

- **The viewport is a preview**, through the user's own undistorted pinhole. It draws the rig plan as
  planned, with nominal poses and nominal models, so what an edit changes is what is drawn, and a plan with
  a problem still draws. A room is drawn as a dollhouse, each surface the eye is outside of left out.
  Nothing it draws is written into a capture. Distortion belongs only to a camera's view: that was the repo
  owner's observation, and it is what makes one renderer enough.
- **Looking through a camera** is a capture render on the frame loop, through its nominal or realised model
  scaled to a step (1/1 to 1/8) that fits its pane, made only when what it shows changes. It waits for the
  device there rather than on a thread of its own, because a waited submission holds archimedes' queue
  lock, which the window's submit also takes.
- **A picture through a ray table** has three steps:
  1. **The ray table**, on the CPU: `unproject` at every pixel corner. A sub-sample's direction is its
     pixel's four corner directions blended, since a direction per sub-sample would be 16 times larger at 4
     rays a side (6.4 GB at 8K). The blend is the one approximation of the model a capture makes. The table
     measures it, projecting each pixel centre's blended ray back through the model, and is refused past a
     tolerance.
  2. **The intermediate image**: the same scene with the same shading, rasterised onto pinhole faces at the
     camera's optical centre. It is the front face alone or the cube's front and four sides, whichever takes
     fewer texels. There is no back face, since every camera model sees only Z > 0. Each face is cut into
     tiles of at most 4096 texels a side.
  3. **The remap**, in compute: each pixel sums the intermediate image along s × s rays (s is the target's
     `samples`, 4 by default), and a last pass divides by s × s. That integrates the pixel's footprint, as
     `lain/camera/testing/texturedscene.h` does on the CPU.
- **The intermediate image is finer than the camera**: a step of one camera pixel, in any direction, spans
  at least 2 of its texels. That is the least singular value of the pixel-to-face Jacobian, taken per pixel.
  The cube's faces share one focal length, so neither the density nor a texture's mip level steps at a seam.
- **The remap does not bias the ground truth** for what is texture. A scene point still lands at
  `project(X)` under the realised model, and what the remap costs is a small low-pass on pixel values. This
  is measured, not argued: a board rendered through all six models, ahead and toward a corner, is detected
  with a mean corner error of 0.068 to 0.086 px, where the CPU renderer of the camera tests gives 0.067 to
  0.099. The rays a pixel decide it: one aliases, and four a side reach that baseline. A silhouette is
  another matter (*Consequences*).
- **Shading is written once, in GLSL**, for both views.
- **CI renders on archimedes' CPU device**: SwiftShader (Apache-2.0), a CPU implementation of Vulkan 1.3
  that archimedes stages beside every runnable target and loads directly, through
  `VK_LUNARG_direct_driver_loading`, so no environment or registry is involved. It runs the same SPIR-V on
  Linux, Windows and macOS with nothing installed. Without it nothing that writes a capture could be tested,
  because CI has no GPU.
- **Captures are reproducible on one device, not byte-identical across devices.** Camera geometry already
  lives with this, because OpenCV's SIFT finds different features on macOS and Windows from the same pixels.
  Tests over captures assert against ground truth with tolerances, never against pixel bytes. The sensor
  model's noise is outside this caveat: it is applied in C++ after readback
  ([ADR-0029](0029-rig-plans-are-nominal-captures-are-seeded-realisations.md)).
- **`lain::render` knows nothing about rig plans.** It draws a scene of meshes, materials and lights; a rig
  plan's realisation at one frame is turned into one elsewhere.
- **`texturedscene.h` stays test code**, so the camera tests need no GPU. The procedural texture it shares
  with a rig plan's surfaces is `lain::image`'s.

## Considered options

- **A CPU ray-caster for captures, with a GPU raster viewport.** This was the first
  recommendation: exact rays, deterministic, CI-testable with no driver. Refused for duplication:
  the shading would be written twice, in C++ and GLSL, and the two would drift. It would also be
  slow at the large-rig target (100 cameras × 40 frames at 8K is hours on a CPU).
- **A GPU compute ray-tracer for captures.** Exact rays and fast, but it needs a BVH on the GPU
  plus a second visibility path beside the raster one, and still shades twice.
- **Porting the camera models to GLSL.** Refused by ADR-0016's one implementation of projection: a
  second copy is a second answer to where a point lands.
- **A CPU backend inside archimedes.** That would be a software rasteriser plus a SPIR-V
  interpreter, which is what lavapipe and SwiftShader already are. *(Resolved 2026-10-22 in
  archimedes' own planning pass, its ADR-0001: archimedes stages SwiftShader as a CPU device and
  keeps one compile-time Vulkan backend.)*

## Consequences

- **The library's shape** *(decided with the repo owner)*. It is, in their words, *"a generic re-usable
  renderer for rendering meshes"*: a `Renderer` draws a `Scene` (`Instance`, `Material`, `Light`), seen by a
  `Camera`, into a `Target`, with a `Draw` (a list of `Mark`s) over it, and answers with a `Result`.
  - **One verb, one answer.** `render(cmd, target, scene, camera, draw)` records into a host's frame. It
    does not wait for a ray table being built on the pool, but answers `Building`; it does wait for the device
    to take in a mesh or texture it has not seen. `render(target, scene, camera, draw)` submits, waits, and is
    done when it returns, so it is never `Building`. Otherwise either answers `Drawn`, or `Refused` with the
    first reason found. A host learns that a camera cannot be drawn by drawing through it, as rigplan's
    capture does with an empty scene before it writes anything.
  - **A camera is a `camera::CameraModel`**, a pose and two depths, by value. `CameraModel::pinhole(image,
    fov)` is the undistorted one a viewport or a cube face looks through. Two models are one when their
    parameters are equal, however often a host makes it again.
  - **The renderer chooses the path.** A distorted camera is drawn through a ray table, and so is any camera
    into a `Light` target of several samples a pixel, as a capture's is. Every other is rasterised directly.
    How finely the table and the intermediate image are made is the renderer's own; a host sets the rays a
    pixel.
  - **What costs is said by the types.** Meshes and textures are `shared_ptr<const>`, checked and copied to
    the device once and kept while anything holds the pointer. Everything else is a value written on every
    render, whether or not it changed.
  - **A `Target` is a handle** whose copies share one picture, its kind (light, distance or display) and
    samples fixed when it is made. It takes the size of the camera drawn into it. A pane keeps one, however
    many frames are in flight.
  - **One render's own data lives as long as its command buffer**, which retains what is recorded into it. So
    a render's frame constants, instances and descriptor sets are made, recorded and dropped. What is large
    is the renderer's scratch: the distances that hide marks, the intermediate image and the sums. Each
    render clears what it uses of it on the device, so two renders in one command buffer keep apart.
  - **Refused, with a plain reason:** a `Draw`, or a `Distance` target, through a distorted camera (not
    built); a `Draw` into a `Distance` target, since a mark is not a surface; and a model whose ray table is
    past its tolerance, which is refused rather than refined.
  - **Its insides are classes that own their state**: no pImpl is handed around, no friend is granted, and no
    public header names a `detail::` type.
- **A renderer keeps one ray table**, that of the model it drew through last, or that model's refusal.
  Another model lets it go. So two distorted cameras drawn by turns into a host's frames want a renderer
  each: on one, neither may ever be ready. Where the renderer submits and waits, the old table is off the
  device before the next is copied there, unless another thread submits just then. A host's own command
  buffer holds the table it drew through until it is begun again, so there the two can be on the device
  together.
- **A capture streams camera by camera**, each camera's frames one after another. A device then holds one
  camera's ray table, tile and sums, whatever the size of the rig. Its meshes and textures are copied once
  for the whole capture, and each frame costs only the values that place and light them.
- **A picture through a ray table is recorded into one command buffer**, and costs a raster pass a tile and
  a compute pass a tile and band. The scene's shaders read a tile's frame constants from a storage buffer, by
  an index that is pushed, so nothing a tile reads is rewritten before it is drawn.
- **Such a picture keeps to the limits every Vulkan device guarantees**, so it is tiled and banded the same
  way everywhere and only rasterisation differs. A tile is at most 4096 a side, 256 MiB of RGBA32F; no host
  sets it. Tiles of 8192 would take 1 GiB, and measured 4 to 5% faster at 3840 × 2160 and 5120 × 2880 on
  Metal and no faster on the CPU device. A band of the ray table is at most 2^27 bytes. Filtering RGBA32F is
  not guaranteed, so the remap blends its four texels by hand.
- **A table's tolerance follows its picture.** The interpolation error is measured in pixels, so it grows as
  a picture shrinks: three of the six strongly distorted test cameras, at most 0.0024 px at 640 wide, reach
  0.011 to 0.019 at 80 wide, the camera view's coarsest step. So the tolerance is 0.01 px for a picture 640
  wide or more, and in proportion looser for a narrower one: the same angle. A capture by a camera narrower
  than 640 is held to that too.
- **A silhouette is placed to half a texel.** The intermediate image takes one sample a texel, so a geometric
  edge lands within ±0.5 texel, a quarter of a camera pixel. At a square's edges the coverage differs from the
  exact area by up to 0.34. A board on a sheet is texture and does not feel it. MSAA there is deferred with a
  trigger (WORK.md's Outstanding index).
- **Distance is a kind of target, not a depth buffer read back**, since archimedes discards a pass's depth
  attachment. Each texel is the distance from the camera along its centre's ray, not z, or `kNoSurface`
  (+infinity) where nothing is drawn. It is one sample, since a resolve would average two surfaces' distances
  at an edge. Its error is the rasteriser's: a vertex is placed to 1/256 of a texel on both devices (Vulkan
  promises only 1/16), which turns the drawn surface off the true one, and a distance moves by up to half
  that angle times the surface's slope to the ray. The visibility map reads how far a camera sees from
  `rigplan::DistanceCube`: the faces of a cube at its optical centre that its image reaches, each drawn
  through an undistorted camera, and read at the nearest texel, never blended.
- **An overlay is drawn by one rule** *(decided with the repo owner)*. A `Draw` holds lines, triangles and
  grids for whoever is looking, which a capture never records. They are drawn in the order they were added, a
  later one over an earlier, each hidden by the scene or always on top.
  - **The device does not depth test them.** A 1 px line on a surface seen obliquely would lose up to half of
    its multisampled coverage to that surface on Metal, and three quarters on the CPU device, whatever a
    constant depth pull does. So when there are marks the scene's distances are drawn first, and each mark
    compares its own distance from the eye with the scene's at its pixel.
  - **The comparison has a slack**: 1e-3 of the scene's distance, and for a line one pixel's worth of the
    scene's slope there as well, since a line's point lies up to half a pixel each way from the centre of the
    pixel it is compared at. The slope is read from the pixel's neighbours, the smaller step each way, so a
    silhouette beside it does not count. A triangle's or a grid's point is on the pixel's own centre ray, and
    is given no slope. The price is a line's: a little behind a surface seen nearly edge on, within a pixel's
    worth of how fast its distance changes there, it shows through.
  - **A line is a screen-aligned quad**, its width in pixels, anti-aliased, with round ends, cut at the near
    plane. Neither SwiftShader nor MoltenVK has `wideLines`. It compares the segment's point nearest the pixel
    on screen, worked out from its ends rather than interpolated across a quad that reaches past them.
  - **A grid is a quad on its plane**, whose point at a pixel is where that pixel's centre ray meets the
    plane, as the scene's distance is where the same ray meets a surface. So a surface
    on its plane hides none of it, and one 5 cm in front hides all of it.
  - Interactive handles are not the renderer's: a host draws them with ImGuizmo, does its own picking, and
    decides what shapes to draw.
- **The CPU device differs from hardware in two ways the shaders allow for.**
  - Its filtered sampling of 8-bit texels is about 1e-4 short of exact, so a material with no texture ignores
    what it samples rather than multiplying by a white one.
  - It draws a triangle's depth wrong when a vertex lies almost in the camera's plane, where a camera flush
    on a wall puts that wall's corners. So the vertex shader moves such a vertex a few millimetres along the
    camera's axis first (`offPlane`).
- **The CPU device runs its own worker pool**, beside lain's one process pool (ADR-0024). `lain::app` gives it
  every logical core and leaves the pool its own workers: during a capture the pool is idle while the device
  renders, so holding cores back only slows the bottleneck. What the two share at once elsewhere is
  oversubscribed, which costs time and never a result, and only on a machine with no GPU. `--device gpu|cpu`
  chooses the kind of device.
- Shadows, area lights and physically based materials arrive as shader work in one place, for both views.
