R"CRT(
// The CRT filter's passes (nr_crt.h says what each does). One text for GLSL (nr_crt.cpp) and HLSL (the Vulkan window),
// each with a prelude of its own: float2.. names, lerp, frac, saturate, SAMPLE0, SAMPLE1 and the constants k[16].
//
// k[0]  the picture's part shown, in its texels (x, y, w, h)
// k[1]  the size of texture 0 (w, h); > 0.5: texture 0 / texture 1 have their rows bottom up (OpenGL's own pictures)
// k[2]  this pass's size (w, h); the TV picture's (samples across, lines)
// k[3]  colour carried on the picture (1: composite); the carrier's phase, in quarters; the reads of a sample (across, down)
// k[4]  the beam's width in the dark and in full light, and half a screen pixel's, in lines; the tube's gamma
// k[5]  the mask (0 stripes, 1 slots, 2 dots); its pitch and a slot's height in pixels; the light left between phosphors
// k[6]  the glow in the glass; the curve across and down; the corners' radius (a share of the height)
// k[7]..k[15]  the signal's filter, sample 0 to 8 from the middle: the picture's weight, the colour's; k[7].z the edges'
//              shade; k[7].w one over the screen's gamma; k[8].z how much of the fine detail the tuner takes for colour;
//              k[8].w thick lines: half as many
float3 pic(float2 uv)
{
    return SAMPLE0(float2(uv.x, k[1].z > 0.5 ? 1.0 - uv.y : uv.y)).rgb;
}
float3 halo(float2 uv)
{
    return SAMPLE1(float2(uv.x, k[1].w > 0.5 ? 1.0 - uv.y : uv.y)).rgb;
}
float3 lightOf(float3 c)
{
    return pow(max(c, float3(0.0, 0.0, 0.0)), k[4].www);
}

// ---- 1. The game's picture as the console sends it: so many samples a line, so many lines ----
float4 crtTv(float2 uv)
{
    float2 cell = k[0].zw / k[2].xy;
    float2 at = k[0].xy + floor(uv * k[2].xy) * cell;
    float2 n = k[3].zw;
    float2 low = float2(0.5, 0.5) / k[1].xy;
    float3 sum = float3(0.0, 0.0, 0.0);
    for (int y = 0; y < int(n.y); ++y)
        for (int x = 0; x < int(n.x); ++x)
            sum += pic(clamp((at + (float2(float(x), float(y)) + 0.5) * cell / n) / k[1].xy, low, 1.0 - low));
    return float4(sum / (n.x * n.y), 1.0);
}

// ---- 2. The cable and the TV's tuner: brightness and colour through their filters ----
// Composite: the colour rides on the brightness, on a carrier of a quarter of the samples' rate, and the TV takes the two
// apart again - not quite: fine detail comes out as colour, colour edges as dots. The colour's second axis turns over
// from line to line, as PAL's.
float4 crtSignal(float2 uv)
{
    float2 at = floor(uv * k[2].xy);
    float down = (at.y + 0.5) / k[2].y;
    float turn = frac(at.y * 0.5) < 0.25 ? 1.0 : -1.0;
    float phase = at.x + at.y * 3.0 + k[3].y;
    float light = 0.0;
    float2 colour = float2(0.0, 0.0);
    for (int i = -8; i <= 8; ++i)
    {
        float2 w = k[7 + abs(i)].xy;
        float3 c = pic(float2((at.x + 0.5 + float(i)) / k[2].x, down));
        float y = dot(c, float3(0.299, 0.587, 0.114));
        float2 uvIn = float2(0.492 * (c.b - y), 0.877 * (c.r - y));
        float q = phase + float(i);
        q -= 4.0 * floor(q * 0.25);
        float2 carrier = float2(q < 0.5 ? 0.0 : q < 1.5 ? 1.0 : q < 2.5 ? 0.0 : -1.0, (q < 0.5 ? 1.0 : q < 1.5 ? 0.0 : q < 2.5 ? -1.0 : 0.0) * turn);
        float wave = y + dot(uvIn, carrier);
        light += w.x * lerp(y, wave, k[3].x);
        colour += w.y * lerp(uvIn, 2.0 * (y * k[8].z + dot(uvIn, carrier)) * carrier, k[3].x);
    }
    float b = light + colour.x / 0.492, r = light + colour.y / 0.877;
    float g = (light - 0.299 * r - 0.114 * b) / 0.587;
    return float4(saturate(float3(r, g, b)), 1.0);
}

// ---- 3. and 4. The light that spreads in the glass, across and then down (kept as its square root) ----
float4 crtGlowAcross(float2 uv)
{
    float3 sum = float3(0.0, 0.0, 0.0);
    float all = 0.0;
    for (int i = -6; i <= 6; ++i)
    {
        float w = exp(-float(i * i) / 15.0);
        sum += w * lightOf(pic(uv + float2(float(i) / k[2].x, 0.0)));
        all += w;
    }
    return float4(sqrt(sum / all), 1.0);
}
float4 crtGlowDown(float2 uv)
{
    float3 sum = float3(0.0, 0.0, 0.0);
    float all = 0.0;
    for (int i = -6; i <= 6; ++i)
    {
        float w = exp(-float(i * i) / 15.0);
        float3 c = pic(uv + float2(0.0, float(i) / k[2].y));
        sum += w * c * c;
        all += w;
    }
    return float4(sqrt(sum / all), 1.0);
}

