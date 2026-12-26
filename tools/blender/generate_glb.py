#!/usr/bin/env python3
"""Generate the Nations Revenge primitive & M3 art as glTF 2.0 binaries (.glb)
without requiring Blender.

Usage:

    python3 tools/blender/generate_glb.py [--out DIR]

The default output directory is <repo>/Data/Source.

This script implements the exact same MeshBuilder, Blender Z-up / -Y-front
authoring convention, Z-up -> Y-up swizzle, flat-shaded normals, box UVs,
PBR + emissiveFactor materials, and deterministic 3-slot primitive ordering
([0]=body, [1]=structure, [2]=accent) as tools/blender/generate_assets.py.
"""

import argparse
import json
import math
import os
import struct
import sys

# ---------------------------------------------------------------------------
# Palette. glTF baseColorFactor and emissiveFactor are linear RGB(A).
# ---------------------------------------------------------------------------
BODY = ("body", (0.200, 0.260, 0.360, 1.0), 0.30, 0.55, None, 0.0)
STRUCTURE = ("structure", (0.045, 0.050, 0.060, 1.0), 0.75, 0.40, None, 0.0)
ACCENT = ("accent", (0.020, 0.150, 0.300, 1.0), 0.00, 0.30, (0.15, 0.75, 1.0), 4.0)

# Per-asset accent colour overrides (all still emit slot 2 as <asset>_accent).
ACCENT_BLUE = ("accent", (0.020, 0.140, 0.340, 1.0), 0.00, 0.25, (0.12, 0.62, 1.00), 4.0)
ACCENT_AMBER = ("accent", (0.300, 0.130, 0.015, 1.0), 0.00, 0.28, (1.00, 0.58, 0.06), 4.0)
ACCENT_CYAN = ("accent", (0.015, 0.220, 0.300, 1.0), 0.00, 0.22, (0.08, 0.92, 1.00), 4.0)
ACCENT_EMERALD = ("accent", (0.020, 0.260, 0.090, 1.0), 0.00, 0.22, (0.10, 1.00, 0.42), 4.0)
ACCENT_ORANGE = ("accent", (0.320, 0.100, 0.020, 1.0), 0.00, 0.25, (1.00, 0.42, 0.08), 4.0)
ACCENT_CRIMSON = ("accent", (0.320, 0.025, 0.025, 1.0), 0.00, 0.25, (1.00, 0.12, 0.12), 4.0)

# Deterministic slot indices: 0 = body, 1 = structure, 2 = accent.
KIND_SLOT = {
    "body": 0,
    "structure": 1,
    "accent": 2,
}


# ---------------------------------------------------------------------------
# Mesh building (in Blender coordinates: +Z up, -Y front, +X right).
# ---------------------------------------------------------------------------
class MeshBuilder:
    """Accumulates flat-shaded primitives into one mesh with deterministic 3-slot materials."""

    def __init__(self):
        self.vertices = []
        self.faces = []
        self.face_materials = []

    def _slot(self, kind):
        return KIND_SLOT[kind[0]]

    def add_box(self, center, size, kind):
        """Axis-aligned box centred on 'center' with full extents 'size'."""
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
        """Same as add_box, positioned by the Z of its bottom face."""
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
            # Rotate X
            y1 = ly * cx_r - lz * sx
            z1 = ly * sx + lz * cx_r
            x1 = lx
            # Rotate Y
            x2 = x1 * cy_r + z1 * sy
            z2 = -x1 * sy + z1 * cy_r
            y2 = y1
            # Rotate Z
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
                (x - hbx, y - hby, z_base),             # 0
                (x + hbx, y - hby, z_base),             # 1
                (x + hbx, y + hby, z_base),             # 2
                (x - hbx, y + hby, z_base),             # 3
                (x - htx, y + shift_y - hty, z_top),    # 4
                (x + htx, y + shift_y - hty, z_top),    # 5
                (x + htx, y + shift_y + hty, z_top),    # 6
                (x - htx, y + shift_y + hty, z_top),    # 7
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
        """Ramp: flat on Z = 0, rising to 'height' towards -Y (engine +Z)."""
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
        y_front = cy - hy  # -Y in Blender = +Z in engine
        y_back = cy + hy   # +Y in Blender = -Z in engine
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
    # Cross-brace ribs on sides.
    builder.add_box((0.0, 0.0, 0.50), (0.98, 0.24, 0.10), STRUCTURE)
    builder.add_box((0.0, 0.0, 0.50), (0.24, 0.98, 0.10), STRUCTURE)
    # Faction mark on front (-Y) and rear (+Y) + top status strip.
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
    # Boots & legs
    for x in (-0.12, 0.12):
        builder.add_box_on_ground(x, -0.02, 0.00, (0.20, 0.26, 0.14), STRUCTURE)  # boots
        builder.add_box_on_ground(x, 0.00, 0.14, (0.18, 0.22, 0.76), BODY)       # legs
        builder.add_box_on_ground(x, -0.10, 0.46, (0.14, 0.06, 0.14), STRUCTURE) # knee guard
    # Waist belt & torso + chest plate
    builder.add_box_on_ground(0.0, 0.0, 0.88, (0.48, 0.28, 0.10), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 0.96, (0.50, 0.28, 0.56), BODY)
    builder.add_slope_box(0.0, -0.02, 1.08, (0.44, 0.30), (0.36, 0.24), 0.40, BODY)
    # Shoulder pauldrons & arms
    for x in (-0.32, 0.32):
        builder.add_box_on_ground(x, 0.0, 1.32, (0.14, 0.20, 0.18), STRUCTURE)  # pauldron
        builder.add_box_on_ground(x, 0.0, 0.90, (0.14, 0.17, 0.44), BODY)       # arms
    # Head & helmet crest
    builder.add_box_on_ground(0.0, 0.0, 1.52, (0.26, 0.26, 0.28), BODY)
    builder.add_box_on_ground(0.0, 0.02, 1.74, (0.10, 0.22, 0.06), STRUCTURE)
    # Visor on -Y face (max engine Z = +0.17)
    builder.add_box((0.0, -0.145, 1.65), (0.20, 0.05, 0.10), ACCENT)
    # Jetpack on +Y (back) face (min engine Z = -0.34)
    builder.add_box_on_ground(0.0, 0.24, 1.02, (0.40, 0.20, 0.44), STRUCTURE)
    for x in (-0.11, 0.11):
        builder.add_box((x, 0.24, 0.98), (0.10, 0.10, 0.08), ACCENT)


