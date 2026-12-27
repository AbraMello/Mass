# Mass VAT — AnimToTexture Bone Animation

Isolated C++ playback bridge for the project's existing Unreal Engine AnimToTexture **Bone** bake.

## Source

- `MassVATPlaybackLibrary.h/.cpp`: Blueprint-callable C++ helpers that wrap Epic's AnimToTexture instance playback API.

## Capabilities

- Build `FAnimToTextureAutoPlayData` from a selected animation index in the existing AnimToTexture Data Asset.
- Initialize an ISM/HISM component with AnimToTexture per-instance custom data.
- Batch-update transforms and per-instance animation data.
- Change one instance's animation without rebuilding the component.
- No Blueprint Tick or Dynamic Material Instance per enemy; the AnimToTexture material evaluates bone deformation on the GPU.

## Setup

1. Enable the **AnimToTexture** plugin.
2. Keep the existing Bone-mode Data Asset, baked static mesh, and textures.
3. Assign the plugin's Bone Animation-compatible material to the ISM/HISM component.
4. Call `BuildAutoPlayData` for the desired animation index.
5. Supply one `FAnimToTextureAutoPlayData` for each transform to `InitializeInstances`.
6. Use `SetInstanceAnimation` or `BatchUpdateInstances` when changing playback later.

## Mass integration boundary

These helpers operate on `UInstancedStaticMeshComponent` / HISM instances. They are the playback bridge, not a replacement for Mass Representation's ISM ownership. The Mass representation code must call the batch helper where it owns and builds the instance list. Do not create a second ISM beside Mass's representation component and expect Mass to render it.

The AnimToTexture module dependency is added to `Mass.Build.cs`. Compilation requires the AnimToTexture plugin to be enabled.
