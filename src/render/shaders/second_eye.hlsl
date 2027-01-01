// vr.second_eye = from_depth: the other eye's picture from one eye's picture and depth.
// Two steps: Map (helped by Tiles and Window), before the game wipes its depth for the interface, writes where each
// pixel comes from; Colour, when the picture is finished, fetches it from there.
// Build (not part of the normal build): tools/build_shaders.ps1 -> second_eye_*.h
// For a pixel of the new picture the surface seen there is "t" to the side in the drawn
// picture, where t (the shift of that surface) grows the nearer it is. Searched from the
// nearest possible shift down, so near things cover far ones. Tiles and Window find the
// largest shift anywhere in reach first: far scenery then needs only a step or two.
sampler2D g_depth : register(s0);   // point
sampler2D g_map : register(s0);     // Colour: what Map wrote, point
sampler2D g_colour : register(s1);  // linear, mirrored at the edges
sampler2D g_tiles : register(s0);   // Window: the largest shift in each tile, point
sampler2D g_window : register(s1);  // Map: the largest shift in reach of each tile, point
float4 P : register(c0);            // x, y: shift = x * (depth - y); z: direction (+1/-1); w: largest shift
float4 T : register(c1);            // x: one pixel's width; y: 1 = show the filled-in places (developer look); z, w: a tile's width and height

float Shift(float2 uv) { return max(0.0, (tex2Dlod(g_depth, float4(uv, 0, 0)).x - P.y) * P.x); }

float4 Tiles(float2 uv : TEXCOORD0) : COLOR0 {
    float most = 0.0;
    [unroll] for (int y = 0; y < 4; ++y)
        [unroll] for (int x = 0; x < 8; ++x)
            most = max(most, Shift(uv + float2((x + 0.5) / 8.0 - 0.5, (y + 0.5) / 4.0 - 0.5) * T.zw));
    return most;
}

float4 Window(float2 uv : TEXCOORD0) : COLOR0 {
    float most = tex2Dlod(g_tiles, float4(uv.x - P.z * T.z, uv.y, 0, 0)).x;  // one tile to spare on every side
    [unroll] for (int i = 0; i <= 12; ++i) most = max(most, tex2Dlod(g_tiles, float4(uv.x + P.z * i * T.z, uv.y, 0, 0)).x);
    return most;
}

float4 Map(float2 uv : TEXCOORD0) : COLOR0 {
    const int kSteps = 24;
    const float step = P.w / kSteps;
    float a = min(P.w, tex2Dlod(g_window, float4(uv, 0, 0)).x + 2.0 * T.x);  // a: in front of every surface there
    float b = 0.0;                                                           // b: on or behind one
    [loop] for (int i = 1; i <= kSteps; ++i) {
        const float t = max(0.0, a - step);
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
    // Between a and b the picture jumps from the background to a nearer thing. Unless b is that
    // thing's true place here, this is a place the drawn eye cannot see - also where it is less
    // than a pixel or two wide (taken for the near thing, those drew a ghost line along it).
    const float front = Shift(float2(uv.x + P.z * b, uv.y));
    const bool hole = front - behind > 2.0 * T.x && front - b > 0.75 * T.x;
    // The game softens its edges, so the background's first pixels beside a near thing carry
    // some of its colour: shifted away from it they were a ghost line along it. Everything
    // within kClean pixels of such an edge is fetched from that far out instead.
    const float kClean = 4.0;
    float x = uv.x + P.z * b;
    if (hole) {
        // filled with the background beside it, mirrored (a plain stretch makes streaks)
        x = uv.x + P.z * (a + gap + kClean * T.x);
    } else {
        const float here = Shift(float2(x, uv.y));
        float move = 0.0;
        [unroll] for (int n = 3; n >= 1; --n)
            if (Shift(float2(x - P.z * n * T.x, uv.y)) - here > (1.5 + 0.5 * n) * T.x) move = kClean - n;
        const float2 to = float2(x + P.z * move * T.x, uv.y);
        if (move > 0.0 && abs(Shift(to) - here) < 2.0 * T.x) x = to.x;  // not onto another thing
    }
    return hole ? -(x + 1.0) : x + 1.0;  // below zero marks a filled-in place
}

float4 Colour(float2 uv : TEXCOORD0) : COLOR0 {
    const float m = tex2Dlod(g_map, float4(uv, 0, 0)).x;
    float4 c = tex2Dlod(g_colour, float4(abs(m) - 1.0, uv.y, 0, 0));
    if (T.y > 0.5 && m < 0.0) c.rgb = float3(1, 0, 1);
    return c;
}
