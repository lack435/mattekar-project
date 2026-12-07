#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"

struct FImage;
class UWorld;

/**
 * The spell studio (ac_spell_studio; docs/spell-effects.md), on a ground far above the map, simulated in fixed steps,
 * a row of frames per level:
 * - a spell projectile look (FAcSpellProjectileTable) flown across it and struck at the far end (on a stand-in body
 *   there, when asked), photographed side-on, from behind the caster or from behind the one struck;
 * - a spell aura look (FAcSpellAuraTable) played on a grey stand-in body, photographed from the front.
 * Lit by the world's own sun and sky (the client's hour, when one is connected: the check sheet sets it), with the
 * clouds left out of the picture so two sheets compare. Needs a PIE or -game world, not the client: a look is judged
 * before any cast.
 */
namespace AcSpellStudio
{
	/** Where a projectile is seen from. */
	enum class EView : uint8
	{
		/** Side-on, the flight crossing left to right. */
		Side,
		/** Over the caster's shoulder, down the flight: the caster's own view of their bolt. */
		Behind,
		/** From behind the one struck, the bolt coming at the camera: a creature's bolt striking the player. */
		Toward,
	};

	/** The stage's ground. */
	enum class EGround : uint8
	{
		/** The engine's pale grey. */
		Pale,
		/** A dark, grass-like green: what smoke and dark flame are seen against in most of the world. */
		Grass,
	};

	bool ParseView(const FString& Text, EView& OutView);
	bool ParseGround(const FString& Text, EGround& OutGround);

	struct FOptions
	{
		/** A look the spell projectile or spell aura table names. */
		FString Look;
		/** A row per level (0..1); empty for one row at 0. */
		TArray<float> Levels;
		/** How far the projectile flies before it strikes (cm). */
		double DistanceCm = 1500.0;
		double SpeedCmPerSecond = 1500.0;
		/** How long the frames run past the strike (seconds). */
		double ImpactSeconds = 1.2;
		/** Frames per row, spread evenly from launch to the end of the impact. */
		int32 Frames = 8;
		/** Each frame's edge in pixels. */
		int32 Size = 384;
		/** A projectile's view: Yaw and Pitch turn the camera from it. An aura is always seen from the front. */
		EView View = EView::Side;
		/** Degrees the camera turns about what it looks at (from side-on: positive toward the strike). */
		double Yaw = 0.0;
		/** Degrees above the flight. */
		double Pitch = 8.0;
		/** 1 frames the whole flight (side-on) or stands a chase camera's length off (behind, toward); larger moves in
		 *  on Focus. */
		double Zoom = 1.0;
		/** Where the camera aims along the flight: 0 the launch, 1 the strike. */
		double Focus = 0.5;
		/** An aura's colour, "#RRGGBB"; empty for the tint of its look's first script. */
		FString Tint;
		/** How long an aura's frames run from its start (seconds). */
		double AuraSeconds = 2.4;
		EGround Ground = EGround::Pale;
		/** A projectile strikes the aura's stand-in body (180 cm tall, 45 cm round), its near side at the strike. */
		bool bBody = false;
	};

	/** Where a projectile sheet's camera stands and what it looks at, relative to the middle of the flight (+X the
	 *  flight's direction, +Z up). */
	struct FCamera
	{
		FVector Eye{FVector::ZeroVector};
		FVector Target{FVector::ZeroVector};
	};

	FCamera GetProjectileCamera(const FOptions& Options);

	/** True when Look is one the spell aura table names. */
	bool IsAuraLook(const FString& Look);

	/** The looks the shipped tables name, projectiles first. */
	TArray<FString> GetLookNames();

	/** False with OutError when an option is out of range or the look is unknown. */
	bool Validate(const FOptions& Options, FString& OutError);

	/** Seconds from launch (or an aura's start) of frame Index (from 0): the frames run evenly to the end of the impact
	 *  (or AuraSeconds). */
	double GetFrameSeconds(const FOptions& Options, int32 Index);

	/** Seconds actually simulated when frame Index is taken: the first fixed step at or past its time, so a frame at
	 *  or after the strike always shows it. */
	double GetSimulatedSeconds(const FOptions& Options, int32 Index);

	/** Render the contact sheet (a row per level). False with OutError when a system is missing or not ready. */
	bool Render(UWorld& World, const FOptions& Options, FImage& OutSheet, FString& OutError);

	/** Write a sheet under the screenshot directory's SpellFx folder as <Stem>.png (Stem sanitized); empty on failure. */
	FString Save(const FImage& Image, const FString& Stem);

	FString DefaultStem(const FOptions& Options);
}
