#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

struct FImage;
class AActor;
class UAcEffectsDomain;
class UPrimitiveComponent;
class UWorld;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

/**
 * Review captures of a Remastered weapon element effect in the live world (docs/weapon-element-effects.md, ac_weapon_fx_shot):
 * a camera framed on the weapon's own blade (its element effect's axis and length), from a side of its wielder, held
 * for a whole burst so variants and frames compare like for like. A wielded weapon without a Remastered effect is
 * framed from its own mesh, so its retail look can be surveyed too (#3572).
 */
struct FAcWeaponFxShotOptions
{
	/** "player" (default) for the player's wielded weapon (the one with an effect, else the longest); or a 0x/decimal
	 *  item id; or a creature's id for its wielded weapon. */
	FString ObjectId = TEXT("player");
	/** Degrees around the wielder from its front (positive toward its right side): 90 from its right. */
	double Yaw = 90.0;
	/** Degrees above the weapon. */
	double Pitch = 10.0;
	/** 1 frames the whole blade with room for what rises off it; larger moves in on Focus. */
	double Zoom = 1.0;
	/** Where the camera aims along the blade: 0 its start (by the hand), 1 its far end. A weapon without an effect has
	 *  no blade to aim along, and is framed whole. */
	double Focus = 0.5;
	/** Each frame's edge in pixels. */
	int32 Size = 384;
	double FieldOfView = 30.0;
	/** Frame the wielder and the weapon's reach round it rather than the weapon alone: for a weapon in motion. */
	bool bFrameWielder = false;
};

/** Where the camera stands for a shot, fixed at the start of a burst. */
struct FAcWeaponFxView
{
	FVector Eye{FVector::ZeroVector};
	FRotator Rotation{FRotator::ZeroRotator};
	double FieldOfView = 30.0;
	/** The weapon framed. */
	uint32 WeaponId = 0;
	/** Who wields it; 0 for none. */
	uint32 WielderId = 0;
	/** The player wields it: only the player's motion can be driven. */
	bool bWieldedByPlayer = false;
	/** Whether it has a Remastered effect; without one it is framed from its mesh and every row shows retail. */
	bool bRemastered = false;
	/** The world heading (degrees, 0 = +X) that blows across the picture, left to right. */
	double AcrossHeading = 0.0;
	/** Whether the sky's clouds are drawn. They drift between runs, so a sheet meant to compare leaves them out. */
	bool bClouds = true;
};

/** Frame the shot: find the weapon (and its effect, when it has one) and place the camera. False with OutError when
 *  there is no wielded weapon. */
bool AcFrameWeaponFx(UWorld& World, const FAcWeaponFxShotOptions& Options, FAcWeaponFxView& OutView, FString& OutError);

/** A scene capture held for a whole burst: in the world, lit as the game is, with bloom (glow is the point). */
class FAcWeaponFxCamera final
{
public:
	FAcWeaponFxCamera() = default;
	FAcWeaponFxCamera(const FAcWeaponFxCamera&) = delete;
	FAcWeaponFxCamera& operator=(const FAcWeaponFxCamera&) = delete;
	~FAcWeaponFxCamera();

	bool Begin(UWorld& World, const FAcWeaponFxView& View, int32 Size, FString& OutError);
	/** One frame now, BGRA8 sRGB, Size square. */
	bool Capture(FImage& OutImage, FString& OutError);
	/** Remove the capture actor; idempotent. */
	void End();

private:
	TWeakObjectPtr<AActor> Actor;
	TWeakObjectPtr<USceneCaptureComponent2D> SceneCapture;
	TWeakObjectPtr<UTextureRenderTarget2D> Target;
	/** The effects domain whose particles face this camera while it lives (SetParticleViewOverride). */
	TWeakObjectPtr<UAcEffectsDomain> Effects;
	/** The weapon's and its wielder's components, whose textures the burst keeps at full resolution (#4323). */
	TArray<TWeakObjectPtr<UPrimitiveComponent>> Subject;
	int32 Size = 0;
	bool bPrimed = false;
};

/** Write a sheet under the screenshot directory's WeaponFx folder as <Stem>.png (Stem sanitized); empty on failure. */
FString AcSaveWeaponFxShot(const FImage& Image, const FString& Stem);
