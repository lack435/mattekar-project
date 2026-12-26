// Snow accumulation core: window/resources, terrain accumulation history, player track
// sampling, and reset. UAcSurfaceResponseDomain is declared once in the public header and
// implemented across several translation units; the trail, static-placement, and dynamic-object
// snow history each live in a sibling translation unit. Pure code motion split out of
// AcSurfaceResponseDomain.cpp -- behavior is unchanged.

#include "AcSurfaceResponseDomain.h"
#include "AcWinterFootprints.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcSeasonDomain.h"
#include "AcWeatherDomain.h"
#include "AcWorldStreamer.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSurfaceMath.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RHICommandList.h"
#include "RHIUtilities.h"
#include "RenderingThread.h"
#include "TextureResource.h"

#include "AcSurfaceResponseInternal.h"

namespace
{
	constexpr int32 DefaultSnowTexelsPerBlock = 192;
	constexpr int32 UltraSnowTexelsPerBlock = 960;

	constexpr int32 TerrainHistoryTileSize = AcSurfaceResponsePrivate::SnowHistoryTexelsPerBlock;
	// Both textures use normalized UVs in the accumulation material, so their dimensions are
	// independent of the higher-resolution deformation targets.
	constexpr int32 SnowGateTexelsPerBlock = AcSurfaceResponsePrivate::SnowSettlementTexelsPerBlock;
	constexpr int32 SnowGateResolution = AcSurfaceResponsePrivate::SnowWindowBlocks * SnowGateTexelsPerBlock;
	constexpr int32 SnowHistoryResolution = AcSurfaceResponsePrivate::SnowWindowBlocks * TerrainHistoryTileSize;
	constexpr int32 MaxTerrainHistoryTiles = 2048;

	TAutoConsoleVariable<int32> CVarDebugFootContacts(
		TEXT("ac.weather.surface.DebugFootContacts"), 0,
		TEXT("Draw the exact left/right snow-compaction foot contacts (0 = off, 1 = on)."));

	uint8 EncodeSnowDepth(float Depth)
	{
		return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(
			AcSurfaceMath::Clamp01(Depth / AcSurfaceMath::MaxDepth) * 255.0f), 0, 255));
	}

	float DecodeSnowDepth(uint8 Encoded)
	{
		return static_cast<float>(Encoded) / 255.0f * AcSurfaceMath::MaxDepth;
	}
}

bool UAcSurfaceResponseDomain::EnsureSnowResources(UWorld* World, bool bUltra)
{
	const int32 DesiredTexelsPerBlock = bUltra ? UltraSnowTexelsPerBlock : DefaultSnowTexelsPerBlock;
	if (SnowUpdateMID && SnowDepthA && SnowDepthB && SnowGate && SnowHistorySeed &&
		SnowTexelsPerBlock == DesiredTexelsPerBlock)
	{
		return true;
	}
	if (!World || !Assets || !Assets->SnowAccumulationMaterial || !Streamer) { return false; }

	const int32 NewResolution = AcSurfaceResponsePrivate::SnowWindowBlocks * DesiredTexelsPerBlock;
	auto CreateSnowTarget = [this, World, NewResolution]() -> UTextureRenderTarget2D*
	{
		// Quality changes replace the targets. Let UObject assign unique names so a live Standard ->
		// Ultra switch never overwrites a still-releasing render resource with the same outer/name.
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(this);
		Target->ClearColor = FLinearColor::Black;
		Target->Filter = TF_Bilinear;
		Target->AddressX = TA_Clamp;
		Target->AddressY = TA_Clamp;
		// R = depth metres, G = track compaction/recovery. The second channel prevents fresh
		// snowfall from erasing a footprint almost immediately after the foot leaves it.
		Target->InitCustomFormat(NewResolution, NewResolution, PF_G16R16F, false);
		Target->UpdateResourceImmediate(true);
		// UpdateResourceImmediate's clear is not reliable during PIE startup: the pooled GPU
		// allocation reproducibly comes back with stale memory (bright cellular vein patterns)
		// that the 0.004 m/s melt then takes minutes to erase from the published buffer. Clear
		// through the canvas path, which is the same call that provably scrubs it at dormancy.
		UKismetRenderingLibrary::ClearRenderTarget2D(World, Target, FLinearColor::Black);
		return Target;
	};

	// Live High <-> Ultra resize: resample the existing published RG16F buffer into the new
	// resolution and publish it on the same frame so snow cover never drops to black (#8219).
	if (bSnowStartupScrubCompleted && bHaveSnowAnchor && SnowDepthA && SnowDepthB &&
		SnowGate && SnowHistorySeed && SnowUpdateMID && SnowUpdateMID->IsComplete())
	{
		CommitTerrainSnowWindowHistory();
		if (!bUltra && WinterFootprints)
		{
			WinterFootprints->Clear();
			WinterFootprints = nullptr;
		}
		UTextureRenderTarget2D* PreviousPublished = SnowDepthA;
		SnowTexelsPerBlock = DesiredTexelsPerBlock;
		SnowBufferResolution = NewResolution;
		bSnowUltra = bUltra;
		SnowDepthA = CreateSnowTarget();
		SnowDepthB = CreateSnowTarget();
		if (!SnowDepthA || !SnowDepthB)
		{
			ResetSnow();
			SnowDepthA = nullptr;
			SnowDepthB = nullptr;
			SnowTexelsPerBlock = 0;
			SnowBufferResolution = 0;
			return false;
		}
		SnowUpdateMID->SetTextureParameterValue(TEXT("PreviousDepth"), PreviousPublished);
		SnowUpdateMID->SetTextureParameterValue(TEXT("HistorySeed"), SnowHistorySeed);
		SnowUpdateMID->SetTextureParameterValue(TEXT("SnowGate"), SnowGate);
		SnowUpdateMID->SetVectorParameterValue(TEXT("ReprojectOffset"), FLinearColor::Black);
		SnowUpdateMID->SetScalarParameterValue(TEXT("SnowfallRate"), 0.0f);
		SnowUpdateMID->SetScalarParameterValue(TEXT("FixedDt"), 0.0f);
		SnowUpdateMID->SetScalarParameterValue(TEXT("TrackCount"), 0.0f);
		UKismetRenderingLibrary::DrawMaterialToRenderTarget(World, SnowDepthB, SnowUpdateMID);
		SnowUpdateMID->SetTextureParameterValue(TEXT("PreviousDepth"), SnowDepthA);
		FTextureRenderTargetResource* Scratch = SnowDepthB->GameThread_GetRenderTargetResource();
		FTextureRenderTargetResource* Published = SnowDepthA->GameThread_GetRenderTargetResource();
		if (Scratch && Published)
		{
			ENQUEUE_RENDER_COMMAND(AcPublishResizedSnowDepth)(
				[Scratch, Published](FRHICommandListImmediate& RHICmdList)
				{
					FRHITexture* Source = Scratch->GetRenderTargetTexture();
					FRHITexture* Destination = Published->GetRenderTargetTexture();
					if (Source && Destination)
					{
						TransitionAndCopyTexture(RHICmdList, Source, Destination, FRHICopyTextureInfo());
					}
				});
		}
		PublishSnowBuffer();
		if (bSnowUltra)
		{
			ReplayTrailHistory(World);
		}
		UE_LOG(LogAcWeather, Log,
			TEXT("AC surface snow: resized to %s buffer %dx%d (%.2fm/texel, preserved live cover)"),
			bSnowUltra ? TEXT("Ultra") : TEXT("standard"), SnowBufferResolution, SnowBufferResolution,
			AcUtil::AcLandblockMeters / static_cast<float>(SnowTexelsPerBlock));
		return true;
	}

	ResetSnow();
	SnowDepthA = nullptr;
	SnowDepthB = nullptr;
	SnowGate = nullptr;
	SnowHistorySeed = nullptr;
	SnowUpdateMID = nullptr;
	SnowGateCpu.Reset();
	SnowTexelsPerBlock = DesiredTexelsPerBlock;
	SnowBufferResolution = NewResolution;
	bSnowUltra = bUltra;
	SnowDepthA = CreateSnowTarget();
	SnowDepthB = CreateSnowTarget();
	// CreateTransient leaves the mip bulk data uninitialized, and UpdateResource uploads it
	// verbatim -- heap garbage would read as a nonzero settlement gate / stored depth until the
	// first ReanchorSnowWindow succeeds and overwrites it. Both textures must start provably dry.
	auto ZeroTransientMip = [](UTexture2D* Texture)
	{
		if (!Texture || !Texture->GetPlatformData() ||
			Texture->GetPlatformData()->Mips.IsEmpty())
		{
			return;
		}
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		if (void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE))
		{
			FMemory::Memzero(Data, Mip.BulkData.GetBulkDataSize());
		}
		Mip.BulkData.Unlock();
	};
	SnowGate = UTexture2D::CreateTransient(SnowGateResolution, SnowGateResolution, PF_G8);
	if (SnowGate)
	{
		SnowGate->SRGB = false;
		SnowGate->Filter = TF_Bilinear;
		SnowGate->AddressX = TA_Clamp;
		SnowGate->AddressY = TA_Clamp;
		ZeroTransientMip(SnowGate);
		SnowGate->UpdateResource();
	}
	SnowHistorySeed = UTexture2D::CreateTransient(
		SnowHistoryResolution, SnowHistoryResolution, PF_G8);
	if (SnowHistorySeed)
	{
		SnowHistorySeed->SRGB = false;
		// Each texel is a durable 6 m history cell. Do not blend unrelated stored depths across
		// cell or landblock boundaries when seeding a newly-entered window.
		SnowHistorySeed->Filter = TF_Nearest;
		SnowHistorySeed->AddressX = TA_Clamp;
		SnowHistorySeed->AddressY = TA_Clamp;
		ZeroTransientMip(SnowHistorySeed);
		SnowHistorySeed->UpdateResource();
	}
	SnowUpdateMID = UMaterialInstanceDynamic::Create(Assets->SnowAccumulationMaterial, this);
	// Freshly created targets are reproducibly poisoned during the first PIE seconds even after
	// the explicit clears above and with IsComplete() reporting true (the accumulate material can
	// still render the engine fallback while its shaders finish loading, and one such draw leaves
	// bright structured garbage that the 0.004 m/s melt takes minutes to erase). Hold the sim for
	// a short scrub window once per editor session; TickDomain clears both targets again when it
	// closes, so the first anchored accumulation step provably starts from black. Cooked builds
	// ship precompiled shaders and skip this hold altogether.
