// ============================================================================
// AcObjectMirror surface and part composition (issue #524 responsibility split)
// ============================================================================

#include "AcCharacterPresentationDomain.h"
#include "AcCharacterTextureRemaps.h"
#include "AcDomainProfile.h"
#include "AcRecolorMaterialCache.h"
#include "AcRuntimeTexture.h"
#include "AcPartFollowerComponent.h"
#include "AcRestoredOutfits.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcParticles.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcEffectsDomain.h"
#include "AcWorldStreamer.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "Util/AcSurfaceMath.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Components/StaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"
#include "RenderUtils.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

#include "AcBridgeLog.h"

using AcUtil::AcToUe;

// Match the cache's quantized response class exactly.
static constexpr float DynamicSurfaceResponseStrength = 166.0f / 255.0f;

static bool HasCharacterPartFollowers(const AActor* Actor, const UMeshComponent* Leader)
{
	if (Actor == nullptr) { return false; }
	for (const UActorComponent* Component : Actor->GetComponents())
	{
		if (Cast<UAcPartFollowerComponent>(Component) != nullptr && Component != Leader)
		{
			return true;
		}
	}
	return false;
}

// The landblock a mirrored actor stands in, as its coverage is keyed.
static uint32 SurfaceWeatherBlock(const AActor& Actor)
{
	const UWorld* World = Actor.GetWorld();
	const FVector AbsoluteCm = Actor.GetActorLocation() + (World ? FVector(World->OriginLocation) : FVector::ZeroVector);
	const float BlockCm = AcUtil::AcLandblockMeters * AcToUe;
	const int32 LbX = FMath::Clamp(FMath::FloorToInt(AbsoluteCm.X / BlockCm), 0, 255);
	const int32 LbY = FMath::Clamp(FMath::FloorToInt(-AbsoluteCm.Y / BlockCm), 0, 255);
	return (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
}

// Order-independent identity of the mesh components a wrap covers (#2770). A presentation part added
// later (a shop sign, an authored prop's parts) changes it, and so does a static mesh the mirror
// re-resolved (#2785), whose fresh finishes need wrapping too.
static uint32 SurfaceWeatherComponents(const AActor& Actor)
{
	uint32 Components = 0;
	for (const UActorComponent* Component : Actor.GetComponents())
	{
		if (Cast<UMeshComponent>(Component) && !Component->IsA<UAcParticlePrimitive>())
		{
			uint32 Identity = GetTypeHash(Component);
			if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component))
			{
				Identity = HashCombine(Identity, GetTypeHash(Static->GetStaticMesh()));
			}
			Components += Identity + 1;
		}
	}
	return Components;
}

static int32 OutdoorSnowMode(const FAcActorMirrorState& State)
{
	if (State.bHasSurfaceSnowHistory)
	{
		return State.SurfaceSnowHistoryMode;
	}
	return State.bInInteriorCell ? 0 : 1;
}

void UAcCharacterPresentationDomain::RefreshSurfaceWeatherMaterials(UAcWorldStreamer& Streamer)
{
	if (Mirror == nullptr) { return; }
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Mirror->GetMirroredActors())
	{
		AActor* Actor = Pair.Value.Get();
		if (Actor == nullptr) { continue; }
		if (FAcActorMirrorState* State = PresentationStates.Find(Pair.Key))
		{
			const uint32 Word = SurfaceWeatherBlock(*Actor);
			const uint32 Components = SurfaceWeatherComponents(*Actor);
			if (State->AppliedSurfaceWeatherBlock.IsSet() &&
				State->AppliedSurfaceWeatherBlock.GetValue() == Word &&
				State->AppliedSurfaceWeatherComponents == Components)
			{
				continue;
			}
			const bool bHasCoverageHeight = Streamer.HasSurfaceCoverageHeight(Word);
			State->bSurfaceSnowUseCoverageHeight = bHasCoverageHeight;
			WrapMirroredSurfaceWeather(Streamer, *Actor, Pair.Key, Word,
				State->ItemMaterialType, State->ItemMaterialFlags);
			const bool bSheltered = State->bHasSurfaceSnowHistory
				? State->bSurfaceSnowSheltered : State->bInInteriorCell;
			const float History = State->bHasSurfaceSnowHistory ? State->SurfaceSnowHistory : 0.0f;
			ApplyDynamicSurfaceWeatherState(*Actor, OutdoorSnowMode(*State),
				bSheltered, History, bHasCoverageHeight);
			State->AppliedSurfaceWeatherBlock = Word;
			State->AppliedSurfaceWeatherComponents = Components;
		}
		else if (FStaticSurfaceWeatherState* Static = StaticSurfaceWeatherStates.Find(Pair.Key))
		{
			// A mirrored static object (a keg, a sign, a dropped item) takes the same dynamic
			// response as a skeletal mirror, keyed on the landblock it stands in (#2785).
			const uint32 Word = SurfaceWeatherBlock(*Actor);
			const uint32 Components = SurfaceWeatherComponents(*Actor);
			if (Static->AppliedBlock.IsSet() && Static->AppliedBlock.GetValue() == Word &&
				Static->AppliedComponents == Components)
			{
				continue;
			}
			const bool bHasCoverageHeight = Streamer.HasSurfaceCoverageHeight(Word);
			Static->bHasCoverageHeight = bHasCoverageHeight;
			WrapMirroredSurfaceWeather(Streamer, *Actor, Pair.Key, Word,
				Static->ItemMaterialType, Static->ItemMaterialFlags);
			ApplyDynamicSurfaceWeatherState(*Actor, Static->bInInteriorCell ? 0 : 1,
				Static->bInInteriorCell, 0.0f, bHasCoverageHeight);
			Static->AppliedBlock = Word;
			Static->AppliedComponents = Components;
		}
	}
}

void UAcCharacterPresentationDomain::WrapMirroredSurfaceWeather(UAcWorldStreamer& Streamer, AActor& Actor,
	uint32 ObjectId, uint32 Word, uint32 MaterialType, uint32 MaterialFlags)
{
	for (UActorComponent* Component : Actor.GetComponents().Array())
	{
		UMeshComponent* Mesh = Cast<UMeshComponent>(Component);
		if (!Mesh || Mesh->IsA<UAcParticlePrimitive>()) { continue; }
		// Runtime followers do not yet carry contained-item material identity.
		const UAcPartFollowerComponent* Follower = Cast<UAcPartFollowerComponent>(Mesh);
		const bool bFollower = Follower && Follower->SlotIndex != INDEX_NONE;
		Streamer.ApplySurfaceWeatherMaterials(Mesh, Word, DynamicSurfaceResponseStrength, 0,
			0, bFollower ? 0 : MaterialType, bFollower ? 0 : MaterialFlags, ObjectId);
		// What the streamer could not wrap (a follower's cached runtime material) is still the cache's shared
		// instance: this actor's weather goes on a copy of its own (#7384).
		Streamer.OwnSharedSurfaceWeatherMaterials(*Mesh, Actor);
	}
}

// A shared cached instance with the weather stage on one of Actor's slots: one actor's weather must not be written
// on it (every actor wearing it would take it), so the actor's wrap gives it a copy of its own first (#7384).
static bool IsSharedWeatherMaterial(const UMaterialInstanceDynamic& Material, const AActor& Actor)
{
	float Mode = 0.0f;
	return !UAcWorldStreamer::IsComponentOwnedMaterial(&Material) &&
		!UAcWorldStreamer::IsActorSurfaceWeatherMaterial(Material, Actor) &&
		Material.GetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), Mode);
}

