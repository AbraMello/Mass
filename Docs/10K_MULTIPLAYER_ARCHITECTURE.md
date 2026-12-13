# 10,000-Enemy Shared-World Multiplayer Architecture

## Locked project target

- Unreal Engine: 5.9
- Population: 10,000 enemies total in one shared world (not 10,000 per player).
- Initial network model: listen server (host plus remote clients).
- Authority: the host/server owns enemy spawning, simulation, combat outcomes, and persistent enemy state.
- Clients: render a locally represented view of the same authoritative population.

## Repository implementation status

The `architecture/10k-listen-server` branch now contains the first foundation changes:

- `MassGameplay` is enabled in `Mass.uproject`.
- `MassCore`, `MassEntity`, `MassCommon`, `MassLOD`, `MassSpawner`, `MassRepresentation`, and `MassReplication` are module dependencies.
- `UMassHordeSubsystem` is a `UTickableWorldSubsystem`, because the initial movement proof needs world ticking and the Mass entity manager is world-scoped.
- The subsystem creates 100 server-authoritative Mass entities in one archetype at world begin play.
- Each test entity currently has a transform and a custom fragment containing an ID and health.
- The subsystem uses Mass's built-in `FTransformFragment` plus a project horde fragment for health/velocity, and simulates each entity at a fixed 20 Hz step, seeking the nearest player and stopping its forward chase inside 150 cm.
- A 2D spatial hash gathers nearby Mass entities for local separation, avoiding a full all-pairs comparison.
- A single replicated visual-bridge Actor carries a Fast Array of quantized positions at 10 Hz; it is one bridge for the whole crowd, not one Actor per enemy.
- The bridge renders capsule-shaped Instanced Static Mesh representations and interpolates received positions on each machine.
- Client worlds do not create or simulate a second population.
- The developer confirmed a successful UE 5.9 build of the earlier server-spawn foundation and a listen-server log with `NetMode=2`; the new visual/movement implementation has not yet been built in the developer's UE 5.9 installation.

**Current limitations:** the first visible prototype uses capsule placeholders rather than animated Combat Variant characters. Movement and separation currently run in a world subsystem loop over Mass fragments; converting this prototype into scheduled Mass processors and adopting the engine's Mass Representation/Replication LOD pipeline remain follow-up work. The single bridge currently sends all 100 prototype positions to each client; per-connection relevance and scale testing are still required before increasing the population.

## Core architecture

### 1. One authoritative population

Create and mutate the enemy population on the server only. Clients must never independently decide authoritative enemy health, damage, deaths, target selection, or spawn/despawn state.

The host's local player and remote clients all observe the same population. Do not create a separate 10,000-enemy population per connection.

### 2. Mass entities, not 10,000 replicated Actors

Use Mass entities for the population. Avoid one replicated Actor per enemy and avoid enabling Actor movement replication for the crowd.

Use Actors only for player-controlled pawns and exceptional nearby gameplay interactions where an Actor is genuinely required.

### 3. Per-connection relevance and update rates

Evaluate enemy relevance separately for each connected player. A nearby enemy may need detailed state for one client while remaining a cheap distant representation for another.

Use Mass LOD/replication facilities where they fit the engine version, then validate their actual bandwidth and CPU cost in a two-machine test. Do not assume visual LOD, simulation LOD, and replication LOD are interchangeable.

A starting policy to test (not a final balance decision):

- Near: full gameplay detail and more frequent state updates.
- Mid-range: simplified simulation and less frequent state updates.
- Far: low-cost representation, coarse updates, or no per-enemy visual representation when not needed.

The server remains authoritative at every tier. Lower tiers must not silently change gameplay outcomes.

### 4. Replicate state changes, not every transform every frame

Prefer compact, quantized state updates and event-driven changes for data such as health, combat state, and death. Movement should be reconstructed/interpolated client-side from sparse authoritative state where acceptable.

Do not start with deterministic lockstep as a requirement. First establish a working authoritative server simulation and measure its CPU/network cost. Lockstep would add determinism and debugging constraints that are not justified until measurements show a need.

### 5. Shared-world combat and targeting

The server owns target assignment, damage, attack cooldowns, and death. Partition/spatially group entities so processors can avoid scanning all 10,000 entities for every player or attacker. Any per-client presentation choice must not create duplicate enemies or duplicate combat.

### 6. Listen-server budget

A listen server also renders the host player's game, so it has less headroom than a dedicated server. Profile host frame time, server simulation time, memory, and outgoing bandwidth separately. Keep the design compatible with a later dedicated-server target, but validate the requested listen-server topology first.

## Implementation milestones

### Milestone 1 — Mass server foundation

- [x] Enable Mass Gameplay and add the initial module dependencies.
- [x] Move horde ownership to a world-scoped subsystem.
- [x] Create 100 server-only Mass entities in a shared archetype.
- [x] Compile in UE 5.9 and verify the server log reports 100 entities.
- [x] Verify listen-server mode (`NetMode=2`) and server population creation.
- [ ] Confirm the remote client joins and does not create a second population.

Acceptance: the host owns one 100-entity Mass population; clients do not spawn authoritative copies.

### Milestone 2 — server simulation and local avoidance

- [x] Add server-authoritative chase steering using Mass fragments.
- [x] Add spatial-hash-based local separation between nearby Mass entities.
- [ ] Convert the prototype logic into scheduled Mass processors/queries.
- [ ] Add health/death state processing and a Mass entity config/trait path.
- [ ] Validate the movement/avoidance behavior before increasing the population.

Acceptance: enemies seek players and maintain personal space without per-enemy Actors or all-pairs avoidance.

### Milestone 3 — visible representation and replication

- [x] Add a single replicated Fast Array bridge for compact enemy position snapshots.
- [x] Render the prototype with instanced capsule meshes and interpolate received snapshots.
- [ ] Replace capsule placeholders with the intended Mass character representation/animation.
- [ ] Move to engine Mass Representation and Mass Replication LOD where appropriate.
- [ ] Configure per-connection relevance/update rates and measure bandwidth with two clients in different locations.

Acceptance: host and clients see the same moving population, without one replicated Actor per enemy. The current all-enemy snapshot is only a 100-entity prototype, not the final 10k replication policy.

### Milestone 4 — scale and gameplay

- Increase to 5,000 and then 10,000 total entities.
- Add target selection, avoidance, combat, and navigation in measured stages.
- Profile host CPU, client CPU/GPU, memory, bandwidth, and packet loss.

Acceptance: 10,000 total enemies remain represented by one shared server-owned population under the agreed test conditions.

## Testing rules

- Initial topology is exactly two players: one listen-server host and one remote client.
- Add more clients only after the two-player baseline is stable.
- Test dedicated server later as a compatibility target, not as a substitute for listen-server profiling.
- Record entity count, active simulation count, replication count per connection, server frame time, client frame time, and network bandwidth for every scale test.

## Security and repository hygiene

The Android File Server security token has appeared in the public repository history and was reintroduced in a later project change. Treat it as compromised: rotate/regenerate it locally, do not commit the replacement, and consider purging the old value from Git history if the repository remains public.

The repository also tracks IDE-specific `.idea` and user settings files. Review those separately and keep machine-local settings out of future commits.

## Technical references

- [Mass Gameplay overview (UE 5.9)](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-mass-gameplay-in-unreal-engine)
- [Mass Entity manager API](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/MassEntity/FMassEntityManager)
- [Mass Entity subsystem API](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/MassEntity/UMassEntitySubsystem)
- [Mass Replication API](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Plugins/MassReplication/UMassReplicatorBase)
