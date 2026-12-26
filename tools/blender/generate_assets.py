#!/usr/bin/env python3
"""Generate the Nations Revenge primitive & M3 art as glTF binaries via Blender.

Usage (headless, no GUI needed):

    blender -b -P tools/blender/generate_assets.py -- [--out DIR]

The default output directory is <repo>/Data/Source.
If Blender is not installed, use tools/blender/generate_glb.py instead (identical
MeshBuilder, geometry, materials, and deterministic 3-slot ordering).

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

Every asset emits three deterministic material slots:
  [0] <asset>_body       blue-grey chassis
  [1] <asset>_structure  near-black structural metal
  [2] <asset>_accent     emissive faction/role accent (visor / coils / beacon)
"""

import math
import os
import sys

import bpy

# ---------------------------------------------------------------------------
# Palette. Blender/glTF colours are linear.
# ---------------------------------------------------------------------------
BODY = ("body", (0.200, 0.260, 0.360, 1.0), 0.30, 0.55, None, 0.0)
STRUCTURE = ("structure", (0.045, 0.050, 0.060, 1.0), 0.75, 0.40, None, 0.0)
ACCENT = ("accent", (0.020, 0.150, 0.300, 1.0), 0.00, 0.30, (0.15, 0.75, 1.0), 4.0)

ACCENT_BLUE = ("accent", (0.020, 0.140, 0.340, 1.0), 0.00, 0.25, (0.12, 0.62, 1.00), 4.0)
ACCENT_AMBER = ("accent", (0.300, 0.130, 0.015, 1.0), 0.00, 0.28, (1.00, 0.58, 0.06), 4.0)
ACCENT_CYAN = ("accent", (0.015, 0.220, 0.300, 1.0), 0.00, 0.22, (0.08, 0.92, 1.00), 4.0)
ACCENT_EMERALD = ("accent", (0.020, 0.260, 0.090, 1.0), 0.00, 0.22, (0.10, 1.00, 0.42), 4.0)
ACCENT_ORANGE = ("accent", (0.320, 0.100, 0.020, 1.0), 0.00, 0.25, (1.00, 0.42, 0.08), 4.0)
ACCENT_CRIMSON = ("accent", (0.320, 0.025, 0.025, 1.0), 0.00, 0.25, (1.00, 0.12, 0.12), 4.0)

KIND_SLOT = {
    "body": 0,
    "structure": 1,
    "accent": 2,
}


