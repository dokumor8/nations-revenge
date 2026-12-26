#include "Core/MaterialLibrary.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Technique.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/Image.h>
#include <Urho3D/Resource/ResourceCache.h>

namespace Nr
{

namespace
{

/// A deterministic 2D lattice hash in [0, 1). The ground pattern is generated rather than loaded, but
/// it has to be the same every run: a reference that shifts between runs is not a reference.
float GroundHash(int x, int y, unsigned seed)
{
    unsigned h = (unsigned)x * 0x1f123bb5u ^ (unsigned)y * 0x2f0d9f4du ^ seed * 0x9e3779b9u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return (float)(h & 0x00ffffffu) / (float)0x01000000u;
}

float GroundFade(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

/// Value noise on a lattice that wraps every `period` cells, so the image tiles seamlessly at any
/// repeat. Sampling x at (period / size) keeps every octave at the same world scale.
float TilingValueNoise(float x, float y, int period, unsigned seed)
{
    const int x0 = (int)floorf(x);
    const int y0 = (int)floorf(y);
    const float fx = GroundFade(x - (float)x0);
    const float fy = GroundFade(y - (float)y0);

    const auto at = [period, seed](int ix, int iy)
    {
        const int wx = ((ix % period) + period) % period;
        const int wy = ((iy % period) + period) % period;
        return GroundHash(wx, wy, seed);
    };

    return Lerp(Lerp(at(x0, y0), at(x0 + 1, y0), fx), Lerp(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx), fy);
}

/// The ground look: soft mottled earth. The old pattern was a high-contrast checker, which made
/// motion read but was hard on the eyes; this trades that for a texture that is comfortable to look
/// at while still having enough large-scale variation that skiing across it reads as movement.
SharedPtr<Image> BuildGroundImage(Context* context)
{
    constexpr int size = 128;

    SharedPtr<Image> image = MakeShared<Image>(context);
    image->SetSize(size, size, 4);
    unsigned char* pixels = image->GetData();

    // Three earth tones. The contrast is deliberately small: a texture that reads as ground at a
    // standstill is a texture that strobes at 40 m/s.
    const Color shadow(0.19f, 0.23f, 0.15f);
    const Color grass(0.30f, 0.36f, 0.21f);
    const Color dirt(0.37f, 0.32f, 0.22f);

    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            float patches = 0.0f;
            float grain = 0.0f;
            float weight = 0.0f;
            float amplitude = 1.0f;
            int period = 4;
            for (int octave = 0; octave < 4; ++octave)
            {
                const float scale = (float)period / (float)size;
                patches += amplitude * TilingValueNoise((float)x * scale, (float)y * scale, period,
                    0x51u + (unsigned)octave * 131u);
                grain += amplitude * TilingValueNoise((float)x * scale * 2.0f, (float)y * scale * 2.0f,
                    period * 2, 0x9eu + (unsigned)octave * 977u);
                weight += amplitude;
                amplitude *= 0.5f;
                period *= 2;
            }
            patches /= weight;
            grain /= weight;

            // Grass with dirt showing through the broad patches, then a faint shadow in the hollows.
            Color color = grass.Lerp(dirt, Clamp(patches, 0.0f, 1.0f) * 0.45f);
            color = color.Lerp(shadow, Clamp(grain, 0.0f, 1.0f) * 0.22f);

            const float speckle = (GroundHash(x, y, 0x1234u) - 0.5f) * 0.025f;
            unsigned char* pixel = pixels + (y * size + x) * 4;
            pixel[0] = (unsigned char)Clamp((color.r_ + speckle) * 255.0f, 0.0f, 255.0f);
            pixel[1] = (unsigned char)Clamp((color.g_ + speckle) * 255.0f, 0.0f, 255.0f);
            pixel[2] = (unsigned char)Clamp((color.b_ + speckle) * 255.0f, 0.0f, 255.0f);
            pixel[3] = 255;
        }
    }
    return image;
}

} // namespace

SharedPtr<Material> MaterialLibrary::CreateSolid(Context* context, const Color& color, float roughness,
    float metallic, const Color& emissive)
{
    auto* cache = context->GetSubsystem<ResourceCache>();
    Material* base = cache->GetResource<Material>("Materials/DefaultGrey.xml");
    if (!base)
        return nullptr;

    SharedPtr<Material> material = base->Clone();
    material->SetShaderParameter("MatDiffColor", color);
    material->SetShaderParameter("MatEmissiveColor", emissive);
    material->SetShaderParameter("Roughness", roughness);
    material->SetShaderParameter("Metallic", metallic);
    return material;
}

