// AcAudioDomainAmbient.cpp -- P4 region-profile ambience for UAcAudioDomain, split out of
// AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain members,
// defined out-of-line in their own TU (no behavior change, no header change). Covers the ambient
// wave prewarm, the per-tick ambience driver (UpdateAmbientAudio) against the loaded geometry, its
// world-free placement policy (ComputeAmbientPlacementOffsets) + geometry-aware placement trace
// (FindAmbientLocation), and StopAmbientAudio.

#include "AcAudioDomain.h"
#include "HAL/PlatformTime.h"

#include "AcFrameContext.h"           // FAcFrameContextV2 (per-tick ambience inputs)
#include "AcAmbientScheduler.h"       // FAcAmbientScheduler / FAcAmbientPlayDecision
#include "AcAssetLibrary.h"           // FindTerrainClimate (authored snow ground)
#include "AcSeasonDomain.h"           // Winter ground (ADR 0062)
#include "AcSpringPetalDomain.h"      // Leafy mound body contacts (#9844)
#include "AcWinterAudio.h"            // seasonal steps, canopy gusts and the Winter bed
#include "AcLightingController.h"
#include "AcWaterDomain.h"
#include "AcWeatherDomain.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcWindGust.h"
#include "AcAudioEnvironmentPolicy.h" // FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"
#include "AcBridgeLog.h"

#include "Sound/SoundWave.h"
#include "Sound/SoundClass.h"
#include "Components/AudioComponent.h" // UAudioComponent (ambient voice handles)
#include "Engine/World.h"
#include "Engine/HitResult.h"        // FHitResult (placement trace)
#include "CollisionQueryParams.h"    // FCollisionQueryParams (placement trace)
#include "GameFramework/Actor.h"

void UAcAudioDomain::PrewarmAmbientWaves()
{
	bAmbientPrewarmRequested = true;
	bAmbientPrewarmFailed = GetBusClass(FName(TEXT("Ambience"))) == nullptr;
	TArray<uint32> Dids = AmbientScheduler.GetSoundDids().Array();
	Dids.Sort();
	for (const uint32 Did : Dids)
	{
		ResolveSound(Did);
		if (MissingDids.Contains(static_cast<int32>(Did)))
		{
			bAmbientPrewarmFailed = true;
		}
	}
	if (bAmbientPrewarmFailed)
	{
		UE_LOG(LogAcAudio, Error,
			TEXT("[audio] P4 ambience disabled: one or more frozen Wave DIDs are absent from the registry"));
	}
}

void UAcAudioDomain::StopAmbientAudio()
{
	const FName AmbienceBus(TEXT("Ambience"));
	if (TArray<FAcActiveVoice>* Voices = BusVoices.Find(AmbienceBus))
	{
		for (FAcActiveVoice& Voice : *Voices)
		{
			if (UAudioComponent* Comp = Voice.Comp.Get())
			{
				Comp->Stop();
				Comp->DestroyComponent();
			}
		}
		BusVoices.Remove(AmbienceBus);
	}
	if (bAmbientRuntimeActive)
	{
		AmbientScheduler.Reset();
		bAmbientRuntimeActive = false;
	}
}