static void WriteDynamicSurfaceWeatherParameters(UMaterialInstanceDynamic& Material,
	const AcSurfaceMath::DynamicActorWeatherPresentation& Presentation)
{
	Material.SetScalarParameterValue(TEXT("SurfaceResponseStrength"), Presentation.ResponseStrength);
	Material.SetScalarParameterValue(TEXT("SurfaceSnowHistory"), Presentation.SnowHistory);
	Material.SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"),
		static_cast<float>(Presentation.SnowMode));
	Material.SetScalarParameterValue(TEXT("CoverageHasHeight"),
		Presentation.bUseCoverageHeight ? 1.0f : 0.0f);
}

bool UAcCharacterPresentationDomain::ApplyDynamicSurfaceWeatherState(AActor& Actor, int32 OutdoorSnowMode,
	bool bActorSheltered, float SnowHistory, bool bLandblockHasCoverageHeight, bool* bOutWroteAny)
{
	bool bSharedLeft = false;
	bool bWroteAny = false;
	const AcSurfaceMath::DynamicActorWeatherPresentation Presentation =
		AcSurfaceMath::ResolveDynamicActorWeather(
			bDynamicSurfaceWeatherEnabled, bActorSheltered, SnowHistory,
			OutdoorSnowMode, DynamicSurfaceResponseStrength, bLandblockHasCoverageHeight);
	for (UActorComponent* Component : Actor.GetComponents().Array())
	{
		UMeshComponent* Mesh = Cast<UMeshComponent>(Component);
		if (!Mesh || Mesh->IsA<UAcParticlePrimitive>()) { continue; }
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			// An owner's own MID carries the response it bound (a banner's scaled authored strength), and a
			// shared cached one is every actor's: only this actor's own are written (#7384).
			UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot));
			if (!MID) { continue; }
			// A slot wearing a live dissolve/translucency override (e.g. a Diamond Golem's DissolveFront
			// MID) is actor-private and owned by UAcEffectsDomain, not a shared cached instance (#9062).
			// Write to both its underlying actor-owned material (so it stays current if the fade ends)
			// and the live dissolve MID itself so snow/wetness updates smoothly without re-wrapping.
			UMaterialInterface* Stable = Effects
				? Effects->ResolveDissolveOriginal(MID)
				: UAcEffectsDomain::ResolveStableMaterial(&Actor, MID);
			if (Stable != MID)
			{
				if (!Stable) { continue; }
				UMaterialInstanceDynamic* StableMID = Cast<UMaterialInstanceDynamic>(Stable);
				if (StableMID && UAcWorldStreamer::IsActorSurfaceWeatherMaterial(*StableMID, Actor))
				{
					WriteDynamicSurfaceWeatherParameters(*StableMID, Presentation);
					WriteDynamicSurfaceWeatherParameters(*MID, Presentation);
					bWroteAny = true;
				}
				else if (StableMID && IsSharedWeatherMaterial(*StableMID, Actor))
				{
					WriteDynamicSurfaceWeatherParameters(*MID, Presentation);
					bSharedLeft = true;
				}
				continue;
			}
			if (UAcWorldStreamer::IsActorSurfaceWeatherMaterial(*MID, Actor))
			{
				WriteDynamicSurfaceWeatherParameters(*MID, Presentation);
				bWroteAny = true;
			}
			else if (IsSharedWeatherMaterial(*MID, Actor))
			{
				bSharedLeft = true;
			}
		}
	}
	if (bOutWroteAny)
	{
		*bOutWroteAny = bWroteAny;
	}
	return bSharedLeft;
}

void UAcCharacterPresentationDomain::TrackStaticSurfaceWeather(const FAcCoherentPresentationFrameV1& Presentation)
{
	if (Mirror == nullptr) { return; }
	TSet<uint32> Seen;
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Presentation.Objects)
	{
		const AcObject& Object = Published.Object;
		if (Object.cell_id == 0 || !Cast<AStaticMeshActor>(Mirror->FindMirroredActor(Object.object_id)))
		{
			continue;
		}
		Seen.Add(Object.object_id);
		FStaticSurfaceWeatherState& State = StaticSurfaceWeatherStates.FindOrAdd(Object.object_id);
		const bool bInterior = AcSurfaceMath::IsInteriorEnvCell(Object.cell_id);
		if (State.ItemMaterialType != Object.item_material_type ||
			State.ItemMaterialFlags != Object.material_flags ||
			State.bInInteriorCell != bInterior)
		{
			State.ItemMaterialType = Object.item_material_type;
			State.ItemMaterialFlags = Object.material_flags;
			State.bInInteriorCell = bInterior;
			State.AppliedBlock.Reset();
		}
	}
	for (auto Iterator = StaticSurfaceWeatherStates.CreateIterator(); Iterator; ++Iterator)
	{
		if (!Seen.Contains(Iterator.Key())) { Iterator.RemoveCurrent(); }
	}
}

void UAcCharacterPresentationDomain::SetDynamicSurfaceWeatherEnabled(bool bEnabled)
{
	if (bDynamicSurfaceWeatherEnabled == bEnabled) { return; }
	bDynamicSurfaceWeatherEnabled = bEnabled;
	if (Mirror == nullptr) { return; }
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Mirror->GetMirroredActors())
	{
		AActor* Actor = Pair.Value.Get();
		if (!Actor) { continue; }
		// A shared instance left on an actor sends it through its wrap again, which gives it a copy of its own.
		if (FAcActorMirrorState* State = PresentationStates.Find(Pair.Key))
		{
			const bool bSheltered = State->bHasSurfaceSnowHistory
				? State->bSurfaceSnowSheltered : State->bInInteriorCell;
			const float History = State->bHasSurfaceSnowHistory ? State->SurfaceSnowHistory : 0.0f;
			if (ApplyDynamicSurfaceWeatherState(*Actor, OutdoorSnowMode(*State),
				bSheltered, History, State->bSurfaceSnowUseCoverageHeight))
			{
				State->AppliedSurfaceWeatherBlock.Reset();
			}
		}
		else if (FStaticSurfaceWeatherState* Static = StaticSurfaceWeatherStates.Find(Pair.Key))
		{
			if (ApplyDynamicSurfaceWeatherState(*Actor, Static->bInInteriorCell ? 0 : 1,
				Static->bInInteriorCell, 0.0f, Static->bHasCoverageHeight))
			{
				Static->AppliedBlock.Reset();
			}
		}
	}
}

bool UAcCharacterPresentationDomain::SetDynamicSurfaceSnowHistory(uint32 ObjectId, float History, uint8 Mode,
	bool bSheltered, bool bLandblockHasCoverageHeight)
{
	AActor* Actor = Mirror ? Mirror->FindMirroredActor(ObjectId) : nullptr;
	if (!Actor) { return false; }
	const float ClampedHistory = FMath::Clamp(History, 0.0f, 1.0f);
	const uint8 ClampedMode = static_cast<uint8>(FMath::Clamp<int32>(Mode, 0, 2));
	FAcActorMirrorState* State = PresentationStates.Find(ObjectId);
	if (!State) { return false; }
	State->SurfaceSnowHistory = ClampedHistory;
	State->SurfaceSnowHistoryMode = ClampedMode;
	State->bSurfaceSnowSheltered = bSheltered;
	State->bSurfaceSnowUseCoverageHeight = bLandblockHasCoverageHeight;
	State->bHasSurfaceSnowHistory = true;
	bool bWrote = false;
	if (ApplyDynamicSurfaceWeatherState(*Actor, ClampedMode, bSheltered, ClampedHistory,
		bLandblockHasCoverageHeight, &bWrote))
	{
		// Its wrap gives it a copy of its own and writes the history kept above on it.
		State->AppliedSurfaceWeatherBlock.Reset();
	}
	return bWrote;
}

