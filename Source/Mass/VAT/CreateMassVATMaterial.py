# Run in UE 5.9 with the AnimToTexture plugin enabled and plugin content visible.
# Creates a project-local copy of Epic's sample Bone Animation material and an instance.
# The original plugin assets and the project's original mannequin materials are untouched.

import unreal

PLUGIN_LAYER_PATH = "/AnimToTexture/Materials/ML_BoneAnimation"
PLUGIN_SAMPLE_MATERIAL_PATH = "/AnimToTexture/Characters/Mannequin/Materials/BoneAnimation/M_Body_BoneAnimation"
DATA_ASSET_PATH = "/Game/Mass/VAT_Test/DA_SKM_Quinn_Simple"
MATERIAL_FOLDER = "/Game/Mass/VertexAnimation"
MATERIAL_NAME = "M_MassVAT_Bone"
INSTANCE_NAME = "MI_MassVAT_Bone"

def fail(message):
    unreal.log_error("[Mass VAT Material] " + message)
    raise RuntimeError(message)

layer = unreal.EditorAssetLibrary.load_asset(PLUGIN_LAYER_PATH)
if not layer:
    fail("Epic's ML_BoneAnimation was not found at " + PLUGIN_LAYER_PATH +
         ". Confirm AnimToTexture is enabled and restart the editor.")

sample_material = unreal.EditorAssetLibrary.load_asset(PLUGIN_SAMPLE_MATERIAL_PATH)
if not sample_material:
    fail("Epic's sample parent material was not found at " + PLUGIN_SAMPLE_MATERIAL_PATH +
         ". Confirm plugin content is enabled in the Content Browser.")

data_asset = unreal.EditorAssetLibrary.load_asset(DATA_ASSET_PATH)
if not data_asset:
    fail("Could not load VAT Data Asset: " + DATA_ASSET_PATH)

static_mesh = data_asset.get_editor_property("static_mesh")
if not static_mesh:
    fail("The VAT Data Asset has no baked Static Mesh assigned.")

# Duplicate Epic's complete sample material graph. This keeps its surface shading,
# material-attribute setup, normal handling and layer stack instead of building
# an empty material which can render black.
material_path = MATERIAL_FOLDER + "/" + MATERIAL_NAME
material = unreal.EditorAssetLibrary.load_asset(material_path)

if not material:
    material = unreal.EditorAssetLibrary.duplicate_asset(
        PLUGIN_SAMPLE_MATERIAL_PATH, MATERIAL_FOLDER, MATERIAL_NAME)

if not material:
    fail("Could not duplicate Epic's sample Bone Animation parent material.")

# Ensure the duplicated sample uses the plugin's standard layer asset.
# Do not rebuild or replace the sample's graph.
unreal.EditorAssetLibrary.save_loaded_asset(material)

instance_path = MATERIAL_FOLDER + "/" + INSTANCE_NAME
instance = unreal.EditorAssetLibrary.load_asset(instance_path)
if not instance:
    factory = unreal.MaterialInstanceConstantFactoryNew()
    instance = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        INSTANCE_NAME, MATERIAL_FOLDER, unreal.MaterialInstanceConstant, factory)

if not instance:
    fail("Could not create project-local VAT material instance.")

instance.set_editor_property("parent", material)
unreal.MaterialEditingLibrary.update_material_instance(instance)
unreal.EditorAssetLibrary.save_loaded_asset(instance)

# Assign the local VAT material to all baked mesh material slots.
slot_count = len(static_mesh.get_editor_property("static_materials"))
if slot_count == 0:
    fail("The baked Static Mesh has no material slots.")

for slot_index in range(slot_count):
    static_mesh.set_material(slot_index, instance)

unreal.EditorAssetLibrary.save_loaded_asset(static_mesh)

unreal.log_warning("[Mass VAT Material] Epic ML_BoneAnimation: " + PLUGIN_LAYER_PATH)
unreal.log_warning("[Mass VAT Material] Duplicated Epic sample material to: " + material.get_path_name())
unreal.log_warning("[Mass VAT Material] Created project instance: " + instance.get_path_name())
unreal.log_warning("[Mass VAT Material] Assigned instance to baked mesh: " + static_mesh.get_path_name())
unreal.log_warning("[Mass VAT Material] Original MI_Quinn_01, M_Mannequin and plugin assets were not modified.")