// ---- 5. The tube: the beam's lines, the glow, the phosphors, the glass ----
float modulo(float a, float b)
{
    return a - b * floor(a / b);
}
// How much of the screen pixel [at, at + 1) each colour's stripe covers, the stripes `pitch` pixels a set.
float3 stripeCover(float at, float pitch)
{
    float w = pitch / 3.0;
    float3 from = float3(0.0, w, 2.0 * w);
    return saturate(min(float3(at + 1.0, at + 1.0, at + 1.0), from + w) - max(float3(at, at, at), from));
}
float3 stripes(float x, float pitch)
{
    float at = modulo(x, pitch);
    if (pitch < 2.5) // (two pixels a set: red and blue together, then green - no room for three)
        return at < 0.75 ? float3(1.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0);
    return stripeCover(at, pitch) + stripeCover(at - pitch, pitch);
}
// The phosphors at a screen pixel (0 dark .. 1 lit, a colour) and, in w, their mean over the screen.
float4 phosphors(float2 at)
{
    float pitch = k[5].y, tall = k[5].z;
    float mean = pitch < 2.5 ? 0.5 : 1.0 / 3.0;
    if (k[5].x < 0.5)
        return float4(stripes(at.x, pitch), mean);
    if (k[5].x < 1.5) // slots: stripes cut into pieces, each other set half a piece lower
    {
        float odd = modulo(floor(at.x / pitch), 2.0);
        float gap = max(1.0, floor(tall / 6.0 + 0.5));
        float row = modulo(at.y + odd * floor(tall * 0.5), tall);
        float keep = 0.7 * gap / tall;
        return float4(stripes(at.x, pitch) * (row < gap ? 0.3 : 1.0), mean * (1.0 - keep));
    }
    float band = floor(at.y / tall); // dots: each row of them half a set along
    float last = tall > 2.5 && modulo(at.y, tall) > tall - 1.5 ? 1.0 : 0.0;
    float cut = tall > 2.5 ? 0.5 / tall : 0.0;
    return float4(stripes(at.x + modulo(band, 2.0) * pitch * 0.5, pitch) * (1.0 - 0.5 * last), mean * (1.0 - cut));
}
float4 crtScreen(float2 uv)
{
    float2 p = uv * 2.0 - 1.0;
    float2 q = p * (1.0 + k[6].yz * p.yx * p.yx);
    // The glass's edge, its corners round: black past it.
    float2 size = k[2].xy * 0.5;
    float radius = k[6].w * k[2].y;
    float2 d = abs(q) * size - (size - radius);
    float past = length(max(d, float2(0.0, 0.0))) + min(max(d.x, d.y), 0.0) - radius;
    float glass = saturate(0.5 - past);
    float2 t = q * 0.5 + 0.5;
    // The beam draws a line at a time, wider where it is brighter; its light is the same whatever its width.
    // (Thick lines: half as many, each over two of the picture's, which shows through them as fine as it is.)
    float many = k[2].w * (1.0 - 0.5 * k[8].w), pixel = k[4].z * (1.0 - 0.5 * k[8].w);
    float at = t.y * many - 0.5;
    float first = floor(at);
    at -= first;
    float3 light = float3(0.0, 0.0, 0.0);
    float3 whole = lightOf(pic(t));
    for (int i = -1; i <= 2; ++i)
    {
        float3 c = whole;
        if (k[8].w < 0.5)
            c = lightOf(pic(float2(t.x, (first + float(i) + 0.5) / k[2].w)));
        float3 w = lerp(k[4].xxx, k[4].yyy, sqrt(c));
        float3 v = 2.0 * (w * w + pixel * pixel);
        float away = at - float(i);
        light += c * exp(-away * away / v) / sqrt(3.14159265 * v);
    }
    float3 spread = halo(t);
    light = lerp(light, spread * spread, k[6].x);
    light *= 1.0 - k[7].z * 0.5 * dot(p, p);
    // The phosphors. Each colour's light on its own part of the screen, as bright there as it takes for the eye to see the
    // same picture from afar; what a screen's pixel cannot give goes to the pixels beside it, so white stays white.
    float4 m = phosphors(floor(uv * k[2].xy));
    float3 lit = min(float3(1.0, 1.0, 1.0), light / (m.w + (1.0 - m.w) * k[5].w));
    float3 between = max((light - m.w * lit) / (1.0 - m.w), float3(0.0, 0.0, 0.0));
    light = lerp(between, lit, m.xyz);
    return float4(pow(saturate(light), k[7].www) * glass, 1.0);
}
)CRT"
