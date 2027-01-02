# Mass Horde Movement Architecture

This document describes the current implementation on `feature/mass-vat-organized`.

## Current movement pipeline

1. **Shared regional NavMesh routes** — one Recast path is generated for each occupied spatial/height region and target. Requests are submitted asynchronously through `UNavigationSystemV1::FindPathAsync`, with at most eight submissions per frame. Generation tokens reject callbacks from obsolete player goals.
2. **Per-agent route following** — each enemy follows a look-ahead point on its shared Recast path. Look-ahead stops at sharp corners to avoid cutting across ramps or narrow turns.
3. **Local spatial grid** — agents are indexed into 300 cm XY cells and 250 cm height layers. Neighbor queries only inspect nearby cells.
4. **Smoothed crowd pressure** — cell occupancy is exponentially smoothed over time and briefly decays after a cell empties. This avoids pressure direction snapping at cell boundaries. The resulting bias is separate from pairwise RVO2.
5. **Traffic bias** — alternating weak lateral preferences reduce identical passing-side choices in dense opposing streams.
6. **RVO2 / ORCA** — the nearest configured neighbors are used for local predictive avoidance. Candidate collection is bounded to the closest neighbor count instead of sorting every nearby agent.
7. **Density-adaptive pass-through** — effective personal-space radius compresses by up to 35% as local density rises.
8. **NavMesh-constrained movement** — the final desired position is projected to navigation and rejected if projection would jump too far sideways or vertically.
9. **Surface-aligned VAT presentation** — the mesh's visual up axis is estimated from the current Recast route grade; bounded lateral-acceleration banking adds a small roll. Both are visual-only and never rotate the Mass root or alter navigation.
10. **Asynchronous route completion** — route callbacks populate the shared route cache; failed requests receive a retry delay, and old-goal callbacks are ignored.

## Avoidance groups

`FMassHordeAvoidanceFragment` provides two bitmasks:

- `Group`: the category this entity belongs to.
- `Mask`: the categories this entity is willing to avoid.

A pair is considered only when both masks include the other entity's group. Defaults preserve the existing behavior: group 1 and all groups enabled.

This creates a foundation for different creature, vehicle, aircraft and ally categories. The current movement processor is still a ground/NavMesh creature controller. Flying, falling and vehicle movement processors are not implemented by the group/mask fragment alone.

## Deliberate constraints

- The system does not perform a hard post-projection separation push. That pass can push agents out of the valid NavMesh corridor and create repeated projection failures.
- The pressure field is a smoothed preferred-direction bias, not a physical force. Route following remains dominant.
- The route queue is bounded by active occupied regions and the per-frame build budget; stale region requests are pruned.
- NavMesh links and modifiers are consumed through Unreal's normal Recast pathfinding.
- Multi-goal support currently assigns each agent to its nearest projected player goal and maintains separate shared routes per target.
- Route requests are asynchronous and frame-budgeted. Pending work is compacted and discarded when its regions become inactive, and generation tokens reject results for outdated player goals.
- The current shared regional route cache behaves as a coarse shared flow corridor, but it is not a full navigation-polygon flow-field solver or a custom grid A* implementation. Recast remains responsible for pathfinding.
- Ground alignment is an approximation derived from route grade, not a sampled physical ground normal. It is suitable for gradual ramps but does not provide robust contact orientation on arbitrary uneven terrain.
- Dedicated flying, falling and vehicle movement models remain separate work; they should not be forced through the ground NavMesh projection.

## Initial tuning

The initial defaults are intentionally conservative:

- Route look-ahead: at least 220 cm.
- RVO neighbor distance: 450 cm.
- RVO maximum neighbors: 16.
- Minimum route-forward speed after avoidance: 45% of configured movement speed.
- Density radius compression: 0–35%.

These values should be profiled and tuned in the actual level. The user previously reported a successful compile of an earlier baseline. The asynchronous route and visual alignment/banking changes in the current branch have not yet been compiled or runtime-tested.
