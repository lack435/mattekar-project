#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include <cmath>
#include "AcWindField.ush"

class UMaterialParameterCollectionInstance;

/**
 * The wakes passing spell projectiles leave in the wind (#4951; AcWindField.ush "Spell wakes"), as MPC_AcWeather carries
 * them: UAcSpellWakeDomain writes them, the plant and air shaders read them (MF_AcWindWake), and the CPU readers of the
 * wind (the weapon effects, the hanging fixtures) sample them here, so nothing reads a different wake than the grass.
 */
namespace AcWindWake
{
	/** The wakes MPC_AcWeather carries at once (WindWake0.., WindWakeEnd0.., WindWakeShape0..). Mirrored by
	 *  ue/Tools/wind_wake_material.py's WAKE_SLOTS. */
	inline constexpr int32 MaxSlots = 8;
	/** The air's speed at a full-strength wake's peak, cm/s: a strong front's (AcWindGust's steady plus gust). */
	inline constexpr float AirCmPerSecond = 500.0f;

	/** One straight stretch of a flight. */
	struct FSlot
	{
		/** World cm (rebased, as the shaders see them). */
		FVector Start{FVector::ZeroVector};
		FVector End{FVector::ZeroVector};
		/** Seconds since the projectile passed each end. */
		float StartAge = 0.0f;
		float EndAge = 0.0f;
		/** About a strong front's push at the path; 0 is an empty slot. */
		float Strength = 0.0f;
		float ReachCm = 0.0f;
		/** 0 pushes along the flight, 1 straight out from the path. */
		float Spread = 0.0f;
	};

	/** What MPC_AcWeather carries: the slots in use, and one circle (world XY, cm) around every spot they reach. */
	struct FState
	{
		TArray<FSlot, TInlineAllocator<MaxSlots>> Slots;
		FVector2D BoundsCenter{FVector2D::ZeroVector};
		float BoundsRadius = 0.0f;
	};

	/** The circle around every spot Slots reach (radius 0 with none). */
	void UpdateBounds(FState& State);

	/** Read the wakes from MPC_AcWeather; empty when it carries none. */
	void Read(const UMaterialParameterCollectionInstance& Weather, FState& OutState);
	/** Write them into MPC_AcWeather; the slots past State's are cleared. */
	void Write(UMaterialParameterCollectionInstance& Weather, const FState& State);

	/** The wakes' push at Spot (world cm), XY: Hz above 0 is a plant spring's lean, 0 the air's force. */
	inline FVector2D Push(const FState& State, const FVector& Spot, float Hz)
	{
		FVector2D Total{FVector2D::ZeroVector};
		if (State.BoundsRadius <= 0.0f || Spot.ContainsNaN() ||
			FVector2D::DistSquared(FVector2D(Spot.X, Spot.Y), State.BoundsCenter) >=
				static_cast<double>(State.BoundsRadius) * State.BoundsRadius)
		{
			return Total;
		}
		for (const FSlot& Slot : State.Slots)
		{
			float X = 0.0f;
			float Y = 0.0f;
			AcWindWakePush(static_cast<float>(Spot.X), static_cast<float>(Spot.Y), static_cast<float>(Spot.Z),
				static_cast<float>(Slot.Start.X), static_cast<float>(Slot.Start.Y), static_cast<float>(Slot.Start.Z), Slot.StartAge,
				static_cast<float>(Slot.End.X), static_cast<float>(Slot.End.Y), static_cast<float>(Slot.End.Z), Slot.EndAge,
				Slot.Strength, Slot.ReachCm, Slot.Spread, Hz, X, Y);
			Total += FVector2D(X, Y);
		}
		return Total;
	}

	/** The air the wakes move at Spot (world cm), cm/s and horizontal: added to the weather's (AcWindGust::AirVelocity). */
	inline FVector AirVelocity(const FState& State, const FVector& Spot)
	{
		const FVector2D Force = Push(State, Spot, 0.0f);
		return FVector(Force.X * AirCmPerSecond, Force.Y * AirCmPerSecond, 0.0);
	}
}