void UAcCharacterPresentationDomain::ClearDynamicSurfaceSnowHistory()
{
	for (TPair<uint32, FAcActorMirrorState>& Pair : PresentationStates)
	{
		Pair.Value.bHasSurfaceSnowHistory = false;
		Pair.Value.SurfaceSnowHistory = 0.0f;
		Pair.Value.SurfaceSnowHistoryMode = 1;
		Pair.Value.bSurfaceSnowSheltered = false;
	}
}

void UAcCharacterPresentationDomain::ResetPartComposition(AActor* Actor, bool bDestroyFollowers)
{
	const ASkeletalMeshActor* SkA = Cast<ASkeletalMeshActor>(Actor);
	if (SkA == nullptr)
	{
		return;
	}
	USkeletalMeshComponent* Leader = SkA->GetSkeletalMeshComponent();
	if (Leader == nullptr)
	{
		return;
	}
	// A runtime-rig mesh swap (bDestroyFollowers == false) keeps the followers: the swap is to a new motion
	// of the SAME setup with the SAME part swaps, so ApplyRuntimeRigComposition rebinds each follower to the
	// new mesh's Part%02d bone and reconciles the set. Destroying them here opens a window -- the base bones
	// stay hidden (SetSkeletalMesh retains bone visibility at equal bone count) while the freshly recreated
	// followers have not yet registered/rendered -- in which the whole body disappears mid-transition.
	if (bDestroyFollowers)
	{
		TArray<UAcPartFollowerComponent*, TInlineAllocator<40>> Stale;
		for (UActorComponent* C : Actor->GetComponents())
		{
			if (UAcPartFollowerComponent* MC = Cast<UAcPartFollowerComponent>(C))
			{
				Stale.Add(MC);
			}
		}
		for (UAcPartFollowerComponent* MC : Stale)
		{
			MC->DestroyComponent();
		}
	}
	Leader->SetVisibility(true, /*bPropagateToChildren=*/false);
	Leader->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
}

void UAcCharacterPresentationDomain::ResetCharacterCustomization(
	AActor* Actor, FAcActorMirrorState& State)
{
	ResetPartComposition(Actor);
	if (ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor))
	{
		if (USkeletalMeshComponent* Mesh = SkeletalActor->GetSkeletalMeshComponent())
		{
			if (USkeletalMesh* Asset = Mesh->GetSkeletalMeshAsset())
			{
				const TArray<FSkeletalMaterial>& Materials = Asset->GetMaterials();
				for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
				{
					Mesh->SetMaterial(Slot, Materials[Slot].MaterialInterface);
				}
			}
		}
	}
	State.AppliedSurfaceWeatherBlock.Reset();
}

void UAcCharacterPresentationDomain::ApplyNoDrawVisibility(
	AActor* Actor, UMeshComponent* Leader, bool bNoDraw, FAcActorMirrorState& State)
{
	if (Actor == nullptr) { return; }
	if (bNoDraw)
	{
		if (!State.bHidden) { State.NoDrawHidden.Reset(); }
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (UMeshComponent* Mesh = Cast<UMeshComponent>(Component);
				Mesh != nullptr && Mesh->GetVisibleFlag())
			{
				Mesh->SetVisibility(false, false);
				State.NoDrawHidden.AddUnique(Mesh);
			}
		}
	}
	else if (State.bHidden)
	{
		const bool bHasFollowers = HasCharacterPartFollowers(Actor, Leader);
		for (const TWeakObjectPtr<UMeshComponent>& WeakMesh : State.NoDrawHidden)
		{
			if (UMeshComponent* Mesh = WeakMesh.Get(); Mesh != nullptr &&
				(!bHasFollowers || Mesh != Leader))
			{
				Mesh->SetVisibility(true, false);
			}
		}
		State.NoDrawHidden.Reset();
	}
	State.bHidden = bNoDraw;
}

namespace
{
	void ExpandRuntimePalettePixels(TConstArrayView<uint16> Indices, const uint32* Colors,
		uint32 NumColors, bool bClipmap, bool bInvAlpha, TArrayView<FColor> Dest)
	{
		check(Colors != nullptr && NumColors > 0 && Dest.Num() == Indices.Num());
		// Retail's clip-map decode (ImgTex::CopyIntoData, 0x53F9C0) clears every palette index
		// below 8, as datpipe's ClipMapAlpha does for the flattened ACTX.
		constexpr uint32 ClipMapKeyIndexLimit = 8;
		const uint32 MaxColor = FMath::Min<uint32>(NumColors, AC_PALETTE_MAX_COLORS);
		const auto Convert = [bClipmap, bInvAlpha](uint32 Argb, uint32 Index)
		{
			uint8 Alpha = bClipmap ? (Index < ClipMapKeyIndexLimit ? 0 : 170) : static_cast<uint8>(Argb >> 24);
			if (bInvAlpha) { Alpha = static_cast<uint8>(255 - Alpha); }
			return FColor(static_cast<uint8>(Argb >> 16), static_cast<uint8>(Argb >> 8),
				static_cast<uint8>(Argb), Alpha);
		};
		// Palette alpha/clipmap conversion depends on the color index, not the pixel.
		// Do it once per color, then write one packed BGRA value per pixel.
		FColor Palette[AC_PALETTE_MAX_COLORS];
		for (uint32 Index = 0; Index < MaxColor; ++Index)
		{
			Palette[Index] = Convert(Colors[Index], Index);
		}
		// Invalid indices clamp their COLOR to the last entry, but keep their own index for cutout
		// alpha -- important when the palette is shorter than the key range.
		const FColor KeyedOverflow = Convert(Colors[MaxColor - 1], 0);
		const FColor Overflow = Convert(Colors[MaxColor - 1], ClipMapKeyIndexLimit);
		const uint16* Source = Indices.GetData();
		FColor* Target = Dest.GetData();
		for (int32 Pixel = 0; Pixel < Indices.Num(); ++Pixel)
		{
			const uint16 Index = Source[Pixel];
			Target[Pixel] = Index < MaxColor ? Palette[Index]
				: Index < ClipMapKeyIndexLimit ? KeyedOverflow : Overflow;
		}
	}
}

