#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcCompassLand.h"
#include "AcCompassNavigation.h"
#include "AcCompassView.h"
#include "Templates/SubclassOf.h"
#include "AcRadarDomain.generated.h"

class UAcBridgeInput;
class UAcBridgeSubsystem;
class UAcRadarWidget;

/** Lifecycle domain for the soft-class-resolved modern radar panel (ADR 0013 R2). */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcRadarDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	bool IsRadarPresent() const { return RadarWidget != nullptr; }
	bool IsRadarVisible() const;
	/** Original View's retail radar shows (its move handle is where the native radar leaves a corner free). */
	bool IsRetailRadarShown() const;
	FString GetResolvedRadarClassPath() const;

	/** #8743: the one destination the Compass (and later Find Target and the Remote Arrow) share; saved per character. */
	const AcCompassNavigation::FDestination& GetDestination() const { return Destination; }
	/** The way to it from where the character stands, as of this frame. */
	const AcCompassNavigation::FGuidance& GetGuidance() const { return Guidance; }
	/** Where the character stands, from the authoritative pose (precise map coordinates outdoors). */
	const AcCompassNavigation::FPlayerPlace& GetPlayerPlace() const { return PlayerPlace; }
	/** #8743: the Radar's Remote Arrow option is on (false while the radar is not built). */
	bool IsRemoteArrowOn() const;
	void SetDestination(const AcCompassNavigation::FDestination& InDestination);
	void ClearDestination() { SetDestination(AcCompassNavigation::FDestination()); }

	/** #8743: what the Compass disc draws this frame (its zoom and rotation applied to the model's radar). */
	const AcCompassView::FView& GetCompassView() const { return CompassView; }
	/** The map's width across in meters, or 0 for the game's own range (no zoom set yet). */
	double GetCompassZoom() const { return ZoomMeters; }
	/** The wheel over the map: Notches up zoom in; saved per character. */
	void StepCompassZoom(int32 Notches);
	/** The ring's size across the player set (layout units), or 0 for the theme's own. */
	float GetCompassRing() const { return RingDiameter; }
	/** A drag on the ring's band sizes it; bSave on the drag's end keeps it per character. */
	void SetCompassRing(float Diameter, bool bSave);
	/** A drag given up (Edit HUD cancelled under it): the ring goes back to its saved size, nothing recorded. */
	void DiscardCompassRing();
	/**
	 * #8743 Find Target: the targets the Compass marks with a red x (nearest first, at most 16) and the meters the
	 * native session must report contacts out to for the watch (0 while it watches nothing).
	 */
	void SetFindTargetMarks(TArray<int64>&& Iids, float WatchRangeMeters);
	/** #8743: the land map under an ACUI Compass this frame (compass.md "Map"); bShow false for none. */
	const AcCompassLand::FLandView& GetCompassLand() const { return CompassLand; }

private:
	friend struct FAcRemoteArrowTestAccess;

	void TickNavigation(const FAcFrameContextV2& Ctx);
	/** Read the character's saved destination and zoom when its layout profile (re)activates. */
	void SyncSavedCompass();
	/** Rebuild CompassView from the model and hand a zoomed-out radius to the native session. */
	void UpdateCompassView();
	/** Bring the land map's terrain layers up to date round the character (an ACUI Compass outdoors only). */
	void UpdateCompassLand();

	void EnsureRadar();
	void TeardownRadar();
	TSubclassOf<UAcRadarWidget> ResolveRadarClass();

	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	// Native is the shipped radar layout so its coordinate label is guaranteed to sit below the
	// paint surface. Projects may still configure a derived class through the soft-class seam.
	TSoftClassPtr<UAcRadarWidget> RadarWidgetClass;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	/** Where the Toggle Remote Arrow key (ui.remote_arrow_toggle) is read. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeInput> Input = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcRadarWidget> RadarWidget;

	UPROPERTY(Transient)
	TSubclassOf<UAcRadarWidget> ResolvedRadarClass;

	bool bRadarClassResolved = false;

	AcCompassNavigation::FDestination Destination;
	AcCompassNavigation::FGuidance Guidance;
	AcCompassNavigation::FPlayerPlace PlayerPlace;
	/** The character's facing, clockwise degrees from north, as the radar last read it. */
	float HeadingDegrees = 0.0f;
	/** The layout profile generation the destination was read for (a character change reads it again). */
	int32 DestinationLayoutGeneration = INDEX_NONE;
	double ZoomMeters = 0.0;
	float RingDiameter = 0.0f;
	TArray<int64> TargetMarkIids;
	float WatchRangeMeters = 0.0f;
	AcCompassView::FView CompassView;
	AcCompassLand::FTerrainCache CompassTerrain;
	AcCompassLand::FLandView CompassLand;
};
