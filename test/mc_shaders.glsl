// Shaders for vk_minecraft.c. "//// NAME vert|frag|comp" starts a shader; the lines
// before the first one are put in front of each. Compiled by Glsl2Spv.java.
#version 460
layout(push_constant) uniform PC { vec4 p[2]; } pc;

//// full vert
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, pc.p[0].x, 1.0);
}

//// solid frag
layout(location = 0) out vec4 o;
void main() { o = pc.p[1]; }

//// params vert
layout(location = 0) in uint slot;
layout(location = 1) in uint inst;
layout(location = 0) flat out uvec4 v;
void main()
{
    gl_Position = vec4((vec2(slot, inst) + 0.5) / vec2(64.0, 16.0) * 2.0 - 1.0, 0.0, 1.0);
    gl_PointSize = 1.0;
    v = uvec4(gl_DrawID | gl_InstanceIndex << 16, gl_BaseVertex, gl_BaseInstance, gl_VertexIndex);
}

//// params_noid vert
// Same without gl_DrawID: an indirect multi-draw stays one hardware packet.
layout(location = 0) in uint slot;
layout(location = 1) in uint inst;
layout(location = 0) flat out uvec4 v;
void main()
{
    gl_Position = vec4((vec2(slot, inst) + 0.5) / vec2(64.0, 16.0) * 2.0 - 1.0, 0.0, 1.0);
    gl_PointSize = 1.0;
    v = uvec4(0xabc | gl_InstanceIndex << 16, gl_BaseVertex, gl_BaseInstance, gl_VertexIndex);
}

//// params frag
layout(location = 0) flat in uvec4 v;
layout(location = 0) out uvec4 o;
void main() { o = v; }

//// texel frag
layout(binding = 0) uniform usamplerBuffer U;
layout(binding = 5) uniform isamplerBuffer I;
layout(location = 0) out uvec4 o;
void main()
{
    int i = (int(gl_FragCoord.x) + int(gl_FragCoord.y) * 256) * int(pc.p[0].y) + int(pc.p[0].z);
    o = pc.p[0].w == 0.0 ? texelFetch(U, i) : uvec4(texelFetch(I, i));
}

//// mip frag
layout(binding = 1) uniform sampler2D s;
layout(location = 0) out vec4 o;
void main() { o = textureLod(s, gl_FragCoord.xy / 64.0, pc.p[0].y); }

//// grad frag
// Implicit derivatives: one texel of level N per pixel selects level N.
layout(binding = 1) uniform sampler2D s;
layout(location = 0) out vec4 o;
void main() { o = texture(s, gl_FragCoord.xy / 64.0 * pc.p[0].y); }

//// cube frag
layout(binding = 2) uniform samplerCube s;
layout(location = 0) out vec4 o;
void main()
{
    const vec3 d[6] = vec3[](vec3(1, .1, .1), vec3(-1, .1, .1), vec3(.1, 1, .1), vec3(.1, -1, .1), vec3(.1, .1, 1), vec3(.1, .1, -1));
    o = texture(s, d[int(gl_FragCoord.x) % 6]);
}

//// oit_bins frag
layout(input_attachment_index = 0, binding = 3) uniform subpassInput bounds;
layout(location = 0) out vec4 a;
layout(location = 1) out vec4 b;
layout(location = 2) out vec4 c;
void main()
{
    vec4 v = subpassLoad(bounds);
    a = v * 2.0;
    b = vec4(v.r + v.g);
    c = vec4(v.b, 1000.0, -3.5, 1.0);
}

//// oit_composite frag
layout(input_attachment_index = 0, binding = 3) uniform subpassInput bounds;
layout(input_attachment_index = 1, binding = 4) uniform subpassInput bin;
layout(location = 0) out vec4 o;
void main()
{
    vec4 v = subpassLoad(bounds), c = subpassLoad(bin);
    if (v.a == 0.0) discard;
    o = vec4(c.r, c.g / 2000.0, -c.b / 14.0, 0.5);
    gl_FragDepth = v.b;
}

