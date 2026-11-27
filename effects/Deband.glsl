//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME Deband

//!PARAMETER
//!LABEL Threshold
//!DEFAULT 0.02
//!MIN 0
//!MAX 0.2
//!STEP 0.001
float threshold;

//!PARAMETER
//!LABEL Range
//!DEFAULT 16
//!MIN 1
//!MAX 64
//!STEP 1
int range;

//!PARAMETER
//!LABEL Iterations
//!DEFAULT 1
//!MIN 1
//!MAX 4
//!STEP 1
int iterations;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!TEXTURE INPUT
SamplerState sam;

//!PASS 1
//!DESC 去色带（在阈值内混合环形邻域，抑制渐变色块）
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

    vec4 center = textureLod(INPUT, uv, 0.0);
    vec3 color = center.rgb;
    float radius = float(max(range, 1));

    for (int it = 0; it < max(iterations, 1); ++it) {
        vec3 acc = vec3(0.0);
        float count = 0.0;
        float reach = radius * (1.0 + float(it));
        for (int k = 0; k < 8; ++k) {
            float angle = (float(k) + 0.5) * 0.7853981634;
            vec2 offset = vec2(cos(angle), sin(angle)) * reach * pt;
            vec3 tap = textureLod(INPUT, uv + offset, 0.0).rgb;
            vec3 diff = abs(tap - color);
            if (max(max(diff.r, diff.g), diff.b) <= threshold) {
                acc += tap;
                count += 1.0;
            }
        }
        if (count > 0.0) {
            color = mix(color, acc / count, 0.5);
        }
    }

    imageStore(OUTPUT, ivec2(p), vec4(color, center.a));
}