SharedPtr<Material> MaterialLibrary::CreateUnlitAlpha(Context* context, const Color& color)
{
    auto* cache = context->GetSubsystem<ResourceCache>();
    SharedPtr<Material> material = CreateSolid(context, color, 0.6f);
    if (!material || !cache)
        return material;

    // Clear PBR shader defines inherited from DefaultGrey.xml so Unlit does not sample a missing
    // albedo texture.
    material->SetVertexShaderDefines("");
    material->SetPixelShaderDefines("");
    if (Technique* technique = cache->GetResource<Technique>("Techniques/NoTextureUnlitAlpha.xml"))
        material->SetTechnique(0, technique);
    material->SetShaderParameter("MatDiffColor", color);
    return material;
}

MaterialLibrary::MaterialLibrary(Context* context)
    : Object(context)
{
    // A texture needs a render device, so headless runs skip the ground pattern entirely. They have no
    // camera to see it through and the collision does not read it, so nothing is lost: the skiable
    // materials just stay flat. Guarding here rather than inside the renderer keeps the failure mode
    // explicit instead of a silent no-op at draw time.
    if (context->GetSubsystem<Graphics>())
    {
        SharedPtr<Image> image = BuildGroundImage(context);
        auto texture = MakeShared<Texture2D>(context);
        if (image && texture->SetData(image))
            groundTexture_ = texture;
        else
            URHO3D_LOGWARNING("Ground pattern texture could not be created; skiable surfaces stay flat");
    }
    else
    {
        // Headless. Say so rather than leaving a silent gap: the skiable surfaces are still physical,
        // they just have no pattern to look at, which is the correct outcome with no camera.
        URHO3D_LOGINFO("Ground pattern texture skipped: no graphics device");
    }

    // Blues are the player's faction, reds the enemy's (see the design documents).
    // Separated in both brightness and hue on purpose: telling the skiable surface apart from the
    // props at 30 m/s is the difference between a readable map and a grey soup.
    ground_ = CreateSolid(context, Color(0.30f, 0.30f, 0.28f), 0.95f);
    // Grass over rock: greener than the flat test ground, so a hill reads as a hill and not as a
    // slightly taller patch of the same floor.
    terrain_ = CreateSolid(context, Color(0.34f, 0.44f, 0.24f), 0.95f);
    track_ = CreateSolid(context, Color(0.50f, 0.52f, 0.55f), 0.85f);
    ramp_ = CreateSolid(context, Color(0.72f, 0.58f, 0.30f), 0.80f);
    structure_ = CreateSolid(context, Color(0.46f, 0.36f, 0.28f), 0.75f, 0.2f);
    tower_ = CreateSolid(context, Color(0.24f, 0.32f, 0.46f), 0.60f, 0.3f);
    accent_ = CreateSolid(context, Color(0.20f, 0.55f, 1.00f), 0.40f, 0.0f, Color(0.10f, 0.35f, 0.80f));
    goal_ = CreateSolid(context, Color(1.00f, 0.35f, 0.20f), 0.40f, 0.0f, Color(0.80f, 0.20f, 0.05f));
    heal_ = CreateSolid(context, Color(0.30f, 0.90f, 0.45f), 0.40f, 0.0f, Color(0.10f, 0.60f, 0.22f));

    // Enemy bodies: rookies a pale orange, elites (and the heavy) a darker one, so rank reads at a
    // distance.
    materials_["enemyRookie"] = CreateSolid(context, Color(1.00f, 0.60f, 0.42f), 0.55f, 0.0f, Color(0.30f, 0.14f, 0.07f));
    materials_["enemyElite"] = CreateSolid(context, Color(0.68f, 0.24f, 0.06f), 0.50f, 0.1f, Color(0.20f, 0.06f, 0.01f));
    // Fire and lobbed shells carry their weapon's colour on both sides: grey bullets for a chaingun,
    // red for anything lobbed, blue for a spinfusor disc. The dropped boxes use the same code, so
    // the colour you see a weapon fire is the colour of the box it leaves.
    materials_["bullet"] = CreateSolid(context, Color(0.78f, 0.79f, 0.82f), 0.45f, 0.0f, Color(0.32f, 0.33f, 0.36f));
    materials_["shell"] = CreateSolid(context, Color(0.95f, 0.14f, 0.10f), 0.40f, 0.0f, Color(0.55f, 0.05f, 0.03f));
    // Dropped weapon boxes: grey chaingun, red grenade launcher, blue spinfusor.
    materials_["dropGray"] = CreateSolid(context, Color(0.62f, 0.64f, 0.68f), 0.45f, 0.2f, Color(0.16f, 0.17f, 0.19f));
    materials_["dropRed"] = CreateSolid(context, Color(0.88f, 0.20f, 0.14f), 0.45f, 0.1f, Color(0.42f, 0.06f, 0.03f));
    materials_["dropBlue"] = CreateSolid(context, Color(0.22f, 0.48f, 0.95f), 0.45f, 0.1f, Color(0.07f, 0.18f, 0.45f));

    // The skiable surfaces carry the pattern; callers scale it per surface through CreateTiled where
    // they know how big the surface is. This default keeps a surface that is used unwrapped from
    // looking untextured.
    for (Material* material : {ground_.Get(), terrain_.Get(), track_.Get(), ramp_.Get()})
    {
        if (material && groundTexture_)
            material->SetTexture("Albedo", groundTexture_);
    }

    materials_["ground"] = ground_;
    materials_["terrain"] = terrain_;
    materials_["track"] = track_;
    materials_["ramp"] = ramp_;
    materials_["structure"] = structure_;
    materials_["tower"] = tower_;
    materials_["accent"] = accent_;
    materials_["goal"] = goal_;
    materials_["heal"] = heal_;

    // M3 structures, Dreadnought Boss, turrets, viewmodel, and sky beacons.
    materials_["boss"] = CreateSolid(context, Color(0.55f, 0.12f, 0.10f), 0.40f, 0.35f,
        Color(0.35f, 0.04f, 0.03f));
    materials_["turretSocket"] = CreateSolid(context, Color(0.28f, 0.32f, 0.38f), 0.55f, 0.45f,
        Color(0.04f, 0.10f, 0.18f));
    materials_["turretPulse"] = CreateSolid(context, Color(0.24f, 0.52f, 0.92f), 0.42f, 0.35f,
        Color(0.08f, 0.22f, 0.50f));
    materials_["turretFlak"] = CreateSolid(context, Color(0.85f, 0.58f, 0.18f), 0.45f, 0.35f,
        Color(0.28f, 0.16f, 0.02f));
    materials_["turretRail"] = CreateSolid(context, Color(0.18f, 0.80f, 0.88f), 0.35f, 0.45f,
        Color(0.06f, 0.35f, 0.45f));
    materials_["outpostWall"] = CreateSolid(context, Color(0.34f, 0.30f, 0.32f), 0.72f, 0.20f,
        Color(0.05f, 0.02f, 0.02f));
    materials_["outpostCore"] = CreateSolid(context, Color(0.92f, 0.30f, 0.18f), 0.38f, 0.25f,
        Color(0.50f, 0.12f, 0.05f));
    materials_["weaponBody"] = CreateSolid(context, Color(0.26f, 0.30f, 0.36f), 0.42f, 0.60f,
        Color(0.03f, 0.04f, 0.06f));

    materials_["beaconTurret"] = CreateUnlitAlpha(context, Color(0.20f, 0.72f, 1.00f, 0.32f));
    materials_["beaconSupport"] = CreateUnlitAlpha(context, Color(0.20f, 0.92f, 0.48f, 0.32f));
    materials_["beaconWeapons"] = CreateUnlitAlpha(context, Color(1.00f, 0.76f, 0.18f, 0.32f));
    materials_["beaconSuit"] = CreateUnlitAlpha(context, Color(0.85f, 0.28f, 0.96f, 0.32f));
    materials_["beaconStronghold"] = CreateUnlitAlpha(context, Color(1.00f, 0.18f, 0.16f, 0.38f));
    materials_["healingField"] = CreateUnlitAlpha(context, Color(0.22f, 0.95f, 0.50f, 0.22f));
    materials_["spawnShield"] = CreateUnlitAlpha(context, Color(0.30f, 0.78f, 1.00f, 0.24f));
    materials_["muzzleFlash"] = CreateUnlitAlpha(context, Color(1.00f, 0.88f, 0.45f, 0.92f));
}

SharedPtr<Material> MaterialLibrary::CreateTiled(Material* base, const Vector2& surfaceSize) const
{
    if (!base)
        return nullptr;

    SharedPtr<Material> material = base->Clone();
    if (material && groundTexture_)
    {
        // One pattern tile spans GroundTileSize metres, so the repeat is the surface's size divided by
        // that. The small floor keeps a degenerate box from producing a zero repeat.
        const Vector2 repeat(Max(surfaceSize.x_ / GroundTileSize, 0.01f),
            Max(surfaceSize.y_ / GroundTileSize, 0.01f));
        material->SetTexture("Albedo", groundTexture_);
        material->SetUVTransform(Vector2::ZERO, 0.0f, repeat);
    }
    return material;
}

Material* MaterialLibrary::Get(const ea::string& name) const
{
    const auto it = materials_.find(name);
    return it != materials_.end() ? it->second.Get() : structure_.Get();
}

}
