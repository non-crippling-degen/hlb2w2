#version 450
#extension GL_GOOGLE_include_directive : require
// The sky behind a battle's map. It leaves no pixel out, so that the GPU need not draw it where the map hides it.
#include "gx_common.glsl"
#include "gx_world.glsl"
float chance(float cell, float purpose) { return fract(sin(cell * 127.1 + purpose * 311.7) * 43758.5453); }
// One row of clouds, a cloud to a cell: heaps of round puffs with a flat foot. p is in the sky's pixels, right along
// the horizon and up from it. 0 is clear sky, 1 a cloud's shaded side, 2 its body and 3 its lit edge.
int cloudRow(vec2 p, float cellWidth, float foot, float size, float row) {
    int tone = 0;
    float cell = floor(p.x / cellWidth);
    for (float c = cell - 1.0; c <= cell + 1.0; c++) {
        if (chance(c, row) < 0.25) continue;
        float grown = size * mix(0.65, 1.15, chance(c, row + 1.0));
        vec2 at = p - vec2((c + mix(0.3, 0.7, chance(c, row + 2.0))) * cellWidth,
                           foot + floor(size * 0.8 * chance(c, row + 3.0)));
        if (at.y < 0.0 || at.y > grown * 2.0 || abs(at.x) > grown * 3.2) continue;
        for (float i = 0.0; i < 7.0; i++) {
            // The middle puffs are the tallest
            float along = i / 3.0 - 1.0, radius = grown * (1.0 - 0.62 * abs(along)) *
                          mix(0.75, 1.1, chance(c * 7.0 + i, row + 4.0));
            vec2 off = at - vec2(along * grown * 2.3, radius * 0.35);
            float away = length(off);
            if (away >= radius) continue;
            float light = dot(off, vec2(-0.45, 0.89)) / radius;
            int lit = light > 0.62 ? 3 : light > -0.05 ? 2 : 1;
            tone = max(tone, at.y < grown * 0.22 ? 1 : lit);
        }
    }
    return tone;
}
void main() {
    // The sky is lighter toward the horizon
    float height = clamp((gl_FragCoord.y - place.y) / place.w, 0.0, 1.0);
    vec3 sky = mix(skyColor.rgb, mix(skyColor.rgb, vec3(1), 0.35), height * height);
    if (skyColor.a > 0.0) {
        // Out of doors: the sky pales down to the horizon (skyColor.a, as a share of the scene's height), and
        // under it the ground past the map lies in haze, a little darker the nearer it is
        // Where the field has fog the far ground goes into its colour, so the horizon is that colour too
        vec3 pale = fogColor.a > 0.0 ? fogColor.rgb : mix(skyColor.rgb, vec3(1), 0.45);
        if (height < skyColor.a) {
            float t = height / skyColor.a;
            sky = fogColor.a > 0.0 ? mix(mix(skyColor.rgb, pale, 0.45), pale, t) : mix(skyColor.rgb, pale, t * t * t);
            // In the game's own pixels, 216 to the scene's height
            float across = (gl_FragCoord.x - place.x) / place.w;
            vec2 at = floor(vec2(across + clouds.x, skyColor.a - height) * 216.0);
            // The sky as a cloud covers it: stars, the sun and the moon are behind the clouds
            vec3 bare = sky;
            if (clouds.y > 0.0 && heavens.w > 0.0) {
                // Stars by night, fewer toward the horizon; then the sun or the moon
                vec3 mixed = fract(mod(at, 1024.0).xyx * 0.1031);
                mixed += dot(mixed, mixed.yzx + 33.33);
                float star = fract((mixed.x + mixed.y) * mixed.z);
                if (heavens.y >= 3.0 && star > 0.9935 && at.y > 6.0 + 40.0 * fract(star * 91.0))
                    sky = mix(sky, vec3(1), 0.35 + 0.6 * fract(star * 57.0));
                // The sun is low and large at evening, and the moon a crescent
                bool moon = heavens.y >= 3.0, low = heavens.y == 2.0;
                float radius = low ? 9.0 : moon ? 6.0 : 7.0;
                vec2 from = vec2(floor((across - place.z / place.w * 0.5 - heavens.x) * 216.0),
                                 at.y - (low ? 13.0 : heavens.y == 0.0 ? 24.0 : 44.0)) + 0.5;
                float away = length(from);
                vec3 body = moon ? vec3(0.93, 0.94, 0.86) : low ? vec3(1.0, 0.86, 0.55) : vec3(1.0, 0.97, 0.80);
                if (away < radius && !(moon && length(from - vec2(3.0, 1.5)) < radius))
                    sky = body;
                else if (!moon)
                    // Its glow, in three steps
                    sky = mix(sky, body, 0.14 * floor(clamp(1.0 - (away - radius) / 26.0, 0.0, 1.0) * 3.99));
            }
            if (clouds.y > 0.0) {
                // The far row is lower, smaller and paler
                int near = cloudRow(at, 150.0, 30.0, 15.0, 0.0),
                    far = near != 0 ? 0 : cloudRow(at, 64.0, 7.0, 5.0, 9.0);
                // White by day, and by night little lighter than the sky
                float light = max(skyColor.r, max(skyColor.g, skyColor.b));
                float tone = near != 0 ? float(near) / 3.0 : far != 0 ? 0.3 + float(far) * 0.1 : 0.0;
                sky = mix(tone > 0.0 ? bare : sky, vec3(1), tone * light * 0.95 * clouds.y);
            }
            if (heavens.z > 0.0) {
                // Hills along the horizon where the land goes on: a far ridge, and a nearer, darker and lower one
                float far = 7.0 + 4.0 * sin(at.x * 0.021 + 1.0) + 2.0 * sin(at.x * 0.057) + sin(at.x * 0.13 + 2.0);
                float near = 3.0 + 2.5 * sin(at.x * 0.034 + 4.0) + 1.5 * sin(at.x * 0.083 + 0.5);
                float veil = fogColor.a > 0.0 ? 0.5 : 0.0;
                if (at.y < floor(near * heavens.z))
                    sky = mix(pale * vec3(0.60, 0.74, 0.76), pale, veil);
                else if (at.y < floor(far * heavens.z))
                    sky = mix(pale * vec3(0.78, 0.86, 0.94), pale, veil);
            }
        } else {
            float t = clamp((height - skyColor.a) / max(1.0 - skyColor.a, 0.001), 0.0, 1.0);
            sky = fogColor.a > 0.0 ? pale : mix(pale * 0.90, pale * 0.66, sqrt(t));
        }
    }
    outColor = vec4(shown(mix(sky, tintColor.rgb, tintColor.a), 0u, 0u), 1);
}
