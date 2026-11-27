//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME Bilinear

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!TEXTURE INPUT
SamplerState sam;

//!PASS 1
//!DESC 双线性放大
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16, 16
//!NUM_THREADS 8, 8, 1
void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 p = blockStart + threadId.xy;
    if (any(greaterThanEqual(p, GetOutputSize()))) return;
    vec2 uv = (vec2(p) + 0.5) / vec2(GetOutputSize());
    imageStore(OUTPUT, ivec2(p), textureLod(INPUT, uv, 0.0));
}
