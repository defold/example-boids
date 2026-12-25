#version 140
// Copyright 2020-2026 The Defold Foundation
// Copyright 2014-2020 King
// Copyright 2009-2014 Ragnar Svensson, Christian Murray
// Licensed under the Defold License version 1.0 (the "License"); you may not use
// this file except in compliance with the License.
//
// You may obtain a copy of the License, together with FAQs at
// https://www.defold.com/license
//
// Unless required by applicable law or agreed to in writing, software distributed
// under the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
// CONDITIONS OF ANY KIND, either express or implied. See the License for the
// specific language governing permissions and limitations under the License.

in mediump vec3 var_normal;
in lowp vec4 var_color;
in highp vec3 var_world;
in highp float var_depth;
out vec4 color;
uniform fs_uniforms
{
    highp vec4 time;
};
void main()
{
    vec3 n = normalize(var_normal);
    float light = 0.77 + 0.46 * max(dot(n, normalize(vec3(-0.3, 0.9, 0.4))), 0.0);
    vec2 uv = var_world.xz * 0.43;
    uv += 0.6 * sin(uv.yx * 1.4 + time.x * 0.65);
    float wave = sin(uv.x + sin(uv.y + time.x * 0.6)) + cos(uv.y + sin(uv.x - time.x * 0.4));
    float caustic = 1.0 - smoothstep(0.0, 0.25, abs(wave));
    vec3 base = var_color.rgb * light + vec3(0.035, 0.095, 0.12) * caustic * max(n.y, 0.0);

    // Distant water gets brighter toward the surface.
    float surface = smoothstep(0.0, 0.45, var_world.y / max(1.0, var_depth));
    vec3 water = mix(vec3(0.018, 0.12, 0.17), vec3(0.045, 0.37, 0.44), surface);
    color = vec4(mix(base, water, smoothstep(35.0, 315.0, var_depth)), 1.0);
}
