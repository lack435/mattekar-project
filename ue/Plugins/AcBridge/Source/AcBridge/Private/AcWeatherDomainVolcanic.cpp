// Sparse, presentation-only vapour where hot crust meets cool rock or deposits.
#include "AcWeatherDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Util/AcFrameMath.h"

void UAcWeatherDomain::ResetVolcanicSteam()
{
	for (ULocalFogVolumeComponent* Fog : VolcanicSteam)
	{
		if (IsValid(Fog)) { Fog->DestroyComponent(); }
	}
	VolcanicSteam.Reset();
	VolcanicSteamAnchorsAc.Reset();
	VolcanicSteamVents.Reset();
	VolcanicSteamScanCountdown = 0.0f;
}

void UAcWeatherDomain::UpdateVolcanicSteam(const FAcFrameContextV2& Ctx, bool bEnabled, float Dt)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!bEnabled || !World || !Streamer || !IsValid(EffectsActor))
	{
		ResetVolcanicSteam();
		return;
	}
	const uint32 PlayerBlock = Ctx.PresentationFrame().PlayerLandblock;
	const FVector Local = Ctx.PresentationFrame().PlayerAcLocalOrigin;
	const FVector PlayerAc((PlayerBlock >> 8) * 192.0 + Local.X,
		(PlayerBlock & 255) * 192.0 + Local.Y, Local.Z);
	auto BlockAt = [](const FVector& P)
	{
		return (static_cast<uint32>(FMath::FloorToInt(P.X / 192.0)) << 8) |
			static_cast<uint32>(FMath::FloorToInt(P.Y / 192.0));
	};
	// Only source vertices are nominated: their height is exact even on twisted cells.
	// The 24 m neighbour is a cool surface contact, not distant snow melting here.
	auto SampleType = [&](const FVector& P, uint8& Type)
	{
		const uint32 Block = BlockAt(P);
		return AcWorldStreamerPrivate::IsVolcanicStudyLandblock(Block) &&
			IsValid(Streamer->GetTerrainActorForBiome(Block)) &&
			Streamer->SampleTerrainType(Block,
				FVector(P.X - (Block >> 8) * 192.0, P.Y - (Block & 255) * 192.0, 0), Type);
	};
	VolcanicSteamScanCountdown -= Dt;
	if (VolcanicSteamScanCountdown <= 0.0f)
	{
		VolcanicSteamScanCountdown = 2.0f;
		TArray<FVector> Candidates;
		const double BaseX = FMath::FloorToDouble(PlayerAc.X / 24.0) * 24.0;
		const double BaseY = FMath::FloorToDouble(PlayerAc.Y / 24.0) * 24.0;
		for (int32 X = -16; X <= 16; ++X)
		{
			for (int32 Y = -16; Y <= 16; ++Y)
			{
				FVector P(BaseX + X * 24.0, BaseY + Y * 24.0, 0);
				uint8 Type = 0;
				if (!SampleType(P, Type) || Type != 25) { continue; }
				bool bContact = false;
				for (const FVector Offset : {FVector(24,0,0), FVector(-24,0,0),
					FVector(0,24,0), FVector(0,-24,0)})
				{
					uint8 Neighbour = 0;
					bContact |= SampleType(P + Offset, Neighbour) &&
						(Neighbour == 2 || Neighbour == 6 || Neighbour == 14 || Neighbour == 26);
				}
				float HeightCm = 0;
				if (!bContact || !Streamer->GetTerrainHeightAtAcCm(P.X * 100, P.Y * 100, HeightCm)) { continue; }
				P.Z = HeightCm / 100.0;
				Candidates.Add(P);
			}
		}
		Candidates.Sort([&](const FVector& A, const FVector& B)
		{
			// Retain a chosen vent until another is substantially closer.
			auto Rank = [&](const FVector& P)
			{
				return FVector::DistSquared(P, PlayerAc) * (VolcanicSteamAnchorsAc.Contains(P) ? 0.6 : 1.0);
			};
			const double RA = Rank(A), RB = Rank(B);
			return RA != RB ? RA < RB : (A.X != B.X ? A.X < B.X : A.Y < B.Y);
		});
		TArray<FVector> Selected;
		for (const FVector& P : Candidates)
		{
			if (Selected.ContainsByPredicate([&](const FVector& Other)
				{ return FVector::DistSquared2D(P, Other) < FMath::Square(80.0); })) { continue; }
			Selected.Add(P);
			if (Selected.Num() == 3) { break; }
		}
		VolcanicSteamAnchorsAc = MoveTemp(Selected);
	}
	AdvanceVolcanicSteamVents(VolcanicSteamVents, VolcanicSteamAnchorsAc, Dt);
	constexpr int32 SectionsPerVent = 4;
	while (VolcanicSteam.Num() < VolcanicSteamVents.Num() * SectionsPerVent)
	{
		ULocalFogVolumeComponent* Fog = NewObject<ULocalFogVolumeComponent>(EffectsActor);
		EffectsActor->AddInstanceComponent(Fog);
		Fog->SetMobility(EComponentMobility::Movable);
		Fog->SetAbsolute(true, true, true);
		// LocalFogVolume combines radial and height coverage by multiplication.
		// A zero height density therefore suppresses even nonzero radial steam.
		Fog->SetHeightFogExtinction(1.0f);
		Fog->SetHeightFogFalloff(1.0f);
		Fog->SetRadialFogExtinction(0.0f);
		Fog->SetFogAlbedo(FLinearColor(0.70f, 0.74f, 0.78f));
		Fog->SetFogEmissive(FLinearColor::Black);
		Fog->RegisterComponent();
		VolcanicSteam.Add(Fog);
	}
	FVector CameraPosition = AcUtil::AcWorldToUe(PlayerAc, World);
	if (APlayerController* Controller = World->GetFirstPlayerController())
	{
		FRotator Rotation;
		Controller->GetPlayerViewPoint(CameraPosition, Rotation);
	}
	for (int32 Index = 0; Index < VolcanicSteam.Num(); ++Index)
	{
		ULocalFogVolumeComponent* Fog = VolcanicSteam[Index];
		const FAcVolcanicSteamVent& Vent = VolcanicSteamVents[Index / SectionsPerVent];
		const bool bVisible = Vent.bOccupied && Vent.Visibility > 0.0f;
		Fog->SetVisibility(bVisible);
		if (!bVisible) { continue; }
		const FVector Anchor = Vent.Anchor;
		const int32 Section = Index % SectionsPerVent;
		const float Height = static_cast<float>(Section);
		const float Phase = WeatherClock * 0.28f + Anchor.X * 0.013f + Anchor.Y * 0.017f;
		const float Curl = Phase - Height * 0.85f;
		// Overlapping sections keep a narrow foot at the contact. Upward travelling
		// variation and thinning upper sections avoid detached, expanding balls.
		FVector Position = AcUtil::AcWorldToUe(Anchor, World);
		Position.Z += 50.0f + Height * 170.0f;
		Position.X += Height * 55.0f + FMath::Sin(Curl) * Height * 28.0f;
		Position.Y += FMath::Sin(Curl * 0.73f + 1.7f) * Height * 35.0f;
		const float RadiusScale = (0.22f + Height * 0.085f) * (1.0f + 0.12f * FMath::Sin(Curl));
		const float Profiles[] = {0.55f, 1.0f, 0.65f, 0.25f};
		const float Breath = 0.70f + 0.30f * FMath::Sin(Curl);
		// Fade before the renderer's default 10 m local-fog near cutoff clips a lobe.
		const float NearFade = FMath::SmoothStep(1400.0f, 2600.0f,
			static_cast<float>(FVector::Distance(CameraPosition, Position)));
		Fog->SetWorldLocation(Position);
		Fog->SetWorldScale3D(FVector(RadiusScale));
		Fog->SetRadialFogExtinction(0.18f * Profiles[Section] * Breath * Vent.Visibility * NearFade);
	}
}
