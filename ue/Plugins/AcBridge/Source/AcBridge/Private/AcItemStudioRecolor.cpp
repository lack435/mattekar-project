#include "AcItemStudioRecolor.h"
#include "AcRuntimeTexture.h"

#include "AcBridgeSubsystem.h"
#include "AcItemReplacement.h"
#include "AcItemStudioCapture.h"
#include "AcItemStudioPalette.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeStaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "ImageCore.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "TextureResource.h"

UAcRuntimeContentCacheDomain* AcStudioContentCache(UWorld& World)
{
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	return Bridge ? Bridge->GetDomain<UAcRuntimeContentCacheDomain>() : nullptr;
}

UStaticMesh* AcFindClassicMesh(UWorld& World, uint32 SetupId, bool& bOutPending)
{
	bOutPending = false;
	UAcRuntimeContentCacheDomain* Cache = AcStudioContentCache(World);
	if (!Cache)
	{
		return nullptr;
	}
	if (UStaticMesh* Mesh = Cache->FindBoundStaticMesh(SetupId))
	{
		return Mesh;
	}
	bOutPending = Cache->RequestBoundStaticMesh(SetupId);
	return nullptr;
}

FString AcStudioDirectory(uint32 SetupId, AcItemStudio::ESide Side, const TMap<uint32, uint32>& Textures, uint32 Weenie)
{
	using AcItemStudio::ESide;
	if (Side == ESide::Remastered)
	{
		return AcItemReplacement::FindObjectPayload(SetupId, Weenie, Textures);
	}
	const bool bOwnTextures = !AcItemReplacement::HasMaterials(SetupId) ||
		AcItemReplacement::DrawsTextureSet(Textures, {});
	return Side == ESide::Candidate && bOwnTextures ? AcItemReplacement::FindCandidate(SetupId) : FString();
}

/**
 * Per entry of a default palette, the ramp it belongs to: the run of shades a loot palette swaps as a unit. Sub-palette
 * ranges are eight-entry blocks, so a ramp breaks only between two blocks, where the colour jumps: the step across the
 * boundary is large and well beyond the steps inside either block, or one block is a flat filler.
 */
static TArray<int32> AcPaletteRamps(TConstArrayView<uint32> Colors)
{
	constexpr int32 Block = 8;
	// In 0..1 RGB (the palette's own sRGB values).
	constexpr float BreakStep = 0.15f;
	const auto Rgb = [&Colors](int32 Index)
	{
		const uint32 Argb = Colors[Index];
		return FVector3f(((Argb >> 16) & 0xFF) / 255.0f, ((Argb >> 8) & 0xFF) / 255.0f, (Argb & 0xFF) / 255.0f);
	};
	// The step into Index from the entry before it.
	const auto Step = [&Rgb](int32 Index) { return FVector3f::Distance(Rgb(Index - 1), Rgb(Index)); };
	const auto LargestInside = [&Step, &Colors](int32 First)
	{
		float Largest = 0.0f;
		for (int32 Index = First + 1; Index < FMath::Min(First + Block, Colors.Num()); ++Index)
		{
			Largest = FMath::Max(Largest, Step(Index));
		}
		return Largest;
	};
	TArray<int32> Ramps;
	Ramps.SetNumUninitialized(Colors.Num());
	int32 Ramp = 0;
	for (int32 Index = 0; Index < Colors.Num(); ++Index)
	{
		if (Index > 0 && Index % Block == 0)
		{
			const float Across = Step(Index);
			const float Before = LargestInside(Index - Block);
			const float After = LargestInside(Index);
			const bool bJump = Across > BreakStep && Across > 1.5f * FMath::Max(Before, After);
			const bool bFiller = (Before == 0.0f || After == 0.0f) && Across > 0.0f;
			if (bJump || bFiller)
			{
				++Ramp;
			}
		}
		Ramps[Index] = Ramp;
	}
	return Ramps;
}

/** A ramp's colour in the regions view, the same on every side: a hue stepped by the golden ratio per ramp, so
 *  neighbouring ramps differ; grey (INDEX_NONE) where nothing recolours. */