void UAcAudioDomain::ComputeAmbientPlacementOffsets(
	const FAcAmbientPlayDecision& Decision, bool bInterior,
	FVector& OutCandidate, FVector& OutTraceStart, FVector& OutTraceEnd)
{
	const float Angle = Decision.PlacementAngleUnit * 2.0f * PI;
	const FVector Direction(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
	if (bInterior)
	{
		const float Radius = FMath::Lerp(300.0f, 1200.0f, Decision.PlacementRadiusUnit);
		OutTraceStart = FVector(0.0f, 0.0f, 100.0f);
		OutTraceEnd = OutTraceStart + Direction * Radius;
		OutCandidate = OutTraceEnd;
		return;
	}
	const float Radius = FMath::Lerp(1000.0f, 5000.0f, Decision.PlacementRadiusUnit);
	OutCandidate = Direction * Radius;
	OutTraceStart = OutCandidate + FVector(0.0f, 0.0f, 5000.0f);
	OutTraceEnd = OutCandidate - FVector(0.0f, 0.0f, 10000.0f);
}

bool UAcAudioDomain::FindAmbientLocation(
	const FAcFrameContextV2& Ctx, const FAcAmbientPlayDecision& Decision, FVector& OutLocation)
{
	if (Ctx.World == nullptr || !Ctx.PresentationFrame().bHavePlayerPose)
	{
		return false;
	}
	const FVector Anchor = Ctx.PresentationFrame().PlayerUeLocation;
	FVector CandidateOffset;
	FVector TraceStartOffset;
	FVector TraceEndOffset;
	ComputeAmbientPlacementOffsets(
		Decision, Ctx.WorldPresentation().bInEnvCell, CandidateOffset, TraceStartOffset, TraceEndOffset);
	const FVector Direction = CandidateOffset.GetSafeNormal2D();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcAmbientPlacement), false);
	if (ObjectMirror != nullptr)
	{
		if (AActor* PlayerActor = ObjectMirror->FindMirroredActor(Ctx.PlayerGuid))
		{
			Query.AddIgnoredActor(PlayerActor);
		}
	}
	FHitResult Hit;
	if (Ctx.WorldPresentation().bInEnvCell)
	{
		// Interior beds hug the loaded room shell. A radial trace chooses a real wall when one exists;
		// open halls and not-yet-streamed cells use the deterministic candidate inside a compact radius.
		const FVector Start = Anchor + TraceStartOffset;
		const FVector End = Anchor + TraceEndOffset;
		if (Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query) ||
			Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_GameTraceChannel1, Query))
		{
			OutLocation = Hit.ImpactPoint - Direction * 75.0f;
			++AmbientPlacementHits;
			return true;
		}
		OutLocation = Anchor + CandidateOffset;
		++AmbientPlacementFallbacks;
		return true;
	}

	// Exterior ambience lands on the actual streamed terrain/scenery surface around the player.
	// The player-relative radius deliberately spans beyond the attenuation inner sphere, producing
	// a surrounding bed instead of a camera-locked 2D loop.
	const FVector Candidate = Anchor + CandidateOffset;
	const FVector Start = Anchor + TraceStartOffset;
	const FVector End = Anchor + TraceEndOffset;
	if (Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_GameTraceChannel1, Query) ||
		Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query))
	{
		OutLocation = Hit.ImpactPoint + Hit.ImpactNormal * 30.0f;
		++AmbientPlacementHits;
		return true;
	}
	OutLocation = Candidate;
	++AmbientPlacementFallbacks;
	return true;
}

