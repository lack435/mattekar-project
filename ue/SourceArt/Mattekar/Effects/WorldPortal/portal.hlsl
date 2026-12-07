// MIT. Original procedural portal. NativeColor supplies hue only at runtime.
// Drawn on a world-fixed bounding sphere (engine sphere, local radius 50): the
// retail layered swirl, solved per pixel as sheets on one world-fixed plane.
struct PortalField
{
    float Hash(float3 P)
    {
        P = frac(P * 0.1031);
        P += dot(P, P.yzx + 33.33);
        return frac((P.x + P.y) * P.z);
    }
    float Noise(float3 P)
    {
        float3 I = floor(P), F = frac(P);
        F = F * F * (3.0 - 2.0 * F);
        return lerp(lerp(lerp(Hash(I), Hash(I + float3(1,0,0)), F.x),
                         lerp(Hash(I + float3(0,1,0)), Hash(I + float3(1,1,0)), F.x), F.y),
                    lerp(lerp(Hash(I + float3(0,0,1)), Hash(I + float3(1,0,1)), F.x),
                         lerp(Hash(I + float3(0,1,1)), Hash(I + float3(1,1,1)), F.x), F.y), F.z);
    }
    float Cloud(float3 P)
    {
        return Noise(P) * 0.5 + Noise(P * 2.03 + float3(7.3, 0, 0)) * 0.3
            + Noise(P * 4.11 + float3(13.1, 0, 0)) * 0.2;
    }
    float Rand(float N)
    {
        return frac(sin(N * 12.9898) * 43758.5453);
    }
};
PortalField Field;
float3 Hue = 0;
// Fixed UV samples estimate hue; mip 3 reduces detail when available (else clamps).
// No native shape/detail is carried into the authored effect.
[unroll] for (int Y = 0; Y < 3; ++Y)
{
    [unroll] for (int X = 0; X < 3; ++X)
    {
        Hue += Texture2DSampleLevel(NativeColor, NativeColorSampler,
            float2(0.25 + X * 0.25, 0.25 + Y * 0.25), 3).rgb;
    }
}
Hue = max(Hue, 0.00001);
Hue /= max(Hue.r, max(Hue.g, Hue.b));
// A gentle power deepens saturation without pushing blue toward violet; white stays white.
Hue = pow(Hue, 1.5);
float HueLuma = dot(Hue, float3(0.2126, 0.7152, 0.0722));
float Lightness = saturate((HueLuma - 0.25) / 0.35);
// Highlights lean toward white, less so for light hues: white there reads as a
// pale tan instead of a bright streak.
float3 Highlight = lerp(Hue, float3(1,1,1), lerp(0.32, 0.12, Lightness));
// Fringe accent: the hue turned about the grey axis toward red, whichever way that
// is (blue -> violet, yellow -> amber); white has no turn and stays white.
const float3 GreyAxis = float3(0.57735, 0.57735, 0.57735);
float3 Turn = cross(GreyAxis, Hue);
Turn *= Turn.r < 0.0 ? -1.0 : 1.0;
float3 Accent = Hue * cos(0.55) + Turn * sin(0.55)
    + GreyAxis * dot(GreyAxis, Hue) * (1.0 - cos(0.55));
Accent = max(Accent, 0.02);
Accent /= max(Accent.r, max(Accent.g, Accent.b));

// The view ray in unit bound space.
float3 Origin = LocalCam / 50.0;
float3 Surface = LocalPos / 50.0;
float3 Dir = normalize(Surface - Origin);
// No distortion unless the disc below bends this pixel.
WarpNormal = -Dir;
Refraction = 1.0;
float B = dot(Origin, Dir);
float C = dot(Origin, Origin) - 1.0;
// Only one face of the two-sided bound draws: the entry face from outside, the
// exit face from inside.
if (B * B - C <= 0.0 || (C < 0.0) == (dot(Surface, Dir) < 0.0))
{
    return float4(0, 0, 0, 0);
}
// Opaque scene depth hides whatever lies behind it (the ground cuts the effect).
float SceneT = length(Surface - Origin) * SceneDepth / max(PixelDepth, 0.001);
float Time = Clock;
// The heart cycle (set from C++, which flares the light from the same phase): energy
// gathers into the center, then releases as a wave rolling out across the disc.
float Gather = smoothstep(0.0, 0.55, HeartPhase) * (1.0 - smoothstep(0.55, 0.62, HeartPhase));
float Release = smoothstep(0.58, 0.62, HeartPhase) * (1.0 - smoothstep(0.62, 0.95, HeartPhase));
float WaveRadius = saturate((HeartPhase - 0.58) / 0.32) * 0.95;

