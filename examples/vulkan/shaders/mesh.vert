#version 450

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec3 a_color;

layout(set = 0, binding = 0) uniform Camera
{
    mat4 u_camera;
};

layout(location = 0) out vec3 v_normal;
layout(location = 1) out vec2 v_uv;
layout(location = 2) out vec3 v_color;

void main()
{
    gl_Position = u_camera * vec4(a_position, 1.0);
    v_normal = a_normal;
    v_uv = a_uv;
    v_color = a_color;
}
