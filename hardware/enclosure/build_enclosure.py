"""Build Waveshare ESP32-S3-Touch-AMOLED-1.43C watch cradle enclosure (.blend, .stl, Cycles renders).

Run headless with Blender 4.5:
  blender --background --python hardware/enclosure/build_enclosure.py
"""
import math
from pathlib import Path
import bpy
import bmesh

MM = 0.001
OUT_DIR = Path(__file__).resolve().parent

# Official Waveshare 1.43C mechanical dimensions (mm)
MOD_OD = 50.20
MOD_H = 14.50
GLASS_OD = 48.00
AA_OD = 36.55

# 3D-printable watch cradle dimensions (mm)
CAVITY_ID = 50.60
CRADLE_OD = 54.60
BASE_H = 1.50
CRADLE_H = 15.80
LIP_ID = 48.20
LUG_GAP = 22.20
LUG_ARM_W = 3.20
LUG_EXTEND = 8.20
PIN_HOLE_D = 1.85
PIN_Y = 32.00
PIN_Z = 6.20


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def get_or_create_collection(name, parent=None):
    if name in bpy.data.collections:
        return bpy.data.collections[name]
    col = bpy.data.collections.new(name)
    (parent or bpy.context.scene.collection).children.link(col)
    return col


def link_only(obj, col):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    col.objects.link(obj)


def make_mat(name, base_color, metallic=0.0, roughness=0.4, emission=None, emission_strength=0.0):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*base_color, 1.0)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    if emission is not None and "Emission Color" in bsdf.inputs:
        bsdf.inputs["Emission Color"].default_value = (*emission, 1.0)
        bsdf.inputs["Emission Strength"].default_value = emission_strength
    return mat


def make_watchface_mat():
    mat = bpy.data.materials.new(name="AMOLED_WatchFace")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()

    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Base Color"].default_value = (0.01, 0.012, 0.018, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.06
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    # Procedural RiOS circular AI ring + subtle tick glow
    tex_coord = nt.nodes.new("ShaderNodeTexCoord")
    mapping = nt.nodes.new("ShaderNodeMapping")
    mapping.inputs["Location"].default_value = (-0.5, -0.5, 0.0)
    nt.links.new(tex_coord.outputs["Generated"], mapping.inputs["Vector"])

    vec_len = nt.nodes.new("ShaderNodeVectorMath")
    vec_len.operation = "LENGTH"
    nt.links.new(mapping.outputs["Vector"], vec_len.inputs[0])

    # Outer cyan/indigo Smart Island arc ring around r ~ 0.44..0.47
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    elems = ramp.color_ramp.elements
    elems[0].position = 0.41
    elems[0].color = (0.015, 0.02, 0.035, 1.0)
    elems[1].position = 0.445
    elems[1].color = (0.14, 0.68, 1.0, 1.0)
    e2 = ramp.color_ramp.elements.new(0.465)
    e2.color = (0.25, 0.85, 1.0, 1.0)
    e3 = ramp.color_ramp.elements.new(0.485)
    e3.color = (0.01, 0.012, 0.02, 1.0)
    nt.links.new(vec_len.outputs["Value"], ramp.inputs["Fac"])

    nt.links.new(ramp.outputs["Color"], bsdf.inputs["Emission Color"])
    bsdf.inputs["Emission Strength"].default_value = 3.2
    return mat


def add_cylinder(name, radius_mm, height_mm, z_bottom_mm, col, segs=128, x_mm=0.0, y_mm=0.0):
    bpy.ops.mesh.primitive_cylinder_add(
        vertices=segs,
        radius=radius_mm * MM,
        depth=height_mm * MM,
        location=(x_mm * MM, y_mm * MM, (z_bottom_mm + height_mm * 0.5) * MM),
    )
    obj = bpy.context.active_object
    obj.name = name
    link_only(obj, col)
    return obj


def add_box(name, sx_mm, sy_mm, sz_mm, cx_mm, cy_mm, cz_mm, col):
    bpy.ops.mesh.primitive_cube_add(
        size=1.0,
        location=(cx_mm * MM, cy_mm * MM, cz_mm * MM),
    )
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = (sx_mm * MM, sy_mm * MM, sz_mm * MM)
    bpy.ops.object.transform_apply(scale=True)
    link_only(obj, col)
    return obj


def bool_op(target, tool, op="DIFFERENCE"):
    mod = target.modifiers.new(name=f"bool_{tool.name}", type="BOOLEAN")
    mod.operation = op
    mod.solver = "EXACT"
    mod.object = tool
    bpy.context.view_layer.objects.active = target
    bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.data.objects.remove(tool, do_unlink=True)