// The retail portal: swirl sheets anchored on one plane that faces the portal's
// heading (local -Y). Like the native emitter, each sheet is born small at the
// center, then grows tenfold while it fades and turns, so one face turns clockwise
// and the other anticlockwise. Edge-on it thins to a line.
const float3 PlaneNormal = float3(0, -1, 0);
// How far from geometry a layer starts to dissolve, in bound units: about 34 cm
// along the view ray, and about 41 cm above the ground under the portal.
const float ContactSoftness = 0.10;
const float GroundSoftness = 0.12;
const int Sheets = 14;
const float Life = 2.4;
float Facing = dot(Dir, PlaneNormal);
float Divisor = abs(Facing) < 0.0001 ? 0.0001 : Facing;
float3 Light = 0;
float Clear = 1.0;

// Where the ray meets the plane itself: the throat, the release wave and the
// distortion are all drawn there.
float PlaneT = -dot(Origin, PlaneNormal) / Divisor;
bool bPlane = PlaneT > 0.0 && PlaneT < SceneT;
float2 Flat = 0;
float FlatR = 2.0;
if (bPlane)
{
    float3 PlaneHit = Origin + Dir * PlaneT;
    Flat = float2(PlaneHit.x, PlaneHit.z);
    FlatR = length(Flat);
}
float FlatAngle = atan2(Flat.y, Flat.x);
float2 Radial = Flat / max(FlatR, 0.0001);
// The sheets' turning direction in plane coordinates.
float2 Turning = float2(Radial.y, -Radial.x);

// The throat: a glimpse of portal space at the heart, its streaks flowing inward
// like the travel effect's tunnel.
float Throat = (1.0 - smoothstep(0.06, 0.28, FlatR)) * (bPlane ? 1.0 : 0.0);
if (Throat > 0.0)
{
    // Log-radius flow keeps the folds broad at the mouth and compresses them
    // toward the heart. The two drifting fields interrupt each other's contours.
    float Depth = -log(max(FlatR, 0.018)) * 1.8;
    float Twist = FlatAngle + Depth * 0.65 + Time * 0.22;
    float2 Ring = float2(cos(Twist), sin(Twist));
    float Streak = Field.Cloud(float3(Ring * 2.8, Depth - Time * 1.2));
    float FoldPhase = Twist * 4.0 - Depth * 3.0 + (Streak - 0.5) * 5.0;
    // Put a second angle seam on the opposite half-axis, then use the local
    // derivative that did not cross a wrap. A 2*pi jump must not widen the folds.
    float ShiftedFoldPhase = FoldPhase + (FlatAngle < 0.0 ? 4.0 * 6.28318530718 : 0.0);
    float FoldWidth = min(0.3, max(0.10, min(fwidth(FoldPhase), fwidth(ShiftedFoldPhase)) * 0.7));
    float Fold = 1.0 - smoothstep(FoldWidth, FoldWidth * 2.0, abs(sin(FoldPhase)));
    // Heat lives on converging strands, never on a filled radial glow sprite.
    // Their gaps survive all the way into the center.
    float Heat = 1.0 - smoothstep(0.025, 0.14, FlatR);
    float HeatPulse = 1.0 + Gather * 0.6 + Release * 0.35;
    float3 HotThread = lerp(Highlight, float3(1,1,1), Heat * lerp(0.55, 0.15, Lightness));
    float3 Space = Hue * 0.004 + HotThread * Fold * smoothstep(0.3, 0.65, Streak)
        * (0.65 + Heat * 3.4) * HeatPulse;
    float Contact = min(saturate((SceneT - PlaneT) / ContactSoftness),
        saturate((Flat.y - GroundLevel) / GroundSoftness));
    float Cover = Throat * 0.45 * Contact;
    Light += Space * Cover;
    Clear *= 1.0 - Cover;
}

