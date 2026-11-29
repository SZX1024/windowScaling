//!MAGPIE EFFECT
//!VERSION 1

//!PARAMETER
//!LABEL Composite Connection
//!DEFAULT 0
//!MIN 0
//!MAX 1
//!STEP 1
int compositeConnection;

//!PARAMETER
//!LABEL No Scanlines
//!DEFAULT 0
//!MIN 0
//!MAX 1
//!STEP 1
int noScanlines;

//!PARAMETER
//!LABEL Signal Resolution Y
//!DEFAULT 256
//!MIN 16
//!MAX 1024
//!STEP 16
int signalResolution;

//!PARAMETER
//!LABEL Signal Resolution I
//!DEFAULT 83
//!MIN 1
//!MAX 350
//!STEP 1
int signalResolutionI;

//!PARAMETER
//!LABEL Signal Resolution Q
//!DEFAULT 25
//!MIN 1
//!MAX 350
//!STEP 1
int signalResolutionQ;

//!PARAMETER
//!LABEL TV Vertical Resolution
//!DEFAULT 250
//!MIN 20
//!MAX 1000
//!STEP 10
int tvVerticalResolution;

//!PARAMETER
//!LABEL Black Level
//!DEFAULT 0.07
//!MIN -0.3
//!MAX 0.3
//!STEP 0.01
float blackLevel;

//!PARAMETER
//!LABEL Contrast
//!DEFAULT 1
//!MIN 0
//!MAX 2
//!STEP 0.01
float contrast;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
Texture2D OUTPUT;

//!TEXTURE
//!WIDTH OUTPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D tex1;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE INPUT
SamplerState sam;

//!SAMPLER
//!FILTER POINT
//!ADDRESS CLAMP
//!TEXTURE tex1
SamplerState sam_2;

//!COMMON
// 由 tools/hlsl2glsl.py 从 reference/Magpie/src/Effects/CRT/GTU_v050.hlsl 机械转换，勿手改。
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
//!OUT tex1
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

#define RGB_to_YIQ   transpose(mat3x3(0.299, 0.587, 0.114, 0.595716, -0.274453, -0.321263, 0.211456, -0.522591, 0.311135))
#define YIQ_to_RGB   transpose(mat3x3(1.0, 0.9563, 0.6210, 1.0, -0.2721, -0.6474, 1.0, -1.1070, 1.7046))
#define pi        3.14159265358

float d(float x, float b) {
    return pi * b * min(abs(x) + 0.5, 1.0 / b);
}


float e(float x, float b) {
    return (pi * b * min(max(abs(x) - 0.5, -1.0 / b), 1.0 / b));
}


float STU(float x, float b) {
    return ((d(x, b) + sin(d(x, b)) - e(x, b) - sin(e(x, b))) / (2.0 * pi));
}


float4 Pass1_PS(float2 pos) {
    float2 inputSize = GetInputSize();
    float2 inputPt = GetInputPt();

    float offset = fract((pos.x * inputSize.x) - 0.5);
    float3   tempColor = float3(0);
    float    X;
    float3   c;
    float range;
    float i;

    if (compositeConnection != 0) {
        range = ceil(0.5 + inputSize.x / min(min(signalResolution, signalResolutionI), signalResolutionQ));

        for (i = -range; i < range + 2.0; i++) {
            X = (offset - (i));
            c = textureLod(INPUT, float2(pos.x - X * inputPt.x, pos.y), 0.0).rgb;
            c = ((RGB_to_YIQ) * (c));
            tempColor += float3((c.x * STU(X, (signalResolution * inputPt.x))), (c.y * STU(X, (signalResolutionI * inputPt.x))), (c.z * STU(X, (signalResolutionQ * inputPt.x))));
        }

        tempColor = clamp(((YIQ_to_RGB) * (tempColor)), 0.0, 1.0);
    } else {
        range = ceil(0.5 + inputSize.x / signalResolution);

        for (i = -range; i < range + 2.0; i++) {
            X = (offset - (i));
            c = textureLod(INPUT, float2(pos.x - X * inputPt.x, pos.y), 0.0).rgb;
            tempColor += (c * STU(X, (signalResolution * inputPt.x)));
        }

        tempColor = clamp(tempColor, 0.0, 1.0);
    }

    return float4(tempColor, 1.0);
}