void UAcAudioDomain::UpdateAmbientAudio(const FAcFrameContextV2& Ctx, double NowSeconds)
{
	const bool bEligible = GetPresentationTarget() == EAcAudioPresentation::Remastered &&
		FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(Ctx.WorldPresentation().bSuppressOverworld) &&
		AmbientScheduler.IsLoaded() && bAmbientPrewarmRequested &&
		!bAmbientPrewarmFailed && bOwnershipLatched &&
		(Ownership == EOwnership::Active || Ownership == EOwnership::DirectPending) &&
		Ctx.bInWorld && Ctx.World != nullptr && WorldStreamer != nullptr &&
		Ctx.PresentationFrame().bHavePlayerLandblock && Ctx.PresentationFrame().bHavePlayerPose;
	if (!bEligible)
	{
		StopAmbientAudio();
		return;
	}

	// Do not begin the authored clocks until every frozen ambience wave is resident. This prevents
	// the first due decision after an ownership arm from being silently lost to an async load.
	for (const uint32 Did : AmbientScheduler.GetSoundDids())
	{
		const int32 Key = static_cast<int32>(Did);
		if (MissingDids.Contains(Key))
		{
			bAmbientPrewarmFailed = true;
			StopAmbientAudio();
			return;
		}
		if (PendingLoads.Contains(Key))
		{
			return;
		}
	}

	uint16 TerrainWord = 0;
	const bool bHasTerrain = WorldStreamer->SampleTerrainWord(
		Ctx.PresentationFrame().PlayerLandblock, Ctx.PresentationFrame().PlayerAcLocalOrigin, TerrainWord);
	const int32 StbIndex = bHasTerrain ? AmbientScheduler.ResolveStbIndex(TerrainWord) : INDEX_NONE;
	if (bWinterBedOwnsAmbience && !AmbientScheduler.HasSettlementSounds(StbIndex))
	{
		// The Winter bed stands in for the region's weather and wildlife on Winter ground (UpdateSeasonAudio), and
		// only a settlement's own sounds stay. Stand the scheduler down without stopping the bus: surf shares it,
		// and a region one-shot already sounding ends.
		if (bAmbientRuntimeActive)
		{
			AmbientScheduler.Reset();
			bAmbientRuntimeActive = false;
		}
		return;
	}
	if (!bHasTerrain)
	{
		++AmbientTerrainUnavailable;
		StopAmbientAudio();
		return;
	}
	if (StbIndex == INDEX_NONE)
	{
		++AmbientProfileUnavailable;
		StopAmbientAudio();
		return;
	}

	if (!bAmbientRuntimeActive || AmbientScheduler.GetCurrentStbIndex() != StbIndex)
	{
		// In Winter only settlement one-shots are left to end by themselves, and stopping the bus would cut surf off.
		if (!bWinterBedOwnsAmbience)
		{
			StopAmbientAudio();
		}
		AmbientScheduler.Reset(0x414d4249u ^ Ctx.BridgeEpoch ^ Ctx.PresentationFrame().PlayerLandblock);
		bAmbientRuntimeActive = true;
	}

	TArray<FAcAmbientPlayDecision> Decisions;
	if (!AmbientScheduler.TickStb(StbIndex, NowSeconds, Decisions, bWinterBedOwnsAmbience))
	{
		++AmbientProfileUnavailable;
		StopAmbientAudio();
		return;
	}
	USoundClass* const Bus = GetBusClass(FName(TEXT("Ambience")));
	if (Bus == nullptr)
	{
		bAmbientPrewarmFailed = true;
		StopAmbientAudio();
		return;
	}
	for (const FAcAmbientPlayDecision& Decision : Decisions)
	{
		++AmbientDecisions;
		USoundWave* const Wave = ResolveSound(Decision.SoundDid);
		if (Wave == nullptr)
		{
			++AmbientResolveDeferred;
			continue;
		}
		FVector Location;
		if (!FindAmbientLocation(Ctx, Decision, Location))
		{
			++AmbientPlacementFallbacks;
			Location = Ctx.PresentationFrame().PlayerUeLocation;
		}
		const ESpawnResult Result = SpawnBusVoice(
			Ctx.World, Wave, Bus, FName(TEXT("Ambience")), EBusVoiceMix::Attenuated, Location,
			Decision.Priority, Decision.Volume * FindRemasteredLoudnessTrim(Decision.SoundDid));
		if (Result == ESpawnResult::Played)
		{
			++AmbientRendered;
		}
		else if (Result == ESpawnResult::PolicyCulled)
		{
			++PolicyDropped;
		}
		else
		{
			++DeviceDropped;
		}
	}
}

static bool IsNearAutumnWater(const UAcWaterDomain* Water, const FVector& Absolute)
{
	if (!Water)
	{
		return false;
	}
	// Probe the committed sheet only when a pass is due. A river below a high cliff doesn't count.
	const FVector2D Centre(Absolute.X, Absolute.Y);
	for (int32 X = -1; X <= 1; ++X)
	{
		for (int32 Y = -1; Y <= 1; ++Y)
		{
			float Height = 0.0f;
			if (Water->TryGetShelteredWaterHeight(Centre + FVector2D(X, Y) * 1800.0, Height) &&
				FMath::Abs(Absolute.Z - Height) < 1200.0)
			{
				return true;
			}
		}
	}
	return false;
}

