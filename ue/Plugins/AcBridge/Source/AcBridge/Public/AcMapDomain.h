#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"

#include "AcMapDomain.generated.h"

class UMattekarMapSubsystem;
class FAcBridgeReader;
class UAcBridgeInput;
class UAcDungeonMapService;
class UAcLegacyViewDomain;
class UAcUiWindowManager;
class UAcWorldStreamer;

/** Narrow bridge adapter for the bridge-independent ADR 0026 map subsystem. */
UCLASS()
class ACBRIDGE_API UAcMapDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	/**
	 * ADR 0046 P2: register this domain's window hooks with the window manager (Initialize
	 * calls it; public so a test can register them without a bridge).
	 */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

private:
	friend struct FAcUiModelTestAccess;
	friend class FAcOriginalViewNativePresentationTest;

	/** ADR 0058: report the player's enclosed cell to the dungeon map model, and give it the
	 *  landblock's cells when it asks to build an area. */
	void FeedDungeonMap(const FAcFrameContextV2& Ctx);
	/** Answers the dungeon map model's build request, if it has one, with a snapshot of the landblock's cells. */
	void ServeDungeonMapBuild(UAcDungeonMapService& DungeonMaps);
	/** A landmark's name and a portal's destination, from what the client already has (ADR 0058 section 6). */
	void DescribeLandmark(const FAcFrameContextV2& Ctx, uint32 Iid, struct FAcDungeonLandmarkSighting& OutLandmark) const;
	/** An object's name (the radar's, else the world tooltip's) and, for a portal, its destination once examined. */
	void DescribeObject(const FAcFrameContextV2& Ctx, uint32 Iid, bool bPortal, FString& OutName, FString& OutDestination) const;
	/** ADR 0026: the portals, lifestones and vendors the client shows outdoors and in town buildings, for the world map. */
	void FeedSeenPlaces(const FAcFrameContextV2& Ctx);
	/** Dev helper (#4917): whether the character may teleport from the Map (an admin, "+Name"), and the @tele it asked for. */
	void FeedTeleport(const FAcFrameContextV2& Ctx);
	/** #10120: the recalls the Map offers, and the one chosen there, sent as the player would type it. */
	void FeedRecall();
	/** #10340: Dereth's date and hour by the server's clock, once a second while the Map is open. */
	void FeedDerethTime(const FAcFrameContextV2& Ctx);

	UPROPERTY(Transient)
	TObjectPtr<UMattekarMapSubsystem> MapSubsystem;
	FAcBridgeReader* Reader = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeInput> Input;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView;
	/** Read for a landmark's name and a portal's destination (both tick before this domain). */
	UPROPERTY(Transient)
	TObjectPtr<class UAcInventoryDomain> Inventory = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UAcWorldTooltipDomain> WorldTooltip = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> WorldStreamer = nullptr;
	/** Sends the Map's teleport and recalls through the client's chat command path. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Bridge = nullptr;
	uint32 LastBridgeEpoch = 0;
	uint32 LastPlayerEpoch = 0;
	uint32 LastPlayerIid = 0;
	float PlayerPositionMissSeconds = 0.0f;
	/** When the seen places were last fed (FPlatformTime): twice a second is enough for things that stand still. */
	double LastSeenPlacesFeedSeconds = -1.0;
	static constexpr double SeenPlacesFeedSeconds = 0.5;
	/** When Dereth's date was last fed (FPlatformTime); negative while the Map is closed. */
	double LastDerethTimeFeedSeconds = -1.0;
	static constexpr double DerethTimeFeedSeconds = 1.0;
	/** The seen places were written when the character last left the world. */
	bool bSeenPlacesFlushedAtExit = false;
};
