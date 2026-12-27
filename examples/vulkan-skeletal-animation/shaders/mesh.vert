#version 450

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec3 a_color;
layout(location = 4) in uvec4 a_joints;
layout(location = 5) in vec4 a_weights;

layout(set = 0, binding = 0) uniform Camera
{
    mat4 u_camera;
};

layout(set = 0, binding = 1) uniform Joints
{
    mat4 u_joints[256]; // MAX_JOINTS
};

layout(location = 0) out vec3 v_normal;
layout(location = 1) out vec2 v_uv;
layout(location = 2) out vec3 v_color;

void main()
{
    mat4 joint = u_joints[a_joints.x] * a_weights.x + u_joints[a_joints.y] * a_weights.y +
                 u_joints[a_joints.z] * a_weights.z + u_joints[a_joints.w] * a_weights.w;
    gl_Position = u_camera * joint * vec4(a_position, 1.0);
    v_normal = mat3(joint) * a_normal;
    v_uv = a_uv;
    v_color = a_color;
}