[unroll] for (int Sheet = 0; Sheet < Sheets; ++Sheet)
{
    float Age = Time / Life + (float)Sheet / Sheets;
    float Cycle = floor(Age);
    Age = frac(Age);
    // A fresh identity per birth, so no two sheets repeat.
    float Id = Cycle * 17.0 + Sheet;
    float Size = lerp(0.09, 0.91, Age);
    // Each sheet leans off the plane and sits at its own depth, young ones in front,
    // so the stack has thickness. The lean is bounded by how far the rim moves (about
    // 20 cm), so small young sheets tilt strongly near the heart while the large ones
    // stay close to the plane and do not bulge out of an alcove.
    float2 LeanDir = normalize(float2(Field.Rand(Id + 5.5), Field.Rand(Id + 6.5)) - 0.5 + 0.0001);
    float LeanAngle = min(0.5, 0.06 / Size) * (0.6 + 0.4 * Field.Rand(Id + 7.5))
        + 0.03 * sin(Age * 3.0 + Id);
    float2 Lean = LeanDir * LeanAngle;
    float3 SheetNormal = normalize(float3(sin(Lean.x), -1.0, sin(Lean.y)));
    float3 SheetU = normalize(float3(1, 0, 0) - SheetNormal * SheetNormal.x);
    float3 SheetV = cross(SheetNormal, SheetU);
    float Offset = (Field.Rand(Id + 0.5) - 0.5) * 0.06 + (1.0 - Age) * 0.04;
    float SheetFacing = dot(Dir, SheetNormal);
    float HitT = (Offset - dot(Origin, SheetNormal)) / (abs(SheetFacing) < 0.0001 ? 0.0001 : SheetFacing);
    if (HitT < 0.0 || HitT > SceneT)
    {
        continue;
    }
    float3 Hit = Origin + Dir * HitT;
    float2 Q = float2(dot(Hit, SheetU), dot(Hit, SheetV))
        - (float2(Field.Rand(Id + 1.5), Field.Rand(Id + 2.5)) - 0.5) * 0.05;
    float R = length(Q) / Size;
    if (R >= 1.0)
    {
        continue;
    }
    // Spin and growth turn the sheet the same way: the angle advances with age, and
    // the spiral winds so that growing pulls its lines along with the spin.
    float Spin = Age * (2.7 + Field.Rand(Id + 8.5) * 1.3) + Field.Rand(Id + 3.5) * 6.2832;
    float Phi = atan2(Q.y, Q.x) + Spin;
    float2 Polar = float2(cos(Phi), sin(Phi)) * R;
    // Noise bends and interrupts fine strands; it is not a luminous cloud body.
    float Wisp = Field.Cloud(float3(Polar * 3.0, Id + Age * 0.8));
    float Fine = Field.Noise(float3(Polar * 9.0, Id * 1.7 + Age * 1.5));
    // Sheet-space size of one pixel: fine lines fade before they alias.
    float Pixel = length(fwidth(Q)) / Size;
    float Sharp = 1.0 - smoothstep(0.004, 0.02, Pixel);
    // Multiple narrow, frayed runs carry the swirl. Sparse secondary threads split
    // away from the main strands; pixel-aware widths keep their edges resolved.
    float Detail = Field.Noise(float3(Polar * 27.0, Id * 2.3 + Age * 0.9));
    // Three shared currents organize the independent sheets. Use physical radius
    // rather than sheet age so bright runs gather along the same winding paths.
    // Slow bends and unequal widths keep these from becoming three rigid spokes.
    float CurrentNoise = Field.Noise(float3(Q * 5.0, Time * 0.23));
    float CurrentPhase = atan2(Q.y, Q.x) * 3.0 - length(Q) * 11.0
        + Time * 0.9 + (CurrentNoise - 0.5) * 2.0;
    float CurrentWidth = lerp(0.18, 0.48, CurrentNoise);
    float Current = 1.0 - smoothstep(CurrentWidth, CurrentWidth + 0.42,
        abs(sin(CurrentPhase * 0.5)));
    float Flare = smoothstep(0.48, 0.76, CurrentNoise) * Current;
    float Strength = 0.65 + Current * 0.95;
    float Phase = 2.0 * Phi - 11.0 * R + (Wisp - 0.5) * 3.0
        + (Fine - 0.5) * 0.9 + (Detail - 0.5) * 0.35;
    float Ripple = 0.5 + 0.5 * sin(Phase);
    float Tear = smoothstep(0.26, 0.6, Wisp + (Fine - 0.5) * 0.4);
    float ThreadWidth = max(0.018 * (1.0 + Current * 1.2 + Flare * 0.6), Pixel * 5.0);
    float Runs = smoothstep(0.24, 0.56, Fine * 0.65 + Detail * 0.35);
    float Across = abs(sin(Phase * 0.5));
    float Streak = (1.0 - smoothstep(ThreadWidth, ThreadWidth * 2.5, Across)) * Tear * Runs;
    float SplitPhase = Phase * 1.9 + (Detail - 0.5) * 1.4;
    float Filament = (1.0 - smoothstep(ThreadWidth, ThreadWidth * 2.0, abs(sin(SplitPhase * 0.5))))
        * smoothstep(0.35, 0.66, Fine) * Runs * Sharp;
    float Knots = pow(saturate(Detail), 6.0) * Streak * 5.0;
    // A ragged rim of wisps instead of a clean disc edge.
    float Disk = 1.0 - smoothstep(0.58, 1.0, R + (Wisp - 0.5) * 0.5);
    // Native alpha falls linearly with age; a short ramp hides the birth.
    float Fade = (1.0 - Age) * smoothstep(0.0, 0.08, Age);
    float Halo = pow(1.0 - Across, 5.0) * Tear;
    // Retail's fullness comes from overlapping blue bands beneath the bright
    // strands. Keep their coverage through the quieter parts of the currents;
    // only the highlights need the strong current mask. These bands follow the
    // same spiral phase, rather than filling the disc with a cloudy veil.
    float BandTear = smoothstep(0.18, 0.52, Wisp + (Fine - 0.5) * 0.25);
    float Body = Disk * (Halo * 0.85 + Ripple * Ripple * BandTear * 0.32)
        * (0.55 + Fine * 0.8) * (0.95 + Current * 0.25);
    // Soft contact: a sheet dissolves in ragged wisps where it meets geometry (ground,
    // stairs, alcove walls). A bright, broken contact fringe makes the intersection
    // legible instead of making the entire portal appear to float above the floor.
    float Near = min(saturate((SceneT - HitT) / ContactSoftness), saturate((Hit.z - GroundLevel) / GroundSoftness));
    float Contact = saturate(Near * 1.4 - 0.2 - (Wisp - 0.5) * 0.8 * (1.0 - Near));
    float Pool = Contact * (1.0 - Contact) * 4.0;
    float ContactRuns = 0.3 + 0.7 * smoothstep(0.32, 0.68, Fine);
    float Cover = saturate((Body + Disk * (Streak * 0.25 + Filament * 0.1)) * Fade) * Contact;
    // The native hue leads (white, red, yellow and violet portals stay themselves);
    // a slight accent only deepens the darker bands.
    float3 Tint = lerp(Hue, Accent, Field.Rand(Id + 4.5) * 0.12);
    float3 ThreadColor = lerp(Tint, float3(1,1,1), lerp(0.08, 0.06, Lightness));
    float Heat = 1.0 - smoothstep(0.035, 0.15, length(Q));
    float3 HotThread = lerp(ThreadColor, Highlight, Heat * 0.8);
    float HeatPulse = 1.0 + Heat * (1.7 + Gather * 1.2 + Release * 0.6);
    Light += (Tint * Body + (HotThread * Streak * (0.85 + Flare * 0.6) * Strength
          + Highlight * Filament * 0.35 + Highlight * Knots * Strength) * HeatPulse) * Disk * Fade * Contact * 0.85;
    // More overlap should fill the swirl, not intensify the floor stripe.
    Light += lerp(Tint, Highlight, 0.35) * Pool * Disk * Fade * ContactRuns * (4.0 / Sheets);
    Clear *= 1.0 - Cover;
}