#if WITH_EDITOR
	SnowStartupScrubRemaining = bSnowStartupScrubCompleted ? 0.0f : 2.0f;
#else
	SnowStartupScrubRemaining = 0.0f;
#endif
	UE_LOG(LogAcWeather, Log, TEXT("AC surface snow: %s buffer %dx%d (%.2fm/texel)"),
		bSnowUltra ? TEXT("Ultra") : TEXT("standard"), SnowBufferResolution, SnowBufferResolution,
		AcUtil::AcLandblockMeters / static_cast<float>(SnowTexelsPerBlock));
	return SnowUpdateMID && SnowDepthA && SnowDepthB && SnowGate && SnowHistorySeed;
}

const TArray<uint8>* UAcSurfaceResponseDomain::ResolveSnowSettlementGateTile(
	uint32 LandblockWord, bool& bOutBuilt)
{
	bOutBuilt = false;
	if (TArray<uint8>* Cached = SnowSettlementGateCache.Find(LandblockWord))
	{
		return Cached;
	}
	TArray<uint8> Tile;
	if (!Streamer || !Streamer->BuildSnowGate(LandblockWord, 0, SnowGateTexelsPerBlock,
			LastSnowClimateOverride, Tile) ||
		Tile.Num() != SnowGateTexelsPerBlock * SnowGateTexelsPerBlock)
	{
		// Coverage/control data can be transiently unavailable while streaming. Preserve the old
		// retry contract: never cache that failure as a durable dry settlement tile.
		return nullptr;
	}
	bOutBuilt = true;
	return &SnowSettlementGateCache.Add(LandblockWord, MoveTemp(Tile));
}

void UAcSurfaceResponseDomain::PrewarmDrySnowWindow(const FAcFrameContextV2& Ctx, float Dt)
{
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	const bool bSnowCanFall = LastSnowClimateOverride > 0.0f || (Weather && Weather->IsPlayerRegionSnowClimate());
	if (!Presentation.bHavePlayerLandblock || !bSnowCanFall) { return; }
	// Nothing waits for these, so space the tiles out: each costs a few milliseconds of its frame.
	constexpr float SecondsPerTile = 0.25f;
	DryPrewarmRemainder += FMath::Max(Dt, 0.0f);
	if (DryPrewarmRemainder < SecondsPerTile) { return; }
	DryPrewarmRemainder = 0.0f;
	PrewarmSnowSettlementGate(Presentation.PlayerLandblock, Presentation.PlayerAcLocalOrigin, true);
}

void UAcSurfaceResponseDomain::PrewarmSnowSettlementGate(uint32 CenterWord,
	const FVector& AcLocalOrigin, bool bWholeWindow)
{
	const int32 CenterX = static_cast<int32>((CenterWord >> 8) & 0xff);
	const int32 CenterY = static_cast<int32>(CenterWord & 0xff);
	// The 5x5 cache covers every tile an adjacent 3x3 window can introduce. Bound it as the
	// player moves so this remains a tiny working set rather than a world-traversal history.
	for (auto It = SnowSettlementGateCache.CreateIterator(); It; ++It)
	{
		const int32 X = static_cast<int32>((It.Key() >> 8) & 0xff);
		const int32 Y = static_cast<int32>(It.Key() & 0xff);
		if (!AcSurfaceResponsePrivate::IsSnowGateCacheResident(
			CenterX, CenterY, X, Y))
		{
			It.RemoveCurrent();
		}
	}
	int32 BuildAttempts = 0;
	auto TryPrewarm = [&](int32 X, int32 Y) -> bool
	{
		if (!AcSurfaceResponsePrivate::IsSnowLandblockCoordinateValid(X, Y)) { return false; }
		const uint32 Word = (static_cast<uint32>(X) << 8) | static_cast<uint32>(Y);
		if (!Streamer || !Streamer->HasSnowGateLandblock(Word) ||
			SnowSettlementGateCache.Contains(Word))
		{
			return false;
		}
		++BuildAttempts;
		bool bBuilt = false;
		ResolveSnowSettlementGateTile(Word, bBuilt);
		// A successful 192x192 build consumes the frame budget. Cheap failures may advance to the
		// next strip tile, but remain capped so persistent I/O trouble cannot create a retry burst.
		return bBuilt || BuildAttempts >= 3;
	};

	if (bWholeWindow)
	{
		constexpr int32 Radius = AcSurfaceResponsePrivate::SnowWindowRadius;
		for (int32 Y = CenterY - Radius; Y <= CenterY + Radius; ++Y)
		{
			for (int32 X = CenterX - Radius; X <= CenterX + Radius; ++X)
			{
				if (TryPrewarm(X, Y)) { return; }
			}
		}
	}
	// Beyond the window, only warm strips the player is actually approaching. This avoids a cold 5x5 cache causing
	// 25 consecutive build frames after initial spawn or a distant teleport, while retaining ample
	// lookahead for ordinary traversal and both strips of a diagonal crossing.
	const float BlockMeters = AcUtil::AcLandblockMeters;
	const float EdgeDistances[4] = {
		AcLocalOrigin.X, BlockMeters - AcLocalOrigin.X,
		AcLocalOrigin.Y, BlockMeters - AcLocalOrigin.Y };
	int32 EdgeOrder[4] = { 0, 1, 2, 3 };
	for (int32 Index = 1; Index < 4; ++Index)
	{
		const int32 Edge = EdgeOrder[Index];
		int32 Insert = Index;
		while (Insert > 0 && EdgeDistances[Edge] < EdgeDistances[EdgeOrder[Insert - 1]])
		{
			EdgeOrder[Insert] = EdgeOrder[Insert - 1];
			--Insert;
		}
		EdgeOrder[Insert] = Edge;
	}
	for (const int32 Edge : EdgeOrder)
	{
		if (EdgeDistances[Edge] > AcSurfaceResponsePrivate::SnowPrewarmLookaheadMeters)
		{
			break;
		}
		for (int32 Along = -1; Along <= 1; ++Along)
		{
			const FIntPoint Word = AcSurfaceResponsePrivate::SnowPrewarmStripBlock(
				CenterX, CenterY, Edge, Along);
			if (TryPrewarm(Word.X, Word.Y)) { return; }
		}
	}
}

