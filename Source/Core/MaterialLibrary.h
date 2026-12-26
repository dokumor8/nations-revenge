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
#include <Urho3D/Math/Vector2.h>

namespace Urho3D
{
class Texture2D;
}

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
    /// Translucent unlit clone for sky beacons, energy shields, beams, and healing fields.
    static SharedPtr<Material> CreateUnlitAlpha(Context* context, const Color& color);

    /// The world size one tile of the in-code ground pattern covers on a skiable surface. Every such
    /// surface tiles at this scale, so a metre of ground looks the same on a crate and on a hillside.
    static constexpr float GroundTileSize = 8.0f;

    /// Clone p base and tile the shared ground pattern over a surface p surfaceSize metres across.
    /// Returns a plain clone when there is no graphics device (headless), so a caller can assign the
    /// result unconditionally without a texture ever being created. Returns null for a null base.
    SharedPtr<Material> CreateTiled(Material* base, const Vector2& surfaceSize) const;

    SharedPtr<Material> ground_;
    SharedPtr<Material> terrain_;
    SharedPtr<Material> track_;
    SharedPtr<Material> ramp_;
    SharedPtr<Material> structure_;
    SharedPtr<Material> tower_;
    SharedPtr<Material> accent_;
    SharedPtr<Material> goal_;
    /// The green of a heal pack.
    SharedPtr<Material> heal_;

private:
    /// The shared in-code ground pattern, or null headless.
    SharedPtr<Texture2D> groundTexture_;
    ea::unordered_map<ea::string, SharedPtr<Material>> materials_;
};

}
