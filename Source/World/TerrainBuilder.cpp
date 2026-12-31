#include "World/TerrainBuilder.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Terrain.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/IO/File.h>
#include <Urho3D/IO/FileSystem.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/Image.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include <STB/stb_image.h>
#include <STB/stb_image_write.h>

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

float SampleGridBilinear(const ea::vector<float>& grid, int vertsX, int vertsZ, float gx, float gz)
{
    const float cx = Clamp(gx, 0.0f, (float)(vertsX - 1));
    const float cz = Clamp(gz, 0.0f, (float)(vertsZ - 1));
    const int x0 = Min((int)floorf(cx), vertsX - 2);
    const int z0 = Min((int)floorf(cz), vertsZ - 2);
    const float fx = cx - (float)x0;
    const float fz = cz - (float)z0;
    const float v00 = grid[(unsigned)(z0 * vertsX + x0)];
    const float v10 = grid[(unsigned)(z0 * vertsX + x0 + 1)];
    const float v01 = grid[(unsigned)((z0 + 1) * vertsX + x0)];
    const float v11 = grid[(unsigned)((z0 + 1) * vertsX + x0 + 1)];
    return Lerp(Lerp(v00, v10, fx), Lerp(v01, v11, fx), fz);
}

float Smoothstep(float edge0, float edge1, float x)
{
    const float t = Clamp((x - edge0) / Max(edge1 - edge0, M_EPSILON), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Load a PNG heightmap (8-bit grayscale/RGB/RGBA, 16-bit grayscale, or Urho3D R+G 16-bit) and
/// bilinearly resample it to (vertsX, vertsZ) normalized [0, 1] units.
bool LoadHeightmapUnits(Context* context, const ea::string& resourcePath, int vertsX, int vertsZ,
    ea::vector<float>& outUnits)
{
    auto* cache = context->GetSubsystem<ResourceCache>();
    AbstractFilePtr file = cache ? cache->GetFile(resourcePath, false) : AbstractFilePtr();
    if (!file || file->GetSize() == 0)
    {
        URHO3D_LOGERROR("Terrain heightmap '{}' could not be opened", resourcePath.c_str());
        return false;
    }

    ea::vector<unsigned char> encoded(file->GetSize());
    if (file->Read(encoded.data(), encoded.size()) != encoded.size())
    {
        URHO3D_LOGERROR("Terrain heightmap '{}' read failed", resourcePath.c_str());
        return false;
    }

    int imgW = 0;
    int imgH = 0;
    int comp = 0;
    ea::vector<float> src;

    if (stbi_is_16_bit_from_memory(encoded.data(), (int)encoded.size()))
    {
        stbi_us* raw16 = stbi_load_16_from_memory(encoded.data(), (int)encoded.size(), &imgW, &imgH, &comp, 0);
        if (!raw16 || imgW < 2 || imgH < 2 || comp < 1)
        {
            if (raw16)
                stbi_image_free(raw16);
            URHO3D_LOGERROR("Terrain 16-bit heightmap '{}' decode failed", resourcePath.c_str());
            return false;
        }
        src.resize((unsigned)(imgW * imgH));
        for (int i = 0; i < imgW * imgH; ++i)
        {
            const stbi_us* px = raw16 + i * comp;
            if (comp >= 3)
                src[(unsigned)i] = (0.299f * (float)px[0] + 0.587f * (float)px[1] + 0.114f * (float)px[2]) / 65535.0f;
            else
                src[(unsigned)i] = (float)px[0] / 65535.0f;
        }
        stbi_image_free(raw16);
    }
    else
    {
        stbi_uc* raw8 = stbi_load_from_memory(encoded.data(), (int)encoded.size(), &imgW, &imgH, &comp, 0);
        if (!raw8 || imgW < 2 || imgH < 2 || comp < 1)
        {
            if (raw8)
                stbi_image_free(raw8);
            URHO3D_LOGERROR("Terrain 8-bit heightmap '{}' decode failed", resourcePath.c_str());
            return false;
        }

        bool isRG16 = (comp == 2);
        if (!isRG16 && comp >= 3)
        {
            bool allBlueZero = true;
            bool anyRNeqG = false;
            for (int i = 0; i < imgW * imgH; ++i)
            {
                const stbi_uc* px = raw8 + i * comp;
                if (px[2] != 0)
                {
                    allBlueZero = false;
                    break;
                }
                if (px[0] != px[1])
                    anyRNeqG = true;
            }
            isRG16 = allBlueZero && anyRNeqG;
        }

        src.resize((unsigned)(imgW * imgH));
        for (int i = 0; i < imgW * imgH; ++i)
        {
            const stbi_uc* px = raw8 + i * comp;
            if (isRG16)
                src[(unsigned)i] = (float)((unsigned)px[0] * 256u + (unsigned)px[1]) / 65535.0f;
            else if (comp >= 3)
                src[(unsigned)i] = (0.299f * (float)px[0] + 0.587f * (float)px[1] + 0.114f * (float)px[2]) / 255.0f;
            else
                src[(unsigned)i] = (float)px[0] / 255.0f;
        }
        stbi_image_free(raw8);
    }

    outUnits.resize((unsigned)(vertsX * vertsZ));
    for (int z = 0; z < vertsZ; ++z)
    {
        // Image row 0 is North (z = vertsZ - 1), matching Terrain's vertical convention.
        const float py = ((float)(vertsZ - 1 - z) / (float)Max(vertsZ - 1, 1)) * (float)(imgH - 1);
        const int y0 = Min((int)floorf(py), imgH - 2);
        const float fy = py - (float)y0;
        for (int x = 0; x < vertsX; ++x)
        {
            const float px = ((float)x / (float)Max(vertsX - 1, 1)) * (float)(imgW - 1);
            const int x0 = Min((int)floorf(px), imgW - 2);
            const float fx = px - (float)x0;
            const float v00 = src[(unsigned)(y0 * imgW + x0)];
            const float v10 = src[(unsigned)(y0 * imgW + x0 + 1)];
            const float v01 = src[(unsigned)((y0 + 1) * imgW + x0)];
            const float v11 = src[(unsigned)((y0 + 1) * imgW + x0 + 1)];
            outUnits[(unsigned)(z * vertsX + x)] = Lerp(Lerp(v00, v10, fx), Lerp(v01, v11, fx), fy);
        }
    }

    URHO3D_LOGINFO("Terrain heightmap '{}' loaded ({}x{}, {} ch) -> {}x{}",
        resourcePath.c_str(), imgW, imgH, comp, vertsX, vertsZ);
    return true;
}

void ExportHeightmapPng(Context* context, const ea::string& path, int vertsX, int vertsZ,
    const ea::vector<float>& finalUnits)
{
    ea::string outPath = path;
    if (!outPath.empty() && outPath[0] != '/')
        outPath = ea::string(NR_PROJECT_ROOT) + "/" + outPath;

    if (auto* fs = context->GetSubsystem<FileSystem>())
        fs->CreateDir(GetPath(outPath));

    ea::vector<unsigned char> rgba((unsigned)(vertsX * vertsZ * 4));
    for (int z = 0; z < vertsZ; ++z)
    {
        const int row = vertsZ - 1 - z;
        for (int x = 0; x < vertsX; ++x)
        {
            const float unit = finalUnits[(unsigned)(z * vertsX + x)];
            const unsigned sample = (unsigned)Clamp(unit * 65535.0f + 0.5f, 0.0f, 65535.0f);
            unsigned char* dst = rgba.data() + (row * vertsX + x) * 4;
            dst[0] = (unsigned char)(sample >> 8);
            dst[1] = (unsigned char)(sample & 0xffu);
            dst[2] = 0;
            dst[3] = 255;
        }
    }

    if (stbi_write_png(outPath.c_str(), vertsX, vertsZ, 4, rgba.data(), vertsX * 4))
        URHO3D_LOGINFO("Terrain exported 16-bit R+G heightmap to '{}'", outPath.c_str());
    else
        URHO3D_LOGWARNING("Terrain failed to export heightmap to '{}'", outPath.c_str());
}

/// Build a terrain-spanning albedo texture tinted by elevation, slope, curved roadbeds, and the
/// base pads so hills, ridges, ski ramps, and roads read clearly both from the air and at 40 m/s.
SharedPtr<Texture2D> BuildTerrainAlbedo(Context* context, const TerrainDesc& desc, int vertsX, int vertsZ,
    const ea::vector<float>& finalUnits, const ea::vector<float>& padWeights,
    const ea::vector<float>& roadWeights)
{
    const int quadsX = vertsX - 1;
    const int quadsZ = vertsZ - 1;
    const int texSizeX = 512;
    const int texSizeZ = (vertsZ == vertsX)
        ? 512
        : Clamp((int)floorf(512.0f * (float)quadsZ / (float)quadsX + 0.5f), 256, 1024);

    SharedPtr<Image> albedo = MakeShared<Image>(context);
    albedo->SetSize(texSizeX, texSizeZ, 4);
    unsigned char* out = albedo->GetData();

    const float cellMetresX = ((float)quadsX * desc.spacing_) / (float)(texSizeX - 1);
    const float cellMetresZ = ((float)quadsZ * desc.spacing_) / (float)(texSizeZ - 1);
    const float stepX = (float)quadsX / (float)(texSizeX - 1);
    const float stepZ = (float)quadsZ / (float)(texSizeZ - 1);

    // Readable Tribes-inspired outdoor palette: sage valley grass, sunlit highland grass, exposed
    // warm rock on ski slopes, dusty ochre road valleys, and cool gravel inside the base pads.
    const Color valleyGrass(0.28f, 0.40f, 0.20f);
    const Color highlandGrass(0.46f, 0.54f, 0.30f);
    const Color peakRock(0.56f, 0.54f, 0.49f);
    const Color slopeRock(0.45f, 0.43f, 0.37f);
    const Color roadDirt(0.56f, 0.49f, 0.36f);
    const Color padConcrete(0.43f, 0.45f, 0.48f);

    for (int tz = 0; tz < texSizeZ; ++tz)
    {
        const float gz = ((float)tz / (float)(texSizeZ - 1)) * (float)quadsZ;
        const int row = texSizeZ - 1 - tz;
        for (int tx = 0; tx < texSizeX; ++tx)
        {
            const float gx = ((float)tx / (float)(texSizeX - 1)) * (float)quadsX;

            const float u = SampleGridBilinear(finalUnits, vertsX, vertsZ, gx, gz);
            const float padW = SampleGridBilinear(padWeights, vertsX, vertsZ, gx, gz);
            const float roadW = SampleGridBilinear(roadWeights, vertsX, vertsZ, gx, gz);

            // Surface slope via central difference over neighbouring texels.
            const float hL = SampleGridBilinear(finalUnits, vertsX, vertsZ, gx - stepX, gz) * desc.amplitude_;
            const float hR = SampleGridBilinear(finalUnits, vertsX, vertsZ, gx + stepX, gz) * desc.amplitude_;
            const float hD = SampleGridBilinear(finalUnits, vertsX, vertsZ, gx, gz - stepZ) * desc.amplitude_;
            const float hU = SampleGridBilinear(finalUnits, vertsX, vertsZ, gx, gz + stepZ) * desc.amplitude_;
            const float dhdx = (hR - hL) / (2.0f * cellMetresX);
            const float dhdz = (hU - hD) / (2.0f * cellMetresZ);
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

            // Base courtyard pads.
            const float padBlend = Smoothstep(0.86f, 0.98f, padW);
            color = color.Lerp(padConcrete, padBlend * 0.90f);

            // Subtle topographic contour lines every 15 m + fine mottling for skiing speed sense.
            const float heightM = desc.position_.y_ + u * desc.amplitude_;
            const float band = fmodf(Max(heightM, 0.0f), 15.0f) / 15.0f;
            const float contour = (band < 0.06f || band > 0.94f) ? -0.032f : 0.0f;
            const float grain = (ValueNoise((float)tx * 0.14f, (float)tz * 0.14f, desc.seed_ + 77u) - 0.5f) * 0.08f
                + (LatticeValue(tx, tz, desc.seed_ + 991u) - 0.5f) * 0.03f;
            const float delta = contour + grain;

            unsigned char* px = out + (row * texSizeX + tx) * 4;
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

float PadRectWeight(const TerrainPadDesc& pad, float worldX, float worldZ)
{
    if (pad.size_.x_ <= 0.0f || pad.size_.y_ <= 0.0f || pad.blend_ <= 0.0f)
        return 0.0f;

    const float halfX = pad.size_.x_ * 0.5f;
    const float halfZ = pad.size_.y_ * 0.5f;
    const float outsideX = Max(0.0f, Abs(worldX - pad.centre_.x_) - halfX);
    const float outsideZ = Max(0.0f, Abs(worldZ - pad.centre_.y_) - halfZ);
    const float outside = sqrtf(outsideX * outsideX + outsideZ * outsideZ);
    if (outside >= pad.blend_)
        return 0.0f;

    const float t = outside / pad.blend_;
    return 0.5f * (1.0f + cosf(t * M_PI));
}

/// Smooth union of all configured pads (multi-pad array or singular fallback pad).
void EvaluatePadsAt(const TerrainDesc& desc, float worldX, float worldZ, float& outWeight, float& outHeight)
{
    outWeight = 0.0f;
    outHeight = desc.position_.y_;

    if (!desc.pads_.empty())
    {
        float oneMinusProd = 1.0f;
        float weightSum = 0.0f;
        float heightSum = 0.0f;
        for (const TerrainPadDesc& pad : desc.pads_)
        {
            const float w = PadRectWeight(pad, worldX, worldZ);
            if (w <= 0.0f)
                continue;
            oneMinusProd *= (1.0f - w);
            weightSum += w;
            heightSum += w * pad.height_;
        }
        outWeight = 1.0f - oneMinusProd;
        if (weightSum > M_EPSILON)
            outHeight = heightSum / weightSum;
        return;
    }

    if (desc.pad_)
    {
        TerrainPadDesc singular;
        singular.centre_ = desc.padCentre_;
        singular.size_ = desc.padSize_;
        singular.height_ = desc.padHeight_;
        singular.blend_ = desc.padBlend_;
        outWeight = PadRectWeight(singular, worldX, worldZ);
        outHeight = desc.padHeight_;
    }
}

float DetailUnitAt(const TerrainDesc& desc, int x, int z, int quadsX, int quadsZ)
{
    const float spanX = (float)quadsX * desc.spacing_;
    const float spanZ = (float)quadsZ * desc.spacing_;
    const float refSpan = Min(spanX, spanZ);
    const float u = ((float)x / (float)quadsX) * (spanX / refSpan);
    const float v = ((float)z / (float)quadsZ) * (spanZ / refSpan);
    const float val = TerrainNoise(u, v, desc.seed_ + 1013u, desc.detailOctaves_, desc.detailFrequency_);
    const float ridgeRaw = TerrainNoise(u, v, desc.seed_ + 2027u, Max(1, desc.detailOctaves_ - 1),
        desc.detailFrequency_ * 0.7f);
    const float ridge = 1.0f - fabsf(2.0f * ridgeRaw - 1.0f);
    const float combined = 0.7f * val + 0.3f * ridge;
    return (combined - 0.5f) * (desc.detailAmplitude_ / desc.amplitude_);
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
    outFloor = !desc.pads_.empty() ? desc.pads_[0].height_ : (desc.pad_ ? desc.padHeight_ : desc.position_.y_);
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
    const int quadsX = desc.size_ > 1 ? desc.size_ : 1;
    if (desc.sizeZ_ <= 0)
    {
        const float u = (float)x / (float)quadsX;
        const float v = (float)z / (float)quadsX;
        const float noise = TerrainNoise(u, v, desc.seed_, desc.octaves_, desc.frequency_);
        // Centre the range on the description's own y datum, so amplitude really is peak to trough.
        return (noise - 0.5f) * desc.amplitude_;
    }

    const int quadsZ = desc.sizeZ_ > 1 ? desc.sizeZ_ : quadsX;
    const float spanX = (float)quadsX * desc.spacing_;
    const float spanZ = (float)quadsZ * desc.spacing_;
    const float refSpan = spanX;
    const float u = ((float)x / (float)quadsX) * (spanX / refSpan);
    const float v = ((float)z / (float)quadsZ) * (spanZ / refSpan);
    const float noise = TerrainNoise(u, v, desc.seed_, desc.octaves_, desc.frequency_);
    return (noise - 0.5f) * desc.amplitude_;
}

Node* BuildTerrain(Context* context, Scene* scene, const TerrainDesc& desc, Material* material)
{
    const int quadsX = desc.size_;
    const int quadsZ = desc.sizeZ_ > 0 ? desc.sizeZ_ : desc.size_;
    if (quadsX < 2 || quadsZ < 2)
    {
        URHO3D_LOGERROR("Terrain '{}' needs a size of at least 2 quads", desc.name_.c_str());
        return nullptr;
    }
    if (desc.amplitude_ <= 0.0f)
    {
        URHO3D_LOGERROR("Terrain '{}' needs a positive amplitude", desc.name_.c_str());
        return nullptr;
    }
    if ((quadsX % 32) != 0 || (quadsZ % 32) != 0)
    {
        URHO3D_LOGWARNING("Terrain '{}' size {}x{} is not a multiple of 32 (Terrain patchSize)",
            desc.name_.c_str(), quadsX, quadsZ);
    }

    // Terrain's heightmap dimensions must be a multiple of patchSize (32) plus one, so a level's
    // "size" in quads becomes size+1 samples.
    const int vertsX = quadsX + 1;
    const int vertsZ = quadsZ + 1;
    const float spanX = (float)quadsX * desc.spacing_;
    const float spanZ = (float)quadsZ * desc.spacing_;

    // Terrain centres its patches on the node, while a level file names the corner. Offset the node by
    // half a span so the corner a designer wrote down is the corner on the ground.
    Node* node = scene->CreateChild(desc.name_.empty() ? "Terrain" : desc.name_);
    node->SetPosition(
        Vector3(desc.position_.x_ + spanX * 0.5f, desc.position_.y_, desc.position_.z_ + spanZ * 0.5f));

    ea::vector<float> loadedUnits;
    const bool hasLoadedHeightmap = !desc.heightmap_.empty()
        && LoadHeightmapUnits(context, desc.heightmap_, vertsX, vertsZ, loadedUnits);

    ea::vector<float> heights;
    float lowest = 0.0f;
    float highest = 0.0f;
    if (!hasLoadedHeightmap)
    {
        // Sample the fractal once. Raw value noise never quite reaches its extremes (the octaves average
        // towards the middle), so the samples are rescaled to the full requested amplitude afterwards:
        // "peak-to-trough" then means what a level author reads it as rather than a number the noise
        // happens to land near. The rescale is a pure function of the samples, so it stays deterministic.
        heights.resize((unsigned)(vertsX * vertsZ));
        for (int z = 0; z < vertsZ; ++z)
        {
            for (int x = 0; x < vertsX; ++x)
            {
                const float height = TerrainHeightAt(desc, x, z);
                const unsigned index = (unsigned)(z * vertsX + x);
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
    }
    const float spread = Max(highest - lowest, M_EPSILON);

    // 16-bit samples: one byte over a 70 m amplitude is 0.27 m per step, which shows up as terracing
    // on a shallow ski slope. Red carries the high byte and green the low, as Terrain expects.
    auto* image = new Image(context);
    image->SetSize(vertsX, vertsZ, 2);
    unsigned char* pixels = image->GetData();

    // Cached per-vertex fields used to paint the procedural slope/elevation/road albedo texture.
    ea::vector<float> finalUnits((unsigned)(vertsX * vertsZ), 0.0f);
    ea::vector<float> padWeights((unsigned)(vertsX * vertsZ), 0.0f);
    ea::vector<float> roadWeights((unsigned)(vertsX * vertsZ), 0.0f);

    // A site is damped towards the middle height, but "the middle of the noise" is not a number a
    // level author can write down. These track what the site actually came out at so the base's
    // reference ground can be set to the ground it is standing on.
    float siteMin = 0.0f;
    float siteMax = 0.0f;
    float siteSum = 0.0f;
    unsigned siteCount = 0;
    float centreHeight = 0.0f;
    float centreDistance = M_LARGE_VALUE;

    for (int z = 0; z < vertsZ; ++z)
    {
        for (int x = 0; x < vertsX; ++x)
        {
            const unsigned sampleIndex = (unsigned)(z * vertsX + x);
            float unit = 0.0f;
            float wPad = 0.0f;
            float wRoad = 0.0f;

            if (hasLoadedHeightmap)
            {
                unit = Clamp(loadedUnits[sampleIndex], 0.0f, 1.0f);
            }
            else
            {
                // 0 at the description's y datum, 1 at amplitude above it.
                unit = (heights[sampleIndex] - lowest) / spread;
                if (desc.hasHillFloor_)
                {
                    const float hillMinUnit = Clamp((desc.hillFloor_ - desc.position_.y_) / desc.amplitude_, 0.0f, 1.0f);
                    unit = hillMinUnit + unit * (1.0f - hillMinUnit);
                }
            }

            const float worldX = desc.position_.x_ + (float)x * desc.spacing_;
            const float worldZ = desc.position_.z_ + (float)z * desc.spacing_;

            if (!hasLoadedHeightmap || desc.applyModifiersToHeightmap_)
            {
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

                // Level pads and floor-levelled road valleys together with a smooth union
                // (1 - (1 - wPad)(1 - wRoad)) so roads open directly into base basins with no ring or
                // ridge between them, while surrounding hills keep their full height.
                float padHeight = desc.position_.y_;
                EvaluatePadsAt(desc, worldX, worldZ, wPad, padHeight);
                float roadFloor = padHeight;
                RoadValleyAt(desc, worldX, worldZ, wRoad, roadFloor);
                const float wLow = 1.0f - (1.0f - wPad) * (1.0f - wRoad);

                if (desc.detailAmplitude_ > 0.0f)
                {
                    const float detail = DetailUnitAt(desc, x, z, quadsX, quadsZ) * relief * (1.0f - wLow);
                    unit = Clamp(unit + detail, 0.0f, 1.0f);
                }

                if (wLow > 0.0f)
                {
                    const float floorHeight = wPad > 0.0f
                        ? (padHeight * wPad + roadFloor * (1.0f - wPad))
                        : roadFloor;
                    const float floorUnit = Clamp((floorHeight - desc.position_.y_) / desc.amplitude_, 0.0f, 1.0f);
                    unit = Lerp(unit, floorUnit, wLow);
                }

                if (desc.waveAmplitude_ > 0.0f)
                {
                    const float padClear = 1.0f - Smoothstep(0.0f, 0.10f, wPad);
                    const float roadBedClear = 1.0f - Smoothstep(0.55f, 0.88f, wRoad);
                    const float waveMask = padClear * roadBedClear;
                    if (waveMask > 0.0f)
                    {
                        const float k1 = 2.0f * M_PI / Max(desc.waveWavelength_, 8.0f);
                        const float k2 = k1 * 1.37f;
                        const float k3 = k1 * 0.79f;
                        const float phase = (float)(desc.seed_ % 997u) * 0.01f;
                        const float p1 = (worldX * 0.866f + worldZ * 0.500f) * k1 + phase;
                        const float p2 = (worldX * -0.342f + worldZ * 0.940f) * k2 + phase * 1.7f;
                        const float p3 = (worldX * 0.574f - worldZ * 0.819f) * k3 + phase * 2.3f;
                        const float waveSample = 0.50f * sinf(p1) + 0.30f * sinf(p2) + 0.20f * sinf(p3);
                        const float waveUnit = (desc.waveAmplitude_ * waveSample * waveMask) / desc.amplitude_;
                        unit = Clamp(unit + waveUnit, 0.0f, 1.0f);
                    }
                }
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

            finalUnits[sampleIndex] = unit;
            padWeights[sampleIndex] = wPad;
            roadWeights[sampleIndex] = wRoad;

            // Image row 0 is the north edge and Terrain flips the rows on load; writing the grid
            // bottom-up here keeps vertex (x, 0) at the description's own corner.
            const int row = vertsZ - 1 - z;
            const unsigned sample = (unsigned)Clamp(unit * 65535.0f + 0.5f, 0.0f, 65535.0f);
            unsigned char* pixel = pixels + (row * vertsX + x) * 2;
            pixel[0] = (unsigned char)(sample >> 8);
            pixel[1] = (unsigned char)(sample & 0xffu);
        }
    }

    if (!desc.exportHeightmap_.empty())
        ExportHeightmapPng(context, desc.exportHeightmap_, vertsX, vertsZ, finalUnits);

    if (desc.site_ && siteCount > 0)
    {
        URHO3D_LOGINFO("Terrain '{}': site spans {:.1f}..{:.1f} m, mean {:.1f}, centre {:.1f}; set the "
            "base's \"ground\" to a flat spot inside that range",
            desc.name_.c_str(), siteMin, siteMax, siteSum / (float)siteCount, centreHeight);
    }

    const bool hasGraphics = context->GetSubsystem<Graphics>() != nullptr;
    if (hasGraphics && material)
    {
        if (SharedPtr<Texture2D> albedo = BuildTerrainAlbedo(context, desc, vertsX, vertsZ, finalUnits,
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
        const unsigned count = (unsigned)(vertsX * vertsZ);
        minHeight = maxHeight = data[0];
        for (unsigned i = 1; i < count; ++i)
        {
            minHeight = Min(minHeight, data[i]);
            maxHeight = Max(maxHeight, data[i]);
        }
    }
    URHO3D_LOGINFO(
        "Terrain '{}': {}x{} samples, {:.0f}x{:.0f} m, height {:.1f}..{:.1f} m (amplitude {:.0f} m), "
        "seed {}, {} octaves, detail {:.1f} m, collision {}, graphics {}",
        node->GetName().c_str(), vertsX, vertsZ, spanX, spanZ, minHeight, maxHeight, desc.amplitude_,
        desc.seed_, desc.octaves_, desc.detailAmplitude_,
        shape->GetCollisionShape() ? "active" : "MISSING", hasGraphics ? "on" : "off");
    return node;
}

}
