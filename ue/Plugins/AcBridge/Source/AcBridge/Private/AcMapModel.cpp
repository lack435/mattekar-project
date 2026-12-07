#include "AcMapModel.h"

#include "AcMapInteraction.h"

void UAcMapModel::SetZoomLevel(int32 Value)
{
	const int32 Clamped = FMath::Clamp(Value,
		AcMapInteraction::MinimumZoomLevel, AcMapInteraction::MaximumZoomLevel);
	if (ZoomLevel != Clamped)
	{
		ZoomLevel = Clamped;
		OnChanged.Broadcast();
	}
}

void UAcMapModel::SetCenterNormalized(FVector2D Value)
{
	if (!FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y))
	{
		return;
	}
	Value.X = FMath::Clamp(Value.X, 0.0, 1.0);
	Value.Y = FMath::Clamp(Value.Y, 0.0, 1.0);
	if (!CenterNormalized.Equals(Value, UE_DOUBLE_SMALL_NUMBER))
	{
		CenterNormalized = Value;
		OnChanged.Broadcast();
	}
}

void UAcMapModel::SetFollowPlayer(bool bValue)
{
	if (bValue && !HasPlayerPosition())
	{
		return;
	}
	if (bFollowPlayer != bValue)
	{
		bFollowPlayer = bValue;
		if (bFollowPlayer)
		{
			CenterNormalized = PlayerPositionNormalized;
		}
		OnChanged.Broadcast();
	}
}

void UAcMapModel::RecenterOnPlayer()
{
	if (!HasPlayerPosition())
	{
		return;
	}
	SetFollowPlayer(true);
	SetCenterNormalized(PlayerPositionNormalized);
}

void UAcMapModel::SetCursorCoordinates(bool bValid, double EastWest,
	double NorthSouth)
{
	if (!FMath::IsFinite(EastWest) || !FMath::IsFinite(NorthSouth))
	{
		bValid = false;
	}
	if (!bValid)
	{
		EastWest = 0.0;
		NorthSouth = 0.0;
	}
	if (bHasCursorCoordinates != bValid ||
		!FMath::IsNearlyEqual(CursorCoordinateEastWest, EastWest) ||
		!FMath::IsNearlyEqual(CursorCoordinateNorthSouth, NorthSouth))
	{
		bHasCursorCoordinates = bValid;
		CursorCoordinateEastWest = EastWest;
		CursorCoordinateNorthSouth = NorthSouth;
		OnChanged.Broadcast();
	}
}

void UAcMapModel::SetAvailability(EMattekarMapAvailability Value,
	const FText& Message, int32 InFormat, int32 InLandblockCount)
{
	Availability = Value;
	Diagnostic = Message;
	MapFormat = InFormat;
	LandblockCount = InLandblockCount;
	if (Availability != EMattekarMapAvailability::Ready)
	{
		bHasCursorCoordinates = false;
		CursorCoordinateEastWest = 0.0;
		CursorCoordinateNorthSouth = 0.0;
	}
	OnChanged.Broadcast();
}

