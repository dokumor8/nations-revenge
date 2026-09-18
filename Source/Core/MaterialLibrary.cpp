#include "Core/MaterialLibrary.h"

#include <Urho3D/Resource/ResourceCache.h>

namespace Nr
{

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

    materials_["ground"] = ground_;
    materials_["terrain"] = terrain_;
    materials_["track"] = track_;
    materials_["ramp"] = ramp_;
    materials_["structure"] = structure_;
    materials_["tower"] = tower_;
    materials_["accent"] = accent_;
    materials_["goal"] = goal_;
}

Material* MaterialLibrary::Get(const ea::string& name) const
{
    const auto it = materials_.find(name);
    return it != materials_.end() ? it->second.Get() : structure_.Get();
}

}
