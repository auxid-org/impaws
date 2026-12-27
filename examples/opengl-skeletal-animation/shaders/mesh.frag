#version 330 core

in vec3 v_normal;
in vec2 v_uv;
in vec3 v_color;

uniform sampler2D u_texture;

out vec4 o_color;

void main()
{
    vec3 to_light = normalize(vec3(0.4, 0.7, 0.6));
    float light = 0.25 + 0.75 * max(dot(normalize(v_normal), to_light), 0.0);
    vec3 color = texture(u_texture, v_uv).rgb * v_color * light;
    // The screen expects sRGB.
    o_color = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
