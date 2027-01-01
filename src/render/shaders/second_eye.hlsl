// vr.second_eye = from_depth: the other eye's picture from one eye's picture and depth.
// Two steps: Map, before the game wipes its depth for the interface, writes where each
// pixel comes from; Colour, when the picture is finished, fetches it from there.
// Build (not part of the normal build): tools/build_shaders.ps1 -> second_eye_ps.h
// For a pixel of the new picture the surface seen there is "t" to the side in the drawn
// picture, where t (the shift of that surface) grows the nearer it is. Searched from the
// nearest possible shift down, so near things cover far ones.
sampler2D g_depth : register(s0);   // point
sampler2D g_map : register(s0);     // Colour: what Map wrote, point
sampler2D g_colour : register(s1);  // linear, mirrored at the edges
float4 P : register(c0);            // x, y: shift = x * (depth - y); z: direction (+1/-1); w: largest shift
float4 T : register(c1);            // x: one pixel's width; y: 1 = show the filled-in places (developer look)

float Shift(float2 uv) { return max(0.0, (tex2Dlod(g_depth, float4(uv, 0, 0)).x - P.y) * P.x); }

float4 Map(float2 uv : TEXCOORD0) : COLOR0 {
    const int kSteps = 24;
    float a = P.w, b = 0.0;  // a: in front of every surface there; b: on or behind one
    [loop] for (int i = 1; i <= kSteps; ++i) {
        const float t = P.w * (1.0 - i / (float)kSteps);
        if (Shift(float2(uv.x + P.z * t, uv.y)) >= t) { b = t; break; }
        a = t;
    }
    [unroll] for (int k = 0; k < 5; ++k) {
        const float m = 0.5 * (a + b);
        const bool hit = Shift(float2(uv.x + P.z * m, uv.y)) >= m;
        b = hit ? m : b;
        a = hit ? a : m;
    }
    const float behind = Shift(float2(uv.x + P.z * a, uv.y));
    const float gap = a - behind;  // large: a place the drawn eye cannot see, next to a nearer thing
    const bool hole = gap > 2.0 * T.x;
    // filled with the background beside it, mirrored (a plain stretch makes streaks)
    const float x = hole ? uv.x + P.z * (a + gap + T.x) : uv.x + P.z * b;
    return hole ? -(x + 1.0) : x + 1.0;  // below zero marks a filled-in place
}

float4 Colour(float2 uv : TEXCOORD0) : COLOR0 {
    const float m = tex2Dlod(g_map, float4(uv, 0, 0)).x;
    float4 c = tex2Dlod(g_colour, float4(abs(m) - 1.0, uv.y, 0, 0));
    if (T.y > 0.5 && m < 0.0) c.rgb = float3(1, 0, 1);
    return c;
}
