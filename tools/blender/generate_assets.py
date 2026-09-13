#!/usr/bin/env python3
"""Generate the Nations Revenge primitive art as glTF binaries.

Usage (headless, no GUI needed):

    blender -b -P tools/blender/generate_assets.py -- [--out DIR]

The default output directory is <repo>/Data/Source.

------------------------------------------------------------------------------
AXIS CONVENTION (this is the contract with the game)
------------------------------------------------------------------------------
The engine (rbfx) is left handed, Y up, 1 unit = 1 metre, +Z forward, +X right.
Blender is right handed and Z up. Two conversions have to happen, and this
script relies on exactly one of them being done here:

  1. Blender Z-up -> glTF Y-up. DONE BY THE EXPORTER. glTF is Y-up by
     definition, so the exporter swizzles Blender (x, y, z) to glTF
     (x, z, -y). The script therefore builds everything the Blender way
     (Z = up, the model's front facing -Y, which is the direction Blender's
     front view looks from) and lets the exporter do the swizzle.
     evidence: a point at Blender y = -1 (one metre in front of the origin)
     lands at glTF z = +1, i.e. in front of the model in engine space.

  2. glTF right handed -> engine left handed. DONE BY THE IMPORTER.
     GLTFImporter applies an X mirror to the whole scene unless the source
     geometry is itself mostly mirrored (see ConvertToLeftHandedCoordinates
     in GLTFImporter.cpp). With the default settings (mirrorX_ = false) a
     non-mirrored asset comes out as (x, y, z) -> (-x, y, z), which turns
     glTF's "-X is right" into the engine's "+X is right" and leaves +Y up
     and +Z forward untouched.

So: build Z-up / front = -Y in Blender, export with the default Y-up export,
cook with mirrorX_ = false. The result is the model the game expects:
standing on Y = 0, upright along +Y, facing +Z. tools/blender/verify_assets.py
checks exactly that on the exported files.

Everything is modelled from axis aligned boxes (plus one wedge for the ramp),
flat shaded, with three materials per asset so the game can identify the parts:
  <asset>_body       blue-grey chassis
  <asset>_structure  near-black structural metal
  <asset>_accent     emissive faction accent (visor / thruster glow)
"""

import math
import os
import sys

import bpy

# ---------------------------------------------------------------------------
# Palette. Blender/glTF colours are linear; these read as the sRGB values in
# the trailing comment once the renderer applies its display transform.
# ---------------------------------------------------------------------------
BODY = ("body", (0.200, 0.260, 0.360, 1.0), 0.30, 0.55, None, 0.0)          # ~ #7d8ea3
STRUCTURE = ("structure", (0.045, 0.050, 0.060, 1.0), 0.75, 0.40, None, 0.0)  # ~ #3d4045
ACCENT = ("accent", (0.020, 0.150, 0.300, 1.0), 0.00, 0.30, (0.15, 0.75, 1.0), 4.0)  # ~ #57c8ff

MATERIAL_KINDS = [BODY, STRUCTURE, ACCENT]
MATERIAL_INDEX = {kind: index for index, kind in enumerate(MATERIAL_KINDS)}


