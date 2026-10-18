//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME Bicubic

//!PARAMETER
//!LABEL B
//!DEFAULT 0
//!MIN 0
//!MAX 1
//!STEP 0.01
float B;

//!PARAMETER
//!LABEL C
//!DEFAULT 0.5
//!MIN 0
//!MAX 1
//!STEP 0.01
float C;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!TEXTURE INPUT
SamplerState sam;

//!COMMON
// Mitchell-Netravali 三次核：B=0 C=0.5 即 Catmull-Rom
float MitchellKernel(float x)
{
    x = abs(x);
    float x2 = x * x;
    float x3 = x2 * x;
    if (x < 1.0) {
        return ((12.0 - 9.0 * B - 6.0 * C) * x3 + (-18.0 + 12.0 * B + 6.0 * C) * x2 + (6.0 - 2.0 * B)) / 6.0;
    }
    if (x < 2.0) {
        return ((-B - 6.0 * C) * x3 + (6.0 * B + 30.0 * C) * x2 + (-12.0 * B - 48.0 * C) * x + (8.0 * B + 24.0 * C)) / 6.0;
    }
    return 0.0;
}

//!PASS 1
//!DESC 双三次（Catmull-Rom / Mitchell-Netravali）放大
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16, 16
//!NUM_THREADS 16, 16, 1
void Pass1(uint2 blockStart, uint3 threadId)
{
    uvec2 outSize = GetOutputSize();
    uint2 p = blockStart + threadId.xy;
    if (any(greaterThanEqual(p, outSize))) return;

    vec2 inputSize = vec2(GetInputSize());
    vec2 pos = ((vec2(p) + 0.5) / vec2(outSize)) * inputSize - 0.5;
    vec2 base = floor(pos);
    vec2 frac = pos - base;

    vec4 result = vec4(0.0);
    float total = 0.0;
    for (int j = -1; j <= 2; ++j) {
        for (int i = -1; i <= 2; ++i) {
            vec2 tap = base + vec2(float(i), float(j));
            vec2 uv = (tap + 0.5) / inputSize;
            float weight = MitchellKernel(float(i) - frac.x) * MitchellKernel(float(j) - frac.y);
            result += textureLod(INPUT, clamp(uv, vec2(0.0), vec2(1.0)), 0.0) * weight;
            total += weight;
        }
    }
    imageStore(OUTPUT, ivec2(p), result / max(total, 0.00001));
}
