#include "World/TerrainBuilder.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Terrain.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/Color.h>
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

    // Value noise: a smooth interpolation between hashed lattice corners.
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

float SampleGridBilinear(const ea::vector<float>& grid, int verts, float gx, float gz)
{
    const float cx = Clamp(gx, 0.0f, (float)(verts - 1));
    const float cz = Clamp(gz, 0.0f, (float)(verts - 1));
    const int x0 = Min((int)floorf(cx), verts - 2);
    const int z0 = Min((int)floorf(cz), verts - 2);
    const float fx = cx - (float)x0;
    const float fz = cz - (float)z0;
    const float v00 = grid[(unsigned)(z0 * verts + x0)];
    const float v10 = grid[(unsigned)(z0 * verts + x0 + 1)];
    const float v01 = grid[(unsigned)((z0 + 1) * verts + x0)];
    const float v11 = grid[(unsigned)((z0 + 1) * verts + x0 + 1)];
    return Lerp(Lerp(v00, v10, fx), Lerp(v01, v11, fx), fz);
}

float Smoothstep(float edge0, float edge1, float x)
{
    const float t = Clamp((x - edge0) / Max(edge1 - edge0, M_EPSILON), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Build a terrain-spanning albedo texture tinted by elevation, slope, curved roadbeds, and the
/// base pad so hills, ridges, ski ramps, and roads read clearly both from the air and at 40 m/s.
SharedPtr<Texture2D> BuildTerrainAlbedo(Context* context, const TerrainDesc& desc, int verts,
    const ea::vector<float>& finalUnits, const ea::vector<float>& padWeights,
    const ea::vector<float>& roadWeights)
{
    constexpr int texSize = 512;
    SharedPtr<Image> albedo = MakeShared<Image>(context);
    albedo->SetSize(texSize, texSize, 4);
    unsigned char* out = albedo->GetData();

    const float quads = (float)(verts - 1);
    const float cellMetres = (quads * desc.spacing_) / (float)(texSize - 1);

    // Readable Tribes-inspired outdoor palette: sage valley grass, sunlit highland grass, exposed
    // warm rock on ski slopes, dusty ochre road valleys, and cool gravel inside the base pad.
    const Color valleyGrass(0.28f, 0.40f, 0.20f);
    const Color highlandGrass(0.46f, 0.54f, 0.30f);
    const Color peakRock(0.56f, 0.54f, 0.49f);
    const Color slopeRock(0.45f, 0.43f, 0.37f);
    const Color roadDirt(0.56f, 0.49f, 0.36f);
    const Color padConcrete(0.43f, 0.45f, 0.48f);

    for (int tz = 0; tz < texSize; ++tz)
    {
        const float gz = ((float)tz / (float)(texSize - 1)) * quads;
        const int row = texSize - 1 - tz;
        for (int tx = 0; tx < texSize; ++tx)
        {
            const float gx = ((float)tx / (float)(texSize - 1)) * quads;

            const float u = SampleGridBilinear(finalUnits, verts, gx, gz);
            const float padW = SampleGridBilinear(padWeights, verts, gx, gz);
            const float roadW = SampleGridBilinear(roadWeights, verts, gx, gz);

            // Surface slope via central difference over neighbouring texels.
            const float step = quads / (float)(texSize - 1);
            const float hL = SampleGridBilinear(finalUnits, verts, gx - step, gz) * desc.amplitude_;
            const float hR = SampleGridBilinear(finalUnits, verts, gx + step, gz) * desc.amplitude_;
            const float hD = SampleGridBilinear(finalUnits, verts, gx, gz - step) * desc.amplitude_;
            const float hU = SampleGridBilinear(finalUnits, verts, gx, gz + step) * desc.amplitude_;
            const float dhdx = (hR - hL) / (2.0f * cellMetres);
            const float dhdz = (hU - hD) / (2.0f * cellMetres);
            const float slopeDeg = atanf(sqrtf(dhdx * dhdx + dhdz * dhdz)) / M_DEGTORAD;

            // Elevation gradient across the hills.
            Color color = valleyGrass.Lerp(highlandGrass, Smoothstep(0.10f, 0.65f, u));
            color = color.Lerp(peakRock, Smoothstep(0.68f, 0.96f, u) * 0.55f);

            // Exposed rock strata on steeper skiable slopes so pitch and curvature read at speed.
            const float rockBlend = Smoothstep(18.0f, 34.0f, slopeDeg) * 0.72f;
            color = color.Lerp(slopeRock, rockBlend);

            // Curved roadbeds and shoulders.
            const float roadBlend = Smoothstep(0.68f, 0.94f, roadW);
            color = color.Lerp(roadDirt, roadBlend * 0.88f);

            // Central base courtyard pad.
            const float padBlend = Smoothstep(0.86f, 0.98f, padW);
            color = color.Lerp(padConcrete, padBlend * 0.90f);

            // Subtle topographic contour lines every 15 m + fine mottling for skiing speed sense.
            const float heightM = desc.position_.y_ + u * desc.amplitude_;
            const float band = fmodf(Max(heightM, 0.0f), 15.0f) / 15.0f;
            const float contour = (band < 0.06f || band > 0.94f) ? -0.032f : 0.0f;
            const float grain = (ValueNoise((float)tx * 0.14f, (float)tz * 0.14f, desc.seed_ + 77u) - 0.5f) * 0.08f
                + (LatticeValue(tx, tz, desc.seed_ + 991u) - 0.5f) * 0.03f;
            const float delta = contour + grain;

            unsigned char* px = out + (row * texSize + tx) * 4;
            px[0] = (unsigned char)Clamp((color.r_ + delta) * 255.0f, 0.0f, 255.0f);
            px[1] = (unsigned char)Clamp((color.g_ + delta) * 255.0f, 0.0f, 255.0f);
            px[2] = (unsigned char)Clamp((color.b_ + delta) * 255.0f, 0.0f, 255.0f);
            px[3] = 255;
        }
    }

    auto texture = MakeShared<Texture2D>(context);
    if (!texture->SetData(albedo))
        return nullptr;
    texture->SetFilterMode(FILTER_TRILINEAR);
    return texture;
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

/// How far the terrain is lowered at a world position by the description's carve, in metres.
///
/// The profile across the line is a cosine: full depth at the centre, zero at the edge, and flat at
/// both ends of that curve. A linear or hard-edged falloff would leave a crease along the rim, which
/// the character catches on.
float CarveAt(const TerrainDesc& desc, float worldX, float worldZ)
{
    if (!desc.carve_)
        return 0.0f;

    const Vector2 axis = desc.carveTo_ - desc.carveFrom_;
    const Vector2 point(worldX, worldZ);
    // Clamped to the segment, so the carve ends where the line does rather than continuing past it.
    const float along = Clamp((point - desc.carveFrom_).DotProduct(axis) / axis.LengthSquared(),
        0.0f, 1.0f);
    const float distance = (point - (desc.carveFrom_ + axis * along)).Length();
    if (distance >= desc.carveWidth_)
        return 0.0f;

    const float t = distance / desc.carveWidth_;
    return desc.carveDepth_ * 0.5f * (1.0f + cosf(t * M_PI));
}

/// How strongly the flat pad applies at a world position: 1 inside it, falling to 0 across the blend.
///
/// A cosine skirt has zero slope at both ends, so the central base basin meets both the flat
/// courtyard and the surrounding quadrant hills smoothly with no crease to catch a skier.
float PadWeightAt(const TerrainDesc& desc, float worldX, float worldZ)
{
    if (!desc.pad_)
        return 0.0f;

    const float halfX = desc.padSize_.x_ * 0.5f;
    const float halfZ = desc.padSize_.y_ * 0.5f;
    // How far outside the rectangle the sample is; zero anywhere inside it.
    const float outsideX = Max(0.0f, Abs(worldX - desc.padCentre_.x_) - halfX);
    const float outsideZ = Max(0.0f, Abs(worldZ - desc.padCentre_.y_) - halfZ);
    const float outside = sqrtf(outsideX * outsideX + outsideZ * outsideZ);
    if (outside >= desc.padBlend_)
        return 0.0f;

    const float t = outside / desc.padBlend_;
    return 0.5f * (1.0f + cosf(t * M_PI));
}

/// The fraction of the terrain's full relief kept at a world position. 1 means untouched, siteScale_
/// means damped towards the middle height, and the join is a smoothstep so there is no crease.
float SiteReliefScale(const TerrainDesc& desc, float worldX, float worldZ)
{
    if (!desc.site_)
        return 1.0f;

    const float distance = (Vector2(worldX, worldZ) - desc.siteCentre_).Length();
    if (distance <= desc.siteInnerRadius_)
        return desc.siteScale_;
    if (distance >= desc.siteOuterRadius_)
        return 1.0f;

    const float t = (distance - desc.siteInnerRadius_) / (desc.siteOuterRadius_ - desc.siteInnerRadius_);
    const float smooth = t * t * (3.0f - 2.0f * t);
    return Lerp(desc.siteScale_, 1.0f, smooth);
}

/// How far additive roads cut the terrain down at a world position, in metres. The deepest road wins
/// where two cross, so a junction is one valley rather than two overlapping trenches.
float RoadCarveAt(const TerrainDesc& desc, float worldX, float worldZ)
{
    if (desc.roads_.empty())
        return 0.0f;

    const Vector2 point(worldX, worldZ);
    float carve = 0.0f;
    for (const RoadDesc& road : desc.roads_)
    {
        if (road.hasFloor_)
            continue;
        for (unsigned i = 0; i + 1 < road.points_.size(); ++i)
        {
            const Vector2 from = road.points_[i];
            const Vector2 axis = road.points_[i + 1] - from;
            if (axis.LengthSquared() < M_EPSILON)
                continue;

            // Clamped to the segment so a road ends where its last point is rather than continuing.
            const float along = Clamp((point - from).DotProduct(axis) / axis.LengthSquared(), 0.0f, 1.0f);
            const float distance = (point - (from + axis * along)).Length();
            if (distance >= road.width_)
                continue;

            const float t = distance / road.width_;
            carve = Max(carve, road.depth_ * 0.5f * (1.0f + cosf(t * M_PI)));
        }
    }
    return carve;
}

/// Smooth valley-floor weight and target elevation for floor-levelled roads at a world position.
/// Unlike additive carving, this pulls the road corridor down to an explicit low elevation even
/// through tall surrounding hills, leaving smooth skiable valley walls on both sides.
void RoadValleyAt(const TerrainDesc& desc, float worldX, float worldZ, float& outWeight, float& outFloor)
{
    outWeight = 0.0f;
    outFloor = desc.pad_ ? desc.padHeight_ : desc.position_.y_;
    if (desc.roads_.empty())
        return;

    const Vector2 point(worldX, worldZ);
    float bestWeight = 0.0f;

    for (const RoadDesc& road : desc.roads_)
    {
        if (!road.hasFloor_ || road.points_.size() < 2)
            continue;

        float totalLen = 0.0f;
        for (unsigned i = 0; i + 1 < road.points_.size(); ++i)
            totalLen += (road.points_[i + 1] - road.points_[i]).Length();
        totalLen = Max(totalLen, M_EPSILON);

        float minDist = M_LARGE_VALUE;
        float bestS = 0.0f;
        float cumLen = 0.0f;
        for (unsigned i = 0; i + 1 < road.points_.size(); ++i)
        {
            const Vector2 from = road.points_[i];
            const Vector2 axis = road.points_[i + 1] - from;
            const float segLenSq = axis.LengthSquared();
            if (segLenSq < M_EPSILON)
                continue;
            const float segLen = sqrtf(segLenSq);
            const float along = Clamp((point - from).DotProduct(axis) / segLenSq, 0.0f, 1.0f);
            const float distance = (point - (from + axis * along)).Length();
            if (distance < minDist)
            {
                minDist = distance;
                bestS = (cumLen + along * segLen) / totalLen;
            }
            cumLen += segLen;
        }

        if (minDist >= road.width_)
            continue;

        const float wallSpan = Max(road.width_ - road.flatWidth_, M_EPSILON);
        const float t = Clamp((minDist - road.flatWidth_) / wallSpan, 0.0f, 1.0f);
        const float wr = 0.5f * (1.0f + cosf(t * M_PI));
        // Gentle convex rise from base gate to map edge keeps sightlines open down the valley.
        const float roadFloor = Lerp(road.floorStart_, road.floorEnd_, powf(bestS, 1.6f));
        if (wr > bestWeight)
        {
            bestWeight = wr;
            outFloor = roadFloor;
        }
        outWeight = 1.0f - (1.0f - outWeight) * (1.0f - wr);
    }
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

    // Sample the fractal once. Raw value noise never quite reaches its extremes (the octaves average
    // towards the middle), so the samples are rescaled to the full requested amplitude afterwards:
    // "peak-to-trough" then means what a level author reads it as rather than a number the noise
    // happens to land near. The rescale is a pure function of the samples, so it stays deterministic.
    ea::vector<float> heights((unsigned)(vertices * vertices));
    float lowest = 0.0f;
    float highest = 0.0f;
    for (int z = 0; z < vertices; ++z)
    {
        for (int x = 0; x < vertices; ++x)
        {
            const float height = TerrainHeightAt(desc, x, z);
            const unsigned index = (unsigned)(z * vertices + x);
            heights[index] = height;
            if (index == 0)
                lowest = highest = height;
            else
            {
                lowest = Min(lowest, height);
                highest = Max(highest, height);
            }
        }
    }
    const float spread = Max(highest - lowest, M_EPSILON);

    // A pad's height is absolute, so a value that does not match the noise around its rim turns the
    // skirt into a bowl or a plateau. Averaging the unpadded height of the blend ring gives the level
    // author the number to write down instead of a guess and a screenshot.
    if (desc.pad_)
    {
        float ringSum = 0.0f;
        unsigned ringCount = 0;
        for (int z = 0; z < vertices; ++z)
        {
            for (int x = 0; x < vertices; ++x)
            {
                const float worldX = desc.position_.x_ + (float)x * desc.spacing_;
                const float worldZ = desc.position_.z_ + (float)z * desc.spacing_;
                const float weight = PadWeightAt(desc, worldX, worldZ);
                if (weight <= 0.05f || weight >= 0.95f)
                    continue;

                const float unit = (heights[(unsigned)(z * vertices + x)] - lowest) / spread;
                ringSum += desc.position_.y_ + unit * desc.amplitude_;
                ++ringCount;
            }
        }

        if (ringCount > 0)
        {
            URHO3D_LOGINFO("Terrain '{}': pad skirt averages {:.1f} m; set the pad \"height\" near that "
                "to sit the site in the ground rather than on a mound or in a bowl",
                desc.name_.c_str(), ringSum / (float)ringCount);
        }
    }

    // 16-bit samples: one byte over a 70 m amplitude is 0.27 m per step, which shows up as terracing
    // on a shallow ski slope. Red carries the high byte and green the low, as Terrain expects.
    auto* image = new Image(context);
    image->SetSize(vertices, vertices, 2);
    unsigned char* pixels = image->GetData();

    // Cached per-vertex fields used to paint the procedural slope/elevation/road albedo texture.
    ea::vector<float> finalUnits((unsigned)(vertices * vertices), 0.0f);
    ea::vector<float> padWeights((unsigned)(vertices * vertices), 0.0f);
    ea::vector<float> roadWeights((unsigned)(vertices * vertices), 0.0f);

    // A site is damped towards the middle height, but "the middle of the noise" is not a number a
    // level author can write down. These track what the site actually came out at so the base's
    // reference ground can be set to the ground it is standing on.
    float siteMin = 0.0f;
    float siteMax = 0.0f;
    float siteSum = 0.0f;
    unsigned siteCount = 0;
    float centreHeight = 0.0f;
    float centreDistance = M_LARGE_VALUE;

    for (int z = 0; z < vertices; ++z)
    {
        for (int x = 0; x < vertices; ++x)
        {
            // 0 at the description's y datum, 1 at amplitude above it.
            float unit = (heights[(unsigned)(z * vertices + x)] - lowest) / spread;
            if (desc.hasHillFloor_)
            {
                const float hillMinUnit = Clamp((desc.hillFloor_ - desc.position_.y_) / desc.amplitude_, 0.0f, 1.0f);
                unit = hillMinUnit + unit * (1.0f - hillMinUnit);
            }
            const float worldX = desc.position_.x_ + (float)x * desc.spacing_;
            const float worldZ = desc.position_.z_ + (float)z * desc.spacing_;

            // Damp the relief around a built base. Scaling the deviation from the middle height keeps
            // the courtyard uneven; flattening it would make the base sit on a table.
            const float relief = SiteReliefScale(desc, worldX, worldZ);
            unit = 0.5f + (unit - 0.5f) * relief;

            // Additive carves (half-pipe and legacy additive roads).
            const float roadWeight = desc.site_
                ? Clamp((relief - desc.siteScale_) / Max(1.0f - desc.siteScale_, M_EPSILON), 0.0f, 1.0f)
                : 1.0f;
            const float carved = CarveAt(desc, worldX, worldZ) + RoadCarveAt(desc, worldX, worldZ) * roadWeight;
            unit = Clamp(unit - carved / desc.amplitude_, 0.0f, 1.0f);

            // Level the central pad and any floor-levelled road valleys together with a smooth union
            // (1 - (1 - wPad)(1 - wRoad)) so roads open directly into the base basin with no ring or
            // ridge between them, while surrounding quadrants keep their full hill height.
            const float wPad = PadWeightAt(desc, worldX, worldZ);
            float wRoad = 0.0f;
            float roadFloor = desc.padHeight_;
            RoadValleyAt(desc, worldX, worldZ, wRoad, roadFloor);
            const float wLow = 1.0f - (1.0f - wPad) * (1.0f - wRoad);
            if (wLow > 0.0f)
            {
                const float floorHeight = desc.pad_
                    ? (desc.padHeight_ * wPad + roadFloor * (1.0f - wPad))
                    : roadFloor;
                const float floorUnit = Clamp((floorHeight - desc.position_.y_) / desc.amplitude_, 0.0f, 1.0f);
                unit = Lerp(unit, floorUnit, wLow);
            }

            if (desc.site_)
            {
                const float height = desc.position_.y_ + unit * desc.amplitude_;
                const float distance = (Vector2(worldX, worldZ) - desc.siteCentre_).Length();
                if (distance <= desc.siteInnerRadius_)
                {
                    if (siteCount == 0)
                        siteMin = siteMax = height;
                    else
                    {
                        siteMin = Min(siteMin, height);
                        siteMax = Max(siteMax, height);
                    }
                    siteSum += height;
                    ++siteCount;
                }
                if (distance < centreDistance)
                {
                    centreDistance = distance;
                    centreHeight = height;
                }
            }

            const unsigned sampleIndex = (unsigned)(z * vertices + x);
            finalUnits[sampleIndex] = unit;
            padWeights[sampleIndex] = wPad;
            roadWeights[sampleIndex] = wRoad;

            // Image row 0 is the north edge and Terrain flips the rows on load; writing the grid
            // bottom-up here keeps vertex (x, 0) at the description's own corner.
            const int row = vertices - 1 - z;
            const unsigned sample = (unsigned)Clamp(unit * 65535.0f + 0.5f, 0.0f, 65535.0f);
            unsigned char* pixel = pixels + (row * vertices + x) * 2;
            pixel[0] = (unsigned char)(sample >> 8);
            pixel[1] = (unsigned char)(sample & 0xffu);
        }
    }

    if (desc.site_ && siteCount > 0)
    {
        URHO3D_LOGINFO("Terrain '{}': site spans {:.1f}..{:.1f} m, mean {:.1f}, centre {:.1f}; set the "
            "base's \"ground\" to a flat spot inside that range",
            desc.name_.c_str(), siteMin, siteMax, siteSum / (float)siteCount, centreHeight);
    }

    const bool hasGraphics = context->GetSubsystem<Graphics>() != nullptr;
    if (hasGraphics && material)
    {
        if (SharedPtr<Texture2D> albedo = BuildTerrainAlbedo(context, desc, vertices, finalUnits,
                padWeights, roadWeights))
        {
            material->SetTexture("Albedo", albedo);
            material->SetShaderParameter("MatDiffColor", Color::WHITE);
            material->SetUVTransform(Vector2::ZERO, 0.0f, Vector2::ONE);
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

    // Report the collision and the realized height range explicitly. On a headless run the log is the
    // only evidence that the ground underfoot is real and not flat: the visual Terrain is built, but
    // nothing ever draws it.
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
    if (const auto data = terrain->GetHeightData())
    {
        const unsigned count = (unsigned)(vertices * vertices);
        minHeight = maxHeight = data[0];
        for (unsigned i = 1; i < count; ++i)
        {
            minHeight = Min(minHeight, data[i]);
            maxHeight = Max(maxHeight, data[i]);
        }
    }
    URHO3D_LOGINFO(
        "Terrain '{}': {}x{} samples, {:.0f} m across, height {:.1f}..{:.1f} m (amplitude {:.0f} m), "
        "seed {}, {} octaves, collision {}, graphics {}",
        node->GetName().c_str(), vertices, vertices, span, minHeight, maxHeight, desc.amplitude_,
        desc.seed_, desc.octaves_, shape->GetCollisionShape() ? "active" : "MISSING",
        hasGraphics ? "on" : "off");
    return node;
}

}
