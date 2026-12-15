#pragma once

namespace DualIC4Varjo {

// Appended to the rectification and wave code. The filter selection and all
// decisions preceding a group barrier are uniform across the entire tile.
inline constexpr char kStereoFilterComputeHlsl[] = R"hlsl(
static const uint DARKEN = 1;
static const uint BLUR = 2;
static const uint BLUR_WAVE = 3;
static const uint OUTSIDE_BLUR = 4;

float OutsideMask(float2 deltaPixels)
{
    const float shortAxis = float(min(dstWidth, dstHeight));
    const float2 radii = max(filterRoi.zw, float2(1.0e-5f, 1.0e-5f));
    const float distance01 = length((deltaPixels / shortAxis) / radii);
    const float softness = max(1.0e-5f, effect.y / max(radii.x, radii.y));
    const float inner = filterMode == OUTSIDE_BLUR ? 1.0f : 1.0f - softness;
    return smoothstep(inner, 1.0f + softness, distance01);
}

// For each axis, only the center tile and two shifted copies are sampled.
// Pack the three ranges together, omitting the gaps when the radius exceeds
// TILE. A fractional radius needs one extra texel per side for interpolation.
int SourceOffset(int offset, int gap)
{
    return offset < 0 ? offset - gap : (offset >= TILE ? offset + gap : offset);
}

float4 BlurRow(int index, int inner, int outer, float fraction)
{
    float4 sides = tileSamples[index - inner] + tileSamples[index + inner];
    if (inner != outer) {
        float4 adjacent = tileSamples[index - outer] + tileSamples[index + outer];
        sides = lerp(sides, adjacent, fraction);
    }
    return sides + 2.0f * tileSamples[index];
}

void ApplyBlur(int2 tileMin, int2 lane, int2 last, float2 center)
{
    const int2 p = tileMin + lane;
    const float2 tileMax = float2(min(tileMin + TILE - 1, last));
    const float2 farthest = max(abs(float2(tileMin) - center), abs(tileMax - center));
    if (OutsideMask(farthest) * effect.w <= 1.0e-5f) {
        if (all(p <= last)) xrOutput[p] = SampleRemappedOutputPixel(float2(p));
        return;
    }

    const int radius = int(effect.z);
    const float fraction = effect.z - float(radius);
    const int inner = min(radius, TILE);
    const int outer = inner + (fraction > 0.0f ? 1 : 0);
    const int gap = radius - inner;
    const int extent = TILE + 2 * outer; // <= 26, 676 entries fit in tileSamples.
    [loop] for (int y = lane.y; y < extent; y += TILE) {
        [loop] for (int x = lane.x; x < extent; x += TILE) {
            const int2 offset = int2(SourceOffset(x - outer, gap), SourceOffset(y - outer, gap));
            const int2 q = clamp(tileMin + offset, int2(0, 0), last);
            tileSamples[y * extent + x] = SampleRemappedOutputPixel(float2(q));
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (any(p > last)) return;

    const int index = (lane.y + outer) * extent + lane.x + outer;
    const float4 original = tileSamples[index];
    const float amount = OutsideMask(float2(p) - center) * effect.w;
    if (amount <= 1.0e-5f) {
        xrOutput[p] = original;
        return;
    }

    // Separable [1,2,1] x [1,2,1] with linear interpolation in rectified
    // pixel space. Never read the output UAV while other groups are writing.
    float4 sides = BlurRow(index - inner * extent, inner, outer, fraction)
                 + BlurRow(index + inner * extent, inner, outer, fraction);
    if (inner != outer) {
        float4 adjacent = BlurRow(index - outer * extent, inner, outer, fraction)
                        + BlurRow(index + outer * extent, inner, outer, fraction);
        sides = lerp(sides, adjacent, fraction);
    }
    float4 blurred = (sides + 2.0f * BlurRow(index, inner, outer, fraction)) / 16.0f;
    xrOutput[p] = lerp(original, blurred, amount);
}

[numthreads(8, 8, 1)]
void main(uint3 group : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    const int2 tileMin = int2(group.xy) * TILE;
    const int2 lane = int2(threadId.xy);
    const int2 last = int2(dstWidth, dstHeight) - 1;
    if (filterMode == BLUR_WAVE) {
        ApplyBlurWave(tileMin, lane, last);
        return;
    }
    // Preserve the former Plane shader's UV convention at texel centers.
    const float2 center = filterRoi.xy * float2(dstWidth, dstHeight) - 0.5f;
    if (filterMode == BLUR || filterMode == OUTSIDE_BLUR) {
        ApplyBlur(tileMin, lane, last, center);
        return;
    }
    const int2 p = tileMin + lane;
    if (any(p > last)) return;
    float4 color = SampleRemappedOutputPixel(float2(p));
    if (filterMode == DARKEN) {
        color.rgb *= lerp(1.0f, effect.x, OutsideMask(float2(p) - center));
    }
    xrOutput[p] = color;
}
)hlsl";

} // namespace DualIC4Varjo