bool UAcSurfaceResponseDomain::ReanchorSnowWindow(UWorld* World, uint32 CenterWord,
	float SnowfallRate)
{
	const double Start = FPlatformTime::Seconds();
	// Persist every block represented by the outgoing gate before replacing its atlas coordinates.
	// The CPU tiles are the durable base; GPU-only trail detail is journaled separately below.
	CommitTerrainSnowWindowHistory();
	const double HistorySaved = FPlatformTime::Seconds();
	const int32 CenterX = static_cast<int32>((CenterWord >> 8) & 0xff);
	const int32 CenterY = static_cast<int32>(CenterWord & 0xff);
	const int32 NewMinX = CenterX - AcSurfaceResponsePrivate::SnowWindowRadius;
	const int32 NewMinY = CenterY - AcSurfaceResponsePrivate::SnowWindowRadius;
	const int32 Dx = bHaveSnowAnchor ? NewMinX - SnowMinBlockX : AcSurfaceResponsePrivate::SnowWindowBlocks;
	const int32 Dy = bHaveSnowAnchor ? NewMinY - SnowMinBlockY : AcSurfaceResponsePrivate::SnowWindowBlocks;
	const bool bDistantReanchor = !bHaveSnowAnchor ||
		FMath::Abs(Dx) >= AcSurfaceResponsePrivate::SnowWindowBlocks || FMath::Abs(Dy) >= AcSurfaceResponsePrivate::SnowWindowBlocks;
	const bool bCanReuseGate = !bDistantReanchor &&
		SnowGateCpu.Num() == SnowGateResolution * SnowGateResolution;

	TArray<uint8> Gate;
	Gate.Init(0, SnowGateResolution * SnowGateResolution);
	int32 BuiltGateBlocks = 0;
	bool bBuiltGate = false;
	bool bCompleteGate = true;
	if (Streamer)
	{
		for (int32 BlockY = 0; BlockY < AcSurfaceResponsePrivate::SnowWindowBlocks; ++BlockY)
		{
			for (int32 BlockX = 0; BlockX < AcSurfaceResponsePrivate::SnowWindowBlocks; ++BlockX)
			{
				const int32 WordX = NewMinX + BlockX;
				const int32 WordY = NewMinY + BlockY;
				const bool bCoordinateValid =
					AcSurfaceResponsePrivate::IsSnowLandblockCoordinateValid(WordX, WordY);
				const uint32 Word = bCoordinateValid
					? (static_cast<uint32>(WordX) << 8) | static_cast<uint32>(WordY)
					: 0;
				const bool bLandblockExists = bCoordinateValid && Streamer &&
					Streamer->HasSnowGateLandblock(Word);
				int32 OldBlockX = 0;
				int32 OldBlockY = 0;
				const uint8* Source = nullptr;
				int32 SourceStride = SnowGateTexelsPerBlock;
				if (bCanReuseGate && AcSurfaceResponsePrivate::ResolveSnowGateReuseBlock(
					WordX, WordY, SnowMinBlockX, SnowMinBlockY, AcSurfaceResponsePrivate::SnowWindowBlocks,
					OldBlockX, OldBlockY))
				{
					Source = SnowGateCpu.GetData() +
						OldBlockY * SnowGateTexelsPerBlock * SnowGateResolution +
						OldBlockX * SnowGateTexelsPerBlock;
					SourceStride = SnowGateResolution;
				}
				else if (bLandblockExists)
				{
					bool bTileBuilt = false;
					if (const TArray<uint8>* Tile = ResolveSnowSettlementGateTile(Word, bTileBuilt))
					{
						Source = Tile->GetData();
					}
					BuiltGateBlocks += bTileBuilt ? 1 : 0;
				}
				if (!Source)
				{
					// Out-of-range map blocks are intentionally dry. Every in-range block must
					// resolve successfully before the new anchor can replace durable history.
					bCompleteGate = bCompleteGate && !bLandblockExists;
					continue;
				}
				bBuiltGate = true;
				uint8* Dest = Gate.GetData() +
					BlockY * SnowGateTexelsPerBlock * SnowGateResolution +
					BlockX * SnowGateTexelsPerBlock;
				for (int32 Row = 0; Row < SnowGateTexelsPerBlock; ++Row)
				{
					FMemory::Memcpy(Dest + Row * SnowGateResolution,
						Source + Row * SourceStride, SnowGateTexelsPerBlock);
				}
			}
		}
	}
	if (!bBuiltGate || !bCompleteGate ||
		Gate.Num() != SnowGateResolution * SnowGateResolution)
	{
		return false;
	}
	int32 SettlingTexels = 0;
	const double GateBuilt = FPlatformTime::Seconds();
	for (const uint8 Value : Gate) { SettlingTexels += Value > 0 ? 1 : 0; }
	FTexture2DMipMap& Mip = SnowGate->GetPlatformData()->Mips[0];
	void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Data, Gate.GetData(), Gate.Num());
	Mip.BulkData.Unlock();
	SnowGate->UpdateResource();
	SnowGateCpu = Gate;
	const double GateUploaded = FPlatformTime::Seconds();

	FVector2D ReprojectOffset(2.0f, 2.0f); // invalidates all old UVs; HistorySeed supplies first/distant data
	if (!bDistantReanchor)
	{
		ReprojectOffset = FVector2D(static_cast<float>(Dx) / AcSurfaceResponsePrivate::SnowWindowBlocks,
			static_cast<float>(Dy) / AcSurfaceResponsePrivate::SnowWindowBlocks);
	}
	SnowAnchorWord = CenterWord;
	SnowMinBlockX = NewMinX;
	SnowMinBlockY = NewMinY;
	bHaveSnowAnchor = true;
	if (bDistantReanchor)
	{
		// A destination must not accumulate or melt through weather that elapsed while its
		// landblocks were outside the active window. Preserve stored depth and start its next
		// integration interval at the current global weather integrals.
		RebaseTerrainSnowWindowIntegrals();
	}
	CommitTerrainSnowWindowHistory();
	UploadTerrainSnowHistorySeed();
	SnowCoverDepth = RestoreTerrainSnowHistory(CenterWord);
	const double HistoryRestored = FPlatformTime::Seconds();
	if (bDistantReanchor)
	{
		// A teleport is not a traversed trail. Contacts were sampled before this re-anchor, so drop
		// them and break every capsule chain before the next frame can journal a world-spanning
		// connector from the old window to the new one. Legitimate local TrailHistory remains and
		// can still replay when its own window returns before expiry.
		PendingPlayerFootContacts.Reset();
		bHaveLastCommittedTrackL = false;
		bHaveLastCommittedTrackR = false;
		PlayerSnowTrailStartL = FLinearColor::Transparent;
		PlayerSnowTrailEndL = FLinearColor::Transparent;
		PlayerSnowTrailStartR = FLinearColor::Transparent;
		PlayerSnowTrailEndR = FLinearColor::Transparent;
		UE_LOG(LogAcWeather, Log,
			TEXT("AC surface snow: distant/initial window restored %.3fm center depth from per-block tiles"),
			SnowCoverDepth);
	}
	const TArray<FLinearColor> NoTracks;
	AdvanceSnow(World, SnowfallRate, 0.0f, ReprojectOffset, NoTracks);
	// Replaying on every reanchor restores newly entered strips. Re-carving overlap is idempotent.
	ReplayTrailHistory(World);
	const double Finished = FPlatformTime::Seconds();
	UE_LOG(LogAcWeather, Log,
		TEXT("AC surface snow: anchor 0x%04X window %dx%d, settling texels %d/%d, built gate blocks %d | total %.1fms history %.1f gate %.1f upload %.1f restore %.1f draw/replay %.1f"),
		CenterWord, AcSurfaceResponsePrivate::SnowWindowBlocks, AcSurfaceResponsePrivate::SnowWindowBlocks, SettlingTexels, Gate.Num(), BuiltGateBlocks,
		(Finished - Start) * 1000.0, (HistorySaved - Start) * 1000.0,
		(GateBuilt - HistorySaved) * 1000.0, (GateUploaded - GateBuilt) * 1000.0,
		(HistoryRestored - GateUploaded) * 1000.0, (Finished - HistoryRestored) * 1000.0);
	return true;
}

