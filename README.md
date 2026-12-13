# Mass

Unreal Engine 5.9 project targeting a shared-world crowd of **10,000 total enemies** in a listen-server multiplayer session.

## Current development branch

`architecture/10k-listen-server`

See [the architecture and implementation plan](Docs/10K_MULTIPLAYER_ARCHITECTURE.md).

## First test target

Use exactly two players initially:

1. One listen-server host.
2. One remote client.

The host owns the one shared enemy population. Clients must not spawn independent authoritative copies.

## Implemented foundation

- Mass Gameplay plugin enabled in the project descriptor.
- Mass core and gameplay module dependencies added to the game module.
- The horde manager is now a `UWorldSubsystem`, matching the lifetime of a game world.
- At world begin play, the authoritative world creates 100 Mass entities in one shared archetype.
- Each test entity has a Mass transform and a small horde data fragment (ID and health).
- Remote clients do not create their own test population.
- No per-enemy Actors are spawned by this test.

## Not implemented yet

- Client-side representation of the Mass entities.
- Mass replication/custom replicator and per-connection replication LOD.
- Enemy movement, AI, combat, and navigation.
- The 10,000-entity scale test.

The code has not yet been compiled or run in the developer's local Unreal Engine 5.9 installation. Compile and validate this 100-entity server-only milestone before continuing.

## Security

The previously committed Android File Server security token was removed from the current `Config/DefaultEngine.ini`. Since it existed in public Git history, generate a new token locally and consider the old token compromised. Do not commit the replacement token.
