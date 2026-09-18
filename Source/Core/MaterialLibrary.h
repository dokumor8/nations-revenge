//
// Runtime materials. The game owns no material assets: every material is a tinted clone of an
// engine stock material, which keeps the PBR shader defines of CoreData intact.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/unordered_map.h>

#include <Urho3D/Core/Object.h>
#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Math/Color.h>

namespace Nr
{

using namespace Urho3D;

/// Named materials shared by every level, created once at startup.
class MaterialLibrary : public Object
{
    URHO3D_OBJECT(MaterialLibrary, Object);

public:
    explicit MaterialLibrary(Context* context);

    /// Look a material up by the name used in level files. Returns the fallback for unknown names.
    Material* Get(const ea::string& name) const;

    /// Tinted clone of a stock material. The workhorse of the programmer-art look.
    static SharedPtr<Material> CreateSolid(Context* context, const Color& color, float roughness,
        float metallic = 0.0f, const Color& emissive = Color::BLACK);

    SharedPtr<Material> ground_;
    SharedPtr<Material> terrain_;
    SharedPtr<Material> track_;
    SharedPtr<Material> ramp_;
    SharedPtr<Material> structure_;
    SharedPtr<Material> tower_;
    SharedPtr<Material> accent_;
    SharedPtr<Material> goal_;

private:
    ea::unordered_map<ea::string, SharedPtr<Material>> materials_;
};

}
