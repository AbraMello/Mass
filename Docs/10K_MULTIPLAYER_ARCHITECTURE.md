# 10,000-Enemy Shared-World Multiplayer Architecture

## Locked project target

- Unreal Engine: 5.9
- Population: 10,000 enemies total in one shared world (not 10,000 per player).
- Initial network model: listen server (host plus remote clients).
- Authority: the host/server owns enemy spawning, simulation, combat outcomes, and persistent enemy state.
- Clients: render a locally represented view of the same authoritative population.

## Current repository baseline

- The project currently starts from the Third Person template.
- The C++ module is named `Mass`.
- `UMassHordeSubsystem` is currently an empty `UGameInstanceSubsystem`.
- `Mass.Build.cs` currently has no Mass framework module dependencies.
- The project descriptor does not explicitly enable Mass plugins.
- There is no implemented horde simulation or Mass replication pipeline yet.

This is a clean foundation, but it is not yet a multiplayer Mass implementation.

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

### Milestone 1 — project and network baseline

- Verify the installed UE 5.9 Mass plugin set and exact module dependencies before editing project configuration.
- Enable only the required runtime plugins/modules.
- Replace the empty game-instance-level horde placeholder with the correct world-scoped Mass integration when implementation begins.
- Establish a two-player listen-server test: host plus one client.
- Add a small server-only Mass spawn test and prove both players observe the same entity population.

Acceptance: the host and client report the same server-created population; clients cannot create authoritative enemies.

### Milestone 2 — server simulation

- Add a Mass entity config/trait set and server-side spawn path.
- Add simple deterministic-at-the-server movement and health/death state.
- Test 100, then 1,000 entities before increasing the count.

Acceptance: no per-enemy replicated Actor movement; authoritative state changes are consistent on both machines.

### Milestone 3 — relevance and replication

- Validate the UE 5.9 Mass replication implementation and its custom data path.
- Configure per-client relevance/LOD and update frequency.
- Measure bandwidth with two clients in different locations.

Acceptance: each client receives the appropriate subset/detail for its own viewpoint without changing the shared authoritative population.

### Milestone 4 — scale and gameplay

- Increase to 5,000 and then 10,000 total entities.
- Add crowd movement, target selection, avoidance, and combat in measured stages.
- Profile host CPU, client CPU/GPU, memory, bandwidth, and packet loss.

Acceptance: 10,000 total enemies remain represented by one shared server-owned population under the agreed test conditions.

## Testing rules

- Initial topology is exactly two players: one listen-server host and one remote client.
- Add more clients only after the two-player baseline is stable.
- Test dedicated server later as a compatibility target, not as a substitute for listen-server profiling.
- Record entity count, active simulation count, replication count per connection, server frame time, client frame time, and network bandwidth for every scale test.

## Security and repository hygiene

The current public repository's `Config/DefaultEngine.ini` contains an Android File Server security token. Treat that token as exposed: regenerate it in the editor and remove the old value from the public repository/history as appropriate. Do not copy the token into documentation or source control.

The repository also tracks IDE-specific `.idea` and user settings files. Review those separately and keep machine-local settings out of future commits.

## Technical references

- [Mass Gameplay overview (UE 5.9)](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-mass-gameplay-in-unreal-engine)
- [Networking overview (UE 5.9)](https://dev.epicgames.com/documentation/en-us/unreal-engine/networking-overview-for-unreal-engine)
