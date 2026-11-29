//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME Anime4K_3D_Upscale_0

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH * 2
//!HEIGHT INPUT_HEIGHT * 2
Texture2D OUTPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D tex1;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D tex2;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE tex1
SamplerState sam;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE tex2
SamplerState sam_2;

//!SAMPLER
//!FILTER LINEAR
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam1;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/Anime4K/Anime4K_3D_Upscale_US.hlsl 机械转换，勿手改。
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

// HLSL Gather4 映射为 OpenGL 4.0+ 硬件 textureGather()（组件顺序 (x,y,z,w) 与 D3D 一致：左下/右下/右上/左上）。
vec4 mpGatherRed(sampler2D t, vec2 uv)   { return textureGather(t, uv, 0); }
vec4 mpGatherGreen(sampler2D t, vec2 uv) { return textureGather(t, uv, 1); }
vec4 mpGatherBlue(sampler2D t, vec2 uv)  { return textureGather(t, uv, 2); }
vec4 mpGatherAlpha(sampler2D t, vec2 uv) { return textureGather(t, uv, 3); }

// MulAdd(x, M, a) = x * M + a（矩阵类型按 MFRxC -> matCxR / f16matCxR 映射）
MF2 MulAdd(MF2 x, MP_MAT2x2 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF2 x, MP_MAT3x2 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF2 x, MP_MAT4x2 y, MF4 a) { return x * y + a; }
MF2 MulAdd(MF3 x, MP_MAT2x3 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF3 x, MP_MAT3x3 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF3 x, MP_MAT4x3 y, MF4 a) { return x * y + a; }
MF2 MulAdd(MF4 x, MP_MAT2x4 y, MF2 a) { return x * y + a; }
MF3 MulAdd(MF4 x, MP_MAT3x4 y, MF3 a) { return x * y + a; }
MF4 MulAdd(MF4 x, MP_MAT4x4 y, MF4 a) { return x * y + a; }
// HLSL 允许标量累加器（标量到向量广播），例如 MulAdd(x, M, 0.0)
MF2 MulAdd(MF2 x, MP_MAT2x2 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF2 x, MP_MAT3x2 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF2 x, MP_MAT4x2 y, MF a) { return x * y + MF4(a); }
MF2 MulAdd(MF3 x, MP_MAT2x3 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF3 x, MP_MAT3x3 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF3 x, MP_MAT4x3 y, MF a) { return x * y + MF4(a); }
MF2 MulAdd(MF4 x, MP_MAT2x4 y, MF a) { return x * y + MF2(a); }
MF3 MulAdd(MF4 x, MP_MAT3x4 y, MF a) { return x * y + MF3(a); }
MF4 MulAdd(MF4 x, MP_MAT4x4 y, MF a) { return x * y + MF4(a); }

//!PASS 1
//!DESC Conv-4x3x3x3
//!IN INPUT
//!OUT tex1
//!BLOCK_SIZE 16
//!NUM_THREADS 64

