// Shaders for the React Native UI renderer. Vertices arrive in 1280x720 pixel
// space with a packed 0xRRGGBBAA premultiplied color; the output is
// premultiplied and blended with ONE, INV_SRC_ALPHA, like gpu-host.c.

cbuffer Screen : register(b0) {
    float2 pixelToClip; // (2 / width, -2 / height)
};

Texture2D<float4> image : register(t0);
SamplerState bilinear : register(s0);

struct Interpolants {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

Interpolants vertexMain(float2 position : POSITION, float2 uv : TEXCOORD0, uint rgba : COLOR0) {
    Interpolants result;
    result.position = float4(position * pixelToClip + float2(-1, 1), 0, 1);
    result.uv = uv;
    result.color = float4((rgba >> 24) & 0xFF, (rgba >> 16) & 0xFF, (rgba >> 8) & 0xFF, rgba & 0xFF) / 255.0;
    return result;
}

// An ALPHA8 texel scales all four channels, as coverage does.
float4 alphaPixelMain(Interpolants input) : SV_Target {
    return input.color * image.Sample(bilinear, input.uv).r;
}

float4 rgbaPixelMain(Interpolants input) : SV_Target {
    return input.color * image.Sample(bilinear, input.uv);
}
