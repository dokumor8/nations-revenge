#!/usr/bin/env python3
"""Check the exported .glb files against the game's asset conventions.

Usage:

    python3 tools/blender/verify_assets.py [--dir Data/Source]

This parses the JSON chunk of every .glb directly (no glTF library, no Blender)
and asserts the things the engine actually cares about:

  * the file is Y-up, i.e. the model stands on Y = 0 and its height is along Y
    rather than Z - this is what proves the Blender Z-up -> glTF Y-up swizzle
    happened and that the importer's X mirror does not need a rotation fixup;
  * the model faces +Z: the emissive visor is the frontmost geometry (max Z > 0)
    while the jetpack / thruster block is the rearmost (min Z < 0);
  * the emissive accent survived the export as an emissiveFactor;
  * the overall bounds match the size the level design assumes.

Exit code is non-zero if anything does not hold.
"""

import json
import os
import struct
import sys

GLB_MAGIC = 0x46546C67
CHUNK_JSON = 0x4E4F534A
CHUNK_BIN = 0x004E4942

TOLERANCE = 1.0e-3

# asset -> ((min X, max X), (min Y, max Y), (min Z, max Z))
EXPECTED_BOUNDS = {
    "crate": ((-0.50, 0.50), (0.00, 1.00), (-0.50, 0.50)),
    "ramp": ((-2.00, 2.00), (0.00, 2.00), (-4.00, 4.00)),
    "pillar": ((-0.50, 0.50), (0.00, 8.00), (-0.50, 0.50)),
    "trooper": ((-0.39, 0.39), (0.00, 1.80), (-0.34, 0.17)),
    "mech": ((-0.91, 0.91), (0.00, 3.00), (-0.56, 0.36)),
}

# asset -> (group that must be in front (+Z), group that must be behind (-Z))
EXPECTED_FACING = {
    "trooper": ("accent", "structure"),
    "mech": ("accent", "structure"),
}


def read_glb(path):
    with open(path, "rb") as handle:
        data = handle.read()

    if len(data) < 12:
        raise ValueError("file is too short to be a .glb")
    magic, version, total_length = struct.unpack_from("<III", data, 0)
    if magic != GLB_MAGIC:
        raise ValueError("bad magic 0x{:08x}, not a .glb".format(magic))
    if version != 2:
        raise ValueError("unsupported glTF version {}".format(version))
    if total_length != len(data):
        raise ValueError("header says {} bytes, file has {}".format(total_length, len(data)))

    document = None
    offset = 12
    while offset + 8 <= len(data):
        chunk_length, chunk_type = struct.unpack_from("<II", data, offset)
        chunk = data[offset + 8: offset + 8 + chunk_length]
        if chunk_type == CHUNK_JSON:
            document = json.loads(chunk.decode("utf-8"))
        offset += 8 + chunk_length + ((4 - chunk_length % 4) % 4)

    if document is None:
        raise ValueError("no JSON chunk")
    return document


def group_bounds(document, material_suffix):
    """Union of the POSITION accessor bounds of every primitive using the material.

    The exporter splits a mesh into one primitive per material and writes exact
    min/max into the POSITION accessor, so this needs no buffer decoding.
    """
    result = None
    for mesh in document.get("meshes", []):
        for primitive in mesh.get("primitives", []):
            material_index = primitive.get("material")
            if material_index is None:
                continue
            material = document["materials"][material_index]
            if not material.get("name", "").endswith(material_suffix):
                continue

            accessor = document["accessors"][primitive["attributes"]["POSITION"]]
            low, high = accessor["min"], accessor["max"]
            if result is None:
                result = [list(low), list(high)]
            else:
                result = [[min(a, b) for a, b in zip(result[0], low)], [max(a, b) for a, b in zip(result[1], high)]]
    return result


def close(a, b):
    return abs(a - b) <= TOLERANCE


