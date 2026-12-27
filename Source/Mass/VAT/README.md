# Actor-based Mass Bone VAT playback

This runtime bridge uses the existing AnimToTexture Bone Data Asset and its baked static mesh and textures.

## Automatic integration

The Mass actor-sync processor attaches MassVATActorComponent to each spawned Actor representation and assigns the project's existing data asset at /Game/Mass/VAT_Test/DA_SKM_Quinn_Simple.

The component reuses the Actor's first StaticMeshComponent and sets it to the Data Asset's baked static mesh. If none exists, it creates one. It binds Bone Position, Bone Rotation, and Bone Weight textures plus frame and bone metadata to each material slot.

## Playback

When Auto Play is enabled in the baked AnimToTexture Data Asset/material, the material evaluates animation using Engine Time and the component does not tick. If Auto Play is disabled, a CPU Frame parameter fallback is used for testing; this is not the recommended 10k-enemy path.

## Material requirement

The baked static mesh must have the AnimToTexture Bone Animation material assigned. C++ binds the textures and metadata but cannot create the shader deformation graph from texture files alone.

The existing ISM/HISM playback helper remains available separately in MassVATPlaybackLibrary.