# ---------------------------------------------------------------------------
# Mesh building. Vertices are authored directly in Blender world coordinates so
# that the object transform stays identity: the exported glTF accessor bounds
# are then the model bounds, which is what verify_assets.py asserts against.
# ---------------------------------------------------------------------------
class MeshBuilder:
    """Accumulates boxes/wedges into one flat shaded mesh with per-face materials."""

    def __init__(self):
        self.vertices = []
        self.faces = []
        self.face_materials = []

    def add_box(self, center, size, kind):
        """Axis aligned box, centred on "center", "size" being the full extents."""
        cx, cy, cz = center
        hx, hy, hz = size[0] * 0.5, size[1] * 0.5, size[2] * 0.5
        first = len(self.vertices)
        self.vertices.extend(
            [
                (cx - hx, cy - hy, cz - hz),  # 0
                (cx + hx, cy - hy, cz - hz),  # 1
                (cx + hx, cy + hy, cz - hz),  # 2
                (cx - hx, cy + hy, cz - hz),  # 3
                (cx - hx, cy - hy, cz + hz),  # 4
                (cx + hx, cy - hy, cz + hz),  # 5
                (cx + hx, cy + hy, cz + hz),  # 6
                (cx - hx, cy + hy, cz + hz),  # 7
            ]
        )
        # Winding is counter clockwise seen from outside, so normals point out.
        quads = [
            (0, 3, 2, 1),  # -Z
            (4, 5, 6, 7),  # +Z
            (0, 1, 5, 4),  # -Y
            (2, 3, 7, 6),  # +Y
            (3, 0, 4, 7),  # -X
            (1, 2, 6, 5),  # +X
        ]
        for quad in quads:
            self.faces.append(tuple(first + i for i in quad))
            self.face_materials.append(MATERIAL_INDEX[kind])

    def add_box_on_ground(self, x, y, z_base, size, kind):
        """Same as add_box but positioned by the height of its bottom face."""
        self.add_box((x, y, z_base + size[2] * 0.5), size, kind)

    def add_wedge(self, half_width, half_length, height, kind):
        """Ramp: flat on Z = 0, rising to "height" towards -Y (engine +Z)."""
        hw, hl = half_width, half_length
        first = len(self.vertices)
        self.vertices.extend(
            [
                (-hw, +hl, 0.0),  # 0 low left
                (+hw, +hl, 0.0),  # 1 low right
                (+hw, -hl, height),  # 2 high right
                (-hw, -hl, height),  # 3 high left
                (-hw, -hl, 0.0),  # 4 high bottom left
                (+hw, -hl, 0.0),  # 5 high bottom right
            ]
        )
        index = MATERIAL_INDEX[kind]
        for face in [(0, 1, 5, 4), (0, 3, 2, 1), (3, 4, 5, 2), (0, 4, 3), (1, 2, 5)]:
            self.faces.append(tuple(first + i for i in face))
            self.face_materials.append(index)

    def build(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.vertices, [], self.faces)
        mesh.validate(verbose=False)

        for polygon, kind_index in zip(mesh.polygons, self.face_materials):
            polygon.material_index = kind_index
            polygon.use_smooth = False  # flat shading: the whole point of the art style
        mesh.update()

        self._add_box_projection_uvs(mesh)

        obj = bpy.data.objects.new(name, mesh)
        bpy.context.scene.collection.objects.link(obj)
        return obj

    @staticmethod
    def _add_box_projection_uvs(mesh):
        """Cheap per-face planar projection, one tile per two metres.

        The art has no textures today, but an UV layer costs nothing here and
        keeps the cooked models usable if a material ever grows one.
        """
        uv_layer = mesh.uv_layers.new(name="UVMap")
        for polygon in mesh.polygons:
            normal = polygon.normal
            axis = max(range(3), key=lambda i: abs(normal[i]))  # project along the dominant axis
            u_axis, v_axis = ((1, 2), (0, 2), (0, 1))[axis]
            if normal[axis] < 0.0:
                u_axis, v_axis = v_axis, u_axis
            for loop_index in polygon.loop_indices:
                vertex = mesh.vertices[mesh.loops[loop_index].vertex_index].co
                uv_layer.data[loop_index].uv = (vertex[u_axis] * 0.5, vertex[v_axis] * 0.5)