# ---------------------------------------------------------------------------
# Mesh building. Vertices are authored directly in Blender world coordinates so
# that the object transform stays identity: the exported glTF accessor bounds
# are then the model bounds, which is what verify_assets.py asserts against.
# ---------------------------------------------------------------------------
class MeshBuilder:
    """Accumulates flat-shaded primitives into one mesh with per-face materials."""

    def __init__(self):
        self.vertices = []
        self.faces = []
        self.face_materials = []

    def _slot(self, kind):
        return KIND_SLOT[kind[0]]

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
        quads = [
            (0, 3, 2, 1),  # -Z
            (4, 5, 6, 7),  # +Z
            (0, 1, 5, 4),  # -Y
            (2, 3, 7, 6),  # +Y
            (3, 0, 4, 7),  # -X
            (1, 2, 6, 5),  # +X
        ]
        slot = self._slot(kind)
        for quad in quads:
            self.faces.append(tuple(first + i for i in quad))
            self.face_materials.append(slot)

    def add_box_on_ground(self, x, y, z_base, size, kind):
        """Same as add_box but positioned by the height of its bottom face."""
        self.add_box((x, y, z_base + size[2] * 0.5), size, kind)

    def add_angled_box(self, center, size, kind, rx_deg=0.0, ry_deg=0.0, rz_deg=0.0):
        """Box rotated by Euler XYZ degrees in Blender space around its centre."""
        cx, cy, cz = center
        hx, hy, hz = size[0] * 0.5, size[1] * 0.5, size[2] * 0.5
        local = [
            (-hx, -hy, -hz),
            (+hx, -hy, -hz),
            (+hx, +hy, -hz),
            (-hx, +hy, -hz),
            (-hx, -hy, +hz),
            (+hx, -hy, +hz),
            (+hx, +hy, +hz),
            (-hx, +hy, +hz),
        ]
        rx, ry, rz = math.radians(rx_deg), math.radians(ry_deg), math.radians(rz_deg)
        sx, cx_r = math.sin(rx), math.cos(rx)
        sy, cy_r = math.sin(ry), math.cos(ry)
        sz, cz_r = math.sin(rz), math.cos(rz)

        first = len(self.vertices)
        for lx, ly, lz in local:
            y1 = ly * cx_r - lz * sx
            z1 = ly * sx + lz * cx_r
            x1 = lx
            x2 = x1 * cy_r + z1 * sy
            z2 = -x1 * sy + z1 * cy_r
            y2 = y1
            x3 = x2 * cz_r - y2 * sz
            y3 = x2 * sz + y2 * cz_r
            z3 = z2
            self.vertices.append((cx + x3, cy + y3, cz + z3))

        quads = [
            (0, 3, 2, 1),
            (4, 5, 6, 7),
            (0, 1, 5, 4),
            (2, 3, 7, 6),
            (3, 0, 4, 7),
            (1, 2, 6, 5),
        ]
        slot = self._slot(kind)
        for quad in quads:
            self.faces.append(tuple(first + i for i in quad))
            self.face_materials.append(slot)

    def add_slope_box(self, x, y, z_base, size_bot, size_top, height, kind, shift_y=0.0):
        """Tapered/beveled armored block standing on z_base."""
        hbx, hby = size_bot[0] * 0.5, size_bot[1] * 0.5
        htx, hty = size_top[0] * 0.5, size_top[1] * 0.5
        z_top = z_base + height
        first = len(self.vertices)
        self.vertices.extend(
            [
                (x - hbx, y - hby, z_base),
                (x + hbx, y - hby, z_base),
                (x + hbx, y + hby, z_base),
                (x - hbx, y + hby, z_base),
                (x - htx, y + shift_y - hty, z_top),
                (x + htx, y + shift_y - hty, z_top),
                (x + htx, y + shift_y + hty, z_top),
                (x - htx, y + shift_y + hty, z_top),
            ]
        )
        quads = [
            (0, 3, 2, 1),
            (4, 5, 6, 7),
            (0, 1, 5, 4),
            (2, 3, 7, 6),
            (3, 0, 4, 7),
            (1, 2, 6, 5),
        ]
        slot = self._slot(kind)
        for quad in quads:
            self.faces.append(tuple(first + i for i in quad))
            self.face_materials.append(slot)

    def add_wedge(self, half_width, half_length, height, kind):
        """Ramp: flat on Z = 0, rising to "height" towards -Y (engine +Z)."""
        hw, hl = half_width, half_length
        first = len(self.vertices)
        self.vertices.extend(
            [
                (-hw, +hl, 0.0),     # 0 low left
                (+hw, +hl, 0.0),     # 1 low right
                (+hw, -hl, height),  # 2 high right
                (-hw, -hl, height),  # 3 high left
                (-hw, -hl, 0.0),     # 4 high bottom left
                (+hw, -hl, 0.0),     # 5 high bottom right
            ]
        )
        slot = self._slot(kind)
        for face in [(0, 1, 5, 4), (0, 3, 2, 1), (3, 4, 5, 2), (0, 4, 3), (1, 2, 5)]:
            self.faces.append(tuple(first + i for i in face))
            self.face_materials.append(slot)

    def add_frustum(
        self,
        x,
        y,
        z_base,
        rx_bot,
        ry_bot,
        rx_top,
        ry_top,
        height,
        sides,
        kind,
        angle_offset_deg=0.0,
    ):
        """N-sided prism/frustum/pyramid standing on z_base along +Z."""
        slot = self._slot(kind)
        z_top = z_base + height
        offset = math.radians(angle_offset_deg)
        has_bot = rx_bot > 1e-6 and ry_bot > 1e-6
        has_top = rx_top > 1e-6 and ry_top > 1e-6

        if not has_bot and not has_top:
            return

        if has_bot and has_top:
            bot_idx = []
            top_idx = []
            for i in range(sides):
                theta = offset + 2.0 * math.pi * i / sides
                ct, st = math.cos(theta), math.sin(theta)
                bot_idx.append(len(self.vertices))
                self.vertices.append((x + rx_bot * ct, y + ry_bot * st, z_base))
                top_idx.append(len(self.vertices))
                self.vertices.append((x + rx_top * ct, y + ry_top * st, z_top))
            for i in range(sides):
                j = (i + 1) % sides
                self.faces.append((bot_idx[i], bot_idx[j], top_idx[j], top_idx[i]))
                self.face_materials.append(slot)
            self.faces.append(tuple(reversed(bot_idx)))
            self.face_materials.append(slot)
            self.faces.append(tuple(top_idx))
            self.face_materials.append(slot)
        elif has_bot and not has_top:
            bot_idx = []
            for i in range(sides):
                theta = offset + 2.0 * math.pi * i / sides
                bot_idx.append(len(self.vertices))
                self.vertices.append((x + rx_bot * math.cos(theta), y + ry_bot * math.sin(theta), z_base))
            apex = len(self.vertices)
            self.vertices.append((x, y, z_top))
            for i in range(sides):
                j = (i + 1) % sides
                self.faces.append((bot_idx[i], bot_idx[j], apex))
                self.face_materials.append(slot)
            self.faces.append(tuple(reversed(bot_idx)))
            self.face_materials.append(slot)
        else:
            top_idx = []
            for i in range(sides):
                theta = offset + 2.0 * math.pi * i / sides
                top_idx.append(len(self.vertices))
                self.vertices.append((x + rx_top * math.cos(theta), y + ry_top * math.sin(theta), z_top))
            apex = len(self.vertices)
            self.vertices.append((x, y, z_base))
            for i in range(sides):
                j = (i + 1) % sides
                self.faces.append((apex, top_idx[j], top_idx[i]))
                self.face_materials.append(slot)
            self.faces.append(tuple(top_idx))
            self.face_materials.append(slot)

    def add_prism_y(self, center, rx, rz, length, sides, kind, angle_offset_deg=0.0):
        """N-sided cylinder/barrel oriented along Blender Y (engine Z)."""
        cx, cy, cz = center
        hy = length * 0.5
        y_front = cy - hy
        y_back = cy + hy
        offset = math.radians(angle_offset_deg)
        slot = self._slot(kind)

        front_idx = []
        back_idx = []
        for i in range(sides):
            theta = offset + 2.0 * math.pi * i / sides
            ct, st = math.cos(theta), math.sin(theta)
            front_idx.append(len(self.vertices))
            self.vertices.append((cx + rx * ct, y_front, cz + rz * st))
            back_idx.append(len(self.vertices))
            self.vertices.append((cx + rx * ct, y_back, cz + rz * st))

        for i in range(sides):
            j = (i + 1) % sides
            self.faces.append((back_idx[i], back_idx[j], front_idx[j], front_idx[i]))
            self.face_materials.append(slot)

        self.faces.append(tuple(front_idx))
        self.face_materials.append(slot)
        self.faces.append(tuple(reversed(back_idx)))
        self.face_materials.append(slot)

    def build(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.vertices, [], self.faces)
        mesh.validate(verbose=False)

        for polygon, kind_index in zip(mesh.polygons, self.face_materials):
            polygon.material_index = kind_index
            polygon.use_smooth = False
        mesh.update()

        self._add_box_projection_uvs(mesh)

        obj = bpy.data.objects.new(name, mesh)
        bpy.context.scene.collection.objects.link(obj)
        return obj

    @staticmethod
    def _add_box_projection_uvs(mesh):
        uv_layer = mesh.uv_layers.new(name="UVMap")
        for polygon in mesh.polygons:
            normal = polygon.normal
            axis = max(range(3), key=lambda i: abs(normal[i]))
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
    scene.unit_settings.scale_length = 1.0
    scene.render.fps = 30
    return scene