if (bPlane)
{
    float Contact = min(saturate((SceneT - PlaneT) / ContactSoftness),
        saturate((Flat.y - GroundLevel) / GroundSoftness));
    // The release catches broken folds rather than drawing a circular shock ring
    // or lightning bolts across the face.
    float SurgeNoise = Field.Cloud(float3(Flat * 8.0, Time * 0.4));
    float WaveDistance = (FlatR + (SurgeNoise - 0.5) * 0.12 - WaveRadius) / 0.065;
    float Wave = exp(-WaveDistance * WaveDistance)
        * smoothstep(0.4, 0.7, SurgeNoise) * Release * (1.0 - WaveRadius);
    Light += Highlight * Wave * 0.25 * Contact;
    // A moving refractive membrane spans the swirl's interior, including its clear
    // gaps. Broad tangential drag bends background shapes; smaller ripples shimmer.
    // Fade before the outer sheets so it never exposes a spherical lens boundary.
    float Core = 1.0 - smoothstep(0.25, 0.56, FlatR);
    float Drag = smoothstep(0.008, 0.07, FlatR) * Core;
    float Push = Wave * 1.3 * Core;
    float WarpNoise = Field.Noise(float3(Flat * 13.0, Time * 0.55));
    float Ripple = sin(FlatR * 31.0 - FlatAngle * 2.0 - Time * 2.6 + WarpNoise * 2.0);
    float2 Bend = Turning * Drag * (0.65 + 0.25 * Ripple)
        + Radial * (Push + Drag * (WarpNoise - 0.5) * 0.55);
    // Refraction samples the screen, so at grazing angles it smears nearer geometry
    // (an alcove's front wall) across the disc: keep it to views that face the disc.
    float Square = smoothstep(0.55, 0.85, abs(Facing));
    WarpNormal = normalize(-Dir + float3(Bend.x, 0, Bend.y) * 0.8 * Contact * Square);
    Refraction = 1.0 + 0.32 * saturate(Drag + Push) * Contact * Square;
}
float Alpha = 1.0 - Clear;
Alpha = max(Alpha, min(0.3, max(Light.r, max(Light.g, Light.b)) * 0.25));
return float4(Light / max(Alpha, 0.001) * 30.0 * GlowGain, Alpha);