def build_mech(builder):
    """3.00 m heavy armored mech, feet on origin, facing -Y (engine +Z)."""
    for x in (-0.34, 0.34):
        builder.add_box_on_ground(x, -0.04, 0.00, (0.44, 0.64, 0.18), STRUCTURE)  # feet
        builder.add_box_on_ground(x, 0.00, 0.18, (0.30, 0.34, 0.92), BODY)        # shins
        builder.add_box_on_ground(x, -0.14, 0.58, (0.26, 0.12, 0.24), STRUCTURE)  # knee armor
    builder.add_box_on_ground(0.0, 0.0, 1.10, (1.00, 0.48, 0.32), STRUCTURE)      # hip block
    builder.add_box_on_ground(0.0, 0.0, 1.42, (1.10, 0.56, 0.88), BODY)           # torso
    builder.add_slope_box(0.0, -0.04, 1.56, (0.94, 0.56), (0.76, 0.42), 0.68, BODY)
    for x in (-0.73, 0.73):
        builder.add_box_on_ground(x, 0.0, 2.00, (0.36, 0.50, 0.44), BODY)         # shoulders
        builder.add_box_on_ground(x, 0.0, 1.30, (0.28, 0.36, 0.70), STRUCTURE)    # gun pods
        builder.add_prism_y((x, -0.18, 1.55), 0.07, 0.07, 0.34, 6, STRUCTURE)     # forward barrels
    builder.add_box_on_ground(0.0, 0.0, 2.30, (0.30, 0.30, 0.08), STRUCTURE)      # neck
    builder.add_box_on_ground(0.0, 0.0, 2.38, (0.50, 0.44, 0.52), BODY)           # head
    builder.add_box_on_ground(0.16, 0.06, 2.90, (0.16, 0.16, 0.10), STRUCTURE)    # antenna
    # Sensor slit on -Y face
    builder.add_box((0.0, -0.235, 2.62), (0.36, 0.05, 0.20), ACCENT)
    # Thruster block on +Y (back) face
    builder.add_box_on_ground(0.0, 0.42, 1.50, (0.70, 0.28, 0.70), STRUCTURE)
    for x in (-0.20, 0.20):
        builder.add_box((x, 0.42, 1.44), (0.16, 0.16, 0.12), ACCENT)


