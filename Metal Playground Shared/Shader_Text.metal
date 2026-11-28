//
//  TextShaders.metal
//  Metal_Primitive_Playground
//
//  Created by Rayner Tan on 2/8/25.
//

#include <metal_stdlib>
using namespace metal;
#include "ShaderTypes.h"

struct TextFragmentUniforms {
    float distanceRange;
};

struct GlyphInstanceData {
    float4 posRect;     // 16 bytes: (x0, y0, x1, y1)
    float4 uvRect;      // 16 bytes: (u0, v0, u1, v1)
    float4 textColor;   // 16 bytes: (r, g, b, a)
    uint4 __padding;    // 16 bytes -> 64 bytes total
};

struct VertexOut {
    float4 position [[position]];
    float4 textCol;
    float2 uv;
};

// MARK: - Vertex Shader
vertex VertexOut vertex_text(uint vertexId [[vertex_id]],
                             uint instanceId [[instance_id]],
                             const constant GlyphInstanceData *instances [[buffer(TextBufferIndexVertices)]],
                             const constant float4x4 &projection_matrix [[buffer(TextBufferIndexProjectionMatrix)]])
{
    const GlyphInstanceData glyph = instances[instanceId];

    // Triangle strip corners: 0 = bottom-left, 1 = bottom-right, 2 = top-left, 3 = top-right
    float2 pos = float2(
        (vertexId & 1) ? glyph.posRect.z : glyph.posRect.x,
        (vertexId & 2) ? glyph.posRect.w : glyph.posRect.y
    );

    // uvRect = (u0, v0_top, u1, v1_bottom)
    float2 uv = float2(
        (vertexId & 1) ? glyph.uvRect.z : glyph.uvRect.x,
        (vertexId & 2) ? glyph.uvRect.y : glyph.uvRect.w
    );

    VertexOut out;
    out.position = projection_matrix * float4(pos, 0.0, 1.0);
    out.uv = uv;
    out.textCol = glyph.textColor;
    return out;
}

// MARK: - Fragment Shader
fragment float4 fragment_text(VertexOut in [[stage_in]],
                              texture2d<float> sdfTexture [[texture(0)]],
                              constant TextFragmentUniforms &uniforms [[buffer(0)]],
                              const sampler samp [[sampler(0)]])
{
    float3 msdf = sdfTexture.sample(samp, in.uv).rgb;
    float sd = median3(msdf.r, msdf.g, msdf.b);

    float screenPxRange = max(fwidth(sd), 1e-4); // Prevent divide-by-zero or zero smoothing
    float edgeOffset = screenPxRange / uniforms.distanceRange;
    float bias = -0.00;
    
    float alpha = smoothstep(0.5 + bias - edgeOffset, 0.5 + bias + edgeOffset, sd);
    return float4(in.textCol.rgb, in.textCol.a * alpha);
    
    
    // TODO: Possible future features such as outline and drop shadow.
}
