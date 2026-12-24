shader_type spatial;
render_mode unshaded, cull_disabled;

uniform bool animated = true;
varying vec3 local_position;

void vertex() {
    local_position = VERTEX;
}

void fragment() {
    float carrier = sin(local_position.x * 5.6 + local_position.z * 3.9 - TIME * 1.8);
    float signal = pow(carrier * 0.5 + 0.5, 7.0);
    vec3 n = normalize(NORMAL);
    float rim = (1.0 - abs(dot(n, VIEW)));
    vec3 energy = mix(COLOR.rgb, vec3(1.0, 0.97, 1.0), 0.11 + rim * 0.24);
    ALBEDO = energy * (0.89 + (animated ? signal * 0.31 : 0.0));
}