def build_turret_base(builder):
    """2.80 x 0.55 x 2.80 m stepped octagonal armored socket pad + corner struts + glowing ring."""
    # Octagonal stepped armored plinth
    builder.add_frustum(0.0, 0.0, 0.00, 1.36, 1.36, 1.24, 1.24, 0.18, 8, STRUCTURE, 22.5)
    # 4 heavy corner anchor struts reaching exact +/-1.40 m
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.18, sy * 1.18, 0.00, (0.44, 0.44, 0.22), STRUCTURE)
            builder.add_slope_box(sx * 1.04, sy * 1.04, 0.20, (0.36, 0.36), (0.24, 0.24), 0.14, BODY)
    # Stepped octagonal upper deck
    builder.add_frustum(0.0, 0.0, 0.18, 1.12, 1.12, 0.94, 0.94, 0.22, 8, BODY, 22.5)
    # Glowing socket ring
    builder.add_frustum(0.0, 0.0, 0.38, 0.80, 0.80, 0.78, 0.78, 0.08, 8, ACCENT, 22.5)
    # Central armored turret mount collar (top at Z=0.55)
    builder.add_frustum(0.0, 0.0, 0.40, 0.68, 0.68, 0.64, 0.64, 0.15, 8, STRUCTURE, 22.5)
    # Directional front chevron (+Z) and rear power conduit (-Z)
    builder.add_box_on_ground(0.0, -1.18, 0.14, (0.46, 0.14, 0.10), ACCENT)
    builder.add_box_on_ground(0.0, +1.18, 0.12, (0.40, 0.24, 0.14), STRUCTURE)


def build_turret_pulse(builder):
    """Armored swivel head + twin rapid-fire barrels + blue targeting visor."""
    # Swivel neck pedestal
    builder.add_frustum(0.0, 0.0, 0.00, 0.46, 0.46, 0.40, 0.40, 0.26, 8, STRUCTURE, 22.5)
    builder.add_box_on_ground(0.0, 0.0, 0.24, (1.02, 0.88, 0.22), STRUCTURE)
    # Main sloped armored swivel hull
    builder.add_slope_box(0.0, 0.02, 0.46, (1.12, 0.98), (0.90, 0.82), 0.60, BODY, shift_y=0.05)
    builder.add_slope_box(0.0, 0.06, 1.06, (0.86, 0.74), (0.64, 0.56), 0.20, BODY)
    # Side twin ammo hoppers
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 0.61, 0.06, 0.48, (0.22, 0.64, 0.44), BODY)
        builder.add_box_on_ground(sx * 0.56, 0.06, 0.44, (0.14, 0.72, 0.10), STRUCTURE)
    # Rear counterweight / power pack (extends to Y=+0.75 -> engine Z=-0.75)
    builder.add_box_on_ground(0.0, +0.55, 0.46, (0.76, 0.40, 0.52), STRUCTURE)
    # Twin rapid-fire barrels extending forward to Y=-1.35 -> engine Z=+1.35
    for x in (-0.23, 0.23):
        builder.add_prism_y((x, -0.82, 0.70), 0.085, 0.085, 1.06, 8, STRUCTURE)
        builder.add_prism_y((x, -0.58, 0.70), 0.120, 0.120, 0.44, 8, BODY)
        builder.add_prism_y((x, -1.30, 0.70), 0.105, 0.105, 0.10, 8, STRUCTURE)
        builder.add_prism_y((x, -1.21, 0.70), 0.098, 0.098, 0.05, 8, ACCENT)
    # Top sensor pod (reaches Z=1.35)
    builder.add_box_on_ground(0.0, -0.18, 1.24, (0.34, 0.28, 0.11), STRUCTURE)
    # Blue targeting visor on front (-Y)
    builder.add_box((0.0, -0.45, 0.96), (0.64, 0.12, 0.14), ACCENT)
    builder.add_box((0.0, -0.31, 1.29), (0.24, 0.06, 0.07), ACCENT)


def build_turret_flak(builder):
    """Wide heavy gun-shield head + quad mortar/flak tubes + amber accent stripes."""
    # Heavy swivel base
    builder.add_frustum(0.0, 0.0, 0.00, 0.56, 0.56, 0.50, 0.50, 0.28, 8, STRUCTURE, 22.5)
    # Armored gun cradle
    builder.add_box_on_ground(0.0, 0.06, 0.28, (1.16, 0.96, 0.88), BODY)
    # Wide front gun-shield + angled side blast wings (total X span [-1.00, +1.00])
    builder.add_box_on_ground(0.0, -0.44, 0.30, (1.12, 0.14, 1.00), BODY)
    builder.add_box_on_ground(0.0, -0.48, 0.28, (1.16, 0.08, 0.16), STRUCTURE)
    for sx in (-1.0, 1.0):
        builder.add_angled_box((sx * 0.76, -0.28, 0.80), (0.56, 0.14, 0.96), BODY, rz_deg=sx * 24.0)
        builder.add_angled_box((sx * 0.76, -0.28, 0.80), (0.58, 0.16, 0.12), STRUCTURE, rz_deg=sx * 24.0)
        # Amber accent stripes on gun-shield wings
        builder.add_angled_box((sx * 0.74, -0.34, 1.06), (0.38, 0.06, 0.10), ACCENT, rz_deg=sx * 24.0)
        builder.add_angled_box((sx * 0.74, -0.34, 0.56), (0.38, 0.06, 0.10), ACCENT, rz_deg=sx * 24.0)
    # Heavy rear breech & autoloader drum (reaches Y=+0.85 -> engine Z=-0.85)
    builder.add_box_on_ground(0.0, +0.58, 0.34, (0.98, 0.54, 0.78), STRUCTURE)
    # Quad mortar/flak tubes (2x2 cluster reaching Y=-1.10 -> engine Z=+1.10)
    for x in (-0.28, 0.28):
        for z in (0.62, 1.00):
            builder.add_prism_y((x, -0.70, z), 0.115, 0.115, 0.80, 8, STRUCTURE)
            builder.add_prism_y((x, -1.04, z), 0.145, 0.145, 0.12, 8, STRUCTURE)
    # Top armored rangefinder pod (top at Z=1.50)
    builder.add_box_on_ground(0.0, -0.10, 1.30, (0.62, 0.52, 0.20), BODY)
    builder.add_box((0.0, -0.36, 1.41), (0.42, 0.06, 0.10), ACCENT)


