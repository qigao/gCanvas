# GraphLayout

GraphLayout provides renderer-independent C++17 graph placement, routing, and
optimization. Public headers use paths such as `<graphlayout/graph.h>` and
expose the `graphlayout` namespace.

Use the repository's Slate presets for builds, tests, and benchmarks.
[Slate presets](../README.md#select-a-configuration)

## Scope: Adaptagrams-like layout algorithms only (2026-10-10)

This development branch is intentionally limited to independently implemented
C++ algorithms with similar capabilities to the five Adaptagrams libraries:
`libvpsc`, `libcola`, `libavoid`, `libtopology` and `libdialect`.
The upstream repository is a **behavioral reference**, not a source-code
dependency or an API to copy. The internal `libproject` feasibility techniques
are in scope only when needed to support Cola-style constrained placement.

| Upstream capability | Native algorithm status | Remaining work |
| --- | --- | --- |
| `libvpsc` | Weighted VPSC and pinned/2D projection exist | Coupled-constraint performance, richer separation/cluster cases |
| `libcola` | Gradient Stress, SMACOF, spring/repulsion exist | Quality/scale and constrained graph-layout parity |
| `libavoid` | Orthogonal/Polyline A*, bounded local Nudging, Polyline checkpoints and measured DOT port bindings exist | Global routing quality, compound obstacles, chart checkpoint syntax and differential benchmarks |
| `libtopology` | Signed-crossing audit, analytic collision guards, explicit route edits and VPSC composition | Complete continuous topology guarantees, automatic bend events and compound constraints |
| `libdialect` | Tidy Tree is a partial building block | Decompose, Arrange, Expand/Emend, Transform pipeline |

**Not in scope:** Lean/mathlib/formal proofs, UI/layout widgets, OpenGL
rendering, chart-specific Sankey/Gantt/Sequence features, and a broad chart
framework rewrite. C++ unit/property tests, runtime invariants, sanitizers,
cross-platform CI, bounded resources and Adaptagrams comparison are required.
Removing the vendor dependency does not establish full Adaptagrams API,
algorithm, layout-quality or performance equivalence. The remaining algorithm
acceptance work above is separate from the completed chart dependency migration.

## Independent algorithm modules

The project deliberately builds algorithms as **separate targets**, not as
copies of algorithms under individual chart frontends. Each chart owns its
AST-to-Graph IR adapter, its layout-policy selection and its output mapping;
shared solvers have no knowledge of DOT, Mermaid, Infographic or rendering.

| Target | Provides | Requires |
| --- | --- | --- |
| `graph_core` | Stable Graph/Node/Edge/Layout IR (`graph.h`) | C++17 only |
| `graph_layered` | SCC/DAG ranks and placement | `graph_core` |
| `graph_tidy_tree` | Bounded ordered-forest contours, variable-size nodes | `graph_core` |
| `graph_orthogonal` | Orthogonal obstacle-aware A* | `graph_core` |
| `graph_port_bindings` | Bind measured named rectangle ports to exact side/offset | `graph_core` |
| `graph_nudging` | Bounded multi-edge orthogonal lane offsets and pairwise interaction audit | `graph_orthogonal` |
| `graph_vpsc` | 1D separation constraints | `graph_core` |
| `graph_projection` | 2D pins, alignments, non-overlap | `graph_vpsc` |
| `graph_stress_core` | Shared shortest-path pair construction, objective evaluation and projected backtracking | `graph_projection` |
| `graph_stress_gradient` | Standalone Stress gradient descent | `graph_stress_core` |
| `graph_stress_smacof` | Standalone SMACOF Laplacian majorization | `graph_stress_core` |
| `graph_force` | Spring plus softened repulsion | `graph_projection` |

The **algorithm code and Slate targets** above are independently built and
linked. Gradient and SMACOF are now separate object implementations with two
explicit public entry points. They share exactly one shortest-path Stress
objective in `graph_stress_core`, and neither links the other. No runtime
optimizer selector, provider fallback, or duplicate distance/energy kernel.

Chart adapter dependencies remain explicit: DOT and Mermaid flowcharts
consume Layered, native Orthogonal/Polyline and the corresponding explicitly
selected Nudging modules. DOT also consumes measured PortBindings. Infographic
uses GraphProjection and TidyTree; Mermaid Mindmap uses TidyTree. No adapter
links or calls an external Cola/libavoid provider. Unsupported routing options
fail explicitly, including crossing/angle penalties, terminal/shared-path
nudging flags and Polyline segment penalty. This phase is scoped to
Adaptagrams-like graph layout only: chart-specific
Sankey, lane/timeline, Gantt, and other unrelated algorithms are excluded.
Existing Tidy Tree is retained solely as a useful building block for
DiAlEcT/HOLA-style decomposition; it is not a new chart-feature workstream.

To build individual algorithms, run these commands from the repository root.
On Windows with MSVC, use an x64 Visual Studio developer shell.

```sh
slate build --preset layout --target graph_vpsc
slate build --preset layout --target graph_force
```

## Algorithm v1: layered graph placement

1. Validate bounded graph input, stable node IDs, finite positive sizes and options.
2. Deduplicate adjacency and partition the graph into strongly connected
   components (iterative Kosaraju). Self loops stay internal to their SCC.
3. Build the condensation DAG. Compute longest-path ranks using deterministic
   Kahn processing. Only **inter-SCC** directed edges are guaranteed to advance
   in rank; a directed cycle cannot satisfy that property for every edge.
4. Partition weakly connected components. Within each component, repeatedly
   order nodes by barycenters of their neighbours in adjacent ranks, with
   stable-ID tie ordering. This is a heuristic, **not** optimal crossing minimization.
5. Assign non-overlapping variable-size rectangles by layer; center narrower
   layers; separate components; transform TB/BT/LR/RL directions.
6. Validate finite placements and the SCC/DAG layering contract. Errors are
   returned explicitly; no fallback, partial layout, random jitter or silent
   constraint relaxation is allowed.

**Output**: positions, sizes, ranks, SCC IDs, and overall extent in original
input-index order. Edges, routing geometry, clusters and pin constraints are
not part of the v1 placement output. They will be separate graph-algorithm
stages. The renderer owns neither the algorithm nor its node identities.

## Verification obligations

- Every input index has exactly one placement; geometry is finite and
  non-negative, and bounding rectangles do not overlap.
- All edges crossing SCC boundaries strictly advance in rank.
- The same graph, configuration and IDs give the same result, regardless
  of node/edge insertion order.
- Unsupported or invalid inputs return explicit failure with no partial output.
- Rank ordering and rectangle separation are validated with deterministic C++
  tests and runtime geometry checks; formal proofs are not in this project scope.

## Standalone qualification

```sh
slate build --preset layout
slate test --preset layout
```

The preset qualifies the graph algorithms and their geometry contracts.
Application integration tests belong with the chart adapters.

## Algorithm v2: orthogonal obstacle-aware routing

`graphlayout/orthogonal.h` supplies a separately checked, self-owned
route generator. A route is a sequence of axis-aligned points from exact
rectangle-side port anchors, in input edge order.

1. Check all finite obstacle rectangles and route endpoint fractions. Reject
   overlapping node geometry and over-capacity inputs explicitly.
2. Expand rectangles by the configured clearance; construct a compressed
   rectilinear visibility grid from obstacle boundaries and the two port stubs.
   Points inside expanded obstacles and segments crossing their interior are
   inadmissible. Port stubs cross only their own clearance envelope.
3. Run direction-aware A* over `(grid_vertex, arrival_direction)` with
   nonnegative `Manhattan length + bend_penalty` cost and a Manhattan admissible
   heuristic. Resolve equal candidates by stable grid/state indices.
4. Reconstruct a polyline, remove duplicate/collinear points, and validate the
   full result, including exterior port directions, nonzero orthogonal steps,
   original terminal rectangles, and expanded non-terminal obstacles.
5. On any failed route, clear the entire batch and return a typed failure and
   edge index. There is **no straight-segment fallback**.

The module currently optimizes **individual routes**, not a joint global
crossing/nudging objective. It supports `Auto/North/East/South/West` ports and
fractional offsets, with a fixed convention for self-loops. Dense graphs may
hit `max_grid_vertices`, `max_expansions`, or `max_queue_entries`: those are
explicit resource errors, not evidence that the geometric problem has no path.

The geometric validator checks emitted routes under floating-point tolerances;
its checks do not establish all possible routing cases. Additional obligations include
joint-edge crossing minimization, compound obstacles, exact shape intersection,
and rigorous numerical error bounds. Algorithms run in C++17 and have no
third-party graph layout source or runtime dependency.

## Algorithm v3: weighted VPSC (convex separation projection)

`graphlayout/vpsc.h` implements renderer-independent
**Variable Placement with Separation Constraints**. It solves

`min 0.5 * sum_{i not fixed} weight[i] * (x[i] - desired[i])^2`

subject to `x[right] - x[left] >= gap`, or equality when explicitly selected.
Every weight must be finite and strictly positive. A variable with `fixed=true` has exactly `x[i] = desired[i]`; its weight is not used in the movable objective. Negative gaps are valid.
Input/output indices are preserved and stable IDs establish a deterministic
processing order independent of node insertion order.

- Difference-constraint Bellman-Ford feasibility checking detects strictly
  positive separation cycles, returning a checkable ordered set of directed
  witness arcs (including the reversed orientation for equality and fixed-variable constraints).
  Cycles indistinguishable from numerical roundoff return `InvalidNumerics`,
  **not** an unsupported assertion of mathematical infeasibility.
- Bounded dual coordinate ascent performs exact coordinate updates for the
  convex weighted objective, with `lambda >= 0` for inequalities and signed
  multipliers for equalities. It does **not** copy Adaptagrams block code.
- An independent checker recomputes primal separation violations, dual
  sign violations, KKT stationarity, complementarity and a dual lower bound.
  The solver returns success only within an explicit **normalized floating-point
  tolerance**. A successful certificate is numerical evidence, not an exact
  proof or a claim that C++ floating point arithmetic is formally verified.
- Hard limits bound feasibility relaxations, coordinate updates, iteration
  sweeps and input counts. On exhaustion, return `IterationLimit`/
  `CapacityExceeded`, clearing the entire output. Infeasible or unstable
  cases are also explicit errors; never silently relax constraints or use a
  fallback solver. This algorithm can converge slowly on tightly coupled or
  degenerate constraints: no unconditional iteration or speed bound is claimed.

The VPSC solver is **not yet wired into DOT/Mermaid's node placement**. The
full Cola stress minimization, geometry-dependent overlap-disjunction search,
cluster hierarchy, topology preservation and joint-edge nudging remain separate
future graph algorithms. Numerical KKT residuals, positive-cycle witness checks,
scale tests and upstream differential comparison are the acceptance strategy.

## Algorithm v4: constraint-aware 2D graph projection

`graphlayout/projection.h` composes **two independently certified VPSC
axis solves** into a deterministic graph geometry stage. It acts on a previously
placed `Graph` plus `Layout`; this is not a UI layout, force-directed stress
minimizer, or an implicit alternative to the Layered algorithm.

- **Hard node pins:** exact absolute top-left `(x,y)` constraints. Pinned
  variables are excluded from the movable-variable quadratic objective and
  cannot drift; the 1D KKT checker verifies each pin exactly, rather than
  simulating pins with very high weights. An infeasibility witness may refer
  to a fixed variable (`fixed_variable=true`) as well as original constraints.
- **Axis alignment:** exact signed difference between the centers of any
  two nodes. Explicit horizontal or vertical rectangle separation uses
  an edge-to-edge minimum gap, correctly accounting for variable dimensions.
- **Automatic non-overlap:** detect pairs whose axis-aligned rectangles
  intersect at configured `clearance`, choose the cheaper X or Y separation
  direction, and monotonically add inequalities. Transitive equality groups
  and pins are inspected to avoid selecting an obviously impossible axis.
  A numerical guard protects the geometric postcondition at the VPSC
  solver's floating-point tolerance. Newly created overlaps trigger another
  pass; all pairwise geometry is checked again before returning success.
- **Limits and error semantics:** `max_passes`,
  `max_generated_separations`, `max_pair_checks` and both axis solvers'
  VPSC budgets are explicit. Failure clears the output and report without
  returning partial coordinates or silently relaxing constraints.
  Output preserves node order/IDs, dimensions, ranks and SCC metadata, and
  may legitimately contain negative coordinates when a pin requires it.

The axis choice is a bounded **disjunctive heuristic**, not a complete search
of all feasible non-overlap axis assignments. A viable graph may still be
reported as incomplete or infeasible when the chosen constraints conflict.
Unlike geometric validity, globally minimal displacement is proved only for
**each fixed set of VPSC axis constraints** to numerical tolerance, and does
not imply globally optimal joint 2D compaction. Native routing/placement
composition and additional geometric regression tests remain acceptance tasks.

## First consumer: Infographic collision projection

`charts/infographic/src/layout/layout_engine.cpp` previously constructed an
empty-edge `cola::ConstrainedFDLayout` solely for rectangle collision relief.
It now delegates this narrow geometry-only purpose to `project_graph()` with
an explicit one-unit clearance. The rest of Infographic's layouts, renderer,
SVG and FlexUI remain separately owned. There is no hidden Cola fallback.
The Infographic integration checks cover node containment, non-overlap, and
multi-level parent-index mapping against the application's layout sources.

## Algorithm v5: graph-distance stress descent with optional VPSC projection

`graphlayout/stress.h` provides two separately compiled
**nonconvex stress** optimizers on node centers. For each pair reachable in the *undirected*
interpretation of the graph, let `h(i,j)` be the unweighted shortest-path hop
count and `L` the configured ideal edge length. The objective is:

`F = 0.5 * sum_{reachable i<j} (||center_i-center_j|| - L*h(i,j))^2 / h(i,j)^2`

Disconnected node pairs have zero stress weight. Self-loops and duplicate
edges do not introduce duplicate terms. The Gradient algorithm is **not** claiming SMACOF,
global optimality or a general spring-electric force model. It starts from a
caller-supplied finite `Layout`, accumulates gradients in lexical stable-ID
order, and uses a bounded backtracking line search on the objective. The
objective is recomputed after each candidate's constraint projection; **only
strictly decreasing candidates** are accepted. `accepted_objectives` contains
the post-projection initial energy and every accepted energy, allowing an
independent monotonicity audit. `evaluate_stress` re-evaluates the exposed
result from the original graph and positions.

- **Hard geometry:** if the caller requests pins, center alignments, minimum
  separation or non-overlap, every trial goes through `project_graph()`, i.e.
  the already certified VPSC axis solvers. The initial seed is projected before
  its baseline energy is measured. The projection's non-overlap axis selection
  remains heuristic, so projected line search is **not** proof of constrained
  stationarity or globally minimum stress. Metadata, node dimensions and
  original indices are preserved.
- **Deterministic failure:** coincident connected node centers without
  sufficient projection are an explicit `InvalidGeometry` error. No pseudo-
  random displacement, Cola fallback or partial-result success is allowed.
  Failed initial projection returns `ProjectionFailed` and the exact
  `ProjectionError` subtype.
- **Bounded work:** configurable limits on nodes, edges, shortest-path BFS
  operations, reachable pairs, optimization iterations and line-search trials.
  Exhausted line searches return the best feasible accepted iterate with
  `LineSearchStalled`; an exhausted outer limit returns `IterationBudget`.
  Neither termination code is mislabeled as global optimality. The finite
  nonincreasing energy trace is a numerical postcondition, not a claim of global optimality.
- **Scope:** node-center stress only. It does not yet solve joint edge routing,
  component packing, force-directed Coulomb repulsion, compound constraints,
  or full Cola/Adaptagrams feature equivalence. The separately selected
  SMACOF and Force algorithms are documented below; incremental/large-graph
  acceleration and Adaptagrams differential quality tests remain future work.

The dedicated `GraphStressTests` cover analytic two-node equilibrium,
multi-hop chains, cycles, disconnected graphs, constrained pins and
non-overlap, permutation stability, invalid geometry, infeasibility,
resource caps, and forty deterministic graph families.

## Algorithm v6: SMACOF graph-distance Stress majorization

The public entry points are `layout_stress_gradient(...)` and
`layout_stress_smacof(...)`, exported by separately linked
`graph_stress_gradient` and `graph_stress_smacof` targets.
**Neither optimizer falls back to the other** if a bound is exceeded or a
linear solve fails. Both share the independently callable `evaluate_stress`
objective in `GraphStressCore` and minimize the same all-pairs, shortest-path,
weighted node-center objective described in v5.

SMACOF builds a quadratic upper bound at the current centers `Z`:

`Q(X|Z) = 0.5 * Σ_(i,j) w_ij * (||x_i-x_j||² - 2*d_ij * (z_i-z_j)·(x_i-x_j)/||z_i-z_j|| + d_ij²)`.

For noncoincident connected centers, Cauchy–Schwarz proves
`Stress(X) <= Q(X|Z)` and `Stress(Z) = Q(Z|Z)`. Its unconstrained minimizer
solves the weighted Laplacian normal equation
`V X = B(Z)Z`. We **solve for displacements**
`V Δ = (B(Z) - V) Z`, avoiding cancellation from large absolute coordinates.
For each weak component with no hard pins, a deterministic lexical-ID gauge
anchor removes the translation nullspace; the component is subsequently
translated to preserve its centroid. Hard pins are eliminated exactly from
the reduced system, using their current (already projected) coordinate as a
fixed value. Two Jacobi-preconditioned conjugate-gradient solves (X/Y) have an
explicit `max_linear_iterations` per-axis/per-step bound. An exhausted bound
returns `LinearSolveLimit` with empty output, not a best-effort claim of a
completed SMACOF step. Invalid or coincident pair centers also fail explicitly.

**Important distinction:** A `ProjectionConstraints` result is computed by
the existing per-axis VPSC solver. Its Euclidean displacement projection is
not necessarily a minimizer of the Laplacian majorizer. Therefore every
interpolated *projected* candidate is evaluated against the **actual Stress**
objective, and only a strict decrease above `relative_tolerance` is accepted.
The reported `majorizer_improvements` are pre-projection quadratic reductions,
whereas `accepted_objectives` are post-projection actual energies. The latter
must decrease monotonically for *both* algorithms; a line-search stall returns
a finite, auditable iterate with the distinct `MajorizationStalled` status.
No global nonconvex optimum or unconditional decrease from VPSC projection
alone is claimed.

Run the standalone comparison with the benchmarks preset.

```sh
slate run --preset layout-benchmarks --target graphlayout_stress_compare
```

The CSV compares both algorithms on identical deterministic chain, ring and
sparse graphs at equal **outer iteration budgets**, reporting final energy,
actual accepted steps, linear-CG iterations, elapsed time and rectangle overlap
counts. Results are machine- and workload-dependent; SMACOF may reach much
lower energy while doing significantly more work per outer iteration.

## Algorithm v7: bounded spring/electrostatic Force-directed layout

`graphlayout/force.h` adds a **separately selected** C++17 graph-layout
optimizer. It does **not** replace the v5/v6 Stress objective with an implicit
alternative: the user chooses `layout_force()` explicitly. Rendering, UI,
Polyline/Orthogonal routing, and the existing node ID/order ownership contract
are unchanged.

For node centers `c_i` and deduplicated undirected input edges `E`, the
**precisely exposed objective** is

```
E(c) = 0.5*k * sum_(i,j in edges) (||c_i-c_j|| - L)^2
     + alpha*L^3 * sum_(i<j) 1/sqrt(||c_i-c_j||^2 + epsilon^2)
```

Here `L` is the target spring length, `k >= 0` the spring strength,
`alpha >= 0` the (dimensionless) repulsion coefficient, and `epsilon > 0`
the Coulomb softening length. The first term is an **edge** spring, not the
all-shortest-path-pairs Stress used by SMACOF. The second term repels **all
pairs**, including disconnected components; hence those components are no
longer isolated optimizations. Self-loops and reversed/duplicate graph edges
cannot introduce duplicate spring energy.

- **Derivative and monotonicity:** fixed lexical node-ID accumulation order;
  an analytic pair gradient verified by central finite differences in tests;
  bounded backtracking line search; all accepted iterates strictly decrease
  the **actual** total energy after any VPSC projection. An independent
  evaluator recomputes both energy terms and pair counts, and the accepted
  energy trace is emitted for auditing.
- **Constraints:** optional hard pinned nodes, aligned centers, explicit
  rectangular minimum separation and collision clearance are applied using
  the existing 2D VPSC projection at initialization and on each candidate.
  Unlike the unconstrained force step, this projection is **not** a theorem
  of constrained stationarity; strict post-projection energy acceptance is
  explicitly checked.
- **Determinism and work bounds:** `max_nodes` (up to 256), `max_edges`,
  `max_pairs`, `max_pair_evaluations`, `max_iterations` and `max_backtracks`
  are validated and enforced. Pairwise repulsion is **O(n^2)** per energy or
  gradient evaluation; Barnes-Hut/quadtree acceleration is NOT implemented.
  Pinned geometry remains exact when feasible; node left-to-right order is
  **not** an invariant of force-directed optimization.
- **Degeneracy:** `epsilon` keeps potential energy finite when centers
  coincide, but the derivative then provides no direction to separate them.
  Without an explicit successful VPSC collision projection, the optimizer
  fails with `InvalidGeometry`, rather than inventing random jitter. If the
  nonlinear step or the geometry constraints fail, the error is explicit.
  `GradientTolerance`, `LineSearchStalled`, and `IterationBudget` denote
  **different finite iterate termination reasons**, not a global optimum.
- **Scope:** no Cola source is copied; no silent solver fallback, no graph
  topology preservation, global force-energy optimum, multi-edge nudging,
  or complete Cola feature parity is claimed.

Standalone `GraphForceTests` exercise an analytic two-node objective,
finite-difference derivatives, disconnected repulsion, cycles and duplicate
edges, reversed edge insertion and node permutations, hard pins and
non-overlap, degenerate seeds, work budgets and 30 deterministic graph families.

An optional comparison (disabled in normal CI) evaluates **every output** of
Gradient Stress, SMACOF and Force under both objective functions, and also
reports edge-length RMSE, rectangle-overlap count and elapsed time:

```sh
slate run --preset layout-benchmarks --target graphlayout_force_compare
```

**Never compare the raw Stress energy to the raw Force energy:** they are
mathematically different objectives. The CSV provides columns for both only
so the same solutions can be compared under the **same chosen metric**. Local
figures vary by CPU, compiler, geometry seed and budget; no upstream
Adaptagrams/ELK benchmark or cross-platform performance claim follows.

## Algorithm v8: ordered-forest tidy tree

`graph_tidy_tree` is an independent C++17, renderer-free solver for rooted
ordered **forests**. Its `Tree` IR has input-index-stable parents, unique IDs,
node-specific measured sizes and an explicit root sentinel. In an iterative
bottom-up contour pass each new sibling subtree is placed right of all earlier
sibling contours at every common depth; the parent is centered between its
first and last children's centers. A depth's Y position is based on the **maximum
height** in the preceding rank, preventing overlap between variable-height
nodes. A second forest-contour pass separates independent trees.

The solver is deterministic for the **same ordered input**; arbitrary sibling
permutation is not required to preserve coordinates because sibling order is
intentional. Contour merging is bounded **O(n^2) worst case**. Explicit node,
contour and rectangle-verification budgets fail transactionally; this does not
claim optimal width or Buchheim linear time.

Infographic's Tree uses this solver directly and retains full pre-order parent
indices, stable card dimensions, and expands the canvas instead of scaling
cards below their requested size. Its tree renderer now requires complete
layout/parent geometry and renders **all descendants**; the former shallow
root/children fallback is removed. Other Infographic chart templates still use
the independent VPSC projection only where necessary.

`charts/mermaid/mindmap` owns a renderer-independent Mindmap AST adapter over
the same Tidy Tree solver. The caller supplies a node-measurement callback; the
adapter does not invent label dimensions from Unicode byte counts or import a
UI dependency. Mindmap rendering and full parser-SVG integration are separate
acceptance tasks.

## Algorithm v9: native obstacle-avoiding Polyline (libavoid-like scope)

`graph_polyline` is independently linkable C++17. Its
`route_polyline` / `validate_polyline_routes` API reuses the shared
`Port`, `RouteRequest`, `Routes` and typed `RouteStatus` contracts,
not the Orthogonal binary solver.

- Stable, lexicographically ordered visibility vertices are the corners of
  inflated obstacle rectangles plus exact outward endpoint stubs.
  A* minimizes Euclidean length on this graph, including diagonal segments.
- A separate validator checks boundary anchors, stubs, nonzero segments,
  inflated obstacle interiors and terminal original rectangles.
  All visibility, candidate, obstacle-test, expansion, queue, input and
  batch-waypoint budgets return explicit errors and transactional empty output.
- DOT and Mermaid Flowchart explicitly select native Orthogonal or Polyline
  through their own renderer-independent AST adapters. Both adapters compile
  and run as headless GraphLayout tests. No libavoid, arbitrary straight-edge,
  or orthogonal fallback survives in those professional-mode route paths.
- Positive orthogonal nudging distance explicitly selects `graph_nudging`;
  unsupported crossing/angle/polyline-nudging options and named DOT ports
  lacking measured geometry are rejected, never silently ignored.

**Not yet complete libavoid parity:** global crossing reduction/nudging,
bundling, checkpoints, named port geometry, compound/arbitrary-shape
obstacles and dense graph scaling. Visibility searches are independently
budgeted per edge. Qualification is based on C++ geometry, sanitizers,
cross-platform tests and future Adaptagrams differential benchmarks.
\n## Algorithm v10: bounded orthogonal multi-edge Nudging\n\n`graph_nudging` is independently linkable and depends only on\n`graph_orthogonal`. `route_orthogonal_nudged` first constructs a\nvalidated batch of native orthogonal paths, then performs a bounded greedy\ncoordinate search over candidate **lane doglegs**. Each candidate retains\nits boundary anchors and outward terminal segment directions and is\nindependently checked for obstacle/clearance collisions **before acceptance**.\n\nA pairwise audit separately measures (1) proper horizontal/vertical crossings\nand (2) summed collinear overlap length. Candidates are accepted only if\nthey lexicographically reduce `(crossings, overlap_length)`; shorter total\nlength breaks ties. The final audit must not increase crossing count or,\nwhen crossings tie, shared overlap. Shared terminal portions may be\nunavoidable because ports are fixed. The optimizer cannot guarantee a\nglobally optimal crossing/nudging solution, minimum lane spacing for every\npair, complete routing around arbitrary shapes, or a strictly better result\non every graph. No external `libavoid` provider is called.\n\nThe new `NudgingOptions` impose explicit input-route, pass, lane, candidate,\nsegment-pair-check and route-point budgets. Exhaustion, invalid options or\nany invalid geometry **clears the entire result** and fails explicitly.\n`audit_orthogonal_interactions` can independently verify a caller-provided\nbatch and its geometric interaction metrics.\n\nDOT/Mermaid Flowchart select the new module only with a *positive* explicit\n`routing_nudging_distance` in Orthogonal mode. Unspecified or zero nudging\nretains independently selected native single-edge Orthogonal A*; Polyline\nnudging is not implemented and is explicitly rejected. The per-chart AST\nadapters own that selection; the mathematical solver never knows about DOT,\nMermaid, SVG or any UI/rendering state.\n\nRegression tests cover duplicate and triple shared edges, distinct disjoint\nroutes, obstacle detours, unavoidable crossings, deterministic reruns,\nedge-request permutation, exact anchors, independent route validation,\ninvalid route rejection and resource failures. This is **partial libavoid-like\nNudging**; named port geometry, checkpoints, crossing-minimal global paths\nand joint polyline optimization remain separate algorithm tasks.\n

## Algorithm v11: mandatory Polyline checkpoints and joint Polyline nudging

The independently linked `graph_polyline` now has
`route_polyline_checkpoints` and `validate_polyline_checkpoint_routes`.
Every route may specify ordered **exact checkpoint vertices** in addition to
its precise boundary anchors and outward stubs. Euclidean visibility A* runs
from stub through each mandatory point to the target stub; per-edge candidate,
expansion and obstacle-check budgets are **cumulative over all legs**.
Per-request and batch checkpoint limits also apply. Invalid, duplicate,
nonfinite, or inflated-obstacle-interior checkpoints fail explicitly, as does
any other no-path or capacity condition. The old `route_polyline` API is
unchanged and delegates to the same implementation with no checkpoints.

`graph_polyline_nudging` is another Slate target, depending
only on `graph_polyline`. It generates bounded candidate reroutes via
one mandatory checkpoint offset per interior segment. An independent audit
counts **proper Polyline crossings** and exact collinear segment overlap;
accepted candidates must lexicographically reduce crossing count and then
shared overlap length, and each candidate is validated against node obstacle
clearance and outward port geometry. Shared terminal stubs may remain.
DOT and Mermaid Flowchart explicitly invoke the new module when a positive
Polyline nudging distance is specified; zero/unset requests continue using
ordinary Polyline routing. Unsupported angle/crossing penalties and named DOT
ports without measured geometry still return explicit errors.

**Important limits:** This is a bounded deterministic **local improvement**,
not globally optimal multi-edge routing or full libavoid nudging parity.
Compound obstacles, topology-preserving routing, true named-port geometry,
checkpoint syntax in Chart ASTs, and differential Adaptagrams benchmarks
are not yet implemented. This work does not use Lean or introduce UI layout.


## Algorithm v11: measured named-port boundary binding (libavoid-like)

`graph_port_bindings` is a separately linkable native C++17 algorithm.
A chart supplies named port measurements in **node-local pixel coordinates**,
with an explicit outward N/E/S/W side and a stable node index. The binder
checks finite rectangles, unique (node, name), bounded resources and exact
boundary positions within a tightly bounded measurement tolerance before
deriving the `Port(side,offset)` contract used by Orthogonal and Polyline.
The result is sorted independent of input measurement order and is cleared
transactionally on failure. No interior point, missing name, conflicting
compass or ambiguous corner gets a silently invented attachment point.

DOT's renderer-neutral adapter resolves `node:port[:compass]` from caller-
supplied actual local port measurements. The public `DotGraphRenderer`
offers `layout(diagram, measured_ports)` for applications that have measured
port geometry; `layout(diagram)` intentionally rejects unmeasured names.
This does **not** claim record-label field layout or arbitrary-shape boundary
measurement. Real Chart geometry providers must supply such measurements.
Qualification covers exact world anchors, both native route modes, bad
geometry, missing/duplicate names, direction conflicts, strict budgets,
GCC/Clang sanitizers and cross-platform C++ tests.

## Algorithm v13: bounded topology-preserving polyline displacement

`graph_topology` is a separately linkable C++17, renderer-neutral
**initial libtopology-like algorithm**. It is independent of Cola, libavoid,
UI and rendering. The input is a graph, nonoverlapping node rectangles,
explicit measured N/E/S/W boundary ports, and baseline polyline connectors.

- `audit_topology` validates routes against nodes, checks adjacent retracing,
  nonadjacent self-contact and ambiguous edge contacts, then records the **ordered,
  signed crossing partner sequence along every edge**, not merely a crossing
  count. Unmeasured Auto ports, self-loop edges, duplicate IDs and ambiguous
  collinear/shared routing are explicitly unsupported in this first stage.
- `move_topology_preserving` computes a bounded displacement toward a desired
  placement. It interpolates node positions and arclength-weighted waypoints,
  and validates multiple sampled intermediate geometries for node overlap,
  edge/node penetration, segment contact, ordered crossings and signs.
  Successful output reports its exact accepted fraction (possibly below 1.0).
  Requested full movement is not silently assumed feasible.
- Hard caps cover input nodes/edges, per-edge and batch waypoints, cumulative
  segment/obstacle tests, trial count, and interpolation frames. Failure
  returns a typed status and **empty output**; it never invokes a different
  layout engine or rerouting provider.
- The independent suite includes analytic 0/1/2-crossing embeddings, attempted
  reversal of crossing order, intermediate route contacts, impossible moves,
  bad ports, degenerate geometry, exhaustion and 48 deterministic graph moves.

The auditor uses the same double-precision rectangle faces as the port
anchors. The analytic guards interpolate those measured faces between the
start and goal layouts, and terminal tracks follow the faces they touch.

The auditor uses FMA-compensated determinants for endpoint orientations and
proper-crossing denominators/numerators, following the same
[Kahan product-residual formulation](https://perso.ens-lyon.fr/jean-michel.muller/MathsComp2015.pdf)
(Section 1) as bend-collapse eligibility. This prevents independently rounded
products from erasing a small nonzero determinant; the configured relative
`orientation_epsilon` still controls geometric ambiguity. Zero epsilon does
not enable exact predicates: subtraction rounding and underflow remain.
Regression inputs use `n=2^27` and `2^38`: the disjoint segments
`(0,0)->(2n,2n-2)` and `(n+1,n)->(n+2,n+1)` have endpoint orientations 2 and 4;
the midpoint-centered vectors `(n,n-1)` and `(n+1,n)` have determinant 1 and a
proper intersection with both parameters 1/2. Each family has 64 power-of-two
scale, transpose, reflection and independent route-reversal cases. Another
64 exact endpoint-on-segment contacts remain ambiguous. Default-tolerance
rejections and failure-output clearing are checked separately. Stationary and
rigid-translation continuation of the 128 disjoint/crossing cases retains all
four nonzero segment-pair guards and independently audited crossing signs.
No budgets, asymptotic complexity or external dependencies change.

**Limit:** sampled continuation does **not** certify *every instant* of a
continuous movement; this is a conservative numerical topology gate, **not
complete libtopology parity**. In particular, it does not yet preserve
arbitrary nonrectangular connector obstacles, overlapping/shared port stubs,
self-loop embeddings, cluster containment or every possible topological
isotopy. Future acceptance requires more general segment intersection events,
actual routed-connector integration, larger adversarial corpora and upstream
Adaptagrams differential tests. No Lean proofs are in scope.

## Algorithm v14: topology Tri / Straight / Bend analytic motion guards

`graph_topology_constraints` is an independent C++17 algorithm target
that bounds how far a node/connector arrangement can move toward its requested
position. Unlike the first sampled-only `GraphTopology` implementation, it
calculates conservative **analytic event fractions** before sampled auditing:

- **TriConstraint:** three affine scalar positions obey
  `(1-p)*u + p*v - w >= gap` (or the reversed inequality). The first
  separation-boundary event is computed by solving the exact linear slack in
  the displacement parameter, not by discretely sampling positions.
- **StraightConstraint:** for each nonincident node whose center scan lies
  strictly inside a baseline segment, retain its existing side of a material
  segment point with a node-face separation TriConstraint. Scan fraction is
  fixed at baseline; additional moving-rectangle collisions are checked by
  the independent full topology auditor.
- **BendConstraint:** every genuine noncollinear three-point connector bend
  has quadratic signed area under affine vertex motion. All analytic roots in
  `[0,1]` are considered, including two interior roots when initial and final
  bend signs agree; the earliest event caps the safe movement fraction.
  Audit, movement and explicit-edit implementations share a private
  FMA-compensated determinant so multiplication cancellation cannot silently
  discard a nonzero baseline bend or endpoint orientation. The targets remain
  separately linked, with no new public API or numeric dependency.
  Bend coefficients expand the relative affine vectors `u=u0+alpha*du`,
  `v=v0+alpha*dv`: constant `cross(u0,v0)`, linear
  `cross(du,v0)+cross(u0,dv)`, quadratic `cross(du,dv)`. This reuses the existing
  crossing polynomial primitive instead of inferring the coefficients from
  areas at `alpha=0,1,-1`, where large targets can erase an early event.
  Its linear coefficient accumulates all four signed products with FMA product
  residuals and TwoSum addition residuals, following
  [Ogita/Rump/Oishi Dot2](https://www.tuhh.de/ti3/paper/rump/OgRuOi05.pdf)
  (Algorithms 3.1, 3.5, 5.3). Summing two separately rounded determinants can
  otherwise lose a small term and miss a distinct-point bend tangency. Segment
  pair, crossing-track and segment/node corner polynomials share this primitive.
  The shared quadratic root solver also evaluates `b*b-4*a*c` with the private
  FMA-compensated determinant. Rounding the two products separately can merge
  nearby roots (stopping after the first) or turn a small negative discriminant
  into a spurious tangency. Bend, segment/node and collinear edit-contact events
  retain their existing root formulas and shared work budgets.
  When all three quadratic coefficients are small,
  [`frexp`](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/frexp)
  and [`ldexp`](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/ldexp) scale them
  upward by a common power of two before discriminant products are formed.
  This preserves their roots and avoids premature product underflow for small
  geometries. Coefficients are never scaled downward, which could erase a tiny
  constant beside a large quadratic target and move an early root to zero.
  This remains a numerical guard. Coordinate subtraction, coefficient/root
  rounding, underflow before scaling and extreme coefficient ratios can still
  affect events.
- **Node pairs:** intersect the open affine rectangle-overlap intervals on
  both axes, then cap movement before the earliest interior collision. This
  includes isolated nodes and prevents rectangles from tunneling between
  sampled frames. Boundary-only sliding/corner contacts and diagonal bypasses
  remain admissible. Each pair consumes one constraint and one evaluation
  from the existing shared budgets; this phase is O(nodes²) time and O(1)
  auxiliary storage. Baseline interior overlap is `InfeasibleBaseline`.
- **Internal waypoints:** use the same open-overlap interval calculation for
  every internal route vertex against every node rectangle, including the
  route's source and target. A point has zero extent in this calculation;
  boundary sliding, isolated corner tangency and a final-frame boundary touch
  remain admissible. This catches a vertex sweeping through a rectangle when
  the fixed center scan lies at a segment endpoint and generates no constraint.
  Baseline interior penetration is `InfeasibleBaseline`. Terminal anchors stay
  on their own node boundaries, with node-pair guards covering other nodes.
  Each internal-waypoint/node pair consumes one shared constraint/evaluation;
  the phase is O(nodes * internal-waypoints) time and O(1) additional storage.
  Its operations appear in the evaluation report without increasing the
  separate Straight/Bend counters.
- **Full segment/node events:** every segment is checked against every moving
  node rectangle, including its source and target. Work in node-relative
  coordinates to retain constant rectangle dimensions. Eight affine functions
  track endpoint/rectangle-face events; four quadratic functions track the
  rectangle corners against the moving supporting line. Their roots and `0/1`
  partition the motion into intervals whose separation signs are constant.
  Rectangle-axis projections and the segment normal classify each open
  interval, so extension-line roots and boundary-only tangencies do not cause
  a false collision. The separating-axis background is described by
  [David Eberly](https://www.geometrictools.com/Documentation/MethodOfSeparatingAxes.pdf);
  the affine/quadratic event partition is implemented independently here.
  The first penetrating interval caps motion before its entry boundary.
  Baseline penetration is `InfeasibleBaseline`. Each pair consumes one shared
  constraint and 1..30 evaluations: one initial check, up to 12 polynomial
  checks and up to 17 interval classifications. Swept axis separation and
  static relative geometry can finish at the initial check. The phase is
  O(nodes * segments) time and O(1) auxiliary storage, with at most 18 event
  times per pair and no per-pair heap allocation. Work appears in the existing
  evaluation report, while Straight/Bend counters retain their local meanings.
  Distinct root counts can change evaluation counts across geometric variants.
- **Continuous crossing order:** preserving each pair's proper crossing is
  insufficient when three lines meet and exchange their crossing sequence.
  Record proper baseline intersections on each carrier segment as rational
  affine-motion parameters `t=N(alpha)/D(alpha)`, with quadratic `N,D`.
  Sort the baseline parameters and retain each adjacent order gap. Existing
  pair-orientation guards keep denominator signs until their bounded event;
  the signed quartic numerator `N_right*D_left-N_left*D_right` must stay
  positive. Bernstein control hulls and left-first de Casteljau subdivision
  bound whole intervals rather than sample frames. Mathematical background:
  [convex hull property](https://pages.mtu.edu/~shene/COURSES/cs3621/NOTES/spline/Bezier/bezier-construct.html)
  and [curve subdivision](https://pages.mtu.edu/~shene/COURSES/cs3621/NOTES/surface/bezier-sub.html);
  the crossing polynomial and numerical prefix guard are independently
  implemented here. A triple contact shortens the step even if order never
  reverses. A coefficient-scaled margin of `128 * long-double epsilon` and
  a maximum subdivision depth of `double` precision bits bound numerical
  resolution; the first unresolved interval is excluded conservatively.
  The subsequent topology auditor retains its separate geometric epsilon;
  near a multiple root it may require a shorter step than this analytic cap.
  Every order gap consumes one constraint and one construction evaluation;
  every visited subdivision consumes one additional evaluation. Exhaustion
  fails transactionally, without publishing a partially checked prefix.
  The existing segment-pair counter includes order gaps. For `C` directed
  proper crossings, storage is O(C + double precision bits), sorting is
  O(C log C), and subdivision costs O(consumed evaluations). Two records
  per crossing are bounded by its four pair-orientation constraints.
- **Combination:** `move_topology_preserving` now optionally (default on)
  computes those analytic guards and only then runs its bounded multi-frame,
  complete graph collision and signed crossing-order audits. Reports include
  analytic fraction, number of generated Straight/Bend guards, and consumed
  guard operations. A goal that cannot be reached without an event may be
  accepted only as a smaller movement; no rerouting, implicit fallback, or
  silently relaxed constraint is performed.

Strict finite-coordinate and resource budgets, typed infeasible/numeric
failure and atomic outputs are required. The new regression suite includes
96 deterministic affine separation cases, a bend whose sign reverses twice
within one step, node/segment penetration, port-position composition,
exactly bounded work and previous GraphTopology movement cases.
Waypoint regressions include a rigid U-shaped route whose valid start and
finish hide an obstacle penetration: its right internal vertex first reaches
the obstacle at fraction `0.3`, even though all fixed scans skip the obstacle.
Thirty-two scaled/transposed/reflected/reversed cases independently audit
accepted prefixes. A returning waypoint hits its incident source (or target
after edge reversal) at fraction `41/124`. Moving obstacles, rigid graph
translation, diagonal bypass, boundary policies, exact budgets and atomic
failure outputs are also covered.
Full-segment regressions include a horizontal connector moving by `(200,-100)`
past a rectangle at `(150,-50)`: its endpoints never enter the rectangle,
but its interior penetrates between fractions `0.4` and `0.5`. Thirty-two
scaled/transposed/reflected/reversed cases audit accepted prefixes. A rotating
segment with a translating rectangle tests two-root quadratic events and
ignores a first root lying on the line extension; a double-root corner touch
remains admissible. Exact constraint/evaluation boundaries cover both root
generation and interval classification failures.
Crossing-order regressions have three persistent proper crossings and valid
start/end signatures, but exchange their order twice at fractions `1/4` and
`3/4`. Rotating all three lines produces an order polynomial proportional to
`(alpha-1/4)*(alpha-3/4)*(128-alpha^2)`; a variant uses a double root at `1/2`.
Sixty-four scale/transpose/reflection/reversal cases exercise both exchange
and pure triple tangency, plus independent accepted-prefix audits, exact
shared budgets, coefficient subdivision exhaustion and rigid translation.

Cancellation-scale bend regressions use `A=(0,0)`, `P=(n,n-1)` and
`B=(2n+1,2n-1)` for `n=2^27,2^38`. Moving P by `(0,1)` gives the exact signed
area `1-(2n+1)*alpha`, with a guard boundary at
`(1-min_bend_area_ratio)/(2n+1)`. Sixty-four combinations of power-of-two
scale, transpose, reflection, endpoint reversal and default/zero margins
require a strictly earlier, positive safe fraction; widening and exactly
collinear controls retain full movement. These tests target multiplication
cancellation only; subtraction, coefficient arithmetic, root rounding and
underflow still limit the numerical guard's precision.

Early double-root regressions use fixed `A=(0,0)`,
`P: (-e,0)->(n,0)` and `B: (0,-e)->(0,n)`. Their exact signed area is
`(alpha*(n+e)-e)^2`, so the guard boundary is
`e/(n+e)*(1-sqrt(min_bend_area_ratio))`. At `n=2^38,e=2^-100`, the large
areas sampled at `+/-1` lose the linear coefficient entirely, despite a
positive normal-range baseline area `2^-200`. The direct expansion retains
the event. Tests exercise 128 combinations of `n=2^30,2^38`,
`e=2^-20,2^-100`, power-of-two scales, axis/reflection/endpoint transformations
and default/zero margins. Corresponding moves toward `(-n,0)` and `(0,-n)`
increase the area and retain full movement. Existing two-distinct-root and
crossing-order cases remain separate regressions; no budget or public
interface changes accompany the coefficient construction.

**Limitations:** this is a conservative *local guard*, not a complete
`libtopology` implementation. Fixed baseline scan fractions may differ from
actual moving scan intersection positions. Segment/node and crossing-order
event checks are numerical, using floating-point coefficients, roots, control
hulls and interval classifications;
they are not exact predicates or a certified continuous-geometry proof. The
subsequent sampled topology audit can still miss other contacts between samples,
and the current implementation
does not split/merge edge segments at an activated constraint, recompute route
homotopy, or guarantee a continuous ambient-isotopy certificate. These remain
algorithmic follow-ups, not Lean/formal-proof tasks.

### Analytic segment-pair crossing events (v14 follow-up)

For each independent pair of routed segments AB and CD, including
nonadjacent segments within the same route, the guard now
tracks `orient(A,B,C)`, `orient(A,B,D)`, `orient(C,D,A)`, and
`orient(C,D,B)` under the same affine movement model as the topology
interpolator. Each orientation is a quadratic in movement fraction.
Nonzero baseline orientations are prevented from reaching zero before
the accepted step, even if the start and end orientations share a sign
but change sign twice between them. Consequently a movement that
swaps two connectors cannot be incorrectly approved solely because
`samples_per_trial=1` observes a valid final configuration.

These O(segment-pair-count) orientation guards have explicit operation
and constraint budgets, and independently report how many were examined.
Within a route of S segments, `(S-1)*(S-2)/2` nonadjacent pairs are examined
when S >= 2. Adjacent segments share their moving waypoint and retain their
existing bend guards. Each pair consumes four evaluations/constraints from
the existing shared budgets, including baseline-zero orientation checks.
A fully collinear pair consumes one additional evaluation/constraint for
the projected interval check; the report counts each disjoint interval guard
once, alongside the nonzero orientation constraints. This adds O(S²)
time per route and O(1) auxiliary storage beyond its existing motion tracks.
Exhaustion clears the guard report and all composed movement output.

Regression includes a six-waypoint spiral whose start and end geometries
are valid but whose intermediate motion self-intersects. Its first contact
at movement fraction `21/850` is capped analytically even with endpoint-only
sampling. Scaled/reflected variants, reversed edge orientation, rigid
translation and exact shared-budget boundaries are also covered. The full
geometry audit can further shorten the analytic prefix for node collisions.

For baseline-collinear **disjoint** pairs, the first segment's dominant axis
provides strictly separated projected intervals. All four endpoint gaps are
affine in movement fraction; the guard stops before the first gap reaches
zero, allowing either segment's endpoint order to change without overlooking
the approaching endpoint. This applies to cross-route and same-route
nonadjacent pairs. It is conservative: transverse separation during motion
could permit a longer step than fixed-axis projection admits. Baseline
touching/overlapping pairs remain subject to the existing full audit.

Regression includes collinear connectors with a valid start and finish but
an intermediate overlap at fraction `1/5`; their nodes slide in opposite
boundary lanes without colliding. Horizontal, vertical and diagonal variants,
four scales, reversed edges and route permutation exercise the same event,
with independently audited accepted prefixes. Same-route collinear segments,
rigid translation, separating motion, changing endpoint motion, baseline
contact policy and exact shared-budget failures are covered as well.
No complete continuous embedding guarantee is claimed: endpoint events,
incident-node geometry and other baseline-zero degeneracies still require
the independent full collision/crossing audit.

## Algorithm v15: Straight/Bend topology events and bounded VPSC composition

`graph_topology_edits` performs explicit topology-preserving route
representation changes independently from the original topology search:

- **Straight -> Bend:** insert a caller-specified non-collinear waypoint at
  a strict interior segment fraction with measured displacement. With
  `audit.analytic_guards` enabled (the default), continuously check both
  affected affine segments against every fixed node, including source/target
  rectangles, using the same segment/node event partition as graph movement.
  Boundary-only contact remains allowed. A collision at any intermediate
  time rejects the entire edit with `NoAdmissibleStep`; the requested bend
  is not replaced by an implicit partial edit. A private motion interface
  shares the existing numerical algorithm without adding a public API.
  Continuously check both child segments against all remaining fixed route
  segments as well, including adjacent and nonadjacent segments of the same
  edge. Each pair's four endpoint/line orientations are affine; at their
  positive roots, a relative-coordinate dot product tests finite segment
  membership. Finite-segment classification bounds the absolute product terms
  at the actual event/probe fraction, keeping unrelated late motion out of an
  early event's roundoff margin. For coefficients' absolute term sums `M0,M1,M2`,
  the margin is `32*epsilon(long double)*(M0+t*M1+t*t*M2)` at fraction `t`.
  Permanently collinear witnesses use quadratic dot roots.
  Supporting-line extensions, legal shared graph terminals, and immediate
  departure from an initial split seed at an existing crossing remain legal.
  Endpoint contacts and shared-terminal collinear overlaps reject the edit.
  Each split consumes two constraints per node and 1..30 evaluations per
  segment/node pair, plus `2*(S-1)` route-pair constraints with 4..13 evaluations
  each (`S` is the total number of route segments before insertion). Both
  guards share `audit.max_guard_constraints/evaluations` cumulatively across
  the entire batch. Each split takes O(nodes+S) guard work and O(1) auxiliary
  storage. Existing tight budgets may need to account for the added route
  checks. Explicitly disabling `analytic_guards`
  retains sampled-only continuation. Audit each
  sampled intermediate vertex motion against the ORIGINAL full ordered/signed
  crossing signature, all node rectangles and exact port anchors.
- **Bend -> Straight:** prune only a forward, (numerically) collinear interior
  bend and re-audit the complete result. For a nonzero computed area within
  `collinear_tolerance`, first check the continuous affine collapse from the
  bend to its perpendicular projection onto the neighbor segment. Both moving
  segments use the same node/contact guards and cumulative budgets as a split.
  Their two original segments are excluded from route-pair checks, giving
  `2*(S-2)` route constraints plus the same two-per-node work. A contact before
  the final seed rejects the entire edit. At the final instant the seed is
  deleted before the full audit, allowing removal at an existing proper
  crossing. Collapse orientation coefficients use independently evaluated
  endpoint orientations to retain a final zero without coefficient cancellation.
  Endpoint signs classify interior affine events before their fractions are
  used: an opposite-sign root still rejects the edit when its fraction rounds
  to zero or one. Initial split contacts and final removed collapse seeds keep
  their exemptions only when the corresponding computed orientation is zero.
  Bend area uses FMA product-error compensation; equal rounded products alone
  cannot select the motion-free path. The perpendicular seed is computed as
  a normal displacement from the bend, retaining tiny movements that remote
  coordinate interpolation can erase. This uses the standard-library FMA and
  the [Kahan compensated-product formulation](https://perso.ens-lyon.fr/jean-michel.muller/MathsComp2015.pdf)
  (Section 1); it is still a numerical predicate, not exact geometry arithmetic.
  Zero compensated area prunes without consuming motion work; merge audit/report
  counts retain their original final-only behavior. Disabling `analytic_guards`
  explicitly retains unchecked approximate removal followed by the final audit.
  Edits are applied in caller sequence; each subsequent index addresses the
  updated route. Tight mixed-batch budgets must account for collapse work too.
- Transactional errors, exact input indices and explicit resource limits
  (`max_edits`, `max_audits`, `continuation_frames`, route point budgets).
  No guessed collision detours, libavoid fallback, or silent topology change.
  Crossing order during edit continuation remains sampled. The continuous
  node/contact guards and sampled continuation do NOT prove an unsampled
  ambient isotopy; the numerical checks are not exact predicates.

`graph_topology_projection` composes the native VPSC/2D projection
with explicitly requested topology edits and the audited topology movement.
A successful result MUST achieve the **entire** projected node goal and every
hard pin exactly. Full displacement takes node coordinates directly from the
projected goal, preserving small exact pins even after large translations.
If only a fractional topology-preserving move is feasible,
the composed operation returns `NoAdmissibleStep` with EMPTY output instead
of claiming the VPSC constraints were met. Projection failures propagate in a
separate typed field. This is an explicitly ordered combination of native
algorithms, not an automatic optimization fallback.

The independent tests cover real non-collinear bends, exact straight-bend
merges, crossing changes, node penetration, route/operation budget exhaustion,
deterministic variants, full projected moves with exact pins, partial-move
rejection and infeasible VPSC pin constraints. Both modules are C++17,
renderer-neutral and independently linked.

Split-motion regressions move the new point from `(55,5)` to `(95,-995)`
past a small rectangle at `(55,-30)` (waypoint collision) or `(65,-30)`
(segment-interior collision with all waypoints outside). All default eight
sampled frames miss the collision, while continuous checks reject it.
Sixty-four scaled/transposed/reflected/reversed cases use independent
intermediate geometry audits. Boundary tangency, incident nodes, exact
single-edit and cumulative batch budgets, polynomial evaluation exhaustion
and transactional VPSC composition are also covered.

An isolated-contact regression splits the same horizontal segment across a
vertical route at `x=56`. At `alpha=1/40` the new bend lies on the other edge;
the crossing immediately transfers between the child segments, so every
default sampled frame retains the original signature and misses the contact.
Continuous route checks reject the entire edit. Sixty-four transformed cases
include large translations and independent event-frame audits. Shared graph
anchors, supporting-line extensions, seeds at existing proper crossings,
persistent collinearity, self-contact, exact route-work budgets and atomic
projection failure are also tested.

Near-collinear collapse regressions start at `(10,5) -> (55,5.0001) -> (100,5)`.
A thin node inside the swept triangle is absent from both endpoint geometries,
yet the collapsing bend penetrates it. A diagonal second route through
`(55,5.00005)` produces an isolated bend contact while both endpoint signatures
remain identical. Continuous checks reject both removals. Three sets of 64
transformed cases cover node sweeps, route contacts and legal final crossing
seeds; default-tolerance thin obstacles, shared/adjacent anchors, exact pruning,
cumulative mixed-edit budgets and atomic VPSC composition are also covered.

Cancellation regressions use `u=(n,n-1)`, `v=(n+1,n)` for `n=2^27` and `2^38`:
the determinant is `n*n-(n-1)*(n+1)=1`, while separately rounded products can
coincide. Sixteen axis/reflection/reversal variants reject zero-tolerance
removal and require continuous guard work at nonzero tolerance, while retaining
unobstructed collapse and exactly collinear diagonal pruning. Sixteen further
variants place a thin rectangle at the midpoint of the tiny perpendicular
collapse; independent midpoint audits confirm penetration although baseline
and final routes pass their audits. The continuous guard rejects the batch.

Event-boundary regressions collapse `(-32,0) -> (0,2^-20) -> (32,0)` past a
route segment from `(-2*e,-e)` to `(40,40)`, with `e=2^-100` and an explicit
zero orientation tolerance. The bend contacts the other route at height near
`e`, transferring its proper crossing between child segments. Baseline/final
signatures agree, but the event fraction near `1-2^-80` rounds to one. Sixteen
scaled/transposed/reflected cases reject the contact with default or zero
guard backoff; VPSC composition also clears the entire result. Sixteen further
cases insert a bend with displacement `(2^38,-2^38)` across a vertical segment
at `x=2^-1060`. The positive event fraction `2^-1098` underflows in binary64;
independent contact-frame audits and sampled-only controls verify the missed
crossing transfer. Endpoint-sign classification rejects these edits too.

Large-displacement membership regressions split the internal `(-16,0)` to
`(16,0)` segment with displacement `(D,-D)`, for `D=2^30` and `2^38`.
The new bend reaches `(1,-1)` at `t=1/D`; a fixed route from `(1,40)` to
`(1,100)` is only a supporting-line extension there. Its finite-membership
dot product is `4141`, and the absolute term sum at this event is `4145`.
Using the entire displacement for roundoff instead scales as `2*D*D` and can
incorrectly reject the legal split. Sixty-four scaled/transposed/reflected/
reversed/translated cases retain exact 14-constraint budgets and atomic
13-constraint exhaustion. Sixty-four paired cases extend the vertical route
to `(1,-100)`, making the same event a real contact that must reject; independent
event audits, sampled-only controls and successful/failing VPSC composition
verify both outcomes. The numerical guards still do not use exact predicates.

**Current limits:** topology surgery locations/displacements are supplied by
the caller, not automatically scheduled from a scanline collision event.
This initial module does NOT implement upstream automatic StraightConstraint
activation, bend-point-to-obstacle-corner ownership, segment reassignment,
general homotopy transitions, arbitrary obstacle shapes or global topology
optimization. More libtopology-like event detection and constraint propagation
remain open. No Lean proofs are in scope.