void Pass1(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    vec3 src[4][4];
    
    for (i = 0; i <= 2; i += 2) {
        
        for (j = 0; j <= 2; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const vec4 sr = mpGatherRed(INPUT, tpos);
            const vec4 sg = mpGatherGreen(INPUT, tpos);
            const vec4 sb = mpGatherBlue(INPUT, tpos);

            // w z
            // x y
            src[i][j] = vec3(sr.w, sg.w, sb.w);
            src[i][j + 1] = vec3(sr.x, sg.x, sb.x);
            src[i + 1][j] = vec3(sr.z, sg.z, sb.z);
            src[i + 1][j + 1] = vec3(sr.y, sg.y, sb.y);
        }
    }

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            uint2 destPos = gxy + uint2(i - 1, j - 1);

            if (i != 1 || j != 1) {
                if (destPos.x >= inputSize.x || destPos.y >= inputSize.y) {
                    continue;
                }
            }

            vec4 result = vec4(0.0033260486, 0.0027453774, 0.002706769, -0.0022023292);
            result = MulAdd(src[i - 1][j - 1], mat4x3(0.020295616, 0.11729335, 0.07756054, 0.26657984, 0.4042445, 0.32493782, -0.28531083, -0.5860672, -0.38677853, 0.041052748, 0.098661005, 0.029859459), result);
            result = MulAdd(src[i - 1][j], mat4x3(-0.28257942, -0.46674755, -0.37685588, 0.46859467, 0.6592401, 0.54568315, 0.07703674, 0.28513643, 0.1845521, -0.05280326, -0.059969574, -0.002367634), result);
            result = MulAdd(src[i - 1][j + 1], mat4x3(-0.14898707, -0.27636692, -0.19012338, -0.088150576, -0.09316871, -0.13310172, -0.09723321, -0.15453896, -0.13367014, 0.48359355, 0.68637407, 0.61284137), result);
            result = MulAdd(src[i][j - 1], mat4x3(0.36225644, 0.50175637, 0.3199943, 0.14732021, 0.11733988, 0.14199091, -0.17000826, -0.080232985, -0.08377198, -0.039856624, -0.059622094, -0.058804136), result);
            result = MulAdd(src[i][j], mat4x3(0.42444956, 0.6205736, 0.5576168, -0.7508643, -1.1258985, -0.84702957, 0.77660984, 0.91925675, 0.6147012, -0.5920436, -0.854362, -0.7004013), result);
            result = MulAdd(src[i][j + 1], mat4x3(0.047896724, 0.12161554, 0.054683182, -0.018435799, -0.03132901, -0.054823015, -0.07901341, -0.049536135, -0.019946543, 0.14234425, 0.16390118, 0.058345634), result);
            result = MulAdd(src[i + 1][j - 1], mat4x3(-0.60845935, -0.8315386, -0.63039875, -0.0062592463, 0.010405371, -0.02128892, 0.17769416, 0.227901, 0.20843753, 0.00643066, 0.054893702, 0.054094747), result);
            result = MulAdd(src[i + 1][j], mat4x3(0.24499738, 0.21676576, 0.26050088, -0.11924165, -0.14322694, -0.115822464, -0.16513842, -0.08526706, -0.11147918, -0.012650152, -0.0122355, -0.018665116), result);
            result = MulAdd(src[i + 1][j + 1], mat4x3(-0.06054074, -0.028404612, -0.047503285, 0.094478205, 0.22320247, 0.15098651, -0.23038268, -0.4821615, -0.26161456, 0.008782032, -0.0055871494, 0.029869653), result);

            mpStore(tex1, ivec2(destPos), result);
        }
    }
}

//!PASS 2
//!DESC Conv-4x3x3x8
//!IN tex1
//!OUT tex2
//!BLOCK_SIZE 16
//!NUM_THREADS 64