def build_turret_rail(builder):
    """Sleek sloped turret housing + elongated 2.6 m twin-rail barrel + cyan capacitor coils."""
    # Low-profile swivel ring
    builder.add_frustum(0.0, 0.0, 0.00, 0.48, 0.48, 0.44, 0.44, 0.24, 8, STRUCTURE, 22.5)
    # Sleek sloped armored turret housing (X span [-0.75, +0.75])
    builder.add_slope_box(0.0, 0.12, 0.24, (1.50, 1.36), (1.02, 1.12), 0.54, BODY, shift_y=0.10)
    builder.add_slope_box(0.0, 0.22, 0.78, (0.96, 1.06), (0.66, 0.78), 0.30, BODY, shift_y=0.12)
    # Rear capacitor fin & stabilizer (back to Y=+0.90 -> engine Z=-0.90, top Z=1.35)
    builder.add_box_on_ground(0.0, +0.62, 0.36, (0.58, 0.56, 0.72), STRUCTURE)
    builder.add_box_on_ground(0.0, +0.52, 1.08, (0.28, 0.52, 0.27), STRUCTURE)
    # Elongated 2.60 m twin-rail barrel (Y from +0.30 to -2.30 -> engine Z=[-0.30, +2.30])
    for x in (-0.15, 0.15):
        builder.add_box((x, -1.00, 0.72), (0.10, 2.60, 0.16), STRUCTURE)
        builder.add_box((x, -0.78, 0.72), (0.13, 0.80, 0.20), BODY)
    # Structural cross-clamps bridging twin rails
    for cy in (-0.65, -1.25, -1.85, -2.24):
        builder.add_box((0.0, cy, 0.72), (0.44, 0.10, 0.22), STRUCTURE)
    # Cyan capacitor coils along the 2.6 m twin rails + rear capacitor bank + optic slit
    for cy in (-0.82, -1.12, -1.42, -1.72, -2.02):
        builder.add_box((0.0, cy, 0.72), (0.24, 0.10, 0.19), ACCENT)
    builder.add_box((0.0, -0.44, 0.94), (0.46, 0.08, 0.10), ACCENT)
    for sx in (-1.0, 1.0):
        builder.add_box((sx * 0.31, +0.62, 0.74), (0.06, 0.38, 0.36), ACCENT)


