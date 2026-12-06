#version 330 core
out vec4 FragColor;

uniform sampler2D iChannel0;
uniform vec2 iResolution;
uniform float iTime;

uniform float u_complexity; // {"widget":"slider", "group":"Shape", "default": 6.0, "min": 2.0, "max": 24.0, "step": 0.01, "smooth":true, "label": "Complexity"}
uniform float u_angle;      // {"widget":"slider", "group":"Motion", "default": 0.0, "min": -3.14, "max": 3.14, "step": 0.01, "label": "Angle"}

// Fold the polar angle into a mirrored wedge of 2*pi/slices. Integer slice
// counts match the previous filter exactly; fractional counts are blended
// in main() so the wrap stays seamless.
vec2 kaleidoUV(vec2 uv, float slices, float angleOffset)
{
    float angle = atan(uv.y, uv.x) + angleOffset;
    float dist = length(uv);
    float slice_angle = 3.14159265359 * 2.0 / slices;
    angle = mod(angle, slice_angle);
    angle = abs(angle - slice_angle / 2.0);
    return vec2(dist * cos(angle), dist * sin(angle));
}

void main()
{
    vec2 uv = (gl_FragCoord.xy - 0.5 * iResolution.xy) / iResolution.y;

    float n = clamp(u_complexity, 2.0, 24.0);
    float n0 = floor(n);
    float n1 = n0 + 1.0;
    float blend = smoothstep(0.0, 1.0, fract(n));

    vec4 col0 = texture(iChannel0, kaleidoUV(uv, n0, u_angle) + 0.5);
    vec4 col1 = texture(iChannel0, kaleidoUV(uv, n1, u_angle) + 0.5);
    FragColor = mix(col0, col1, blend);
}
