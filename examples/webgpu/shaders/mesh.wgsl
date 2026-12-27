@group(0) @binding(0) var<uniform> u_camera: mat4x4f;

@group(1) @binding(0) var u_texture: texture_2d<f32>;
@group(1) @binding(1) var u_sampler: sampler;

struct Vertex {
    @location(0) position: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,
    @location(3) color: vec3f,
}

struct Fragment {
    @builtin(position) position: vec4f,
    @location(0) normal: vec3f,
    @location(1) uv: vec2f,
    @location(2) color: vec3f,
}

@vertex
fn vertex_main(vertex: Vertex) -> Fragment {
    var result: Fragment;
    result.position = u_camera * vec4f(vertex.position, 1.0);
    result.normal = vertex.normal;
    result.uv = vertex.uv;
    result.color = vertex.color;
    return result;
}

@fragment
fn fragment_main(fragment: Fragment) -> @location(0) vec4f {
    let to_light = normalize(vec3f(0.4, 0.7, 0.6));
    let light = 0.25 + 0.75 * max(dot(normalize(fragment.normal), to_light), 0.0);
    let color = textureSample(u_texture, u_sampler, fragment.uv).rgb * fragment.color * light;
    // The screen expects sRGB.
    return vec4f(pow(color, vec3f(1.0 / 2.2)), 1.0);
}
