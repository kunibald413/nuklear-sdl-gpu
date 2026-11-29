cbuffer UniformBufferObject : register(b0, space1) {
    float4x4 projection;
};

struct Input {
    float2 position : TEXCOORD0;
    float2 uv       : TEXCOORD1;
    float4 color    : TEXCOORD2; // Passed as UBYTE4_NORM (0.0 .. 1.0)
};

struct Output {
    float4 position : SV_Position;
    float4 color    : COLOR0;
    float2 uv       : TEXCOORD0;
};

Output main(Input input) {
    Output output;
    output.position = mul(projection, float4(input.position, 0.0f, 1.0f));
    output.color    = input.color;
    output.uv       = input.uv;
    return output;
}