void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(tex1, ivec2(mpP), Pass1_PS(mpPos));
}

//!PASS 2
//!IN tex1
//!OUT OUTPUT
//!BLOCK_SIZE 8, 8
//!NUM_THREADS 8, 8, 1

#define pi        3.14159265358
#define normalGauss(x) ((exp(-(x)*(x)*0.5))/sqrt(2.0*pi))

float normalGaussIntegral(float x) {
    float a1 = 0.4361836;
    float a2 = -0.1201676;
    float a3 = 0.9372980;
    float p = 0.3326700;
    float t = 1.0 / (1.0 + p * abs(x));
    return (0.5 - normalGauss(x) * (t * (a1 + t * (a2 + a3 * t)))) * sign(x);
}


float3 scanlines(float x, float3 c) {
    float inputHeight = GetInputSize().y;
    float inputPtY = GetInputPt().y;
    float outputHeight = GetOutputSize().y;
    float outputPtY = GetOutputPt().y;

    float temp = sqrt(2 * pi) * (tvVerticalResolution * inputPtY);

    float rrr = 0.5 * (inputHeight  * outputPtY);
    float x1 = (x + rrr) * temp;
    float x2 = (x - rrr) * temp;
    c.r = (c.r * (normalGaussIntegral(x1) - normalGaussIntegral(x2)));
    c.g = (c.g * (normalGaussIntegral(x1) - normalGaussIntegral(x2)));
    c.b = (c.b * (normalGaussIntegral(x1) - normalGaussIntegral(x2)));
    c *= GetScale().y;
    return c;
}



float d(float x, float b) {
    return pi * b * min(abs(x) + 0.5, 1.0 / b);
}


float e(float x, float b) {
    return (pi * b * min(max(abs(x) - 0.5, -1.0 / b), 1.0 / b));
}


float STU(float x, float b) {
    return ((d(x, b) + sin(d(x, b)) - e(x, b) - sin(e(x, b))) / (2.0 * pi));
}


float4 Pass2_PS(float2 pos) {
    uint2 inputSize = GetInputSize();
    float2 inputPt = GetInputPt();

    float2   offset = fract((pos * uint2(GetOutputSize().x, inputSize.y)) - 0.5);
    float3   tempColor = float3(0);
    float3    Cj;

    float range = ceil(0.5 + inputSize.y / tvVerticalResolution);

    float i;

    if (noScanlines != 0) {
        for (i = -range; i < range + 2.0; i++) {
            Cj = textureLod(tex1, float2(pos.x, pos.y - (offset.y - (i)) * inputPt.y), 0.0).xyz;
            tempColor += Cj * STU(offset.y - (i), (tvVerticalResolution * inputPt.y));
        }
    } else {
        for (i = -range; i < range + 2.0; i++) {
            Cj = textureLod(tex1, float2(pos.x, pos.y - (offset.y - (i)) * inputPt.y), 0.0).xyz;
            tempColor += scanlines(offset.y - (i), Cj);
        }
    }

    tempColor -= blackLevel;
    tempColor *= contrast / (1.0 - blackLevel);
    return float4(tempColor, 1.0);
}


void Pass2(uint2 blockStart, uint3 threadId)
{
    uint2 mpP = blockStart + threadId.xy;
    if (any(greaterThanEqual(mpP, GetOutputSize()))) return;
    vec2 mpPos = (vec2(mpP) + 0.5) * GetOutputPt();
    imageStore(OUTPUT, ivec2(mpP), Pass2_PS(mpPos));
}