void UAcSurfaceResponseDomain::AdvanceSnow(UWorld* World, float SnowfallRate, float FixedDt,
	const FVector2D& ReprojectOffset, const TArray<FLinearColor>& TrackSamples)
{
	if (!World || !SnowUpdateMID || !SnowGate || !SnowHistorySeed || !SnowDepthA || !SnowDepthB)
	{
		return;
	}
	// While M_AcSnowAccumulate's shaders are still compiling (the first PIE/editor seconds),
	// DrawMaterialToRenderTarget renders the engine fallback material instead, poisoning the
	// snow buffer with structured garbage that the splat and Ultra shell then present as bright
	// crack-vein snow for minutes. Skip the step -- losing simulated seconds during shader
	// warmup is invisible, publishing a fallback frame is not.
	if (!SnowUpdateMID->IsComplete())
	{
		return;
	}
	// A is the published buffer and B the scratch target: the step reads A, draws into B, then
	// copies B back over A on the render thread. Publishing a ping-pong target instead made every
	// step rebind the snow buffer on every streamed terrain MID (Winter perf pass: ~2 ms of game
	// thread per frame at Ultra in Winter); a fixed published texture binds once per window.
	SnowUpdateMID->SetTextureParameterValue(TEXT("PreviousDepth"), SnowDepthA);
	SnowUpdateMID->SetTextureParameterValue(TEXT("HistorySeed"), SnowHistorySeed);
	SnowUpdateMID->SetTextureParameterValue(TEXT("SnowGate"), SnowGate);
	SnowUpdateMID->SetVectorParameterValue(TEXT("ReprojectOffset"),
		FLinearColor(static_cast<float>(ReprojectOffset.X), static_cast<float>(ReprojectOffset.Y), 0.0f, 0.0f));
	SnowUpdateMID->SetScalarParameterValue(TEXT("SnowfallRate"), AcSurfaceMath::Clamp01(SnowfallRate));
	SnowUpdateMID->SetScalarParameterValue(TEXT("FixedDt"), FMath::Max(FixedDt, 0.0f));
	SnowUpdateMID->SetScalarParameterValue(TEXT("TrackCount"),
		static_cast<float>(FMath::Min(TrackSamples.Num(), AcSurfaceResponsePrivate::MaxTrackSamples)));
	for (int32 Index = 0; Index < AcSurfaceResponsePrivate::MaxTrackSamples; ++Index)
	{
		const FLinearColor Track = TrackSamples.IsValidIndex(Index)
			? TrackSamples[Index] : FLinearColor::Transparent;
		SnowUpdateMID->SetVectorParameterValue(*FString::Printf(TEXT("Track%d"), Index), Track);
	}
	UKismetRenderingLibrary::DrawMaterialToRenderTarget(World, SnowDepthB, SnowUpdateMID);
	FTextureRenderTargetResource* Scratch = SnowDepthB->GameThread_GetRenderTargetResource();
	FTextureRenderTargetResource* Published = SnowDepthA->GameThread_GetRenderTargetResource();
	if (Scratch && Published)
	{
		ENQUEUE_RENDER_COMMAND(AcPublishSnowDepth)(
			[Scratch, Published](FRHICommandListImmediate& RHICmdList)
			{
				FRHITexture* Source = Scratch->GetRenderTargetTexture();
				FRHITexture* Destination = Published->GetRenderTargetTexture();
				if (Source && Destination)
				{
					TransitionAndCopyTexture(RHICmdList, Source, Destination, FRHICopyTextureInfo());
				}
			});
	}
	PublishSnowBuffer();
}

float UAcSurfaceResponseDomain::SamplePlayerSnowGate(const FAcFrameContextV2& Ctx)
{
	return Ctx.PresentationFrame().bHavePlayerLandblock
		? SampleSnowGate(Ctx.PresentationFrame().PlayerLandblock, Ctx.PresentationFrame().PlayerAcLocalOrigin) : 0.0f;
}

float UAcSurfaceResponseDomain::SampleSnowGate(uint32 LandblockWord,
	const FVector& AcLocalOrigin)
{
	const bool bActiveBufferValid = bHaveSnowAnchor &&
		SnowGateCpu.Num() == SnowGateResolution * SnowGateResolution;
	if (!bActiveBufferValid)
	{
		return AcSurfaceResponsePrivate::SelectSnowSettlementGate(false, 0.0f,
			SampleHistorySnowGate(LandblockWord, AcLocalOrigin));
	}
	const int32 BlockX = static_cast<int32>((LandblockWord >> 8) & 0xff) - SnowMinBlockX;
	const int32 BlockY = static_cast<int32>(LandblockWord & 0xff) - SnowMinBlockY;
	if (BlockX < 0 || BlockX >= AcSurfaceResponsePrivate::SnowWindowBlocks || BlockY < 0 || BlockY >= AcSurfaceResponsePrivate::SnowWindowBlocks)
	{
		return 0.0f;
	}
	const int32 LocalX = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.X / AcUtil::AcLandblockMeters * SnowGateTexelsPerBlock),
		0, SnowGateTexelsPerBlock - 1);
	const int32 LocalY = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.Y / AcUtil::AcLandblockMeters * SnowGateTexelsPerBlock),
		0, SnowGateTexelsPerBlock - 1);
	const int32 CenterX = BlockX * SnowGateTexelsPerBlock + LocalX;
	const int32 CenterY = BlockY * SnowGateTexelsPerBlock + LocalY;
	const uint8 Peak = SnowGateCpu[CenterY * SnowGateResolution + CenterX];
	return AcSurfaceResponsePrivate::SelectSnowSettlementGate(true,
		static_cast<float>(Peak) / 255.0f, 0.0f);
}