def make_material(name, base_color, metallic, roughness, emission_color, emission_strength):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    material.diffuse_color = base_color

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

    set_input(["Base Color"], base_color)
    set_input(["Metallic"], metallic)
    set_input(["Roughness"], roughness)
    if emission_color is not None:
        set_input(["Emission Color", "Emission"], (emission_color[0], emission_color[1], emission_color[2], 1.0))
        set_input(["Emission Strength"], emission_strength)
    else:
        set_input(["Emission Strength"], 0.0)
    return material


def make_materials(asset_name, accent_spec):
    materials = []
    for kind_name, base_color, metallic, roughness, emission_color, emission_strength in (BODY, STRUCTURE, accent_spec):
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
    """1 x 1 x 1 m armored supply crate: inset body, corner posts, top/bottom rims, accent latches."""
    builder.add_box((0.0, 0.0, 0.50), (0.94, 0.94, 0.96), BODY)
    for x in (-0.45, 0.45):
        for y in (-0.45, 0.45):
            builder.add_box((x, y, 0.50), (0.10, 0.10, 1.00), STRUCTURE)
    builder.add_box((0.0, 0.0, 0.96), (1.00, 1.00, 0.08), STRUCTURE)
    builder.add_box((0.0, 0.0, 0.04), (1.00, 1.00, 0.08), STRUCTURE)
    builder.add_box((0.0, 0.0, 0.50), (0.98, 0.24, 0.10), STRUCTURE)
    builder.add_box((0.0, 0.0, 0.50), (0.24, 0.98, 0.10), STRUCTURE)
    builder.add_box((0.0, -0.48, 0.45), (0.30, 0.04, 0.10), ACCENT)
    builder.add_box((0.0, +0.48, 0.45), (0.30, 0.04, 0.10), ACCENT)
    builder.add_box((0.0, 0.0, 0.99), (0.28, 0.28, 0.02), ACCENT)


