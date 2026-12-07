#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "AcMapModel.generated.h"

UENUM(BlueprintType)
enum class EMattekarMapPlayerPositionState : uint8
{
	Available,
	EnclosedInterior,
	Unavailable,
};

UENUM(BlueprintType)
enum class EMattekarMapAvailability : uint8
{
	Unavailable,
	Loading,
	Ready,
	Invalid,
	Unsupported,
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMattekarMapModelChanged);

/** Blueprint-safe read model for the bridge-independent ADR 0026 map runtime. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcMapModel final : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	EMattekarMapAvailability GetAvailability() const { return Availability; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool IsReady() const { return Availability == EMattekarMapAvailability::Ready; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	FText GetDiagnostic() const { return Diagnostic; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	int32 GetMapFormat() const { return MapFormat; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	int32 GetLandblockCount() const { return LandblockCount; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	int32 GetZoomLevel() const { return ZoomLevel; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	FVector2D GetCenterNormalized() const { return CenterNormalized; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool HasPlayerPosition() const
	{
		return PlayerPositionState == EMattekarMapPlayerPositionState::Available;
	}
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	EMattekarMapPlayerPositionState GetPlayerPositionState() const { return PlayerPositionState; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool IsPlayerInsideEnclosedInterior() const
	{
		return PlayerPositionState == EMattekarMapPlayerPositionState::EnclosedInterior;
	}
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	FVector2D GetPlayerPositionNormalized() const { return PlayerPositionNormalized; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool IsPlayerCoordinateQueryValid() const { return bPlayerCoordinateQueryValid; }
	// True when the shown position is the retained last-authoritative one (ADR 0026 section 4:
	// a SeenOutside surface building keeps the doorway position instead of hiding the marker).
	// The position stays Available so follow/recenter work; the surface dims the marker.
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool IsPlayerPositionApproximate() const { return bPlayerPositionApproximate; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool HasPlayerHeading() const { return bHasPlayerHeading; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	float GetPlayerHeadingDegrees() const { return PlayerHeadingDegrees; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	double GetPlayerCoordinateEastWest() const { return PlayerCoordinateEastWest; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	double GetPlayerCoordinateNorthSouth() const { return PlayerCoordinateNorthSouth; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool HasCursorCoordinates() const { return bHasCursorCoordinates; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	double GetCursorCoordinateEastWest() const { return CursorCoordinateEastWest; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	double GetCursorCoordinateNorthSouth() const { return CursorCoordinateNorthSouth; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	bool IsFollowingPlayer() const { return bFollowPlayer; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	int64 GetPlayerIdentity() const { return PlayerIdentity; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Map")
	void SetZoomLevel(int32 Value);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Map")
	void SetCenterNormalized(FVector2D Value);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Map")
	void SetFollowPlayer(bool bValue);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Map")
	void RecenterOnPlayer();
	void SetCursorCoordinates(bool bValid, double EastWest = 0.0,
		double NorthSouth = 0.0);

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Map")
	FMattekarMapModelChanged OnChanged;

private:
	friend class UMattekarMapSubsystem;
	friend class UAcMapDomain;
	friend struct FAcUiModelTestAccess;
#if WITH_EDITOR
	friend class UAcMapWindow;
#endif

	void SetAvailability(EMattekarMapAvailability Value, const FText& Message,
		int32 InFormat = 0, int32 InLandblockCount = 0);
	void SetPlayerPosition(bool bValid, FVector2D Value = FVector2D::ZeroVector,
		double EastWest = 0.0, double NorthSouth = 0.0,
		bool bCoordinateQueryValid = false, uint32 InPlayerIdentity = 0,
		bool bHeadingValid = false, float InHeadingDegrees = 0.0f);
	void SetPlayerPositionUnavailable(EMattekarMapPlayerPositionState State =
		EMattekarMapPlayerPositionState::Unavailable);
	// Retain the current authoritative position but flag it approximate (dimmed marker), while
	// still tracking live facing (the radar heading stays valid indoors). No-op unless a position
	// is currently shown.
	void RetainPlayerPositionApproximate(bool bHeadingValid, float InHeadingDegrees);

	UPROPERTY(Transient)
	EMattekarMapAvailability Availability = EMattekarMapAvailability::Unavailable;
	UPROPERTY(Transient)
	FText Diagnostic;
	UPROPERTY(Transient)
	int32 MapFormat = 0;
	UPROPERTY(Transient)
	int32 LandblockCount = 0;
	UPROPERTY(Transient)
	// Level 0 at 256 display pixels per 192 m landblock shows roughly 300 m
	// around the player in the map's normal 800 px-wide viewport.
	int32 ZoomLevel = 0;
	UPROPERTY(Transient)
	FVector2D CenterNormalized = FVector2D(0.5, 0.5);
	UPROPERTY(Transient)
	EMattekarMapPlayerPositionState PlayerPositionState =
		EMattekarMapPlayerPositionState::Unavailable;
	UPROPERTY(Transient)
	FVector2D PlayerPositionNormalized = FVector2D::ZeroVector;
	UPROPERTY(Transient)
	bool bPlayerPositionApproximate = false;
	UPROPERTY(Transient)
	bool bPlayerCoordinateQueryValid = false;
	UPROPERTY(Transient)
	bool bHasPlayerHeading = false;
	UPROPERTY(Transient)
	float PlayerHeadingDegrees = 0.0f;
	UPROPERTY(Transient)
	double PlayerCoordinateEastWest = 0.0;
	UPROPERTY(Transient)
	double PlayerCoordinateNorthSouth = 0.0;
	UPROPERTY(Transient)
	bool bHasCursorCoordinates = false;
	UPROPERTY(Transient)
	double CursorCoordinateEastWest = 0.0;
	UPROPERTY(Transient)
	double CursorCoordinateNorthSouth = 0.0;
	UPROPERTY(Transient)
	bool bFollowPlayer = true;
	UPROPERTY(Transient)
	uint32 PlayerIdentity = 0;
};