float UAcSurfaceResponseDomain::SampleHistorySnowGate(uint32 LandblockWord,
	const FVector& AcLocalOrigin)
{
	if (!Streamer) { return 0.0f; }
	if (const uint64 TerrainRevision = Streamer->GetTerrainSourceRevision(); TerrainRevision != StaticSnowGateTerrainRevision)
	{
		StaticSnowGateCache.Reset();
		StaticSnowGateTerrainRevision = TerrainRevision;
	}
	TArray<uint8>* Cached = StaticSnowGateCache.Find(LandblockWord);
	if (!Cached)
	{
		TArray<uint8> Built;
		if (!Streamer->BuildSnowClimateGate(LandblockWord, 0,
				TerrainHistoryTileSize, LastSnowClimateOverride, Built) ||
			Built.Num() != TerrainHistoryTileSize * TerrainHistoryTileSize)
		{
			return 0.0f;
		}
		Cached = &StaticSnowGateCache.Add(LandblockWord, MoveTemp(Built));
	}
	if (Cached->Num() != TerrainHistoryTileSize * TerrainHistoryTileSize) { return 0.0f; }
	const int32 X = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.X / AcUtil::AcLandblockMeters * TerrainHistoryTileSize),
		0, TerrainHistoryTileSize - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.Y / AcUtil::AcLandblockMeters * TerrainHistoryTileSize),
		0, TerrainHistoryTileSize - 1);
	return static_cast<float>((*Cached)[
		AcSurfaceMath::HistoryTileIndex(X, Y, TerrainHistoryTileSize)]) / 255.0f;
}

void UAcSurfaceResponseDomain::UpdateContactDemand(bool bUltra, bool bWinterFootprints)
{
	if (!EnvironmentInteraction) { return; }
	if (!bUltra && !bWinterFootprints)
	{
		if (ContactDemandLease.IsValid())
		{
			EnvironmentInteraction->ReleaseDemand(ContactDemandLease);
			ContactDemandLease = {};
		}
		return;
	}
	FEnvironmentContactDemandV1 Demand;
	Demand.bPrecisePlayerFeetKnees = true;
	Demand.bCreatureBodySweeps = true;
	if (bUltra)
	{
		Demand.CreatureRadiusCm = 54400.0f;
		Demand.CreatureCount = 24;
	}
	else
	{
		// Footprint decals only cover movers within PrintRangeCm (11.5 m), capped at 4 remote players + 2 creatures.
		Demand.bPlayerBodySweep = true;
		Demand.CreatureRadiusCm = 1150.0f;
		Demand.CreatureCount = 8;
	}
	if (!ContactDemandLease.IsValid())
	{
		ContactDemandLease = EnvironmentInteraction->AcquireDemand(
			TEXT("surface_snow"), Demand);
		return;
	}
	FEnvironmentContactDemandLeaseV1 Refreshed;
	if (EnvironmentInteraction->RefreshDemand(ContactDemandLease, Demand, Refreshed))
	{
		ContactDemandLease = Refreshed;
	}
	else
	{
		ContactDemandLease = EnvironmentInteraction->AcquireDemand(
			TEXT("surface_snow"), Demand);
	}
}

void UAcSurfaceResponseDomain::CollectTrackSamples(const FAcFrameContextV2& Ctx,
	TArray<FLinearColor>& OutTracks)
{
	OutTracks.Reset();
	if (!bSnowUltra || !bHaveSnowAnchor || EnvironmentInteraction == nullptr) { return; }
	const float SpanM = AcSurfaceResponsePrivate::SnowWindowBlocks * AcUtil::AcLandblockMeters;
	// The broad plough still belongs in deep powder. On settled Winter snow the feet
	// disturb a much narrower, broken strip behind the high resolution impressions.
	const float Detail = WinterFootprints && Season && SnowDepthUpperBound < 0.01f
		? Season->GetWinterWeight() : 0.0f;
	// Animated foot contacts are sampled every rendered frame so a fast stance phase cannot fall
	// between 10 Hz snow updates. Drain them into this update before lower-priority creature tracks.
	if (Ctx.World)
	{
		const FIntVector Origin = Ctx.World->OriginLocation;
		const double PlayerZ = Ctx.PresentationFrame().PlayerUeLocation.Z;
		bool bHavePreviousEmitted = false;
		FVector2D PreviousEmittedFoot = FVector2D::ZeroVector;
		for (const FAcPendingSnowFootContact& Contact : PendingPlayerFootContacts)
		{
			const FVector2D& Foot = Contact.Position;
			if (Streamer && Streamer->IsInAnyEnvCell(FVector(Foot.X - Origin.X, Foot.Y - Origin.Y, PlayerZ)))
			{
				continue;
			}
			const float WorldX = Foot.X / AcUtil::AcToUe;
			const float WorldY = -Foot.Y / AcUtil::AcToUe;
			const float U = WorldX / SpanM - static_cast<float>(SnowMinBlockX) / AcSurfaceResponsePrivate::SnowWindowBlocks;
			const float V = WorldY / SpanM - static_cast<float>(SnowMinBlockY) / AcSurfaceResponsePrivate::SnowWindowBlocks;
			if (U >= 0.0f && U <= 1.0f && V >= 0.0f && V <= 1.0f &&
				OutTracks.Num() < AcSurfaceResponsePrivate::MaxTrackSamples)
			{
				// Positive radius marks ordered player points. The accumulation material joins
				// consecutive positive-radius points as capsules unless W < 0 resets the chain.
				const float Radius = Detail > 0.0f ? FMath::Lerp(AcSurfaceResponsePrivate::FootTrackRadiusCm,
					14.0f + 5.0f * static_cast<float>(FMath::Sin(Foot.X * 0.067 + Foot.Y * 0.091)), Detail)
					: AcSurfaceResponsePrivate::FootTrackRadiusCm;
				const bool bResetChain = bHavePreviousEmitted && Streamer &&
					Streamer->DoesSegmentIntersectAnyEnvCell(
						FVector(PreviousEmittedFoot.X - Origin.X, PreviousEmittedFoot.Y - Origin.Y, PlayerZ),
						FVector(Foot.X - Origin.X, Foot.Y - Origin.Y, PlayerZ));
				OutTracks.Emplace(U, V, (Radius / AcUtil::AcToUe) / SpanM, bResetChain ? -1.0f : 0.0f);
				PreviousEmittedFoot = Foot;
				bHavePreviousEmitted = true;
				if (Contact.bRight)
				{
					FVector2D SegmentStart = bHaveLastCommittedTrackR ? LastCommittedTrackR : Foot;
					if (bHaveLastCommittedTrackR && Streamer && Streamer->DoesSegmentIntersectAnyEnvCell(
						FVector(SegmentStart.X - Origin.X, SegmentStart.Y - Origin.Y, PlayerZ),
						FVector(Foot.X - Origin.X, Foot.Y - Origin.Y, PlayerZ)))
					{
						SegmentStart = Foot;
					}
					JournalTrailSegment(2u, SegmentStart, Foot, Radius);
					LastCommittedTrackR = Foot;
					bHaveLastCommittedTrackR = true;
				}
				else
				{
					FVector2D SegmentStart = bHaveLastCommittedTrackL ? LastCommittedTrackL : Foot;
					if (bHaveLastCommittedTrackL && Streamer && Streamer->DoesSegmentIntersectAnyEnvCell(
						FVector(SegmentStart.X - Origin.X, SegmentStart.Y - Origin.Y, PlayerZ),
						FVector(Foot.X - Origin.X, Foot.Y - Origin.Y, PlayerZ)))
					{
						SegmentStart = Foot;
					}
					JournalTrailSegment(1u, SegmentStart, Foot, Radius);
					LastCommittedTrackL = Foot;
					bHaveLastCommittedTrackL = true;
				}
				if (CVarDebugFootContacts.GetValueOnGameThread() != 0)
				{
					const FVector DebugCenter(Foot.X - Origin.X, Foot.Y - Origin.Y,
						Ctx.PresentationFrame().PlayerUeLocation.Z + 4.0f);
					DrawDebugCylinder(Ctx.World, DebugCenter - FVector(0.0f, 0.0f, 2.0f),
						DebugCenter + FVector(0.0f, 0.0f, 2.0f), AcSurfaceResponsePrivate::FootTrackRadiusCm, 32,
						Contact.bRight ? FColor::Magenta : FColor::Cyan, false, 0.25f, 1, 2.5f);
				}
			}
		}
	}
	PendingPlayerFootContacts.Reset();
	// Remaining slots consume the shared nearest-then-id creature admission. Snow still applies
	// its own moving/window/quality filters and owns its durable trail journal.
	const FAcEnvironmentContactFrame& Shared = EnvironmentInteraction->GetContactFrame();
	if (!Shared.bValid || Shared.SourceFrameIndex != Ctx.PresentationFrame().SourceFrameIndex)
	{
		return;
	}
	for (const FAcEnvironmentMoverContactV1& Contact : Shared.Movers)
	{
		if (OutTracks.Num() >= AcSurfaceResponsePrivate::MaxTrackSamples) { break; }
		if (Contact.MoverClass != EAcEnvironmentMoverClassV1::CreatureBody ||
			!Contact.bSourceMoving)
		{
			continue;
		}
		if (Streamer && Ctx.World)
		{
			const FVector Origin(Ctx.World->OriginLocation);
			const FVector EndUe = Contact.EndAbsoluteCm - Origin;
			const bool bIndoors = Contact.bHasSweep
				? Streamer->DoesSegmentIntersectAnyEnvCell(Contact.StartAbsoluteCm - Origin, EndUe)
				: Streamer->IsInAnyEnvCell(EndUe);
			if (bIndoors)
			{
				continue;
			}
		}
		const FVector2D AbsoluteCm(Contact.EndAbsoluteCm.X, Contact.EndAbsoluteCm.Y);
		const float WorldX = AbsoluteCm.X / AcUtil::AcToUe;
		const float WorldY = -AbsoluteCm.Y / AcUtil::AcToUe;
		const float U = WorldX / SpanM - static_cast<float>(SnowMinBlockX) / AcSurfaceResponsePrivate::SnowWindowBlocks;
		const float V = WorldY / SpanM - static_cast<float>(SnowMinBlockY) / AcSurfaceResponsePrivate::SnowWindowBlocks;
		if (U < 0.0f || U > 1.0f || V < 0.0f || V > 1.0f) { continue; }
		const float RadiusUv = (Contact.RadiusCm / AcUtil::AcToUe) / SpanM;
		OutTracks.Emplace(U, V, -RadiusUv * 0.85f, 0.0f);
		const FVector2D StartCm(Contact.StartAbsoluteCm.X, Contact.StartAbsoluteCm.Y);
		if (Contact.bHasSweep && !StartCm.Equals(AbsoluteCm))
		{
			JournalTrailSegment(AcSurfaceMath::DynamicHistoryKey(
				Ctx.BridgeEpoch, Contact.SourceObjectId), StartCm, AbsoluteCm,
				Contact.RadiusCm * 0.85f);
		}
	}
}