def check_asset(path):
    name = os.path.splitext(os.path.basename(path))[0]
    document = read_glb(path)
    failures = []

    # A non-identity node transform would make the accessor bounds a lie.
    identity_matrix = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    for node in document.get("nodes", []):
        if "matrix" in node and node["matrix"] != identity_matrix:
            failures.append("node '{}' has a non-trivial matrix transform".format(node.get("name")))
        if "translation" in node and any(abs(v) > 1e-6 for v in node["translation"]):
            failures.append("node '{}' is offset by {}".format(node.get("name"), node["translation"]))
        if "rotation" in node and abs(node["rotation"][3] - 1.0) > 1e-6:
            failures.append("node '{}' is rotated by {}".format(node.get("name"), node["rotation"]))
        if "scale" in node and any(abs(v - 1.0) > 1e-6 for v in node["scale"]):
            failures.append("node '{}' is scaled by {}".format(node.get("name"), node["scale"]))

    bounds = [[float("inf")] * 3, [float("-inf")] * 3]
    groups = {}
    for suffix in ("_body", "_structure", "_accent"):
        group = group_bounds(document, suffix)
        if group is not None:
            groups[suffix] = group
            for axis in range(3):
                bounds[0][axis] = min(bounds[0][axis], group[0][axis])
                bounds[1][axis] = max(bounds[1][axis], group[1][axis])

    print("{}:".format(name))
    print("  overall  min ({:+.3f}, {:+.3f}, {:+.3f})  max ({:+.3f}, {:+.3f}, {:+.3f})".format(
        bounds[0][0], bounds[0][1], bounds[0][2], bounds[1][0], bounds[1][1], bounds[1][2]))
    for suffix, group in sorted(groups.items()):
        print("  {:<9} min ({:+.3f}, {:+.3f}, {:+.3f})  max ({:+.3f}, {:+.3f}, {:+.3f})".format(
            suffix.lstrip("_"), group[0][0], group[0][1], group[0][2], group[1][0], group[1][1], group[1][2]))

    expected = EXPECTED_BOUNDS.get(name)
    if expected is None:
        print("  no expectations recorded for '{}'".format(name))
    else:
        for axis, axis_name in enumerate("XYZ"):
            if not close(bounds[0][axis], expected[axis][0]) or not close(bounds[1][axis], expected[axis][1]):
                failures.append("{} bounds [{:+.3f}, {:+.3f}] do not match the expected [{:+.3f}, {:+.3f}]".format(
                    axis_name, bounds[0][axis], bounds[1][axis], expected[axis][0], expected[axis][1]))

    # Y-up with the origin at the base of the model.
    if not close(bounds[0][1], 0.0):
        failures.append("model does not stand on Y = 0 (min Y is {:+.3f})".format(bounds[0][1]))

    facing = EXPECTED_FACING.get(name)
    if facing:
        front_group, back_group = facing
        front = groups.get("_" + front_group)
        back = groups.get("_" + back_group)
        if front is None or back is None:
            failures.append("cannot check facing, missing {} or {} geometry".format(front_group, back_group))
        else:
            if front[1][2] <= 0.0:
                failures.append("{} does not reach into +Z (max Z {:+.3f}): model faces the wrong way".format(
                    front_group, front[1][2]))
            if back[0][2] >= 0.0:
                failures.append("{} does not reach into -Z (min Z {:+.3f}): model faces the wrong way".format(
                    back_group, back[0][2]))
            print("  facing   {} front at Z {:+.3f}, {} back at Z {:+.3f} -> faces +Z".format(
                front_group, front[1][2], back_group, back[0][2]))

    # The emissive accent has to survive the export.
    if "_accent" in groups:
        emissive = [m for m in document.get("materials", []) if m.get("emissiveFactor")]
        if not emissive or max(max(m["emissiveFactor"]) for m in emissive) <= 0.0:
            failures.append("the accent material exported without an emissiveFactor")

    for failure in failures:
        print("  FAIL {}".format(failure))
    if not failures:
        print("  ok")
    return failures


def main():
    argv = sys.argv[1:]
    source_dir = None
    if "--dir" in argv:
        source_dir = argv[argv.index("--dir") + 1]
    if source_dir is None:
        repo_root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
        source_dir = os.path.join(repo_root, "Data", "Source")

    paths = sorted(
        os.path.join(source_dir, entry)
        for entry in os.listdir(source_dir)
        if entry.endswith(".glb")
    )
    if not paths:
        print("no .glb files in {}".format(source_dir))
        return 1

    all_failures = []
    for path in paths:
        all_failures += check_asset(path)
        print()

    if all_failures:
        print("{} check(s) failed".format(len(all_failures)))
        return 1
    print("{} asset(s) verified".format(len(paths)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
