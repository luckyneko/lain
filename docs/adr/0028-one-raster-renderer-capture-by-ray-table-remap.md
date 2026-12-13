# One raster renderer; a capture render is a remap through lain's own camera model

---
Status: accepted (designed 2026-10-21, Milestone 15). Amended 2026-10-22: CI renders on archimedes'
CPU device (SwiftShader), not lavapipe. Amended 2026-10-24: the renderer is built (slice 3), lain's
pin carries the CPU device, and what running on it found is under *Consequences*. Amended 2026-10-24
again, planning slice 4: the ray table is a pixel-corner lattice, the intermediate image is chosen by
texel count, a capture keeps to Vulkan's guaranteed limits, and the 0.07 px target was a pinhole's.
Amended 2026-12-05 and 2026-12-07: `lain::render`'s interface is a few classes over plain values, with
no device copy a host keeps in step (*Consequences*, "The library's shape").
---

Milestone 15's rig design app needs two kinds of image. The **viewport** is the designer's own
view of a rig plan: interactive, a pinhole, a preview. A **capture render** is what one placed
camera records, and it becomes a synthetic capture's pixels, scored against that capture's ground
truth. A capture render must therefore project through the realised lain camera model exactly as
calibration and registration do, all six distortion models included. GPU rasterisation cannot do
that directly, because a triangle's edges are straight and distortion bends them.

## Decision

**One GPU raster renderer, `lain::render` over archimedes, serves both views. A capture render
rasterises the scene into an intermediate image and then remaps it through a ray table that lain's
own `unproject` builds on the CPU. The camera model is never ported to a shader.**

- **The viewport** rasterises through the user's pinhole, with no distortion, ever. It is a
  preview, and nothing it draws is written into a capture. Distortion belongs only to a camera's
  view; that was the repo owner's observation, and it is what makes one renderer enough.
  *(Amended 2026-10-28, planning M15 slice 8, decided with the repo owner: the viewport draws the rig
  plan **as planned**, meaning nominal poses, nominal models and frustums through those models, so
  that what the gizmo edits is what is drawn. A realisation is seen by looking through a camera
  (slice 9), the one view that already chooses between nominal and realised. A plan with a problem
  still draws: the viewport builds its scene from each object's own planned pose rather than through
  `realise()`, which refuses the whole plan on any problem.)* *(Amended 2026-10-28, building slice 8f:
  a room is drawn as a dollhouse, each of its surfaces the eye is outside of left out, since the
  renderer lights both faces of a surface and a room framed whole from outside otherwise hides the rig.
  A capture never cuts one: the cutaway is the Viewport's alone.)* *(Amended 2026-10-30, planning
  slice 9, decided with the repo owner: looking through a camera is a capture render on the frame
  loop, through the camera's model scaled to a resolution step (1/1 to 1/8) that fits its pane, made
  only when what it shows changes. It shows the sensor's gain and output curve without noise. A
  capture's waits hold archimedes' queue lock, which the window's submit also takes, so a thread of
  its own would not stop it holding up the window; it is measured, with a trigger to move it.)*
- **A capture render** has three steps:
  1. Rasterise the same scene, with the same shading, into an intermediate image that covers the
     camera's field of view: a wide pinhole for ordinary lenses, a cubemap past 180°.
     *(Amended 2026-10-24: no lain model reaches 180°, since every one needs Z > 0, but a pinhole's
     tan φ makes one face wasteful long before. So the intermediate image is the front face alone or
     the cube's faces, front and four sides, whichever takes fewer texels at the density below. Each
     face is cut into tiles of at most 4096 a side.)* *(Amended 2026-12-05: a host may ask for larger
     tiles, never larger than its device draws; see the limits below.)*
  2. Build a **ray table** on the CPU: lain's `unproject` gives a direction for each output pixel's
     sub-samples. *(Amended 2026-10-24, decided with the repo owner: for every pixel CORNER, and a
     sub-sample's direction is its pixel's four corner directions blended. A direction per sub-sample
     is 16× larger at s = 4 (6.4 GB at 8K), and M9's `distortedView` already interpolates on an 8 px
     grid. The blend is the one approximation of the model a capture makes. The table measures it,
     projecting each pixel centre's blended ray back through the model, and refuses a table past a
     tolerance (0.01 px by default). Measured on strongly distorted cameras of all six models at
     640×480: 2.5e-4 to 2.4e-3 px.)*
  3. A compute pass samples the intermediate image along each ray and averages s × s rays per pixel,
     which integrates the pixel's footprint as `lain/camera/testing/texturedscene.h` does on the CPU.
