#include "AcPlacedContent.h"

#include "AcAuthoredPropComponent.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcExteriorLightSchedule.h"
#include "AcPrefabLightService.h"
#include "AcPresentationFrame.h"
#include "AcRegionalScenery.h"
#include "AcSeasonDomain.h"
#include "AcWinterFestiveDomain.h"
#include "AcWorldSet.h"
#include "AcWorldStreamer.h"
#include "Components/LightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"

/** Props and lights load their art after the streamer settles, so the first count waits this long. */
static constexpr float AcPlacedContentSettleSeconds = 10.0f;
static constexpr float AcPlacedContentPollSeconds = 1.0f;
static constexpr int32 AcPlacedContentDefaultRadius = 1;

void FAcPlacedContentCount::AddStanding()
{
	++Expected;
	++Standing;
}

void FAcPlacedContentCount::AddMissing(TFunctionRef<FString()> Describe)
{
	++Expected;
	if (FirstMissing.IsEmpty())
	{
		FirstMissing = Describe();
	}
}

void FAcPlacedContentCount::AddLeftOut(const TCHAR* Reason)
{
	++LeftOut.FindOrAdd(Reason);
}

void FAcPlacedContentCount::Append(const FAcPlacedContentCount& Other)
{
	Expected += Other.Expected;
	Standing += Other.Standing;
	for (const TPair<FString, int32>& Reason : Other.LeftOut)
	{
		LeftOut.FindOrAdd(Reason.Key) += Reason.Value;
	}
	if (FirstMissing.IsEmpty())
	{
		FirstMissing = Other.FirstMissing;
	}
}

void FAcPlacedContentCensus::Append(const FAcPlacedContentCensus& Other)
{
	for (int32 Index = 0; Index < Systems.Num(); ++Index)
	{
		Systems[Index].Append(Other.Systems[Index]);
	}
	Lamps += Other.Lamps;
	LitLamps += Other.LitLamps;
}

const TCHAR* FAcPlacedContentCensus::SystemName(EAcPlacedSystem System)
{
	switch (System)
	{
	case EAcPlacedSystem::SeasonalDecorations: return TEXT("seasonal_decorations");
	case EAcPlacedSystem::BuildingDetails: return TEXT("building_details");
	case EAcPlacedSystem::AuthoredProps: return TEXT("authored_props");
	case EAcPlacedSystem::PrefabLights: return TEXT("prefab_lights");
	case EAcPlacedSystem::RegionalScenery: return TEXT("regional_scenery");
	default: return TEXT("unknown");
	}
}

FString FAcPlacedContentCensus::ToJson(uint32 CentreBlock, int32 Radius, int32 Blocks, const FString& Season) const
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Json =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	Json->WriteObjectStart();
	Json->WriteValue(TEXT("landblock"), FString::Printf(TEXT("0x%04X"), CentreBlock));
	Json->WriteValue(TEXT("radius"), Radius);
	Json->WriteValue(TEXT("blocks"), Blocks);
	Json->WriteValue(TEXT("season"), Season);
	Json->WriteObjectStart(TEXT("systems"));
	for (int32 Index = 0; Index < Systems.Num(); ++Index)
	{
		const FAcPlacedContentCount& Count = Systems[Index];
		Json->WriteObjectStart(SystemName(static_cast<EAcPlacedSystem>(Index)));
		Json->WriteValue(TEXT("expected"), Count.Expected);
		Json->WriteValue(TEXT("standing"), Count.Standing);
		Json->WriteObjectStart(TEXT("left_out"));
		for (const TPair<FString, int32>& Reason : Count.LeftOut)
		{
			Json->WriteValue(Reason.Key, Reason.Value);
		}
		Json->WriteObjectEnd();
		if (!Count.FirstMissing.IsEmpty())
		{
			Json->WriteValue(TEXT("first_missing"), Count.FirstMissing);
		}
		Json->WriteObjectEnd();
	}
	Json->WriteObjectEnd();
	Json->WriteObjectStart(TEXT("lamps"));
	Json->WriteValue(TEXT("standing"), Lamps);
	Json->WriteValue(TEXT("lit"), LitLamps);
	Json->WriteObjectEnd();
	Json->WriteObjectEnd();
	Json->Close();
	return Text;
}

void UAcPlacedContentDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Season = Owner.GetDomain<UAcSeasonDomain>();
	Festive = Owner.GetDomain<UAcWinterFestiveDomain>();
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
}

void UAcPlacedContentDomain::Deinitialize()
{
	OnBridgeLost();
	Season = nullptr;
	Festive = nullptr;
	Streamer = nullptr;
}

void UAcPlacedContentDomain::OnBridgeLost()
{
	ForgetBlocks();
	RequestedRadius.Reset();
	Running.Reset();
}

void UAcPlacedContentDomain::ForgetBlocks()
{
	Counted.Reset();
	Waiting.Reset();
	Suspect.Reset();
	SettledSeconds = 0.0f;
}

void UAcPlacedContentDomain::RequestCensus(int32 Radius)
{
	RequestedRadius = FMath::Clamp(Radius, 0, 8);
}

void UAcPlacedContentDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Ctx.bInWorld || !Streamer || !Ctx.World)
	{
		return;
	}
	if (RequestedRadius || Running)
	{
		TickCensus(Ctx);
		return;
	}
	TickWatch(Ctx, Dt);
}

FAcPlacedContentCensus UAcPlacedContentDomain::CountBlock(uint32 Block, const FAcFrameContextV2& Ctx) const
{
	FAcPlacedContentCensus Census;
	const auto System = [&Census](EAcPlacedSystem Which) -> FAcPlacedContentCount&
	{
		return Census.Systems[static_cast<int32>(Which)];
	};
	if (Festive)
	{
		Festive->CountPlaced(Block, Ctx.Frame, System(EAcPlacedSystem::SeasonalDecorations));
	}
	Streamer->CountBuildingDetails(Block, System(EAcPlacedSystem::BuildingDetails));
	if (const UAcPrefabLightService* Lights = Streamer->GetPrefabLightService())
	{
		Lights->CountPlaced(Block, System(EAcPlacedSystem::PrefabLights));
	}
	if (const UAcRegionalScenerySubsystem* Regional = Ctx.World->GetSubsystem<UAcRegionalScenerySubsystem>())
	{
		Regional->CountPlaced(Block, System(EAcPlacedSystem::RegionalScenery));
	}
	TArray<AActor*> Actors;
	Streamer->GetPlacedActors(Block, Actors);
	for (const AActor* Actor : Actors)
	{
		TInlineComponentArray<UActorComponent*> Components(Actor);
		for (const UActorComponent* Component : Components)
		{
			if (const UAcAuthoredPropComponent* Prop = Cast<UAcAuthoredPropComponent>(Component))
			{
				Prop->CountPlaced(System(EAcPlacedSystem::AuthoredProps));
			}
			else if (const ULightComponent* Light = Cast<ULightComponent>(Component);
				Light && Light->ComponentHasTag(AcExteriorLightSchedule::LightTag))
			{
				++Census.Lamps;
				Census.LitLamps += Light->IsVisible() && Light->Intensity > 0.0f ? 1 : 0;
			}
		}
	}
	return Census;
}

void UAcPlacedContentDomain::TickCensus(const FAcFrameContextV2& Ctx)
{
	if (RequestedRadius)
	{
		FRunningCensus& Census = Running.Emplace();
		Census.Centre = Ctx.WorldPresentation().PlayerLandblock;
		Census.Radius = *RequestedRadius;
		RequestedRadius.Reset();
		TSet<uint32> Built;
		Streamer->GetPlacedBlocks(Built);
		for (const uint32 Block : Built)
		{
			const int32 East = static_cast<int32>(Block >> 8) - static_cast<int32>(Census.Centre >> 8);
			const int32 North = static_cast<int32>(Block & 0xFFu) - static_cast<int32>(Census.Centre & 0xFFu);
			if (FMath::Max(FMath::Abs(East), FMath::Abs(North)) <= Census.Radius)
			{
				Census.Blocks.Add(Block);
			}
		}
		Census.Blocks.Sort();
	}
	FRunningCensus& Census = *Running;
	if (Census.Blocks.IsValidIndex(Census.Counted))
	{
		Census.Total.Append(CountBlock(Census.Blocks[Census.Counted++], Ctx));
	}
	if (Census.Counted >= Census.Blocks.Num())
	{
		UE_LOG(LogAcBridge, Display, TEXT("AC_CENSUS %s"), *Census.Total.ToJson(Census.Centre, Census.Radius,
			Census.Blocks.Num(), Season ? AcSeason::LexToString(Season->GetEffectiveSeason()) : TEXT("Default")));
		Running.Reset();
	}
}