void Pass2(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;
    uint2 inputSize = GetInputSize();
    if (gxy.x >= inputSize.x || gxy.y >= inputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    uint i, j;

    vec4 src[4][4];
    
    for (i = 0; i < 3; i += 2) {
        
        for (j = 0; j < 3; j += 2) {
            float2 tpos = (gxy + uint2(i, j)) * inputPt;
            const vec4 sr = mpGatherRed(tex1, tpos);
            const vec4 sg = mpGatherGreen(tex1, tpos);
            const vec4 sb = mpGatherBlue(tex1, tpos);
            const vec4 sa = mpGatherAlpha(tex1, tpos);

            // w z
            // x y
            src[i][j] = vec4(sr.w, sg.w, sb.w, sa.w);
            src[i][j + 1] = vec4(sr.x, sg.x, sb.x, sa.x);
            src[i + 1][j] = vec4(sr.z, sg.z, sb.z, sa.z);
            src[i + 1][j + 1] = vec4(sr.y, sg.y, sb.y, sa.y);
        }
    }

    
    for (i = 1; i <= 2; ++i) {
        
        for (j = 1; j <= 2; ++j) {
            uint2 destPos = gxy + uint2(i - 1, j - 1);

            if (i != 1 || j != 1) {
                if (destPos.x >= inputSize.x || destPos.y >= inputSize.y) {
                    continue;
                }
            }

            vec4 result = vec4(-0.0016514715, -0.0038319482, -0.0073834592, -0.0059920377);
            result = MulAdd(max(src[i - 1][j - 1], 0), mat4x4(-0.26565167, -0.20809028, -0.13773972, -0.12714206, 0.03297807, 0.00351991, 0.01029457, 0.010659472, 0.08926044, 0.15452495, 0.045066427, -0.06463583, 0.029984077, 0.09963063, 0.1247363, -0.0154152885), result);
            result = MulAdd(max(src[i - 1][j], 0), mat4x4(0.0030874603, 0.16454394, -0.10648254, 0.09716571, -0.04652791, -0.12389561, -0.10581639, -0.037978917, -0.23016497, -0.026154622, 0.038306713, -0.075691506, -0.46789864, -0.008619661, -0.038339432, -0.0712344), result);
            result = MulAdd(max(src[i - 1][j + 1], 0), mat4x4(-0.22059305, -0.07888123, -0.0720631, -0.06610268, 0.18160829, 0.12431242, -0.0138989305, 0.115165174, 0.027175324, 0.02432025, -0.02100737, 0.02048676, -0.09482166, -0.121108614, -0.027440425, -0.0409675), result);
            result = MulAdd(max(src[i][j - 1], 0), mat4x4(-0.043652806, 0.27716368, -0.11218036, 0.32378325, 0.0134993605, 0.05542831, 0.009025405, -0.0070016393, 0.0030924282, -0.28217152, -0.13453043, -0.04415195, -0.03314738, -0.017624432, -0.05897923, 0.10701437), result);
            result = MulAdd(max(src[i][j], 0), mat4x4(-0.23568924, -0.088295944, -0.0860751, -0.031168368, 0.028462708, 0.033592343, -0.17487867, 0.075628504, 0.11686719, 0.22703041, -0.048110463, 0.24791549, 0.025355088, 0.45683298, 0.0030137985, 0.13066974), result);
            result = MulAdd(max(src[i][j + 1], 0), mat4x4(0.04647855, 0.059082046, 0.021775302, 0.017039102, -0.42392284, -0.16060755, -0.10103477, -0.14098461, -0.19600202, -0.12607971, -0.09646511, -0.0981411, -0.07964123, 0.011384242, -0.0333935, -0.0023695084), result);
            result = MulAdd(max(src[i + 1][j - 1], 0), mat4x4(-0.016526148, -0.025757499, -0.057800297, 0.1683585, -0.0006880693, -0.01037187, -0.029975737, -0.057496388, 0.030872462, 0.21834393, -0.00684766, 0.7087625, -0.018204063, 0.09965417, 0.05800057, 0.2665085), result);
            result = MulAdd(max(src[i + 1][j], 0), mat4x4(0.059480842, 0.09735456, 0.03898561, -0.087776355, -0.05298332, -0.19591855, -0.22284365, 0.3200755, -0.06537449, -0.42987427, -0.24668825, -0.050433923, -0.06439374, -0.012228564, -0.06651606, -0.100411855), result);
            result = MulAdd(max(src[i + 1][j + 1], 0), mat4x4(-0.053572096, 0.015909042, -0.03467755, -0.02924389, 0.16021295, 0.20072727, -0.02854195, 0.16038977, 0.071161, 0.08304887, 0.044690188, 0.06578487, -0.06335539, 0.05335472, 0.0045897495, 0.027916174), result);
            result = MulAdd(max(-src[i - 1][j - 1], 0), mat4x4(0.11840388, 0.17388786, 0.2354002, 0.11317423, -0.011793132, -0.031351876, -0.045496088, 0.005508318, -0.004042257, -0.1152781, -0.16311322, 0.15634489, -0.116042845, -0.13333467, -0.06960798, 0.061211936), result);
            result = MulAdd(max(-src[i - 1][j], 0), mat4x4(0.009622364, 0.00662247, 0.036129113, -0.0446233, 0.03682801, 0.11070694, 0.073727116, 0.0734258, 0.20317583, -0.020392824, -0.114370294, 0.09814352, 0.41673073, 0.13875432, 0.042431634, 0.09335129), result);
            result = MulAdd(max(-src[i - 1][j + 1], 0), mat4x4(0.057668976, 0.16685131, 0.110782996, 0.088834405, -0.21368256, -0.15085255, -0.07277766, -0.07145625, -0.029979514, -0.042412136, -0.035268076, 0.0009840949, 0.039450984, 0.15757313, 0.06094599, 0.04932651), result);
            result = MulAdd(max(-src[i][j - 1], 0), mat4x4(-0.00010679438, -0.035231482, -0.082656465, -0.00626325, 0.0036139274, -0.008196208, -0.061868448, 0.063109376, -0.001123274, 0.24442215, -0.34716147, 0.10340223, -0.10001404, 0.13503289, -0.22398905, 0.030913284), result);
            result = MulAdd(max(-src[i][j], 0), mat4x4(-0.11526892, 0.13689406, -0.20343314, 0.16905797, -0.01739956, -0.04320452, -0.13549826, 0.00077912246, -0.1781953, -0.19705579, -0.08057608, -0.14143418, -0.27035302, -0.16808036, -0.16109829, 2.5004636e-05), result);
            result = MulAdd(max(-src[i][j + 1], 0), mat4x4(-0.110721245, 0.002022071, 0.0064584822, 0.0051860735, 0.33579257, 0.18419205, -0.031634383, 0.25176755, 0.14410733, 0.09936456, 0.095907465, 0.089756206, -0.06675498, 0.07311257, 0.031282485, 0.052209254), result);
            result = MulAdd(max(-src[i + 1][j - 1], 0), mat4x4(-0.06346731, 0.17385058, 0.065680414, 0.06386912, 0.009824449, 0.0067438814, -0.06668183, 0.09340653, -0.02733463, -0.15083039, -0.18805085, 0.0032584765, -0.06341941, -0.09102664, -0.02785943, 0.060902752), result);
            result = MulAdd(max(-src[i + 1][j], 0), mat4x4(-0.061221372, -0.030530764, -0.034555666, -0.00015057978, -0.0020573896, 0.27301106, 0.024279105, 0.1575829, 0.063335806, 0.23682626, -0.176423, 0.25034854, 0.046898697, 0.14863367, 0.018163674, 0.054726984), result);
            result = MulAdd(max(-src[i + 1][j + 1], 0), mat4x4(-0.03807849, 0.035449427, 0.010627751, 0.0009871369, -0.0440673, -0.44138825, -0.12178318, -0.07265447, 0.038429137, -0.16462126, -0.07076098, -0.01998304, -0.029738983, -0.015045709, -0.059846148, -0.018729536), result);

            mpStore(tex2, ivec2(destPos), result);
        }
    }
}

//!PASS 3
//!DESC Conv-4x3x3x4, Depth-to-Space
//!IN INPUT, tex2
//!OUT OUTPUT
//!BLOCK_SIZE 16
//!NUM_THREADS 64

void Pass3(uint2 blockStart, uint3 threadId) {
    uint2 gxy = (Rmp8x8(threadId.x) << 1) + blockStart;

    const uint2 outputSize = GetOutputSize();
    if (gxy.x >= outputSize.x || gxy.y >= outputSize.y) {
        return;
    }

    float2 inputPt = GetInputPt();
    float2 outputPt = GetOutputPt();

    float2 pos = ((gxy >> 1) + 0.5) * inputPt;

    // [ a, d, g ]
    // [ b, e, h ]
    // [ c, f, i ]
    float2 tpos = pos - 0.5 * inputPt;
    const vec4 sr = mpGatherRed(tex2, tpos);
    const vec4 sg = mpGatherGreen(tex2, tpos);
    const vec4 sb = mpGatherBlue(tex2, tpos);
    const vec4 sa = mpGatherAlpha(tex2, tpos);

    vec4 a = vec4(sr.w, sg.w, sb.w, sa.w);
    vec4 b = vec4(sr.x, sg.x, sb.x, sa.x);
    vec4 c = textureLod(tex2, pos + vec2(-inputPt.x, inputPt.y), 0.0);
    vec4 d = vec4(sr.z, sg.z, sb.z, sa.z);
    vec4 e = vec4(sr.y, sg.y, sb.y, sa.y);
    vec4 f = textureLod(tex2, pos + vec2(0, inputPt.y), 0.0);
    vec4 g = textureLod(tex2, pos + vec2(inputPt.x, -inputPt.y), 0.0);
    vec4 h = textureLod(tex2, pos + vec2(inputPt.x, 0), 0.0);
    vec4 i = textureLod(tex2, pos + vec2(inputPt.x, inputPt.y), 0.0);

    vec4 result = vec4(-0.00016697648, -0.00015957489, 0.00017437353, -0.00019393339);
    result = MulAdd(max(a, 0), mat4x4(0.010651157, -0.41468114, 0.014026587, -0.040812977, 0.0018537974, -0.08517094, 0.012820705, -0.015933262, 0.0051580826, -0.04803197, 0.01553548, -0.01949977, 0.0020901994, 0.008413933, 0.01283508, -0.011502392), result);
    result = MulAdd(max(b, 0), mat4x4(0.2278103, -0.01932597, 0.29807624, -0.24225195, 0.06374709, 0.01159983, 0.036038283, -0.06635989, 0.062103115, -0.35690293, 0.028565003, -0.06890857, 0.02010158, -0.062822886, -0.025969796, -0.010140013), result);
    result = MulAdd(max(c, 0), mat4x4(-0.009164529, 0.025875263, 0.00751339, -0.013392302, -0.0036277112, 0.020616682, -0.00551052, -0.03666098, 0.19577485, 0.02919653, 0.2690018, -0.23751089, 0.05511193, 0.030669902, 0.035395138, -0.11222924), result);
    result = MulAdd(max(d, 0), mat4x4(0.017815048, -0.01929562, 0.0026771557, 0.0062404936, 0.011143683, -0.3405707, 0.009982735, -0.04230462, -0.002918766, 0.039267153, 0.00087975257, 0.001981855, -0.0042153858, 0.0041966257, 0.003984122, -0.0145921325), result);
    result = MulAdd(max(e, 0), mat4x4(-0.02615864, -0.031988684, 0.00077043264, 0.14234932, 0.2872578, -0.08532163, 0.284553, -0.20201443, 0.08103852, -0.094653316, -0.015517693, -0.017204845, 0.11812216, -0.42660478, 0.036667597, -0.111502305), result);
    result = MulAdd(max(f, 0), mat4x4(-0.11529456, -0.020051582, -0.019313173, 0.179573, -0.09024149, -0.031601675, 0.028963564, 0.19400181, -0.2545015, -0.031320736, 0.017521648, 0.382411, 0.08581955, -0.051691536, 0.3159018, 0.076367974), result);
    result = MulAdd(max(g, 0), mat4x4(-0.016741822, 0.01859244, 0.001070783, -0.01206317, -0.001993879, 0.042316843, 0.000911405, 0.007300575, -0.01517403, 0.00025326485, -0.0024269924, -0.0062582446, -0.010949569, -0.007079785, -0.0014501393, -0.0016001783), result);
    result = MulAdd(max(h, 0), mat4x4(-0.06300321, 0.022107193, -0.0006842017, 0.009831765, -0.20786348, 0.036766138, -0.044024136, 0.15807834, 0.019603852, 0.013046632, 0.0109439045, -0.05166107, 0.020122321, 0.02677947, 0.0040129004, -0.014462446), result);
    result = MulAdd(max(i, 0), mat4x4(-0.023205867, 0.0029636251, 0.0064643323, -0.021232832, -0.049788095, 0.021618038, -0.027886944, -0.0072857663, -0.08251341, -0.0057556895, 0.010029941, 0.02056806, -0.26488927, 0.018444102, -0.041902024, 0.18491453), result);

    pos -= 0.5 * outputPt;
    mpStore(OUTPUT, ivec2(gxy), vec4(result.x + textureLod(INPUT, pos, 0.0).rgb, 1));

    ++gxy.x;
    pos.x += outputPt.x;
    mpStore(OUTPUT, ivec2(gxy), vec4(result.y + textureLod(INPUT, pos, 0.0).rgb, 1));

    ++gxy.y;
    pos.y += outputPt.y;
    mpStore(OUTPUT, ivec2(gxy), vec4(result.w + textureLod(INPUT, pos, 0.0).rgb, 1));

    --gxy.x;
    pos.x -= outputPt.x;
    mpStore(OUTPUT, ivec2(gxy), vec4(result.z + textureLod(INPUT, pos, 0.0).rgb, 1));
}
