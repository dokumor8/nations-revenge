# Nations Revenge asset pipeline

The art is programmer art: low-poly, flat-shaded primitives with faction colours and an emissive
accent. There is no rigging, no skinning and no animation, so the pipeline is only two steps:

    tools/blender/generate_assets.py        Data/Source/*.glb      (Blender, checked in)
                |
                v
    build/bin/assetcook <file.glb> Data     Data/Models/*.mdl
                                           Data/Materials/*.xml   (cooked, generated)

rbfx has no FBX/OBJ/Assimp importer. It does have a glTF importer inside the engine library
(`Urho3D::GLTFImporter`), which is what `assetcook` drives from the command line: the editor is
the only other caller, and it is not built for this project.

## Conventions (the contract between Blender, assetcook and the game)

* **1 unit = 1 metre.** Blender's scene unit scale stays at 1.0 and the glTF exporter emits
  metres unchanged.
* **Engine space is Y-up, +Z forward, +X right** (rbfx is left handed). glTF is Y-up and right
  handed, Blender is Z-up and right handed, so two conversions happen:
  1. *Blender Z-up -> glTF Y-up*: done by the exporter (the default `export_yup` option), which
     swizzles `(x, y, z)` to `(x, z, -y)`. The generator therefore models the ordinary Blender
     way: Z up, and **the front of every model faces -Y**, which is the direction Blender's front
     view looks from.
  2. *glTF right handed -> engine left handed*: done by the importer, which mirrors X for the
     whole scene unless the source geometry is itself mostly mirrored (see
     `ConvertToLeftHandedCoordinates` in `GLTFImporter.cpp`). `assetcook` keeps `mirrorX_ = false`,
     i.e. the default, so no rotation or scale fixup is needed on either side.
  Net effect: a model built facing -Y in Blender comes out **facing +Z** in the engine, upright,
  with +X to its right.
* **Origin at the base of the model**, not its centre: the feet / floor plane sits on Y = 0, so a
  node placed on the ground needs no offset. `tools/blender/verify_assets.py` asserts this.
* **Flat shading, boxes only**, one mesh per asset, three materials named `<asset>_body`
  (blue-grey chassis), `<asset>_structure` (near black metal) and `<asset>_accent` (emissive
  visor / thruster glow). The per-asset prefix keeps `Materials/` from colliding when several
  assets are cooked into one resource directory.
* The cooked `.mdl` is named after the **glTF mesh name**, which the generator sets to the asset
  name, so `crate.glb` becomes `Models/crate.mdl`.

## Running the pipeline

### 1. Generate the .glb sources

    blender -b -P tools/blender/generate_assets.py

Writes `crate.glb`, `ramp.glb`, `pillar.glb`, `trooper.glb` and `mech.glb` into `Data/Source/`
(the default is the repository's own Data/Source, so it does not matter which directory you run it
from). Another directory can be used with:

    blender -b -P tools/blender/generate_assets.py -- --out /tmp/assets

The script starts from an empty scene every time, so re-running it is idempotent. The `.glb` files
are **checked in**: they are a few kilobytes each and they are the source of truth for the cooked
resources, which means a build machine only needs Blender when the art actually changes. `.glb` is
not ignored by the repository's `.gitignore`, and `Data/Source/.gitignore` re-states that on
purpose.

### 2. Verify the exported files

    python3 tools/blender/verify_assets.py

Reads the JSON chunk of every `.glb` in `Data/Source` and fails if a model is not Y-up with its
base on Y = 0, if it does not face +Z (checked through the emissive visor being the frontmost
geometry and the jetpack / thruster block the rearmost), if the emissive accent was lost, or if
the bounds do not match the size the level design expects. It needs no Blender and no glTF
library, and it exits non-zero on any of those.

### 3. Cook into engine resources

    build/bin/assetcook Data/Source/crate.glb Data --no-prefab
    # ... or all of them:
    for file in Data/Source/*.glb; do
        build/bin/assetcook "$file" Data --no-prefab || exit 1
    done

`assetcook <input.glb> <outputDir>` writes, relative to `outputDir`:

    Models/<mesh>.mdl          the mesh
    Materials/<material>.xml   one material per glTF material
    Prefab.prefab              a prefab holding the imported scene (skipped with --no-prefab)

`outputDir` is a **resource root**, not just a dump directory: the importer always nests its output
under `Models/` and `Materials/`, so passing the project's `Data` directory is what puts the models
in `Data/Models/` where the level data expects to find `Models/crate.mdl`. Passing `Data/Models`
instead keeps everything inside `Data/Models/`, at the price of paths like
`Data/Models/Models/crate.mdl` (and resource names to match).

`--no-prefab` deletes the cooked prefab. Several assets cooked into one directory would all be
called `Prefab.prefab` and overwrite each other, and the game has no rigging to justify prefabs,
so the batch recipe above drops them.

Other options: `--name <resourceName>` sets the asset name (the root node of the cooked prefab); it
does not rename the `.mdl`, which follows the glTF mesh name. `--coredata <dir>` points at the
engine's CoreData if it is not next to the executable; the tool needs it because the materials it
writes reference `Techniques/LitOpaque.xml` and friends.

The tool prints every resource it wrote and exits non-zero on a missing input, an unusable output
directory, a malformed `.glb` or a failed save, so it can be dropped straight into a build script.

A cook logs one warning per asset:

    Unsupported extension used: 'KHR_materials_emissive_strength'

That is the emissive accent. The importer only knows `KHR_materials_unlit`, logs the rest and keeps
going (`ValidateExtensions` in `GLTFImporter.cpp`); the emissive colour itself comes from the
material's `emissiveFactor`, which is read either way.

### Using a cooked model in game

    auto* model = cache->GetResource<Model>("Models/trooper.mdl");

The materials travel with the model: the `.mdl` references `Materials/trooper_body.xml` and so on,
all of which are ordinary engine materials that can be swapped or re-tinted from
`Source/Core/MaterialLibrary.cpp`.

## Adding a new asset

1. Add a `build_<name>(builder)` function to `tools/blender/generate_assets.py` next to the existing
   ones, built from `builder.add_box` / `add_box_on_ground` (and `add_wedge` for sloped geometry).
   Keep the base on Z = 0 and the front towards -Y.
2. Register it in `ASSETS` at the bottom of the file as `("<name>", build_<name>, <height>)`.
3. Add an entry to `EXPECTED_BOUNDS` (and, if the model has a front/back feature worth checking, to
   `EXPECTED_FACING`) in `tools/blender/verify_assets.py`. Note the bounds are in **engine** space:
   Y is up, Z is forward.
4. Re-run steps 1-3 above. Nothing else needs to change: the CMake target already globs
   `tools/assetcook/*.cpp` and the tool takes any `.glb`.