static FColor AcRegionColor(int32 Ramp)
{
	if (Ramp == INDEX_NONE)
	{
		return FColor(128, 128, 128, 255);
	}
	const float Hue = FMath::Frac(Ramp * 0.618034f) * 360.0f;
	return FLinearColor(Hue, 1.0f, 0.9f).HSVToLinearRGB().ToFColor(true);
}

/** A transient false-colour texture of the ramp (Ramps, per palette index) of the index at each texel, released with
 *  the stage. An index past the palette (or NoIndex) is grey: it does not recolour. */
static UTexture2D* AcRegionTexture(int32 Width, int32 Height, TFunctionRef<uint16(int32 X, int32 Y)> IndexAt,
	TConstArrayView<int32> Ramps, FAcStudioStage& Stage)
{
	UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = true;
	// Each palette index texel stays one flat block, so a region's edge reads where the map puts it.
	Texture->Filter = TF_Nearest;
	FColor* Pixels = static_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
	for (int32 Y = 0; Y < Height; ++Y)
	{
		for (int32 X = 0; X < Width; ++X)
		{
			const uint16 Index = IndexAt(X, Y);
			Pixels[Y * Width + X] = AcRegionColor(Ramps.IsValidIndex(Index) ? Ramps[Index] : INDEX_NONE);
		}
	}
	Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
	FAcRuntimeTexture::FreeMipsOnUpload(*Texture->GetPlatformData());
	Texture->UpdateResource();
	Stage.Textures.Add(Texture);
	return Texture;
}

/** Authored, its base colour replaced by Texture (as AcItemReplacement::FindRecoloredMaterials builds a loot
 *  colour); null when Authored is not a payload's material. */
static UMaterialInstanceDynamic* AcRegionMaterial(UMaterialInterface* Authored, UTexture2D& Texture)
{
	UMaterialInstanceDynamic* Instance = Cast<UMaterialInstanceDynamic>(Authored);
	if (!Instance || !Instance->Parent)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Instance->Parent, GetTransientPackage());
	Material->SetFlags(RF_Transient);
	Material->CopyMaterialUniformParameters(Instance);
	Material->SetTextureParameterValue(TEXT("BaseColor"), &Texture);
	return Material;
}

static bool AcIsValidIndexMap(const FAcRuntimePaletteIndexMap& Map)
{
	return Map.Width > 0 && Map.Height > 0 && Map.Indices.Num() == Map.Width * Map.Height;
}

