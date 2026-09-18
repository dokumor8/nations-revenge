#include "Core/MaterialLibrary.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/Image.h>
#include <Urho3D/Resource/ResourceCache.h>

namespace Nr
{

namespace
{

/// A deterministic 2D hash in [0, 1). The ground pattern is generated rather than loaded, but it has
/// to be the same every run: a reference that shifts between runs is not a reference.
float GroundSpeckle(int x, int y)
{
    unsigned h = (unsigned)x * 0x1f123bb5u ^ (unsigned)y * 0x2f0d9f4du;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return (float)(h & 0xffffu) / 65536.0f;
}

/// The ground look: a high-contrast checker, so motion reads while skiing at speed, speckled so it
/// reads as ground rather than as a level editor grid. One image is four checker cells per side.
SharedPtr<Image> BuildGroundImage(Context* context)
{
    constexpr int size = 128;
    constexpr int cells = 4;
    constexpr int cellPixels = size / cells;

    SharedPtr<Image> image = MakeShared<Image>(context);
    image->SetSize(size, size, 4);
    unsigned char* pixels = image->GetData();

    const Color light(0.46f, 0.50f, 0.40f);
    const Color dark(0.24f, 0.30f, 0.22f);

    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const bool even = ((x / cellPixels) + (y / cellPixels)) % 2 == 0;
            const float speckle = (GroundSpeckle(x, y) - 0.5f) * 0.10f;
            const Color& base = even ? light : dark;
            unsigned char* pixel = pixels + (y * size + x) * 4;
            pixel[0] = (unsigned char)Clamp((base.r_ + speckle) * 255.0f, 0.0f, 255.0f);
            pixel[1] = (unsigned char)Clamp((base.g_ + speckle) * 255.0f, 0.0f, 255.0f);
            pixel[2] = (unsigned char)Clamp((base.b_ + speckle) * 255.0f, 0.0f, 255.0f);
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
