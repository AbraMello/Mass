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

## Generate the project's Bone VAT master material

The project now includes `CreateMassVATMaterial.py`. It creates:

- `/Game/Mass/VertexAnimation/M_MassVAT_Bone` — base material with a Material Attribute Layers stack using `ML_BoneAnimation_Mod`.
- `/Game/Mass/VertexAnimation/MI_MassVAT_Bone` — material instance of that base material.
- Assigns that material instance to every material slot on the baked static mesh referenced by `DA_SKM_Quinn_Simple`.

After pulling the branch, restart the editor so the editor-only Python plugin is enabled. In Unreal, use **Tools > Execute Python Script** and select `Source/Mass/VAT/CreateMassVATMaterial.py` from the project folder. Check the Output Log for `[Mass VAT Material]` messages and any material compile errors.

This generator creates the material assets inside the running UE editor; it does not create binary `.uasset` files on GitHub. The script has not yet been executed in the user's UE 5.9 editor, so the resulting material still needs an editor-side compile/test.
