shader_type spatial;
render_mode cull_disabled, diffuse_burley, specular_schlick_ggx;

varying vec3 world_position;

void vertex() {
    world_position = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
    vec3 n = abs(normalize((INV_VIEW_MATRIX * vec4(NORMAL, 0.0)).xyz));
    vec3 p = world_position * 4.5;
    vec2 uv = n.y > 0.55 ? p.xz : n.z > n.x ? p.xy : p.zy;
    vec2 joint = abs(fract(uv * 0.26 + 0.5) - 0.5);
    float join = max(joint.x, joint.y);
    float footprint = max(0.004, max(length(dFdx(uv)), length(dFdy(uv))) * 0.13);
    float seam = smoothstep(0.481 - footprint, 0.481 + footprint, join)
        * (1.0 - smoothstep(0.018, 0.08, footprint));
    float grain = sin(uv.x * 91.0 + sin(uv.y * 31.0)) * sin(uv.y * 151.0);
    float grain_filter = 1.0 - smoothstep(0.02, 0.12, max(length(dFdx(uv)), length(dFdy(uv))));
    float grazing = pow(1.0 - abs(dot(normalize(NORMAL), VIEW)), 3.0);
    vec3 dye = COLOR.rgb * (1.0 + 0.036 * grain * grain_filter - 0.20 * seam);
    ALBEDO = dye;
    ROUGHNESS = clamp(0.32 + 0.27 * seam + 0.018 * grain * grain_filter, 0.26, 0.67);
    METALLIC = 0.32;
    SPECULAR = 0.54;
    EMISSION = dye * (0.12 + 0.22 * grazing);
}