def build_ramp(builder):
    """8 m long, 4 m wide, rising 2 m: low end at -Z, high end at +Z in engine space."""
    builder.add_wedge(half_width=2.0, half_length=4.0, height=2.0, kind=BODY)
    builder.add_box((0.0, 3.80, 0.05), (4.00, 0.40, 0.10), STRUCTURE)
    builder.add_box((0.0, 3.80, 0.12), (4.00, 0.16, 0.04), ACCENT)


def build_pillar(builder):
    """1 x 1 x 8 m pillar with plinth, collar, cap, and emissive band."""
    builder.add_box((0.0, 0.0, 0.125), (1.00, 1.00, 0.25), STRUCTURE)
    builder.add_box((0.0, 0.0, 4.00), (0.86, 0.86, 8.00), BODY)
    builder.add_box((0.0, 0.0, 4.00), (0.94, 0.94, 0.18), STRUCTURE)
    builder.add_box((0.0, 0.0, 5.00), (0.92, 0.92, 0.06), ACCENT)
    builder.add_box((0.0, 0.0, 7.875), (1.00, 1.00, 0.25), STRUCTURE)


def build_trooper(builder):
    """1.80 m Tribes-style armored trooper, feet on origin, facing -Y (engine +Z)."""
    for x in (-0.12, 0.12):
        builder.add_box_on_ground(x, -0.02, 0.00, (0.20, 0.26, 0.14), STRUCTURE)
        builder.add_box_on_ground(x, 0.00, 0.14, (0.18, 0.22, 0.76), BODY)
        builder.add_box_on_ground(x, -0.10, 0.46, (0.14, 0.06, 0.14), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 0.88, (0.48, 0.28, 0.10), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 0.96, (0.50, 0.28, 0.56), BODY)
    builder.add_slope_box(0.0, -0.02, 1.08, (0.44, 0.30), (0.36, 0.24), 0.40, BODY)
    for x in (-0.32, 0.32):
        builder.add_box_on_ground(x, 0.0, 1.32, (0.14, 0.20, 0.18), STRUCTURE)
        builder.add_box_on_ground(x, 0.0, 0.90, (0.14, 0.17, 0.44), BODY)
    builder.add_box_on_ground(0.0, 0.0, 1.52, (0.26, 0.26, 0.28), BODY)
    builder.add_box_on_ground(0.0, 0.02, 1.74, (0.10, 0.22, 0.06), STRUCTURE)
    builder.add_box((0.0, -0.145, 1.65), (0.20, 0.05, 0.10), ACCENT)
    builder.add_box_on_ground(0.0, 0.24, 1.02, (0.40, 0.20, 0.44), STRUCTURE)
    for x in (-0.11, 0.11):
        builder.add_box((x, 0.24, 0.98), (0.10, 0.10, 0.08), ACCENT)


def build_mech(builder):
    """3.00 m heavy armored mech, feet on origin, facing -Y (engine +Z)."""
    for x in (-0.34, 0.34):
        builder.add_box_on_ground(x, -0.04, 0.00, (0.44, 0.64, 0.18), STRUCTURE)
        builder.add_box_on_ground(x, 0.00, 0.18, (0.30, 0.34, 0.92), BODY)
        builder.add_box_on_ground(x, -0.14, 0.58, (0.26, 0.12, 0.24), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 1.10, (1.00, 0.48, 0.32), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 1.42, (1.10, 0.56, 0.88), BODY)
    builder.add_slope_box(0.0, -0.04, 1.56, (0.94, 0.56), (0.76, 0.42), 0.68, BODY)
    for x in (-0.73, 0.73):
        builder.add_box_on_ground(x, 0.0, 2.00, (0.36, 0.50, 0.44), BODY)
        builder.add_box_on_ground(x, 0.0, 1.30, (0.28, 0.36, 0.70), STRUCTURE)
        builder.add_prism_y((x, -0.18, 1.55), 0.07, 0.07, 0.34, 6, STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 2.30, (0.30, 0.30, 0.08), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 2.38, (0.50, 0.44, 0.52), BODY)
    builder.add_box_on_ground(0.16, 0.06, 2.90, (0.16, 0.16, 0.10), STRUCTURE)
    builder.add_box((0.0, -0.235, 2.62), (0.36, 0.05, 0.20), ACCENT)
    builder.add_box_on_ground(0.0, 0.42, 1.50, (0.70, 0.28, 0.70), STRUCTURE)
    for x in (-0.20, 0.20):
        builder.add_box((x, 0.42, 1.44), (0.16, 0.16, 0.12), ACCENT)