void UAcMapModel::SetPlayerPosition(bool bValid, FVector2D Value,
	double EastWest, double NorthSouth, bool bCoordinateQueryValid,
	uint32 InPlayerIdentity, bool bHeadingValid, float InHeadingDegrees)
{
	if (!FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y) ||
		!FMath::IsFinite(EastWest) || !FMath::IsFinite(NorthSouth))
	{
		bValid = false;
		Value = FVector2D::ZeroVector;
	}
	if (!bValid)
	{
		SetPlayerPositionUnavailable();
		return;
	}
	if (!FMath::IsFinite(InHeadingDegrees))
	{
		bHeadingValid = false;
		InHeadingDegrees = 0.0f;
	}
	if (bHeadingValid)
	{
		InHeadingDegrees = FMath::Fmod(InHeadingDegrees, 360.0f);
		if (InHeadingDegrees < 0.0f) InHeadingDegrees += 360.0f;
	}
	Value.X = FMath::Clamp(Value.X, 0.0, 1.0);
	Value.Y = FMath::Clamp(Value.Y, 0.0, 1.0);
	const bool bChanged = PlayerPositionState != EMattekarMapPlayerPositionState::Available ||
		bPlayerPositionApproximate ||
		!PlayerPositionNormalized.Equals(Value, UE_DOUBLE_SMALL_NUMBER) ||
		bPlayerCoordinateQueryValid != bCoordinateQueryValid ||
		bHasPlayerHeading != bHeadingValid ||
		!FMath::IsNearlyEqual(PlayerHeadingDegrees, InHeadingDegrees) ||
		!FMath::IsNearlyEqual(PlayerCoordinateEastWest, EastWest) ||
		!FMath::IsNearlyEqual(PlayerCoordinateNorthSouth, NorthSouth) ||
		PlayerIdentity != InPlayerIdentity;
	if (bChanged)
	{
		PlayerPositionState = EMattekarMapPlayerPositionState::Available;
		bPlayerPositionApproximate = false;
		PlayerPositionNormalized = Value;
		bPlayerCoordinateQueryValid = bCoordinateQueryValid;
		bHasPlayerHeading = bHeadingValid;
		PlayerHeadingDegrees = InHeadingDegrees;
		PlayerCoordinateEastWest = EastWest;
		PlayerCoordinateNorthSouth = NorthSouth;
		PlayerIdentity = InPlayerIdentity;
		if (bValid && bFollowPlayer)
		{
			CenterNormalized = Value;
		}
		OnChanged.Broadcast();
	}
}

void UAcMapModel::SetPlayerPositionUnavailable(EMattekarMapPlayerPositionState State)
{
	if (State == EMattekarMapPlayerPositionState::Available)
	{
		State = EMattekarMapPlayerPositionState::Unavailable;
	}
	const bool bChanged = PlayerPositionState != State || bPlayerPositionApproximate ||
		!PlayerPositionNormalized.Equals(FVector2D::ZeroVector, UE_DOUBLE_SMALL_NUMBER) ||
		bPlayerCoordinateQueryValid || bHasPlayerHeading ||
		!FMath::IsNearlyZero(PlayerHeadingDegrees) ||
		!FMath::IsNearlyZero(PlayerCoordinateEastWest) ||
		!FMath::IsNearlyZero(PlayerCoordinateNorthSouth) || PlayerIdentity != 0u;
	if (!bChanged)
	{
		return;
	}
	PlayerPositionState = State;
	bPlayerPositionApproximate = false;
	PlayerPositionNormalized = FVector2D::ZeroVector;
	bPlayerCoordinateQueryValid = false;
	bHasPlayerHeading = false;
	PlayerHeadingDegrees = 0.0f;
	PlayerCoordinateEastWest = 0.0;
	PlayerCoordinateNorthSouth = 0.0;
	PlayerIdentity = 0u;
	OnChanged.Broadcast();
}

void UAcMapModel::RetainPlayerPositionApproximate(bool bHeadingValid, float InHeadingDegrees)
{
	// Keep the last authoritative position visible -- follow/recenter stay usable -- but flag it
	// approximate so the surface dims the marker. Only meaningful while a position is shown; a
	// teleport straight into a building with no prior position falls through to unavailable.
	// Facing still tracks live: the radar heading stays valid indoors, so the dimmed marker turns
	// with the player even though its position is frozen at the doorway.
	if (PlayerPositionState != EMattekarMapPlayerPositionState::Available)
	{
		return;
	}
	if (!FMath::IsFinite(InHeadingDegrees))
	{
		bHeadingValid = false;
		InHeadingDegrees = 0.0f;
	}
	if (bHeadingValid)
	{
		InHeadingDegrees = FMath::Fmod(InHeadingDegrees, 360.0f);
		if (InHeadingDegrees < 0.0f) InHeadingDegrees += 360.0f;
	}
	const bool bChanged = !bPlayerPositionApproximate || bHasPlayerHeading != bHeadingValid ||
		!FMath::IsNearlyEqual(PlayerHeadingDegrees, InHeadingDegrees);
	if (!bChanged)
	{
		return;
	}
	bPlayerPositionApproximate = true;
	bHasPlayerHeading = bHeadingValid;
	PlayerHeadingDegrees = InHeadingDegrees;
	OnChanged.Broadcast();
}
