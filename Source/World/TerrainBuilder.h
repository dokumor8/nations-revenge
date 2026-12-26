//
// Heightmap terrain and the noise that shapes it.
//
// A level file names a seed and a few numbers; this file turns them into ground. Both the visual
// Terrain component and the physics heightfield are fed from the same generated samples, so the hill
// the player sees is the hill they land on. Nothing here needs a graphics device: the samples are
// computed on the CPU and the engine's Terrain copes with a missing render device by keeping the
// height data in a shadow buffer, which is what lets the headless metrics run have real terrain.
//
#pragma once

#include <EASTL/vector.h>

#include "World/LevelDesc.h"

namespace Urho3D
{
class Context;
class Material;
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

/// Deterministic fractal value noise in [0, 1]. x and z are in terrain-normalised units, so one unit
/// of x is one cycle at the frequency of octave 0. Same inputs give the same value on every run, which the
/// metrics harness relies on.
float TerrainNoise(float x, float z, unsigned seed, int octaves, float frequency);

/// Raw height in metres for one grid sample, before BuildTerrain rescales the field to the full
/// requested amplitude. x and z are integer vertex indices, not world metres. Uses isotropic
/// sampling when desc.sizeZ_ > 0.
float TerrainHeightAt(const TerrainDesc& desc, int x, int z);

/// Build a terrain into the scene: the Terrain component, its patches and a static heightfield
/// collision shape over the same samples (supporting non-square size_ x sizeZ_, multi-pad unions,
/// higher-frequency hill detail, and optional 8/16-bit PNG heightmap loading/export). Returns the
/// terrain node, or null if the description is unusable. Safe (and expected) to call with no
/// Graphics subsystem present.
Node* BuildTerrain(Context* context, Scene* scene, const TerrainDesc& desc, Material* material);

}