def build_turret_base(builder):
    """2.80 x 0.55 x 2.80 m stepped octagonal armored socket pad + corner struts + glowing ring."""
    builder.add_frustum(0.0, 0.0, 0.00, 1.36, 1.36, 1.24, 1.24, 0.18, 8, STRUCTURE, 22.5)
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.18, sy * 1.18, 0.00, (0.44, 0.44, 0.22), STRUCTURE)
            builder.add_slope_box(sx * 1.04, sy * 1.04, 0.20, (0.36, 0.36), (0.24, 0.24), 0.14, BODY)
    builder.add_frustum(0.0, 0.0, 0.18, 1.12, 1.12, 0.94, 0.94, 0.22, 8, BODY, 22.5)
    builder.add_frustum(0.0, 0.0, 0.38, 0.80, 0.80, 0.78, 0.78, 0.08, 8, ACCENT, 22.5)
    builder.add_frustum(0.0, 0.0, 0.40, 0.68, 0.68, 0.64, 0.64, 0.15, 8, STRUCTURE, 22.5)
    builder.add_box_on_ground(0.0, -1.18, 0.14, (0.46, 0.14, 0.10), ACCENT)
    builder.add_box_on_ground(0.0, +1.18, 0.12, (0.40, 0.24, 0.14), STRUCTURE)


def build_turret_pulse(builder):
    """Armored swivel head + twin rapid-fire barrels + blue targeting visor."""
    builder.add_frustum(0.0, 0.0, 0.00, 0.46, 0.46, 0.40, 0.40, 0.26, 8, STRUCTURE, 22.5)
    builder.add_box_on_ground(0.0, 0.0, 0.24, (1.02, 0.88, 0.22), STRUCTURE)
    builder.add_slope_box(0.0, 0.02, 0.46, (1.12, 0.98), (0.90, 0.82), 0.60, BODY, shift_y=0.05)
    builder.add_slope_box(0.0, 0.06, 1.06, (0.86, 0.74), (0.64, 0.56), 0.20, BODY)
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 0.61, 0.06, 0.48, (0.22, 0.64, 0.44), BODY)
        builder.add_box_on_ground(sx * 0.56, 0.06, 0.44, (0.14, 0.72, 0.10), STRUCTURE)
    builder.add_box_on_ground(0.0, +0.55, 0.46, (0.76, 0.40, 0.52), STRUCTURE)
    for x in (-0.23, 0.23):
        builder.add_prism_y((x, -0.82, 0.70), 0.085, 0.085, 1.06, 8, STRUCTURE)
        builder.add_prism_y((x, -0.58, 0.70), 0.120, 0.120, 0.44, 8, BODY)
        builder.add_prism_y((x, -1.30, 0.70), 0.105, 0.105, 0.10, 8, STRUCTURE)
        builder.add_prism_y((x, -1.21, 0.70), 0.098, 0.098, 0.05, 8, ACCENT)
    builder.add_box_on_ground(0.0, -0.18, 1.24, (0.34, 0.28, 0.11), STRUCTURE)
    builder.add_box((0.0, -0.45, 0.96), (0.64, 0.12, 0.14), ACCENT)
    builder.add_box((0.0, -0.31, 1.29), (0.24, 0.06, 0.07), ACCENT)


def build_turret_flak(builder):
    """Wide heavy gun-shield head + quad mortar/flak tubes + amber accent stripes."""
    builder.add_frustum(0.0, 0.0, 0.00, 0.56, 0.56, 0.50, 0.50, 0.28, 8, STRUCTURE, 22.5)
    builder.add_box_on_ground(0.0, 0.06, 0.28, (1.16, 0.96, 0.88), BODY)
    builder.add_box_on_ground(0.0, -0.44, 0.30, (1.12, 0.14, 1.00), BODY)
    builder.add_box_on_ground(0.0, -0.48, 0.28, (1.16, 0.08, 0.16), STRUCTURE)
    for sx in (-1.0, 1.0):
        builder.add_angled_box((sx * 0.76, -0.28, 0.80), (0.56, 0.14, 0.96), BODY, rz_deg=sx * 24.0)
        builder.add_angled_box((sx * 0.76, -0.28, 0.80), (0.58, 0.16, 0.12), STRUCTURE, rz_deg=sx * 24.0)
        builder.add_angled_box((sx * 0.74, -0.34, 1.06), (0.38, 0.06, 0.10), ACCENT, rz_deg=sx * 24.0)
        builder.add_angled_box((sx * 0.74, -0.34, 0.56), (0.38, 0.06, 0.10), ACCENT, rz_deg=sx * 24.0)
    builder.add_box_on_ground(0.0, +0.58, 0.34, (0.98, 0.54, 0.78), STRUCTURE)
    for x in (-0.28, 0.28):
        for z in (0.62, 1.00):
            builder.add_prism_y((x, -0.70, z), 0.115, 0.115, 0.80, 8, STRUCTURE)
            builder.add_prism_y((x, -1.04, z), 0.145, 0.145, 0.12, 8, STRUCTURE)
    builder.add_box_on_ground(0.0, -0.10, 1.30, (0.62, 0.52, 0.20), BODY)
    builder.add_box((0.0, -0.36, 1.41), (0.42, 0.06, 0.10), ACCENT)


