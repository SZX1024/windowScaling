//!MAGPIE EFFECT
//!VERSION 1

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH * 2
//!HEIGHT INPUT_HEIGHT * 2
Texture2D OUTPUT;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Pixel Art/MMPX.hlsl 机械转换，勿手改。
// 手工修订：见 tools/hlsl2glsl.py 的 FIXUPS 表（本文件 0 处）。

// ---- HLSL 兼容层（tools/hlsl2glsl.py 注入，对应 docs/MAGPIEFX-GLSL.md §7）----
#ifndef MF
#define MF float
#endif
#ifndef MP_MAT2x2
#define MP_MAT2x2 mat2x2
#define MP_MAT3x2 mat3x2
#define MP_MAT4x2 mat4x2
#define MP_MAT2x3 mat2x3
#define MP_MAT3x3 mat3x3
#define MP_MAT4x3 mat4x3
#define MP_MAT2x4 mat2x4
#define MP_MAT3x4 mat3x4
#define MP_MAT4x4 mat4x4
#endif

// 纹理写入：越界写丢弃（等价 D3D 对 RWTexture2D 越界写的处理）
void mpStore(writeonly image2D dst, ivec2 p, vec4 v)
{
    if (all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, ivec2(imageSize(dst))))) {
        imageStore(dst, p, v);
    }
}
void mpStore(writeonly image2D dst, ivec2 p, vec3 v) { mpStore(dst, p, vec4(v, 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, vec2 v) { mpStore(dst, p, vec4(v, 0.0, 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, float v) { mpStore(dst, p, vec4(v, 0.0, 0.0, 0.0)); }
#ifdef MP_FP16
void mpStore(writeonly image2D dst, ivec2 p, MF4 v) { mpStore(dst, p, vec4(v)); }
void mpStore(writeonly image2D dst, ivec2 p, MF3 v) { mpStore(dst, p, vec4(vec3(v), 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, MF2 v) { mpStore(dst, p, vec4(vec2(v), 0.0, 0.0)); }
void mpStore(writeonly image2D dst, ivec2 p, MF v)  { mpStore(dst, p, vec4(float(v), 0.0, 0.0, 0.0)); }
#endif

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64

#define src(x, y) textureLod(INPUT, float2(x, y) * GetInputPt(), 0.0).rgb

float luma(float3 C) {
    return C.r + C.g + C.b;
}


bool all_eq2(float3 B, float3 A0, float3 A1) {
    return ((B) == (A0)) && ((B) == (A1));
}


bool all_eq3(float3 B, float3 A0, float3 A1, float3 A2) {
    return ((B) == (A0)) && ((B) == (A1)) && ((B) == (A2));
}


bool all_eq4(float3 B, float3 A0, float3 A1, float3 A2, float3 A3) {
    return ((B) == (A0)) && ((B) == (A1)) && ((B) == (A2)) && ((B) == (A3));
}


bool any_eq3(float3 B, float3 A0, float3 A1, float3 A2) {
    return ((B) == (A0)) || ((B) == (A1)) || ((B) == (A2));
}


bool none_eq2(float3 B, float3 A0, float3 A1) {
    return ((B) != (A0)) && ((B) != (A1));
}


bool none_eq4(float3 B, float3 A0, float3 A1, float3 A2, float3 A3) {
    return ((B) != (A0)) && ((B) != (A1)) && ((B) != (A2)) && ((B) != (A3));
}


void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float srcX = (gxy.x >> 1) + 0.5;
    float srcY = (gxy.y >> 1) + 0.5;

    float3 A = src(srcX - 1, srcY - 1), B = src(srcX, srcY - 1), C = src(srcX + 1, srcY - 1);
    float3 D = src(srcX - 1, srcY + 0), E = src(srcX, srcY + 0), F = src(srcX + 1, srcY + 0);
    float3 G = src(srcX - 1, srcY + 1), H = src(srcX, srcY + 1), I = src(srcX + 1, srcY + 1);

    float3 J = E, K = E, L = E, M = E;

    if (((A) != (E)) || ((B) != (E)) || ((C) != (E)) || ((D) != (E)) || ((F) != (E)) || ((G) != (E)) || ((H) != (E)) || ((I) != (E))) {
        float3 P = src(srcX, srcY - 2), S = src(srcX, srcY + 2);
        float3 Q = src(srcX - 2, srcY), R = src(srcX + 2, srcY);
        float Bl = luma(B), Dl = luma(D), El = luma(E), Fl = luma(F), Hl = luma(H);

        // 1:1 slope rules
        if ((((D) == (B)) && ((D) != (H)) && ((D) != (F))) && (El >= Dl || ((E) == (A))) && any_eq3(E, A, C, G) && ((El < Dl) || ((A) != (D)) || ((E) != (P)) || ((E) != (Q)))) J = D;
        if ((((B) == (F)) && ((B) != (D)) && ((B) != (H))) && (El >= Bl || ((E) == (C))) && any_eq3(E, A, C, I) && ((El < Bl) || ((C) != (B)) || ((E) != (P)) || ((E) != (R)))) K = B;
        if ((((H) == (D)) && ((H) != (F)) && ((H) != (B))) && (El >= Hl || ((E) == (G))) && any_eq3(E, A, G, I) && ((El < Hl) || ((G) != (H)) || ((E) != (S)) || ((E) != (Q)))) L = H;
        if ((((F) == (H)) && ((F) != (B)) && ((F) != (D))) && (El >= Fl || ((E) == (I))) && any_eq3(E, C, G, I) && ((El < Fl) || ((I) != (H)) || ((E) != (R)) || ((E) != (S)))) M = F;

        // Intersection rules
        if ((((E) != (F)) && all_eq4(E, C, I, D, Q) && all_eq2(F, B, H)) && (((F) != (src(srcX + 3, srcY))))) K = M = F;
        if ((((E) != (D)) && all_eq4(E, A, G, F, R) && all_eq2(D, B, H)) && (((D) != (src(srcX - 3, srcY))))) J = L = D;
        if ((((E) != (H)) && all_eq4(E, G, I, B, P) && all_eq2(H, D, F)) && (((H) != (src(srcX, srcY + 3))))) L = M = H;
        if ((((E) != (B)) && all_eq4(E, A, C, H, S) && all_eq2(B, D, F)) && (((B) != (src(srcX, srcY - 3))))) J = K = B;
        if (Bl < El && all_eq4(E, G, H, I, S) && none_eq4(E, A, D, C, F)) J = K = B;
        if (Hl < El && all_eq4(E, A, B, C, P) && none_eq4(E, D, G, I, F)) L = M = H;
        if (Fl < El && all_eq4(E, A, D, G, Q) && none_eq4(E, B, C, I, H)) K = M = F;
        if (Dl < El && all_eq4(E, C, F, I, R) && none_eq4(E, B, A, G, H)) J = L = D;

        // 2:1 slope rules
        if (((H) != (B))) {
            if (((H) != (A)) && ((H) != (E)) && ((H) != (C))) {
                if (all_eq3(H, G, F, R) && none_eq2(H, D, src(srcX + 2, srcY - 1))) L = M;
                if (all_eq3(H, I, D, Q) && none_eq2(H, F, src(srcX - 2, srcY - 1))) M = L;
            }

            if (((B) != (I)) && ((B) != (G)) && ((B) != (E))) {
                if (all_eq3(B, A, F, R) && none_eq2(B, D, src(srcX + 2, srcY + 1))) J = K;
                if (all_eq3(B, C, D, Q) && none_eq2(B, F, src(srcX - 2, srcY + 1))) K = J;
            }
        } // H !== B

        if (((F) != (D))) {
            if (((D) != (I)) && ((D) != (E)) && ((D) != (C))) {
                if (all_eq3(D, A, H, S) && none_eq2(D, B, src(srcX + 1, srcY + 2))) J = L;
                if (all_eq3(D, G, B, P) && none_eq2(D, H, src(srcX + 1, srcY - 2))) L = J;
            }

            if (((F) != (E)) && ((F) != (A)) && ((F) != (G))) {
                if (all_eq3(F, C, H, S) && none_eq2(F, B, src(srcX - 1, srcY + 2))) K = M;
                if (all_eq3(F, I, B, P) && none_eq2(F, H, src(srcX - 1, srcY - 2))) M = K;
            }
        } // F !== D
    } // not constant

    // Write four pixels at once
    mpStore(OUTPUT, ivec2(gxy), float4(J, 1));

    ++gxy.x;
    mpStore(OUTPUT, ivec2(gxy), float4(K, 1));

    ++gxy.y;
    mpStore(OUTPUT, ivec2(gxy), float4(M, 1));

    --gxy.x;
    mpStore(OUTPUT, ivec2(gxy), float4(L, 1));
}