//// vfmt vert
layout(location = 0) in ivec2 a;      // RG16_SINT
layout(location = 1) in ivec3 b;      // RGB32_SINT
layout(location = 2) in vec4 c;       // RGBA8_SNORM
layout(location = 3) in vec4 d;       // RGBA8_UNORM
layout(location = 4) in vec2 e;       // RG32_FLOAT
layout(location = 5) in vec3 f;       // RGB32_FLOAT
layout(location = 6) in uint n;       // R32_UINT, one value per 3 instances
layout(location = 0) flat out uvec4 v0;
layout(location = 1) flat out uvec4 v1;
void main()
{
    gl_Position = vec4((vec2(gl_VertexIndex, gl_InstanceIndex) + 0.5) / vec2(64.0, 16.0) * 2.0 - 1.0, 0.0, 1.0);
    gl_PointSize = 1.0;
    v0 = uvec4(a, b.xy);
    v1 = uvec4(uint(b.z) + n, packSnorm4x8(c), packUnorm4x8(d), floatBitsToUint(e.x + e.y + f.x + f.y + f.z));
}

//// vfmt frag
layout(location = 0) flat in uvec4 v0;
layout(location = 1) flat in uvec4 v1;
layout(location = 0) out uvec4 o0;
layout(location = 1) out uvec4 o1;
void main() { o0 = v0; o1 = v1; }

//// slope vert
// Full screen with depth p[0].x at the left edge and p[0].x + p[0].w at the right one.
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, pc.p[0].x + p.x * pc.p[0].w, 1.0);
}

//// cutout frag
// Checkerboard of holes, like leaves and grass: discard with depth writes.
layout(location = 0) out vec4 o;
void main()
{
    ivec2 c = ivec2(gl_FragCoord.xy) / int(pc.p[0].y);
    if (((c.x ^ c.y) & 1) == int(pc.p[0].z)) discard;
    o = pc.p[1];
}

//// arrays comp
// Every kind of descriptor array, indexed with a value known only at run time.
layout(local_size_x = 64) in;
layout(binding = 0) buffer SB { uint d[]; } S[4];
layout(binding = 1) uniform UB { uvec4 v[16]; } U[4];
layout(binding = 2) uniform sampler2D T[6];
layout(binding = 3, r32ui) uniform uimage2D I[4];
layout(binding = 4) buffer OB { uint o[]; };
void main()
{
    int k = int(pc.p[0].x);
    uint i = gl_GlobalInvocationID.x, n = (uint(k) * 64u + i) * 6u;
    ivec2 xy = ivec2(i & 7u, i >> 3);
    uint a = S[k].d[i];
    o[n] = a;
    o[n + 1u] = U[(k + 1) & 3].v[i >> 2][i & 3u];
    o[n + 2u] = uint(texelFetch(T[k + 1], ivec2(xy.x, 0), 0).r * 255.0 + 0.5);
    o[n + 3u] = uint(textureLod(T[k + 2], vec2((float(xy.x) + 0.5) / 8.0, 0.5), 0.0).r * 255.0 + 0.5);
    o[n + 4u] = imageLoad(I[3 - k], xy).r;
    o[n + 5u] = uint(S[k].d.length());
    imageAtomicAdd(I[k], xy, 1000u);
    S[(k + 2) & 3].d[64u + i] = a + 5u;
    atomicAdd(S[(k + 3) & 3].d[128], 1u);
}

//// dstex frag
// Raw depth and stencil of one image through its two single-aspect views.
layout(binding = 1) uniform usampler2D st;
layout(binding = 2) uniform sampler2D de;
layout(location = 0) out uvec4 o;
void main()
{
    ivec2 c = ivec2(gl_FragCoord.xy);
    o = uvec4(floatBitsToUint(texelFetch(de, c, 0).x), texelFetch(st, c, 0).x, 0, 0);
}
