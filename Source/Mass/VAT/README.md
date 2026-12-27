# Actor-based Mass Bone VAT playback

This is the runtime playback controller for the existing AnimToTexture Bone VAT Data Asset.

## Existing Mass integration

The Mass actor-sync processor automatically attaches `MassVATActorComponent` to the existing Actor representation and assigns:

`/Game/Mass/VAT_Test/DA_SKM_Quinn_Simple`

It reuses the actor's StaticMeshComponent (or creates one if the preview actor has none), applies the baked static mesh, and binds the Bone Position, Bone Rotation, and Bone Weight textures and metadata to the material layer.

Keep `BP_VAT_Preview` as the High Representation in `DA_Horde_Enemy_Base`. No new spawner or actor is required.

## Multiple animations

Put every animation you want in the same AnimToTexture Data Asset's **Anim Sequences** list, enable each sequence, then bake the Data Asset. The controller reads the animation names from the source Anim Sequences and their baked frame ranges from the generated Animations array.

The component exposes these Blueprint-callable functions:

- `Play VAT Animation` — enter an animation name such as `Idle`, `Walk`, or `Attack`.
- `Play VAT Animation By Index` — select an entry by its Anim Sequences index.
- `Get Available Animations` — returns the enabled animation names.

By default, the component automatically switches between `Idle` and `Walk` by measuring the owning actor's movement. The default names can be changed in the component settings if your Anim Sequence assets use different names.

To trigger an attack, call `Play VAT Animation` with `Attack` and set looping to false. When it finishes, it automatically resumes the last looping animation (Idle or Walk). The component drives the material's Frame parameter itself, so the Data Asset's Auto Play setting is not used for this actor-based controller.

## Material setup

The component uses the generated material asset:

- `/Game/Mass/VertexAnimation/M_MassVAT_Bone`
- `/Game/Mass/VertexAnimation/MI_MassVAT_Bone`

The editor script builds the base material around the existing `ML_BoneAnimation_Mod` layer, creates the material instance, and assigns it to the baked static mesh. At runtime, the component explicitly replaces the preview mesh's ordinary material with this VAT material before creating its dynamic instance. The original `MI_Quinn_01` and `M_Mannequin` assets are not edited.

Run the script once after pulling the branch and opening the project in UE 5.9:

```text
py "C:/Users/Abbs/Documents/Unreal Projects/Mass/Source/Mass/VAT/CreateMassVATMaterial.py"
```

Alternatively, use **Tools > Execute Python Script** and select `Source/Mass/VAT/CreateMassVATMaterial.py`.

The script is safe to run again: it rebuilds only the generated `M_MassVAT_Bone` graph and `MI_MassVAT_Bone` instance, then saves the baked static mesh with the generated instance assigned. It does not modify the original mannequin material.

If the script reports an error, stop there and send the full Output Log error. Do not manually replace materials.

## Important performance note

This controller is for the existing High Representation actor. It updates a material frame on that actor each tick. It is not intended to create or tick one Actor per enemy in the full 10k horde. The separate `MassVATPlaybackLibrary` provides the AnimToTexture per-instance playback-data helpers for an instanced-mesh path.

## Material generator experiment

`CreateMassVATMaterial.py` is an editor-side experiment for creating a base material and instance from `ML_BoneAnimation_Mod`. It has not been verified in the user's UE 5.9 editor. It is not required if the baked static mesh already has a working Bone VAT material assigned.