void UAcSurfaceResponseDomain::PublishSnowBuffer()
{
	if (!Streamer || !bHaveSnowAnchor) { return; }
	const float BlockCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const float SpanCm = AcSurfaceResponsePrivate::SnowWindowBlocks * BlockCm;
	const FLinearColor Scale(1.0f / SpanCm, -1.0f / SpanCm, 0.0f, 0.0f);
	const FLinearColor Offset(-static_cast<float>(SnowMinBlockX) / AcSurfaceResponsePrivate::SnowWindowBlocks,
		-static_cast<float>(SnowMinBlockY) / AcSurfaceResponsePrivate::SnowWindowBlocks, 0.0f, 0.0f);
	Streamer->SetSnowAccumulationBuffer(SnowDepthA, Scale, Offset);
}

void UAcSurfaceResponseDomain::CommitTerrainSnowWindowHistory()
{
	if (!bHaveSnowAnchor || SnowGateCpu.Num() != SnowGateResolution * SnowGateResolution)
	{
		return;
	}
	for (int32 BlockY = 0; BlockY < AcSurfaceResponsePrivate::SnowWindowBlocks; ++BlockY)
	{
		for (int32 BlockX = 0; BlockX < AcSurfaceResponsePrivate::SnowWindowBlocks; ++BlockX)
		{
			const int32 LbX = SnowMinBlockX + BlockX;
			const int32 LbY = SnowMinBlockY + BlockY;
			if (LbX < 0 || LbX > 255 || LbY < 0 || LbY > 255) { continue; }
			const uint32 Word = (static_cast<uint32>(LbX) << 8) |
				static_cast<uint32>(LbY);
			if (!Streamer || !Streamer->HasSnowGateLandblock(Word)) { continue; }
			AdvanceTerrainSnowTile(Word, BlockX, BlockY);
		}
	}
	TerrainHistoryCommitRemainder = 0.0f;
}

void UAcSurfaceResponseDomain::RebaseTerrainSnowWindowIntegrals()
{
	if (!bHaveSnowAnchor) { return; }
	for (int32 BlockY = 0; BlockY < AcSurfaceResponsePrivate::SnowWindowBlocks; ++BlockY)
	{
		for (int32 BlockX = 0; BlockX < AcSurfaceResponsePrivate::SnowWindowBlocks; ++BlockX)
		{
			const int32 LbX = SnowMinBlockX + BlockX;
			const int32 LbY = SnowMinBlockY + BlockY;
			if (LbX < 0 || LbX > 255 || LbY < 0 || LbY > 255) { continue; }
			const uint32 Word = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
			if (TerrainSnowHistoryTotalIntegral.IsValidIndex(static_cast<int32>(Word)))
			{
				TerrainSnowHistoryTotalIntegral[Word] = TerrainSnowTotalIntegral;
				TerrainSnowHistoryFallIntegral[Word] = TerrainSnowFallIntegral;
				TerrainSnowHistoryDryIntegral[Word] = TerrainSnowDryIntegral;
			}
			if (FAcTerrainSnowTile* Tile = TerrainSnowTiles.Find(Word))
			{
				Tile->TotalIntegral = TerrainSnowTotalIntegral;
				Tile->FallIntegral = TerrainSnowFallIntegral;
				Tile->DryIntegral = TerrainSnowDryIntegral;
				Tile->LastTouchedIntegral = TerrainSnowTotalIntegral;
			}
		}
	}
}