def build_turret_rail(builder):
    """Sleek sloped turret housing + elongated 2.6 m twin-rail barrel + cyan capacitor coils."""
    builder.add_frustum(0.0, 0.0, 0.00, 0.48, 0.48, 0.44, 0.44, 0.24, 8, STRUCTURE, 22.5)
    builder.add_slope_box(0.0, 0.12, 0.24, (1.50, 1.36), (1.02, 1.12), 0.54, BODY, shift_y=0.10)
    builder.add_slope_box(0.0, 0.22, 0.78, (0.96, 1.06), (0.66, 0.78), 0.30, BODY, shift_y=0.12)
    builder.add_box_on_ground(0.0, +0.62, 0.36, (0.58, 0.56, 0.72), STRUCTURE)
    builder.add_box_on_ground(0.0, +0.52, 1.08, (0.28, 0.52, 0.27), STRUCTURE)
    for x in (-0.15, 0.15):
        builder.add_box((x, -1.00, 0.72), (0.10, 2.60, 0.16), STRUCTURE)
        builder.add_box((x, -0.78, 0.72), (0.13, 0.80, 0.20), BODY)
    for cy in (-0.65, -1.25, -1.85, -2.24):
        builder.add_box((0.0, cy, 0.72), (0.44, 0.10, 0.22), STRUCTURE)
    for cy in (-0.82, -1.12, -1.42, -1.72, -2.02):
        builder.add_box((0.0, cy, 0.72), (0.24, 0.10, 0.19), ACCENT)
    builder.add_box((0.0, -0.44, 0.94), (0.46, 0.08, 0.10), ACCENT)
    for sx in (-1.0, 1.0):
        builder.add_box((sx * 0.31, +0.62, 0.74), (0.06, 0.38, 0.36), ACCENT)


def build_healing_beacon(builder):
    """3-legged tripod stabilizer + central emitter column + hovering emerald-accent core crystal."""
    builder.add_frustum(0.0, 0.0, 0.00, 0.36, 0.36, 0.30, 0.30, 0.22, 6, STRUCTURE, 0.0)
    tilt_deg = math.degrees(math.atan2(0.48, 0.76))
    for i in range(3):
        deg = i * 120.0
        rad = math.radians(deg)
        dx, dy = math.sin(rad), -math.cos(rad)
        builder.add_frustum(dx * 0.75, dy * 0.75, 0.00, 0.15, 0.15, 0.12, 0.12, 0.12, 6, STRUCTURE, deg)
        mid_r = 0.47
        builder.add_angled_box(
            (dx * mid_r, dy * mid_r, 0.46),
            (0.14, 0.14, 0.90),
            BODY,
            rx_deg=-tilt_deg,
            rz_deg=deg,
        )
    builder.add_frustum(0.0, 0.0, 0.22, 0.28, 0.28, 0.22, 0.22, 1.20, 6, BODY, 0.0)
    builder.add_frustum(0.0, 0.0, 0.76, 0.34, 0.34, 0.34, 0.34, 0.16, 6, STRUCTURE, 0.0)
    builder.add_frustum(0.0, 0.0, 1.38, 0.36, 0.36, 0.30, 0.30, 0.14, 6, STRUCTURE, 0.0)
    builder.add_frustum(0.0, 0.0, 1.50, 0.28, 0.28, 0.26, 0.26, 0.05, 6, ACCENT, 0.0)
    for i in range(3):
        deg = i * 120.0 + 60.0
        rad = math.radians(deg)
        dx, dy = math.sin(rad), -math.cos(rad)
        builder.add_box_on_ground(dx * 0.32, dy * 0.32, 1.46, (0.09, 0.09, 0.62), STRUCTURE)
    builder.add_frustum(0.0, 0.0, 1.66, 0.00, 0.00, 0.24, 0.24, 0.37, 6, ACCENT, 0.0)
    builder.add_frustum(0.0, 0.0, 2.03, 0.24, 0.24, 0.00, 0.00, 0.37, 6, ACCENT, 0.0)


