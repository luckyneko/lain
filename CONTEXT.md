# CONTEXT.md — domain vocabulary

The ubiquitous language for `lain`. Names here are load-bearing: use them exactly
in code, comments, and reviews. Architecture terms (module, interface, depth, seam,
adapter, leverage, locality) come from the `/codebase-design` skill; this file names
the *domain*. `WORK.md` owns the build plan; `CLAUDE.md` owns how to build it.

## The `flow` engine — three layers over one data model

`flow` is deliberately split into three peer layers, public → private. Keep them
apart: logic that belongs to one must not swell another.

- **Graph** *(data model)* — owns nodes + edges and the invariant-preserving
  **primitives** that mutate them: `connect` (type-checked, single-source,
  acyclic), `disconnect`, `removeNode`, `add`. Each primitive is total and keeps
  exactly one data-model invariant. Graph does **not** execute and does **not**
  carry editor policy. `connect` *reports* (`Connection::InputInUse` /
  `WouldCycle` / …) — it does not decide.

- **Scheduler** *(execution layer)* — consumes a Graph and evaluates it (push
  `run`, pull `evaluate`). Execution lives here, never on Graph. See `scheduler.h`.
  - **Execution plan** — what a Scheduler builds before running: an ordered list of
    **steps** with dependencies between them, expanded across *every* level of group
    nesting at once, so a nested graph runs as one flat DAG and never as a nested run
    (ADR-0009). A step is addressed by `{const Graph*, Evaluation*, NodeId}` — which node, and in
    which Evaluation. Both build one: `run` plans the stale closure, `evaluate` the part of it in one
    node's upstream cone — never only the cone's nodes stale on their own account, since a node
    downstream of an edit is owed a compute too. What a pull leaves of the closure stays owed.
  - **Entry / exit step** — the two **boundary steps** a group expands into, around its inner
    graph's own steps: the entry hands the group's outer input values to its inner
    `GroupInputNode`, the exit publishes its inner `GroupOutputNode`'s values onto the group's
    outer output ports. A group is never *run as a node*; these steps are what a group "does".
  - **Stale closure** — the nodes a `run` must recompute: every node the matching Evaluation says
    needs recompute, plus everything downstream of one. A group is selected if it needs recompute
    itself or anything in its child Evaluation does. _Avoid_: dirty closure once M6 lands.

- **edit** *(editing layer)* — `lain::flow::edit`, a **stateless free-function
  module** over Graph (`edit.h`), peer to Scheduler. Owns editor **policy and
  gesture orchestration** that composes Graph's primitives:
  - **connectReplacing** — replace-on-occupied-input. Because `connect` checks
    `InputInUse` *before* `WouldCycle`, a naive replace can destroy the existing
    edge and then fail the cycle check. `connectReplacing` is **atomic**: it
    captures the edge feeding the target input, disconnects, tries the new
    connect, and **restores the original if the new one is rejected**.
  - **remove** — batch delete-a-selection: removes a set of nodes and a set of
    edges as one gesture, one result. Edges are identified by **value / stable
    destination** `(to, inPort)`, never by list position, so the shifting-index
    hazard cannot arise inside the module.
  - **disconnect** / **addNode** — thin routes to Graph's primitives, kept so the
    adapter talks to a single mutation seam (a future undo/command log has one
    choke point).

  Policy varies across front-ends; primitives don't. That is why editing is its
  own layer and not methods on Graph.

### Waiting on the pool

There is one **task pool** for the process. A thread that hands it work and then waits does so in
one of two ways, and the words are not interchangeable:

- **Participating wait** — the waiting thread runs tasks from the pool while it waits, so it is a
  worker for the duration. That is why the pool is sized to *one fewer* than the machine: the
  participant is the last one. A scheduler run waits this way.
- **Blocking wait** — the waiting thread sleeps until the work is done, contributing nothing. It is
  the right choice only when the thread has something else it must be able to do promptly, or must
  not be seen running unrelated work.

The distinction is about the WAITER, never about the work: the same plan, on the same pool, finishes
identically either way. What changes is how many threads are running it and what the waiter may find
itself executing.