def build_cradle(col, mat):
    tmp = get_or_create_collection("_TempBool")

    # Main outer body
    cradle = add_cylinder("RiOS_WS143C_WatchCradle", CRADLE_OD * 0.5, CRADLE_H, 0.0, col, segs=128)

    # Add 4 watch lugs (12 & 6 o'clock, 22.2 mm inner gap)
    arm_x = (LUG_GAP * 0.5) + (LUG_ARM_W * 0.5)
    for sy_sign, tag in ((1.0, "Top"), (-1.0, "Bot")):
        for sx_sign, side in ((1.0, "R"), (-1.0, "L")):
            arm = add_box(
                f"Lug_{tag}_{side}",
                LUG_ARM_W,
                LUG_EXTEND + 3.0,
                10.0,
                sx_sign * arm_x,
                sy_sign * (CRADLE_OD * 0.5 + LUG_EXTEND * 0.5 - 1.5),
                5.8,
                tmp,
            )
            bool_op(cradle, arm, "UNION")

    # Carve inner module cavity + top retention lip
    cavity = add_cylinder("Cavity", CAVITY_ID * 0.5, CRADLE_H - BASE_H - 1.1, BASE_H, tmp, segs=128)
    bool_op(cradle, cavity, "DIFFERENCE")

    top_open = add_cylinder("TopOpen", LIP_ID * 0.5, 3.0, CRADLE_H - 1.5, tmp, segs=128)
    bool_op(cradle, top_open, "DIFFERENCE")

    # Rear inspection / screw / thermal window
    rear_hole = add_cylinder("RearHole", 19.0, BASE_H + 1.0, -0.5, tmp, segs=96)
    bool_op(cradle, rear_hole, "DIFFERENCE")

    # Side +X: button & dual-mic cutout slot (BOOT + PWR + MIC1/MIC2)
    btn_slot = add_box("BtnSlot", 8.0, 28.0, 8.2, CRADLE_OD * 0.5 - 1.0, 0.0, BASE_H + 7.5, tmp)
    bool_op(cradle, btn_slot, "DIFFERENCE")

    # Side -X: USB-C plug clearance + speaker acoustic vent
    usbc_slot = add_box("UsbCSlot", 8.0, 14.0, 7.2, -(CRADLE_OD * 0.5 - 1.0), 0.0, BASE_H + 6.5, tmp)
    bool_op(cradle, usbc_slot, "DIFFERENCE")
    spk_slot = add_box("SpkVent", 8.0, 7.0, 3.0, -(CRADLE_OD * 0.5 - 1.0), 11.5, BASE_H + 4.0, tmp)
    bool_op(cradle, spk_slot, "DIFFERENCE")

    # Spring-bar pin holes (22 mm strap)
    for sy_sign, tag in ((1.0, "Top"), (-1.0, "Bot")):
        bpy.ops.mesh.primitive_cylinder_add(
            vertices=32,
            radius=(PIN_HOLE_D * 0.5) * MM,
            depth=32.0 * MM,
            location=(0.0, sy_sign * PIN_Y * MM, PIN_Z * MM),
            rotation=(0.0, math.radians(90.0), 0.0),
        )
        pin_hole = bpy.context.active_object
        pin_hole.name = f"PinHole_{tag}"
        link_only(pin_hole, tmp)
        bool_op(cradle, pin_hole, "DIFFERENCE")

    # Subtle chamfer/bevel on edges for 3D-printed/machined finish
    bev = cradle.modifiers.new(name="Bevel", type="BEVEL")
    bev.width = 0.45 * MM
    bev.segments = 2
    bev.limit_method = "ANGLE"
    bev.angle_limit = math.radians(32.0)
    bpy.context.view_layer.objects.active = cradle
    bpy.ops.object.modifier_apply(modifier=bev.name)

    cradle.data.materials.append(mat)
    bpy.data.collections.remove(tmp)
    return cradle


def build_reference_module(col, z_offset_mm=0.0):
    mat_body = make_mat("WS143C_Aluminum", (0.09, 0.095, 0.105), metallic=0.82, roughness=0.28)
    mat_glass = make_mat("WS143C_Glass", (0.015, 0.015, 0.02), metallic=0.0, roughness=0.05)
    mat_face = make_watchface_mat()
    mat_metal = make_mat("WS143C_ButtonMetal", (0.55, 0.58, 0.62), metallic=0.92, roughness=0.22)
    mat_strap = make_mat("Strap_Silicone", (0.055, 0.058, 0.065), metallic=0.0, roughness=0.72)

    z0 = BASE_H + z_offset_mm
    body = add_cylinder("WS143C_Housing", MOD_OD * 0.5, MOD_H - 0.8, z0, col, segs=128)
    body.data.materials.append(mat_body)

    bezel = add_cylinder("WS143C_GlassBezel", GLASS_OD * 0.5, 1.0, z0 + MOD_H - 1.0, col, segs=128)
    bezel.data.materials.append(mat_glass)

    screen = add_cylinder("WS143C_AMOLED_AA", AA_OD * 0.5, 0.25, z0 + MOD_H - 0.18, col, segs=128)
    screen.data.materials.append(mat_face)

    # Side buttons (BOOT & PWR) on +X
    for by, tag in ((5.5, "BOOT"), (-5.5, "PWR")):
        btn = add_box(f"WS143C_{tag}", 1.8, 6.0, 2.6, MOD_OD * 0.5 + 0.3, by, z0 + 7.2, col)
        btn.data.materials.append(mat_metal)

    # USB-C port on -X
    usbc = add_box("WS143C_USBC", 1.5, 8.8, 3.0, -MOD_OD * 0.5 + 0.1, 0.0, z0 + 6.5, col)
    usbc.data.materials.append(mat_metal)

    # 22mm Watch straps (visual context; kept at z_offset=0 on cradle lugs)
    for sy_sign, tag in ((1.0, "Top"), (-1.0, "Bot")):
        strap = add_box(
            f"WatchStrap_{tag}",
            21.6,
            24.0,
            2.8,
            0.0,
            sy_sign * (PIN_Y + 11.5),
            PIN_Z - 1.6,
            col,
        )
        strap.rotation_euler = (math.radians(sy_sign * 14.0), 0.0, 0.0)
        strap.data.materials.append(mat_strap)


