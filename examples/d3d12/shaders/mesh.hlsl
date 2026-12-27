cbuffer Camera : register(b0)
{
    float4x4 u_camera;
};

Texture2D u_texture : register(t0);
SamplerState u_sampler : register(s0);

struct Vertex
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD;
    float3 color : COLOR;
};

struct Fragment
{
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD;
    float3 color : COLOR;
};

Fragment vertex_main(Vertex vertex)
{
    Fragment result;
    result.position = mul(u_camera, float4(vertex.position, 1.0));
    result.normal = vertex.normal;
    result.uv = vertex.uv;
    result.color = vertex.color;
    return result;
}

float4 fragment_main(Fragment fragment) : SV_Target
{
    float3 to_light = normalize(float3(0.4, 0.7, 0.6));
    float light = 0.25 + 0.75 * max(dot(normalize(fragment.normal), to_light), 0.0);
    float3 color = u_texture.Sample(u_sampler, fragment.uv).rgb * fragment.color * light;
    // The screen expects sRGB.
    return float4(pow(color, 1.0 / 2.2), 1.0);
}
