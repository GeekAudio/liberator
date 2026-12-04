// Fragment functions for idx16.m: one table lookup each, differing only in the type of the index.
#include <metal_stdlib>
using namespace metal;
struct V { float4 pos [[position]]; float2 uv; };
struct G { float pad[30]; uint flags; half count; short n; };
struct Cubic { packed_half4 c[4]; };
vertex V vmain(uint vid [[vertex_id]]) {
    float2 p = float2((vid << 1) & 2, vid & 2);
    V o; o.pos = float4(p * 2 - 1, 0, 1); o.uv = p; return o;
}
static half4 eval(const device void *stops, half x) {
    short i = short(x); half f = fract(x);
    const device Cubic *p = (const device Cubic *)stops;
    half4 c0 = p[i].c[0], c1 = p[i].c[1], c2 = p[i].c[2], c3 = p[i].c[3];
    return c0 + f * (c1 + f * (c2 + f * c3));
}
fragment half4 fvoid(V in [[stage_in]], constant G &g [[buffer(0)]], const device void *stops [[buffer(3)]]) {
    return eval(stops, saturate(half(in.uv.x)) * g.count);
}
fragment half4 ftyped(V in [[stage_in]], constant G &g [[buffer(0)]], const device Cubic *stops [[buffer(3)]]) {
    half x = saturate(half(in.uv.x)) * g.count; short i = short(x); half f = fract(x);
    half4 c0 = stops[i].c[0], c1 = stops[i].c[1], c2 = stops[i].c[2], c3 = stops[i].c[3];
    return c0 + f * (c1 + f * (c2 + f * c3));
}
fragment half4 flin(V in [[stage_in]], constant G &g [[buffer(0)]], const device void *stops [[buffer(3)]]) {
    half x = saturate(half(in.uv.x)) * g.count; short i = short(x); half f = fract(x);
    const device half *p = (const device half *)stops; int k = ((g.flags & 0x4000000) ? 5 : 4) * int(i);
    half4 a = half4(p[k], p[k + 1], p[k + 2], p[k + 3]), b = half4(p[k + 4], p[k + 5], p[k + 6], p[k + 7]);
    return mix(a, b, half4(f));
}

fragment half4 fcase(V in [[stage_in]], constant G &g [[buffer(0)]], const device void *stops [[buffer(3)]]) {
    float t = g.pad[0] + in.uv.x * g.pad[1];
    if (g.pad[2] != 0) t = sqrt(t);                 // a value made invalid inside the shader, not passed in
    if (g.pad[3] != 0) t = t / (in.uv.y * g.pad[4]);
    return eval(stops, saturate(half(t)) * g.count);
}
fragment half4 fint(V in [[stage_in]], constant G &g [[buffer(0)]], const device void *stops [[buffer(3)]]) {
    half x = saturate(half(in.uv.x)) * g.count; int i = int(x); half f = fract(x);
    const device Cubic *p = (const device Cubic *)stops;
    half4 c0 = p[i].c[0], c1 = p[i].c[1], c2 = p[i].c[2], c3 = p[i].c[3];
    return c0 + f * (c1 + f * (c2 + f * c3));
}
fragment half4 fushort(V in [[stage_in]], constant G &g [[buffer(0)]], const device void *stops [[buffer(3)]]) {
    half x = saturate(half(in.uv.x)) * g.count; short s = short(x); uint i = uint(s) & 0xffffu; half f = fract(x);
    const device Cubic *p = (const device Cubic *)stops;
    half4 c0 = p[i].c[0], c1 = p[i].c[1], c2 = p[i].c[2], c3 = p[i].c[3];
    return c0 + f * (c1 + f * (c2 + f * c3));
}
fragment half4 fone(V in [[stage_in]], constant G &g [[buffer(0)]], const device void *stops [[buffer(3)]]) {
    half x = saturate(half(in.uv.x)) * g.count; short i = short(x);
    const device Cubic *p = (const device Cubic *)stops;
    return half4(p[i].c[0]);
}
