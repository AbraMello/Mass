# 10,000-Enemy Shared-World Multiplayer Architecture

## Locked project target

- Unreal Engine: 5.9
- Population target: 10,000 enemies total in one shared world, not 10,000 per player.
- Initial network model: listen server (host plus one remote client).
- Authority: the host/server owns spawning, movement, health, combat outcomes, and persistent enemy state.
- Clients render a local representation of the same authoritative population.

## Current branch implementation

The `architecture/10k-listen-server` branch currently contains:

- Mass Gameplay enabled in `Mass.uproject`, with Mass Entity, Common, LOD, Spawner, Representation, and Replication module dependencies.
- `UMassHordeSubsystem` owns one server-side population of 100 Mass entities.
- Each entity has the native `FTransformFragment` and a project `FMassHordeFragment` containing ID, health, velocity, and facing direction.
- The population waits for a player-controlled Pawn before spawning, so it is not permanently placed at world origin if possession happens after world begin play.
- Server movement runs at a fixed 20 Hz. Each enemy seeks the nearest player at up to 520 cm/s and stops its forward chase inside 180 cm.
- A 2D spatial hash finds nearby entities for local separation. Separation radius is 250 cm. Movement uses capsule sweeps against static and dynamic world geometry, slides along simple wall contacts, and traces static ground beneath each step to follow walkable slopes and avoid stepping off ledges.
- One replicated bridge Actor carries a Fast Array of quantized locations and facing directions at 10 Hz. It does not replicate Actor movement.
- The bridge creates local, non-replicated Manny skeletal mesh components and plays the included unarmed jog animation. The same authoritative Mass population is therefore visible as animated characters on the listen host and connected clients.
- Dedicated servers skip creating render-only skeletal mesh components.
- The remote clients do not create a second authoritative Mass population.

## Important scope boundary

This is the first complete *visible 100-enemy gameplay milestone*, not a finished 10,000-enemy implementation. The 100 local skeletal mesh components are deliberately a visual proof so the characters can be seen and their movement/avoidance can be judged. They are not the final high-count representation strategy.

Movement and separation still execute from the world subsystem over Mass fragments rather than from scheduled `UMassProcessor` queries. The visual bridge currently sends every prototype enemy to every connection. The next scaling stage must replace those prototype choices with scheduled Mass processors, Mass Representation/Replication LOD, per-connection relevance, and measured update budgets before raising the population substantially.

## Architecture requirements

### 1. One authoritative population

Create and mutate enemies on the server only. Clients must never independently decide authoritative enemy health, damage, death, target selection, or spawn/despawn state. Host and remote clients observe the same population.

### 2. Mass entities, not replicated enemy Actors

The population and gameplay state live in Mass entities. The visual bridge is a single replicated Actor for the entire population; individual Manny visuals are local render components and are not network Actors.

### 3. Per-connection relevance and update rates

Evaluate enemy relevance separately for each connected player. Near enemies may need detailed gameplay and presentation, while distant enemies should use cheaper representations and lower update rates. Visual LOD, simulation LOD, and replication LOD are separate concerns and must be measured independently.

### 4. Replicate state changes and sparse movement snapshots

The current bridge sends quantized position/facing snapshots at 10 Hz and clients interpolate locally. It is suitable for the 100-enemy visual milestone, not a bandwidth claim for 10,000 enemies. The scaled version must use Mass replication/relevance facilities and validate bandwidth under the two-player listen-server topology.

### 5. Shared-world combat and targeting

The server owns target assignment, damage, attack cooldowns, and death. Spatial grouping must prevent all-enemy scans for every attacker. Any client presentation choice must not create duplicate enemies or duplicate combat.

### 6. Listen-server budget

A listen server also renders the host player's game. Profile host frame time, simulation time, memory, and outgoing bandwidth separately. Keep dedicated-server compatibility, but do not use it as a substitute for listen-server profiling.

## Milestones

### Milestone 1 — Mass server foundation

- [x] Enable Mass Gameplay and module dependencies.
- [x] Create one server-owned Mass population.
- [x] Wait for a player Pawn before initial population creation.
- [x] Verify the earlier 100-entity server-spawn build and listen-server mode.
- [ ] Verify a remote client sees the same population.

### Milestone 2 — visible pursuit and avoidance

- [x] Server-authoritative nearest-player pursuit (up to 520 cm/s).
- [x] Spatial-hash local separation between Mass entities.
- [x] Capsule-based world collision, wall sliding, and static-ground slope following for the prototype movement.
- [x] Fixed 20 Hz movement step and 10 Hz visual snapshots.
- [x] Animated Manny skeletal visuals on host and clients, with no per-enemy replicated Actors.
- [ ] Convert steering to scheduled Mass processors/queries.
- [ ] Validate the new visual/movement implementation in UE 5.9.

### Milestone 3 — scalable representation and replication

- [ ] Replace the 100 local skeletal component proof with Mass Representation and an appropriate animation/representation LOD path.
- [ ] Adopt Mass Replication LOD and per-connection relevance/update rates.
- [ ] Measure bandwidth with the host and one remote client at different locations.
- [ ] Verify late-joining clients receive the current population state.
- [ ] Increase population only after the 100-enemy behavior is validated.

### Milestone 4 — gameplay and scale

- [ ] Add server-authoritative attack selection, cooldowns, damage, and death.
- [ ] Add obstacle/navigation handling without expensive per-enemy traces.
- [ ] Increase to 1,000, then 5,000, then 10,000 total entities.
- [ ] Profile server CPU, client CPU/GPU, memory, bandwidth, and packet loss at each scale.

## Testing rules

- Initial topology is exactly two players: one listen-server host and one remote client.
- Add more clients only after the two-player baseline is stable.
- Record entity count, active simulation count, representation count per connection, server frame time, client frame time, and bandwidth for every scale test.

## Security and repository hygiene

The Android File Server security token appeared in public repository history. Treat it as compromised: rotate it locally, do not commit the replacement, and consider purging the old value from Git history if the repository remains public. Keep machine-local IDE settings out of future commits.

## Technical references

- [Mass Gameplay overview (UE 5.9)](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-mass-gameplay-in-unreal-engine)
- [Mass Entity manager API](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/MassEntity/FMassEntityManager)
- [Mass Entity subsystem API](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/MassEntity/UMassEntitySubsystem)
- [Mass Replication API](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Plugins/MassReplication/UMassReplicatorBase)