static UTexture2D* BuildMipmappedPaletteTexture(
	const FAcRuntimePaletteIndexMap& Map, const uint32* Colors, uint32 NumColors)
{
	constexpr int32 ColorBytes = sizeof(FColor);
	constexpr int32 HalfIntensitySum = 2 * MAX_uint8;
	if (Map.Indices.Num() > MAX_int32 / ColorBytes)
	{
		return nullptr;
	}
	FAcRuntimeTextureData Data;
	Data.Width = Map.Width;
	Data.Height = Map.Height;
	Data.bSrgb = true;
	FAcRuntimeTextureMipData& Top = Data.Mips.AddDefaulted_GetRef();
	Top.Width = Map.Width;
	Top.Height = Map.Height;
	Top.Bytes.SetNumUninitialized(Map.Indices.Num() * ColorBytes);
	ExpandRuntimePalettePixels(Map.Indices, Colors, NumColors, false, false,
		MakeArrayView(reinterpret_cast<FColor*>(Top.Bytes.GetData()), Map.Indices.Num()));
	while (Data.Mips.Last().Width > 1 || Data.Mips.Last().Height > 1)
	{
		const FAcRuntimeTextureMipData& Source = Data.Mips.Last();
		FAcRuntimeTextureMipData Next;
		Next.Width = FMath::Max(1, Source.Width / 2);
		Next.Height = FMath::Max(1, Source.Height / 2);
		Next.Bytes.SetNumUninitialized(Next.Width * Next.Height * ColorBytes);
		for (int32 Y = 0; Y < Next.Height; ++Y)
		{
			const uint8* Upper = Source.Bytes.GetData() + 2 * Y * Source.Width * ColorBytes;
			const uint8* Lower = Upper + (Source.Height > 1 ? Source.Width * ColorBytes : 0);
			uint8* Target = Next.Bytes.GetData() + Y * Next.Width * ColorBytes;
			for (int32 X = 0; X < Next.Width; ++X)
			{
				const int32 Left = 2 * X * ColorBytes;
				const int32 Right = Left + (Source.Width > 1 ? ColorBytes : 0);
				for (int32 Channel = 0; Channel < ColorBytes; ++Channel)
				{
					const int32 Sum = Upper[Left + Channel] + Upper[Right + Channel] +
						Lower[Left + Channel] + Lower[Right + Channel];
					// The sampled retail byte mips round ties down except at half intensity.
					const int32 RoundingOffset = Sum == HalfIntensitySum ? 2 : 1;
					Target[X * ColorBytes + Channel] = static_cast<uint8>((Sum + RoundingOffset) / 4);
				}
			}
		}
		Data.Mips.Add(MoveTemp(Next));
	}
	FString Error;
	return FAcRuntimeTexture::CreateTransient(Data, Error);
}

// Rebuild a section's surface texture from its per-pixel palette indices and a LIVE composed
// palette (AcPalette.colors, already post-subpalette). This is the CPU-side analogue of the cooked
// M_AcPaletteLUT shader, which does not exist in a zero-cook build. The index buffer was baked in
// the flattened-ACTX pixel order (see datpipe EncodePaletteIndexMap), so the result drops in as a
// BaseColor replacement under identical UVs. Clipmap surfaces derive cut-out alpha from indices
// below 8 exactly as the datpipe DecodeIndexed(clipMap) path does; inverted-alpha surfaces
// invert the palette alpha to match the flattened ACTX's Encode(invertAlpha) step.
static bool ExpandRecolorPixels(const FAcRuntimePaletteIndexMap& Map, const uint32* Colors, uint32 NumColors,
	bool bClipmap, bool bInvAlpha, TArray<FColor>& OutPixels)
{
	if (Map.Width <= 0 || Map.Height <= 0 ||
		Map.Indices.Num() != Map.Width * Map.Height || Colors == nullptr || NumColors == 0)
	{
		return false;
	}
	OutPixels.SetNumUninitialized(Map.Indices.Num());
	ExpandRuntimePalettePixels(Map.Indices, Colors, NumColors, bClipmap, bInvAlpha, OutPixels);
	return true;
}

UTexture2D* BuildRuntimeRecolorTexturePixels(
	const FAcRuntimePaletteIndexMap& Map, const uint32* Colors, uint32 NumColors,
	bool bClipmap, bool bInvAlpha, bool bGenerateLinearMips, const FAcTextureBorderClamp& BorderClamp)
{
	if (bGenerateLinearMips && !bClipmap && !bInvAlpha && Colors != nullptr && NumColors > 0 &&
		Map.Width > 0 && Map.Height > 0 && Map.Indices.Num() == Map.Width * Map.Height &&
		FMath::IsPowerOfTwo(Map.Width) && FMath::IsPowerOfTwo(Map.Height))
	{
		return BuildMipmappedPaletteTexture(Map, Colors, NumColors);
	}
	TArray<FColor> Pixels;
	return ExpandRecolorPixels(Map, Colors, NumColors, bClipmap, bInvAlpha, Pixels)
		? FAcRuntimeTexture::CreatePixels(Map.Width, Map.Height, Pixels, BorderClamp) : nullptr;
}

UAcRecolorMaterialCache& UAcCharacterPresentationDomain::GetRecolorMaterials()
{
	if (!RecolorMaterials)
	{
		RecolorMaterials = NewObject<UAcRecolorMaterialCache>(this);
	}
	return *RecolorMaterials;
}

UMaterialInstanceDynamic* UAcCharacterPresentationDomain::ResolveRuntimeRecolorMID(
	const FAcRuntimeSkeletalMaterialSlot& Slot,
	const FAcRuntimePaletteIndexMap& Map, uint32 TextureKeyId,
	const AcPalette& Pal, uint32 PalHash, UMeshComponent& Wearer)
{
	// Key by TextureKeyId (the sampled texture -- the slot's own, or an override target) so an overridden
	// slot never reuses the original texture's recolor MID, and vice versa. Include TextureVariant: two
	// slots can share a TextureSourceId but differ by palette/clipmap/inverted-alpha variant, which change
	// the flattened pixels -- keying on source alone would reuse one recolor MID for both. Include SurfaceId
	// (1:1 with the ACMB binding): the MID is built off Slot.Binding, so two surfaces sharing one texture +
	// palette but differing in blend mode / translucency / luminosity / diffuse must not share a MID.
	// Include the border clamp: one surface can cover a sleeve that wraps and a strip that does not.
	const uint64 Key = (static_cast<uint64>(TextureKeyId) << 32)
		^ (static_cast<uint64>(Slot.Binding.TextureVariant) * 0x9E3779B1u)
		^ (static_cast<uint64>(Slot.Binding.SurfaceId) * 0xC2B2AE3D27D4EB4Full)
		^ (static_cast<uint64>(PalHash) * 0x9E3779B97F4A7C15ull)
		^ (static_cast<uint64>(Slot.BorderClamp.GetKey()) * 0xD6E8FEB86659FD93ull);
	UAcRecolorMaterialCache& Cache = GetRecolorMaterials();
	UMaterialInstanceDynamic* MID = nullptr;
	if (Cache.Find(UAcRecolorMaterialCache::EKind::Recolor, Key, Wearer, MID))
	{
		return MID;   // null for a cached build failure -- don't rebuild
	}
	AcDomainProfile::FStep Step(TEXT("palette texture"));
	const bool bClipmap = (Slot.Binding.TextureVariant & (1u << 30)) != 0;
	const bool bInvAlpha = (Slot.Binding.TextureVariant & (1u << 31)) != 0;
	// Surfaces whose pixels come out the same share one texture (#9608).
	TArray<FColor> Pixels;
	UTexture2D* Texture = ExpandRecolorPixels(Map, Pal.colors, Pal.num_colors, bClipmap, bInvAlpha, Pixels)
		? Cache.FindOrCreateTexture(Map.Width, Map.Height, Pixels, Slot.BorderClamp) : nullptr;
	FAcRuntimeMaterialInstance Instance;
	FString Error;
	if (Texture != nullptr && FAcRuntimeMaterialBinding::CreateTransientWithTexture(
			Slot.Binding, Texture, Instance, Error))
	{
		MID = Instance.Material;
	}
	Cache.Add(UAcRecolorMaterialCache::EKind::Recolor, Key, Wearer, MID, Texture);   // cache even null
	return MID;
}