void UAcSurfaceResponseDomain::AdvanceTerrainSnowTile(uint32 LandblockWord,
	int32 WindowBlockX, int32 WindowBlockY)
{
	if (!TerrainSnowDepthHistory.IsValidIndex(static_cast<int32>(LandblockWord)) ||
		WindowBlockX < 0 || WindowBlockX >= AcSurfaceResponsePrivate::SnowWindowBlocks ||
		WindowBlockY < 0 || WindowBlockY >= AcSurfaceResponsePrivate::SnowWindowBlocks)
	{
		return;
	}
	FAcTerrainSnowTile* Tile = TerrainSnowTiles.Find(LandblockWord);
	if (!Tile)
	{
		if (TerrainSnowTiles.Num() >= MaxTerrainHistoryTiles)
		{
			uint32 OldestKey = 0;
			double OldestTouch = TNumericLimits<double>::Max();
			for (const TPair<uint32, FAcTerrainSnowTile>& Pair : TerrainSnowTiles)
			{
				const int32 X = static_cast<int32>((Pair.Key >> 8) & 0xff);
				const int32 Y = static_cast<int32>(Pair.Key & 0xff);
				const bool bInActiveWindow = bHaveSnowAnchor && X >= SnowMinBlockX &&
					X < SnowMinBlockX + AcSurfaceResponsePrivate::SnowWindowBlocks && Y >= SnowMinBlockY &&
					Y < SnowMinBlockY + AcSurfaceResponsePrivate::SnowWindowBlocks;
				if (!bInActiveWindow && Pair.Value.LastTouchedIntegral < OldestTouch)
				{
					OldestTouch = Pair.Value.LastTouchedIntegral;
					OldestKey = Pair.Key;
				}
			}
			if (OldestTouch < TNumericLimits<double>::Max()) { TerrainSnowTiles.Remove(OldestKey); }
		}
		FAcTerrainSnowTile NewTile;
		NewTile.Depth.Init(EncodeSnowDepth(TerrainSnowDepthHistory[LandblockWord]),
			TerrainHistoryTileSize * TerrainHistoryTileSize);
		NewTile.TotalIntegral = TerrainSnowHistoryTotalIntegral[LandblockWord];
		NewTile.FallIntegral = TerrainSnowHistoryFallIntegral[LandblockWord];
		NewTile.DryIntegral = TerrainSnowHistoryDryIntegral[LandblockWord];
		NewTile.LastTouchedIntegral = TerrainSnowTotalIntegral;
		Tile = &TerrainSnowTiles.Add(LandblockWord, MoveTemp(NewTile));
	}
	if (Tile->Depth.Num() != TerrainHistoryTileSize * TerrainHistoryTileSize)
	{
		Tile->Depth.Init(EncodeSnowDepth(TerrainSnowDepthHistory[LandblockWord]),
			TerrainHistoryTileSize * TerrainHistoryTileSize);
	}
	const float TotalDelta = static_cast<float>(FMath::Max(0.0,
		TerrainSnowTotalIntegral - Tile->TotalIntegral));
	const float FallDelta = static_cast<float>(FMath::Max(0.0,
		TerrainSnowFallIntegral - Tile->FallIntegral));
	const float DryDelta = static_cast<float>(FMath::Max(0.0,
		TerrainSnowDryIntegral - Tile->DryIntegral));
	// #7913: a tile last advanced before a season change splits its catch-up at each change since its
	// cursor; every span settles through the gate of the season that held during it, so a storm before
	// Winter came on cannot pour through the gate Winter opened, and the snow Winter let settle survives
	// Winter going off. The last span uses the live window gate. Without snowfall in a span its gate
	// does not matter (dry time is all the time), so no gate is built for it.
	TArray<AcSurfaceMath::SnowSeasonFence, TInlineAllocator<MaxSeasonFences>> Fences;
	for (const FAcSnowSeasonFence& Fence : SeasonFences)
	{
		if (Fence.TotalIntegral > Tile->TotalIntegral)
		{
			Fences.Add({{Fence.TotalIntegral, Fence.FallIntegral, Fence.DryIntegral}, Fence.SeasonBefore});
		}
	}
	const AcSurfaceMath::SnowIntegrals Record{Tile->TotalIntegral, Tile->FallIntegral, Tile->DryIntegral};
	const AcSurfaceMath::SnowIntegrals Now{TerrainSnowTotalIntegral, TerrainSnowFallIntegral, TerrainSnowDryIntegral};
	// Past seasons' gates for this block, built once per catch-up. A failed build leaves that gate closed:
	// its spans only melt, which can lose snow but never invents it.
	// The snow climate seasons: Default and Winter (Spring classifies as Default).
	constexpr int32 SeasonCount = static_cast<int32>(EAcSeason::Winter) + 1;
	TArray<uint8> PastGates[SeasonCount];
	AcSurfaceMath::SnowIntegrals From = Record;
	for (const AcSurfaceMath::SnowSeasonFence& Fence : Fences)
	{
		const bool bSnowed = AcSurfaceMath::IntegralSpanBetween(Record.Fall, From.Fall, Fence.At.Fall) > 0.0;
		TArray<uint8>& PastGate = PastGates[FMath::Min<int32>(Fence.SeasonBefore, SeasonCount - 1)];
		if (bSnowed && Fence.SeasonBefore != SnowGateSeason && PastGate.IsEmpty() && Streamer)
		{
			if (!Streamer->BuildSeasonSnowGate(LandblockWord, 0, SnowGateTexelsPerBlock, Fence.SeasonBefore,
					LastSnowClimateOverride, PastGate) ||
				PastGate.Num() != SnowGateTexelsPerBlock * SnowGateTexelsPerBlock)
			{
				PastGate.Reset();
			}
		}
		From = Fence.At;
	}
	float DepthSum = 0.0f;
	for (int32 Y = 0; Y < TerrainHistoryTileSize; ++Y)
	{
		const int32 GateY = WindowBlockY * SnowGateTexelsPerBlock +
			((Y * 2 + 1) * SnowGateTexelsPerBlock) / (TerrainHistoryTileSize * 2);
		for (int32 X = 0; X < TerrainHistoryTileSize; ++X)
		{
			const int32 GateX = WindowBlockX * SnowGateTexelsPerBlock +
				((X * 2 + 1) * SnowGateTexelsPerBlock) / (TerrainHistoryTileSize * 2);
			const float Gate = static_cast<float>(SnowGateCpu[
				GateY * SnowGateResolution + GateX]) / 255.0f;
			const int32 TileIndex = AcSurfaceMath::HistoryTileIndex(
				X, Y, TerrainHistoryTileSize);
			float Depth = 0.0f;
			if (!Fences.IsEmpty())
			{
				const int32 BlockIndex = (GateY - WindowBlockY * SnowGateTexelsPerBlock) * SnowGateTexelsPerBlock +
					(GateX - WindowBlockX * SnowGateTexelsPerBlock);
				Depth = AcSurfaceMath::AdvanceSnowDepthAcrossFences(DecodeSnowDepth(Tile->Depth[TileIndex]), Record,
					Fences.GetData(), Fences.Num(), Now, SnowGateSeason, [&](uint8 SpanSeason)
					{
						if (SpanSeason == SnowGateSeason) { return Gate; }
						const TArray<uint8>& PastGate = PastGates[FMath::Min<int32>(SpanSeason, SeasonCount - 1)];
						return PastGate.IsValidIndex(BlockIndex) ? static_cast<float>(PastGate[BlockIndex]) / 255.0f : 0.0f;
					});
			}
			else
			{
				Depth = AcSurfaceMath::AdvanceSnowDepthIntegrals(
					DecodeSnowDepth(Tile->Depth[TileIndex]), Gate, TotalDelta, FallDelta, DryDelta);
			}
			Tile->Depth[TileIndex] = EncodeSnowDepth(Depth);
			DepthSum += Depth;
		}
	}
	Tile->TotalIntegral = TerrainSnowTotalIntegral;
	Tile->FallIntegral = TerrainSnowFallIntegral;
	Tile->DryIntegral = TerrainSnowDryIntegral;
	Tile->LastTouchedIntegral = TerrainSnowTotalIntegral;
	TerrainSnowDepthHistory[LandblockWord] = DepthSum /
		static_cast<float>(TerrainHistoryTileSize * TerrainHistoryTileSize);
	TerrainSnowHistoryTotalIntegral[LandblockWord] = TerrainSnowTotalIntegral;
	TerrainSnowHistoryFallIntegral[LandblockWord] = TerrainSnowFallIntegral;
	TerrainSnowHistoryDryIntegral[LandblockWord] = TerrainSnowDryIntegral;
}

