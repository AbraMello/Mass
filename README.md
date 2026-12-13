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

## Current status

- Mass Gameplay plugin enabled in the project descriptor.
- Mass core and gameplay modules added to the game module dependencies.
- Mass entity spawning, simulation, and custom replication code are the next implementation steps.
- The project has not yet been validated by compiling in the developer's local Unreal Engine 5.9 installation.

## Security

If this repository was public while an Android File Server security token was present in `Config/DefaultEngine.ini`, treat that token as exposed and generate a new one locally. Do not commit the replacement token.
