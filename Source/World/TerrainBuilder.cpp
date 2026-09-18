#include "World/TerrainBuilder.h"

#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Terrain.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/Image.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include <cmath>

#include "Core/CollisionLayers.h"

namespace Nr
{

namespace
{

/// Mix a lattice coordinate and the seed into 24 bits of hash. The odd multipliers and the shifts are
/// deliberate: a weaker hash leaves the lattice visible as a regular grid of valleys.
float LatticeValue(int x, int z, unsigned seed)
{
    unsigned h = (unsigned)x * 0x1f123bb5u ^ (unsigned)z * 0x2f0d9f4du ^ seed * 0x9e3779b9u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return (float)(h & 0x00ffffffu) / (float)0x01000000u;
}

/// Hermite fade. Linear interpolation between lattice values leaves creases exactly on the lattice
/// lines, and on a slope those creases read as artificial ridges.
float Fade(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

/// Value noise: a smooth interpolation between hashed lattice corners.
float ValueNoise(float x, float z, unsigned seed)
{
    const int x0 = (int)floorf(x);
    const int z0 = (int)floorf(z);
    const float fx = Fade(x - (float)x0);
    const float fz = Fade(z - (float)z0);

    const float v00 = LatticeValue(x0, z0, seed);
    const float v10 = LatticeValue(x0 + 1, z0, seed);
    const float v01 = LatticeValue(x0, z0 + 1, seed);
    const float v11 = LatticeValue(x0 + 1, z0 + 1, seed);

    return Lerp(Lerp(v00, v10, fx), Lerp(v01, v11, fx), fz);
}

} // namespace

float TerrainNoise(float x, float z, unsigned seed, int octaves, float frequency)
{
    if (octaves < 1)
        octaves = 1;
    if (frequency <= 0.0f)
        frequency = 1.0f;

    float sum = 0.0f;
    float weight = 0.0f;
    float amplitude = 1.0f;
    float scale = frequency;

    for (int i = 0; i < octaves; ++i)
    {
        // Every octave gets its own hash seed. Reusing one would make the octaves line up on the same
        // lattice and the result would keep the base octave's regular pattern.
        sum += amplitude * ValueNoise(x * scale, z * scale, seed + (unsigned)i * 0x9e3779b9u);
        weight += amplitude;
        amplitude *= 0.5f;
        scale *= 2.0f;
    }

    return sum / weight;
}

float TerrainHeightAt(const TerrainDesc& desc, int x, int z)
{
    const int quads = desc.size_ > 1 ? desc.size_ : 1;
    const float u = (float)x / (float)quads;
    const float v = (float)z / (float)quads;
    const float noise = TerrainNoise(u, v, desc.seed_, desc.octaves_, desc.frequency_);
    // Centre the range on the description's own y datum, so amplitude really is peak to trough.
    return (noise - 0.5f) * desc.amplitude_;
}

Node* BuildTerrain(Context* context, Scene* scene, const TerrainDesc& desc, Material* material)
{
    if (desc.size_ < 2)
    {
        URHO3D_LOGERROR("Terrain '{}' needs a size of at least 2 quads", desc.name_.c_str());
        return nullptr;
    }
    if (desc.amplitude_ <= 0.0f)
    {
        URHO3D_LOGERROR("Terrain '{}' needs a positive amplitude", desc.name_.c_str());
        return nullptr;
    }

    // Terrain's heightmap dimensions must be a power of two plus one, so a level's "size" in quads
    // becomes size+1 samples. The far edge then lands exactly size*spacing from the named corner.
    const int vertices = desc.size_ + 1;
    const float span = (float)desc.size_ * desc.spacing_;

    // Terrain centres its patches on the node, while a level file names the corner. Offset the node by
    // half a span so the corner a designer wrote down is the corner on the ground.
    Node* node = scene->CreateChild(desc.name_.empty() ? "Terrain" : desc.name_);
    node->SetPosition(
        Vector3(desc.position_.x_ + span * 0.5f, desc.position_.y_, desc.position_.z_ + span * 0.5f));

    // 16-bit samples: one byte over a 70 m amplitude is 0.27 m per step, which shows up as terracing
    // on a shallow ski slope. Red carries the high byte and green the low, as Terrain expects.
    auto* image = new Image(context);
    image->SetSize(vertices, vertices, 2);
    unsigned char* pixels = image->GetData();

    for (int z = 0; z < vertices; ++z)
    {
        for (int x = 0; x < vertices; ++x)
        {
            const float height = TerrainHeightAt(desc, x, z);
            // Image row 0 is the north edge and Terrain flips the rows on load; writing the grid
            // bottom-up here keeps vertex (x, 0) at the description's own corner.
            const int row = vertices - 1 - z;
            const float unit = height / desc.amplitude_ + 0.5f;
            const unsigned sample = (unsigned)Clamp(unit * 65535.0f + 0.5f, 0.0f, 65535.0f);
            unsigned char* pixel = pixels + (row * vertices + x) * 2;
            pixel[0] = (unsigned char)(sample >> 8);
            pixel[1] = (unsigned char)(sample & 0xffu);
        }
    }

    auto* terrain = node->CreateComponent<Terrain>();
    // spacing_.y_ is what one 8-bit sample step becomes in metres, so with 16-bit samples it is
    // amplitude/256: Terrain decodes red + green/256 and multiplies by it.
    terrain->SetSpacing(Vector3(desc.spacing_, desc.amplitude_ / 256.0f, desc.spacing_));
    terrain->SetMaterial(material);
    terrain->SetHeightMap(image);

    // Physics: a heightfield shape built from the same height data, which is the engine's intended
    // terrain path and keeps the collision and the drawn surface from drifting apart.
    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World, Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetTerrain();

    URHO3D_LOGINFO("Terrain '{}': {}x{} samples, {:.0f} m across, amplitude {:.0f} m, seed {}, {} octaves",
        node->GetName().c_str(), vertices, vertices, span, desc.amplitude_, desc.seed_, desc.octaves_);
    return node;
}

}