def build_outpost_relay(builder):
    """2.40 x 4.50 x 2.40 m exposed comms/cache spire with sloped fins & bright top beacon."""
    builder.add_frustum(0.0, 0.0, 0.00, 1.06, 1.06, 0.96, 0.96, 0.38, 8, STRUCTURE, 22.5)
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.02, sy * 1.02, 0.00, (0.36, 0.36, 0.30), STRUCTURE)
    builder.add_frustum(0.0, 0.0, 0.38, 0.86, 0.86, 0.60, 0.60, 2.22, 8, BODY, 22.5)
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        if dx != 0:
            builder.add_slope_box(dx * 0.72, 0.0, 0.38, (0.88, 0.20), (0.32, 0.14), 2.65, BODY)
            builder.add_box_on_ground(dx * 0.78, 0.0, 0.55, (0.06, 0.24, 1.60), ACCENT)
        else:
            builder.add_slope_box(0.0, dy * 0.72, 0.38, (0.20, 0.88), (0.14, 0.32), 2.65, BODY)
            builder.add_box_on_ground(0.0, dy * 0.78, 0.55, (0.24, 0.06, 1.60), ACCENT)
    builder.add_frustum(0.0, 0.0, 2.55, 0.66, 0.66, 0.52, 0.52, 0.22, 8, STRUCTURE, 22.5)
    builder.add_frustum(0.0, 0.0, 2.77, 0.24, 0.24, 0.14, 0.14, 1.32, 6, STRUCTURE, 0.0)
    builder.add_box_on_ground(0.0, 0.0, 3.30, (1.10, 0.12, 0.10), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 3.74, (0.12, 0.90, 0.10), STRUCTURE)
    builder.add_frustum(0.0, 0.0, 4.05, 0.24, 0.24, 0.28, 0.28, 0.25, 6, ACCENT, 0.0)
    builder.add_frustum(0.0, 0.0, 4.30, 0.28, 0.28, 0.00, 0.00, 0.20, 6, ACCENT, 0.0)


def build_outpost_vault_core(builder):
    """3.20 x 4.00 x 3.20 m heavy armored reactor core with reinforced ribs & glowing core chamber."""
    builder.add_frustum(0.0, 0.0, 0.00, 1.48, 1.48, 1.38, 1.38, 0.50, 8, STRUCTURE, 22.5)
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.35, sy * 1.35, 0.00, (0.50, 0.50, 0.45), STRUCTURE)
    builder.add_frustum(0.0, 0.0, 0.50, 1.30, 1.30, 1.16, 1.16, 0.85, 8, BODY, 22.5)
    builder.add_frustum(0.0, 0.0, 1.35, 0.76, 0.76, 0.76, 0.76, 1.30, 8, ACCENT, 22.5)
    for z in (1.65, 2.00, 2.35):
        builder.add_frustum(0.0, 0.0, z - 0.06, 0.90, 0.90, 0.90, 0.90, 0.12, 8, STRUCTURE, 22.5)
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.18, sy * 1.18, 0.45, (0.36, 0.36, 3.10), STRUCTURE)
            builder.add_box_on_ground(sx * 1.02, sy * 1.02, 0.60, (0.44, 0.44, 2.80), BODY)
    builder.add_frustum(0.0, 0.0, 2.65, 1.16, 1.16, 1.28, 1.28, 0.90, 8, BODY, 22.5)
    builder.add_frustum(0.0, 0.0, 3.55, 1.06, 1.06, 0.74, 0.74, 0.35, 8, STRUCTURE, 22.5)
    builder.add_frustum(0.0, 0.0, 3.88, 0.50, 0.50, 0.44, 0.44, 0.12, 8, ACCENT, 22.5)


def build_boss(builder):
    """4.50 m towering Dreadnought Boss mech: splayed legs, broad torso, twin shoulder cannons, crimson visor & reactor."""
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 0.68, -0.06, 0.00, (0.68, 0.92, 0.28), STRUCTURE)
        builder.add_angled_box((sx * 0.62, 0.02, 0.66), (0.46, 0.52, 0.84), BODY, ry_deg=sx * -6.0)
        builder.add_box_on_ground(sx * 0.60, -0.26, 0.88, (0.40, 0.18, 0.36), STRUCTURE)
        builder.add_angled_box((sx * 0.52, 0.00, 1.44), (0.50, 0.56, 0.82), BODY, ry_deg=sx * -6.0)
    builder.add_box_on_ground(0.0, 0.0, 1.80, (1.44, 0.80, 0.42), STRUCTURE)
    builder.add_slope_box(0.0, -0.28, 1.76, (0.60, 0.34), (0.48, 0.26), 0.44, BODY)
    builder.add_slope_box(0.0, 0.02, 2.22, (1.72, 0.96), (2.10, 1.14), 1.54, BODY, shift_y=-0.04)
    builder.add_slope_box(0.0, -0.34, 2.40, (1.26, 0.56), (1.00, 0.46), 1.18, BODY)
    builder.add_box_on_ground(0.0, 0.08, 3.68, (1.18, 0.86, 0.52), STRUCTURE)
    builder.add_box_on_ground(0.0, -0.04, 3.68, (0.68, 0.62, 0.56), BODY)
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 0.24, 0.04, 4.24, (0.12, 0.16, 0.26), STRUCTURE)
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 1.32, 0.00, 3.20, (0.56, 0.88, 0.86), BODY)
        builder.add_box_on_ground(sx * 1.34, -0.10, 3.52, (0.48, 1.04, 0.46), STRUCTURE)
        builder.add_prism_y((sx * 1.24, -0.78, 3.74), 0.10, 0.10, 0.54, 8, STRUCTURE)
        builder.add_prism_y((sx * 1.44, -0.78, 3.74), 0.10, 0.10, 0.54, 8, STRUCTURE)
        builder.add_prism_y((sx * 1.34, -1.01, 3.74), 0.20, 0.12, 0.08, 8, ACCENT)
        builder.add_box_on_ground(sx * 1.24, -0.08, 2.26, (0.46, 0.68, 0.90), BODY)
        builder.add_prism_y((sx * 1.24, -0.58, 2.48), 0.11, 0.11, 0.60, 8, STRUCTURE)
    builder.add_box((0.0, -0.35, 3.94), (0.52, 0.08, 0.16), ACCENT)
    builder.add_box((0.0, -0.62, 3.12), (0.54, 0.08, 0.16), ACCENT)
    builder.add_box_on_ground(0.0, +0.76, 2.30, (1.16, 0.58, 1.26), STRUCTURE)
    builder.add_prism_y((0.0, +0.96, 2.94), 0.40, 0.40, 0.22, 8, ACCENT)
    for sx in (-1.0, 1.0):
        builder.add_box((sx * 0.36, +0.98, 2.36), (0.20, 0.16, 0.22), ACCENT)


