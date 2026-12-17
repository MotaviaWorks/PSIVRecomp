/*
 * CRT - Guest - Nomask w. Curvature
 * Cut-down version by DariusG, adapted here from the libretro Slang shader
 * to SDL3's Direct3D 12 custom fragment-shader interface.
 *
 * Copyright (C) 2017-2018 guest(r) - guest.r@gmail.com
 * Includes work by DariusG.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program. If not, see <https://www.gnu.org/licenses/>.
 */

Texture2D<float4> Source : register(t0, space2);
SamplerState SourceSampler : register(s0, space2);

cbuffer CRTParams : register(b0, space3)
{
    float4 SourceSize;       // width, height, reciprocal width, reciprocal height
    float4 OriginalSize;     // unscaled game width and height
    float4 OutputSize;       // destination width, height, reciprocal width, reciprocal height
    float4 DestRect;         // destination x, y, width, height in renderer pixels
    float brightboost;
    float sat;
    float scanline;
    float beam_min;
    float beam_max;
    float h_sharp;
    float shadowMask;
    float masksize;
    float mcut;
    float maskDark;
    float maskLight;
    float CGWG;
    float warpX;
    float warpY;
    float gamma_out;
    float vignette;
};

float3 SampleBorder(float2 uv)
{
    if (uv.x < 0.0f || uv.y < 0.0f || uv.x > 1.0f || uv.y > 1.0f)
        return float3(0.0f, 0.0f, 0.0f);
    float3 encoded = Source.Sample(SourceSampler, uv).rgb;
    return pow(max(encoded, 0.0f.xxx), 2.4f);
}

float ScanlineWeight(float y, float luminance, float vignetteAmount)
{
    float scan = lerp(scanline - 2.0f, scanline, y);
    float beam = lerp(beam_min + vignetteAmount, beam_max + vignetteAmount, luminance);
    float exponent = y * beam;
    return exp2(-scan * exponent * exponent);
}

float3 Mask(float2 pos, float3 color)
{
    pos = floor(pos / masksize);
    float3 mask = float3(maskDark, maskDark, maskDark);

    if (shadowMask == -1.0f)
    {
        mask = float3(1.0f, 1.0f, 1.0f);
    }
    else if (shadowMask == 0.0f)
    {
        pos.x = frac(pos.x * 0.5f);
        float mc = 1.0f - CGWG;
        if (pos.x < 0.5f)
            mask = float3(1.1f, mc, 1.1f);
        else
            mask = float3(mc, 1.1f, mc);
    }
    else if (shadowMask == 1.0f)
    {
        float lineMask = maskLight;
        float odd = 0.0f;
        if (frac(pos.x / 6.0f) < 0.5f) odd = 1.0f;
        if (frac((pos.y + odd) / 2.0f) < 0.5f) lineMask = maskDark;
        pos.x = frac(pos.x / 3.0f);
        if (pos.x < 0.333f) mask.b = maskLight;
        else if (pos.x < 0.666f) mask.g = maskLight;
        else mask.r = maskLight;
        mask *= lineMask;
    }
    else if (shadowMask == 2.0f)
    {
        pos.x = frac(pos.x / 3.0f);
        if (pos.x < 0.333f) mask.b = maskLight;
        else if (pos.x < 0.666f) mask.g = maskLight;
        else mask.r = maskLight;
    }
    else if (shadowMask == 3.0f)
    {
        pos.x = frac((pos.x + pos.y * 3.0f) / 6.0f);
        if (pos.x < 0.333f) mask.b = maskLight;
        else if (pos.x < 0.666f) mask.g = maskLight;
        else mask.r = maskLight;
    }
    else if (shadowMask == 4.0f)
    {
        pos.xy = floor(pos.xy * float2(1.0f, 0.5f));
        pos.x = frac((pos.x + pos.y * 3.0f) / 6.0f);
        if (pos.x < 0.333f) mask.b = maskLight;
        else if (pos.x < 0.666f) mask.g = maskLight;
        else mask.r = maskLight;
    }
    else if (shadowMask == 5.0f)
    {
        float mx = max(max(color.r, color.g), color.b);
        float value = min(1.25f * max(mx - mcut, 0.0f) / (1.0f - mcut),
                          maskDark + 0.2f * (1.0f - maskDark) * mx);
        float adj = 0.8f * maskLight - 0.5f * (0.8f * maskLight - 1.0f) * mx + 0.75f * (1.0f - mx);
        mask = value.xxx;
        pos.x = frac(pos.x / 2.0f);
        if (pos.x < 0.5f) { mask.r = adj; mask.b = adj; }
        else mask.g = adj;
    }
    else if (shadowMask == 6.0f)
    {
        float mx = max(max(color.r, color.g), color.b);
        float value = min(1.33f * max(mx - mcut, 0.0f) / (1.0f - mcut),
                          maskDark + 0.225f * (1.0f - maskDark) * mx);
        float adj = 0.8f * maskLight - 0.5f * (0.8f * maskLight - 1.0f) * mx + 0.75f * (1.0f - mx);
        mask = value.xxx;
        pos.x = frac(pos.x / 3.0f);
        if (pos.x < 0.333f) mask.r = adj;
        else if (pos.x < 0.666f) mask.g = adj;
        else mask.b = adj;
    }
    else if (shadowMask == 7.0f)
    {
        float mc = 1.0f - CGWG;
        float mx = max(max(color.r, color.g), color.b);
        float value = min(1.6f * max(mx - mcut, 0.0f) / (1.0f - mcut), mc);
        mask = value.xxx;
        pos.x = frac(pos.x / 2.0f);
        if (pos.x < 0.5f) mask = (1.0f + 0.6f * (1.0f - mx)).xxx;
    }
    else if (shadowMask == 8.0f)
    {
        float lineMask = maskLight;
        float odd = 0.0f;
        if (frac(pos.x / 4.0f) < 0.5f) odd = 1.0f;
        if (frac((pos.y + odd) / 2.0f) < 0.5f) lineMask = maskDark;
        pos.x = frac(pos.x / 2.0f);
        if (pos.x < 0.5f) { mask.r = maskLight; mask.b = maskLight; }
        else mask.g = maskLight;
        mask *= lineMask;
    }
    else if (shadowMask == 9.0f)
    {
        float3 alternate = float3(maskDark, maskDark, maskDark);
        float left = frac(pos.x / 6.0f) < 0.5f ? 1.0f : 0.0f;
        float m = frac(pos.x / 3.0f);
        if (m < 0.3333f) alternate.b = 0.9f;
        else if (m < 0.6666f) alternate.g = 0.9f;
        else alternate.r = 0.9f;
        if ((fmod(pos.y, 2.0f) == 1.0f && left == 1.0f) ||
            (fmod(pos.y, 2.0f) == 0.0f && left == 0.0f))
            alternate *= maskLight;
        return alternate;
    }
    else if (shadowMask == 10.0f)
    {
        float3 alternate = float3(maskDark, maskDark, maskDark);
        float lineMask = maskLight;
        float odd = frac(pos.x / 6.0f) < 0.5f ? 1.0f : 0.0f;
        if (frac((pos.y + odd) / 2.0f) < 0.5f) lineMask = 1.0f;
        float m = frac(pos.x / 3.0f);
        if (m > 0.3333f) { alternate.r = 1.0f; alternate.b = 1.0f; }
        else if (m > 0.6666f) alternate.g = 1.0f;
        else alternate = mcut.xxx;
        if (m > 0.333f) alternate *= lineMask;
        return alternate;
    }

    return mask;
}