bool AcApplyRegionMaterials(UWorld& World, uint32 SetupId, const AcItemStudio::FOptions& Options,
	const TMap<uint32, uint32>& Textures, const TMap<AcItemStudio::ESide, AStaticMeshActor*>& Actors,
	EShaderPlatform ShaderPlatform, FAcStudioStage& Stage, FString& OutError, FString& OutNote, bool& bOutPending)
{
	using AcItemStudio::ESide;
	const uint32 Weenie = AcStudioWeenie(Options);
	AcFindClassicMesh(World, SetupId, bOutPending);
	if (bOutPending)
	{
		OutError = TEXT("the Classic mesh is loading (the regions view reads its palette index buffers)");
		return false;
	}
	UAcRuntimeContentCacheDomain* Cache = AcStudioContentCache(World);
	const FAcRuntimeStaticMeshCompose* Compose = Cache ? Cache->FindBoundStaticMeshCompose(SetupId) : nullptr;
	const FAcRuntimeStaticMeshData* Classic = AcItemReplacement::FindClassicMesh(SetupId);
	if (!Compose || !Classic)
	{
		OutError = TEXT("the regions view needs the Classic mesh and its palette index buffers, which are unavailable "
			"(is the player's content mounted?)");
		return false;
	}
	if (Compose->Slots.Num() != Classic->Sections.Num())
	{
		OutError = FString::Printf(TEXT("the Classic mesh has %d sections but its composition %d slots; no regions"),
			Classic->Sections.Num(), Compose->Slots.Num());
		return false;
	}
	// Each section's palette index buffer; the first valid one's palette family is the one that recolours
	// (BuildRegionMap), so a section of another family is grey on Classic too. A section a material's texture set
	// changes recolours the new texture's (copied at once: the cache may drop it on a later lookup).
	TArray<FAcRuntimePaletteIndexMap> ChangedMaps;
	ChangedMaps.Reserve(Compose->Slots.Num());
	TArray<const FAcRuntimePaletteIndexMap*> SectionMaps;
	for (const FAcRuntimeSkeletalMaterialSlot& Slot : Compose->Slots)
	{
		const uint32* Changed = Textures.Find(Slot.Binding.TextureSourceId);
		if (!Changed)
		{
			SectionMaps.Add(Compose->IndexMaps.IsValidIndex(Slot.PaletteIndexMap)
				? &Compose->IndexMaps[Slot.PaletteIndexMap] : nullptr);
			continue;
		}
		const FAcRuntimePaletteIndexMap* Map = Cache->FindRuntimePaletteIndexMap(*Changed);
		if (!Map && !Cache->FindRuntimeTexture(*Changed))
		{
			// A refused request stays pending unless the cache holds a terminal failure for it (AcApplyLootPalette).
			EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
			FString Reason;
			bOutPending = Cache->RequestRuntimeTexture(*Changed) || !Cache->GetRequestFailure(*Changed, 0u, Failure, Reason) ||
				Failure == EAcRuntimeContentRequestFailure::BudgetPressure;
			if (bOutPending)
			{
				OutError = FString::Printf(TEXT("the changed texture 0x%08X is loading"), *Changed);
				return false;
			}
		}
		// An unpaletted changed texture recolours nothing, as in game.
		SectionMaps.Add(Map ? &ChangedMaps.Add_GetRef(*Map) : nullptr);
	}
	const uint32 BasePaletteId = AcItemReplacement::FindRegionPaletteId(SectionMaps);
	const FAcRuntimeDefaultPalette* Default = BasePaletteId != 0 ? Cache->FindRuntimeDefaultPalette(BasePaletteId) : nullptr;
	TArray<int32> Ramps;
	if (BasePaletteId == 0)
	{
		OutNote = TEXT("no Classic surface of this item is paletted: nothing recolours");
	}
	else if (Default)
	{
		Ramps = AcPaletteRamps(Default->Colors);
		// Number the ramps this item's Classic surfaces use first, in palette order, so the few that matter take the
		// first, most distinct hues.
		TArray<int32> Used;
		for (const FAcRuntimePaletteIndexMap* Map : SectionMaps)
		{
			if (Map && AcIsValidIndexMap(*Map) && Map->BasePaletteId == BasePaletteId)
			{
				for (const uint16 Index : Map->Indices)
				{
					if (Ramps.IsValidIndex(Index))
					{
						Used.AddUnique(Ramps[Index]);
					}
				}
			}
		}
		Used.Sort();
		for (int32& Ramp : Ramps)
		{
			const int32 Order = Used.IndexOfByKey(Ramp);
			Ramp = Order != INDEX_NONE ? Order : Used.Num() + Ramp;
		}
	}
	else
	{
		OutError = FString::Printf(TEXT("the regions view needs the default palette 0x%08X, which is unavailable"),
			BasePaletteId);
		return false;
	}
	// A Classic section's material has no BaseColor texture to replace, so every side draws with the payload's.
	AActor* Owner = World.GetWorldSettings();
	UStaticMesh* AuthoredMesh = nullptr;
	for (const ESide Side : {ESide::Remastered, ESide::Candidate})
	{
		const FString Directory = AcStudioDirectory(SetupId, Side, Textures, Weenie);
		if (!AuthoredMesh && Owner && !Directory.IsEmpty())
		{
			AuthoredMesh = AcItemReplacement::FindMesh(*Owner, Directory);
		}
	}
	if (!AuthoredMesh)
	{
		OutError = TEXT("the regions view draws with the payload's material, which did not load (see the log)");
		return false;
	}
	const auto Grey = [](int32, int32) { return AcItemReplacement::FRegionMap::NoIndex; };
	TArray<UMaterialInstanceDynamic*> Materials;
	for (const TPair<ESide, AStaticMeshActor*>& Actor : Actors)
	{
		UStaticMeshComponent* Component = Actor.Value->GetStaticMeshComponent();
		if (Actor.Key == ESide::Classic)
		{
			if (Component->GetNumMaterials() != SectionMaps.Num())
			{
				OutError = TEXT("the Classic mesh's material slots do not match its composition; no regions");
				return false;
			}
			for (int32 Slot = 0; Slot < SectionMaps.Num(); ++Slot)
			{
				const FAcRuntimePaletteIndexMap* Map = SectionMaps[Slot];
				// The Classic material samples its index buffer at (u, 1 - v) (VFlip); the payload's material samples
				// (u, v), so the rows are laid out bottom up.
				UTexture2D* Texture = Map && AcIsValidIndexMap(*Map) && Map->BasePaletteId == BasePaletteId
					? AcRegionTexture(Map->Width, Map->Height, [Map](int32 X, int32 Y)
					{
						return Map->Indices[(Map->Height - 1 - Y) * Map->Width + X];
					}, Ramps, Stage)
					: AcRegionTexture(1, 1, Grey, Ramps, Stage);
				UMaterialInstanceDynamic* Material = Texture ? AcRegionMaterial(AuthoredMesh->GetMaterial(0), *Texture) : nullptr;
				if (!Material)
				{
					OutError = TEXT("could not build the regions material");
					return false;
				}
				Component->SetMaterial(Slot, Material);
				Materials.Add(Material);
			}
			continue;
		}
		const FString Directory = AcStudioDirectory(SetupId, Actor.Key, Textures, Weenie);
		const FAcRuntimeStaticMeshData* Payload = AcItemReplacement::FindPayloadMesh(Directory, Options.Lod);
		const TArray<uint32>* Surfaces = AcItemReplacement::FindPayloadTriangleSurfaces(Directory, Options.Lod);
		AcItemReplacement::FRegionMap Map;
		// An item with no paletted Classic surface builds no map: every texel is grey. The authored colours pick
		// indices as in game; without the base colour the map is the spatial one.
		if (Payload)
		{
			AcItemReplacement::FRegionColors Colors;
			if (const FImage* BaseColor = Default ? AcItemReplacement::FindPayloadBaseColor(Directory, Options.Lod) : nullptr)
			{
				const TArrayView64<const FColor> Pixels = BaseColor->AsBGRA8();
				Colors.BaseColor = TConstArrayView<FColor>(Pixels.GetData(), static_cast<int32>(Pixels.Num()));
				Colors.Width = static_cast<int32>(BaseColor->SizeX);
				Colors.Height = static_cast<int32>(BaseColor->SizeY);
				Colors.DefaultColors = Default->Colors;
			}
			const bool bAuthoredMap = !Colors.DefaultColors.IsEmpty() &&
				AcItemReplacement::LoadAuthoredRegionMap(Directory, Options.Lod, SectionMaps, 256, Colors, Map);
			if (!bAuthoredMap)
			{
				AcItemReplacement::BuildRegionMap(*Payload, *Classic, SectionMaps,
					Surfaces ? TConstArrayView<uint32>(*Surfaces) : TConstArrayView<uint32>(), 256, Map,
					AcItemReplacement::FindSurfaceMap(SetupId), &Colors);
			}
		}
		UTexture2D* Texture = Map.Size > 0
			? AcRegionTexture(Map.Size, Map.Size, [&Map](int32 X, int32 Y) { return Map.Indices[Y * Map.Size + X]; }, Ramps,
				Stage)
			: AcRegionTexture(1, 1, Grey, Ramps, Stage);
		// The drawn LOD's slots, one per finish, all take its first: the plain parts' opaque material whenever the LOD
		// has any, so a crystal shows its range in the G-buffer like the rest.
		UStaticMesh* Mesh = Component->GetStaticMesh();
		int32 FirstSlot = 0;
		int32 SlotCount = 0;
		UMaterialInstanceDynamic* Material = Texture && Mesh &&
			AcItemReplacement::FindLodSlots(Directory, Options.Lod, FirstSlot, SlotCount) && SlotCount > 0
			? AcRegionMaterial(Mesh->GetMaterial(FirstSlot), *Texture) : nullptr;
		if (!Material)
		{
			OutError = TEXT("could not build the regions material");
			return false;
		}
		for (int32 Slot = FirstSlot; Slot < FirstSlot + SlotCount; ++Slot)
		{
			Component->SetMaterial(Slot, Material);
		}
		Materials.Add(Material);
	}
	for (UMaterialInstanceDynamic* Material : Materials)
	{
		if (!AcPrepareStudioMaterial(*Material, ShaderPlatform, OutError))
		{
			return false;
		}
	}
	return true;
}