// Whether Winter's snow is cleared underfoot by a road. Terrain vertices are 24 m apart, so a road vertex only says
// that a road is near: the drawn road decides, or its snowy verges fall silent too (#9825).
static bool IsOnClearedRoad(UAcWorldStreamer& Streamer, uint32 Landblock, const FVector& AcLocalOrigin, uint16 TerrainWord)
{
	// The road share at which the terrain's snow is fully gone (AcSeasonRoadClearance, AcSeasonCover.ush).
	constexpr float ClearedRoadWeight = 0.3f;
	if ((TerrainWord & 0x3u) == 0u)
	{
		return false;
	}
	float SnowClimate = 0.0f;
	float VisibleSnowCover = 0.0f;
	float SkyExposure = 0.0f;
	float RoadWeight = 0.0f;
	uint8 TerrainType = 0;
	return !Streamer.TrySampleEnvironmentSurface(Landblock, AcLocalOrigin, -1.0f, SnowClimate, VisibleSnowCover,
		SkyExposure, RoadWeight, TerrainType) || RoadWeight >= ClearedRoadWeight;
}

void UAcAudioDomain::UpdateSeasonAudio(const FAcFrameContextV2& Ctx, const AcWindGust::FState& Wind,
	const FAcFootfall& Footfall)
{
	bWinterBedOwnsAmbience = false;
	UWorld* const World = Ctx.World;
	if (!WinterAudio || !World)
	{
		return;
	}
	const auto& Frame = Ctx.PresentationFrame();
	// Winter ground: the season's covered terrain and existing snow terrain, sampled under the player. Default
	// (and Original View, which always reads Default) never has any, so neither sound reaches it (ADR 0062 s6).
	bool bWinterGround = false;
	bool bOnSnow = false;
	if (Season && Season->GetEffectiveSeason() == EAcSeason::Winter && WorldStreamer &&
		Frame.bHavePlayerLandblock && Frame.bHavePlayerPose)
	{
		uint16 TerrainWord = 0;
		if (WorldStreamer->SampleTerrainWord(Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin, TerrainWord))
		{
			const uint8 TerrainType = static_cast<uint8>((TerrainWord >> 2) & 0x1Fu);
			const bool bAuthoredSnow = Assets && Assets->FindTerrainClimate(TerrainType) == EAcTerrainClimate::Snow;
			bWinterGround = bAuthoredSnow || Season->IsSeasonalSnowClimate(TerrainType, Frame.PlayerLandblock);
			// Roads are cleared (ADR 0062 section 4), and a room's floor holds no snow.
			bOnSnow = bWinterGround && !Ctx.WorldPresentation().bInEnvCell &&
				!IsOnClearedRoad(*WorldStreamer, Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin, TerrainWord);
		}
	}

	static const FName WorldBusName(TEXT("World"));
	USoundClass* const WorldBus = GetBusClass(WorldBusName);
	const float Autumn = Season && WorldStreamer && Frame.bHavePlayerLandblock && Frame.bHavePlayerPose &&
		!Ctx.WorldPresentation().bInEnvCell && !Ctx.WorldPresentation().bEnclosedInteriorKnown ?
		Season->GetAutumnWeight() : 0.0f;
	if (WorldBus && Frame.bHavePlayerPose)
	{
		const FVector Body = Frame.PlayerUeLocation;
		WinterAudio->UpdateSteps(Body + FVector(World->OriginLocation), bOnSnow, Autumn > 0.0f, World->GetDeltaSeconds(), Footfall,
			[this, &Body, Autumn]()
			{
				// Same per-card reveal and distance fade as the folded litter material.
				const float Distance = static_cast<float>(FVector::Dist(Body, ListenerLocation));
				const float Visible = Autumn * (1.0f - FMath::SmoothStep(1850.0f, 3200.0f, Distance));
				return Visible * WorldStreamer->LeafScuffLevel(Body, Visible);
			},
			[this, World, WorldBus, &Body](USoundWave& Wave, float Volume)
			{
				UAudioComponent* Voice = nullptr;
				SpawnBusVoice(World, &Wave, WorldBus, WorldBusName, EBusVoiceMix::Attenuated, Body, 0.6f, Volume,
					false, 0, false, 0, EAcVoiceClass::Idle, true, &Voice);
				return Voice;
			});
	}

	static const FName AmbienceBusName(TEXT("Ambience"));
	USoundClass* const AmbienceBus = GetBusClass(AmbienceBusName);
	const float DayFraction = Ctx.Frame && (Ctx.Frame->sky.flags & AC_SKY_DAY_FRACTION_VALID) ?
		Ctx.Frame->sky.day_fraction : -1.0f;
	WinterAudio->UpdateGeese(AmbienceBus ? Autumn : 0.0f, DayFraction, World->GetDeltaSeconds(),
		[this, &Frame, World](bool bStarting)
		{
			uint16 Word = 0;
			if (!Weather || !Assets || !Weather->IsWeatherFrameValid() || Weather->GetShelterAmount() >= 0.45f ||
				Weather->GetSurfaceRainIntensity() >= 0.2f || Weather->GetSurfaceSnowIntensity() > 0.0f ||
				Weather->GetSurfaceWind().Size() >= 0.75 || Weather->GetTerrainClimate() != EAcTerrainClimate::None ||
				WorldStreamer->UsesDatOutdoors(Frame.PlayerLandblock) ||
				WorldStreamer->IsWinterClimateProtected(Frame.PlayerLandblock) ||
				!WorldStreamer->SampleTerrainWord(Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin, Word))
			{
				return false;
			}
			const uint8 Type = static_cast<uint8>((Word >> 2) & 31u);
			if (Assets->FindTerrainClimate(Type) != EAcTerrainClimate::None || AcSpringAridity::IsAridType(Type))
			{
				return false;
			}
			// Let a distant call finish across a verge, but never into a protected climate.
			if (!bStarting)
			{
				return true;
			}
			const bool bOpen = Assets->FindTerrainFooting(Type) == EAcTerrainFootingV1::Grass &&
				AcAutumnGround::WoodlandVertex(Word) < 3 && (Word & 3u) == 0 &&
				WorldStreamer->SampleTownWear(Frame.PlayerLandblock,
					Frame.PlayerAcLocalOrigin.X * 100.0, Frame.PlayerAcLocalOrigin.Y * 100.0) < 0.2f;
			return bOpen || IsNearAutumnWater(Water, Frame.PlayerUeLocation + FVector(World->OriginLocation));
		},
		[this, World, AmbienceBus](USoundWave& Wave, float Volume)
		{
			UAudioComponent* Voice = nullptr;
			SpawnBusVoice(World, &Wave, AmbienceBus, AmbienceBusName, EBusVoiceMix::Flat, FVector::ZeroVector,
				0.2f, Volume, false, 0, false, 0, EAcVoiceClass::Idle, false, &Voice);
			return Voice;
		});
	WinterAudio->UpdateRustle(*World, AmbienceBus ? LeafSources.Get() : nullptr, Wind, ListenerLocation, Autumn,
		[this, World, AmbienceBus](USoundWave& Wave, const FVector& Crown, float Volume)
		{
			UAudioComponent* Voice = nullptr;
			SpawnBusVoice(World, &Wave, AmbienceBus, AmbienceBusName, EBusVoiceMix::Attenuated, Crown, 0.2f, Volume,
				false, 0, false, 0, EAcVoiceClass::Idle, false, &Voice);
			return Voice;
		});
	const double MoundAudioStart = FPlatformTime::Seconds();
	WinterAudio->UpdateMoundRustle(*World, WorldBus,
		(WorldBus && LeafSources) ? LeafSources->GetMoundContacts() : TConstArrayView<FAcMoundBodyContact>(),
		ListenerLocation);
	if (LeafSources)
	{
		LeafSources->RecordMoundAudioCostUs((FPlatformTime::Seconds() - MoundAudioStart) * 1e6);
	}
	if (AmbienceBus)
	{
		FAcWinterWindMix Mix;
		if (bWinterGround)
		{
			// Sample the same travelling front as the grass, in rebase-stable world centimetres.
			const FVector Absolute = Frame.PlayerUeLocation + FVector(World->OriginLocation);
			Mix.AirSpeedCmPerSecond = AcWindGust::AirVelocity(Wind, FVector2D(Absolute.X, Absolute.Y),
				World->GetTimeSeconds()).Size();
			Mix.Night = UAcLightingController::GetNightBlend();
			if (Weather)
			{
				Mix.Precipitation = FMath::Max(Weather->GetSurfaceSnowIntensity(), Weather->GetSurfaceRainIntensity());
				Mix.Shelter = Weather->GetShelterAmount();
			}
		}
		bWinterBedOwnsAmbience = WinterAudio->UpdateBed(*World, *AmbienceBus, bWinterGround, Mix);
	}
}
