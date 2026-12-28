#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

/** Drool liquid appearance selected by fx-6 drool_style or a drool point's per-anchor style. */
enum class EAcCreatureDroolStyle : uint8
{
	Saliva = 0,
	Acid = 1,
	Blood = 2,
};

/** A point drool hangs from: an authored bone, a position in the mesh's bind space (cm) and its liquid style. */
struct FAcCreaturePilotDroolPoint
{
	FName Bone;
	FVector Position = FVector::ZeroVector;
	EAcCreatureDroolStyle Style = EAcCreatureDroolStyle::Saliva;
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

/** A floating-joint binding link (fx-7 bindings): opposing inner-face anchors on two authored bones (bind space, cm). */
struct FAcCreaturePilotBindingLink
{
	FName BoneA;
	FVector PositionA = FVector::ZeroVector;
	FName BoneB;
	FVector PositionB = FVector::ZeroVector;
	double RestLengthCm = 0.0;
};

/** An underside dust-shedding point (fx-7 bindings): an authored bone, bind-space anchor (cm) and horizontal spread radius. */
struct FAcCreaturePilotDustPoint
{
	FName Bone;
	FVector Position = FVector::ZeroVector;
	float RadiusCm = 10.0f;
};

/** Bind-space outlets for the Water Golem's streams (fx-7 bindings.water_rims). */
struct FAcCreaturePilotWaterRim
{
	FName Bone = NAME_None;
	FVector Center = FVector::ZeroVector;
	float RadiusCm = 15.0f;
	float SloshHz = 1.0f;
};

/** Floating-joint binding presentation style (fx-7 bindings.style). */
enum class EAcCreatureBindingStyle : uint8
{
	Stone = 0,
	Magma = 1,
	Crystal = 2,
	Water = 3,
};

/** Floating-construct polish (fx-7 bindings): fractured-stone joints with recessed glow and dust (Stone),
 *  viscous flowing molten-magma bridges binding floating basalt pieces together (Magma), optical
 *  prismatic diffraction rays and ground-projected rainbow caustics (Crystal), or
 *  flowing water and spray carried by the rig (Water). */
struct FAcCreaturePilotBindings
{
	EAcCreatureBindingStyle Style = EAcCreatureBindingStyle::Stone;
	FLinearColor Colour = FLinearColor::White;
	float Strength = 0.0f;
	float WidthCm = 3.0f;
	int32 Strands = 3;
	FLinearColor DustColour = FLinearColor(0.35f, 0.32f, 0.28f, 1.0f);
	float DustRate = 0.0f;
	FLinearColor PebbleColour = FLinearColor(0.22f, 0.20f, 0.18f, 1.0f);
	int32 PebbleCount = 0;
	TArray<FAcCreaturePilotBindingLink> Links;
	TArray<FAcCreaturePilotDustPoint> DustPoints;
	TArray<FAcCreaturePilotWaterRim> WaterRims;
};

/**
 * Optional payload fx.json (mattekar-authored-creature-fx-1 to -7): presentation beyond the mesh and
 * its maps. fur_sway_cm is how far the region mask's cloth (fur) sways in full wind; drool lists the points
 * saliva drips from; fx-2 adds marking_glow, how brightly the variant's projected markings (palette-3 marks)
 * glow, at a fixed on-screen brightness so they stand out at night; fx-3 adds translucency, retail's surface
 * translucency (0 opaque): the body draws see-through at 1 - translucency, its front surface only
 * (M_CreaturePilotPbrTranslucent; the shadow Virindi's 0.4); fx-4 adds flares, stars of light riding a bone (the
 * Virindi's crystal pendant); fx-5 adds glow_pulse, a slow breath of the glow (emissive.png) where its alpha is below 1:
 * GlowPulsePeriod seconds per breath, dimming by GlowPulseDepth at its lowest (the Virindi's ornate chest eye);
 * fx-6 adds predator/biological surface response: surface_specular (dielectric specular + glossy chitin Fresnel),
 * emissive_tint_cloth (tint emissive.png by the live retail cloth accent colour), glow_wave_speed (upward traveling
 * circulatory pulse along the body), and wet_coat (glistening wet ichor film + downward scrolling trickle where wet.png
 * is painted); fx-7 adds bindings, living-construct joint filaments, orbiting rock chips and velocity-reactive falling
 * dust across floating boulder gaps (the Granite Golem and its variants). Without it the creature has none of them.
 */
struct FAcCreaturePilotFx
{
	static constexpr float MinGlowPulsePeriod = 1.0f;
	static constexpr float MaxGlowPulsePeriod = 60.0f;
	static constexpr int32 DroolStyleCount = 3;
	static constexpr int32 MaxDroolPoints = 8;
	static constexpr float MaxFurSwayCm = 10.0f;
	static constexpr float MaxMarkingGlow = 8.0f;
	static constexpr float MaxTranslucency = 0.95f;
	static constexpr int32 MaxFlares = 4;
	static constexpr float MinFlareSizeCm = 2.0f;
	static constexpr float MaxFlareSizeCm = 300.0f;
	static constexpr float MaxFlareStrength = 8.0f;
	static constexpr float MaxGlowWaveSpeed = 2.0f;
	static constexpr float MaxMagmaFlow = 2.0f;
	static constexpr float MaxCrystalOptical = 2.0f;
	static constexpr float MaxWaterOptical = 2.0f;
	static constexpr float MaxWetFlowSpeed = 2.0f;
	static constexpr float MaxWetDarkening = 0.6f;
	static constexpr int32 MaxBindingLinks = 16;
	static constexpr int32 MaxBindingDustPoints = 16;
	static constexpr int32 MaxBindingStrands = 4;
	static constexpr float MinBindingWidthCm = 0.5f;
	static constexpr float MaxBindingWidthCm = 20.0f;
	static constexpr float MaxBindingStrength = 8.0f;
	static constexpr float MaxBindingDustRate = 4.0f;
	static constexpr int32 MaxBindingPebblesPerLink = 16;
	static constexpr float MinDustRadiusCm = 1.0f;
	static constexpr float MaxDustRadiusCm = 80.0f;
	static constexpr int32 MaxWaterRims = 8;
	static constexpr float MinWaterRadiusCm = 1.0f;
	static constexpr float MaxWaterRadiusCm = 80.0f;
	static constexpr float MinWaterSloshHz = 0.3f;
	static constexpr float MaxWaterSloshHz = 3.0f;
	float FurSwayCm = 0.0f;
	float MarkingGlow = 0.0f;
	float Translucency = 0.0f;
	float GlowPulsePeriod = 0.0f;
	float GlowPulseDepth = 0.0f;
	float SurfaceSpecular = 0.0f;
	float GlowWaveSpeed = 0.0f;
	float MagmaFlow = 0.0f;
	float CrystalOptical = 0.0f;
	float WaterOptical = 0.0f;
	float WetStrength = 0.0f;
	float WetFlowSpeed = 0.0f;
	float WetDarkening = 0.0f;
	bool bEmissiveTintCloth = false;
	EAcCreatureDroolStyle DroolStyle = EAcCreatureDroolStyle::Saliva;
	TArray<FAcCreaturePilotDroolPoint> Drool;
	TArray<FAcCreaturePilotFlare> Flares;
	TOptional<FAcCreaturePilotBindings> Bindings;
};

/** BoneNames are the authored mesh's; every drool point and flare must name one of them. */
bool AcReadCreaturePilotFx(const FString& Json, TConstArrayView<FName> BoneNames, FAcCreaturePilotFx& OutFx, FString& OutError);
/** An absent file is valid and leaves OutFx unset; a malformed one is an error. */
bool AcLoadCreaturePilotFx(const FString& Directory, TConstArrayView<FName> BoneNames, TOptional<FAcCreaturePilotFx>& OutFx,
	FString& OutError);