def build_healing_beacon(builder):
    """3-legged tripod stabilizer + central emitter column + hovering emerald-accent core crystal."""
    # Central base socket
    builder.add_frustum(0.0, 0.0, 0.00, 0.36, 0.36, 0.30, 0.30, 0.22, 6, STRUCTURE, 0.0)
    # 3 tripod legs at 0, 120, 240 deg (0 deg points toward -Y = engine +Z)
    tilt_deg = math.degrees(math.atan2(0.48, 0.76))
    for i in range(3):
        deg = i * 120.0
        rad = math.radians(deg)
        # In Blender XY where 0 deg is -Y (front): dx = sin(rad), dy = -cos(rad)
        dx, dy = math.sin(rad), -math.cos(rad)
        # Foot pad on ground
        builder.add_frustum(dx * 0.75, dy * 0.75, 0.00, 0.15, 0.15, 0.12, 0.12, 0.12, 6, STRUCTURE, deg)
        # Angled tripod stabilizer strut from foot (r=0.72, z=0.08) inward/up to collar (r=0.22, z=0.84)
        mid_r = 0.47
        builder.add_angled_box(
            (dx * mid_r, dy * mid_r, 0.46),
            (0.14, 0.14, 0.90),
            BODY,
            rx_deg=-tilt_deg,
            rz_deg=deg,
        )
    # Central emitter column & collar
    builder.add_frustum(0.0, 0.0, 0.22, 0.28, 0.28, 0.22, 0.22, 1.20, 6, BODY, 0.0)
    builder.add_frustum(0.0, 0.0, 0.76, 0.34, 0.34, 0.34, 0.34, 0.16, 6, STRUCTURE, 0.0)
    builder.add_frustum(0.0, 0.0, 1.38, 0.36, 0.36, 0.30, 0.30, 0.14, 6, STRUCTURE, 0.0)
    builder.add_frustum(0.0, 0.0, 1.50, 0.28, 0.28, 0.26, 0.26, 0.05, 6, ACCENT, 0.0)
    # 3 upward emitter cradle prongs around the crystal
    for i in range(3):
        deg = i * 120.0 + 60.0
        rad = math.radians(deg)
        dx, dy = math.sin(rad), -math.cos(rad)
        builder.add_box_on_ground(dx * 0.32, dy * 0.32, 1.46, (0.09, 0.09, 0.62), STRUCTURE)
    # Hovering emerald-accent core crystal (double hexagonal pyramid Z: 1.66..2.40)
    builder.add_frustum(0.0, 0.0, 1.66, 0.00, 0.00, 0.24, 0.24, 0.37, 6, ACCENT, 0.0)
    builder.add_frustum(0.0, 0.0, 2.03, 0.24, 0.24, 0.00, 0.00, 0.37, 6, ACCENT, 0.0)


def build_outpost_relay(builder):
    """2.40 x 4.50 x 2.40 m exposed comms/cache spire with sloped fins & bright top beacon."""
    # Heavy anchor plinth & 4 corner clamps reaching exact +/-1.20 m
    builder.add_frustum(0.0, 0.0, 0.00, 1.06, 1.06, 0.96, 0.96, 0.38, 8, STRUCTURE, 22.5)
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.02, sy * 1.02, 0.00, (0.36, 0.36, 0.30), STRUCTURE)
    # Core comms/cache housing
    builder.add_frustum(0.0, 0.0, 0.38, 0.86, 0.86, 0.60, 0.60, 2.22, 8, BODY, 22.5)
    # 4 sloped stabilizer fins along +/-X and +/-Y
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        if dx != 0:
            builder.add_slope_box(dx * 0.72, 0.0, 0.38, (0.88, 0.20), (0.32, 0.14), 2.65, BODY)
            builder.add_box_on_ground(dx * 0.78, 0.0, 0.55, (0.06, 0.24, 1.60), ACCENT)
        else:
            builder.add_slope_box(0.0, dy * 0.72, 0.38, (0.20, 0.88), (0.14, 0.32), 2.65, BODY)
            builder.add_box_on_ground(0.0, dy * 0.78, 0.55, (0.24, 0.06, 1.60), ACCENT)
    # Mid structural collar & upper mast
    builder.add_frustum(0.0, 0.0, 2.55, 0.66, 0.66, 0.52, 0.52, 0.22, 8, STRUCTURE, 22.5)
    builder.add_frustum(0.0, 0.0, 2.77, 0.24, 0.24, 0.14, 0.14, 1.32, 6, STRUCTURE, 0.0)
    # Transceiver crossbars
    builder.add_box_on_ground(0.0, 0.0, 3.30, (1.10, 0.12, 0.10), STRUCTURE)
    builder.add_box_on_ground(0.0, 0.0, 3.74, (0.12, 0.90, 0.10), STRUCTURE)
    # Bright top beacon (4.05..4.50)
    builder.add_frustum(0.0, 0.0, 4.05, 0.24, 0.24, 0.28, 0.28, 0.25, 6, ACCENT, 0.0)
    builder.add_frustum(0.0, 0.0, 4.30, 0.28, 0.28, 0.00, 0.00, 0.20, 6, ACCENT, 0.0)


