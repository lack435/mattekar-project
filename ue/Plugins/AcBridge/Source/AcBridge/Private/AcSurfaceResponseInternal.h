#pragma once

// The handful of file-local surface-response constants shared across the split UAcSurfaceResponseDomain
// translation units. UAcSurfaceResponseDomain is declared once in the public header and implemented
// across several .cpp files (the domain core, the water rain-route subsystem, and the snow-accumulation
// subsystem); these constants are read by both the core tick and the snow TU, so they live here in
// namespace AcSurfaceResponsePrivate rather than as a file-local static duplicated per TU. The module
// uses unity builds, so callers qualify them explicitly instead of a file-scope using-directive.

#include "CoreMinimal.h"

namespace AcSurfaceResponsePrivate
{
	struct FQualityPolicy
	{
		int32 Tier = 0;
		bool bEnabled = false;
		bool bRainImpacts = false;
		bool bGroundBuffer = false;
		bool bTracksAndDisplacement = false;

		static FQualityPolicy Resolve(bool bPlayerEnabled, bool bDiagnosticEnabled,
			int32 WeatherQuality)
		{
			FQualityPolicy Result;
			Result.Tier = bPlayerEnabled && bDiagnosticEnabled
				? FMath::Clamp(WeatherQuality, 0, 3) : 0;
			Result.bEnabled = Result.Tier > 0;
			Result.bRainImpacts = Result.Tier >= 2;
			Result.bGroundBuffer = Result.Tier >= 2;
			Result.bTracksAndDisplacement = Result.Tier >= 3;
			return Result;
		}

		bool ShouldHoldContactDemand(bool bFrameContextValid) const
		{
			return bFrameContextValid && bTracksAndDisplacement;
		}
	};

	inline bool IsShaderFrameContextValid(bool bInWorld, bool bFramePresent,
		bool bWorldPresent, bool bPresentationCoherent, bool bWorldCoherent,
		bool bSourceEpochValid, bool bSourceEpochMatches, bool bWeatherValid,
		bool bCoverageValid)
	{
		return bInWorld && bFramePresent && bWorldPresent && bPresentationCoherent &&
			bWorldCoherent && bSourceEpochValid && bSourceEpochMatches && bWeatherValid &&
			bCoverageValid;
	}

	inline uint8 SelectShaderTier(const FQualityPolicy& Policy, bool bFrameContextValid)
	{
		return bFrameContextValid && Policy.bEnabled ? static_cast<uint8>(Policy.Tier) : 0;
	}

	inline float SelectSnowSettlementGate(bool bActiveBufferValid,
		float ActiveBufferGate, float FlatHistoryGate)
	{
		return FMath::Clamp(bActiveBufferValid ? ActiveBufferGate : FlatHistoryGate,
			0.0f, 1.0f);
	}

	// Keep the render-target dimensions stable but concentrate its samples around the player.
	// A 9x9 window at 2880 px yielded 60 cm cells, visibly stair-stepping diagonal tracks.
	constexpr int32 SnowWindowRadius = 1;
	// Window width in landblocks derived from the radius; shared by the snow substrate and the
	// trail-replay translation unit.
	constexpr int32 SnowWindowBlocks = SnowWindowRadius * 2 + 1;
	// Settlement and durable history are low-frequency inputs to the high-resolution deformation
	// buffer. Keep their native densities instead of CPU-expanding both to Ultra's 20 cm track grid
	// every time the player crosses a landblock boundary.
	constexpr int32 SnowSettlementTexelsPerBlock = 192;
	constexpr int32 SnowHistoryTexelsPerBlock = 32;
	constexpr float SnowPrewarmLookaheadMeters = 24.0f;

	inline bool IsSnowLandblockCoordinateValid(int32 X, int32 Y)
	{
		return X >= 0 && X <= 255 && Y >= 0 && Y <= 255;
	}

	inline bool ResolveSnowGateReuseBlock(int32 WordX, int32 WordY,
		int32 OldMinX, int32 OldMinY, int32 WindowBlocks,
		int32& OutBlockX, int32& OutBlockY)
	{
		OutBlockX = WordX - OldMinX;
		OutBlockY = WordY - OldMinY;
		return OutBlockX >= 0 && OutBlockX < WindowBlocks &&
			OutBlockY >= 0 && OutBlockY < WindowBlocks;
	}

	inline bool IsSnowGateCacheResident(int32 CenterX, int32 CenterY,
		int32 WordX, int32 WordY)
	{
		return FMath::Abs(WordX - CenterX) <= 2 && FMath::Abs(WordY - CenterY) <= 2;
	}

	inline FIntPoint SnowPrewarmStripBlock(int32 CenterX, int32 CenterY,
		int32 Edge, int32 Along)
	{
		return FIntPoint(
			Edge == 0 ? CenterX - 2 : (Edge == 1 ? CenterX + 2 : CenterX + Along),
			Edge == 2 ? CenterY - 2 : (Edge == 3 ? CenterY + 2 : CenterY + Along));
	}
	constexpr int32 MaxTrackSamples = 24;
	constexpr float FootTrackRadiusCm = 35.0f;
	// Shared static/dynamic placement-history expiration policy: inactive records retired per tick,
	// and how long an unseen record survives before removal.
	constexpr int32 MaxHistoryExpirationsPerTick = 64;
	constexpr double InactiveHistoryHorizonSeconds = 30.0 * 60.0;
}
