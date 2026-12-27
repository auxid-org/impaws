#version 450

layout(location = 0) in vec3 v_normal;
layout(location = 1) in vec2 v_uv;
layout(location = 2) in vec3 v_color;

layout(set = 1, binding = 0) uniform sampler2D u_texture;

layout(location = 0) out vec4 o_color;

void main()
{
    vec3 to_light = normalize(vec3(0.4, 0.7, 0.6));
    float light = 0.25 + 0.75 * max(dot(normalize(v_normal), to_light), 0.0);
    vec3 color = texture(u_texture, v_uv).rgb * v_color * light;
    // The screen expects sRGB.
    o_color = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
