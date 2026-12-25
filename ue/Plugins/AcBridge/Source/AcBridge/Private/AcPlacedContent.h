#pragma once

#include "AcDomain.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/ObjectPtr.h"
#include "AcPlacedContent.generated.h"

struct AcBridgeFrame;
class UAcSeasonDomain;
class UAcWinterFestiveDomain;
class UAcWorldStreamer;

/** The systems that stand authored rows on what the streamer built. */
enum class EAcPlacedSystem : uint8
{
	SeasonalDecorations,
	BuildingDetails,
	AuthoredProps,
	PrefabLights,
	RegionalScenery,
	Count
};

/**
 * What one system stands in one landblock against what it should (#9563). A row counts only where its host is there. One
 * kept back on purpose (another season, a Classic setting, a light the room does not need) is left out, not missing.
 */
struct FAcPlacedContentCount
{
	int32 Expected = 0;
	int32 Standing = 0;
	/** Why rows were kept back on purpose, and how many for each reason. */
	TMap<FString, int32> LeftOut;
	/** The first row that should stand and does not, and why. */
	FString FirstMissing;

	void AddStanding();
	/** Describe runs for the first missing row only. */
	void AddMissing(TFunctionRef<FString()> Describe);
	void AddLeftOut(const TCHAR* Reason);
	void Append(const FAcPlacedContentCount& Other);
	/** Rows should stand here and not one does. */
	bool IsNothingStanding() const { return Expected > 0 && Standing == 0; }
};

/** Every system's count, with the scheduled lamps, over one landblock or several. */
struct FAcPlacedContentCensus
{
	TStaticArray<FAcPlacedContentCount, static_cast<int32>(EAcPlacedSystem::Count)> Systems;
	int32 Lamps = 0;
	int32 LitLamps = 0;

	void Append(const FAcPlacedContentCensus& Other);
	static const TCHAR* SystemName(EAcPlacedSystem System);
	/** One line; Place names where and how it was counted. */
	FString ToJson(uint32 CentreBlock, int32 Radius, int32 Blocks, const FString& Season) const;
};

/**
 * Notices a system that finds nothing it can use (#9563): the packaged game once stood none of 3257 seasonal rows and
 * said nothing (#9531). Once the world has settled, each newly built landblock is counted, one a tick, and a system with
 * rows for the block and none standing is counted again later and then logged, once. Nothing is counted otherwise.
 * ac.World.Census counts the blocks near the player the same way and logs one JSON line.
 * Registered after everything it counts.
 */
UCLASS()
class UAcPlacedContentDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	/** Counts the blocks within Radius of the player over the next ticks, then logs AC_CENSUS and the JSON. */
	void RequestCensus(int32 Radius);

private:
	friend class FAcPlacedContentWarningTest;

	struct FWarningKey
	{
		uint32 Block = 0;
		EAcPlacedSystem System = EAcPlacedSystem::Count;
		uint8 Season = 0;
		bool operator==(const FWarningKey&) const = default;
		friend uint32 GetTypeHash(const FWarningKey& Key)
		{
			return HashCombineFast(Key.Block, static_cast<uint32>(Key.System) << 8 | Key.Season);
		}
	};
	struct FRunningCensus
	{
		uint32 Centre = 0;
		int32 Radius = 0;
		int32 Counted = 0;
		TArray<uint32> Blocks;
		FAcPlacedContentCensus Total;
	};

	FAcPlacedContentCensus CountBlock(uint32 Block, const FAcFrameContextV2& Ctx) const;
	void TickCensus(const FAcFrameContextV2& Ctx);
	void TickWatch(const FAcFrameContextV2& Ctx, float Dt);
	/** The systems with nothing standing in Block: the first time puts the block back for a second count, the second
	 *  logs each once. */
	void Judge(uint32 Block, uint8 SeasonValue, const FAcPlacedContentCensus& Census);
	void ForgetBlocks();

	UPROPERTY(Transient)
	TObjectPtr<UAcSeasonDomain> Season = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWinterFestiveDomain> Festive = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;

	TOptional<int32> RequestedRadius;
	TOptional<FRunningCensus> Running;

	/** Blocks counted since they were built, in the season below. */
	TSet<uint32> Counted;
	TArray<uint32> Waiting;
	/** Blocks where some system stood nothing at the first count. */
	TSet<uint32> Suspect;
	/** What was logged, for the session. */
	TSet<FWarningKey> Warned;
	uint8 WatchedSeason = 0;
	float SettledSeconds = 0.0f;
	float PollSeconds = 0.0f;
};