void UAcSurfaceResponseDomain::UploadTerrainSnowHistorySeed()
{
	if (!SnowHistorySeed || !SnowHistorySeed->GetPlatformData() ||
		SnowHistorySeed->GetPlatformData()->Mips.IsEmpty())
	{
		return;
	}
	FTexture2DMipMap& Mip = SnowHistorySeed->GetPlatformData()->Mips[0];
	uint8* Pixels = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	if (!Pixels) { Mip.BulkData.Unlock(); return; }
	float UpperBound = 0.0f;
	for (int32 Y = 0; Y < SnowHistoryResolution; ++Y)
	{
		const int32 BlockY = Y / TerrainHistoryTileSize;
		const int32 TileY = Y - BlockY * TerrainHistoryTileSize;
		for (int32 X = 0; X < SnowHistoryResolution; ++X)
		{
			const int32 BlockX = X / TerrainHistoryTileSize;
			const int32 TileX = X - BlockX * TerrainHistoryTileSize;
			const int32 LbX = SnowMinBlockX + BlockX;
			const int32 LbY = SnowMinBlockY + BlockY;
			float Depth = 0.0f;
			if (LbX >= 0 && LbX <= 255 && LbY >= 0 && LbY <= 255)
			{
				const uint32 Word = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
				if (const FAcTerrainSnowTile* Tile = TerrainSnowTiles.Find(Word);
					Tile && Tile->Depth.Num() == TerrainHistoryTileSize * TerrainHistoryTileSize)
				{
					Depth = DecodeSnowDepth(Tile->Depth[AcSurfaceMath::HistoryTileIndex(
						TileX, TileY, TerrainHistoryTileSize)]);
				}
				else if (TerrainSnowDepthHistory.IsValidIndex(static_cast<int32>(Word)))
				{
					Depth = TerrainSnowDepthHistory[Word];
				}
			}
			UpperBound = FMath::Max(UpperBound, Depth);
			Pixels[Y * SnowHistoryResolution + X] = EncodeSnowDepth(Depth);
		}
	}
	Mip.BulkData.Unlock();
	SnowHistorySeed->UpdateResource();
	// Preserve the theoretical bound for adjacent overlap. The 32x32 durable tile is sampled and
	// quantized, so using it to lower the bound could put a still-snowy overlap region to sleep.
	SnowDepthUpperBound = FMath::Max(SnowDepthUpperBound, UpperBound);
}

float UAcSurfaceResponseDomain::RestoreTerrainSnowHistory(uint32 LandblockWord)
{
	return TerrainSnowDepthHistory.IsValidIndex(static_cast<int32>(LandblockWord))
		? TerrainSnowDepthHistory[LandblockWord] : 0.0f;
}

bool UAcSurfaceResponseDomain::IsLandblockInAnchoredSnowWindow(uint32 LandblockWord) const
{
	if (!bHaveSnowAnchor)
	{
		return false;
	}
	const int32 LbX = static_cast<int32>((LandblockWord >> 8) & 0xff);
	const int32 LbY = static_cast<int32>(LandblockWord & 0xff);
	return LbX >= SnowMinBlockX && LbX < SnowMinBlockX + AcSurfaceResponsePrivate::SnowWindowBlocks &&
		LbY >= SnowMinBlockY && LbY < SnowMinBlockY + AcSurfaceResponsePrivate::SnowWindowBlocks;
}

float UAcSurfaceResponseDomain::SampleTerrainSnowHistory(uint32 LandblockWord,
	const FVector& AcLocalOrigin) const
{
	if (const FAcTerrainSnowTile* Tile = TerrainSnowTiles.Find(LandblockWord);
		Tile && Tile->Depth.Num() == TerrainHistoryTileSize * TerrainHistoryTileSize)
	{
		const int32 X = FMath::Clamp(FMath::FloorToInt(
			AcLocalOrigin.X / AcUtil::AcLandblockMeters * TerrainHistoryTileSize),
			0, TerrainHistoryTileSize - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt(
			AcLocalOrigin.Y / AcUtil::AcLandblockMeters * TerrainHistoryTileSize),
			0, TerrainHistoryTileSize - 1);
		return DecodeSnowDepth(Tile->Depth[AcSurfaceMath::HistoryTileIndex(
			X, Y, TerrainHistoryTileSize)]);
	}
	return TerrainSnowDepthHistory.IsValidIndex(static_cast<int32>(LandblockWord))
		? TerrainSnowDepthHistory[LandblockWord] : 0.0f;
}

float UAcSurfaceResponseDomain::SampleDrawnTerrainSnowDepth(uint32 LandblockWord,
	const FVector& AcLocalOrigin) const
{
	const bool bInWindow = IsLandblockInAnchoredSnowWindow(LandblockWord);
	const float HistoryDepthM = (bSnowGroundBufferTier && bInWindow)
		? SampleTerrainSnowHistory(LandblockWord, AcLocalOrigin) : 0.0f;
	return AcSurfaceResponsePrivate::ResolveDrawnTerrainSnowDepth(
		bSnowGroundBufferTier, static_cast<bool>(SnowDepthA), bSnowSimulationAwake,
		bInWindow, SnowDepthUpperBound, SnowCoverDepth, HistoryDepthM);
}

void UAcSurfaceResponseDomain::ResetSnow()
{
	if (WinterFootprints)
	{
		WinterFootprints->Clear();
		WinterFootprints = nullptr;
	}
	CommitTerrainSnowWindowHistory();
	PendingPlayerFootContacts.Reset();
	LastSnowContactSourceEpoch = {};
	LastSnowContactGeneration = 0;
	bHaveLastCommittedTrackL = false;
	bHaveLastCommittedTrackR = false;
	// ClearDrivers can run every stalled/out-of-world tick. Once the first reset has cleared the
	// active window, avoid enqueueing two redundant render-target clears every frame.
	if (!bHaveSnowAnchor && SnowStepRemainder <= 0.0f && SnowCoverDepth <= 0.0f &&
		SnowDepthUpperBound <= 0.0f) { return; }
	if (UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		if (SnowDepthA) { UKismetRenderingLibrary::ClearRenderTarget2D(World, SnowDepthA, FLinearColor::Black); }
		if (SnowDepthB) { UKismetRenderingLibrary::ClearRenderTarget2D(World, SnowDepthB, FLinearColor::Black); }
	}
	SnowStepRemainder = 0.0f;
	TerrainHistoryCommitRemainder = 0.0f;
	SnowCoverDepth = 0.0f;
	SnowDepthUpperBound = 0.0f;
	SnowGateCpu.Reset();
	bHaveSnowAnchor = false;
	bSnowSimulationAwake = false;
}

void UAcSurfaceResponseDomain::ClearSnowHistoryForTesting()
{
	ResetSnow();
	const int32 TerrainCount = TerrainSnowDepthHistory.Num();
	TerrainSnowDepthHistory.Init(0.0f, TerrainCount);
	TerrainSnowHistoryTotalIntegral.Init(TerrainSnowTotalIntegral, TerrainCount);
	TerrainSnowHistoryFallIntegral.Init(TerrainSnowFallIntegral, TerrainCount);
	TerrainSnowHistoryDryIntegral.Init(TerrainSnowDryIntegral, TerrainCount);
	TerrainSnowTiles.Reset();
	StaticSnowHistory.Reset();
	StaticInactiveQueue.Reset();
	StaticInactiveHead = 0;
	StaticUpdateCursor = 0;
	DynamicSnowHistory.Reset();
	ActiveDynamicSnowKeys.Reset();
	DynamicInactiveQueue.Reset();
	DynamicInactiveHead = 0;
	DynamicUpdateRemainder = 0.0f;
	bDynamicHistoryIndoors = false;
	TrailHistory.Reset();
	if (CharacterPresentation)
	{
		CharacterPresentation->ClearDynamicSurfaceSnowHistory();
		CharacterPresentation->SetDynamicSurfaceWeatherEnabled(true);
	}
}