def build_outpost_vault_core(builder):
    """3.20 x 4.00 x 3.20 m heavy armored reactor core with reinforced ribs & glowing core chamber."""
    # Heavy foundation + 4 corner buttress pads reaching exact +/-1.60 m
    builder.add_frustum(0.0, 0.0, 0.00, 1.48, 1.48, 1.38, 1.38, 0.50, 8, STRUCTURE, 22.5)
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.35, sy * 1.35, 0.00, (0.50, 0.50, 0.45), STRUCTURE)
    # Lower containment ring
    builder.add_frustum(0.0, 0.0, 0.50, 1.30, 1.30, 1.16, 1.16, 0.85, 8, BODY, 22.5)
    # Exposed glowing central reactor core chamber + flux rings
    builder.add_frustum(0.0, 0.0, 1.35, 0.76, 0.76, 0.76, 0.76, 1.30, 8, ACCENT, 22.5)
    for z in (1.65, 2.00, 2.35):
        builder.add_frustum(0.0, 0.0, z - 0.06, 0.90, 0.90, 0.90, 0.90, 0.12, 8, STRUCTURE, 22.5)
    # 4 massive reinforced corner ribs framing the core chamber
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            builder.add_box_on_ground(sx * 1.18, sy * 1.18, 0.45, (0.36, 0.36, 3.10), STRUCTURE)
            builder.add_box_on_ground(sx * 1.02, sy * 1.02, 0.60, (0.44, 0.44, 2.80), BODY)
    # Upper containment ring & armored cap (top at Z=4.00)
    builder.add_frustum(0.0, 0.0, 2.65, 1.16, 1.16, 1.28, 1.28, 0.90, 8, BODY, 22.5)
    builder.add_frustum(0.0, 0.0, 3.55, 1.06, 1.06, 0.74, 0.74, 0.35, 8, STRUCTURE, 22.5)
    builder.add_frustum(0.0, 0.0, 3.88, 0.50, 0.50, 0.44, 0.44, 0.12, 8, ACCENT, 22.5)


def build_boss(builder):
    """4.50 m towering Dreadnought Boss mech: splayed legs, broad torso, twin shoulder cannons, crimson visor & reactor."""
    # Heavy splayed armored feet (Y=0.00..0.28)
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 0.68, -0.06, 0.00, (0.68, 0.92, 0.28), STRUCTURE)
        # Splayed lower & upper leg armor
        builder.add_angled_box((sx * 0.62, 0.02, 0.66), (0.46, 0.52, 0.84), BODY, ry_deg=sx * -6.0)
        builder.add_box_on_ground(sx * 0.60, -0.26, 0.88, (0.40, 0.18, 0.36), STRUCTURE)  # knee shield
        builder.add_angled_box((sx * 0.52, 0.00, 1.44), (0.50, 0.56, 0.82), BODY, ry_deg=sx * -6.0)
    # Massive waist / pelvis block
    builder.add_box_on_ground(0.0, 0.0, 1.80, (1.44, 0.80, 0.42), STRUCTURE)
    builder.add_slope_box(0.0, -0.28, 1.76, (0.60, 0.34), (0.48, 0.26), 0.44, BODY)
    # Broad Dreadnought torso & V-prow chest armor
    builder.add_slope_box(0.0, 0.02, 2.22, (1.72, 0.96), (2.10, 1.14), 1.54, BODY, shift_y=-0.04)
    builder.add_slope_box(0.0, -0.34, 2.40, (1.26, 0.56), (1.00, 0.46), 1.18, BODY)
    # Towering armored collar & recessed head + command horns (top at Z=4.50)
    builder.add_box_on_ground(0.0, 0.08, 3.68, (1.18, 0.86, 0.52), STRUCTURE)
    builder.add_box_on_ground(0.0, -0.04, 3.68, (0.68, 0.62, 0.56), BODY)
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 0.24, 0.04, 4.24, (0.12, 0.16, 0.26), STRUCTURE)
    # Twin shoulder pauldrons & twin shoulder cannon pods (X span [-1.60, +1.60], front barrels to Z=+1.05)
    for sx in (-1.0, 1.0):
        builder.add_box_on_ground(sx * 1.32, 0.00, 3.20, (0.56, 0.88, 0.86), BODY)
        builder.add_box_on_ground(sx * 1.34, -0.10, 3.52, (0.48, 1.04, 0.46), STRUCTURE)
        builder.add_prism_y((sx * 1.24, -0.78, 3.74), 0.10, 0.10, 0.54, 8, STRUCTURE)
        builder.add_prism_y((sx * 1.44, -0.78, 3.74), 0.10, 0.10, 0.54, 8, STRUCTURE)
        builder.add_prism_y((sx * 1.34, -1.01, 3.74), 0.20, 0.12, 0.08, 8, ACCENT)
        # Heavy forearm siege gauntlets
        builder.add_box_on_ground(sx * 1.24, -0.08, 2.26, (0.46, 0.68, 0.90), BODY)
        builder.add_prism_y((sx * 1.24, -0.58, 2.48), 0.11, 0.11, 0.60, 8, STRUCTURE)
    # Crimson visor & chest core slit on front (-Y)
    builder.add_box((0.0, -0.35, 3.94), (0.52, 0.08, 0.16), ACCENT)
    builder.add_box((0.0, -0.62, 3.12), (0.54, 0.08, 0.16), ACCENT)
    # Massive back reactor housing (back to Y=+1.05 -> engine Z=-1.05) + glowing crimson core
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
# Pure-Python glTF 2.0 binary (.glb) writer.
# ---------------------------------------------------------------------------
GLB_MAGIC = 0x46546C67
GLB_VERSION = 2
CHUNK_JSON = 0x4E4F534A
CHUNK_BIN = 0x004E4942