UMaterialInstanceDynamic* UAcCharacterPresentationDomain::ResolveRuntimeShiftMID(
	const FAcRuntimeSkeletalMaterialSlot& Slot,
	const TArray<FAcRuntimePaletteIndexMap>& OwnIndexMaps,
	uint32 RemappedTexture,
	const AcPalette& Pal, uint32 PalHash, UMeshComponent& Wearer)
{
	// Texture-map override: the dye must follow the slot's CURRENT texture. Recolor the OVERRIDE texture's
	// index map (read from the corpus), not the slot's original -- otherwise a dyed re-textured piece
	// samples the wrong palette range and renders its default color (the A2b-2b clothing bug).
	if (RemappedTexture)
	{
		const FAcRuntimePaletteIndexMap* OvMap = RuntimeContentCache != nullptr
			? RuntimeContentCache->FindRuntimePaletteIndexMap(RemappedTexture) : nullptr;
		if (OvMap == nullptr)
		{
			return nullptr;   // override target is unpaletted (solid color) -- keep the flat override MID
		}
		// Do NOT gate on OvMap->BasePaletteId == Pal.base_did. An override texture is authored against its
		// OWN default palette family (e.g. 0x040011CF), which rarely equals the live composed family
		// (0x0400007E) -- but its per-pixel indices are recolored by the LIVE composed palette regardless
		// because the composed palette is the authority. Gating on the authoring family falsely rejected dyed
		// override slots: e.g. Tirenia's abdomen (override 0x05001E4C, default family 0x040011CF) showed its
		// flat default (green) instead of the composed gold the recolor correctly produces.
		return ResolveRuntimeRecolorMID(Slot, *OvMap, RemappedTexture, Pal, PalHash, Wearer);
	}
	// No override on this slot: recolor its own baked index map.
	// Do NOT gate on OwnIndexMaps[..].BasePaletteId == Pal.base_did either. The client binds ONE
	// composed palette per CPhysicsPart (+216 shiftPal) and every palette-indexed surface on that
	// part samples it, whatever palette family the texture was authored against. An ObjDesc that
	// REPLACES the base palette (the ancient-bronze creature variants: composed family 0x0400134D
	// over body textures authored against 0x040011B8) never matches the authoring family, so the
	// gate rejected every un-overridden section and the creature rendered in its default skin,
	// with only the texture-overridden sections (which take the ungated path above) going bronze.
	// The caller already scopes a shift to its own part's slots, which is the real guard against
	// cross-part contamination; the family check added nothing on top of that.
	if (Slot.PaletteIndexMap == INDEX_NONE || !OwnIndexMaps.IsValidIndex(Slot.PaletteIndexMap))
	{
		return nullptr;
	}
	return ResolveRuntimeRecolorMID(
		Slot, OwnIndexMaps[Slot.PaletteIndexMap], Slot.Binding.TextureSourceId, Pal, PalHash, Wearer);
}

// Request a runtime content source the composition needs and say whether the composition must stay
// INCOMPLETE for it (issue #1269). An accepted request (queued, coalesced, or already resident) is
// pending. A refused one is pending too -- a budget/pin refusal, a full queue, an unconfigured
// route -- UNLESS the cache holds a current terminal failure for it (unsupported / malformed
// source): that will never produce the asset, so waiting on it would only re-run the recompose
// for nothing. A retryable refusal is retried when either cache's resident revision moves, so it is
// covered by a later commit, eviction, budget change, queue drain or reset.
//
// While a composition is being applied (ActiveComposeAwait set), each pending source is recorded: a
// queued request by its cache key, so the retry waits for that key alone (#4502); anything else
// (a refusal, or an accepted request the cache does not show as pending) asks for the revision retry.
bool UAcCharacterPresentationDomain::IsRuntimeContentPending(uint32 SourceId, bool bTextureOnly)
{
	UAcRuntimeContentCacheDomain& Cache = *RuntimeContentCache;
	const bool bAccepted = bTextureOnly
		? Cache.RequestRuntimeTexture(SourceId)
		: Cache.RequestBoundStaticMesh(SourceId);
	if (bAccepted)
	{
		if (ActiveComposeAwait)
		{
			if (Cache.IsRequestPending(SourceId, 0u))
			{
				ActiveComposeAwait->Content.AddUnique((static_cast<uint64>(SourceId) << 32));
			}
			else
			{
				ActiveComposeAwait->bRevision = true;
			}
		}
		return true;
	}
	EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
	FString Error;
	const bool bTerminal = Cache.GetRequestFailure(SourceId, 0u, Failure, Error) &&
		Failure != EAcRuntimeContentRequestFailure::BudgetPressure;
	if (!bTerminal && ActiveComposeAwait)
	{
		ActiveComposeAwait->bRevision = true;
	}
	return !bTerminal;
}

bool UAcCharacterPresentationDomain::ApplyRuntimeTextureOverrides(
	UMeshComponent* MeshComp, const TArray<FAcRuntimeSkeletalMaterialSlot>& Slots,
	const FAcCharacterTextureRemaps& Remaps, int32 FollowerPart)
{
	if (MeshComp == nullptr || RuntimeContentCache == nullptr)
	{
		return true;
	}
	bool bComplete = true;
	Remaps.ForEach([&](int32 Part, uint32 Source, uint32 Target)
	{
		if (!Source || !Target ||
			(Part != INDEX_NONE && Remaps.FindTarget(Part, Source) != Target))
		{
			return;
		}
		const auto Matches = [Part, Source, FollowerPart](const FAcRuntimeSkeletalMaterialSlot& Slot)
		{
			const int32 OwnerPart = FollowerPart == INDEX_NONE ? Slot.PartIndex : FollowerPart;
			return Slot.Binding.TextureSourceId == Source && (Part == INDEX_NONE || Part == OwnerPart);
		};
		if (!Slots.ContainsByPredicate(Matches))
		{
			return;
		}
		UTexture2D* NewTexture = RuntimeContentCache->FindRuntimeTexture(Target);
		if (NewTexture == nullptr)
		{
			bComplete &= !IsRuntimeContentPending(Target, /*bTextureOnly=*/true);
			return;   // resolve on a later apply; the current texture shows meanwhile
		}
		for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex)
		{
			const FAcRuntimeSkeletalMaterialSlot& Slot = Slots[SlotIndex];
			if (!Matches(Slot))
			{
				continue;
			}
			// Cache the override MID by (new texture, this surface) so re-applying composition on every
			// motion change reuses it instead of allocating a fresh UObject each frame. SurfaceId is 1:1
			// with the binding, so a base rig and a follower section never collide on one MID (and the
			// slot's clipmap/inverted-alpha variant is implied by the SurfaceId, so the rebuilt and flat
			// variants of one override never share a key). One surface can need both border clamps.
			const uint64 Key = (static_cast<uint64>(Target) << 32) ^ Slot.Binding.SurfaceId
				^ (static_cast<uint64>(Slot.BorderClamp.GetKey()) * 0xD6E8FEB86659FD93ull);
			UAcRecolorMaterialCache& Cache = GetRecolorMaterials();
			UMaterialInstanceDynamic* MID = nullptr;
			if (!Cache.Find(UAcRecolorMaterialCache::EKind::Override, Key, *MeshComp, MID))
			{
				// An override's new_tex is a bare 0x05 SurfaceTexture with no Surface, so its flat ACTX
				// is baked as a plain Base1Image (variant 0) -- no clipmap cutout, non-inverted alpha.
				// But the alpha semantic belongs to the SLOT being replaced (its original surface), which
				// the binding carries in TextureVariant. For a clipmap / inverted-alpha slot, rebuild the
				// override's alpha from its baked index map + default palette, exactly as the dye path does;
				// a plain slot keeps the flat ACTX. Both FindRuntimePaletteIndexMap and FindRuntimeDefaultPalette
				// read straight from the mounted archive (NOT residency-gated), and the flat texture is already
				// resident here -- so if either is absent it is PERMANENTLY absent (an unpaletted override, or a
				// palette EncodeDefaultPalette could not read): a documented residual, not a transient miss.
				// Caching the flat MID as final is therefore correct -- there is no later state to correct to.
				UTexture2D* TextureForSlot = NewTexture;
				const bool bClipmap = (Slot.Binding.TextureVariant & (1u << 30)) != 0;
				const bool bInvAlpha = (Slot.Binding.TextureVariant & (1u << 31)) != 0;
				if (bClipmap || bInvAlpha)
				{
					const FAcRuntimePaletteIndexMap* OvMap =
						RuntimeContentCache->FindRuntimePaletteIndexMap(Target);
					const FAcRuntimeDefaultPalette* DefPal = OvMap != nullptr
						? RuntimeContentCache->FindRuntimeDefaultPalette(OvMap->BasePaletteId)
						: nullptr;
					if (OvMap != nullptr && DefPal != nullptr)
					{
						TArray<FColor> Pixels;
						UTexture2D* Rebuilt = ExpandRecolorPixels(*OvMap, DefPal->Colors.GetData(),
							static_cast<uint32>(DefPal->Colors.Num()), bClipmap, bInvAlpha, Pixels)
							? Cache.FindOrCreateTexture(OvMap->Width, OvMap->Height, Pixels, Slot.BorderClamp) : nullptr;
						if (Rebuilt)
						{
							TextureForSlot = Rebuilt;
						}
					}
				}
				AcDomainProfile::FStep Step(TEXT("override material"));
				FAcRuntimeMaterialInstance Instance;
				FString Error;
				if (FAcRuntimeMaterialBinding::CreateTransientWithTexture(
						Slot.Binding, TextureForSlot, Instance, Error))
				{
					MID = Instance.Material;
				}
				Cache.Add(UAcRecolorMaterialCache::EKind::Override, Key, *MeshComp, MID,
					TextureForSlot != NewTexture ? TextureForSlot : nullptr);   // cache even null
			}
			if (MID != nullptr)
			{
				MeshComp->SetMaterial(SlotIndex, MID);
			}
		}
	});
	return bComplete;
}

