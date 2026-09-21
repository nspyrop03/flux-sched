# Resource Matching Scoring in `dfu_match_multilevel_id`

This note explains how scores flow through Flux's depth-first resource matcher, using two concrete examples:

1. selecting cores within one node by core ID;
2. selecting cores across multiple nodes using a node-level score factor.

The central rule is:

> Child scores select children; the current vertex's score ranks that vertex among its siblings.

## The objects involved

The resource graph contains actual resources and containment edges:

```text
node0
├── core0
├── core1
└── core2
```

The jobspec describes the required resource shape:

```text
node[1]
└── core[2]
```

At each visited graph vertex, `dfu_impl_t::dom_dfv()` creates a local `scoring_api_t`. Conceptually, it contains:

```cpp
struct SimplifiedScoringState {
    map<resource_type, vector<Candidate>> child_candidates;
    int64_t current_vertex_score;
};
```

Each candidate group contains approximately:

```cpp
struct SimplifiedCandidate {
    int64_t score;
    unsigned count;
    unsigned needs;
    edge edge_to_resource;
};
```

The real types are `scoring_api_t`, `detail::evals_t`, `eval_egroup_t`, and `eval_edg_t` in:

- `resource/evaluators/scoring_api.hpp`
- `resource/evaluators/edge_eval_api.hpp`

## Score meanings

The matcher uses the same integer for validity and preference:

```cpp
MATCH_UNMET = 0;
MATCH_MET   = 1;
```

An evaluation group is qualified when its score is greater than the default cutline of zero. A score of zero is therefore an invalid/unmet candidate, while a positive score is valid.

Among valid candidates, the policy comparator defines which score is preferable:

```cpp
fold::less     // smaller score first
fold::greater  // larger score first
```

`m_comp` only compares already-calculated scores. It does not calculate a score.

## The score of one vertex

`multilevel_id_t::dom_finish_vtx()` calculates the current vertex's score as:

```cpp
overall = MATCH_MET
        + m_multilevel_scores
        + g[u].id
        + 1;
```

Here:

- `MATCH_MET` says the candidate is valid;
- `m_multilevel_scores` contains configured factors for strict ancestors on the current DFS path;
- `g[u].id + 1` is the current vertex's local ID preference.

Without ancestor factors, the formula reduces to:

```text
overall = vertex ID + 2
```

## How a child result reaches its parent

After a child successfully completes `dom_finish_vtx()`, the traversal wraps its result in an `eval_egroup_t`:

```cpp
eval_edg_t ev_edg(count, count, exclusive, edge);
eval_egroup_t egrp(child_score, child_availability, 0, exclusive, false);
egrp.edges.push_back(ev_edg);
parent_dfu.add(subsystem, child_type, egrp);
```

The edge itself is not independently scored. The evaluation group associates the child's subtree score with the edge that must eventually be selected to reach that child.

## Example 1: selecting cores within one node

Consider this graph:

```text
node0
├── core0
├── core1
└── core2
```

and this request:

```text
node[1]
└── core[2]
```

Assume no multilevel factors are configured.

### Step 1: score each core

Each core is visited recursively. Since cores are leaves, they have no child requirements to select.

Their scores are:

```text
core0: MATCH_MET + 0 + id 0 + 1 = 2
core1: MATCH_MET + 0 + id 1 + 1 = 3
core2: MATCH_MET + 0 + id 2 + 1 = 4
```

After each recursive visit returns, node0's local `scoring_api_t` contains:

```text
resource type: core

candidate  score  count  needs
core0      2      1      0
core1      3      1      0
core2      4      1      0
```

These are qualified candidates, but none has been selected yet.

### Step 2: check node0's child requirement

When node0 reaches `dom_finish_vtx()`, it finds the matching jobspec resource `node[1]`, then examines its child request `core[2]`.

Conceptually:

```cpp
unsigned qualified = dfu.qualified_count(subsystem, "core"); // 3
unsigned count = calc_count(core_request, qualified);         // 2
```

If `calc_count()` returns zero, node0 cannot satisfy the request and its score becomes `MATCH_UNMET`.

Here, two of three cores can be selected, so matching continues.

### Step 3: choose the best two cores

Node0 calls:

```cpp
dfu.choose_accum_best_k(subsystem, "core", 2, m_comp);
```

With `low_first_t`, `m_comp` is `fold::less`, so the candidates are sorted in ascending score order:

```text
candidate  score  selected
core0      2      yes
core1      3      yes
core2      4      no
```

With `high_first_t`, `m_comp` is `fold::greater`:

```text
candidate  score  selected
core2      4      yes
core1      3      yes
core0      2      no
```

Internally, `choose_best_k()` records the selection by setting the selected groups' `needs` fields. Later, the traverser uses those fields to mark graph edges for allocation.

### Step 4: understand the `accum` part

`choose_accum_best_k()` also sums the scores of selected candidates. For low-first, it returns:

```text
2 + 3 = 5
```

For high-first, it returns:

```text
4 + 3 = 7
```

`multilevel_id_t` ignores this return value. In this policy, the important effect of the call is selecting and marking the best child candidates.

### Step 5: score node0 independently

After selecting its cores, node0 calculates a fresh score for itself:

```text
node0 score = MATCH_MET + 0 + node ID 0 + 1 = 2
```

It does not use the sum of the core scores:

```text
node0 score != core0 score + core1 score
node0 score != 5
```

The two kinds of scores have different purposes:

```text
core scores  → choose cores within node0
node score   → compare node0 with sibling nodes
```

## Example 2: selecting with a node-level factor

Now consider repeated core IDs under two nodes:

```text
node0
├── core0
└── core1

node1
├── core0
└── core1
```

The request is:

```text
node[1]
└── core[1]
```

Without an ancestor factor, both `core0` vertices receive score 2 and both `core1` vertices receive score 3. Their core IDs alone do not identify which node should be preferred.

The policy factory configures a node factor with:

```cpp
add_score_factor(node_rt, 1, 10000);
```

### Factor calculation

When traversal enters a configured resource type, `dom_discover_vtx()` calls:

```cpp
factor = calc_factor(g[u].id + 1, g[u].uniq_id);
```

The main portion of the factor is:

```text
factor = ((resource ID + 1) + add_by) × multiply_by
```

The implementation also adds a smaller `uniq_id`-derived tie breaker:

```text
tie = abs((uniq_id % multiply_by) - 1)
factor = multiplied portion + tie
```

For clarity, the following calculations omit the tie breaker.

With `add_by = 1` and `multiply_by = 10000`:

```text
node0 factor = ((0 + 1) + 1) × 10000 = 20000
node1 factor = ((1 + 1) + 1) × 10000 = 30000
```

### Traversing node0

On entry to node0:

```text
m_multilevel_scores = 20000
```

That value remains active while node0's descendants are visited:

```text
node0/core0 = MATCH_MET + 20000 + core ID 0 + 1 = 20002
node0/core1 = MATCH_MET + 20000 + core ID 1 + 1 = 20003
```

For low-first, node0 selects its `core0` candidate.

Before node0's own score is calculated, its factor is removed:

```cpp
m_multilevel_scores -= node0_factor;
```

Node0 is then scored by its ordinary ID:

```text
node0 score = MATCH_MET + 0 + node ID 0 + 1 = 2
```

### Traversing node1

After node0 finishes, its factor is no longer in the path accumulator. On entry to node1:

```text
m_multilevel_scores = 30000
```

Its cores receive:

```text
node1/core0 = MATCH_MET + 30000 + core ID 0 + 1 = 30002
node1/core1 = MATCH_MET + 30000 + core ID 1 + 1 = 30003
```

For low-first, node1 also selects its local `core0`. Before node1 itself is scored, its factor is removed:

```text
node1 score = MATCH_MET + 0 + node ID 1 + 1 = 3
```

### Graph-level node selection

At the end of traversal, the graph-level scoring object has two valid node candidates:

```text
node0 → score 2; selected descendant is node0/core0
node1 → score 3; selected descendant is node1/core0
```

`dom_finish_graph()` selects the requested one node.

With low-first:

```text
node0 wins because 2 < 3
final allocation: node0/core0
```

With high-first:

```text
node1 wins because 3 > 2
final allocation: node1/core1
```

The high-first node1 subtree selected `core1` internally because `30003 > 30002`.

## Why the current vertex's factor is removed

`m_multilevel_scores` represents configured ancestors on the current DFS path. A configured factor affects descendants of that resource, not the resource itself.

For a deeper hierarchy:

```text
rack
└── node
    └── core
```

the intended score structure is:

```text
rack score = rack ID
node score = rack factor + node ID
core score = rack factor + node factor + core ID
```

When scoring `node`, the node factor must therefore be removed while the rack factor remains. When scoring `core`, both rack and node are strict ancestors, so both factors remain.

This is why factors are pushed in `dom_discover_vtx()` and popped in `dom_finish_vtx()`.

## End-to-end scoring flow

```text
dom_dfv(parent)
│
├── create parent's local scoring_api_t
├── dom_discover_vtx(parent)
│   └── add configured path factor, if any
│
├── recursively visit each child
│   ├── child calculates its overall_score
│   └── traverser adds child score and edge to parent's scoring_api_t
│
├── dom_finish_vtx(parent)
│   ├── verify enough qualified children exist
│   ├── choose best required children using their scores
│   ├── remove parent's own path factor, if configured
│   └── calculate parent's independent overall_score
│
└── return parent's score to its parent
```

At the root, `dom_finish_graph()` performs the final top-level resource selection because there is no parent vertex to do it.

## The key separation

Keep these three operations separate when reading or implementing a policy:

```text
score calculation
    dom_finish_vtx() calls set_overall_score()

score comparison
    m_comp defines ascending or descending preference

candidate selection
    choose_accum_best_k() sorts and marks required candidates
```

The shortest reliable mental model is:

> A vertex first uses descendant scores to choose its required children. It then creates its own score so its parent can compare it with sibling vertices.

## Relevant source locations

- `resource/policies/dfu_match_multilevel_id_impl.hpp`
  - factor calculation;
  - preorder path-factor update;
  - postorder child selection and vertex scoring;
  - graph and slot finalization.
- `resource/traversers/dfu_impl.cpp`
  - `dom_dfv()` implements one vertex visit;
  - `explore_statically()` and `explore_dynamically()` propagate child results;
  - `resolve_graph()` performs final graph resolution.
- `resource/evaluators/scoring_api.hpp`
  - candidate storage interface;
  - `choose_accum_best_k()` and `choose_accum_all()`.
- `resource/evaluators/edge_eval_api.hpp`
  - candidate group and edge records;
  - sorting and assignment of `needs`.
- `resource/evaluators/fold.hpp`
  - score comparators and score accumulation.
