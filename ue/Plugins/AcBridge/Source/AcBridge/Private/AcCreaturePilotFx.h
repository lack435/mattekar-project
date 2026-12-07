#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

/** A point drool hangs from: an authored bone and a position in the mesh's bind space (cm). */
struct FAcCreaturePilotDroolPoint
{
	FName Bone;
	FVector Position = FVector::ZeroVector;
};

/** A star of light on the body (fx-4 flares): an authored bone, a position in the mesh's bind space (cm), its colour
 *  (linear), its size across at scale 1 (cm) and its brightness. */
struct FAcCreaturePilotFlare
{
	FName Bone;
	FVector Position = FVector::ZeroVector;
	FLinearColor Colour = FLinearColor::White;
	float SizeCm = 0.0f;
	float Strength = 0.0f;
};

/**
 * Optional payload fx.json (mattekar-authored-creature-fx-1 to -4): presentation beyond the mesh and
 * its maps. fur_sway_cm is how far the region mask's cloth (fur) sways in full wind; drool lists the points
 * saliva drips from; fx-2 adds marking_glow, how brightly the variant's projected markings (palette-3 marks)
 * glow, at a fixed on-screen brightness so they stand out at night; fx-3 adds translucency, retail's surface
 * translucency (0 opaque): the body draws see-through at 1 - translucency, its front surface only
 * (M_CreaturePilotPbrTranslucent; the shadow Virindi's 0.4); fx-4 adds flares, stars of light riding a bone (the
 * Virindi's crystal pendant); fx-5 adds glow_pulse, a slow breath of the glow (emissive.png) where its alpha is below 1:
 * GlowPulsePeriod seconds per breath, dimming by GlowPulseDepth at its lowest (the Virindi's ornate chest eye).
 * Without it the creature has none of them.
 */
struct FAcCreaturePilotFx
{
	static constexpr float MinGlowPulsePeriod = 1.0f;
	static constexpr float MaxGlowPulsePeriod = 60.0f;
	static constexpr int32 MaxDroolPoints = 8;
	static constexpr float MaxFurSwayCm = 10.0f;
	static constexpr float MaxMarkingGlow = 8.0f;
	static constexpr float MaxTranslucency = 0.95f;
	static constexpr int32 MaxFlares = 4;
	static constexpr float MinFlareSizeCm = 2.0f;
	static constexpr float MaxFlareSizeCm = 300.0f;
	static constexpr float MaxFlareStrength = 8.0f;
	float FurSwayCm = 0.0f;
	float MarkingGlow = 0.0f;
	float Translucency = 0.0f;
	float GlowPulsePeriod = 0.0f;
	float GlowPulseDepth = 0.0f;
	TArray<FAcCreaturePilotDroolPoint> Drool;
	TArray<FAcCreaturePilotFlare> Flares;
};

/** BoneNames are the authored mesh's; every drool point and flare must name one of them. */
bool AcReadCreaturePilotFx(const FString& Json, TConstArrayView<FName> BoneNames, FAcCreaturePilotFx& OutFx, FString& OutError);
/** An absent file is valid and leaves OutFx unset; a malformed one is an error. */
bool AcLoadCreaturePilotFx(const FString& Directory, TConstArrayView<FName> BoneNames, TOptional<FAcCreaturePilotFx>& OutFx,
	FString& OutError);