ARRAY_BUFFER = 34962
ELEMENT_ARRAY_BUFFER = 34963
COMPONENT_UNSIGNED_SHORT = 5123
COMPONENT_UNSIGNED_INT = 5125
COMPONENT_FLOAT = 5126


def _to_gltf_yup(v):
    """Blender (x, y, z) [Z-up, -Y front] -> glTF (x, z, -y) [Y-up, +Z front]."""
    return (v[0], v[2], -v[1])


def _newell_normal(pts):
    nx = ny = nz = 0.0
    n = len(pts)
    for i in range(n):
        x1, y1, z1 = pts[i]
        x2, y2, z2 = pts[(i + 1) % n]
        nx += (y1 - y2) * (z1 + z2)
        ny += (z1 - z2) * (x1 + x2)
        nz += (x1 - x2) * (y1 + y2)
    length = math.sqrt(nx * nx + ny * ny + nz * nz)
    if length > 1e-12:
        return (nx / length, ny / length, nz / length)
    return (0.0, 1.0, 0.0)


def _box_uv(point, normal):
    axis = max(range(3), key=lambda i: abs(normal[i]))
    u_axis, v_axis = ((1, 2), (0, 2), (0, 1))[axis]
    if normal[axis] < 0.0:
        u_axis, v_axis = v_axis, u_axis
    return (point[u_axis] * 0.5, point[v_axis] * 0.5)


def _make_gltf_material(asset_name, spec):
    kind_name, base_color, metallic, roughness, emission_color, emission_strength = spec
    mat = {
        "name": "{}_{}".format(asset_name, kind_name),
        "doubleSided": True,
        "pbrMetallicRoughness": {
            "baseColorFactor": [float(c) for c in base_color],
            "metallicFactor": float(metallic),
            "roughnessFactor": float(roughness),
        },
    }
    if emission_color is not None:
        mat["emissiveFactor"] = [float(c) for c in emission_color]
        mat["extensions"] = {
            "KHR_materials_emissive_strength": {
                "emissiveStrength": float(emission_strength),
            }
        }
    return mat