void UAcPlacedContentDomain::TickWatch(const FAcFrameContextV2& Ctx, float Dt)
{
	const uint8 Now = Season ? static_cast<uint8>(Season->GetEffectiveSeason()) : 0;
	if (Now != WatchedSeason)
	{
		ForgetBlocks();
		WatchedSeason = Now;
	}
	if (!Waiting.IsEmpty())
	{
		const uint32 Block = Waiting.Pop(EAllowShrinking::No);
		Counted.Add(Block);
		Judge(Block, WatchedSeason, CountBlock(Block, Ctx));
		return;
	}
	PollSeconds += Dt;
	if (PollSeconds < AcPlacedContentPollSeconds)
	{
		return;
	}
	const float Elapsed = PollSeconds;
	PollSeconds = 0.0f;
	// The rows are fitted to the retail world: a server's own buildings may lack the part a row names.
	if (!AcWorldSet::IsRetailWorld())
	{
		return;
	}
	if (!Streamer->IsStreamingSettled() || Streamer->FindUnsettledDressing())
	{
		SettledSeconds = 0.0f;
		return;
	}
	SettledSeconds += Elapsed;
	if (SettledSeconds < AcPlacedContentSettleSeconds)
	{
		return;
	}
	TSet<uint32> Built;
	Streamer->GetPlacedBlocks(Built);
	Counted = Counted.Intersect(Built);
	Suspect = Suspect.Intersect(Built);
	Waiting = Built.Difference(Counted).Array();
	// A block found wanting waits as long again before its second count.
	SettledSeconds = 0.0f;
}

void UAcPlacedContentDomain::Judge(uint32 Block, uint8 SeasonValue, const FAcPlacedContentCensus& Census)
{
	const bool bSecondCount = Suspect.Remove(Block) > 0;
	for (int32 Index = 0; Index < Census.Systems.Num(); ++Index)
	{
		const FAcPlacedContentCount& Count = Census.Systems[Index];
		const EAcPlacedSystem System = static_cast<EAcPlacedSystem>(Index);
		const FWarningKey Key{Block, System, SeasonValue};
		if (!Count.IsNothingStanding() || Warned.Contains(Key))
		{
			continue;
		}
		if (!bSecondCount)
		{
			Suspect.Add(Block);
			Counted.Remove(Block);
			continue;
		}
		Warned.Add(Key);
		UE_LOG(LogAcBridge, Warning, TEXT("Placed content: none of the %d %s rows stand in landblock 0x%04X. First: %s (#9563)"),
			Count.Expected, FAcPlacedContentCensus::SystemName(System), Block, *Count.FirstMissing);
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcWorldCensusCommand(
	TEXT("ac.World.Census"),
	TEXT("ac.World.Census [radius in landblocks, default 1]: count what each placed content system should stand near the ")
	TEXT("player and what stands, with the lit lamps, and log one line: AC_CENSUS {json} (#9563)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcPlacedContentDomain* Domain = Bridge ? Bridge->GetDomain<UAcPlacedContentDomain>() : nullptr;
			if (!Domain || !Bridge->IsBridgeConnected())
			{
				Output.Log(TEXT("AC_CENSUS refused: no session in this world"));
				return;
			}
			Domain->RequestCensus(Args.IsEmpty() ? AcPlacedContentDefaultRadius : FCString::Atoi(*Args[0]));
			Output.Log(TEXT("The census is logged within a few ticks (AC_CENSUS {...})."));
		}));