- **The remap does not bias the ground truth.** A scene point still lands at `project(X)` under
  the realised model. What the remap costs is a small low-pass on pixel values, kept below the
  sensor's resolution by making the intermediate image finer than the camera's angular resolution.
  This is measured, not argued: board corners rendered through every distortion model are
  detected and compared with lain's projection of the truth. M9's CPU renderer reaches about
  0.07 px on that test, which sets the target. *(Corrected 2026-10-24: that 0.068 px was measured
  through a pinhole only, by an OpenCV warp of the board (`test_charuco.cpp`'s angled scene), and no
  test detected a board through the other five models. M15 slice 4 measures each model's own CPU
  baseline with `texturedscene.h` and judges both renderers against the truth, since the two
  average light differently: the CPU in 8-bit sRGB codes, the GPU in linear light.)* *(Measured
  2026-10-24, M15 sub-slice 4c: through all six models, with the board ahead and toward a corner, the
  capture's mean corner error is 0.068 to 0.086 px and the CPU baseline's 0.067 to 0.099, on Metal and
  on the CPU device alike. M9's own pinhole scene through the capture pass gives 0.067 px against
  M9's 0.068. The claim holds. The rays a pixel decide the result, one ray aliasing and four reaching
  the baseline; at four the oversampling barely matters for a board, which is texture.)*
- **"Finer than the camera's angular resolution" is a stated rule** *(added 2026-10-24)*: every step
  of one camera pixel, in any direction, spans at least m texels of the intermediate image (m = 2 by
  default). That is the least singular value of the pixel-to-face Jacobian, taken per pixel. The
  cube's faces share one focal length, so neither the density nor a texture's mip level steps at a
  seam.
- **Shading is written once, in GLSL**, for both views.
- **CI renders on archimedes' CPU device**: SwiftShader (Apache-2.0), a CPU implementation of
  Vulkan 1.3 that archimedes stages beside every runnable target and loads directly, through
  `VK_LUNARG_direct_driver_loading`, so no environment or registry is involved (archimedes PRs #1
  and #2). Without it, nothing that writes a capture could be tested, because CI has no GPU.
  *(Amended 2026-10-22. This said lavapipe, Mesa's software driver, installed on one Linux leg with
  `apt`. archimedes' device covers Linux, Windows and macOS with no install step and runs the same
  SPIR-V, so every CI leg can render. Verified against the PRs' head on macOS: lain builds
  unchanged, the default ranking still picks the hardware GPU, and with the hardware driver hidden
  `lain::app`'s headless path picks SwiftShader and reads a float texture back exactly.)*
- **Captures are reproducible on one device, not byte-identical across devices.** M9 already lives
  with this, because OpenCV's SIFT finds different features on macOS and Windows from the same
  pixels. Tests over captures assert against ground truth with tolerances, never against pixel
  bytes. The sensor model's noise is outside this caveat: it is applied in C++ after readback
  ([ADR-0029](0029-rig-plans-are-nominal-captures-are-seeded-realisations.md)).
- **`lain::render` knows nothing about rig plans.** It draws a render scene of meshes, materials
  and lights; a rig plan's realisation at one frame is turned into one. flowview could use the same
  renderer for a 3D preview.
- **`texturedscene.h` stays test code**, so the M9 camera tests remain GPU-free. It gives up its
  procedural texture to the library, so that texture has one implementation.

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

- A capture render costs one raster pass, or six for a cubemap, plus one compute pass per camera
  frame. A camera is rendered at a time and read back, so GPU memory is bounded by the largest
  camera, whatever the rig's size.
  - *Amended 2026-10-25 (M15 slice 5d), on what that order costs.* One camera at a time means one ray
    table on the device at a time. Each holds a tile texture of up to 4096² RGBA32F (256 MB), so
    keeping every camera's table resident would grow GPU memory with the rig. *(Amended 2026-12-05:
    still, by default; a host that asks for larger tiles grows it with the side's square, to 1 GiB at
    8192.)* So a capture streams
    **camera by camera**, and each frame's scene reaches the device once per camera.
    - `Renderer::update(GpuScene&, Scene)` makes that cheap *(since 2026-12-07 the renderer does it
      itself, for every scene it draws: "The library's shape")*. A mesh or texture the next scene
      names by the same `shared_ptr` keeps its device copy. Everything else (materials, instances,
      lights, descriptor sets) is rewritten, under a new serial, so a viewport rebuilds its sets as for
      a new upload.
    - `rigplan::scene` builds every mesh a plan's own geometry makes once, in `SceneAssets`, so a frame
      costs only what moved.
    - Decided with the repo owner, over re-uploading every scene whole and measuring first, and over
      every table resident.
- Shadows, area lights and physically based materials arrive as shader work in one place, for
  both views.
- **The CPU device runs its own worker pool**, beside lain's one process pool (ADR-0024). Measured
  on 14 logical cores: SwiftShader adds 15 threads beside lain's 13 workers when uncapped, and 3
  with a cap of 2. `lain::app` passes archimedes' `RuntimeConfig::cpuDeviceThreads` when it sets
  up Vulkan, after `--threads` is parsed; how the cores are split is M15's decision.
  - *Measured 2026-10-26 (M15 slice 5e), 1080p, 30 camera-frames, 14 logical cores (10 performance):*
    on the CPU device a capture takes about 260 ms a camera-frame, and the pool's recording and
    encoding hide entirely behind it, so the pool is idle for most of a capture. The device's own
    threads: 4 took 10.6 s, 7 (the half 3d chose) 8.0 s, 10 took 6.2 s, 14 took 6.3 s. On Metal a
    capture takes about 7 ms and encoding is the bottleneck instead. So giving the CPU device more
    of the cores during a capture would save about a fifth; the split is unchanged, for the repo
    owner to decide. *(Decided 2026-10-29: the CPU device gets every logical core. The pool is idle
    while the device renders, so half only made the bottleneck smaller; what the two share at once
    elsewhere, a gui baking while the CPU device draws, is oversubscribed, which costs time and never
    a result, and only on a machine with no GPU. CI's render of the example rig plan then took 81.9 s on
    macOS against 223 to 229 s before, its 3-core runner having given the device a single thread; on
    Linux and Windows it landed inside the runners' own spread at half the cores.)*
- **A capture keeps to Vulkan's guaranteed limits** *(added 2026-10-24, decided with the repo owner)*.
  archimedes exposes no device limits, so a tile is at most 4096 a side and a band of the ray table
  at most 2^27 bytes. A capture is then tiled and banded the same way on every device, and only
  rasterisation differs. archimedes' `Sampled` finish orders only the fragment stage, so a capture
  renders a tile with `CopySrc`, transitions it to `General`, and reads it in compute with
  `imageLoad`, blending bilinearly by hand, since linear filtering of RGBA32F is not guaranteed. Both
  archimedes changes, limit queries and a compute-visible `Sampled` finish, are deferred with a
  trigger in WORK.md's Outstanding index. *(Found building it, 2026-10-24: that chain in one command
  buffer did not order the remap's reads after the drawing on MoltenVK or SwiftShader, so a capture
  draws each tile and remaps it in two waited submissions.)* *(Amended 2026-12-05: archimedes'
  `Sampled` finish now names the shader stages that read it. A capture finishes its tile's target for
  compute and reads it as a sampled image with `texelFetch`, still blending by hand, and draws and
  remaps each tile in one waited submission. On Metal the race was archimedes' and MoltenVK's both:
  the next drawing did not wait for the remap's reads, and MoltenVK 1.4.1 drops a dependency chained
  through a stage no command used. On the CPU device it no longer reproduces.)* *(Amended 2026-12-05,
  the limit queries built: archimedes reports `DeviceLimits`, and `Renderer::maxTileSide` is the largest tile the
  device draws, the least of its largest texture, framebuffer and viewport sides. `Renderer::upload`
  refuses a table with a larger tile, and a host that asks for larger tiles takes the lesser of the
  two. The default stays 4096, decided by the repo owner: a capture is tiled the same way on every
  device, and a table's tile texture stays at 256 MiB rather than the 1 GiB of 8192 a side. Larger
  tiles measured little. A tile cost 0.3 to 0.4 ms on Metal, so a 3840 x 2160 or 5120 x 2880 capture
  in 2 tiles rather than 6 was 4 to 5% faster at its fastest; nothing was measurable on the CPU
  device, and the 1280 x 720 cameras in use are one tile either way. The band stays at 2^27 bytes,
  since a wider one measured no faster. WORK.md, *Capture tiles bounded by the device*.)*
  *(Amended 2026-12-09: a capture is one submission, every tile in one command buffer. A tile's frame
  constants are one entry of a storage buffer that the scene's shaders index by a push constant, which
  archimedes gained for it, so the scene's descriptor sets are the same for every tile and nothing a
  tile reads is rewritten before it is drawn. A tile's remap adds its rays' blends into a buffer of
  sums a band, and once every tile has added its share a resolve pass draws each pixel's sum over
  s × s into the target, as light or for display. The intermediate image and the sums are the
  target's, so two captures recorded into one command buffer keep apart. WORK.md, *`lain::render`:
  one camera, one target, one verb*.)* *(Amended 2026-12-10: the renderer builds a model's ray table
  itself, so it lowers a host's tile side to what its device draws rather than refusing a table built
  with a larger one, and `Renderer::maxTileSide` went. WORK.md, *The ray table built by the renderer*.)*
- **A silhouette is placed to half a texel** *(measured 2026-10-24)*. The face pass takes one sample
  a texel, so a geometric edge lands within ±0.5 texel, a quarter of a camera pixel at m = 2; at a
  square's edges the coverage differs from the exact area by up to 0.34. The claim that the remap
  biases no ground truth holds for texture features, a board on a sheet among them, and not for
  silhouettes. MSAA in the face pass is deferred with a trigger.
- **archimedes' renderer shapes three choices.** Its depth attachment is discarded after a pass,
  so a camera's depth for the visibility map is rendered as distance into an R32F colour target.
  *(Amended 2026-10-30, planning slice 9: distance along the ray, not z, into a single-sample target,
  since a resolve would average two surfaces' distances at an edge; over five fixed-size cube faces
  per camera, since a ray table's faces are sized for a capture.)* *(Built 2026-11-02, M15 sub-slice
  9f, as `Renderer::renderDistance`, since 2026-12-05 `render(scene, view, Shading::Distance)`:
  render()'s pinhole and depth test, each texel the distance from the view's centre along its
  centre's ray, read back as a `Gray32F` that states no colour space, and
  `kNoSurface` (+infinity, which both devices clear to exactly) where nothing is drawn. Its error is
  the rasteriser's: a vertex placed to 1/256 of a texel turns the drawn surface off the true one, so a
  distance moves by up to half that angle times the surface's slope to the ray; measured, 0.53 of that
  bound on both devices. Vulkan only promises 1/16. A free `onFace` says where a direction lands on a
  face drawn as a View turned by `cameraFromFace`, and a ray table's own `onFace` delegates to it.
  Since 2026-12-07 a camera's faces are a `DistanceCube`: `view(face, pose)` to draw one, `set` what
  was drawn, and `distance(d)` the nearest texel along a direction. The face arithmetic both shared
  is private to the library. Since 2026-12-08 the cube is `rigplan::DistanceCube`, which draws a face
  through `pinhole(face, pose)`, and the face arithmetic is `camera::CubeFace`'s. Since 2026-12-09 a
  distance render is a pinhole `Camera` drawn into a `Target` of kind `Distance`, and the cube's
  `camera(face, pose, depth)` is that face's camera.)*
  *(Built 2026-11-02, M15 sub-slice 9g: of the five faces, a camera draws only those its image
  reaches, so a narrow lens draws one. A cell's distance is read at the nearest texel, never blended.)*
  It has no cube or array-layer texture, so an intermediate image past 180° is six 2D textures in
  a descriptor array. Neither SwiftShader nor MoltenVK has `wideLines`, so overlay lines were 1 px
  until an overlay's strokes became quads (2026-12-08, below).
- **The library's shape** *(amended 2026-12-05, 2026-12-07, 2026-12-08 and 2026-12-09, decided with the
  repo owner)*.
  `lain::render` was built as aggregates a caller filled field by field, a scene naming its meshes,
  textures and materials by index into lists of its own, and a renderer that took them all and
  returned `Result` structs. It read as a script, each consumer repeated the same arithmetic (a face's
  view, a pixel's ray, an upload-else-update), and the capture's ray table showed its faces and tiles
  to anyone. It is now a few classes over plain values, in archimedes' style:
  - **What it draws is values, built and then drawn.** A `Scene` is a plain struct of `Instance`s and
    `Light`s, with an ambient light and a background; an instance holds its mesh (`shared_ptr<const>`),
    its placement and its `Material`s by value, so no scene can name a mesh it lacks. A host builds a
    new scene whenever what it shows changes (each frame of a capture, each edit), never editing one it
    drew, and a renderer tells what changed by comparing it with the few it drew last. `Instance`, `Material`,
    `Light`, `DepthRange`, `CaptureSettings` and `RenderResult` are plain structs read together in
    `types.h`, as archimedes' are in `acmTypes.h`: fields, defaults and `==`, with a constructor only
    where a brace list would trip clang's `-Wmissing-field-initializers` (`Material`'s, `Light`'s). A
    spot is a `Light` with a `cone`. `Scene::problems`, `Camera::problems` and `Overlay::problems` say
    what cannot be drawn.
    *(2026-12-07's `Instance` was a class with `hit` and `place`, a scene could be edited by index, and
    a light had a `Kind` and factories: the repo owner found a class among structs the odd one out, and
    a scene that was neither a value nor a handle.)*
  - **What is not drawing lives with what it is about.** A ray is `math::Ray3d`; where a ray meets a
    placed mesh, `mesh::hit`; the faces of a cube about a camera, `camera::CubeFace`
    (`cameraFromFace`, `cubeFaceOf`, `inFace`); a texture in the form the device keeps it,
    `image::convert(image, format, space)`. A camera's visibility faces are a `rigplan::DistanceCube`,
    read by direction, since the visibility map alone reads them.
  - **One camera, one target, one verb** *(2026-12-09)*. A `Camera` is a pose, a depth range and a
    lens, which is a `Pinhole` or a `ModelLens` (`std::variant`): a camera model, held by
    `shared_ptr<const camera::CameraModel>`, with the `CaptureSettings` it is captured at. So a
    capture render is a camera like any other. A `Target` is a picture on the device of one `Kind`, chosen when it is
    made: `Light` (RGBA32F, linear, for a measurement or a capture), `Distance` (R32F, single-sample,
    for the visibility map) or `Display` (lain's sRGB curve into 8-bit UNORM, multisampled where the
    device allows, opaque, for a pane). It owns its picture, has `texture()` to sample and `read()` to
    read back, and is passed as `shared_ptr<const Target>`. `Renderer::record(cmd, target, scene,
    camera, overlay)` is the one drawing, into a host's command buffer, and `render(scene, camera,
    kind)` records into a target of its own, submits, waits and reads back. A camera model into a
    distance target, or with an overlay, is refused (a capture records neither), and so is a distance
    target with an overlay. *(Until 2026-12-09 `render(scene, pinhole, shading)`, `capture(scene,
    table, pose)` and `Display::record(cmd, frame, scene, pinhole, overlay)` were three spellings of
    one drawing, differing by where the picture went and what its pixels held; the repo owner asked
    why a lens was not a camera's, and the pixel and the destination one target's.)*
  - **No device handle.** A renderer brings what it draws to the device itself. A mesh or texture is
    copied the first time it is drawn, and a camera model's ray table built and copied, keyed by its
    source's pointer, and held while that source lives (a `weak_ptr`); the rest of a scene is written when it differs from the few drawn
    last, so a scene drawn again costs nothing and a frame of movers only what moved. What it needs to
    draw into a target (the cameras' frame constants and the descriptor sets that read them, an
    overlay's distances, a capture's intermediate image and sums) it keeps per target, keyed weakly by
    it, and lets go of once the target is gone, so any number of panes may share one renderer.
    *(2026-12-05 had `GpuScene` and `GpuRayTable` handles that a host kept in step through `upload`
    and `update`; the repo owner found that style itself part of the problem, and they went. Until
    2026-12-08 a `View` was what is now a `Pinhole`, and a `Viewport` took its scene once (`setScene`)
    and its lines and grid by setters; until 2026-12-09 a `Display` held a frame's drawing state for
    each frame in flight.)*
  - **The ray table is the renderer's** *(2026-12-10)*. A ray table is how a renderer draws through a
    camera model, and nothing outside `lain::render` reads one, so it is private (`src/raytable.h`)
    and the renderer's asset cache builds it: on the task pool, the first time a camera through the
    model is asked about, once for every camera that names the model at the same settings, with tiles
    no larger than the device draws, and held, with its device copy or its refusal, while the model
    is. Building one is slow and can fail, so a host still chooses when to pay, through two calls:
    `Renderer::ready(camera)` answers without waiting, starting the build if it had not started, for
    a frame loop, which must not wait on the pool; `Renderer::prepare(camera)` waits, and returns why
    it cannot be drawn, for a host that wants a refusal before drawing anything. `record` and `render`
    prepare their camera themselves. A camera's ray through a pixel is the model's own `unproject`,
    which the table interpolates. Its tests read a table through `../src`, as a capture's expected
    picture is the table's own rays. *(2026-12-09 had it public and read-only, a camera holding a
    `shared_ptr<const RayTable>` its host built; the repo owner found it of no use outside render, a
    renderer's cache rather than a host's type. Until 2026-12-09 it was a handle over a private
    `detail::RayTableData` that `Renderer` read as its friend.)*
  - **Its insides are classes that own their state** *(2026-12-09)*. `Renderer` and `Target` keep their
    state in a nested private `struct State`, which no other code is handed: a pImpl passed to free
    functions, or reached by a friend, is a hole in the type (the repo owner, 2026-12-09). Behind
    `Renderer` sit an asset cache (the device copies), three programs (the scene's, the overlay's and
    the capture's pipelines) and three bindings a target (the scene's frame constants and sets, the
    overlay's distances, the capture's intermediate image and sums), each a class with its own
    interface. The public headers name no `detail::` type and grant no friend.
- **An overlay is drawn by one rule** *(decided 2026-12-08 with the repo owner, replacing 8b's grid in
  the scene's shading and the device's 1 px lines)*. What a display draws over a scene for whoever is
  looking, and a capture never records (`Overlay`: its `strokes`, each a straight `Stroke` with its
  colour and width, and its `grids`), is not depth tested by the device. The scene's distances are drawn first,
  each frame an overlay is not empty, into a single-sample R32F target (the distance pass); each mark
  then compares its own distance from the eye with the scene's at its pixel, allowing the scene's
  slope across the pixel (read from its neighbours, the smaller step each way, so a silhouette beside
  it does not count) times how far the mark's point stands from that pixel's centre, plus 1e-3 of the
  distance. A stroke is a screen-aligned quad, its width in pixels whatever the device's own lines
  are, with analytic anti-aliasing and round ends, cut at the near plane; it compares the segment's
  point nearest the pixel on screen, worked out from its ends rather than interpolated across a quad
  that reaches past them. A grid is a mark like any other: a quad on its plane, whose point at a pixel
  is where that pixel's centre ray meets the plane, as the scene's distance is where the same ray meets
  a surface, so it is compared with no slope, and a surface on its plane hides none of it while one 5 cm
  in front hides all of it. Marks never hide each other; the scene's shading knows nothing of them.
  Interactive handles stay ImGuizmo's, picking the host's, and the shapes drawn (a frustum, a path)
  the host's too. Measured, a stroke on the oblique floor keeps all of its coverage on Metal and the CPU
  device (a 1 px line kept a quarter to a half), and a grid over a floor on its plane draws exactly the
  grid over nothing. A mark a little behind a surface seen nearly edge on, within a pixel's worth of how
  fast its distance changes there, shows through it: the price of the slack.
- **What the CPU device found, once lain ran on it (2026-10-24, slice 3d).** Every `[gpu]` case runs
  on each kind of device the machine offers, and three differences showed:
  - its filtered sampling of 8-bit texels is about 1e-4 short of exact, so a material with no
    texture ignores what it samples rather than multiplying by a white one;
  - it draws a triangle's depth wrong when a vertex lies almost in the camera's plane (a camera
    flush on a wall puts that wall's corners there), so the vertex shader moves such a vertex a few
    millimetres along the camera's axis first (`offPlane`);
  - a 1 px line lying on a surface seen obliquely loses some of its multisampled coverage to it, on
    both devices, whatever a constant depth pull does, so overlay lines are for what is in the air,
    and a grid on the floor is drawn as its own pass. *(Built 2026-10-28, M15 sub-slice 8b, as
    `render::Grid`: drawn in shading, never as lines. A surface lying on the grid's plane mixes the
    lines into its own colour. A quad on the plane, drawn after the scene, depth-tested, pushed back a
    hair so a surface on the plane always wins, and blended, draws them elsewhere. Both mix in the
    display encoding, so on the oblique floor the two draw one line to within 0.0053 of coverage on
    Metal and 0.032 on the CPU device. A capture's frame constants carry no grid, so a capture never
    draws one.)* *(Replaced 2026-12-08 by an overlay's one rule, above: a line or a grid is a mark
    compared with the scene's distances, and the scene's shading knows no grid.)*
  The core split is every logical core to the CPU device, the pool keeping its own workers *(half
  until 2026-10-29, above)*, and `--device gpu|cpu` chooses the kind of device.