def write_glb(asset_name, builder, accent_spec, filepath):
    """Serialize MeshBuilder to a glTF 2.0 .glb with deterministic slots [0]=body, [1]=structure, [2]=accent."""
    gltf_verts = [_to_gltf_yup(v) for v in builder.vertices]

    # Group faces strictly into slots 0, 1, 2.
    slot_faces = {0: [], 1: [], 2: []}
    for face, slot in zip(builder.faces, builder.face_materials):
        slot_faces[slot].append(face)

    for slot in (0, 1, 2):
        if not slot_faces[slot]:
            raise RuntimeError("Asset '{}' is missing geometry for material slot {}".format(asset_name, slot))

    bin_data = bytearray()
    buffer_views = []
    accessors = []
    primitives = []

    def append_bytes(raw_bytes, target):
        while len(bin_data) % 4 != 0:
            bin_data.append(0)
        offset = len(bin_data)
        bin_data.extend(raw_bytes)
        bv_idx = len(buffer_views)
        buffer_views.append(
            {
                "buffer": 0,
                "byteOffset": offset,
                "byteLength": len(raw_bytes),
                "target": target,
            }
        )
        return bv_idx

    for slot in (0, 1, 2):
        positions = []
        normals = []
        uvs = []
        indices = []

        for face in slot_faces[slot]:
            pts = [gltf_verts[vi] for vi in face]
            normal = _newell_normal(pts)
            base_idx = len(positions)
            for p in pts:
                positions.append(p)
                normals.append(normal)
                uvs.append(_box_uv(p, normal))
            for k in range(1, len(pts) - 1):
                indices.extend((base_idx, base_idx + k, base_idx + k + 1))

        count = len(positions)
        lo = [min(p[a] for p in positions) for a in range(3)]
        hi = [max(p[a] for p in positions) for a in range(3)]

        pos_bytes = struct.pack("<{}f".format(count * 3), *[c for p in positions for c in p])
        nrm_bytes = struct.pack("<{}f".format(count * 3), *[c for n in normals for c in n])
        uv_bytes = struct.pack("<{}f".format(count * 2), *[c for uv in uvs for c in uv])

        if count <= 65535:
            idx_comp = COMPONENT_UNSIGNED_SHORT
            idx_bytes = struct.pack("<{}H".format(len(indices)), *indices)
        else:
            idx_comp = COMPONENT_UNSIGNED_INT
            idx_bytes = struct.pack("<{}I".format(len(indices)), *indices)

        pos_bv = append_bytes(pos_bytes, ARRAY_BUFFER)
        nrm_bv = append_bytes(nrm_bytes, ARRAY_BUFFER)
        uv_bv = append_bytes(uv_bytes, ARRAY_BUFFER)
        idx_bv = append_bytes(idx_bytes, ELEMENT_ARRAY_BUFFER)

        pos_acc = len(accessors)
        accessors.append(
            {
                "bufferView": pos_bv,
                "componentType": COMPONENT_FLOAT,
                "count": count,
                "type": "VEC3",
                "min": [float(v) for v in lo],
                "max": [float(v) for v in hi],
            }
        )
        nrm_acc = len(accessors)
        accessors.append(
            {
                "bufferView": nrm_bv,
                "componentType": COMPONENT_FLOAT,
                "count": count,
                "type": "VEC3",
            }
        )
        uv_acc = len(accessors)
        accessors.append(
            {
                "bufferView": uv_bv,
                "componentType": COMPONENT_FLOAT,
                "count": count,
                "type": "VEC2",
            }
        )
        idx_acc = len(accessors)
        accessors.append(
            {
                "bufferView": idx_bv,
                "componentType": idx_comp,
                "count": len(indices),
                "type": "SCALAR",
            }
        )

        primitives.append(
            {
                "attributes": {
                    "POSITION": pos_acc,
                    "NORMAL": nrm_acc,
                    "TEXCOORD_0": uv_acc,
                },
                "indices": idx_acc,
                "material": slot,
            }
        )

    while len(bin_data) % 4 != 0:
        bin_data.append(0)

    document = {
        "asset": {
            "generator": "NationsRevenge generate_glb.py",
            "version": "2.0",
        },
        "extensionsUsed": ["KHR_materials_emissive_strength"],
        "scene": 0,
        "scenes": [{"name": "Scene", "nodes": [0]}],
        "nodes": [{"mesh": 0, "name": asset_name}],
        "materials": [
            _make_gltf_material(asset_name, BODY),
            _make_gltf_material(asset_name, STRUCTURE),
            _make_gltf_material(asset_name, accent_spec),
        ],
        "meshes": [{"name": asset_name, "primitives": primitives}],
        "accessors": accessors,
        "bufferViews": buffer_views,
        "buffers": [{"byteLength": len(bin_data)}],
    }

    json_bytes = json.dumps(document, separators=(",", ":")).encode("utf-8")
    while len(json_bytes) % 4 != 0:
        json_bytes += b" "

    total_length = 12 + 8 + len(json_bytes) + 8 + len(bin_data)
    with open(filepath, "wb") as handle:
        handle.write(struct.pack("<III", GLB_MAGIC, GLB_VERSION, total_length))
        handle.write(struct.pack("<II", len(json_bytes), CHUNK_JSON))
        handle.write(json_bytes)
        handle.write(struct.pack("<II", len(bin_data), CHUNK_BIN))
        handle.write(bin_data)

    return lo, hi


def main():
    parser = argparse.ArgumentParser(description="Generate Nations Revenge .glb assets (pure Python).")
    parser.add_argument("--out", default=None, help="Output directory (default: <repo>/Data/Source)")
    args = parser.parse_args()

    if args.out is None:
        repo_root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
        output_dir = os.path.join(repo_root, "Data", "Source")
    else:
        output_dir = os.path.abspath(args.out)

    os.makedirs(output_dir, exist_ok=True)
    print("generate_glb: writing .glb into {}".format(output_dir))

    for asset_name, build, expected_height, accent_spec in ASSETS:
        builder = MeshBuilder()
        build(builder)
        filepath = os.path.join(output_dir, asset_name + ".glb")
        write_glb(asset_name, builder, accent_spec, filepath)

        pts = [_to_gltf_yup(v) for v in builder.vertices]
        lo = [min(p[a] for p in pts) for a in range(3)]
        hi = [max(p[a] for p in pts) for a in range(3)]
        size = os.path.getsize(filepath)
        print(
            "  {:<20} engine bounds x[{:+.3f} {:+.3f}] y[{:+.3f} {:+.3f}] z[{:+.3f} {:+.3f}] "
            "(height {:.2f} m, expected {:.2f}) -> {} bytes".format(
                asset_name, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], hi[1] - lo[1], expected_height, size
            )
        )

    print("generate_glb: {} assets written".format(len(ASSETS)))


if __name__ == "__main__":
    sys.exit(main())