- **Coordinator** — the thread running a scheduler invocation's staging loop: it plans, prepares
  evaluation storage between stages (which is why *"a coordinator grows evaluation storage, a worker
  task never does"*), and waits on each stage — participating under the parallel scheduler, doing the
  work itself under the serial one. Headless, it is simply the caller. In the gui it is a thread the
  host **dedicates** to runs *(M14 — designed,
  [ADR-0025](docs/adr/0025-runs-read-a-clone-gui-never-waits.md))*, so the UI thread never waits on
  graph work. Never a pool task: entering a scheduler from a task deadlocks one pool. _Avoid_: worker
  (a pool thread), background thread, render thread.

## Adapter

A front-end (e.g. flowview's imnodes canvas) is an **adapter**: it decodes its own
input (pins, selection, cursor, key gestures) into calls on `edit::` and `Graph`.
It owns everything GUI — canvas-id translation, gesture detection, selection
resolution, placement — and no graph-mutation policy. Under M6 the arithmetic
`pinId`/`decodePin` pair is replaced by the document-lifetime `CanvasIds` adapter. The editing layer
is the **test surface**: edit logic is tested against a plain Graph with GPU-free nodes,
never by driving a live GUI.

## Node parameters — configuration, distinct from dataflow

- **Param** — a **named, typed, non-connectable configuration value** on a Node (a
  `LoadImageNode`'s path, a `BlurNode`'s radius), **distinct from a Port** (which is dataflow,
  edge-driven). A Node declares params in its ctor (`addParam<T>(name, default)`), retains the returned
  **`PortId`** — the same declaration handle a port gets, from the same per-node counter — and reads
  them in const `compute()` (`param(m_radius).get<T>()`). Hosts receive const
  Params; **`Node::setParam(id, value)` is the only writer** — it type-checks against the DECLARED
  type, commits, and invalidates as one operation, so invalidation cannot be forgotten (it marks the
  node dirty today; from M6 step 4 it advances the definition version). It returns `bool` and changes
  nothing on failure, including the dirty flag. Params
  reuse **PortValue**'s typed, type-erased slot, so a param and a port share one internal value
  machinery: **promoting a param to a connectable input is a definition change, not a data change**
  — that is how `flow` gets "drive a config from the graph" (wire a `ConstantFloatNode` to the
  promoted input) without a second concept or an editable-pin model. **From M8 a node need not choose
  once**: an input may name a param as its DEFAULT (see *Input default* below), which is what a map
  forced — but a param itself is still non-connectable. `flow` stays **UI-free**: a
  param is pure data; the **adapter** (flowview) renders an editor for it (the vestigial
  `Node::onInspect` ImGui hook is removed — a node never names `lain::gui`). _Avoid_: property,
  setting, attribute, field (for the concept).

- **Param editor** *(the adapter's rendering)* — the **widget is chosen by the param's type**, not
  by metadata, and we **prefer an existing type, inventing one only where none fits**:
  `string`→text, **`std::filesystem::path`**→file-picker, **`image::ColorRGBf`**→colour swatch,
  `int`/`float`→drag, `bool`→checkbox. A bespoke helper type appears only where no standard type
  carries the meaning — **`Choice`** (int + labels, for enums; labels from `meta::enums` so the
  adapter never needs the concrete enum) and **`Bounded<T>`** (value + min/max, a slider) — and those
  live in `flow` (pure data). *(Spelled `Bounded`, not `Range`: **`core::Range`** is an inclusive
  first/last/step span you iterate, which is what the word most naturally means; a slider's value is
  a bounded scalar, not a span.)* The type→widget mapping is a **type-keyed editor registry** in the
  adapter (same shape as the reader registry / the deferred texture "GUI view" seam): built-ins
  registered once by flowview, a custom type is a `registerParamEditor<T>` registration, not a core
  edit. An editor commits through `Node::setParam` — which writes and invalidates as one operation —
  then re-evaluates (all main-thread).
  **Deferred:** a read-only ("Debug") param *kind* — display-only, orthogonal to the type.

- **Input default** *(M8 — amends [ADR-0005](docs/adr/0005-node-parameters-distinct-typed-slots.md))* —
  a value a node supplies for one of its own inputs when nothing is wired to it, declared as
  `addInput<T>(name, Default{value})`. The default IS a param underneath (that is what "editable and
  serialized" means here), so it round-trips and an inspector edits it through `setParam` like any
  other; what the node holds is the PORT id, and `defaultOf(port)` finds the param behind it.
  A setting that must differ per element of a **map** cannot be a param — one definition, N
  evaluations — so this is what lets one node be both configurable and graph-driven. It seeds an
  input with **no incoming edge only**, and such an input stays **Required**: a connected upstream
  that produced nothing leaves the slot empty, so suppression still propagates rather than being
  papered over by a default. _Avoid_: "optional input with a fallback" (an Optional defaulted input
  would let a suppressed upstream reach `compute()` as an empty slot).

## Payload type — a node's type as data

*(M12 — [ADR-0022](docs/adr/0022-payload-types-as-data.md).)*

- **Payload type** — a **named type a node declares its ports and params FROM**, chosen by whoever
  authored the graph rather than fixed by the node's class, and stored with the document. A
  `Constant` has one (`value`); a `Cast` has two (`from`, `to`); a `Gate`/`Merge`/`Select` has one.
  The name says what the type is *for* on that node, which is why a node may have more than one.
  What a node holds is a `const PortType*` — the flyweight, not a registry key — so a payload-typed
  node is constructible with no registry populated; the key is only the **on-disk** form.
  A declaration built from one is **tagged**, and a retype moves every tagged declaration **in
  place**: the `PortId`, name, order and presence all survive.
  _Avoid_: **type param** (a **Param** is a non-connectable value `compute()` reads, written through
  `setParam` — this is emphatically not one, and cannot be, since a `Node` cannot reach its `Graph`
  to drop the edges a retype breaks); **type slot** (a *slot* holds a value — `PortValue`,
  `Evaluation::inputSlot`); **type binding** (*bind* is boundary binding, `Evaluation::bind`, the cli
  binders); **type key** (that is the registry's *string*, `portTypeKey`); **generic node**
  (*generic* reads as "template", which this deliberately is not).

- **Retype** *(the gesture)* — changing a node's payload type. A **primitive**
  (`Graph::setPayloadType`) that REFUSES while any incident edge would be left with ends that
  disagree, under a **gesture** (`edit::setPayloadType`) that cuts those edges first and reports
  them — the same split `Graph::removePort` / `edit::removePort` has, and for the same reason: only
  the parent Graph can cut an edge. It reports **two** things a host must surface, because both are
  work the user did that the retype could not keep: the edges cut, and the params whose value could
  not be carried across.

- **Value conversion** — how a value of one payload type becomes a value of another: an app-filled
  registry keyed by the **pair** (`registerConversion<From, To>`). A registry rather than a
  `PortType` field for the reason `listTypeFor` is one — a conversion is a relation *between* two
  types, and nothing can enumerate the second where a `PortType` for the first is built. Read by the
  **Cast** node, by a host's menus, and by a retype carrying a param's value across; **never by
  `connect`**, which type-checks exactly. A conversion that cannot convert answers an **empty value**
  — ordinary suppression (ADR-0007), not a separate error channel.

- **Cast vs Convert** — keep these apart: **Convert** changes a value's representation *within* its
  type (`ConvertNode`'s colour space and pixel format on an `Image`; `image::convert`); **Cast**
  changes its **type**. _Avoid_: using either word for the other.
  **`image::convert<Dst>(Color<Src>)` and `convert<Dst>(ColorHSVf)` are Convert, and that was
  examined rather than grandfathered** (2026-09-23). Read literally they change a C++ type, so a
  survey once listed them under Cast; the rule was written for **flow's payload types**, where a
  type change is categorical — an `Image` becoming a `String`. A `ColorRGB8` becoming a
  `ColorRGBAf` is the same colour in a different container, and the type changes only because
  that is what has to hold it. `cast(hsv)` would also read badly against the defaulted
  `Dst = ColorRGBf` that lets `convert(hsv)` be called with no explicit argument. **This entry is
  the owner** — WORK.md's deferred survey is recorded as pointing here, so the question is not
  re-derived from one header a third time.

- **Ordering capability** — `PortType::compare` (three-way), filled under `if constexpr` on
  `meta::is_less_comparable_v<T>` exactly as the collection capability is filled from `is_vector_v`.
  It is what lets a Compare node's accepted payload types be **derived** rather than listed. Note the
  trait asks a **container about its element**: before C++20 `std::vector`'s `operator<` is declared
  for every element type and fails only when instantiated.

## Payload-agnostic

`flow` names no GPU/UI types. A **PortValue** is a type-erased slot carrying any
payload — a CPU value or a GPU handle (`acm::Texture`). A consumer that cares
compares `type()` against `typeid(...)`. See `CLAUDE.md`.

The payload is **shared and immutable**: `set()` moves the value into a shared const
allocation, so copying a `PortValue` is a refcount bump, never a payload copy. This is
load-bearing rather than an optimisation — the scheduler copies a `PortValue` **per edge,
per run**, and payloads are large (an `image::Image` copy is a deep pixel copy). It is safe
because nothing mutates a value in place: `get()` hands out a `const&`, a node writes only
its own evaluated outputs, and `set()` *rebinds* the slot rather than writing through the pointer, so
a recompute never disturbs a payload another slot is still reading. A node that wants to
modify a value copies it out (`image::Image src = evaluation.input(m_image).get<image::Image>()`), which is
the one place a deep copy is paid — deliberately, by the node that needs it.

Because a payload is never mutated, **"has this value changed?" is a question of identity**:
`samePayload()` — the same object, read as the same type — never equality, and never an address a
caller keeps (a freed payload's address can be reused by a new one). A caller asking "changed since?"
keeps the `PortValue` it saw; the preview cache does exactly that to skip re-uploading a thumbnail.

## Camera geometry — evidence before reconstruction

- **Axis convention** — the orientation and handedness assigned to coordinate axes, independent of
  origin, scale, or any particular camera model. Convention names state axis directions explicitly,
  and conversions are basis changes rather than camera operations. _Avoid_: coordinate system when
  origin or scale is not included, OpenCV convention, OpenGL convention.
- **Rigid transform** — a rotation and translation that maps points between named coordinate frames
  without scale, shear, or projective terms. The math value provides composition, inversion, and
  matrix conversion; domain field names state its direction. _Avoid_: transform matrix for rigid
  geometry, unnamed pose.
- **Camera frame** — the fixed `XRightYDownZForward` axis convention used by all camera calibration
  and registration interfaces. Other conventions are converted explicitly at system boundaries
  rather than stored as metadata on each camera value. _Avoid_: implicit graphics frame, per-result
  camera convention.
- **Camera calibration** — estimating a camera's intrinsic projection and lens distortion without
  placing the camera in a shared spatial frame. Its reusable result is a camera model. _Avoid_:
  registration, pose estimation, extrinsic calibration.
- **Camera registration** — estimating the extrinsic transforms that locate multiple calibrated
  cameras in a common coordinate frame, using known boards or targetless scene evidence. Its result
  describes camera-to-frame relationships rather than changing the cameras' intrinsic models.
  _Avoid_: calibration when only extrinsics are estimated, image registration.
- **Fixed camera registration** — batch camera registration under the assumption that every camera
  remains stationary throughout the registration dataset, producing one extrinsic transform per
  camera relative to a registration reference. _Avoid_: tracking, trajectory, dynamic registration.
- **Registration reference** — the camera assigned the identity transform to remove the arbitrary
  coordinate freedom in fixed camera registration. It gives relative extrinsics a reproducible basis
  but does not claim to be a meaningful world origin or orientation. A request may select it
  explicitly or ask for deterministic automatic selection; the report always records the chosen
  camera. _Avoid_: world anchor, world frame, central camera.
- **Registered camera transform** — the rigid `referenceFromCamera` transform that maps camera-local
  coordinates into the registration-reference frame. Registration stores this direction only; its
  `cameraFromReference` inverse is derived. Its translation has physical units only when the
  registration report carries metric scale evidence; otherwise all translations share one explicit
  arbitrary global scale. _Avoid_: extrinsic matrix without a named direction, camera transform,
  metre translation without metric evidence.
- **Registered rig** — what a successful registration found, apart from how well: every camera's
  registered transform, the registration reference, and the scale status, which a reader needs to
  know what the translations are in. It holds no verdict and no evidence, as a camera model holds
  none: whether it is fit for use is the registration report's to say. A failed registration has
  none. _Avoid_: extrinsics list (a rig is not the report), registered rig without its scale status.
- **Registration scale status** — whether registered camera translations are metric or share an
  unresolved arbitrary global scale. Scale-ambiguous registration may be geometrically usable, but
  metric reconstruction requires separate metric scale evidence. _Avoid_: normalized metres,
  approximate metric scale without evidence.
- **Scale normalisation** — the convention that fixes the one global scale a scale-ambiguous
  registration leaves free: the median depth of the landmarks seen from the registration reference
  is 1, and the report's scale evidence says so. It makes two runs on one rig comparable without
  claiming a physical unit; the bootstrap still fits each resample's scale before it measures
  translation spread. _Avoid_: normalised metres, unit scale (the unit is a median depth, not 1).
- **Registration dataset** — the calibrated cameras and grouped observations used by one fixed-camera
  registration attempt. It is finite and preserves camera identity, capture association, and timing
  evidence. _Avoid_: independent camera streams when cross-camera observations must correspond.
- **Scene-feature observation** — compact image-space evidence for one repeatable point in an ordinary
  scene, retaining camera, frame, and pixel identity plus justified uncertainty and matching evidence
  when available. It does not own the source image and is distinct from an observation of a known
  board feature. _Avoid_: keypoint when provenance and uncertainty are part of the contract, board
  observation.
- **Feature match** — a pair of features of two images that each name the other as their nearest
  neighbour, and each nearer to the other than to their own second nearest by the ratio test's
  margin. Both directions are tested, so matching A with B is matching B with A, and an exact tie is
  never a match. A matcher backend only proposes neighbours; lain applies the tests. _Avoid_:
  correspondence before the tests have been applied, track when more than two images are involved.
- **Feature track** — a backend-neutral association of scene-feature observations believed to depict
  the same predominantly static scene point across frames or cameras. Accepted tracks are shared
  evidence for targetless calibration, registration, validation, tests, and debug visualization;
  rejection and ambiguity remain visible in the producing report. _Avoid_: feature match when the
  association spans more than one pair, reconstructed landmark before geometry has been estimated.
  *For fixed cameras a track is a static landmark across the whole capture* (ADR-0016, amended
  2026-10-06): its observations belong to **views**, a view being the frames one set of feature
  positions came from (one per camera here, one per frame for a moving camera), and a track holding
  two different features of one view is a conflict and is rejected whole.
  *For a moving camera* (built 2026-10-15, M9 slice 4): every sampled frame is a view, so a track
  spans frames, and its identity names those frames as well as its pixels.
- **Static feature** — a feature a fixed camera sees at the same pixel in every sampled frame, or in
  at least half of them, so occlusion by a passer-by does not lose it. Only static features are
  matched between cameras in targetless registration; a transient feature is moving content and is
  dropped before matching. With one sampled frame there is nothing to compare, and every feature is
  kept. _Avoid_: background feature (the test is persistence, not depth), keypoint.
  *"The same pixel"* (2026-10-06): two frames' features are one feature when they are a feature
  match between those frames, within 1.5 pixels at the scale searched and a 1.5× size ratio. A
  static feature sits at the median of its pixels. *One feature, several orientations*
  (2026-10-07): a detector may report one keypoint at several orientations, each with its own
  descriptor. Those are one feature, and every orientation takes part in matching, since which one
  a view would keep depends on its roll.
- **Feature-track extraction** — the shared preprocessing operation that converts a frame sequence
  into accepted feature tracks and a report covering detection, description, matching, track
  construction, geometric verification, rejection, and reproducibility. Targetless methods consume
  its evidence rather than defining separate feature front ends. A producer backend only proposes
  (features, nearest neighbours, candidate poses); lain applies the matching tests, builds the
  tracks, and measures and accepts the geometry. _Avoid_: targetless calibration when only evidence
  was extracted, Ceres feature matching.
  *Two extractions* (planned 2026-10-12, built 2026-10-15, M9 slice 4): the **fixed-rig** one keeps
  each camera's static features and verifies a camera pair by relative pose, through the cameras'
  known models. The **sequence** one, for a moving camera that targetless calibration has no model
  for yet, makes every sampled frame its own view and verifies a frame pair by a fundamental matrix,
  measured by its Sampson distance in pixels. The two share one private module: a frame's features,
  a pair's match before it is verified, and the union of verified pairs into tracks.
- **Camera observation graph** — the automatically inferred graph whose vertices are cameras and whose
  edges are supported by accepted shared observations. Initial targetless registration requires this
  graph to be connected through accepted feature-track overlap; declared camera-pair relationships are
  hints at most, not evidence. _Avoid_: user-provided overlap graph, camera topology.
  *Connected is necessary but not sufficient for targetless registration* (2026-10-06): every camera
  must also be a placeable camera.
  *Whose type* (2026-10-14): `lain::camera`'s (`observationgraph.h`), not registration's, because
  targetless calibration builds one too, its vertices the moving camera's sampled frames. Registration
  names it where its callers look for it, and keeps the weak-bridge judgement, which only it makes.
- **Placeable camera** — in targetless registration, a camera that shares triangulated landmarks with
  cameras already placed, so an absolute pose can put it in the frame they share. Two overlaps A–B and
  B–C with no track seen by all three are connected through B, but each keeps a scale of its own:
  C cannot be placed and the global refinement is singular. A rig with an unplaceable camera fails as
  disconnected and names it. A board registration never meets this, because the board is metric.
  *How many* (2026-10-07): the geometry facades' own minima. A camera needs 4 tracks already seen by
  two placed cameras, and the pair the placement starts from needs 5 shared tracks. Placing is a
  closure from that seed pair: it does not depend on the order cameras join, but it does depend on
  the pair. A camera must still see 4 landmarks once those behind it are left out.
  _Avoid_: connected camera (connection is the weaker property), reachable camera.
- **Weak bridge** — an edge of the camera observation graph whose removal would disconnect it, and
  which rests on less shared evidence than the registration fitness profile's minimum (a request may
  override it, as it may any threshold). The evidence is counted in the profile's unit: capture
  groups for board registration, accepted tracks for targetless registration. The rig is
  connected, but the cameras beyond the bridge are placed by too little evidence to trust, so a
  registration with one is never Ready and its report names the bridge. _Avoid_: ambiguous camera,
  weak camera (the weakness is the connection's).
- **Targetless registration** — fixed camera registration inferred from ordinary scene features using
  shared feature tracks, capture groups, immutable camera models, field-of-view overlap through which
  every camera is placeable, and predominantly static scene structure. Moving content is dropped as
  transient before matching, and what survives it is rejected as outliers; without separate metric
  evidence, the result remains globally scale-ambiguous and is scale-normalised. _Avoid_:
  calibration-free registration, method-owned feature matching.
  *(Amended 2026-10-06: this read "synchronized capture groups". Its tracks are static landmarks
  across the capture, so its capture groups only choose which frames are examined, and nothing is
  matched across cameras at an instant that could need synchronising.)*
- **Registration report** — the result of fixed camera registration, successful or failed, containing
  the chosen registration reference, registered camera transforms when the whole camera graph is
  connected, registration fitness, scale status, and diagnostics for observations, residuals, and
  disconnected components. Partial component transforms are diagnostic rather than an authoritative
  registration. _Avoid_: extrinsics list, partial registration.
- **Registration fitness** — the method-independent verdict that a registration is rejected,
  exploratory, or ready based on connectivity, global refinement, geometric coverage, held-out
  residuals, consistency, and stability. Board and targetless diagnostics remain method-specific;
  comparing methods requires the same independent validation evidence. A fitness profile counts in
  one evidence unit, capture groups or accepted tracks, and its notes and the report's summary say
  which. It judges the rig **against the camera models it was given, never the models**: a board pose
  or a landmark solved through a wrong model absorbs the error, so a rig registered with uncalibrated
  models can be Ready with a calibrated rig's held-out residual. A comparison against something
  independent (a synthetic capture's truth, a calibration's own evidence) is what sees a wrong model.
  _Avoid_: board RMS as overall registration quality, targetless inlier ratio as overall
  registration quality, Ready as "the models are right".
- **Held-out group** — a capture group kept out of a registration's initialisation and refinement so
  it can validate the result. Each member in turn is predicted from the others: the board's pose is
  solved from the other members with every camera held at its registered transform, lain's
  projection predicts the member's corners, and the angle between predicted and observed rays is
  its **transfer residual**. It tests the extrinsics, which a residual on the fitted groups cannot,
  since refinement has already minimised that. A group that alone joins two parts of the camera
  graph is never held out: what is held out must not decide whether a registration can happen.
  _Avoid_: validation view, reprojection error when the prediction crosses cameras.
  It is board registration's held-out unit; targetless registration's is the held-out track.
- **Held-out track** — an accepted feature track kept out of a targetless registration's
  initialisation and refinement so it can validate the result. Each member in turn is predicted from
  the others: its landmark is triangulated from the other members with every camera held, and the
  angle between the predicted and observed rays is its transfer residual. A two-member track has one
  other member, so its member is scored by the angle between its observed ray and the epipolar plane
  instead. It is scale-invariant, which is why board and targetless registrations are compared on
  the same held-out tracks. A track whose loss would leave a camera unplaceable is never held out.
  _Avoid_: held-out match, validation landmark.
  *One procedure for every report* (2026-10-07): the prediction weighs each observation by the
  track's own covariance, with no robust loss, whatever the report's request asked of its own
  refinement. Two registrations are judged by what they registered, never by how they were refined.
  *Judged from medians* (2026-10-21): held-out evidence, a group's or a track's, is judged by a
  median-based residual, scaled to read as the RMS under normal errors, rig-wide and for each camera
  on its own. No held-out member is classed an outlier, since a held-out residual carries its
  prediction's error and SIFT's are heavy-tailed. The RMS stays, for diagnosis. _Avoid_: held-out
  outlier.
- **Global registration refinement** — joint reprojection optimization of all registered camera
  transforms and the method-specific latent geometry while holding the registration reference fixed:
  board poses for board registration or scene landmarks induced by accepted feature tracks for
  targetless registration. A successful fixed-camera registration uses all accepted observations
  globally rather than returning chained pairwise estimates. _Avoid_: pairwise refinement, transform
  averaging, board-only global refinement.
- **Observation-noise model** — the explicit pixel-domain uncertainty used to weight reprojection
  evidence when a feature has no justified measured covariance. It is paired with a recorded robust
  loss so outliers have bounded influence; detector response remains diagnostic rather than silently
  changing residual weight. _Avoid_: detector confidence as uncertainty, implicit corner weight.
- **Large-rig registration** — fixed-camera registration whose public data model and algorithms do
  not impose a small compile-time limit on camera count, capture-group count, image resolution, or
  observation count. The initial design target includes roughly 100 cameras and 4,000 capture groups
  with source images up to 8K. Actual capacity remains constrained by available compute and memory.
  _Avoid_: unlimited registration, fixed-size camera mask, small-rig mode.
- **Registration camera model** — an immutable calibrated camera model supplied to fixed-camera
  registration. Registration estimates extrinsics and observation poses without adjusting intrinsics
  or distortion; incompatible applicability fails registration, while unknown applicability requires
  explicit request policy and remains visible in the report. Evidence of intrinsic mismatch is
  diagnostic evidence for recalibration. _Avoid_: refined intrinsics, registration calibration.
- **Capture group** — at most one frame from each participating camera associated with one capture
  instant for shared registration evidence. Cameras may be absent from a group; a
  registration-evidence group contains at least two cameras, and groups collectively need enough
  overlap to connect the registration dataset. A moving board or dynamic scene content requires
  frames within a group to satisfy a declared synchronization tolerance. _Avoid_: board-pose group,
  frame batch, synchronized video.
- **Capture grouping** — a preprocessing operation that constructs capture groups from camera IDs,
  timestamps, and an explicit synchronization tolerance. Registration accepts its output or capture
  groups supplied directly by the host; it does not infer capture association itself. A grouping
  result accepts a uniquely nearest frame per camera and reports rejected frames, observed skew, and
  ambiguous candidates rather than resolving ties through input order. Group discovery is symmetric
  across cameras, with no designated timeline camera, and every accepted group's full timestamp span
  satisfies the tolerance. Each accepted frame belongs to at most one capture group. _Avoid_:
  registration synchronization, implicit timestamp matching, reference-camera grouping, overlapping
  capture groups.
  The grouping objective first maximizes useful multi-camera groups, then camera participation, then
  minimizes timestamp skew; it does not inspect image content or maximize raw frame consumption.
  Output is independent of input order: frames are canonically ordered by timestamp, camera identity,
  and frame identity, group identity derives from selected frame identities, and duplicate frame
  identities are invalid input.
- **By-position grouping** — the explicit capture grouping for frame-locked footage: frame k of
  every camera forms capture group k, and a camera with fewer frames is absent from the groups past
  its end. It reads no timestamp, so it is correct only when the host knows the cameras were
  triggered together, such as a genlocked rig. _Avoid_: synchronised grouping (nothing was
  measured), frame-index matching.
- **Clock domain** — the identity of the time basis shared by comparable capture timestamps. A normal
  registration dataset uses one clock domain; automatic grouping rejects mixed or unknown domains
  unless timestamps have first been mapped into a common domain. _Avoid_: timestamp source when it
  does not establish comparability.
- **Temporal alignment estimation** — a separate future capability that estimates inter-camera timing
  offsets from shared dynamic evidence. It is not a fallback for missing timestamps or static scenes,
  where timing may be unobservable. _Avoid_: automatic capture grouping, synchronization guess.
- **World frame alignment** — a separate pass that rebases completed relative camera registration
  into a meaningful spatial frame using evidence such as a detected floor plane, a chosen central
  floor origin, a known board, or control points. Failure leaves the registration-reference frame
  valid and unchanged. _Avoid_: registration anchor, absolute extrinsics.
- **Camera pose tracking** — the separate future capability that estimates a time-indexed camera
  trajectory and handles temporal continuity, loss, and relocalization. _Avoid_: fixed camera
  registration, calibration.
- **Length** — a physical-distance quantity with explicit unit construction and conversion. Camera
  geometry uses it for board dimensions and other metric evidence instead of unitless scalar values;
  equivalent quantities have one canonical identity, while input or display units are metadata.
  _Avoid_: size, distance, or raw numeric values when physical units are part of the contract.
- **Measurement** — an observed value paired with optional hard lower and upper bounds on its possible
  true value. Missing bounds mean unknown uncertainty and are not equivalent to equal bounds;
  probabilistic uncertainty and provenance remain separate concepts. _Avoid_: confidence interval,
  standard deviation, exact value for a bounded physical observation.
- **Calibration preflight** — the batch phase that prepares and calibrates a camera before a
  reconstruction graph consumes its model. It operates on a completed calibration dataset rather
  than accumulating hidden history as ordinary frames pass through the graph. _Avoid_: calibration
  pipeline when referring to the reconstruction graph itself.
- **Frame sequence** — the finite, ordered, lazily decoded footage supplied to calibration preflight.
  Defined in full under *Frame sequences* below; calibration adds only that a **live capture becomes a
  frame sequence once the host establishes its end**, since calibration preflight is a batch phase over
  a completed dataset. _Avoid_: stream when the source must be bounded, video when stored video is
  only one possible source, in-memory frame array, forward-only decoder.
- **Capture manifest** — the serialized description of one finite multi-camera capture, including its
  identity, clock domain, and ordered camera-sequence definitions. The loader resolves it into a
  capture dataset and uses it as the authority for joining media and assigning durable identities.
  Relative media URIs resolve against the manifest URI rather than the process working directory, so
  a manifest and its media tree remain portable together. _Avoid_: capture metadata file, stream list.
- **Camera-sequence definition** — the ordered media segments that form one logical camera timeline
  and optional identity or timing overrides for those segments. The media loader owns probing and
  mapping source frames into the resolved timeline. _Avoid_: stream definition, camera file list.
- **Media segment** — one video range, image-sequence pattern, or other bounded media source that
  contributes frames to a camera-sequence definition and has a stable identity within that definition.
  _Avoid_: stream when referring to source description rather than incremental transport.
- **Capture dataset** — the resolved runtime capture containing camera identities, finite frame
  sequences, timing evidence, and source provenance produced from a capture manifest. _Avoid_:
  capture manifest, registration dataset.
- **Camera identity** — the durable opaque identity assigned by the loader to one physical or logical
  capture source and preserved through calibration, grouping, registration, serialization, and
  reports. It is distinct from a mutable path or display label. _Avoid_: camera index, filename.
  *Until a capture manifest assigns one* (2026-10-21): a graph names a camera by where its footage
  lies within the folder its rig lies in, `cam0` for a folder of stills and `cam0.mp4` for a video, and
  an identity that digests a frame spells its source relative to that folder too
  (`capture/location.h`). So the same footage gets the same identities, and the same held-out evidence,
  wherever it sits on disk; where it sits is still a path, and not durable across a rename. A folder of
  stills is one source whatever its length, so a camera of one still is `cam0` too. *Since 2026-11-04 a
  video is named less its extension*, so `cam0.mp4` is camera `cam0` (the repo owner's choice: a camera
  is named the same whatever it was captured to). Only the medium can say a source is one file holding
  every frame (`media::FrameSource::isContainer`), so a folder of stills whose name has a dot keeps its
  whole name. Cameras that would then share a name (`cam0.mp4` beside `cam0.mov`, or beside a folder
  `cam0`) are told apart by their whole locations, extensions and all. A rig's models folder names
  each camera the same way, `cam0.json`, and flowview pairs a rig's footage with its models by that
  name, refusing two footage entries that would be one camera (2026-11-03).
- **Frame identity** — the loader-assigned opaque identity of one frame within its camera source,
  stable across repeated processing and paired with camera identity for global uniqueness. It is not
  inferred from container position or timestamp. _Avoid_: frame index when decoding order is not the
  durable identity.
- **Calibration dataset** — a finite set of selected camera views and their provenance used by one
  calibration attempt. Its views are chosen for usable evidence and geometric diversity, rather than
  as a fixed percentage of the source frames. _Avoid_: calibration images, key frames.
- **Calibration method** — the graph-boundary policy selecting board, targetless, or board-then-
  targetless calibration. The selected method governs both view-selection evidence and the
  calibration attempt while all methods yield the same calibration report. Fallback methods run in
  priority order and stop at the first attempt that meets the requested reconstruction fitness;
  evaluating every successful method is comparison, not fallback. _Avoid_: calibration type.
  *In a graph* (planned 2026-10-12, built 2026-10-20, M9 slice 4): a `method` input, and the fallback is
  wired from gates and small nodes rather than one node. Each method's footage passes through a gate,
  switched from the method (`calibrationMethod`) and the earlier attempts' reports (`nextAttempt`), so a
  method that is not needed is never run. "Meets the requested reconstruction fitness" means accepted
  (below), and a looser acceptance is a looser profile. The type is `calibration::Method`.
- **Calibration attempt** — the result and evidence produced by one calibration method within a
  request. A fallback report retains every attempt made and fails only after all configured methods
  have failed to meet the requested reconstruction fitness. _Avoid_: fallback result when referring
  to the individual method outcome.
  *The attempts made* (planned 2026-10-12, built 2026-10-20 as `calibration::Attempts`, which
  `calibrationAttempts` produces): a method that was skipped because an earlier attempt was accepted
  made no attempt, and is not listed. With no attempt made at all there is no attempts value, so the
  absence propagates rather than reading as a failed fallback.
- **Accepted attempt** — the first calibration attempt, in priority order, that succeeded and is Ready
  under its own method's fitness profile. One shared function decides it (`calibration::accepts`), and
  both the gate that skips a later method and the record of the attempts call it, so the two cannot
  disagree. The record derives which attempt it is rather than storing a position. A fallback with
  no accepted attempt produces no camera model, and its attempts still say why. _Avoid_: best attempt
  (nothing is compared), winning method.
- **Calibration request** — the graph-boundary description of a calibration attempt: its method,
  method-specific evidence specifications or priors, and reconstruction-fitness acceptance criteria.
  Invalid or missing evidence required by the selected method yields a failed calibration report.
  _Avoid_: calibration options, method input.
- **Imported-model policy** — how externally supplied camera intrinsics participate in a calibration
  request: ignored for independent estimation, used only as an initial estimate, or held immutable
  and validated against the calibration dataset. The selected policy and model provenance remain
  visible in the report. _Avoid_: automatic factory calibration, hidden intrinsic prior.
- **Capture record** — what is known about where a set of frames came from: the device's make, model
  and identity, the stream profile it delivered, free-form properties such as SDK and firmware
  versions, and an optional imported manufacturer model with where it came from. Generic: a second
  camera is a second record, never a second schema, and an unknown field stays empty rather than
  guessed. Distinct from a report's backend provenance, which says what software produced a result.
  The imported model is held unchecked, as the manufacturer stated it; what it is worth is decided
  where it is used. _Avoid_: device calibration file, RealSense record, camera metadata.
- **Real-camera fixture** — footage of one known board from one camera in two or more capture
  **sessions**, the camera unplugged and re-mounted between them, each with its capture record: a
  folder holding `fixture.json` and one folder of stills per session. Its **compact tier** is
  committed and runs in ordinary CI; its **extended tier** is a larger capture kept outside the
  repository, pinned by a committed manifest of content hashes, verified where present and reported
  unavailable where not, never substituted. It passes on lain's own evidence (held-out error,
  coverage, stability, the repeat check); an imported manufacturer model is compared and never gates.
  _Avoid_: D455 fixture, golden images, calibration dataset (too general).
- **Repeat check** — the fixture's test that two sessions calibrated the same camera, in two halves,
  because each misses what the other sees. **Prediction**: each Ready session's model, held, must
  predict every other session's views to the Ready held-out angle; it sees a wrong lens, and is weak
  on intrinsics, since a board pose recovered with the model fixed absorbs most of a focal or
  principal-point error. **Agreement**: every two Ready sessions' intrinsics must differ by no more
  than three standard deviations of their combined resampled spread. It needs two Ready sessions.
  _Avoid_: repeatability test, cross-check.
- **Board specification** — the exact identity of the known calibration board: target family, feature
  pattern, physical-board instance, and measured dimensions with uncertainty. Board-capable methods
  require it because detected image features alone do not establish known-target metric evidence;
  shorthand presets name explicitly versioned specifications rather than implicit defaults. _Avoid_:
  board settings, pattern size, default board.
- **Board pattern** — the reusable feature layout of a calibration target, including its family,
  identifiers, relative geometry, and layout convention. Its deterministic fingerprint is shared by
  physical boards produced from the same pattern. _Avoid_: board instance, printed board.
- **Board rendering** — a deterministic raster and machine-readable description generated from one
  board pattern for inspection, testing, or printing. It proves pattern identity but does not prove
  the physical dimensions produced by a printer. _Avoid_: calibrated board, scale-accurate print.
- **Board instance** — one physical realization of a board pattern, identified separately and paired
  with its measured dimensions and uncertainty. Two board instances may share a pattern while having
  different physical measurements. _Avoid_: board pattern, board file.
- **ChArUco board** — a calibration board combining uniquely identified ArUco markers with
  chessboard-corner geometry, allowing useful observations when only part of the board is visible.
  Its board specification includes the marker dictionary, layout, and physical square and marker
  dimensions. _Avoid_: checkerboard, generic tagged board.
- **Board observation** — backend-neutral image-space evidence that a particular board pattern was
  observed in a particular source frame, including identified board features, their measured image
  positions, optional justified pixel uncertainty, and detection evidence. Detector diagnostics are
  not treated as statistical uncertainty. It identifies but does not contain its source image; debug
  visualization resolves that image separately. Calibration, registration, tests, and debug
  visualization use the same observation so displayed evidence matches what was processed. _Avoid_:
  OpenCV corners, detected board image, calibration sample, inferred confidence.
- **Pose solver** — the backend operation that recovers a board's pose in ONE view under a camera
  model held fixed, `cameraFromBoard`. A planar target can fit two poses almost equally well (far
  away, or nearly square-on), so the solver returns the runner-up as an alternative and leaves the
  choice to a caller with more evidence. Calibration validation and registration both use it, and
  neither owns it. _Avoid_: PnP when the backend's algorithm is not the point, board pose
  estimation (calibration estimates a model, not a pose).
- **Board-detection report** — the result of attempting to find a specified board in one source
  frame, whether detection succeeded, was incomplete, or failed. It carries the usable board
  observation when one exists plus rejection reasons and diagnostic evidence used by view selection,
  tests, and debug visualization. Its requested diagnostic detail is summary or detailed; detailed
  evidence may describe rejected feature candidates but neither level retains source pixels. _Avoid_:
  optional board observation, detection bool.
- **Detection scale policy** — the requested image scale used to find board features, including
  native-resolution detection. It affects processing cost and potentially detection accuracy, but
  never changes the source-image coordinate system of a board observation. The detection report
  records the requested policy, actual transform, and native-resolution refinement status so results
  can be compared reproducibly. Downsampled detection normally refines accepted features against
  native-resolution pixels; this refinement is independently configurable for controlled comparison.
  _Avoid_: hidden resize, observation scale.
- **Calibration view selection** — finding a compact calibration dataset within a larger frame
  sequence by rejecting unusable views and maximizing method-specific evidence and geometric
  diversity. _Avoid_: generic key-frame extraction, percentage sampling.
- **Board calibration** — camera calibration from a known physical target, such as a checkerboard,
  ChArUco board, or AprilTag grid. Known feature correspondences constrain intrinsics and lens
  distortion; measured board dimensions additionally establish physical scale for estimated target
  poses and derived geometry. _Avoid_: checkerboard calibration when the target type is not
  specifically a checkerboard, metric intrinsics.
- **Targetless calibration** — camera calibration inferred from shared feature tracks extracted from
  ordinary images or video without a known calibration target; it may estimate intrinsics and
  distortion, but its trust depends on sufficient motion, scene geometry, observability, priors, and
  independent validation. _Avoid_: automatic calibration, uncalibrated calibration, method-owned
  feature matching.
  *As planned* (2026-10-12, M9 slice 4): one moving camera's footage of a predominantly static scene,
  the camera translating as well as turning; footage that only turns has no parallax and fails
  initialisation *(before any start from sub-slice 10d, 2026-10-18: a pair of frames a homography
  explains may not seed, and footage that only turns, or sees one plane, leaves no pair that may)*. Every sampled frame is a view and its tracks come from the sequence extraction. The
  camera's frames and the landmarks are reconstructed incrementally from a starting model, either an
  imported one or the focal sweep's. A bundle adjustment then estimates the model, with fx, fy and the
  distortion free and the principal point held by default *(freed by default from sub-slice 10b,
  decided 2026-10-16: a held one blinds the verdict to its offset)*. *(From 2026-10-19 a second bundle
  adjustment follows, from the first's result without the observations it does not explain, its
  outliers: a printed board's repeated corners had pulled a single adjustment's principal point a few
  pixels off where the verdict could not see it.)* The model is validated on held-out frames,
  and its stability measured by resampling tracks. The reconstruction is a by-product with an arbitrary
  scale, never part of the result.
- **Focal sweep** — how targetless calibration starts when no imported model seeds it. A fixed,
  log-spaced set of focal lengths (about 25° to 120° field of view), each with the principal point at
  the image centre and the requested model's neutral distortion, is tried on the most strongly verified
  frame pairs. The candidate whose relative poses explain the most matches starts the reconstruction.
  Every candidate is scored at one pixel threshold, turned into its own angle; a fixed angle covers more
  pixels at a longer focal length, and would favour the longest candidate. _Avoid_: focal guess (it is
  measured), self-calibration (the bundle adjustment does that).
  *As decided 2026-10-16, built in M9 slice 4's sub-slice 10c:* three starts at geometric thirds of that
  range, each reconstructed and adjusted, the one whose bundle adjustment ends with the lowest cost per
  residual winning. Two frames scored no candidate above another on rendered footage, and a start too
  short ends in a wrong minimum. *(Built with one addition:* a start must first have kept the most
  frames for its adjustment, as a seed must reach the most frames. A cost per residual compares fits of
  the same footage only, and a start that reconstructed three frames of nineteen fit them more closely
  than the right start fit seventeen.) *(Amended 2026-10-19: ranked by the first of a start's two
  adjustments, since the second keeps what agrees with its own start's minimum, right or wrong.)*
- **Held parameter** — a camera-model parameter a calibration keeps at its starting value rather than
  estimating, such as a principal point a targetless calibration's settings hold (held by default until
  sub-slice 10b, decided 2026-10-16). It has no resampled
  variation, so a report says it was held and the fitness criterion on it does not apply; its variation
  is never recorded as zero. A held parameter is part of an estimate: a held MODEL (the
  HoldAndValidate policy) estimated nothing, so its resampling evidence is unavailable and it is at most
  Exploratory, rather than exempt from every criterion. _Avoid_: fixed parameter when a held one is
  meant, zero variation.
- **Held-out frame** — a sampled frame kept out of a targetless calibration's reconstruction so it can
  validate the model, as a held-out board view does in board calibration. It is posed afterwards against
  the reconstructed landmarks with the model held, and the angles between its observed and predicted
  rays are measured through lain's projection, over the observations within its pose's inlier angle.
  The rest are counted, not measured: a wrong match no fundamental matrix could see would otherwise
  decide the held-out angle alone. A frame whose loss would leave the reconstruction unable to start is
  never held out. _Avoid_: held-out view when the method matters, held-out track (that is
  targetless registration's unit).
- **Camera model** — the shared description of a calibrated camera: image size, intrinsics,
  distortion model, and uncertainty when known. Board and targetless calibration use the same camera
  model; the calibration report carries how trustworthy it is. A multi-imager device or one imager
  exposed through different image geometries may require multiple camera models. It is an immutable,
  validated value; malformed imported parameters and invalid solver candidates do not become camera
  models. _Avoid_: board camera model, targetless camera model, device calibration, unchecked camera
  parameters.
- **Camera-model document** — a camera model written as a versioned document: `{version, image,
  intrinsics, distortion}`, each distortion model under its stable key (the serialization identity).
  What a calibration's model output writes and a later run's imported model reads back. It is read
  strictly: an unknown or missing key, an unrecognised name or a value of the wrong kind is a named
  problem, never a default, since a hand-typed manufacturer model is exactly where a misspelled
  coefficient would otherwise load as zero. _Avoid_: calibration file (a report is not a model).
- **Rig document** — a registered rig written as a versioned document: `{version, reference, scale:
  {scale, evidence}, cameras: [{camera, referenceFromCamera: {rotation: {w, x, y, z}, translation:
  {x, y, z}}}]}`, each transform in the camera frame, its rotation the unit quaternion the rigid
  transform holds. What a registration's rig output writes and a later run binds back. Read strictly,
  as a camera-model document is, and then as a rig: a camera at least, none twice, the reference among
  them with the identity transform, every rotation a unit quaternion. A rotation read back may differ
  from the one written in its last bit, since the rigid transform renormalises what it is built from.
  _Avoid_: extrinsics file, registration file (a rig is not the report).
- **Distortion direction** — which mapping a distortion model and its coefficients define between
  ideal normalized coordinates and observed image coordinates. Forward and inverse Brown-Conrady
  models are distinct even when their coefficient sets have the same shape; projection and
  unprojection behavior follow the declared model rather than coefficient count. _Avoid_: Brown
  coefficients, interchangeable inverse distortion.
- **Built-in distortion models** — the closed initial set of exact camera distortion conventions:
  no distortion, Brown-Conrady 5, Inverse Brown-Conrady 5, Modified Brown-Conrady 5, Rational
  Brown-Conrady 8, and Kannala-Brandt 4. Each name identifies a formula, coefficient order, and
  distortion direction rather than only a coefficient count. _Avoid_: generic distortion vector,
  custom distortion plugin.
- **Projection status** — the explicit outcome of projecting or unprojecting through a camera model,
  distinguishing success from points behind the camera, coordinates outside a model's mathematical
  domain, and failure of an iterative mapping to converge. Failed operations do not communicate
  through NaN values or ordinary exceptions. _Avoid_: valid bool when the failure kind matters,
  finite result as proof of success.
- **Image containment** — whether a successfully projected pixel lies within the camera model's image
  rectangle. It is separate from projection validity: an off-image coordinate may be mathematically
  valid and useful to optimization even though it is not visible in the current image geometry.
  Pixel (0, 0) is the centre of the top-left pixel, as OpenCV and librealsense have it, so a W x H
  image spans [-0.5, W - 0.5) x [-0.5, H - 0.5).
  _Avoid_: out-of-bounds projection failure, visible when only bounds were tested.
- **Camera-model policy** — the requested lens family and the rule for choosing distortion-model
  complexity. Lens family is explicit by default; automatic selection is opt-in and compares a small
  family-compatible candidate set using held-out evidence and parameter stability. _Avoid_: auto
  distortion when the candidate family and validation rule are unspecified.
- **Camera-model capability** — a declared operation supported for a particular camera-model variant,
  such as projection, unprojection, calibration estimation, or import from external metadata.
  Representing and applying a model does not imply that every calibration backend can estimate its
  coefficients. _Avoid_: supported distortion model without naming the operation.
- **Camera-model stability** — the requirement that one camera model applies throughout a calibration
  frame sequence. Evidence of changing zoom, focus, stabilization crop, resolution, or other effective
  intrinsics fails the request; the report may identify suspected change points for diagnosis.
  _Avoid_: variable calibration when no time-varying model is produced.
- **Camera-model uncertainty** — justified uncertainty attached to intrinsic or distortion parameters
  when it has been estimated. It may be unknown and is never represented as zero merely because a
  backend did not compute covariance. Calibration stability is separate evidence and remains required
  for a reconstruction-ready verdict. _Avoid_: missing uncertainty as exact, solver covariance as
  guaranteed physical accuracy.
- **Camera-model applicability** — the capture conditions under which a calibrated camera model may be
  reused, including image geometry, crop, orientation, lens setting, and camera identity when known.
  Calibration fitness describes the estimate itself; applicability determines whether it is suitable
  for different footage. Its assessment is compatible, incompatible, or unknown; unknown requires an
  explicit downstream policy rather than inheriting validated trust. _Avoid_: camera match, same
  camera when settings may differ.
- **Calibration report** — the quality-bearing result of a calibration attempt, successful or failed:
  the estimated camera model when one exists, raw diagnostics, and a reconstruction-fitness verdict.
  Raw statistics retain the evidence behind the verdict but are comparable across calibration methods
  only when they measure the same validation evidence. It always includes structured held-out and
  deterministic-resampling sections; each contains evidence or an unavailable status with a reason
  when failure prevented computation. Parameter standard deviations or covariance remain optional and
  are identified as unavailable when not computed. _Avoid_: quality score when the result needs
  multiple diagnostics, confidence when no uncertainty model exists.
- **Reproducibility record** — report provenance sufficient to repeat a calibration or registration
  attempt: canonical input identities, backend and version, solver configuration, random seed, and
  execution policy. What a method alone uses (a board method's detector, pose solver and detection
  request, in calibration and registration alike) sits in a per-method record beside the fields
  every method shares. Normal execution promises reproducibility within stated numeric tolerances;
  deterministic-debug execution uses seeded, canonical, single-threaded processing where supported.
  _Avoid_: deterministic result when bit-identical floating-point output is not guaranteed.
- **Reconstruction fitness** — the primary task-specific verdict describing whether a calibration is
  rejected, exploratory, or ready for reconstruction. It summarizes explicit acceptance criteria
  without replacing the calibration report's raw evidence, claiming metric scene scale, or implying
  that independent validation has run. Cross-resolution criteria emphasize normalized or angular
  ray error (or a residual whitened by each observation's stated precision), held-out evidence,
  coverage, and parameter stability while retaining raw pixel error for diagnosis. Criteria come from a named versioned profile with optional explicit overrides. _Avoid_:
  accuracy, quality, validated calibration, metric-ready calibration, universal RMS threshold.
- **Calibration validation** — an offline assessment of a camera model against a paired validation
  dataset, producing evidence without controlling whether downstream processing continues. Validation
  is separate from calibration; a host or larger service decides whether its result is advisory or a
  gate. _Avoid_: calibration fitness, successful calibration.
- **Factory-model comparison** — diagnostic comparison between an imported manufacturer camera model
  and an independently estimated or validated model. Manufacturer parameters are not ground truth;
  readiness is determined from held-out geometric evidence and stability rather than agreement with
  the factory values alone. _Avoid_: factory ground truth, manufacturer accuracy test.
  *Measured by model comparison*: the real-camera fixture's manufacturer comparison reports the
  estimate's rays through the imported model (M15 slice 6, 2026-10-26).
- **Model comparison** — how far apart two camera models of one image geometry are, measured as
  where each sends the same rays: the mean and worst pixel distance over the image. It knows nothing
  of where either model came from, so it scores a calibration against a synthetic capture's ground
  truth and against a manufacturer's model alike. The rays are the EXPECTED model's, at every 16th
  pixel centre and the last row and column (so the corners, where distortion is strongest), each
  projected through the found model; a ray the found model cannot project makes the comparison
  infinite. The focal lengths' relative difference is reported beside it, not as part of it.
  `camera::compareModels` (`lain/camera/comparison.h`), and the `compareModels` node. _Avoid_:
  coefficient difference (two coefficient sets can differ while projecting alike, as a rational
  model's do), model error.
- **Rig comparison** — how far a registered rig is from an expected one, relative to the same
  reference camera: per camera, the angle between their rotations and the distance between their
  centres after the found rig's centres are scaled onto the expected one's by least squares. A
  scale-only fit is the whole alignment, since both pin the reference to the identity; a similarity
  fit could hide the reference camera's own error. An expected rig of another reference is derived
  again for the found rig's, never the found one rebased. Cameras are paired by identity; one only
  one rig holds is named and the rest compared, so a survey of some of a rig's cameras still scores
  it. It scores against a synthetic capture's ground truth or a survey alike.
  `camera::compareRigs` (`lain/camera/comparison.h`), and the `compareRigs` node, the first that
  consumes a registered rig. _Avoid_: rig error, alignment error.
- **Validation dataset** — observations paired with a camera model for offline validation and kept
  independent of the observations used to estimate that model. _Avoid_: calibration dataset when the
  same evidence was used for fitting.
- **Metric scale evidence** — evidence that can anchor a reconstruction to physical units, such as a
  known target, known camera baseline, or scene control points. It is reported separately from
  calibration fitness because valid camera intrinsics alone do not resolve monocular scene scale.
  _Avoid_: metric calibration, guaranteed metric measurement.

## Rig design — rig plans and the synthetic captures they produce

*(Designed 2026-10-21 to 10-22 as Milestone 15, being built on `feature/M15`; ADR-0028 and ADR-0029.
A rig is planned as it would be installed, and a synthetic capture is what that rig plan would have
recorded: camera geometry's methods run on it unchanged, and its ground truth scores them.)*

- **Rig plan** — the document a rig is designed in: the room, props and movers, the mounts with
  their placed cameras and lights, the specifications they use, the capture timeline, the seed and
  the scales. It is self-contained, holding its own copy of every specification it uses, so the same
  rig plan and seed always render the same capture. It is nominal: what was meant, before any
  realisation. _Avoid_: plan alone (an execution plan is the scheduler's), layout (a canvas's node
  positions), scene, rig (a registered rig is a result).
- **Rig plan document** — a rig plan written as a versioned document, in the camera documents'
  conventions: a datasheet length is a number with its unit in its key (`focalLengthMm`,
  `pixelPitchUm`), an angle has `Degrees` in its key, a position is `{x, y, z}` in metres, an identity
  a uuid string, and a distortion the camera-model document's `{type, value}`. A read is strict about
  its SHAPE (an unknown or missing key, an unknown name, an identity that is not a uuid is a named
  problem) and not about its CONTENT: a rig plan with a mistake in it still opens, so it can be fixed,
  and only realising it refuses. Frozen at version 1 since the first example rig plan was committed
  (M15 slice 7): a change to its shape is a new version with a migrator. _Avoid_: plan file, scene file.
- **Specification catalogue** — a document of camera, sensor, lens and light specifications kept for
  reuse. A rig plan copies a specification in from one, and can save one back out; it never links to
  one, so a catalogue edit changes no rig plan behind its back. A specification is known by its name
  within its kind, compared exactly, and two of one name are one specification when their documents
  are equal, so the one already there stands. A camera specification brings its sensor and lens with
  it. Copied in, one whose name the plan already uses for a different specification arrives under a
  numbered name, with the references to it following. Saved out over a different one, it asks:
  replace the catalogue's, keep both (the one saved numbered), or cancel. A catalogue is added to,
  never replaced: a file that is not a catalogue is never written over, and a new catalogue is never
  made over a file that is there. _Avoid_: library, linked spec.
- **Synthetic capture** — footage rendered from a rig plan, in the same shape as footage of a real
  rig, together with its ground truth: the camera models and poses the footage was actually rendered
  with. Judging a rig plan means running calibration or registration on its synthetic capture and
  scoring the result against that truth; the design tool itself does no reconstruction. On disk it is
  a folder: `rig/<camera>/frame.<n>.<ext>` (the footage, bound as M9 binds a rig's), `nominal/` and
  `truth/models/` (a camera-model document per camera, so either binds as the rig's models),
  `truth/poses.json`, `truth/rig.json` and `truth/board.json`, and `capture.json`, the manifest. The
  manifest is written last, only when every frame was, so **a folder without `capture.json` is an
  incomplete capture** and nothing reads it as footage. The manifest embeds the rig plan as rendered,
  its seed and scales the ones used, so that plan alone reproduces the capture. _Avoid_: synthetic
  dataset (it is a capture, consumed as one), simulation, test data when the ground truth is meant.
- **Ground truth** — what a synthetic capture was actually rendered with: every camera's realised
  camera model and realised plan-frame pose, and per frame the board's realised pose and each
  corner's true pixel in every camera that sees it. "Sees" means **in view**: the corner projects
  inside the image through the realised model, and the camera stands on the board's printed side.
  Occlusion by a pole or a prop is not tested, so a consumer matching detections by corner id finds
  no detection of a hidden corner rather than a wrong one. A rig document relative to one reference
  camera (the rig plan's reference, its first camera unless it names one) is derived from the poses;
  scoring a registration that chose another reference derives the truth again for that reference
  rather than rebasing the result. _Avoid_: expected result, reference data, nominal model (that is
  what the datasheet says, written beside the truth).
- **Nominal model** — the camera model a camera specification derives, as a datasheet would state
  it, written with every synthetic capture beside the realised ones. Registering with nominal models
  is registering an uncalibrated rig; registering with the realised ones is registering a perfectly
  calibrated one. It is the capture record's imported manufacturer model. _Avoid_: default model,
  factory calibration.
- **Viewport** — the designer's own view of a rig plan, through a pinhole the user steers. It is a
  preview: nothing it draws is ever written into a synthetic capture, and it never applies a lens's
  distortion. It draws the rig plan as planned: nominal poses, and each camera's frustum through its
  nominal model, so a fisheye's frustum shows the fisheye's field of view. A room is drawn as a
  **dollhouse**: each of its surfaces the eye is outside of is left out, so the rig inside is seen from
  any side. What a build of the plan would hold is seen by looking through a camera instead. What it
  draws over the plan (frustums, markers, paths, the floor's grid) is a draw. _Avoid_: camera view,
  preview render when a capture render is meant.
- **Draw** — a list of marks drawn over a render scene for whoever is looking, and that a capture never
  records: lines (a frustum's edges, a mover's path, a marker), triangles and grids (a floor's). A mark in
  the scene is hidden where the scene is nearer than it and drawn where it lies on a surface, whatever angle
  that surface is seen at; one on top is always drawn. Marks are drawn in the order they were added, a later
  one over an earlier. It is built afresh each frame and handed to the renderer with the scene. No mark is a
  surface, so a render of any into a distance target is refused. What rigplan's
  Viewport draws this way, its frustums, paths and markers, it calls its overlays. `render::Draw`.
  _Avoid_: overlay for the type (its name until 2026-12-22), debug draw, stroke (a line).
- **Capture render** — the image one placed camera records, rendered through its realised camera
  model, distortion included; the only source of a synthetic capture's pixels. It shares the
  viewport's scene and shading, and differs only in whose eye it is and which projection it uses.
  Looking through a camera while designing is a live capture render at reduced resolution, through
  its nominal or its realised model, so what it shows is what the capture will hold, shown as its
  sensor records it but without the noise. _Avoid_: viewport render, camera preview.
- **Intermediate image** — what a capture render rasterises before it remaps: pinhole **faces** at
  the camera's optical centre, each cut into **tiles** at most 4096 a side, which every device draws. It is
  either the front face alone or the cube's faces
  (front and four sides, never the back, since every camera model sees only Z > 0), whichever takes
  fewer texels. Either way it is fine enough that every step of a camera pixel spans at least m of its
  texels. It is shaded like the viewport and never written anywhere.
  _Avoid_: cubemap (a cube texture is what archimedes lacks, and a narrow lens uses one face), canvas.
- **Ray table** — what lain's own `unproject` gives a capture render, built once per camera model: the
  ray through every pixel corner. A sub-sample's ray is its pixel's four corner rays blended, which is
  the one approximation of the camera model a capture makes, and the table measures it (the
  interpolation error, in pixels) and is refused past a tolerance. A renderer's own: it builds one on
  the task pool the first time it draws through a model, and keeps it until it draws through another, so
  no host builds or holds one. _Avoid_: remap table, lookup table, distortion map (it maps pixels to rays,
  not pixels to pixels).
- **Render scene** — what `lain::render` draws: meshes placed in a world, the materials their surfaces
  show and the lights that light them, in metres, with no axis convention of its own (a render camera
  states its pose in the same axes). It knows nothing of rig plans: a rig plan's realisation at one frame
  is turned into one, and the viewport and every capture render of that frame draw the same one.
  Each instance holds its own mesh and materials, never an index into a list the scene keeps. It is a
  value, built and then drawn: a host builds a new one whenever what it shows changes, rather than
  editing one it drew. A renderer brings it to a device itself: each mesh and texture is copied once and
  kept while anything holds it, and the rest is written on every render. _Avoid_: scene graph (nothing in it is a hierarchy), world when the drawable content is
  meant, GPU scene (no device copy is a host's to keep in step with it).
- **Render camera** — what a renderer sees a render scene from: a camera model, a pose in the scene's
  world, in lain's camera frame, and the depths it draws between. Any camera model will do: an undistorted
  one is drawn directly (the viewport's, a distance cube's face), and a distorted one through its ray table,
  which is the renderer's choice and not the host's. Through a distorted one neither distances nor a draw
  are drawn yet. A value, made again whenever it moves: two are the same camera to a renderer when their
  models' parameters are equal. `render::Camera`. _Avoid_: view (the 2026-12-07 name), viewpoint, lens (a
  rig plan's lens specification), pinhole for the type (an undistorted camera model is one).
- **Render target** — a picture on the device that a renderer draws a scene into, of one kind chosen
  when it is made, which says what each pixel holds and how it is stored: **light** (linear and
  unquantised, what a measurement and a capture render read back), **distance** (how far the camera
  sees along each pixel's centre ray, for the visibility map) or **display** (light through lain's
  sRGB curve into 8 bits, for a pane to show); and of a number of rays a side its light is averaged over.
  A handle: its copies share one picture, which takes the size of the camera drawn into it. A pane keeps
  one, however many frames are in flight. `render::Target`. _Avoid_: framebuffer (archimedes' render
  target is one part of it), display (the 2026-12-08 type), canvas.
- **Visibility map** — a count over a plane of the rig plan (the floor, or a chosen height), of how
  many cameras see each cell unoccluded. Registration needs shared views, so a cell one camera sees
  is still a blind spot for it. It is geometry alone, of what never moves (the room, planes, boxes,
  poles, and props with neither a path nor a clip), read from how far each camera sees along its rays,
  its **distance cube** (the distance to the nearest surface on each face of a cube at its optical
  centre that its image reaches, drawn by the renderer: `rigplan::DistanceCube`), and lain's own
  projection: it describes the
  installation, not one frame. A cell is seen when the
  projection puts it inside the camera's image and the distance along its ray reaches it. It counts
  from the rig plan's nominal poses, as the viewport draws them. Predicting which camera pairs would
  register is left to registering a capture. _Avoid_: coverage (calibration's
  coverage is how widely features spread over one image), heatmap when the count is meant.
- **Sensor specification** — the body half of a camera: resolution, pixel pitch, its physical body,
  and where its optical centre sits relative to the mount, with the tolerances on sensor placement,
  and its sensor model. Pixels are square until a sensor needs otherwise. _Avoid_: camera body when
  the imager's geometry is meant.
- **Sensor model** — how a sensor turns the scene light a capture render produced into the image it
  records: a fixed gain to its full scale, read and shot noise, then quantisation and encoding. In
  a datasheet's terms: the gain turns light into a charge in electrons against the full well; shot
  noise (the square root of the charge) and read noise add in quadrature; a linear ADC quantises the
  charge at its depth and saturates at the full well; and each ADC code is encoded through the output
  curve (sRGB, Rec.709 or linear) at the output depth (8 or 16 bits), in grey or colour. It runs in
  lain's own code after the light is rendered, so the same light records the same codes on every
  machine: every step is exact arithmetic, and the curve is a fixed table. The light itself differs
  by device; the sensor model does not. The gain is fixed per sensor and never metered from the
  scene: auto-exposure, auto-white-balance and every other automatic adjustment are refused, since a
  detector's evidence must not change with what happens to be in view. _Avoid_: camera response, ISP,
  post-processing.
- **Noise scale** — the 0-to-1 number a realisation multiplies a sensor model's noise by, beside the
  deviation scales: 0 records the rendered light exactly. Each pixel's noise is drawn from the rig
  plan's seed, the camera, the frame and the pixel, by a counter rather than a running generator, so
  a pixel's noise is the same on every machine and however many threads record the frame. _Avoid_:
  deviation scale (a deviation is fixed for the life of a unit; noise is new every frame).
- **Lens specification** — the optical half of a camera: a fixed focal length, a distortion model
  and its coefficients, and their tolerances. Its distortion is stated in normalised image
  coordinates, so one lens means the same on any sensor. Its distortion tolerance is one percentage
  on the distortion's strength, scaling every coefficient together, so a unit keeps the lens's shape
  and differs in how much; a lens with no nominal distortion has none to vary. _Avoid_: optics, lens
  model.
- **Camera specification** — one sensor specification paired with one lens specification. Its
  nominal camera model is derived from the pair (focal length over pixel pitch, the principal point
  at the sensor's centre), never typed in, so each tolerance stays in the unit of the part that
  causes it. Placed cameras that share one share every edit to it; a camera that must differ is
  another specification, never an override. Single-sensor for now: a device with several imagers (a
  D455) is several specifications in one body, and waits for a camera-authoring view. _Avoid_:
  camera template (a template is a linked group's document), camera model (that is one set of
  intrinsics, not a nominal plus tolerances), camera type.
- **Placed camera** — a camera specification put into a rig plan: its own camera identity, the mount
  it is fixed to, and its pose on that mount. _Avoid_: camera instance, camera node.
- **Tolerance** — the symmetric bound a specification states for how far one parameter of a real
  unit may stray from its nominal value, in that parameter's own unit (a percentage of focal length,
  micrometres of decentring). A realised value lies within it. _Avoid_: noise (a tolerance is a
  fixed error of one unit, not a per-frame fluctuation), error range, Measurement (that bounds an
  observation's true value, not a part's variation).
- **Realisation** — one draw of every tolerance in a rig plan, standing for one physical build of
  it: each placed camera's realised camera model, which its capture renders use and its ground truth
  records. It holds the rig plan it is a build of, so the two are never paired by hand; the rig plan
  itself stays nominal. Each parameter's draw is a fixed unit deviation chosen
  by the rig plan's seed, the stable identity of what it belongs to (a placed camera's, a mount's, a
  placed light's) and the parameter's key, so an edit to one camera never re-rolls another, a rename
  re-rolls nothing, and two captures of one rig plan and seed agree. A duplicate is a new unit, with
  a draw of its own. A draw that does not make a valid camera model is refused with the camera
  named, never drawn again. _Avoid_: instance, sample, perturbed rig plan.
- **Deviation scale** — a number from 0 to 1 that a realisation multiplies a category's drawn
  deviations by: 0 is the nominal rig plan exactly, 1 is every parameter at its drawn place within
  its full tolerance. There is one per category, **intrinsic** (the camera specifications') and
  **installation** (the mounts' and placements'), locked together unless a user separates them,
  since intrinsic mismatch stresses calibration and registration where installation error mostly
  changes coverage. A seed fixes each deviation's direction, so sweeping a scale degrades the same
  build steadily rather than drawing a new one. _Avoid_: noise level, error amount.
- **Plan frame** — the world frame every rig plan is stored in: right-handed `XRightYForwardZUp`, in
  metres, with the floor at Z = 0, so a floor plan is the XY plane and a height is a Z value. It is
  one named convention, never metadata on a rig plan; if a user ever chooses another up axis, that
  changes how a rig plan is shown and edited, not how it is stored. An asset's own up axis is
  converted to it once, at import. _Avoid_: world frame unqualified (registration's frame is its
  reference camera's), scene frame.
- **Mount** — a rigid fixture with a pose in the plan frame, carrying any number of placed cameras
  and placed lights, whose poses are relative to it. A **pole** stands on the floor, with a height
  and a diameter, and is real geometry: it is in every capture render and occludes what is behind
  it. So a camera's optical centre, or a light, may not lie inside its own pole, as far as its
  tolerances could move it; a rig plan placing one there is refused. A **fixed point** is a bare
  frame with no geometry, for a camera fixed to a wall or ceiling.
  _Avoid_: rig (a rig is the cameras), stand, bracket.
- **Aim** — how a placed camera or light is turned on its mount, in degrees and in the mount's frame.
  At rest it looks along the mount's +Y with its image's down along -Z; then it rolls about its
  forward axis (clockwise as seen from behind), tilts about the mount's +X (positive looks up), and
  pans about the mount's +Z (positive turns left), in that order, so a pan never changes what tilt
  and roll mean. _Avoid_: orientation (it is three named turns, not a quaternion), direction.
- **Installation tolerance** — a tolerance on where a mount stands or how a camera is aimed on it:
  millimetres of position, degrees of pan, tilt and roll. A realisation draws them as it draws
  intrinsic ones, so a capture's ground truth is the realised pose of every camera, never the
  planned one. _Avoid_: placement noise, extrinsic error.
- **Capture timeline** — the frames a synthetic capture records, at one frame rate, every camera
  firing at the same instant (a genlocked rig, so by-position grouping is correct). Each frame is an
  instant: a global shutter with no exposure time, so nothing is blurred and nothing is skewed by a
  rolling shutter, and the capture says so. The rig plan itself does not move. _Avoid_: animation
  (that is a mover's), sequence when the frames of a capture are meant.
- **Current frame** — the frame of the capture timeline an editor shows: the viewport draws the
  movers there, looking through a camera shows that frame, and a key made with the Key action is made
  there, as is the key a mover dragged in the viewport is given when the frame has none. While a key
  is selected it is that key's frame; otherwise it is the editor's own, kept within the timeline and
  never saved. _Avoid_: time, playhead when the frame is meant.
- **Light specification** — what a datasheet states about one kind of light, as a camera
  specification does for a camera: its kind (point or spot), its beam, its output and its colour. A
  **placed light** is one on a mount, posed on it as a camera is. The first cut states little more
  than a kind, an intensity and a colour; brightness in physical units, colour temperature, area
  lights and shadows are later, and each lands as a field of the same two things rather than as a
  new one. _Avoid_: lamp, light source when the product is meant.
- **Room** — a parametric axis-aligned box in the plan frame, its floor, ceiling and four walls each
  switchable and each with its own material; resizing it moves its walls. Planes and boxes stand
  beside it for partitions and furniture, and anything more complex is a prop. The walls are named
  as a floor plan is drawn: north is +Y, east is +X. _Avoid_: environment map, level, set.
- **Prop** — a mesh asset placed in a rig plan, in its file's own materials, static unless it
  follows a path, when it is a prop mover. Its mesh keeps its file's own frame and units, and the
  prop states its up axis and how many metres a unit is, so the conversion to the plan frame happens
  once; it states too whether its mesh is a clip, rather than having that guessed from the file's
  name. _Avoid_: model (a camera model is something else), object, asset when the placement is
  meant.
- **Material** — how a surface looks, from a closed set: a flat **colour**, an **image texture**
  with a stated physical size per tile, or a seeded **procedural texture** with a scale in metres,
  rich in the features targetless methods need. A prop's mesh keeps its own MTL materials, drawn as
  the file states them: its diffuse colour times its picture, and its specular. A procedural
  texture is made into an image once per surface it covers, in lain's own code, so it has one
  implementation however it is drawn; its seed is mixed with that surface's identity, so two
  surfaces of one material never show the same pattern, which a targetless method would match as
  one. Any of them may add a specular sheen, as MTL states one, and is matte otherwise. _Avoid_:
  shader, texture when the whole surface response is meant.
- **Mover** — something in a rig plan that changes from one frame to the next: a **board mover**
  shows a board specification through the board renderer, so the board in a capture is the pattern a
  detector expects; a **prop mover** shows a prop, for moving content. A mover follows a **path**:
  poses keyed at frames of the capture timeline (never at times, so a change of frame rate moves no
  key off its frame), interpolated between keys linearly in position and by slerp in rotation, and
  held before the first key and after the last. A key aims its mover as a camera is aimed, so a
  camera with the same aim sees it face on and upright: a board's key places the centre of its
  squares, and a prop's stands it upright at rest, a pan being its yaw. A board is a printed sheet
  with a plain back, since the renderer lights both faces of a surface and a board seen from behind
  must not show its pattern mirrored. Cameras and mounts never move. A rig plan with a board mover
  renders a capture only where a board renderer exists, and is refused elsewhere rather than drawn
  without its board, whose ground truth would then describe corners the pixels lack. _Avoid_:
  animated object, actor, dynamic object.
- **Mesh clip** — a finite run of meshes at a frame rate, which a prop mover may play on a loop in
  place while its path moves it; a static mesh is a clip of one. A capture frame shows the clip
  frame nearest its time, never a blend, since the meshes of a clip need not share a topology. The
  first source is an OBJ sequence named by a frame pattern; a skinned animation is a later one.
  _Avoid_: animation (a path is animation too), mesh sequence, vertex cache.

## Graph boundary & host binding — the pipeline I/O model

How a graph gets its inputs and yields its outputs, without load/save *nodes*. A
graph declares an **interface**; a **host** supplies the inputs and consumes the
outputs. (M4 — being built; the vocabulary is settled, the mechanics are in
`WORK.md`.)

- **Boundary node** — a node that *is* part of the graph's interface, distinct from
  an internal compute node, and realised *as a node* (not as ports on the `Graph`). A
  **`GroupInputNode`** publishes host-supplied values into the graph; a
  **`GroupOutputNode`** exposes values for the host to read. Blender-group naming — and,
  like Blender, **one node holds many pins**: a graph's whole interface is these two
  nodes, not 2N. Pins are individually typed (`addBoundary<T>` per pin), so a fixed set
  of differently-typed pins needs no dynamic ports. _Avoid_: source/sink node (those are
  internal nodes that happen to have no input/output; a boundary node is specifically the
  *interface*).
  **Invariant: every Graph has exactly one of each.** None would leave the graph with no path
  in or out; several would be confusing and redundant, since one boundary node already grows
  dynamic pins. So `Graph` creates the pair on construction, refuses to remove either, and
  refuses a second — a totality guarantee like acyclicity, not an editor policy. Callers may
  rely on `boundaryInputNode()` / `boundaryOutputNode()` being non-null.
- **Bindable input / output** — the unit a host actually binds: a **named, typed pin**
  on a boundary node (a **`BoundaryInput`** / **`BoundaryOutput`** handle), *not* the
  node. `Graph::boundaryInputs()` / `boundaryOutputs()` flatten every boundary node's
  pins into one list, so a host binds pins without caring how many nodes host them.
- **Host** — whatever drives a graph and binds its boundary: **gui** (flowview —
  input from a file-pick or a live source, output displayed / saved on demand) or
  **cli** (input from args, output written). The graph is the same; only the binding
  differs. The host binds through the seam (enumerate boundaries → `setValue` each
  input → run → read each output `value()`), so it never names a concrete node type.
- **Boundary name** — the stable string that addresses one boundary (`"source"`,
  `"result"`) so a host can bind the right one (a cli arg → an input, an output → a
  file). Distinct from a node's display `name()`.
- **Group node / subgraph** — a node containing a graph, exposing selected inner ports as its own via
  the *same* boundary mechanism; the top-level graph is the outermost group. One mechanism at every
  level. In code it is an abstract **`GroupNode`** holding the port mirroring, with two concrete
  kinds below it (M7).
- **Inner graph** — the `Graph` a group node contains, reached through `Node::innerGraph()`, which is
  **const**: a contained graph is a definition, and mutable access to one belongs to the *inline* kind
  alone. (It used to be per-node always, because a `Port` held a persistent value and sharing would
  have made two instances stomp each other's intermediates. ADR-0012 moved values into an
  `Evaluation`, so that constraint is gone — see **shared definition**.)
- **Shared definition** *(M7)* — one `Graph` backing N linked groups, each with its own child
  `Evaluation`. Instances hold `shared_ptr<const Graph>`; a template edit **replaces** the definition
  rather than mutating it, which is what keeps "a `const Graph&` is concurrently readable" true once
  a definition is genuinely shared. Two instances therefore have **identical inner node ids** by
  construction — safe because a `PinKey` carries its level and each instance's child Evaluation is
  keyed by the group node's id in the parent. _Avoid_: patching instances in place; per-instance
  copies of one template.
- **Template cache** *(M7)* — canonical template path → `{shared_ptr<const Graph>, EditorTree}`. Its
  TYPE belongs to `flow::serialize` (loading and the self-link cycle guard live there); the INSTANCE
  belongs to the host, which is the only side that can see the events that invalidate it — a save, a
  reload gesture. Resolution order is **cache → cycle guard → build → cache**, so a partially built
  template is never stored; the injected resolver runs one step ahead of the lookup, since the
  canonical key is what it returns, so the FILE is still read per instance and the BUILD is what is
  shared. A definition containing an unresolved link is **not** cached, so a
  missing-then-created template heals with no gesture. It resets on document *identity* change, the
  same discriminator `CanvasIds` uses, so it survives edits and undo/redo.
- **Inline group** — a group whose recipe is stored **inside the parent document**. Editable in
  place; it is part of the parent, so its edits mark the parent dirty and ride the parent's undo
  history.
- **Linked group** — a group whose recipe lives in its own document (its **template**), referenced
  by path. **Read-only in place** — enforced by the type from M7, not by a flag each pane checks: it
  is exactly what the template says, so a template edit propagates to every linked group that loads
  it, with no per-instance diff. Per-instance variation
  is expressed by **exposing the varying value as a boundary pin**, not by overriding inner values.
  _Avoid_: "instance group" — "instance" stays the ordinary English word.
- **Template** — the standalone document a linked group is built from. An ordinary graph document;
  nothing marks it as a template but the fact that something links it.
- **Interface cache** — the linked group's pin names + types, recorded in the **parent** document
  beside the template path. Subordinate to the template (which always wins when present); it exists
  so a missing template degrades to a repairable placeholder with its wiring intact, and so a
  changed interface can be *diffed* and reported rather than silently dropping edges.
- **Active graph** — the graph the host's panes are currently pointed at, identified by a
  **path** of group nodes descended from the root. A host has one; descending into a group
  retargets the canvas, Inspector, Preview and Issues panes together. **Host binding is
  root-only** — below the root, a `GroupInputNode`'s values are driven by the parent's edges,
  so the Interface pane there edits the group's *interface* rather than binding it.
- **Rectification** — reconciling a linked group against its template on load: pins added,
  removed, or retyped since the parent was saved are diffed against the **interface cache** and
  reported, rather than quietly dropping the parent's edges.
- **Override** *(deferred — prefab-style)* — per-instance divergence from a template's recipe.
  Deliberately not built: parameterising via boundary pins covers the cases, and overrides need a
  template-stable address for an inner node plus conflict rules.
- **Cut-set** — the wiring that crosses a selection's edge, and therefore the interface a group made
  from that selection must have. Deduplicated by **source port**, not by edge: one producer feeding
  three selected inputs is one boundary pin carrying one value, not three pins carrying copies of it.
  Computing it is what `edit::groupSelected` does; `edit::ungroup` resolves each pin back to the
  direct edges it stood for. A selection a value **leaves and re-enters** has no cut-set — contracting
  it would need the group to run both before and after the nodes in between — and is refused; the
  graph itself is acyclic either way.
- **Moving a node between levels** — `Graph::extract` hands ownership over and the receiving graph
  adopts it **under the same NodeId**. Sound only because a NodeId is a uuid (ADR-0011): globally
  unique rather than unique within its graph, so identity is a property of the node and not of where
  it currently lives. That is what lets a host's per-node metadata — layout entry, canvas int, preview
  key — follow a node up or down a level by the key it already has.
  _Note_: this is why grouping is not a copy-and-delete. A rebuild through the serializer would mint
  nothing new (a load preserves identity) but would also lose anything the recipe does not capture.

## Port arity — one value, a collection, or many pins

Three distinct shapes; keep them apart (conflating the first two is a design trap).

- **Vector-valued port** — *one* pin whose value is a **collection**
  (`Port<std::vector<image::Image>>`): one connection, aggregate payload. Needs no engine
  support to **carry** — a `PortValue` holds any payload, so a port already carries a
  `std::vector<T>` (and shares it, rather than copying it per edge). Use when the *data*
  is a collection (a `CombineImages` op). Looking **inside** one is a separate capability,
  added for the map node (M8, [ADR-0014](docs/adr/0014-map-nodes-staged-planning.md)): a
  `PortType` carries `element` / `size` / `at` / `gather` beside `describe`, filled from
  `meta::traits::is_vector_v`, so the engine can split a collection across N children
  without core naming a payload type. `at()` **aliases** — it shares the producer's
  payload and points at element *i* — so splitting copies nothing; `gather` cannot, and
  costs N element copies.
- **Dynamic ports** *(a.k.a. variadic pins)* — a node with a **runtime-variable number
  of single-value pins**: N connections, N pins, added/removed/reordered at runtime.
  This is the engine feature (M4 vertical b). Use when you gather N *separate* upstream
  sources (a `GroupInputNode`'s N graph inputs; a `Merge` node). _Avoid_: "N inputs" as
  a phrase — say which of these you mean.
- **Multi-connectable port** *(fan-in; deferred)* — a **third** shape: *one* input pin
  that accepts **many** edges and aggregates them (N connections into one pin). Distinct
  from a vector-valued port (one edge, collection payload) and from dynamic ports (N
  pins). Deferred — it breaks the **single-source invariant** (`connect` reports
  `InputInUse`; `populateInputs` copies one upstream), *and* an unordered set of edges →
  an ordered `T[N]` is ambiguous / reshuffles on reconnect. **Not needed:** "N inputs →
  `T[N]`" is instead a **node reading its dynamic pins** as a collection (a `Merge`), which
  keeps stable pin order + single-source edges and reuses the vertical-b engine.
- **Output fan-out** — the single-source rule guards **inputs only**; an **output already
  feeds many inputs** (each copies the persistent value). No engine work — the one gap was
  the canvas (the link-detach flag must be scoped to input pins, else an output drag moves
  its link instead of starting a new one).
- **Merge / Split** — the bridge between arity shapes: **Merge** gathers many single
  values → a vector-valued port; **Split** takes a vector-valued port → many. (Merge as
  N *dynamic pins* is a strawman for the fan-in port above; deferred with it.)

- **Port-type registry** *(M4 b)* — the addable **port types** for dynamic ports, keyed by
  a display name (lain's Factory idiom, as for the node palette / codecs). `registerPortType<T>("Image")`
  captures `T` in a creator closure `(DynamicPortsNode&, name) → node.addDynamicPort<T>(name)`,
  so **flow core names no payload type** — the app registers `image::Image` / a future
  `Voxel`. A dynamic node's "+" menu is the registry's keys **filtered by the node's
  `acceptsPortType`** (a `Merge` takes only `Image`; a `GroupInputNode` takes any). No
  hardcoded set of pipeline types.

- **PortId** *(M4 b; widened M6 step 2)* — an **opaque, stable handle on one thing a node DECLARES**
  (the declaration-level analogue of `NodeId`, scoped within its node), so an edge and a
  `BoundaryInput` handle survive a pin being added/removed/**reordered** — identity is not position.
  It addresses **ports and params alike**: both are declarations, both are stored by the node and read
  back through the by-identity accessors `input(PortId)` / `output(PortId)` / `param(PortId)` (and,
  from M6 step 4, through `NodeEvaluation`). Every declaration draws from **one per-node counter**, so
  a param id can never equal a port id on that node — passing one where the other belongs finds
  nothing rather than silently finding the wrong thing. (The *name* is historical; read it as
  "declaration id". Renaming it would churn `PortAddress`, the edge format and three ADRs for no
  behavioural gain.)
- **Position** — a plain `std::size_t` into a node's port or param list, for **deliberate ordered
  iteration** only (the inspector, serialization, a boundary pin list, a dynamic Select's branches).
  Never stored, never durable: it moves when the list compacts. There is deliberately **no named index
  type** — the retired `PortIndex` alias existed only to be stored, which is the mistake the
  declaration-id contract exists to prevent. _Avoid_: `PortIndex`, `ParamIndex`, a stored position.

## Definition and evaluation — the recipe apart from its runtime state

*(M6 — BUILT. [ADR-0012](docs/adr/0012-definition-and-evaluation.md).)*

- **Definition** — a graph as a **recipe**: node kinds, params, edges, port declarations, names.
  Represented by `Graph`; execution treats it as const, and only explicit edits change it. Everything
  that serializes. What `toValue` already calls "the RECIPE".
- **Evaluation** — one graph's **runtime state**: its values and bookkeeping, plus one child
  Evaluation per contained group (N per map element), so it is a tree mirroring the definition's
  nesting. The host owns it and passes it to each scheduler invocation, which *updates* it — it is not
  a snapshot of one run. A cli creates and drops one; a gui retains one; a `SplitGroup` retains one
  child per stream. A host owns it **together with** the definition it belongs to, as one replaceable
  unit: in-place edits keep it, while a rebuilt Graph (load, New, undo) gets a new one even when node
  UUIDs match — its nodes are new objects with new Versions, and the **lineage** differs, so `prepare`
  refuses the pairing. It **does** span a **clone** (M14 slice 1, built), which carries the Versions and
  the lineage — `prepare` checks lineage, not the definition's address, so the Graph it last prepared
  against is the one it reads through, and must outlive those reads (which is why its one copy, a
  **published evaluation**, holds that Graph). Before dispatch, `prepare(definition)` creates,
  prunes and stabilises its storage. Scheduler entry holds a non-blocking **run lease**: reusing one
  Evaluation concurrently or recursively throws `std::logic_error` immediately, while distinct
  Evaluations — including two over the same definition — may run concurrently; the RAII lease releases
  on unwinding. _Avoid_: run, result, instance, slot, lazy worker-side insertion.
- **EvalPath** — which Evaluation, as a **coordinate**: a sequence of `{NodeId, index}` steps down the
  evaluation tree ("element 3 of the map in group X"). It names the same place across scheduler
  invocations, so a preview pinned to it shows that Evaluation's newest values. _Avoid_: run id.
  It was spelled `GraphPath` — a bare sequence of group NodeIds — for as long as a group had exactly
  one child, which made the graph walk and the evaluation walk the same sequence. **The map node is
  what makes them differ** (M8): a step becomes `{NodeId, index}`, where a group is simply index 0 and
  a map's index selects the element. The index is **positional** — position is the only identity a
  `std::vector` has — so a reordered collection rebinds each child and recomputes it rather than
  following it. It is also what the viewer navigates by: descending into a map defaults to element 0
  and the breadcrumb edits the index. Since M14 slice 7 it is **flow's own type**, `flow::EvalPath`
  (a vector of `flow::EvalStep {node, index}`). The scheduler addresses every step by it, because a
  run reports where each node computed and an Evaluation's address names nothing in a copy of it.
  flowview's `GraphPath` was deleted rather than kept as a second name.
- **Map node** *(M8 — [ADR-0014](docs/adr/0014-map-nodes-staged-planning.md))* — a group whose
  interior runs **once per element** of a collection: `MapNode` beside `InlineGroupNode` /
  `LinkedGroupNode`, owning its `Graph` and mirroring each inner pin **lifted**. An input pin
  **splits** or **broadcasts** according to its own declared type (`vector<T>` against an inner `T`
  splits; `T` against `T` broadcasts) — nothing is stored, the declaration is the mode. Outputs always
  gather, and a single suppressed element clears the whole output, because a `std::vector<T>` has no
  hole and a shortened one would silently break the positional correspondence. Unlike a group, a map
  **serializes its interface**: its mirroring is under-determined by one bit per input pin, so the
  ports cannot be re-derived. _Avoid_: SplitGroup (the working name in ADR-0012, retired — a map does
  not split a *group*).
- **Loop node** *(M11 — [ADR-0021](docs/adr/0021-loop-nodes-carried-state-per-iteration-staging.md))* —
  a group whose interior runs **once per iteration**, each iteration's carried outputs seeding the
  next one's inputs. Where a map's children are independent by construction, a loop's are sequentially
  dependent, which is what makes it a different execution shape rather than a variant. A loop is
  **bounded by construction** — a `count` input with a default, so an unbounded loop has no
  representation — and stops early when the interior says so. It **folds**: one result, never a
  collection. _Avoid_: Fold as the node name (ADR-0018 already uses the word for the host's frame
  loop, which is a different loop over different things); Repeat, Iterate, While.
- **Carry** *(noun; M11)* — one **paired** inner boundary pin, whose value on the output side becomes
  its value on the input side next iteration. Identified by its `PortId` pair, not by name, for the
  reason `portMap` already is: a rename must move a label, never behaviour. It is the whole reason a
  loop exists — a count loop with no carry is a map over a range. Mirrors outward as **two** ports: an
  input holding the seed and an output holding the final value. The adjective does most of the work in
  prose (*a carried pin*, *the carried value*); the ordinary VERB is unchanged and unrelated (*a port
  carries a `vector<T>`*). _Avoid_: accumulator (implies summing, and a carry is usually a
  replacement), feedback (suggests a cycle, which the graph forbids), state (spoken for by
  *Evaluation*), loop variable (that is the `index` pin). Losing either pin **prunes** the pairing
  rather than leaving half of one: the survivor then means exactly what an unpaired pin means, so
  derivation stays total and no reader has to distrust a stored fact.
- **Reserved pin** *(M11)* — an inner boundary pin the ENGINE writes or reads rather than the parent
  graph: `index` (which iteration this is) and `continue` (whether to run another). Not mirrored
  outward, and skipped by id rather than by name, so renaming one cannot change what a loop does.
  `continue` defaults to true, so an unwired condition is transparent while a wired-and-suppressed one
  means the iteration failed — the distinction `GateNode::enable` already draws. That distinction is
  also why a **Gate is the wrong tool for ending a loop**: `continue = false` stops it cleanly, while
  a suppressed `continue` is a broken fold and clears every output.
  **`continue` is a POST-test**, and this is the one thing about a loop that surprises: it is a value
  the body PRODUCES, so it is read after each pass and asked about the pass that just ran. A loop is
  therefore a **do-while** — `count` is the only pre-test, and only for its zero case (the fold
  identity). So a condition of `index < 4` runs **five** passes: the last one to run is index 4.
  Conditioning on `index` is re-implementing `count` with an off-by-one; `count` is the mechanism for
  "exactly N", and the condition is for what `count` cannot express — *stop when the work stops
  changing*, where one extra pass is meaningless. **Static**, not a
  dynamic pin (`addReserved`): serialization replays only dynamic pins. But *unlike* a Select's
  `selector`, a reserved pin is **not** simply rebuilt by the owner's constructor on load — it lives
  on the owner's INTERIOR, and a load replaces that interior wholesale, so the loader must declare it
  onto the graph it is filling, **before that body's edges resolve**. Its NAME is therefore stored:
  a reserved pin is renameable and an edge into one is name-addressed like any other, so an
  unrecorded rename unwires the condition and a while loop reloads as a count loop. Being
  not-mirrored is *not a refusal* — a reserved pin is **not a candidate** (`mirrorsPin`), while a pin
  `exposePort` refuses is one a user can act on and a host names; conflating them makes every loop
  report two problems forever. Being static is also what makes a reserved pin **not the user's to
  remove**: an editor's per-pin × removes only DYNAMIC pins, because every pin a user adds to a
  boundary node is dynamic and a static one exists only because the node that OWNS that graph
  declared it. Asked of the pin, so a host needs no idea which kinds have reserved pins; the rename
  stays available, since a reserved pin is renameable by design.
- **Stage / frontier** *(M8; generalised M11)* — a map's arity comes from a value computed **during**
  the run, so the plan cannot be complete before it starts. `expand()` refuses to descend into a map
  whose arity is unknown — that map is a **frontier**, and everything downstream of it is left out of
  this **stage**. `run()` loops: plan, execute the stage flat, prepare the children now that N is
  known, plan again. The gap between stages is the **second coordinator point** ADR-0012 left open, so
  *"a coordinator grows evaluation storage, a worker task never does"* survives intact, and each stage
  is still the one flat DAG both backends already run. A map raises a frontier **once**; a **loop
  raises one per iteration**, and what keeps the loop terminating is that a loop is bounded — the
  count bound is the staging loop's well-formedness condition, not just user safety. What a run has
  done to each frontier is **staging state**, held per frontier *address* and answered as a count of
  **preparations** (`Scheduler::Staging`), since only a count can say which raise this is. A map
  defers at most once **per enclosing iteration** — seeding a loop's next pass forgets what is staged
  inside its interior, because that subgraph is about to run again with new values — and a loop
  re-raises itself only when the iteration will finish in that stage, so an interior that deferred
  something of its own costs a stage rather than a partial answer. Generalised to a rule over every
  interior-bearing kind: **a node does not publish while its interior has deferred** — it contributes
  the interior's steps but takes no exit, so a downstream node waits a stage instead of recomputing
  on the previous stage's value (or, for a gather, on a cleared one). Being **deferred** and
  **raising a frontier** are different: only a map and a loop raise one, which is why preparing a
  frontier never has a group to prepare. _Avoid_: subflow,
  nested run, a per-map join barrier — independent siblings still plan into the current stage.
- **Node evaluation** — the view handed to `Node::compute` for one node in one Evaluation. Compute is
  const over the definition; it reads this node's evaluated inputs, writes its evaluated outputs, and
  may request another computation here, never by mutating the Node. A narrow non-owning capability
  over storage prepared before dispatch — not a public container, and not host inspection API.
- **Readiness** — ADR-0007's gate, *"every Required input carries a value"*: a join of declaration
  (`Port::required()`) and runtime, so it belongs to the Evaluation, which owns values and knows its
  definition. `evaluation.ready(node)` for hosts, `nodeEvaluation.ready()` inside compute; port-level
  presence is `hasValue`. _Avoid_: `Port::ready()` (which meant *has a value*) and `Node::ready()`
  (which meant *all required inputs do*) — one name for two concepts.
- **Version** *(per node, on the definition)* — bumped only when that node's recipe changes. An
  evaluation records the version it computed each node at, and staleness is the comparison. Invalidation
  is therefore **pulled** by an evaluation when it next runs, never **pushed** by an edit — an edit
  cannot reach the evaluations, and must not cost anything per stream. A Version is drawn from **one
  process-wide sequence** — at construction and at every bump — so no two node objects ever hold the
  same one unless one is a **clone** of the other; that is what lets an evaluation key its records by
  NodeId alone, since a different node put back at the same id can never match what its predecessor
  was computed at. Compared only for equality. _Avoid_: reading a Version as a count of edits.
- **Recompute request** *(per node, on one evaluation)* — runtime demand to compute that node again
  without changing its definition: a boundary rebind, group-entry publication, or on-request source
  rearm. It affects only that evaluation; a recipe edit uses the definition's Version instead. One
  verb everywhere: `Evaluation::requestRecompute(node)` targets one node and ordinary closure
  propagation carries it downstream, `requestRecomputeAll()` targets the prepared subtree at an
  EvalPath, and `NodeEvaluation::requestRecompute()` is the same concept from inside compute. A fresh
  Evaluation forgets all retained state. _Avoid_: `Graph::markAllDirty`, bumping a definition version
  to force one evaluation, a second verb for the host surface.
- **Boundary handle** — immutable definition metadata for one graph input or output: its
  `PortAddress`, name and declared type. One type, **`BoundaryPin`** (`BoundaryInput` /
  `BoundaryOutput` are aliases of it): they differed only in which node pointer they wrapped, and as
  pure metadata there is nothing left to tell apart. It carries no Node pointer with mutable values
  and performs no binding itself. Hosts call `evaluation.bind(BoundaryInput, value)` and
  `evaluation.value(BoundaryOutput)`; group entry uses the same bind operation on its child
  Evaluation — a graph's interface and a group's interface are one mechanism.
  _Avoid_: `BoundaryInput::setValue`, `GroupInputNode::m_bound`, `GroupOutputNode::value`.

- **Uuid** *(`lain::core`)* — a unique-at-creation identifier: RFC 9562 **v7**, minted with no
  coordination, because two people editing on two laptops have no coordinator. A **`NodeId`** wraps
  one ([ADR-0011](docs/adr/0011-node-identity-is-a-uuid.md)); `PortId` stays a per-node counter,
  since `{NodeId, PortId}` is globally unique once `NodeId` is. Generation is v7, **parsing accepts any
  well-formed UUID** — the id is opaque to us, and a hand-pasted `uuidgen` v4 must simply work.
  `shortString()` is the display form and truncates from the **tail**: v7 leads with a millisecond
  timestamp, so a whole graph's ids share their prefix and only the trailing random bits distinguish.
- **Node order** — insertion order stored explicitly by `Graph`, separately from id-keyed lookup and
  from topological execution order. `nodeIds()` exposes it; add appends, remove erases, and the JSON
  `nodes` array persists it. Topological order seeds from it. UUID comparison never defines any of
  these three.
- **Canvas id** *(flowview adapter)* — an opaque `int` required by imnodes, assigned bidirectionally
  from a durable `NodeId`, `PortAddress`, or edge (an edge being its destination `PortAddress`, since
  inputs are single-source) by the document-lifetime **`CanvasIds`** in `AppContext`. Allocation is
  monotonic and never recycled, so one int names one object for as long as the document lives — a
  dense per-frame table would let a deletion shift later nodes onto ids imnodes holds other state for.
  The mapping survives edits, graph navigation and UUID-preserving undo/redo, resets when document
  identity changes, and never serializes. It removes *cross-level id collisions*, not the
  per-navigation position re-seed and selection clear, which guard hazards inside imnodes itself.
  _Avoid_: casts from NodeId, arithmetic pin encoding, edge-vector indices, per-frame dense remapping.
- **Load vs paste** — the distinction stable ids make possible. **Load preserves identity** (the
  nodes come back as themselves, which is what let undo drop its positional ordinals); **paste mints
  new identity** (a copy is a different recipe that happens to be identical). The live instance of
  "paste" is a **linked template**: one file may back several linked groups in one document, so a
  resolved template is instantiated with fresh ids rather than restored. Nothing is lost, because a
  linked group's interior is never written to the parent — only its source path and interface cache.
- **Clone** *(M14 slice 1 — built, [ADR-0025](docs/adr/0025-runs-read-a-clone-gui-never-waits.md))* — the
  third way to get a graph, and the strictest: a clone preserves identity **and history** — the same
  NodeIds, the same per-node Versions, the same **lineage** — so it is the same recipe at the same
  point in its history. That is why one Evaluation spans clones while it can never span a load (whose
  nodes are new objects, with new Versions and a new lineage). A run reads a clone of the document, so an edit never races it. Linked-template
  definitions are shared by a clone, never copied. `Graph::clone()` over `Node::clone()`, which is pure
  — so every node kind has one — and a group kind that OWNS its interior deep-copies it there.
  _Avoid_: snapshot (the undo document), copy (says nothing about history), run copy, frozen
  definition.
- **Lineage** *(M14 slice 1 — built)* — the identity of one definition's version history: what says an
  Evaluation's records belong to this definition. Minted when a Graph is constructed or loaded (so New,
  Open and an undo restore each begin one), carried by a clone, and recorded by an Evaluation, which
  refuses a definition of another lineage — at the root and for every child. It replaces comparing a
  definition's address, which could not tell a rebuilt graph at a recycled address from the original,
  and rejected every clone. It is the **pairing rule**, not the thing that stops a false match: a
  Version is process-unique, so a rebuilt graph could never look clean — lineage is what makes pairing
  one with an evaluation of another document an error rather than a silent full recompute.
  At the root a mismatch is refused; for a child it means a fresh child, since an interior replaced
  wholesale (a re-resolved template) is legitimate. Opaque and in-process only — `flow::Lineage`, a
  counter behind equality, never stored or shown. _Avoid_: generation, epoch (both read as counters, which is what a Version is), graph id.
- **Identity admission** — the only point a Node receives its immutable NodeId. Ordinary
  `Graph::add(node)` mints; v2 load uses `add(node, requestedId)`. Because every Graph is born with its
  boundary pair, the loader stages headers and passes their saved UUIDs to `Graph{BoundaryIds}` before
  replaying the boundary definitions. No admitted node is re-keyed; a second boundary is reported and
  skipped, and a *missing* one is minted and reported — the pair is an invariant, not a payload.

- **PortAddress** *(M4 b)* — the conglomerate **`{NodeId, PortId}`**: the durable **in-memory**
  address of one port on one node. The unit edges and handles reference (an **Edge** is two
  PortAddresses, `{from, to}`). Holds **no direction** — an edge implies it by position, a lone
  address derives it from `Port::direction()`. Has `==` + `std::hash` so it keys selection / lookup.
  (The **on-disk** edge form addresses ports by *name*, not PortId — see `flow::serialize`'s
  name-addressed edges; PortAddress is the runtime primitive it resolves to.)

## Running while you edit — the host's side of a run

*(M14 — every slice built: runs are off the frame loop under all three triggers, a run reports each
node as it goes and each result lands as it finishes, freshness is drawn in all five states, and Run
Selection brings just the selection up to date.
[ADR-0025](docs/adr/0025-runs-read-a-clone-gui-never-waits.md).)* A gui
host keeps its document editable while a run is in flight. These are the words for how a run is
started, stopped and shown.

- **Run trigger** — what starts a run, chosen per document: **Live** (every change, including each
  frame of a drag), **On commit** (when a gesture ends), **Manual** (only an explicit Run). A choice
  about how expensive the graph is, which is why it travels with the document: **saved with it, but
  not an undo step** — undoing edits made before a switch to Manual must not flip a slow graph back
  to Live. Absent from a file means Live. Under Manual *every* change waits for Run, a document swap
  (New, Open, an undo) included, so the panes stay empty until then. Never switched automatically.
  _Avoid_: auto / semi-auto (say which trigger), debounce (there is no timer: the delay worth
  waiting depends on the run's cost, unknowable before it runs).
- **Committed edit** — a gesture that has ended: a click, a connect, the release of a drag. The unit
  undo records and **On commit** runs on, so a slider drag is one committed edit however many frames
  it spans. _Avoid_: change (every frame of a drag is a change; only its end is committed).
- **Superseded run** — a run a newer trigger has cancelled. It stops starting node computes and plans
  no further stage; the crossings between levels (a group's entry and exit, a map's gather, a loop's
  fold) still run, since they only copy values. A compute already running finishes, or **gives up** if
  its node asks whether it was cancelled and hears yes. What finished normally is **kept**, since its
  Version still matches for every node the edit did not touch; what gave up, and everything the run
  never reached, stays **Stale**. _Avoid_: aborted run (implies its work is discarded — it is not),
  killed.
- **Run control** — the host's hold on one run in flight, `flow::RunControl`: it cancels the run and
  reads its progress (node computes planned and finished, summed across stages), from any thread. One
  per run — the run that supersedes it gets a fresh one. It also carries the host's **run observer**.
  _Avoid_: token (it carries progress too), handle (a multi handle is a different thing).
- **Run observer** — what a host is told as a run goes, `flow::RunObserver`: when a stage has
  finished, called while nothing is running, the one point inside a run where the evaluation may be
  copied; which nodes each stage **owes**; which nodes a pull **leaves owed** — outside the cone it
  was asked for but fed a new value past it, so marked stale and never Queued, since the run will not
  compute them; and when each node compute starts and each step finishes, with the node's **node
  record**. Every report names its node by EvalPath. The per-node reports
  arrive on whichever thread ran the step, so they are `noexcept`. _Avoid_: callback, listener, stage
  observer (retired: the stage report is one of its methods).
- **Node record** — one node's runtime state in one Evaluation: its port values, the Version it was
  computed at, whether a recompute is owed, and why its last compute failed. It is what the stale
  closure compares (a node with *no record* is stale). A copy of one, `flow::NodeRecord`, is what a run
  hands its observer as a step finishes, and what a host **folds** into its published evaluation so the
  node's result shows the moment it lands. _Avoid_: completion record (WORK.md's planning name),
  result, snapshot.
- **Runner** — flowview's coordinator: the thread that calls the blocking `run()` over a clone, one job
  at a time, and hands the frame loop each publication and how each run ended. The host decides WHEN to
  run (the trigger); the runner only runs. _Avoid_: executor (the task pool's word), worker.
- **Published evaluation** — the copy of an Evaluation a host's panes read while a run holds the
  real one: refreshed as results land (whole at a run's START, at stage boundaries and at run end, and
  in between per node as each finishes — a node record **folded** in, each node the run **owes** marked
  so, which is what keeps its staleness sound while it fills in piecemeal), and written directly by the
  host for a **pending binding**. A run's records always fold onto a copy of the clone that produced
  them, which is what the start publication is for. A view of the newest results,
  located by the same EvalPath — not a record of one execution. It **holds the definition it reads
  through** (the clone its run read), because an Evaluation's reads go through the graph it was
  prepared against — so the copy and that graph are one value, `flow::PublishedEvaluation`, and there
  is no other way to copy an Evaluation. A host only READS one: it can never be run, since a second
  working evaluation branched off the first would be a fork (deferred). _Avoid_: snapshot (the undo
  document), cache, result.
- **Pending binding** — a boundary value the user has bound that no run has consumed yet. Applied at
  the next run's start, after that run's prepare (so a pin added since the last run receives it); shown
  at once in the published evaluation, so the value the user just set is the value they see — and laid
  over any publication from a run that started before the binding was taken. Not a document change, so
  undo ignores it — as it ignores every binding.
- **Freshness** — whether a node's *shown* value reflects the document. A second axis beside
  readiness (which says whether a node *could* run), with five states:
  - **Stale** — it does not: the node's Version differs from what its shown value was computed at, a
    recompute request is pending, it has no shown value at all, **or anything upstream is Stale** —
    including, for a node inside a group, anything upstream of the GROUP, since its interior was fed
    the group's old inputs. The last clause is the one a per-node comparison misses. It is the
    engine's own rule: the **stale closure** (`flow::StaleClosure`), which the scheduler plans from
    and the host asks, one level at a time, each level told by the one above whether its boundary is
    being handed new values.
  - **Queued** — Stale, and part of the run in flight, not yet started: a stage has **owed** it. Distinct
    from Stale because under **Manual** a Stale node waits for Run, and "will update by itself" is a
    different message. A cancel ends it at once, since the run will start nothing more.
  - **Computing** — its step is running now; it stays so through a cancel until the compute finishes.
  - **Current** — not Stale. *Just updated* is Current plus a moment's highlight, not a state.
  - **Failed** — its last compute failed, and the message goes to Issues. Two doors: it THREW (it
    stays Stale and is retried), or it **failed without throwing** — called `NodeEvaluation::fail`
    with a reason, because it could not produce its outputs and knew why (no backend in this build,
    inputs that disagree). That node is computed, its outputs empty so downstream is suppressed, and
    the failure is kept until an edit makes it compute again: it is the node's answer to these
    inputs, not an accident to retry (ADR-0025, amended 2026-10-02). Either way the run RECORDS it
    against the node, in the evaluation it happened in (`Evaluation::failure`), so a failure in one
    map element or one linked-group instance is found there and nowhere else; the next compute of
    that node that gets through without failing (suppression included) clears it. A node that
    refuses says so through `fail`, never only through a log — a log line is invisible in the gui.
    _Avoid_: refusal for the record itself (it is a failure whichever door it came through).
  A group, map or loop shows the most active state inside it, and one order settles every contest,
  its own included: **Computing, Failed, Queued, Stale, Current**. A failure outranks waiting, so it
  shows the moment it lands. _Avoid_: dirty (retired with M6), up to date / out of date, running /
  updating (a *run* is a scheduler invocation; a node *computes*).
- **Run Selection** — a run of just the part of the stale closure in the selected nodes' upstream
  cone: the way to say "get me this far" on a graph too slow to run whole. What it does not reach
  stays **Stale**, never Queued. Available under every trigger, as Run is, but it answers only its own
  ask: under Live or On commit a pending change still gets its whole run, which supersedes it, so it
  matters most under Manual. Inside a group it runs the root-level group the level on screen is in,
  whole. _Avoid_: partial run, preview render.

## Value display — two purposes, two seams

Rendering a port's value splits by *purpose*; don't conflate them.

- **Text** *(cli dump, debug, inspector labels)* — **`meta::toString<T>(const T&)`**
  (`lain::meta`, fmt-free): best-effort stringify — `bool`→true/false, a member
  `toString()`, else an ostream operator, else the type name. Unlike
  `lain::string::format` (which needs a *formattable* type), it always produces
  something. A type opts into a nice text form just by exposing `toString()` — there
  is **no central `holds<int>/holds<float>/…` ladder**.

- **Diagnostics** *(every `lain::log` call)* — `log.h` includes `lain::string`'s generic
  `fmt::formatter`, so a bare `{}` renders any type exposing `toString()` and a log site
  never spells `.toString()`. The formatter's *home* is `lain::string` (which keeps the fmt
  dependency out of `lain::core`); its *consumers* are here. **The dependency runs one way:
  `lain::string` must never link `lain::log`**, so a diagnostic wanted inside `string` goes
  to its caller instead. A type that is both a range and has `toString()` would be ambiguous
  with fmt's range formatter — none of lain's is, and `core::Range` is the one to watch,
  since a `begin()`/`end()` on it would fire that tree-wide.

- **PortType** *(the per-type flyweight)* — `flow`'s **`PortType`** (`porttype.h`)
  bundles a declared type's reflective facts — `type_index`, human `typeName`, and a
  `describe(PortValue)` bridge over `meta::toString` — into **one static instance per
  type**. A `Port` holds a single `const PortType*` (not a copy of each fact), captured
  at `addInput/addOutput<T>`. `Port::type()` / `typeName()` / `describe()` forward
  through it. This is **the extension point for per-type facilities**: a new one becomes
  a field on `PortType`, never another functor on every `Port`.

- **GUI view** — showing a value richly (a *thumbnail*, a *player*, not the string
  `"500 frames · 3840x2160"`) is a separate seam from `describe()`: flowview's
  **`ValueViews`**, a registry of viewers keyed by `type_index`, sibling of `ParamEditors`
  (that one is how a type is WRITTEN, this is how it is SHOWN). Built at M10 slice 7, with
  two customers: `image::Image` and `media::FrameSequence`. It has **two halves**, because a
  value is shown in two places with two different lifetimes:
  - a **poster** — the still image that stands for the value in a *list* (an Inspector or
    Interface thumbnail). It goes into the host's preview cache, which is rebuilt on an
    **edit**. A poster is a `PortValue` rather than an `Image`, so the image case can *alias*
    its own payload and cost a refcount bump; a sequence's is its first frame, decoded.
  - a **view** — the full pane rendering, which owns **view state**: an image's zoom and pan,
    a player's position and its own decoded frame. That state changes with **no edit at all**,
    which is precisely why it cannot live in the cache.

  A type with no view registered is text through `describe()`, exactly as before — that
  fall-through is the seam's default, not its absence. The cli remains its own adapter (it
  reads back pixels); nothing in `flow` knows any of this exists.

## Color & display — the non-encoding swapchain

Everything drawn to a swapchain image writes **display-ready sRGB bytes**: the stored
value is already sRGB-encoded and presentation-ready. The swapchain render pass is
**non-encoding** — the driver does *not* apply the linear→sRGB transfer function on store
— so each producer encodes for itself.

- **GUI** emits its native, already-sRGB colors as-is. This is why a **non-encoding**
  swapchain is required: an auto-encoding (sRGB-format) framebuffer would encode ImGui's
  sRGB colors a *second* time → **GUI washout** (the too-bright/pale symptom that motivated
  this model). See [ADR-0002](docs/adr/0002-non-encoding-swapchain-for-gui-color.md).
- **General rendering** (non-GUI, typically linear-lit — e.g. a future 3D `flow` node)
  must **encode in-shader** to display-ready sRGB before writing. It gives up the hardware
  auto-encode by design, in exchange for GUI and general content sharing one swapchain pass
  (which also sidesteps the MoltenVK mutable-format two-pass flicker bug,
  [MoltenVK#2261](https://github.com/KhronosGroup/MoltenVK/issues/2261)).

**Surface-agnostic GUI correctness** is the invariant that the GUI is pixel-correct
whatever swapchain format acm selects. It is met by **preferring a non-encoding
(UNORM-format) surface** — now archimedes' *default* `SurfacePreferences` (BGRA then RGBA,
`SrgbNonlinear`), so `lain::app` inherits it with no code of its own. The swapchain stores
raw bytes while its colorspace stays `SrgbNonlinear`, so the compositor still reads them as
sRGB. The fallback for a driver that
offers *only* an sRGB surface is a **UNORM alias view** (a UNORM-format view of the sRGB
image via `VK_KHR_swapchain_mutable_format`, rendered through with no encoding) — designed,
not yet built (dormant on MoltenVK, which offers a UNORM surface).

## The `image` library — CPU rasters, typed and tracked

`lain::image` is the CPU-side raster foundation. It names no GPU/UI types, so an **Image**
rides a `flow` port like any payload. Vocabulary, three axes kept apart:

- **PixelFormat** — a pixel's byte layout: **ColorModel** (the channel set + order —
  `Gray`/`GrayAlpha`/`RGB`/`RGBA`) × **ChannelType** (per-channel storage — `U8`/`U16`/`F32`). The
  primary runtime handle. Its **PixelFormatDescriptor** is the per-format fact-bundle
  (channel count, bytes-per-pixel, has-alpha), looked up from the format. Formats a codec meets
  that lain can't represent (indexed, sub-byte, colourkey, non-sRGB/ICC space) are expanded
  losslessly by the reader, never silently — see [WORK.md](WORK.md) M3.
- **Color** — a pixel *value* of a given PixelFormat: N channels of T, a strong type over a
  `math::Vec`. It is **layout-neutral** — *which* channel is which is the PixelFormat's
  business, not the Color's.
- **Image** *(the single owner)* — extent + PixelFormat + a byte buffer, plus the two tracked
  tags below. It is the sole owner of its pixels; **ImageView** is a non-owning, typed,
  strided view *over* an Image's bytes (obtained via `as<Color>()`) — the "iterate over
  pixels, not bytes" surface. Views never own.
- **ColorSpace** *(tracked, enforced)* — the transfer/encoding axis (`Unspecified`/`Linear`/
  `sRGB`/**`BT709`**), a property of the Image, **separate from PixelFormat** (sRGB and linear share a
  byte layout but not a meaning). `BT709` arrived with video (M10): it shares sRGB's primaries and
  differs only in transfer, so tagging decoded footage `sRGB` would be a silent ~5–10% error in every
  blend, while tagging it `Unspecified` would make it unprocessable under op-class enforcement.
  BT.601, BT.2020 and the HDR transfers (PQ/HLG) are **reported and refused**, not relabelled — they
  need different primaries or a real HDR model. **AlphaMode** *(tracked, enforced)* — whether color is
  premultiplied by alpha (`Unspecified`/`Straight`/`Premultiplied`), meaningful only for
  alpha-bearing formats. Both default `Unspecified` (be explicit).
- **A tag is a CLAIM, and only a codec that read one may make it.** What a reader and writer may say
  about colour is [ADR-0020](docs/adr/0020-codec-colour-tag-policy.md)'s: a reader states only what
  the file states (untagged, or a space lain cannot represent, is `Unspecified` — "one we can't hold"
  is not "none"), and a writer records the tag when the format can state it and **refuses** when it
  cannot, rather than writing a file that reads back as something else. Which spaces a format can
  hold differs and is not a defect: TIFF states a curve exactly and carries all four, PNG cannot spell
  `BT709` apart from `sRGB`, JPEG can state only what its JFIF header implies. **Video is the one
  medium that guesses** — untagged footage is `BT709` with a log line — because a delivery-coded
  stream is always a picture encoded against *some* transfer, where a still may be a mask, a
  heightmap or a depth pass.
- **No implicit conversion.** Nothing auto-converts space or alpha (a round trip sheds
  accuracy). The one verb **`convert`** is overloaded on its *target* — `convert(img,
  PixelFormat | ColorSpace | AlphaMode)` — and is direction-agnostic (converting to the value
  the Image is already in is a no-op). See [ADR-0003](docs/adr/0003-tracked-enforced-colorspace-alphamode.md).
- **TransferCurve** *(the pair is the type)* — a ColorSpace's two transfer halves as ONE value,
  `{toLinear, fromLinear}`, answered by **`image::transferCurve(ColorSpace)`**. The pair is what a
  colour space *is* on this axis, so it is something you get whole or not at all — which a public
  `toLinear` / `fromLinear` pair permitted being half-written, reversed, or drifting apart across two
  switches that had to independently agree. Each pair is a `constexpr` constant built beside the two
  curves it pairs (`kSrgb{srgbToLinear, srgbFromLinear}`), so the switch maps a space to a **curve**
  and can get no direction wrong; the curves are named **space-first** so each pair sorts adjacent
  and the suffixes mirror the members, making a reversed or cross-standard pair visible by eye. It has
  **its own header** (`transfercurve.h`), not a place beside the enum as `formatDescriptor` has: the
  curves need `math::pow` where that descriptor needs nothing, and `colorspace.h` is include-free and
  reaches every consumer of the tags. The identity pair is a static member —
  **`TransferCurve::identity()`** — so the one generic name this cluster needs is scoped to the type
  rather than added to the library-wide `image::detail`; a nested `detail::transfer` was built for
  that and removed, because **a file does not scope names** and removing the name does.
  Composing through linear light is the curve's business, not a caller's,
  which is what keeps *adding a standard* to one curve pair and no new dispatch. **Resolve it once
  per asset**, not per channel — readability, not speed: the two are within noise of each other,
  since a `pow` dominates either way.
  It is a **behaviour table, not a descriptor** — nothing about sRGB's 0.04045 is derivable from the
  enumerator, so the model is flow's `PortType` flyweight, not `PixelFormatDescriptor` (whose own
  comment defines a descriptor here as *"pure derivable data with no identity"*). It is not
  `ColorSpaceTransferCurve` either: `PixelFormatDescriptor` carries its enum because "descriptor"
  means nothing without a subject, while a transfer curve is a complete object, and *transfer* is
  already this axis's word (`colorspace.h`'s own prose, TIFF's `TRANSFERFUNCTION`, FFmpeg's
  `AVCOL_TRC`). _Avoid_: a `toXXX` / `fromXXX` pair for a two-way conversion — the standing
  preference bites hardest where a pair looks inevitable because one end is a canonical
  intermediate; naming it for the **space** rather than the curve, which invites the primaries and
  matrix ADR-0003 keeps out of this axis; a generic name in the flat `image::detail` (`identity` for
  a do-nothing function was the `image::descriptor` -> `formatDescriptor` problem one level down —
  putting it on the TYPE is what let the plain name stay); and a `default:` arm in that switch, which
  silences
  nothing today and deletes the `-Wswitch` guard that makes adding a standard safe.

- **A pair is a TYPE only when the halves are assembled at runtime.** `TransferCurve` earns being a
  value because a `ColorSpace` arrives from a file, so a switch picks the two halves and could pick
  the wrong pair — that mispairing is the invariant the type buys. `image::detail`'s `toUnit<T>` /
  `fromUnit<U>` are the same "to and from a canonical intermediate" shape and deliberately get no
  such treatment: they are selected by **template argument**, so they are two instantiations rather
  than two things anyone pairs, and a `ChannelScale<T>` would pair something that cannot be
  mispaired. They are also the *original* of the pattern — the transfer curves were named after them
  — and were always private, which is why they never became the complaint the public `toLinear` /
  `fromLinear` pair did. _Trigger_ that would flip this: a **runtime** channel-type dispatch
  (`PixelFormatDescriptor` already carries a `ChannelType`; nothing normalises through it today
  because `visit()` fans out to a compile-time `T`).

### Op-class enforcement

An operation's space/alpha requirement follows its **class**, and a violation is loud
(`log::ensure`: assert in debug, log + invalid Image in release) — never a silent wrong result:

- **Value-blending / cross-pixel** (`convolve`, `sharpen`, `resize`, arbitrary `rotate`,
  `RGB→Gray` luminance) — require **`Linear`** and, for alpha formats, **`Premultiplied`**
  (blending in sRGB or with straight alpha is wrong).
- **Nonlinear per-pixel tone** (`gamma`, `contrast`) — require **`Straight`** (a nonlinear
  curve on premultiplied color is wrong).
- **Pixel-rearranging / linear-scale** (`crop`, `rotate90`, `brightness`, `clamp`) — agnostic.

## Loading — bytes in, decoded assets out

The path that turns a file into an in-memory asset, split by concern so no one library
becomes a junk drawer. Transport (getting bytes) is separate from codec (decoding them), and
both sit behind service-shaped seams. See [ADR-0004](docs/adr/0004-static-linking-service-shaped-seams-over-thorax.md).

- **Service-shaped seam** *(the convention)* — a subsystem exposed as a **namespace of free
  functions over a hidden singleton** (the `lain::log` shape), so an internal singleton or a
  future `thorax::service` can back it interchangeably with no caller change. `lain`'s answer to
  anything that would otherwise be a **floating global**. _Avoid_: manager object, service class
  (on the public surface).

- **Buffer** *(the owned byte region)* — an **aligned, fixed-size, single-owner** block of bytes,
  in `lain::memory`. Defined by its **refusals** as much as its contents: no `resize`, no byte
  `operator[]`, alignment guaranteed — the affordances a `std::vector<uint8_t>` wrongly exposes.
  Move-only for now; a non-owning slice (**BufferView**) and a refcounted share (**SharedBuffer**)
  are later derivations. _Avoid_: Block (marv's name), Bytes, blob, `vector<uint8_t>` as a stand-in.

- **Allocation seam** — the `memory::alloc(size, align)` / `dealloc(ptr, size, align)` free
  functions a **Buffer** routes every allocation through. The **sized, aligned** shape keeps it
  pool-ready: the backing is plain aligned allocation today and a recycling pool drops in behind
  it unchanged. The *manager* (mimalloc / marv / custom pool) is a backend chosen by profiling,
  not a type in any signature.

- **The four verbs** *(io's naming rule)* — which word a loading function gets is decided by
  **what it hands back**, not by which library it sits in. `read` / `write` move **bytes at the
  transport** (`io::read(uri) -> Buffer`); `load` / `save` turn a uri into a **whole typed asset**
  (`io::image::load`, `io::data::save`); `encode` / `decode` convert a **typed value and format
  bytes** (`ImageWriter::encode`, `DataReader::decode`, `VideoWriter::encode`); and `open` yields a
  **lazy handle** (`io::openStream`, `io::image::open`, `io::video::open`, `io::sequence::open`).
  `Reader` / `Writer` are the **classes** and `encode` / `decode` are what they *do* — not a
  collision.
  The rule was **found, not invented**: the tree already ran it and had never written it down, so
  the one function disagreeing (`io::image::openSequence`) read as normal until the rule was stated.
  Its two deliberate exceptions are part of it, not blemishes on it: **`createStream`** is an open
  named for being **destructive**, and **`openWriter`** opens a handle whose pushes are `encode`.
  _Avoid_: a fifth verb for a fourth thing; `write` for anything but bytes; naming a function for
  the noun it returns (`openSequence`) rather than for what it does.
  **`parse` is not a fifth verb.** The four above name what a **loading** function hands back, and
  `parse` is **text to a value, fallible, answered as an `optional`** — it sits BELOW all four rather
  than beside them, which is why `Version`, `Range`, `Uuid` and `Uri` have each answered to it since
  long before the rule was written. **`core::parse<T>` / `core::parseAt<T>`** are the primitive all
  four are built out of: `parse` takes the whole text or nothing, `parseAt` reads a leading run and
  advances a position, and `parse` IS `parseAt` plus *nothing was left over* — so a caller wanting
  the looser reading asks for it by name instead of forgetting a check. **One policy, two
  mechanisms**: an integral type reads through `std::from_chars`, a floating one through `strtof`,
  because libc++ marks floating-point `from_chars` introduced in macOS 26 and so it is unreachable
  for an ordinary deployment target. A caller is told none of that, and a test — not the code's
  arrangement — is what holds the two arms to the same answers. _Avoid_: a `toInt` / `toUInt` family
  (the standing preference against `toXXX` / `fromXXX` reaches here); a hand-rolled digit scan, which
  is locale-dependent through `std::isdigit` and wraps on overflow instead of refusing; and a
  per-caller parser written because one type's mechanism is awkward — the awkwardness belongs behind
  the seam, which is the point of having one.

- **Encoder options** *(`ImageWriterOptions` / `VideoWriterOptions`)* — what a caller may tell a
  writer beyond the asset, and the rule is that it names **the job, never an encoder's knob**. The
  three still codecs spell one question three incompatible ways (a zlib level 0-9, a tiff
  *algorithm*, a jpeg quality), so a seam carrying any of those spellings would be carrying one
  codec's vocabulary — the same reason a **codec family** names `h264` rather than
  `h264_videotoolbox`. A caller says **Compression** (`Default` / `None` / `Fast` / `Small` — how
  hard to squeeze, no pixel changed) or **quality** (1..100 fidelity, lossy formats only), and each
  codec maps that onto whatever it actually has.
  Three things hold it honest. **`Default` means what that codec already did**, not what the library
  defaults to — read the other way, a TIFF would fall back to uncompressed and every file lain
  writes would silently grow. **The two fields never merge**: libtiff spells its deflate *level*
  `ZIPQUALITY`, and one field meaning fidelity in one codec and speed in another is a value that
  disagrees with itself. And a codec **ignores what it cannot use**, which is only safe because a
  host can ask first: **`canEncode`** is whether the format can *hold* this image (ADR-0003 /
  ADR-0020 — no knob moves it), **`isLossy`** is whether encoding discards fidelity, and it is the
  second that decides whether a quality control is offered at all. _Avoid_: a per-format options
  struct (the host then names codecs), a string key-value bag, an encoder's own number on a command
  line or in a document, a quality that secretly sets a compression level.

- **IO scheme** — a **byte-transport backend keyed by URI scheme** (`local` now; `remote`/`s3`
  later). `lain::io::read(uri) → Buffer` dispatches to one. **Media-agnostic** — `io` never
  decodes; it only moves bytes. `read` is a **whole-asset** read (the resource in one `Buffer`).
  _Avoid_: loader (that's a Reader).

- **Name pattern** *(`lain::string::Pattern`)* — literal text with named holes, `<key>` or
  `<key:spec>`: `shot.<frame:04>.png`. **One type, both directions** — `format()` fills it from a
  **Dictionary**, `match()` reads a real name back into captures — because a writer and a reader
  that disagree about where the number goes produce files that cannot be read back, and the
  disagreement is silent. The spec after `:` is **fmt's own**: a mapped key is rewritten to
  `{key:spec}` and the whole thing goes through one `vformat`, so the language costs no parser of
  ours. A key the dictionary does **not** hold survives as its own token, which is what makes
  partial resolution work.
  Its refusals are the shape of it. It is **not a regex**: a key captures the shortest non-empty run
  its neighbouring literals allow, the spec is not consulted when matching, and what a capture
  **means** belongs to the caller — `io::image` is what rejects `shot.x.png`, because it has to
  parse the number to order the sequence anyway. `<>` rather than `[]` on evidence: YAML reads a
  bare leading `[` as a flow sequence, `<UDIM>` is the convention every renderer already uses, and
  neither character is legal in a Windows filename, so a real file can never be mistaken for a
  pattern. And the **key is not the pattern system's** — it is declared once by whoever reads and
  writes that kind of name (`io::image::frameKey`), so a sweep and an opener share a spelling rather
  than each having one. _Avoid_: `####` / a number field (the retired form, which could name exactly
  one thing), regex, template (spoken for — a linked group's).

- **Stream** — the **incremental, seekable** transport, for video and the other assets a whole-asset
  slurp cannot serve. Dispatched by scheme exactly as `read` is, and equally media-agnostic. A
  **ReadStream** pulls bytes; a **WriteStream** is open-push-**finish**, because an encoder's file is
  not valid until finalised and a failure in a destructor has nowhere to go. It is a peer of `read` in
  the *interface* and its **implementation underneath**: `read` and `write` are the whole-asset use of
  a stream (open, size, fill / create, push, finish), so one scheme has one backend rather than two
  that can drift.
  Its refusals are what matter: it **never hands out an OS handle**, it **owns its uri and logical
  position** so it can transparently reopen and re-seek, **every operation may fail** rather than only
  open, and **acquisition is separate from construction** (which is about the handle's LIFETIME, not
  about deferring validation — an open still reports a missing file). Those four together are what let
  a future LRU **handle pool** — a service-shaped seam behind `lain::io` — become a pure backend swap,
  which a multi-segment frame sequence will eventually need; the backend hook is *positional* for the
  same reason, so a re-acquired handle needs no memory of where the last one had got to. A Stream is
  not thread-safe: its owner serialises, the way a **frame source** already holds the lock around its
  decoder. _Avoid_: exposing a file descriptor, a Stream that is only valid while its handle is, an
  append-only write sink (a muxer seeks back to patch its header), one Stream with an access flag
  (reading and writing differ in their CONTRACT — open-push-finish against atEnd — not in their
  rights, and what they share is already on the base).

- **Reader** / **Writer** — a **Reader** decodes a `Buffer` of one format into a typed asset; a
  **Writer** encodes the asset back to bytes. One per format, holding both directions (they share
  a codec dependency): `JpegReader` + `JpegWriter`. _Avoid_: loader, importer, decoder-only.

- **Reader registry** — the per-media `core::Factory<Reader>` keyed by format (a
  `Factory<ImageReader>` behind `lain::io::image`). A **codec plugin** attaches to it by
  **explicit registration** — a `registerCodec(registry)` call, never self-registering static-init
  (the linker strips an unreferenced static lib). The *enabled* codecs are collected by the build
  into a generated **`registerImageCodecs`** aggregator the app calls once, the way
  `flowview::registerExampleNodes` seeds the node palette.

- **`lain::io` vs `lain::io::image`** *(transport vs codec seam)* — `lain::io` (`libs/io`) is the
  media-agnostic transport (`read → Buffer`, scheme dispatch), **codec-dependency-free**.
  `lain::io::image` (`libs/io/image`) is the **codec-free seam** for one medium: the
  `Reader`/`Writer` interface + the registry + the `load`/`save` facade. Video/audio arrive as
  peer seams (`lain::io::video` / `lain::io::audio`).

- **Codec plugin** — a **swappable per-format implementation** (`lain::io::image::jpeg`), a
  separate satellite target living under a top-level **`plugins/`** root (peer to `libs/`/`apps/`,
  as in `thorax`), *not* buried among the interfaces. It depends on the `lain::io::image` seam +
  its third-party codec (fetched via `cmake/addXXX.cmake`); the dependency never inverts. Static
  today, a `thorax` DSO tomorrow behind the same `registerCodec` seam. A format is enabled/disabled
  by an opt-out CMake `option`, so a consumer pulls only the codecs it asked for. _Avoid_: reader
  lib, backend, importer.

## Frame sequences — finite lazy footage, medium-neutral

*(M10 — [ADR-0018](docs/adr/0018-frame-sequences-and-host-driven-rendering.md).)*

**Three layers, and which one owns what is the thing to know.** A *frame sequence* is not a video
concept that images borrow, nor an image concept video extends — it is **medium-neutral**, and the
question "shouldn't this live under video?" is what the layering answers:

1. **`lain::media` owns the MODEL** — `FrameSequence`, `FrameSource`, `FrameRef`, `FrameSpec` — and
   depends on **no `io` at all**. That dependency rule is why the model cannot also own opening:
   a medium-neutral library that knew how to open things would end up depending on every medium,
   which is the junk drawer the loading split exists to prevent.
2. **`io::image` and `io::video` each OPEN their own medium** into that model — `io::image::open`
   for a folder or a numbered pattern of stills, `io::video::open` for a container. One medium's
   opener knows one medium; neither knows the other exists.
3. **`io::sequence` DISPATCHES between them**, one level up, so a graph names one node kind whatever
   the footage is and a document does not change vocabulary when stills become an mp4. Its dispatch
   asymmetry belongs to the picture rather than being a shortcut: video is addressed by **what a
   file is called**, the image medium **structurally** (a folder has no extension to key on), so
   extensions select a medium and everything unclaimed goes to the still opener.


- **Frame sequence** — a **finite, ordered list of frame references over one or more frame sources**.
  Not a handle to a file and not a chain of wrapping decoders: **every sequence operation is a list
  operation** — clip slices, concat appends, reverse reverses, a selection is an arbitrary subset —
  and exactly one class decodes. It exposes frame metadata without decoding every image; random access
  is repeatable, though seek cost depends on the media; concurrent decode requests are safe **even
  when an implementation serializes access internally** (one decoder behind a mutex today, a pool
  later, with no caller change). Decoded images own their pixels and stay valid after cache eviction.
  _Avoid_: stream when the source must be bounded, video when video is only one possible medium,
  in-memory frame array, forward-only decoder, a per-verb source wrapper.

- **Frame source** — one bounded thing frames come from: a video file, an image-sequence pattern.
  Identified by its **canonical uri**, and the only class that decodes. Several in one sequence is
  the normal case — that is `CONTEXT.md`'s **media segment** / **camera-sequence definition**
  realised, and it is why one timeline can span several video files, or a video file and a folder
  of stills. Every source holds the ring cache and the lock around it, in the shared base; what a
  source holds *open* is per medium — a video source holds a `Stream` and is what a handle pool
  would pool, while an image-sequence source holds nothing but a list of paths, since a still is
  read whole by `io::read` and only a container that must be seeked into needs anything kept open.
  A source says which it is (`isContainer`, 2026-11-04): a uri cannot, since a folder's name may have
  a dot in it, and a camera is named by its source, a container's less its extension.

- **Frame table** — the per-source record built **at open**: one entry per frame with its offset,
  presentation timestamp and keyframe flag, produced by a **decode-free demux scan** of every packet.
  It is what makes the promises true — the count is exact, "frame 412" means frame 412 on every
  platform and run, a GOP can be decoded forward instead of re-seeking, and **variable frame rate is
  free** because frames are ordinal and only the timestamps are irregular. **Corrected 2026-09-02
  (M10 slice 5b):** this entry used to say the container's own index was read *instead* where one
  exists. It cannot be — a container index holds **keyframe entries only**, so it answers "where do
  I start decoding" and never "what is frame 412". The index is used for seek points; the table is
  always scanned. The table is also in **display order**, which for material with B-frames is not
  the order the packets arrive in. _Avoid_: index (the word is spent — see *Position*), estimated
  duration, frame count from a duration × rate calculation, a table left in demux order.

- **Position vs frame identity** — two numbers, equal only for an unclipped source. **Position** is
  where a frame sits in *this* sequence (`at(i)`, a map element, the timeline); **frame identity** is
  which frame of which source it *is*, and survives clipping, concatenation and selection. A clip
  re-bases position and preserves identity. Anything that **reports** a frame — an issue, a
  calibration report, a manifest — names the identity; anything ordinal uses the position.

- **FrameRef** — the port-visible provenance value: `{canonical source uri, ordinal, timestamp}`. A
  **name you can look up**, never a back-pointer — a ref holding a pointer to its sequence would pin
  a decoder, its handle and its cache for as long as any evaluation retains any decoded frame. The
  source uri rather than a minted id, because a minted id changes every run and would make a saved
  manifest meaningless (the same rule `graphio::templateKey` applies: one file has one key however
  spelled). _Avoid_: a `Frame` aggregate, an index into one sequence's private source list.

- **Frame spec** — the sequence's single declared `{extent, PixelFormat, ColorSpace, AlphaMode,
  nominal rate}`. **A sequence is homogeneous**: composing a source whose frames do not match is
  refused *at the point of composition*, because the only way a consumer could cope is by converting,
  and a conversion chosen downstream on a frame it did not know would differ is exactly the silent
  lossy conversion that is forbidden. Camera-model stability already required this guarantee. Also
  what lets an encoder be opened before the first frame arrives, and what `describe()` renders
  (`"500 frames · 3840×2160 · RGB8 · BT709 · 29.97 fps"`).

- **Selection, not edit** *(the governing rule for sequence-valued outputs)* — a frame reference names
  a source and an ordinal, and a frame a graph **computed** has no source. So a `FrameSequence` output
  can express clip / reorder / concat / subset and **structurally cannot** carry processed pixels —
  no rule to police, and the useful case (a node group choosing frames by a metric, i.e. **calibration
  view selection**) works. Carrying processed frames would need a graph-backed source whose decode
  re-enters the scheduler, which is the fire-and-join deadlock. _Avoid_: a lazy "computed sequence",
  a sequence output from a processing group.

- **Frame position pin** *(`FramePosition`)* — the distinct port type naming a position in a frame
  sequence, and the input a host varies to drive a render. A distinct type rather than an `int`
  because that is what lets the cli find the loop counter with no naming convention, lets `list`
  report a graph as renderable, and lets an editor render a timeline **by type** (ADR-0005's rule,
  and its test for invention: *invent one only where none fits*). _Avoid_: a pin named `frame` by
  convention, `FrameIdx` (nothing else here abbreviates, and *index* is a spent word).

- **Render** — running a graph **once per frame** over a range, the host binding the frame position
  each time and handing each result `Image` to an encoder. A render is a **fold, not a map**: it
  produces a file, not a collection, so a map would materialise a collection nobody wanted (see
  ADR-0018 for the arithmetic). The host owns the loop and **retains one Evaluation across the whole
  range**, which is what keeps the decoder warm and sequential. _Avoid_: a save/sink node, an ambient
  time cursor, a map over a long frame range.

- **Frame sweep** *(the cli surface)* — `run` accepting a **range** where it accepts a value, so the
  loop is a modifier on the one binding path rather than a second subcommand duplicating it. An
  `Image` output plus a video uri encodes across iterations; plus a **name pattern** naming the
  frame key writes numbered stills; a `FrameSequence` output writes a **manifest** (`data::toValue` over the sequence — a
  selection's honest artifact is *these frames of that source*, not pixels). Range defaults to the
  single bound sequence's full length.

- **Missing-frame policy** — what a render does when the graph suppresses a frame. It belongs to the
  **host loop, not the writer**, which only encodes what it is handed. Default **stop**: finalise
  what exists, report the ordinal, exit non-zero — a truncated video is visibly truncated, whereas a
  silently shortened one has destroyed the input↔output frame correspondence with nothing downstream
  able to tell. **Skip** is opt-in. Note the asymmetry: numbered stills *can* represent a hole (a
  visible gap in the numbering), a video cannot and must close up. Its corollary at the node level:
  a node handed an invalid image must **emit** one rather than leaving its previous output in place,
  or a stale frame reads downstream as a rendered one and this policy never fires. _Avoid_: writing
  a black frame, a node that returns early and keeps last frame's output.

- **Video reader / writer** — the `lain::io::video` seam, mirroring `io::image`'s registry and plugin
  idiom. The **writer breaks the parallel deliberately**: an encoder is open-push-finalise and its
  file is invalid until finalised, so it is a **stateful handle** (`openWriter` / `encode` /
  `finish`, `finish()` explicit and status-returning because a trailer write can fail and a
  destructor has nowhere to report), with a one-shot `save(uri, sequence)` facade over it for
  transcoding. The push is **`encode`, not `write`**: a video writer owns a `WriteStream` whose
  `write()` takes bytes, so the two words stay one meaning each.
  `finish()` is **close, not commit**: it still writes the trailer after a failed frame, so a
  truncated render leaves a *playable* short file — which is what makes the missing-frame policy's
  "finalise what exists" true rather than aspirational. _Avoid_: encoding a whole sequence in one
  call and handing back a Buffer (the SHAPE `ImageWriter` has and this one cannot — a 500-frame
  render must never materialise one), a writer whose destructor is the commit.

- **Codec family** *(`VideoCodec`: auto / h264 / hevc / prores / ffv1 / mjpeg)* — what a caller asks
  a writer for: **the job, never an encoder's name**. `h264_videotoolbox` is a fact about one
  platform and one build, so a command line or a document naming it stops working on the next
  machine — which is the thing ADR-0019's *select by availability* exists to prevent. A caller names
  the family; the backend probes what this build has and **reports** the encoder it found through
  `codec()`. `auto` means delivery-or-refuse and never slides into an archival codec: a delivery
  render that quietly became MJPEG is a wrong answer that looks like success. _Avoid_: an encoder
  name on a command line or in a document, a fallback across families.

- **Writable spec** — what the video medium can hold, asked as `io::video::canEncode(FrameSpec)`
  before a render starts. It refuses **alpha** (no codec in the set carries it), **Linear** and
  **Unspecified**, each by name — the `ImageWriter` rule ("refuse, never silently degrade") applied
  to a spec rather than an image. Linear is the sharp one: it would encode fine and read back tagged
  BT709 with every value off by the gamma, so tolerating it would make lain's own round trip
  relabel footage. And untagged is tolerated on the way *in* and refused on the way *out*, because
  reading is a guess about someone else's file while writing is **authorship**. _Avoid_: converting
  at the writer, a spec check per frame instead of once.

- **Container / codec / backend** — three words, kept distinct because video is the first medium
  where they are not the same thing. A **container** (mp4, mov, mkv) muxes streams and is what a
  file's *name* claims; a **codec** (h264, prores, vp9) encoded the frames and is established from
  the *bytes*; a **backend** ("ffmpeg", later a platform-native one) is an implementation covering
  both. `io::video`'s reader registry is keyed by **backend**, `videoExtensions()` is a **container**
  claim, and a reader *reports* the container and codec it found. They are deliberately **not** two
  registries over `Demuxer → Packet` and `Decoder(Packet) → Image`: a demuxer's output is not
  codec-neutral (AVCC in an MP4 against Annex-B in a TS), and "decode frame 412" is one algorithm
  spanning demuxer knowledge and decoder state — see WORK.md M10 for the full reasoning and the
  trigger to revisit. _Avoid_: calling a backend a codec, keying a video registry by extension,
  a `Packet` type built before a demuxer of our own needs one.

## Where a serialize() bridge lives

*(The corollary of the boundary rule, written down after it appeared in three `.cpp` comments and
no document.)* A `serialize(Archive&, T&)` must be found by **ADL on `T`**, so it belongs to `T`'s
namespace — but the TARGET it is compiled into is a choice, and the rule is: **the lowest target
that already names both the type and the archive**. A foundational library stays `data`-free (no
`libs/*` foundational target links `lain::data`), so the bridge lives one level out, in the
`<lib>/serialize` companion — `lain::flow::serialize` for graphs, `lain::media::serialize` for frame
sequences.

Two traps this rule exists to avoid, both met in M10:

- **An alias has no namespace of its own.** `math::Vec2i` is a `using` for `glm::ivec2`, so ADL
  associates `glm`; a bridge written in `lain::math` **compiles and is never found**. One written in
  `namespace glm` is found, and is then global to the program, so the next target wanting it
  collides. Flatten such a field at the struct that owns it instead.
- **A namespace cannot share a name with a function in the same scope.** `lain::media` needs a
  `serialize()` free function, so its documents live in `lain::media` and only the *target* is
  called `lain::media::serialize` — the way `lain::io::image::codecs` is a target whose functions
  live in `lain::io::image`.

## The `data` library — serialization DOM + reflection

`lain::data` is the format-neutral serialization core: a value tree every transport pivots
through, plus the reflection that maps a C++ type to and from it. **Two hops** — `T ↔ Value`
(reflection) then `Value ↔ bytes-in-format` (codec, in `lain::io::data`) — so one type
declaration serves json today and websocket / yaml / xml later. (Graph serialization is the
first customer; the spine is general but built Graph-driven, json-first — see WORK.md Tier A.)

- **Value** *(the DOM)* — the owned, format-neutral document node: a recursive variant over
  `Null / Bool / Int64 / UInt64 / Double / String / Bytes / Array / Object`, with **Object
  insertion-ordered** (deterministic, diff-friendly output). It is the IR of *serialization*
  the way **Image** is the IR of *pixels* — a codec produces/consumes it, never the concrete
  C++ type. Numbers are the **widened-canonical** set (every narrow int/float rides losslessly
  in `Int64`/`UInt64`/`Double`; the narrowing happens in the typed read, not the DOM). **Bytes
  is a first-class node** (raw bytes), so binary transports carry them raw and **Base64 is a
  per-text-format encoding**, never in the DOM. _Avoid_: DataBlock, Block, blob, json (as the
  DOM type name), document, node (flow::Node's word).

- **The type is the schema** *(principle)* — there is **no separate validation layer**.
  Format-safety *is* a typed `fromValue<T>` succeeding: it fails on a shape/type mismatch,
  `optional<T>` tolerates an absent key, `variant` rejects an unknown arm, a narrow int
  range-checks. Machine-generated files need layout + type checks and nothing heavier. **One
  deliberate softening:** a struct's MEMBERS are read best-effort (`Archive::member`) — a member
  that is absent, or present with a value that does not read (an enum name this build does not
  know), keeps its default and the struct still loads. So the check applies to a struct's shape
  (it must be an object), not to each field.

  **Serialization vs reflection** *(the honest split)* — "serialization" is strictly the
  `Value → bytes` step (`io::data` — json/yaml/binary). `T ↔ Value` is **reflection into the
  DOM**, format-neutral, no bytes: hence the `toValue`/`fromValue` verbs. The word `serialize`
  survives only as the **customization-point** name (`serialize(Archive&, T&)` — cereal's term;
  the Archive *could* stream) and as **`flow::serialize`**, the graph operation-layer (a verb-named
  companion to `flow::edit`, exposing `toValue`/`fromValue` for a Graph). Transport (`bytes ↔
  file/socket`) is `io::read`/`write`. Three verbs, three layers; none overclaims a format.

- **Archive** *(the visitor)* — the direction-agnostic target a type's `serialize` writes
  against; `ar.member("radius", n.radius)` names each field **once** and serves **both** save
  and load (the Archive carries the direction). This is the "simpler than nlohmann" lever (one
  function, one key string, no drift — vs. nlohmann's paired `to_json`/`from_json` that repeat
  every key), and the **seam** a future streaming/binary backend slots behind without touching
  any `serialize`. The typed facade over it is `data::toValue(const T&) → Value` /
  `data::fromValue<T>(const Value&) → optional<T>` — Value-facing verbs, deliberately **not**
  `write`/`read` (those imply bytes; reflection emits a tree, not a format). _Avoid_: serializer,
  stream (as the type name), write/read (for the T↔Value facade).

- **serialize** *(the customization point)* — a free (ADL-found) or member
  `serialize(Archive&, T&)` declaring a type's mapping; **layered** — a compound type composes
  from its members' `serialize`, and supporting a new type is one thin overload. The library
  ships `serialize` for the std containers (`vector`/`array`→Array, string-keyed `map`→Object,
  `optional`→present-or-absent, `pair`/`tuple`) and `memory::Buffer`→Bytes. A **member**
  `serialize` (preferred over the free one, detected by a `has_member_serialize` trait) is the
  **private-member** escape hatch; the encouraged path is a free function over a plain data
  struct kept separate from functional classes. **`LAIN_SERIALIZE(T, fields...)`** is a thin
  macro *wrapper* over the visitor (field-name = JSON key), never the only route. Full
  no-mention reflection waits on C++26 (P2996); the visitor API is forward-compatible with it.

- **Enum-as-name** — an enum serializes as its `meta::enums` name string (underlying-int
  fallback if unnamed) — human-readable, refactor-stable; `fromValue<E>` maps back by name.

- **Tagged variant** — a `variant` serializes with a **stable-string discriminator**
  (`{ "type": <key>, "value": … }`), the *same idiom* as a polymorphic node's `core::Factory`
  key — deliberately **not** `meta::typeName` (display-only, unstable). **Untagged variant**
  (try each arm in declaration order, first clean read wins) is **deferred**; it relies on reads
  being **pure / rollback-safe** (no mutation on a failed read — a property v1 reads hold
  anyway), so it slots in later with no rework.

- **lain::io::data** *(the codec seam)* — bytes ↔ Value for one format, mirroring
  `lain::io::image`: a `DataReader`/`DataWriter` interface, a `core::Factory` registry keyed by
  format (`"json"`), a `load`/`save` facade, and per-format **codec plugins** under
  `plugins/io/data/<fmt>` that own the third-party parser (nlohmann for json, ryml for yaml,
  pugixml for xml) — **nlohmann is the json codec's private dep, never `Value`**. json-first;
  other formats land as-needed.

## Graph serialization — `flow::serialize`

Saving / loading a Graph, built on `lain::data`. A **separate target** (`libs/flow/serialize`,
`lain::flow::serialize`) depending on `flow` + `data` — a verb-named operation-layer companion to
`flow::edit`, kept *out* of `flow` core by the **boundary rule**: *a concern lives in `flow` core
iff it stays payload-agnostic; the moment it must name a concrete payload type or an external format
(as serialization must), it lives outside.* Free functions `toValue(const Graph&, ctx) → Value` /
`fromValue(const Value&, ctx) → LoadResult`.

- **The recipe, not the cooked data** *(the governing principle)* — serialization stores a graph's
  **structure** (node `kind` + params + dynamic pins + edges), **never** computed port values or
  host-bound boundary values. The graph re-runs to reproduce them: a GPU/`acm::Texture` port value
  never serializes, and a `GroupInputNode`'s host-injected values never serialize (the host re-binds
  each run).

- **kind** — a node's `core::Factory<Node>` key (the stable string that reconstructs its type), the
  tag every serialized node carries; distinct from the display `name()`. A **variant** discriminator
  is the *same idiom* — a stable-string-keyed registry. _Avoid_: type, class (for the node's factory
  key, in the file).

- **Identity restoration / copy remap** — two distinct operations. A v2 document load restores its
  UUIDs; paste or copy mints fresh UUIDs and rewrites edges/editor metadata through an old→new table.
  A v1 document has only graph-local numeric ids, so its migration mints UUIDs in each `nodes` array's
  order and rewrites that body's references before the v2 loader sees it. _Avoid_: one `fromValue`
  remap policy serving both load and copy.

- **Name-addressed edges** — the on-disk edge references `{ node-id, port-name }`, resolved to a
  `PortAddress` on load. A port **name** is a stable string key (per the versioning contract): it
  survives a node's port-declaration order being refactored, and lets dynamic pins reconnect by name
  with no PortId persistence. Requires **port-name uniqueness within a direction**, enforced at the
  add seam (static ports → `log::ensure` author-contract; dynamic pins / boundary renames → a checked
  reject). `PortAddress {NodeId, PortId}` stays the **in-memory** edge primitive; name-addressing is
  only the on-disk form.

- **Value-serializer registry** — the app-populated table keyed by a `PortValue`'s `type_index`,
  holding a stable **type-key** + a `toValue`/`fromValue` pair (closures capturing `T`, the
  `core::Factory::registerType<T>` idiom). Round-trips **params** (and any future savable
  `PortValue`); the node's *declared* param type is authoritative on read ("the type is the schema"),
  the stored key a cross-check. Distinct from the **port-type registry**, which recreates dynamic
  *pins* — a dynamic pin serializes its **type**, never its value.

- **Dynamic-pin serialization** — a `DynamicPortsNode` (incl. both boundary nodes) additionally
  serializes its dynamic-side pins as `{ name, portTypeKey }` (**direction implied by
  `dynamicSide()`**), replayed on load via the **port-type registry** (which gains a `type_index →
  key` reverse lookup for save). A plain node serializes no ports — they're implied by its `kind`.
  **Contract:** a `DynamicPortsNode`'s factory form has an **empty dynamic side** (all dynamic pins
  are serialized + replayed), so no double-add.

- **The `loop` section** — a loop's engine wiring: its **carry pairing** as name pairs, plus the two
  reserved pin names. The pairing is the one thing about an interior that is *not* derivable from it
  (a carried and an invariant `Image` are the same type), so it is stored — while the loop's own
  PORTS are not, unlike a map's, because a loop's face derives exactly as a plain group's. Absence of
  the section is a loop with no carries: legal, just degenerate, and not an issue. Restoring it is
  rectified like a map's interface — a pair naming a pin that has gone is dropped **and reported**,
  costing that carry alone, since the surviving pin then means what any unpaired pin means.

- **A rename moves every copy of the name** — `Node::renamePort`, not `Port::setName`. A port
  declared with a `Default` has a **param** behind it carrying the same name, and a param is
  addressed by name on disk, so renaming only the port leaves a document naming a param the reloaded
  node does not declare and the default silently reverts to the constructor's. The same seam refuses
  a name already taken on that side, which would make every name-addressed edge through the pair
  ambiguous.

- **`editor` section** — a separate, **adapter-owned** part of the document keyed by node-id that
  `flow::serialize` **round-trips as an opaque `Value`** and never interprets: node position, color,
  size, collapsed-state, comments. Keeps `flow::serialize` GUI-free (placement is the adapter's job)
  in one file; a headless load ignores it. Its sibling **`graphEditor`** is the same thing for a
  graph *as a whole* (`EditorTree::graph`) — one per level, written only when set; at the root it is
  the document's, and flowview keeps its **run trigger** there.

- **version** — a document-root **integer** (monotonic, *not* `core::Version` semver), bumped on an
  incompatible encoding change. The public loader migrates an old `Value` DOM one version at a time,
  then invokes the **single current graph decoder**; writers emit only the current version. Inline
  bodies inherit and migrate with their containing document, while every linked template is a
  document and enters the router independently. Unsupported, missing or too-new versions are fatal.
  The deeper compat contract is the **stability of the string keys** (`kind`, value type-keys, port
  names) + tolerant reads (unknown param/pin skipped) — soft forward-compat for free. Per-node-type
  schema versioning is deferred.

- **Canonical file** — a file `flow::serialize` wrote round-trips **byte-identically** (ordered
  `Object`, preserved UUIDs and node-array order, container-preserved edge/param order,
  round-trippable numbers). A non-canonical or migrated file **normalizes on first save**, then is
  stable.

- **LoadResult / LoadIssue** — `fromValue` returns `{ Graph graph; std::vector<LoadIssue> issues; }`
  (`clean()` == no issues), **best-effort**: an unknown `kind` / port-type / param or a rejected edge
  is skipped + recorded, not fatal — and because the graph is rebuilt through `Graph`'s primitives, a
  partial load is still an **invariant-valid** Graph. Each issue is **both** logged (`lain::log`) and
  returned; `Severity` is `Warning` (an item skipped, the rest intact) / `Error` (a structural loss).
  `intact()` == no Error, and is what a host asks before using the graph: flowview's Open, `run` and
  `list` each refuse a load that is not intact, since running or re-saving what is left makes a
  different graph pass for the one on disk. The engine reports, the host decides.
  `flow::loadGraph(uri, ctx)` funnels codec + semantic failures into one `LoadResult`.

- **Document-relative path** — how a document names the MEDIA it reads (a param stored under the
  format's `path` type key: LoadImage's `path`, ListDir's `directory`, a path-typed Constant).
  **Absolute in memory; on disk, relative to the document's folder when inside that folder's tree,
  absolute otherwise** — `../` is never written. A load reads a relative one against the folder of
  the file that stored it (a linked template's against the template's). The format owns the rule
  (`flow::serialize::relativizePaths` / `resolvePaths`); a host applies it only where a document
  meets a file, so an undo snapshot is never rebased
  ([ADR-0027](docs/adr/0027-media-paths-relative-to-the-document.md)). _Avoid_: project path, asset
  path (there is no project or asset concept).
