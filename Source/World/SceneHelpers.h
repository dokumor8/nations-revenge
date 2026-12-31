//
// Shared scene construction helpers for cooked 3-slot models and static world geometry.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Math/Vector3.h>

namespace Urho3D
{
class Material;
class Node;
class ResourceCache;
class StaticModel;
}

namespace Nr
{

using namespace Urho3D;

/// Bind standard cooked 3-slot materials (`Materials/<stem>_{body,structure,accent}_Lit.xml`)
/// onto `model`. When `preferSlot0Override` is true, a non-null `slot0Material` overrides slot 0;
/// otherwise it is used as a fallback if `<stem>_body_Lit.xml` is missing.
void ApplyThreeSlotMaterials(StaticModel* model, ResourceCache* cache, const ea::string& stem,
    Material* slot0Material = nullptr, bool preferSlot0Override = false);

/// Bind hostile tinting onto a cooked 3-slot model: `hostileMat` on slots 0 and 2, and
/// `<stem>_structure_Lit.xml` on slot 1.
void ApplyHostileThreeSlotMaterials(StaticModel* model, ResourceCache* cache,
    const ea::string& stem, Material* hostileMat);

/// Create a static solid world-layer box child under `parent` (scaled Visual child + Box collider).
Node* AddStaticWorldBox(Node* parent, const ea::string& name, const Vector3& localPos,
    const Vector3& size, Material* material, ResourceCache* cache);

}
