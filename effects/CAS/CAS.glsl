//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME CAS

//!PARAMETER
//!LABEL Sharpness
//!DEFAULT 0.4
//!MIN 0
//!MAX 1
//!STEP 0.01
float sharpness;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!TEXTURE INPUT
SamplerState sam;

//!COMMON
// 局部 min/max：3x3 邻域 + 中心（用于抑制锐化振铃）
vec3 LocalMin(vec3 c, vec3 n, vec3 s, vec3 w, vec3 e, vec3 nw, vec3 ne, vec3 sw, vec3 se)
{
    return min(min(min(min(n, s), min(e, w)), min(min(nw, ne), min(sw, se))), c);
}

vec3 LocalMax(vec3 c, vec3 n, vec3 s, vec3 w, vec3 e, vec3 nw, vec3 ne, vec3 sw, vec3 se)
{
    return max(max(max(max(n, s), max(e, w)), max(max(nw, ne), max(sw, se))), c);
}

//!PASS 1
//!DESC AMD FidelityFX 对比度自适应锐化（3x3 邻域，负旁瓣 + 局部钳制）
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16, 16
//!NUM_THREADS 8, 8, 1
void Pass1(uint2 blockStart, uint3 threadId)
{
    uvec2 outSize = GetOutputSize();
    uint2 p = blockStart + threadId.xy;
    if (any(greaterThanEqual(p, outSize))) return;

    vec2 uv = (vec2(p) + 0.5) / vec2(outSize);
    vec2 pt = GetInputPt();

    vec4 centerSample = textureLod(INPUT, uv, 0.0);
    vec3 c = centerSample.rgb;

    vec3 n = textureLod(INPUT, uv + vec2(0.0, -pt.y), 0.0).rgb;
    vec3 s = textureLod(INPUT, uv + vec2(0.0, pt.y), 0.0).rgb;
    vec3 w = textureLod(INPUT, uv + vec2(-pt.x, 0.0), 0.0).rgb;
    vec3 e = textureLod(INPUT, uv + vec2(pt.x, 0.0), 0.0).rgb;
    vec3 nw = textureLod(INPUT, uv + vec2(-pt.x, -pt.y), 0.0).rgb;
    vec3 ne = textureLod(INPUT, uv + vec2(pt.x, -pt.y), 0.0).rgb;
    vec3 sw = textureLod(INPUT, uv + vec2(-pt.x, pt.y), 0.0).rgb;
    vec3 se = textureLod(INPUT, uv + vec2(pt.x, pt.y), 0.0).rgb;

    vec3 mn = LocalMin(c, n, s, w, e, nw, ne, sw, se);
    vec3 mx = LocalMax(c, n, s, w, e, nw, ne, sw, se);

    float peak = -1.0 / mix(8.0, 5.0, clamp(sharpness, 0.0, 1.0));
    vec3 neighbours = (n + s + w + e) * 0.25;
    vec3 sharpened = clamp(c + peak * (neighbours - c), mn, mx);

    imageStore(OUTPUT, ivec2(p), vec4(sharpened, centerSample.a));
}
