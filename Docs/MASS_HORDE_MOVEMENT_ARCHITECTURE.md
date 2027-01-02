# Mass Horde Movement Architecture

This document describes the current implementation on `feature/mass-vat-organized`.

## Current movement pipeline

1. **Shared regional NavMesh routes** — one Recast path is generated for each occupied spatial/height region and target. Route builds are budgeted to eight synchronous path queries per frame.
2. **Per-agent route following** — each enemy follows a look-ahead point on its shared Recast path. Look-ahead stops at sharp corners to avoid cutting across ramps or narrow turns.
3. **Local spatial grid** — agents are indexed into 300 cm XY cells and 250 cm height layers. Neighbor queries only inspect nearby cells.
4. **Smoothed crowd pressure** — cell occupancy is exponentially smoothed over time and briefly decays after a cell empties. This avoids pressure direction snapping at cell boundaries. The resulting bias is separate from pairwise RVO2.
5. **Traffic bias** — alternating weak lateral preferences reduce identical passing-side choices in dense opposing streams.
6. **RVO2 / ORCA** — the nearest configured neighbors are used for local predictive avoidance. Candidate collection is bounded to the closest neighbor count instead of sorting every nearby agent.
7. **Density-adaptive pass-through** — effective personal-space radius compresses by up to 35% as local density rises.
8. **NavMesh-constrained movement** — the final desired position is projected to navigation and rejected if projection would jump too far sideways or vertically.
9. **Visual facing** — facing remains separate from the Mass entity transform so VAT mesh rotation does not overwrite the movement transform.

## Avoidance groups

`FMassHordeAvoidanceFragment` provides two bitmasks:

- `Group`: the category this entity belongs to.
- `Mask`: the categories this entity is willing to avoid.

A pair is considered only when both masks include the other entity's group. Defaults preserve the existing behavior: group 1 and all groups enabled.

This creates a foundation for different creature, vehicle, aircraft and ally categories. The current movement processor is still a ground/NavMesh creature controller; other movement models need their own movement processors rather than being forced through ground projection.

## Deliberate constraints

- The system does not perform a hard post-projection separation push. That pass can push agents out of the valid NavMesh corridor and create repeated projection failures.
- The pressure field is a smoothed preferred-direction bias, not a physical force. Route following remains dominant.
- The route queue is bounded by active occupied regions and the per-frame build budget; stale region requests are pruned.
- NavMesh links and modifiers are consumed through Unreal's normal Recast pathfinding.
- Multi-goal support currently assigns each agent to its nearest projected player goal and maintains separate shared routes per target.
- Route generation is frame-budgeted, but path queries are currently synchronous. Pending work is compacted and discarded when its regions become inactive, preventing stale queued requests from accumulating. A true async path request pipeline is still not implemented.
- Ground-normal alignment, flying and falling require separate surface/vertical movement data and are not enabled in this ground controller yet.

## Initial tuning

The initial defaults are intentionally conservative:

- Route look-ahead: at least 220 cm.
- RVO neighbor distance: 450 cm.
- RVO maximum neighbors: 16.
- Minimum route-forward speed after avoidance: 45% of configured movement speed.
- Density radius compression: 0–35%.

These values should be profiled and tuned in the actual level. The earlier baseline compiled successfully in the user's UE 5.9 installation. The latest queue-pruning and smoothed-pressure edits were made after that compile and still require the next compile. Runtime behavior has not yet been tested.