bool UAcCharacterPresentationDomain::ApplyRuntimeRigComposition(
	AActor* Actor, uint32 SetupId, uint32 MotionKey,
	const TArray<int32>* SwapIdx, const TArray<int32>* OverrideIdx,
	const TArray<int32>* ShiftIdx, const AcBridgeFrame* Frame, const TArray<uint32>& PalHashes,
	TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges)
{
	ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor);
	if (SkeletalActor == nullptr || RuntimeSkeletalCache == nullptr || Frame == nullptr)
	{
		return false;
	}
	USkeletalMeshComponent* Component = SkeletalActor->GetSkeletalMeshComponent();
	const FAcRuntimeSkeletalCompose* Compose = RuntimeSkeletalCache->FindCompose(SetupId, MotionKey);
	if (Component == nullptr || Compose == nullptr)
	{
		return false;   // rig/compose not resident yet -- the caller retries next frame
	}
	const FAcCharacterTextureRemaps Remaps(*Frame, OverrideIdx, PartTextureChanges);
	// A presented Restored outfit (issue #2722) composes on its own slots, with no followers.
	if (const FAcRestoredOutfitCompose* Outfit =
			RestoredOutfits ? RestoredOutfits->FindCompose(Component->GetSkeletalMeshAsset()) : nullptr)
	{
		return ApplyRestoredOutfitComposition(*Component, *Outfit, *Actor, Remaps, ShiftIdx, *Frame, PalHashes);
	}
	// Recompose from the mesh's baked default materials each call: SetSkeletalMesh already cleared the
	// override array on a mesh swap, but a same-mesh re-dye/re-equip must drop the prior overrides too.
	Component->EmptyOverrideMaterials();

	// --- Part swaps: attach the equipped GfxObj as a follower on the part's bone + hide the base ---
	// The runtime rig is a single concatenated mesh, so a swapped part is replaced by a per-gfx static
	// follower on the Part%02d bone while the base part's own sections
	// are hidden (per-part material slots make that surgical -- a shared AC surface on another part is
	// untouched). The follower mesh comes from the same bound-mesh corpus the static world art uses.
	TSet<int32> SwappedParts;
	// Parts swapped to a GfxObj that draws nothing by design (the null-part placeholder 0x010001EC that
	// retail uses to remove a part, issue #3262): the base part hides and no follower stands in for it.
	TSet<int32> EmptySwappedParts;
	TMap<int32, UAcPartFollowerComponent*> ActiveFollowers;   // part -> its follower, for follower recolor
	TMap<int32, uint32> SwappedPartGfx;                   // part -> its swap gfx (0x01), for compose lookup
	bool bAnyFollowerPending = false;
	bool bAnyOverridePending = false;
	// Enumerate existing followers UNCONDITIONALLY: unequipping the LAST swapped part makes SwapIdx null
	// (PartSwapsByObject holds no entry for an object with no swaps this frame), so a swap-gated teardown
	// below would strand the final AcPartS_* follower -- stale armor drawn over the re-shown base body.
	TMap<int32, UAcPartFollowerComponent*> ExistingFollowers;
	for (UActorComponent* C : SkeletalActor->GetComponents().Array())
	{
		if (UAcPartFollowerComponent* SmC = Cast<UAcPartFollowerComponent>(C))
		{
			ExistingFollowers.Add(SmC->SlotIndex, SmC);
		}
	}
	if (SwapIdx != nullptr && RuntimeContentCache != nullptr)
	{
		for (const int32 Idx : *SwapIdx)
		{
			const AcPartSwap& Sw = Frame->part_swaps[Idx];
			if ((Sw.gfx_did >> 24) != 0x01)
			{
				continue;   // only a GfxObj swap has a runtime-constructible mesh
			}
			const int32 Part = static_cast<int32>(Sw.part_index);
			UStaticMesh* GfxMesh = RuntimeContentCache->FindBoundStaticMesh(Sw.gfx_did);
			if (GfxMesh == nullptr && RuntimeContentCache->IsStaticMeshEmptyByDesign(Sw.gfx_did, 0))
			{
				EmptySwappedParts.Add(Part);
				continue;
			}
			if (GfxMesh == nullptr)
			{
				// A terminally refused source has nothing to wait for: the part keeps its base body and
				// the composition is complete as far as this swap goes. Anything else leaves it pending.
				bAnyFollowerPending |= IsRuntimeContentPending(Sw.gfx_did, /*bTextureOnly=*/false);
				continue;   // don't hide the base part until its replacement mesh is resident
			}
			SwappedParts.Add(Part);
			const FName Bone(*FString::Printf(TEXT("Part%02d"), Part));
			UAcPartFollowerComponent* Follower = ExistingFollowers.FindRef(Part);
			if (Follower == nullptr)
			{
				// Unique name: the fixed "AcPartS_%02d" collided with a pending-GC
				// ghost on recreate -- the #846 hitch. Slot identity is SlotIndex, not the name.
				UAcPartFollowerComponent* NewFollower = NewObject<UAcPartFollowerComponent>(SkeletalActor,
					MakeUniqueObjectName(SkeletalActor, UAcPartFollowerComponent::StaticClass(),
						*FString::Printf(TEXT("AcPartS_%02d"), Part)),
					RF_Transient);
				NewFollower->SlotIndex = Part;
				NewFollower->SourceGfxDid = Sw.gfx_did;
				Follower = NewFollower;
				Follower->SetMobility(EComponentMobility::Movable);
				Follower->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				// An authored replacement hides the rig in game and its followers with it (#3380); a
				// follower made between its ticks starts hidden too rather than drawing over it.
				Follower->SetHiddenInGame(Component->bHiddenInGame);
				Follower->AttachToComponent(Component, FAttachmentTransformRules::KeepRelativeTransform, Bone);
				Follower->RegisterComponent();
			}
			else
			{
				// Force a re-bind every recompose. A locomotion mesh swap (SetSkeletalMesh, which runs just
				// before this) replaces the skeleton while a PRESERVED follower's socket attachment still
				// points at the prior mesh's bone instance, so it freezes at the swap-time pose while the
				// base rig (which IS the new mesh) animates. Detach + re-attach by name rebinds it to the
				// current mesh's Part%02d bone -- the fresh post-swap attach the old destroy+recreate relied
				// on. A same-name re-attach can early-out without re-resolving, so detach first.
				Follower->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
				Follower->AttachToComponent(Component, FAttachmentTransformRules::KeepRelativeTransform, Bone);
			}
			// Recompose a reused follower from its mesh's baked default materials each call, mirroring the
			// base rig's EmptyOverrideMaterials above: a follower kept across recomposes must drop last
			// frame's dye MIDs so a removed or changed dye reverts (the palette pass below re-applies what
			// is live). SetStaticMesh already resets these when the mesh changes; this covers the same-mesh
			// re-dye. A brand-new follower has no overrides yet, so this is a no-op for it.
			Follower->EmptyOverrideMaterials();
			Follower->SourceGfxDid = Sw.gfx_did;
			// The part's scale is baked into the base vertices but NOT the bone, so re-apply it as the
			// follower's relative transform (identity rotation/translation -- the bone already poses it).
			const FVector Scale = Compose->PartScales.IsValidIndex(Part)
				? FVector(Compose->PartScales[Part]) : FVector::OneVector;
			Follower->SetRelativeTransform(FTransform(FQuat::Identity, FVector::ZeroVector, Scale));
			if (Follower->GetStaticMesh() != GfxMesh)
			{
				Follower->SetStaticMesh(GfxMesh);
			}
			ActiveFollowers.Add(Part, Follower);
			SwappedPartGfx.Add(Part, Sw.gfx_did);
		}
	}
	// Drop followers whose part is no longer swapped -- a live unequip, INCLUDING a full unequip where
	// SwapIdx is null and SwappedParts is empty (every existing follower is then torn down, so the base
	// body the bone-unhide below re-shows is not shadowed by stale armor).
	for (const TPair<int32, UAcPartFollowerComponent*>& F : ExistingFollowers)
	{
		if (!SwappedParts.Contains(F.Key) && F.Value != nullptr)
		{
			F.Value->DestroyComponent();
		}
	}
	// Keep the rig's pose (and thus every bone socket a follower rides) refreshing every frame, so the
	// equipped pieces animate with the body instead of freezing at the spawn pose.
	if (SwappedParts.Num() > 0)
	{
		Component->VisibilityBasedAnimTickOption =
			EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	}

	// --- Texture overrides: replace a section's texture with the live override target ---
	// Applied to the base rig sections AND to every active part-swap FOLLOWER. A fully or partly
	// part-swapped character carries its clothing / face re-textures (dyed clothing, the specific face) as
	// overrides that target the SWAPPED GfxObj surfaces, so a base-rig-only pass leaves a heavily-clothed
	// NPC on its followers' DEFAULT baked textures -- wrong clothing color AND a default face. Palette
	// shifts below run AFTER, so a palettizable overridden slot then follows the composed palette.
	if ((OverrideIdx || !PartTextureChanges.IsEmpty()) && RuntimeContentCache)
	{
		bAnyOverridePending |= !ApplyRuntimeTextureOverrides(Component, Compose->Slots, Remaps);
		for (const TPair<int32, UAcPartFollowerComponent*>& F : ActiveFollowers)
		{
			const uint32* Gfx = SwappedPartGfx.Find(F.Key);
			const FAcRuntimeStaticMeshCompose* FollowerCompose = Gfx != nullptr
				? RuntimeContentCache->FindBoundStaticMeshCompose(*Gfx) : nullptr;
			if (F.Value != nullptr && FollowerCompose != nullptr)
			{
				bAnyOverridePending |= !ApplyRuntimeTextureOverrides(
					F.Value, FollowerCompose->Slots, Remaps, F.Key);
			}
		}
	}

	// --- Palette shifts: recolor palette-indexed sections to the live composed palette ---
	// TWO-STAGE key, using the composed part palette: AcPalShift.part_index selects WHICH surface
	// (and thus which live composed palette instance) -- if that part is an equipped follower, recolor
	// only that follower; otherwise recolor only the base rig sections that part draws (PartToSlots).
	// The part scope is the whole key: base_did is NOT checked (see ResolveRuntimeShiftMID), because a
	// base-palette replacement never matches the textures' authoring family. Matching by base_did
	// GLOBALLY would be wrong too: many shifts share one base family (e.g. 0x0400007E) with different
	// composed palettes, so a global match cross-contaminates (last-writer-wins) and a robe takes the
	// skin/base palette.
	// A2b-2b dyed clothing: a dye that arrives as a TextureMapChange (old_tex -> new_tex) must recolor the
	// OVERRIDE texture's index map, not the slot's original -- ResolveRuntimeShiftMID does the retarget,
	// using the composed part palette and the same part-specific target as the base material.
	if (ShiftIdx != nullptr)
	{
		for (const int32 Idx : *ShiftIdx)
		{
			const AcPalShift& Sh = Frame->pal_shifts[Idx];
			if (Sh.palette_index >= Frame->header.palette_count ||
				Sh.palette_index >= AC_BRIDGE_MAX_PALETTES)
			{
				continue;
			}
			const AcPalette& Pal = Frame->palettes[Sh.palette_index];
			const uint32 PalHash = PalHashes.IsValidIndex(Sh.palette_index)
				? PalHashes[Sh.palette_index] : 0u;
			const int32 Part = static_cast<int32>(Sh.part_index);
			const uint32* Gfx = SwappedPartGfx.Find(Part);
			if (Gfx != nullptr)
			{
				// This part is an equipped follower: recolor its palette-indexed sections.
				UAcPartFollowerComponent* Follower = ActiveFollowers.FindRef(Part);
				const FAcRuntimeStaticMeshCompose* FollowerCompose = RuntimeContentCache != nullptr
					? RuntimeContentCache->FindBoundStaticMeshCompose(*Gfx) : nullptr;
				if (Follower == nullptr || FollowerCompose == nullptr)
				{
					continue;
				}
				for (int32 SlotIndex = 0; SlotIndex < FollowerCompose->Slots.Num(); ++SlotIndex)
				{
				const FAcRuntimeSkeletalMaterialSlot& Slot = FollowerCompose->Slots[SlotIndex];
				if (UMaterialInstanceDynamic* MID = ResolveRuntimeShiftMID(
							Slot, FollowerCompose->IndexMaps,
							Remaps.FindTarget(Part, Slot.Binding.TextureSourceId), Pal, PalHash, *Follower))
					{
						Follower->SetMaterial(SlotIndex, MID);
					}
				}
			}
			else if (const TArray<int32>* PartSlots = Compose->SlotsForPalettes(Remaps.HasPartChanges()).Find(Part))
			{
				// Legacy shifts include the other slots that used to share its surface.
				for (const int32 SlotIndex : *PartSlots)
				{
					if (!Compose->Slots.IsValidIndex(SlotIndex))
					{
						continue;
					}
					const FAcRuntimeSkeletalMaterialSlot& Slot = Compose->Slots[SlotIndex];
					if (UMaterialInstanceDynamic* MID = ResolveRuntimeShiftMID(
							Slot, Compose->IndexMaps, Remaps.FindTarget(Part, Slot.Binding.TextureSourceId), Pal, PalHash,
							*Component))
					{
						Component->SetMaterial(SlotIndex, MID);
					}
				}
			}
		}
	}

	// Hide a swapped part's own geometry by collapsing its Part%02d bone (each AC part is rigidly
	// skinned to exactly one bone), so the naked base body cannot poke through the armor follower. This
	// works independently of material ownership. Reset every part first (a live
	// unequip must re-show the base part), then hide the currently swapped ones. Bone hides are
	// component-local, so this is per-instance; the hidden bone still animates, carrying its follower.
	const int32 PartCount = Compose->PartScales.Num();
	for (int32 Part = 0; Part < PartCount; ++Part)
	{
		const FName Bone(*FString::Printf(TEXT("Part%02d"), Part));
		if (SwappedParts.Contains(Part) || EmptySwappedParts.Contains(Part))
		{
			Component->HideBoneByName(Bone, PBO_None);
		}
		else
		{
			Component->UnHideBoneByName(Bone);
		}
	}
	// A hide or show reaches the render at the next bone refresh. A rig that animates itself has often
	// refreshed already this frame, and would draw the base part through its follower until the next one
	// (a new face over the body's own in the creator). The caller refreshes a rig it poses.
	const USkeletalMeshComponent& Drawn = *Component;
	if (!Component->bNoSkeletonUpdate && Drawn.GetBoneVisibilityStates() != Drawn.GetEditableBoneVisibilityStates())
	{
		Component->RefreshBoneTransforms();
	}
	// Without an override, this rig draws its generic pinned-notice face.
	uint32 SignFace = 0;
	if (SetupId == 0x02000290)
	{
		SignFace = Remaps.FindTarget(0, 0x0500136F);
		SignFace = SignFace ? SignFace : 0x0500136F;
	}
	if (UAcPartFollowerComponent* Sign = ActiveFollowers.FindRef(0))
	{
		UAcHoltburgPresentationComponent::AttachShopSign(*Sign, SetupId, SignFace);
	}
	else
	{
		// The grocer normally has a texture override but no part swap. Its visible
		// sign is the base rig's Part00, so no static follower exists to attach to.
		UAcHoltburgPresentationComponent::AttachShopSign(*Component, SetupId, SignFace, TEXT("Part00"));
	}
	// A pending follower mesh means the composition is incomplete: return false so the caller clears
	// the applied signature and re-applies next frame once the bound-mesh build lands.
	return !bAnyFollowerPending && !bAnyOverridePending;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimePaletteRecolorTest,
	"Mattekar.Character.RuntimePaletteRecolor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimePaletteRecolorTest::RunTest(const FString&)
{
	const uint32 Colors[] = {0x11223344, 0xA1567890, 0xFF102030};
	const TArray<uint16> Indices = {0, 1, 2, 3, 65535};
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(Indices.Num());
	struct FCase
	{
		bool bClipmap;
		bool bInvAlpha;
		uint32 Expected[5];
	};
	const FCase Cases[] = {
		{false, false, {0x11223344, 0xA1567890, 0xFF102030, 0xFF102030, 0xFF102030}},
		{false, true,  {0xEE223344, 0x5E567890, 0x00102030, 0x00102030, 0x00102030}},
		// A clip map keys every index below 8, inside the palette or past it.
		{true, false,  {0x00223344, 0x00567890, 0x00102030, 0x00102030, 0xAA102030}},
		{true, true,   {0xFF223344, 0xFF567890, 0xFF102030, 0xFF102030, 0x55102030}},
	};
	for (const FCase& Case : Cases)
	{
		ExpandRuntimePalettePixels(Indices, Colors, UE_ARRAY_COUNT(Colors),
			Case.bClipmap, Case.bInvAlpha, Pixels);
		for (int32 Index = 0; Index < Indices.Num(); ++Index)
		{
			TestEqual(FString::Printf(TEXT("clip %d invert %d pixel %d"), Case.bClipmap, Case.bInvAlpha, Index),
				Pixels[Index].ToPackedARGB(), Case.Expected[Index]);
		}
	}
	const uint8* Bytes = reinterpret_cast<const uint8*>(Pixels.GetData());
	TestEqual(TEXT("BGRA blue byte"), Bytes[0], uint8(0x44));
	TestEqual(TEXT("BGRA green byte"), Bytes[1], uint8(0x33));
	TestEqual(TEXT("BGRA red byte"), Bytes[2], uint8(0x22));
	TestEqual(TEXT("BGRA alpha byte"), Bytes[3], uint8(0xFF));

	ExpandRuntimePalettePixels(Indices, Colors, 1, true, false, Pixels);
	TestEqual(TEXT("one-color cutout keeps index zero transparent"), Pixels[0].ToPackedARGB(), 0x00223344u);
	TestEqual(TEXT("an invalid index below 8 stays keyed"), Pixels[3].ToPackedARGB(), 0x00223344u);
	TestEqual(TEXT("invalid nonzero index uses the last RGB but opaque cutout alpha"),
		Pixels.Last().ToPackedARGB(), 0xAA223344u);
	ExpandRuntimePalettePixels(Indices, Colors, 1, true, true, Pixels);
	TestEqual(TEXT("inverted one-color cutout keeps raw index semantics"), Pixels.Last().ToPackedARGB(), 0x55223344u);

	// The key boundary (#3057: the Okane's blade edge keys indices 1..7).
	const uint32 NineColors[] = {0, 0, 0, 0, 0, 0, 0, 0xFF0000FF, 0xFF00FF00};
	const TArray<uint16> BoundaryIndices = {7, 8};
	Pixels.SetNumUninitialized(BoundaryIndices.Num());
	ExpandRuntimePalettePixels(BoundaryIndices, NineColors, UE_ARRAY_COUNT(NineColors), true, false, Pixels);
	TestEqual(TEXT("clip-map index 7 is keyed"), Pixels[0].ToPackedARGB(), 0x000000FFu);
	TestEqual(TEXT("clip-map index 8 is opaque"), Pixels[1].ToPackedARGB(), 0xAA00FF00u);

	TArray<uint32> Oversized;
	Oversized.SetNumZeroed(AC_PALETTE_MAX_COLORS + 1);
	Oversized[AC_PALETTE_MAX_COLORS - 1] = 0x88554433;
	Oversized.Last() = 0xFFFFFFFF;
	const TArray<uint16> HighIndices = {AC_PALETTE_MAX_COLORS - 1, AC_PALETTE_MAX_COLORS, 65535};
	Pixels.SetNumUninitialized(HighIndices.Num());
	ExpandRuntimePalettePixels(HighIndices, Oversized.GetData(), Oversized.Num(), false, false, Pixels);
	for (const FColor& Pixel : Pixels)
	{
		TestEqual(TEXT("indices clamp to the supported palette size"), Pixel.ToPackedARGB(), 0x88554433u);
	}
	return true;
}
#endif