ASSETS = [
    ("crate", build_crate, 1.00, ACCENT),
    ("ramp", build_ramp, 2.00, ACCENT),
    ("pillar", build_pillar, 8.00, ACCENT),
    ("trooper", build_trooper, 1.80, ACCENT),
    ("mech", build_mech, 3.00, ACCENT),
    ("turret_base", build_turret_base, 0.55, ACCENT_CYAN),
    ("turret_pulse", build_turret_pulse, 1.35, ACCENT_BLUE),
    ("turret_flak", build_turret_flak, 1.50, ACCENT_AMBER),
    ("turret_rail", build_turret_rail, 1.35, ACCENT_CYAN),
    ("healing_beacon", build_healing_beacon, 2.40, ACCENT_EMERALD),
    ("outpost_relay", build_outpost_relay, 4.50, ACCENT_CYAN),
    ("outpost_vault_core", build_outpost_vault_core, 4.00, ACCENT_ORANGE),
    ("boss", build_boss, 4.50, ACCENT_CRIMSON),
]


# ---------------------------------------------------------------------------
# Export.
# ---------------------------------------------------------------------------
def export_glb(filepath, obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj

    kwargs = {
        "filepath": filepath,
        "export_format": "GLB",
        "use_selection": True,
        "export_yup": True,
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


def generate_one(asset_name, build, expected_height, accent_spec, output_dir):
    reset_scene()

    builder = MeshBuilder()
    build(builder)
    obj = builder.build(asset_name)

    for material in make_materials(asset_name, accent_spec):
        obj.data.materials.append(material)

    corners = [obj.matrix_world @ v.co for v in obj.data.vertices]
    lo = [min(c[i] for c in corners) for i in range(3)]
    hi = [max(c[i] for c in corners) for i in range(3)]

    filepath = os.path.join(output_dir, asset_name + ".glb")
    export_glb(filepath, obj)

    size = os.path.getsize(filepath)
    print(
        "  {:<20} blender bounds x[{:+.3f} {:+.3f}] y[{:+.3f} {:+.3f}] z[{:+.3f} {:+.3f}] "
        "(height {:.2f} m, expected {:.2f})".format(
            asset_name, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], hi[2] - lo[2], expected_height
        )
    )
    print("  {:<20} wrote {} ({} bytes, {} verts, {} faces, {} materials)".format(
        asset_name, filepath, size, len(obj.data.vertices), len(obj.data.polygons), len(obj.data.materials)))
    return filepath, size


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
        repo_root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
        out_dir = os.path.join(repo_root, "Data", "Source")
    return os.path.abspath(out_dir)


def main():
    output_dir = parse_args(list(sys.argv))
    os.makedirs(output_dir, exist_ok=True)

    print("generate_assets: blender {}".format(bpy.app.version_string))
    print("generate_assets: writing .glb into {}".format(output_dir))

    for asset_name, build, expected_height, accent_spec in ASSETS:
        filepath, size = generate_one(asset_name, build, expected_height, accent_spec, output_dir)
        if size < 512:
            raise SystemExit("{} looks empty ({} bytes)".format(filepath, size))

    print("generate_assets: {} assets written".format(len(ASSETS)))


if __name__ == "__main__":
    main()
