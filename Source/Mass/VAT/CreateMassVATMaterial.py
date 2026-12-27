# Run once in UE 5.9 with the project open:
#   py "C:/path/to/Mass/Source/Mass/VAT/CreateMassVATMaterial.py"
#
# Creates a base material using the project's Bone VAT material layer,
# creates a material instance, and assigns it to the baked VAT static mesh.

import unreal

LAYER_PATH = "/Game/Mass/VertexAnimation/ML_BoneAnimation_Mod"
DATA_ASSET_PATH = "/Game/Mass/VAT_Test/DA_SKM_Quinn_Simple"
MATERIAL_PATH = "/Game/Mass/VertexAnimation/M_MassVAT_Bone"
INSTANCE_PATH = "/Game/Mass/VertexAnimation/MI_MassVAT_Bone"

def fail(message):
    unreal.log_error("[Mass VAT Material] " + message)
    raise RuntimeError(message)

layer = unreal.EditorAssetLibrary.load_asset(LAYER_PATH)
if not layer:
    fail("Could not load " + LAYER_PATH)

data_asset = unreal.EditorAssetLibrary.load_asset(DATA_ASSET_PATH)
if not data_asset:
    fail("Could not load " + DATA_ASSET_PATH)

static_mesh = data_asset.get_editor_property("static_mesh")
if not static_mesh:
    fail("The VAT Data Asset has no baked Static Mesh assigned.")

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()

material = unreal.EditorAssetLibrary.load_asset(MATERIAL_PATH)
if not material:
    factory = unreal.MaterialFactoryNew()
    material = asset_tools.create_asset("M_MassVAT_Bone",
                                        "/Game/Mass/VertexAnimation",
                                        unreal.Material,
                                        factory)
if not material:
    fail("Could not create base Material.")

# Rebuild this generated material graph deterministically.
unreal.MaterialEditingLibrary.delete_all_material_expressions(material)
material.set_editor_property("use_material_attributes", True)

layer_stack = unreal.MaterialLayersFunctions()
layer_stack.set_editor_property("layers", [layer])
layer_stack.set_editor_property("blends", [])

# In UE 5.9, layer_states belongs to the nested
# MaterialLayersFunctionsEditorOnlyData struct, not the runtime data.
editor_only = unreal.MaterialLayersFunctionsEditorOnlyData()
# UE 5.9 validates these editor-only arrays against the runtime Layers array.
# Keep exactly one entry in each array for the single Bone VAT layer.
editor_only.set_editor_property("layer_names", [unreal.Text("BoneAnimation_Mod")])
editor_only.set_editor_property("layer_states", [True])
editor_only.set_editor_property("layer_guids", [unreal.GuidLibrary.new_guid()])
editor_only.set_editor_property(
    "layer_link_states",
    [unreal.MaterialLayerLinkState.LINKED_TO_PARENT])
editor_only.set_editor_property("restrict_to_blend_relatives", [False])
editor_only.set_editor_property("restrict_to_layer_relatives", [False])
layer_stack.set_editor_property("editor_only", editor_only)

layers_expr = unreal.MaterialEditingLibrary.create_material_expression(
    material, unreal.MaterialExpressionMaterialAttributeLayers, -400, 0)
if not layers_expr:
    fail("Could not create Material Attribute Layers expression.")

layers_expr.set_editor_property("default_layers", layer_stack)

if not unreal.MaterialEditingLibrary.connect_material_property(
        layers_expr, "", unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES):
    fail("Could not connect the Bone VAT layer stack to Material Attributes output.")

unreal.MaterialEditingLibrary.recompile_material(material)
unreal.EditorAssetLibrary.save_loaded_asset(material)

instance = unreal.EditorAssetLibrary.load_asset(INSTANCE_PATH)
if not instance:
    factory = unreal.MaterialInstanceConstantFactoryNew()
    instance = asset_tools.create_asset("MI_MassVAT_Bone",
                                        "/Game/Mass/VertexAnimation",
                                        unreal.MaterialInstanceConstant,
                                        factory)
if not instance:
    fail("Could not create material instance.")

instance.set_editor_property("parent", material)
unreal.MaterialEditingLibrary.update_material_instance(instance)
unreal.EditorAssetLibrary.save_loaded_asset(instance)

# Apply the generated VAT material to every slot on the baked static mesh.
material_count = len(static_mesh.get_editor_property("static_materials"))
if material_count <= 0:
    fail("The baked static mesh has no material slots to assign.")

for slot_index in range(material_count):
    static_mesh.set_material(slot_index, instance)

unreal.EditorAssetLibrary.save_loaded_asset(static_mesh)

unreal.log_warning("[Mass VAT Material] Created and assigned " + INSTANCE_PATH)
unreal.log_warning("[Mass VAT Material] Base Material: " + MATERIAL_PATH)
unreal.log_warning("[Mass VAT Material] Layer: " + LAYER_PATH)
unreal.log_warning("[Mass VAT Material] Baked mesh: " + static_mesh.get_path_name())
unreal.log_warning("[Mass VAT Material] The Mass VAT component now explicitly uses this material at runtime.")
unreal.log_warning("[Mass VAT Material] Original MI_Quinn_01 and M_Mannequin were not modified.")