# ---------------------------------------------------------------------------
# Scene housekeeping.
# ---------------------------------------------------------------------------
def reset_scene():
    """Start from an empty scene so repeated runs produce identical files."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"
    scene.unit_settings.scale_length = 1.0  # 1 Blender unit == 1 metre == 1 engine unit
    scene.render.fps = 30
    return scene


def make_material(name, base_color, metallic, roughness, emission_color, emission_strength):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    material.diffuse_color = base_color  # viewport colour, harmless for glTF

    nodes = material.node_tree.nodes
    bsdf = next((node for node in nodes if node.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        return material

    def set_input(names, value):
        for input_name in names:
            socket = bsdf.inputs.get(input_name)
            if socket is not None:
                socket.default_value = value
                return

    # Input names moved around between Blender versions, so try the known spellings.
    set_input(["Base Color"], base_color)
    set_input(["Metallic"], metallic)
    set_input(["Roughness"], roughness)
    if emission_color is not None:
        set_input(["Emission Color", "Emission"], (emission_color[0], emission_color[1], emission_color[2], 1.0))
        set_input(["Emission Strength"], emission_strength)
    else:
        set_input(["Emission Strength"], 0.0)
    return material


def make_materials(asset_name):
    materials = []
    for kind_name, base_color, metallic, roughness, emission_color, emission_strength in MATERIAL_KINDS:
        # Names are prefixed with the asset so that cooking several assets into one
        # resource directory never makes two of them fight over Materials/*.xml.
        materials.append(
            make_material(
                "{}_{}".format(asset_name, kind_name),
                base_color,
                metallic,
                roughness,
                emission_color,
                emission_strength,
            )
        )
    return materials


# ---------------------------------------------------------------------------
# Asset definitions. All coordinates are Blender coordinates (Z up, front -Y)
# and all of them stand on Z = 0.
# ---------------------------------------------------------------------------
def build_crate(builder):
    """1 x 1 x 1 m crate-ish box: inset body, corner posts, top and bottom rims."""
    builder.add_box((0.0, 0.0, 0.50), (0.96, 0.96, 1.00), BODY)
    for x in (-0.45, 0.45):
        for y in (-0.45, 0.45):
            builder.add_box((x, y, 0.50), (0.10, 0.10, 1.00), STRUCTURE)
    builder.add_box((0.0, 0.0, 0.96), (1.00, 1.00, 0.08), STRUCTURE)
    builder.add_box((0.0, 0.0, 0.04), (1.00, 1.00, 0.08), STRUCTURE)
    # Faction mark on the front (-Y) face.
    builder.add_box((0.0, -0.48, 0.45), (0.30, 0.04, 0.10), ACCENT)


def build_ramp(builder):
    """8 m long, 4 m wide, rising 2 m: low end at -Z, high end at +Z in engine space."""
    builder.add_wedge(half_width=2.0, half_length=4.0, height=2.0, kind=BODY)
    # Structure lip along the low edge so the ramp reads as a built object, with an
    # emissive strip on top of it as a landing marker.
    builder.add_box((0.0, 3.80, 0.05), (4.00, 0.40, 0.10), STRUCTURE)
    builder.add_box((0.0, 3.80, 0.12), (4.00, 0.16, 0.04), ACCENT)


def build_pillar(builder):
    """1 x 1 x 8 m pillar with a plinth, a cap and an emissive band."""
    builder.add_box((0.0, 0.0, 0.125), (1.00, 1.00, 0.25), STRUCTURE)
    builder.add_box((0.0, 0.0, 4.00), (0.86, 0.86, 8.00), BODY)
    builder.add_box((0.0, 0.0, 5.00), (0.92, 0.92, 0.06), ACCENT)
    builder.add_box((0.0, 0.0, 7.875), (1.00, 1.00, 0.25), STRUCTURE)


def build_trooper(builder):
    """1.80 m primitive humanoid, feet on the origin, facing -Y (engine +Z)."""
    for x in (-0.12, 0.12):
        builder.add_box_on_ground(x, 0.0, 0.00, (0.18, 0.22, 0.90), BODY)  # legs
    for x in (-0.32, 0.32):
        builder.add_box_on_ground(x, 0.0, 0.90, (0.14, 0.17, 0.58), BODY)  # arms
    builder.add_box_on_ground(0.0, 0.0, 0.90, (0.50, 0.28, 0.62), BODY)  # torso
    builder.add_box_on_ground(0.0, 0.0, 1.52, (0.26, 0.26, 0.28), BODY)  # head
    # Visor: on the -Y face of the head, one centimetre proud of it.
    builder.add_box((0.0, -0.145, 1.65), (0.20, 0.05, 0.10), ACCENT)
    # Jetpack: on the +Y (back) face of the torso, with two thruster nozzles.
    builder.add_box_on_ground(0.0, 0.24, 1.02, (0.40, 0.20, 0.44), STRUCTURE)
    for x in (-0.11, 0.11):
        builder.add_box((x, 0.24, 0.98), (0.10, 0.10, 0.08), ACCENT)


def build_mech(builder):
    """3.00 m blocky mech, feet on the origin, facing -Y (engine +Z)."""
    for x in (-0.34, 0.34):
        builder.add_box_on_ground(x, -0.04, 0.00, (0.44, 0.64, 0.18), STRUCTURE)  # feet
        builder.add_box_on_ground(x, 0.00, 0.18, (0.30, 0.34, 0.92), BODY)  # shins
    builder.add_box_on_ground(0.0, 0.0, 1.10, (1.00, 0.48, 0.32), STRUCTURE)  # hip block
    builder.add_box_on_ground(0.0, 0.0, 1.42, (1.10, 0.56, 0.88), BODY)  # torso
    for x in (-0.73, 0.73):
        builder.add_box_on_ground(x, 0.0, 2.00, (0.36, 0.50, 0.44), BODY)  # shoulders
        builder.add_box_on_ground(x, 0.0, 1.30, (0.28, 0.36, 0.70), STRUCTURE)  # gun pods
    builder.add_box_on_ground(0.0, 0.0, 2.30, (0.30, 0.30, 0.08), STRUCTURE)  # neck
    builder.add_box_on_ground(0.0, 0.0, 2.38, (0.50, 0.44, 0.52), BODY)  # head
    builder.add_box_on_ground(0.16, 0.06, 2.90, (0.16, 0.16, 0.10), STRUCTURE)  # antenna
    # Sensor slit on the -Y face of the head.
    builder.add_box((0.0, -0.235, 2.62), (0.36, 0.05, 0.20), ACCENT)
    # Thruster block on the +Y (back) face of the torso, with two nozzles.
    builder.add_box_on_ground(0.0, 0.42, 1.50, (0.70, 0.28, 0.70), STRUCTURE)
    for x in (-0.20, 0.20):
        builder.add_box((x, 0.42, 1.44), (0.16, 0.16, 0.12), ACCENT)


ASSETS = [
    ("crate", build_crate, 1.00),
    ("ramp", build_ramp, 2.00),
    ("pillar", build_pillar, 8.00),
    ("trooper", build_trooper, 1.80),
    ("mech", build_mech, 3.00),
]


# ---------------------------------------------------------------------------
# Export.
# ---------------------------------------------------------------------------
def export_glb(filepath, obj):
    """Export the only object of the current scene as a .glb.

    Only options the running Blender actually knows are passed, so the script
    keeps working when the exporter's parameter list changes between releases.
    """
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj

    kwargs = {
        "filepath": filepath,
        "export_format": "GLB",
        "use_selection": True,
        "export_yup": True,  # the Blender Z-up -> glTF Y-up swizzle (see header)
        "export_apply": True,
        "export_cameras": False,
        "export_lights": False,
        "export_extras": False,
        "export_animations": False,
        "export_skins": False,
        "export_morph": False,
        "export_normals": True,
        "export_texcoords": True,
        "export_tangents": False,
        "export_materials": "EXPORT",
        "export_draco_mesh_compression_enable": False,
    }
    supported = set(bpy.ops.export_scene.gltf.get_rna_type().properties.keys())
    unsupported = sorted(name for name in kwargs if name not in supported)
    kwargs = {name: value for name, value in kwargs.items() if name in supported}
    if unsupported:
        print("  note: exporter ignores {}".format(", ".join(unsupported)))
    bpy.ops.export_scene.gltf(**kwargs)


def generate_one(asset_name, build, expected_height, output_dir):
    reset_scene()

    builder = MeshBuilder()
    build(builder)
    obj = builder.build(asset_name)

    for material in make_materials(asset_name):
        obj.data.materials.append(material)

    # Report the Blender side bounds before the export so a wrong axis handling
    # is visible in this log as well as in the verifier.
    corners = [obj.matrix_world @ v.co for v in obj.data.vertices]
    lo = [min(c[i] for c in corners) for i in range(3)]
    hi = [max(c[i] for c in corners) for i in range(3)]

    filepath = os.path.join(output_dir, asset_name + ".glb")
    export_glb(filepath, obj)

    size = os.path.getsize(filepath)
    print(
        "  {:<8} blender bounds x[{:+.3f} {:+.3f}] y[{:+.3f} {:+.3f}] z[{:+.3f} {:+.3f}] "
        "(height {:.2f} m, expected {:.2f})".format(
            asset_name, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], hi[2] - lo[2], expected_height
        )
    )
    print("  {:<8} wrote {} ({} bytes, {} verts, {} faces, {} materials)".format(
        asset_name, filepath, size, len(obj.data.vertices), len(obj.data.polygons), len(obj.data.materials)))
    return filepath, size


# ---------------------------------------------------------------------------
# Entry point.
# ---------------------------------------------------------------------------
def parse_args(argv):
    out_dir = None
    rest = argv[argv.index("--") + 1:] if "--" in argv else []
    index = 0
    while index < len(rest):
        argument = rest[index]
        if argument == "--out":
            index += 1
            if index >= len(rest):
                raise SystemExit("--out needs a directory")
            out_dir = rest[index]
        elif argument in ("-h", "--help"):
            raise SystemExit(__doc__)
        else:
            raise SystemExit("unknown argument '{}'\n\n{}".format(argument, __doc__))
        index += 1

    if out_dir is None:
        # Default to the repository's Data/Source, wherever the script is run from.
        repo_root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
        out_dir = os.path.join(repo_root, "Data", "Source")
    return os.path.abspath(out_dir)


def main():
    output_dir = parse_args(list(sys.argv))
    os.makedirs(output_dir, exist_ok=True)

    print("generate_assets: blender {}".format(bpy.app.version_string))
    print("generate_assets: writing .glb into {}".format(output_dir))

    for asset_name, build, expected_height in ASSETS:
        filepath, size = generate_one(asset_name, build, expected_height, output_dir)
        if size < 512:
            raise SystemExit("{} looks empty ({} bytes)".format(filepath, size))

    print("generate_assets: {} assets written".format(len(ASSETS)))


if __name__ == "__main__":
    main()