bool AcApplyLootPalette(UWorld& World, uint32 SetupId, const FAcLootPalette& Palette, uint32 Weenie,
	const TMap<AcItemStudio::ESide, AStaticMeshActor*>& Actors, EShaderPlatform ShaderPlatform, FAcStudioStage& Stage,
	FString& OutError, FString& OutNote, bool& bOutPending)
{
	using AcItemStudio::ESide;
	AcFindClassicMesh(World, SetupId, bOutPending);
	if (bOutPending)
	{
		OutError = TEXT("the Classic mesh is loading (a palette recolours through its palette index buffers)");
		return false;
	}
	UAcRuntimeContentCacheDomain* Cache = AcStudioContentCache(World);
	const FAcRuntimeStaticMeshCompose* Compose = Cache ? Cache->FindBoundStaticMeshCompose(SetupId) : nullptr;
	AActor* Owner = World.GetWorldSettings();
	if (!Compose || !Owner)
	{
		OutError = TEXT("a palette needs the Classic mesh's palette index buffers, which are unavailable (is the "
			"player's content mounted?)");
		return false;
	}
	// No palette (texture changes alone) has no hash, as in game.
	const uint32 PaletteHash = Palette.Colors.IsEmpty() ? 0
		: FCrc::MemCrc32(Palette.Colors.GetData(), Palette.Colors.Num() * sizeof(uint32));
	TArray<FString> Unchanged;
	TArray<UMaterialInterface*> Materials;
	for (const TPair<ESide, AStaticMeshActor*>& Actor : Actors)
	{
		UStaticMeshComponent* Component = Actor.Value->GetStaticMeshComponent();
		if (Actor.Key == ESide::Classic)
		{
			if (Component->GetNumMaterials() != Compose->Slots.Num())
			{
				OutError = TEXT("the Classic mesh's material slots do not match its composition; no palette");
				return false;
			}
			const int32 Before = Materials.Num();
			for (int32 Slot = 0; Slot < Compose->Slots.Num(); ++Slot)
			{
				const FAcRuntimeSkeletalMaterialSlot& Section = Compose->Slots[Slot];
				// The alpha flags the game's recolour reads off the binding (ResolveRuntimeRecolorMID).
				const bool bClipmap = (Section.Binding.TextureVariant & (1u << 30)) != 0;
				const bool bInvertedAlpha = (Section.Binding.TextureVariant & (1u << 31)) != 0;
				// A section whose texture the ClothingBase changes recolours the new texture's index buffer, or draws
				// it flat when it is unpaletted (ResolveRuntimeShiftMID over ApplyRuntimeTextureOverrides). Without a
				// palette it draws the new texture flat, but a clipmap or inverted-alpha section rebuilds it from its
				// index buffer in its own default palette, for the alpha (ApplyRuntimeTextureOverrides).
				const uint32* Changed = Palette.TextureChanges.Find(Section.Binding.TextureSourceId);
				const FAcRuntimePaletteIndexMap* Map = nullptr;
				TConstArrayView<uint32> Colors = Palette.Colors;
				if (!Colors.IsEmpty())
				{
					Map = Changed ? Cache->FindRuntimePaletteIndexMap(*Changed)
						: Compose->IndexMaps.IsValidIndex(Section.PaletteIndexMap)
						? &Compose->IndexMaps[Section.PaletteIndexMap] : nullptr;
				}
				else if (Changed && (bClipmap || bInvertedAlpha))
				{
					Map = Cache->FindRuntimePaletteIndexMap(*Changed);
					const FAcRuntimeDefaultPalette* Default = Map ? Cache->FindRuntimeDefaultPalette(Map->BasePaletteId)
						: nullptr;
					Colors = Default ? TConstArrayView<uint32>(Default->Colors) : TConstArrayView<uint32>();
				}
				UTexture2D* Texture = nullptr;
				if (Map && AcIsValidIndexMap(*Map) && !Colors.IsEmpty())
				{
					Texture = BuildRuntimeRecolorTexturePixels(*Map, Colors.GetData(), static_cast<uint32>(Colors.Num()),
						bClipmap, bInvertedAlpha);
					if (Texture)
					{
						Stage.Textures.Add(Texture);
					}
				}
				else if (Changed)
				{
					Texture = Cache->FindRuntimeTexture(*Changed);
					if (!Texture)
					{
						// A refused request stays pending unless the cache holds a terminal failure for it, as the
						// game's composition waits (IsRuntimeContentPending).
						EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
						FString Reason;
						bOutPending = Cache->RequestRuntimeTexture(*Changed) ||
							!Cache->GetRequestFailure(*Changed, 0u, Failure, Reason) ||
							Failure == EAcRuntimeContentRequestFailure::BudgetPressure;
						OutError = bOutPending
							? FString::Printf(TEXT("the changed texture 0x%08X is loading"), *Changed)
							: FString::Printf(TEXT("the changed texture 0x%08X is unavailable"), *Changed);
						return false;
					}
				}
				else
				{
					continue;
				}
				FAcRuntimeMaterialInstance Instance;
				FString Error;
				if (!Texture || !FAcRuntimeMaterialBinding::CreateTransientWithTexture(Section.Binding, Texture, Instance,
					Error))
				{
					OutError = FString::Printf(TEXT("could not build Classic's palette material (%s)"), *Error);
					return false;
				}
				Component->SetMaterial(Slot, Instance.Material);
				Materials.Add(Instance.Material);
			}
			if (Materials.Num() == Before)
			{
				Unchanged.Add(TEXT("Classic"));
			}
			continue;
		}
		// The game's own recoloured materials, one per slot of the payload's mesh (every LOD), with the ClothingBase's
		// texture changes as the overrides: their index buffers, surface swaps and hues.
		bool bRecolorPending = false;
		const TArray<UMaterialInterface*> Recolored = AcItemReplacement::FindRecoloredMaterials(*Owner,
			AcStudioDirectory(SetupId, Actor.Key, Palette.TextureChanges, Weenie), SetupId, *Compose, Palette.TextureChanges,
			Palette.Colors, PaletteHash, *Cache, true, &bRecolorPending);
		if (bRecolorPending)
		{
			// Prepared off the game thread, as in game.
			bOutPending = true;
			OutError = TEXT("the recolour is being prepared");
			return false;
		}
		if (Recolored.IsEmpty())
		{
			Unchanged.Add(Actor.Key == ESide::Candidate ? TEXT("the candidate") : TEXT("Remastered"));
			continue;
		}
		if (Recolored.Num() != Component->GetNumMaterials())
		{
			OutError = TEXT("the recoloured materials do not match the payload's material slots; no palette");
			return false;
		}
		for (int32 Slot = 0; Slot < Recolored.Num(); ++Slot)
		{
			Component->SetMaterial(Slot, Recolored[Slot]);
		}
		Materials.Append(Recolored);
	}
	for (UMaterialInterface* Material : Materials)
	{
		if (!AcPrepareStudioMaterial(*Material, ShaderPlatform, OutError))
		{
			return false;
		}
	}
	if (!Unchanged.IsEmpty())
	{
		OutNote = FString::Join(Unchanged, TEXT(", ")) + (Palette.Colors.IsEmpty()
			? TEXT(" drawn as authored (no texture change applies to it)")
			: TEXT(" drawn in the default palette (nothing paletted to recolour, or the default palette is unavailable)"));
	}
	return true;
}