float2 Warp(float2 pos)
{
    pos = pos * 2.0f - 1.0f;
    pos *= float2(1.0f + pos.y * pos.y * warpX,
                  1.0f + pos.x * pos.x * warpY);
    return pos * 0.5f + 0.5f;
}

/* Match the textured-vertex output used by SDL's GPU renderer. */
struct PSInput
{
    float4 color : COLOR0;
    float2 texCoord : TEXCOORD0;
};

float4 main(PSInput input) : SV_Target0
{
    float2 vTexCoord = input.texCoord * 1.0001f;
    float2 pos = Warp(vTexCoord);
    float2 sourcePos = pos * SourceSize.xy;
    float2 fp = frac(sourcePos);
    float2 ps = SourceSize.zw;
    float2 pC4 = floor(sourcePos) * ps + 0.5f * ps;

    float f = fp.y;
    if (OriginalSize.y > 400.0f) f = 1.0f;

    float3 ul = SampleBorder(pC4);
    float3 ur = SampleBorder(pC4 - float2(ps.x, 0.0f));
    float3 dl = SampleBorder(pC4 + float2(0.0f, ps.y));
    float3 dr = SampleBorder(pC4 + float2(-ps.x, ps.y));

    float lx = pow(fp.x, h_sharp);
    float rx = pow(1.0f - fp.x, h_sharp);
    float3 color1 = (ur * rx + ul * lx) / max(lx + rx, 0.000001f);
    float3 color2 = (dr * rx + dl * lx) / max(lx + rx, 0.000001f);
    color1 *= color1;
    color2 *= color2;

    const float3 lumweight = float3(0.3f, 0.6f, 0.1f);
    float lum = dot(color1, lumweight);
    float lum2 = dot(color2, lumweight);
    float v = 0.0f;
    if (vignette > 0.0f)
    {
        v = vTexCoord.x - 0.5f;
        v *= v;
    }

    float3 color = color1 * ScanlineWeight(f, lum, v) +
                   color2 * ScanlineWeight(1.0f - f, lum2, v);
    color *= Mask(vTexCoord * OutputSize.xy, color);
    color = pow(max(color, 0.0f.xxx), gamma_out);
    float gray = dot(lumweight, color);
    color *= lerp(1.0f, brightboost, lum);
    color = lerp(gray.xxx, color, sat);
    color = pow(max(color, 0.0f.xxx), 1.0f / 2.4f);
    return float4(color, 1.0f) * input.color;
}