def setup_studio(backdrop_col):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 64
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1280
    scene.render.resolution_y = 960
    scene.render.image_settings.file_format = "PNG"
    scene.view_settings.view_transform = "AgX"

    world = bpy.data.worlds.new("StudioWorld")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    bg.inputs["Color"].default_value = (0.12, 0.13, 0.15, 1.0)
    bg.inputs["Strength"].default_value = 0.45

    # Matte floor plane
    bpy.ops.mesh.primitive_plane_add(size=1.2, location=(0.0, 0.0, -0.0005))
    floor = bpy.context.active_object
    floor.name = "StudioFloor"
    link_only(floor, backdrop_col)
    floor.data.materials.append(make_mat("StudioFloorMat", (0.22, 0.23, 0.25), roughness=0.82))

    def add_area(name, loc_mm, rot_deg, energy, size_mm, color=(1.0, 1.0, 1.0)):
        ld = bpy.data.lights.new(name=name, type="AREA")
        ld.energy = energy
        ld.size = size_mm * MM
        ld.color = color
        lo = bpy.data.objects.new(name, ld)
        lo.location = tuple(v * MM for v in loc_mm)
        lo.rotation_euler = tuple(math.radians(a) for a in rot_deg)
        link_only(lo, backdrop_col)

    add_area("KeyLight", (110, -100, 150), (40, 20, 42), 4.5, 140, (1.0, 0.98, 0.95))
    add_area("FillLight", (-130, -70, 95), (50, -30, -55), 2.0, 160, (0.85, 0.92, 1.0))
    add_area("RimLight", (0, 130, 120), (-55, 0, 180), 3.5, 120, (0.9, 0.96, 1.0))

    cam_data = bpy.data.cameras.new("StudioCam")
    cam_data.lens = 58.0
    cam_data.clip_start = 0.001
    cam_data.clip_end = 10.0
    cam_obj = bpy.data.objects.new("StudioCam", cam_data)
    link_only(cam_obj, backdrop_col)
    scene.camera = cam_obj
    return cam_obj


def aim_camera(cam, eye_mm, target_mm):
    cam.location = tuple(v * MM for v in eye_mm)
    from mathutils import Vector
    direction = Vector(tuple(v * MM for v in target_mm)) - cam.location
    cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()


def main():
    clear_scene()
    cradle_col = get_or_create_collection("WatchCradle")
    ref_col = get_or_create_collection("ReferenceModule")
    studio_col = get_or_create_collection("Studio")

    mat_cradle = make_mat("PA12_Nylon_Black", (0.065, 0.068, 0.075), metallic=0.0, roughness=0.58)
    cradle = build_cradle(cradle_col, mat_cradle)

    # Export clean 3D-printable STL (in millimeters)
    bpy.ops.object.select_all(action="DESELECT")
    cradle.select_set(True)
    bpy.context.view_layer.objects.active = cradle
    stl_path = OUT_DIR / "rios-ws143c-watch-cradle.stl"
    bpy.ops.wm.stl_export(filepath=str(stl_path), export_selected_objects=True, global_scale=1000.0)

    # Build assembled reference module & studio
    build_reference_module(ref_col, z_offset_mm=0.0)
    cam = setup_studio(studio_col)

    # Save .blend
    blend_path = OUT_DIR / "rios-ws143c-watch-case.blend"
    bpy.ops.wm.save_as_mainfile(filepath=str(blend_path))

    # Render 1: Hero 3/4 view
    aim_camera(cam, (95, -120, 105), (0, 0, 8))
    bpy.context.scene.render.filepath = str(OUT_DIR / "render-hero.png")
    bpy.ops.render.render(write_still=True)

    # Render 2: Side / port profile
    aim_camera(cam, (-135, -45, 42), (0, 0, 8))
    bpy.context.scene.render.filepath = str(OUT_DIR / "render-side-profile.png")
    bpy.ops.render.render(write_still=True)

    # Render 3: Exploded assembly view (lift module +22 mm)
    for obj in ref_col.objects:
        if not obj.name.startswith("WatchStrap_"):
            obj.location.z += 22.0 * MM
    aim_camera(cam, (105, -130, 95), (0, 0, 18))
    bpy.context.scene.render.filepath = str(OUT_DIR / "render-exploded.png")
    bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    main()
