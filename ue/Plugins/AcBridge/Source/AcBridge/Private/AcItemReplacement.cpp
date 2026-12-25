#include "AcItemReplacement.h"

#include "AcBridgeLog.h"
#include "AcCharacterReads.h"
#include "AcCreaturePilotMaterial.h"
#include "AcItemReplacementPrivate.h"
#include "AcRuntimeContentArchive.h"
#include "Dom/JsonObject.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeTexture.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tasks/Task.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Util/AcManifest.h"

// Builds stage payloads under Content (AcBridge.Build.cs). Development builds read the checkout's SourceArt
// first, so an edited payload shows on the next session without a rebuild refreshing the staged copy.
static TArray<FString> AcItemPayloadRoots()
{
	TArray<FString> Roots;
#if !UE_BUILD_SHIPPING
	Roots.Add(FPaths::Combine(FPaths::ProjectDir(), TEXT("SourceArt/Mattekar/Items")));
#endif
	Roots.Add(FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Mattekar/ItemPayloads")));
	return Roots;
}

// The payload slug grammar shared with AcBridge.Build.cs and tools/items/pipeline.py: lowercase words of
// letters and digits joined by single hyphens, at most 64 characters.
static bool AcIsSimpleDirectory(const FString& Directory)
{
	if (Directory.IsEmpty() || Directory.Len() > 64 || Directory.StartsWith(TEXT("-")) ||
		Directory.EndsWith(TEXT("-")) || Directory.Contains(TEXT("--")))
	{
		return false;
	}
	for (const TCHAR Character : Directory)
	{
		if (!FChar::IsDigit(Character) && !(Character >= TEXT('a') && Character <= TEXT('z')) && Character != TEXT('-'))
		{
			return false;
		}
	}
	return true;
}

// Exactly "0x" plus eight hex digits; anything else is refused rather than partially parsed.
static bool AcParseSetupId(const FString& Text, uint32& OutSetupId)
{
	if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x")))
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutSetupId = static_cast<uint32>(FCString::Strtoui64(*Text + 2, nullptr, 16));
	return (OutSetupId >> 24) == 0x02;
}

// A retail Surface id: exactly "0x" plus one to eight hex digits, nonzero.
bool AcParseSurfaceId(const FString& Text, uint32& OutSurfaceId)
{
	if (Text.Len() < 3 || Text.Len() > 10 || !Text.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutSurfaceId = static_cast<uint32>(FCString::Strtoui64(*Text + 2, nullptr, 16));
	return OutSurfaceId != 0;
}

// The Setups that own a payload (rows without alias_of), by directory name: what an inspector lists.
static TMap<FString, uint32>& AcItemBaseSetups()
{
	static TMap<FString, uint32> Bases;
	return Bases;
}

// The remaster batch a base row names ("batch-03"), by directory name, so an inspector can show one batch.
static TMap<FString, FString>& AcItemBatches()
{
	static TMap<FString, FString> Batches;
	return Batches;
}

// The surface maps of the aliases that draw their base's geometry with other surfaces, by Setup.
static TMap<uint32, TMap<uint32, uint32>>& AcItemSurfaceMaps()
{
	static TMap<uint32, TMap<uint32, uint32>> SurfaceMaps;
	return SurfaceMaps;
}

// The authored finishes of the accepted payloads (registrations.json finishes), by payload directory.
static TMap<FString, TMap<uint32, AcItemReplacement::EFinish>>& AcItemAuthoredFinishes()
{
	static TMap<FString, TMap<uint32, AcItemReplacement::EFinish>> Finishes;
	return Finishes;
}

// A row's surface_map ({"0x0800058D": "0x08000AA9", ...}: variant surface -> base surface), empty when it has
// none. False when it is malformed or not one-to-one: the payload's gem tags would then name the wrong surface.
static bool AcReadSurfaceMap(const FJsonObject& Row, TMap<uint32, uint32>& OutSurfaceMap)
{
	OutSurfaceMap.Reset();
	if (!Row.HasField(TEXT("surface_map")))
	{
		return true;
	}
	const TSharedPtr<FJsonObject>* Entries = nullptr;
	if (!Row.TryGetObjectField(TEXT("surface_map"), Entries))
	{
		return false;
	}
	TSet<uint32> BaseSurfaces;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*Entries)->Values)
	{
		FString BaseText;
		uint32 VariantSurface = 0;
		uint32 BaseSurface = 0;
		bool bAlreadyMapped = false;
		if (!AcParseSurfaceId(Entry.Key, VariantSurface) || !Entry.Value->TryGetString(BaseText) ||
			!AcParseSurfaceId(BaseText, BaseSurface) || OutSurfaceMap.Contains(VariantSurface))
		{
			return false;
		}
		BaseSurfaces.Add(BaseSurface, &bAlreadyMapped);
		if (bAlreadyMapped)
		{
			return false;
		}
		OutSurfaceMap.Add(VariantSurface, BaseSurface);
	}
	return true;
}

// The Setups with materials, by Setup (each material's directory a full path, its name the material's slug), and each
// material's Setup by its directory name. A Setup's own payload stands for its own textures, each material for another
// set.
static TMap<uint32, TArray<AcItemReplacement::FMaterial>>& AcItemMaterialSetups()
{
	static TMap<uint32, TArray<AcItemReplacement::FMaterial>> Setups;
	return Setups;
}

static TMap<FString, uint32>& AcItemMaterialOwners()
{
	static TMap<FString, uint32> Owners;
	return Owners;
}

// A SurfaceTexture id: exactly "0x05" plus six hex digits.
static bool AcParseSurfaceTextureId(const FString& Text, uint32& OutTextureId)
{
	uint32 Id = 0;
	if (Text.Len() != 10 || !AcParseSurfaceId(Text, Id) || (Id >> 24) != 0x05)
	{
		return false;
	}
	OutTextureId = Id;
	return true;
}

// One entry of a row's materials ({"directory": "coif-leather", "textures": {"0x05000EC2": "0x05000EC9"}, "batch":
// ...}); false when it is malformed: a directory that is not a simple name, or a texture set that is empty or
// changes a texture to itself.
static bool AcReadMaterial(const FJsonValue& Value, AcItemReplacement::FMaterial& OutMaterial)
{
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	const TSharedPtr<FJsonObject>* Textures = nullptr;
	if (!Value.TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("directory"), OutMaterial.Directory) ||
		!AcIsSimpleDirectory(OutMaterial.Directory) || !(*Entry)->TryGetObjectField(TEXT("textures"), Textures) ||
		(*Textures)->Values.IsEmpty())
	{
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Texture : (*Textures)->Values)
	{
		FString NewText;
		uint32 Old = 0;
		uint32 New = 0;
		if (!AcParseSurfaceTextureId(Texture.Key, Old) || !Texture.Value->TryGetString(NewText) ||
			!AcParseSurfaceTextureId(NewText, New) || Old == New)
		{
			return false;
		}
		OutMaterial.Textures.Add(Old, New);
	}
	(*Entry)->TryGetStringField(TEXT("batch"), OutMaterial.Batch);
	return true;
}

bool AcItemReplacement::ReadMaterials(const FJsonObject& Row, const FString& OwnDirectory,
	TArray<FMaterial>& OutMaterials)
{
	OutMaterials.Reset();
	if (!Row.HasField(TEXT("materials")))
	{
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	bool bValid = Row.TryGetArrayField(TEXT("materials"), Entries) && !Row.HasField(TEXT("alias_of"));
	for (int32 Index = 0; bValid && Index < Entries->Num(); ++Index)
	{
		FMaterial Material;
		bValid = AcReadMaterial(*(*Entries)[Index], Material) && Material.Directory != OwnDirectory;
		for (const FMaterial& Earlier : OutMaterials)
		{
			bValid = bValid && Earlier.Directory != Material.Directory &&
				!Earlier.Textures.OrderIndependentCompareEqual(Material.Textures);
		}
		OutMaterials.Add(MoveTemp(Material));
	}
	if (!bValid)
	{
		OutMaterials.Reset();
	}
	return bValid;
}

// The Setups with weenie variants, by Setup (each variant's directory a full path, empty for retail), and each
// variant's Setup by its directory name.
static TMap<uint32, TArray<AcItemReplacement::FWeenieVariant>>& AcItemWeenieSetups()
{
	static TMap<uint32, TArray<AcItemReplacement::FWeenieVariant>> Setups;
	return Setups;
}

static TMap<FString, uint32>& AcItemVariantOwners()
{
	static TMap<FString, uint32> Owners;
	return Owners;
}

// One entry of a row's weenies ({"directory": "snowball", "wcids": [5762], "batch": ...} or {"retail": true,
// "wcids": [...]}); false when it is malformed.
static bool AcReadWeenieVariant(const FJsonValue& Value, AcItemReplacement::FWeenieVariant& OutVariant)
{
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
	if (!Value.TryGetObject(Entry) || !(*Entry)->TryGetArrayField(TEXT("wcids"), Classes) || Classes->IsEmpty())
	{
		return false;
	}
	bool bRetail = false;
	const bool bHasRetail = (*Entry)->TryGetBoolField(TEXT("retail"), bRetail);
	const bool bHasDirectory = (*Entry)->TryGetStringField(TEXT("directory"), OutVariant.Directory);
	if (bHasRetail && !bRetail)
	{
		return false;
	}
	if (bRetail == bHasDirectory || (bHasDirectory && !AcIsSimpleDirectory(OutVariant.Directory)))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Class : *Classes)
	{
		double Number = 0.0;
		// A JSON number: TryGetNumber would also parse a quoted one.
		if (Class->Type != EJson::Number || !Class->TryGetNumber(Number) || Number < 1.0 || Number > static_cast<double>(MAX_uint32) ||
			Number != FMath::FloorToDouble(Number))
		{
			return false;
		}
		OutVariant.WeenieClassIds.Add(static_cast<uint32>(Number));
	}
	(*Entry)->TryGetStringField(TEXT("batch"), OutVariant.Batch);
	return true;
}

bool AcItemReplacement::ReadWeenieVariants(const FJsonObject& Row, const FString& OwnDirectory,
	TArray<FWeenieVariant>& OutVariants)
{
	OutVariants.Reset();
	if (!Row.HasField(TEXT("weenies")))
	{
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	bool bValid = Row.TryGetArrayField(TEXT("weenies"), Entries) && !Row.HasField(TEXT("alias_of"));
	TSet<uint32> Classes;
	for (int32 Index = 0; bValid && Index < Entries->Num(); ++Index)
	{
		FWeenieVariant Variant;
		bValid = AcReadWeenieVariant(*(*Entries)[Index], Variant) && Variant.Directory != OwnDirectory;
		for (const FWeenieVariant& Earlier : OutVariants)
		{
			bValid = bValid && (Variant.Directory.IsEmpty() || Earlier.Directory != Variant.Directory);
		}
		for (const uint32 Class : Variant.WeenieClassIds)
		{
			bool bSeen = false;
			Classes.Add(Class, &bSeen);
			bValid = bValid && !bSeen;
		}
		OutVariants.Add(MoveTemp(Variant));
	}
	if (!bValid)
	{
		OutVariants.Reset();
	}
	return bValid;
}

TOptional<FString> AcItemReplacement::PickWeenieVariant(TConstArrayView<FWeenieVariant> Variants, uint32 WeenieClassId)
{
	if (WeenieClassId != 0)
	{
		for (const FWeenieVariant& Variant : Variants)
		{
			if (Variant.WeenieClassIds.Contains(WeenieClassId))
			{
				return Variant.Directory;
			}
		}
	}
	return {};
}

// Each valid row of Root's registrations.json: its Setup, directory name and the row itself.
static void AcReadRegistrationRows(const FString& Root,
	TFunctionRef<void(uint32 SetupId, const FString& Directory, const FJsonObject& Row)> Visit)
{
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FPaths::Combine(Root, TEXT("registrations.json"))))
	{
		return;
	}
	TSharedPtr<FJsonObject> Catalog;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Catalog) || !Catalog ||
		Catalog->GetIntegerField(TEXT("version")) != 1 || !Catalog->TryGetArrayField(TEXT("items"), Items))
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT registrations rejected: %s"), *Root);
		return;
	}
	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString SetupText, Directory;
		uint32 SetupId = 0;
		if (!Item->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("setup_id"), SetupText) ||
			!(*Row)->TryGetStringField(TEXT("directory"), Directory) || !AcIsSimpleDirectory(Directory) ||
			!AcParseSetupId(SetupText, SetupId))
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT registration row rejected in %s"), *Root);
			continue;
		}
		Visit(SetupId, Directory, **Row);
	}
}

static const TMap<uint32, FString>& AcItemRegistrations()
{
	static TMap<uint32, FString> Registrations;
	static bool bLoaded = false;
	if (bLoaded)
	{
		return Registrations;
	}
	bLoaded = true;
	for (const FString& Root : AcItemPayloadRoots())
	{
		AcReadRegistrationRows(Root, [&Root](uint32 SetupId, const FString& Directory, const FJsonObject& Row)
		{
			// The first root to register a Setup owns it (the staged copy wins in a packaged build).
			if (Registrations.Contains(SetupId))
			{
				return;
			}
			TMap<uint32, uint32> SurfaceMap;
			if (!AcReadSurfaceMap(Row, SurfaceMap))
			{
				UE_LOG(LogAcObjectMirror, Warning,
					TEXT("AC_ITEM_REPLACEMENT setup 0x%08X rejected in %s: its surface_map is malformed or not one-to-one"),
					SetupId, *Root);
				return;
			}
			TMap<uint32, AcItemReplacement::EFinish> Finishes;
			if (!AcItemReplacement::ReadAuthoredFinishes(Row, Finishes))
			{
				UE_LOG(LogAcObjectMirror, Warning,
					TEXT("AC_ITEM_REPLACEMENT setup 0x%08X rejected in %s: its finishes are malformed"), SetupId, *Root);
				return;
			}
			TArray<AcItemReplacement::FMaterial> Materials;
			const bool bMaterialsValid = AcItemReplacement::ReadMaterials(Row, Directory, Materials);
			TArray<AcItemReplacement::FWeenieVariant> Variants;
			const bool bVariantsValid = AcItemReplacement::ReadWeenieVariants(Row, Directory, Variants);
			// A material's directory is no other payload's, whichever row comes first: neither another material's nor
			// a row's own (an earlier row's, or this one's against an earlier row's material).
			bool bMaterialTaken = AcItemMaterialOwners().Contains(Directory) || AcItemVariantOwners().Contains(Directory);
			TSet<FString> RowPayloads;
			for (const AcItemReplacement::FMaterial& Material : Materials)
			{
				bMaterialTaken = bMaterialTaken || AcItemMaterialOwners().Contains(Material.Directory) ||
					AcItemVariantOwners().Contains(Material.Directory) || AcItemBaseSetups().Contains(Material.Directory);
				RowPayloads.Add(Material.Directory);
			}
			// A weenie variant's directory is no other payload's either, this row's materials included.
			for (const AcItemReplacement::FWeenieVariant& Variant : Variants)
			{
				bMaterialTaken = bMaterialTaken || (!Variant.Directory.IsEmpty() &&
					(AcItemMaterialOwners().Contains(Variant.Directory) || AcItemVariantOwners().Contains(Variant.Directory) ||
						AcItemBaseSetups().Contains(Variant.Directory) || RowPayloads.Contains(Variant.Directory)));
			}
			if (!bVariantsValid)
			{
				// Drawn without them, a snowball would wear the salvage bag's payload.
				UE_LOG(LogAcObjectMirror, Warning,
					TEXT("AC_ITEM_REPLACEMENT setup 0x%08X rejected in %s: its weenie variants are malformed"), SetupId, *Root);
				return;
			}
			if (!bMaterialsValid || bMaterialTaken)
			{
				// Drawn without them, the Setup would paint one material's payload over every other (#4293).
				UE_LOG(LogAcObjectMirror, Warning,
					TEXT("AC_ITEM_REPLACEMENT setup 0x%08X rejected in %s: its materials are malformed, or its payload or "
						"a material's is one another row registers"), SetupId, *Root);
				return;
			}
			if (!SurfaceMap.IsEmpty())
			{
				AcItemSurfaceMaps().Add(SetupId, MoveTemp(SurfaceMap));
			}
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(Root, Directory));
			Registrations.Add(SetupId, Path);
			if (Row.HasField(TEXT("materials")))
			{
				for (AcItemReplacement::FMaterial& Material : Materials)
				{
					AcItemMaterialOwners().Add(Material.Directory, SetupId);
					Material.Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(Root, Material.Directory));
				}
				AcItemMaterialSetups().Add(SetupId, MoveTemp(Materials));
			}
			if (!Variants.IsEmpty())
			{
				for (AcItemReplacement::FWeenieVariant& Variant : Variants)
				{
					if (!Variant.Directory.IsEmpty())
					{
						AcItemVariantOwners().Add(Variant.Directory, SetupId);
						Variant.Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(Root, Variant.Directory));
					}
				}
				AcItemWeenieSetups().Add(SetupId, MoveTemp(Variants));
			}
			if (!Row.HasField(TEXT("alias_of")) && !AcItemBaseSetups().Contains(Directory))
			{
				AcItemBaseSetups().Add(Directory, SetupId);
				if (!Finishes.IsEmpty())
				{
					AcItemAuthoredFinishes().Add(Path, MoveTemp(Finishes));
				}
				FString Batch;
				if (Row.TryGetStringField(TEXT("batch"), Batch) && !Batch.IsEmpty())
				{
					AcItemBatches().Add(Directory, Batch);
				}
			}
		});
	}
	UE_LOG(LogAcObjectMirror, Log, TEXT("AC_ITEM_REPLACEMENT %d registered item(s)"), Registrations.Num());
	return Registrations;
}

FString AcItemReplacement::FindPayload(uint32 SetupId)
{
	const FString* Directory = AcItemRegistrations().Find(SetupId);
	return Directory ? *Directory : FString();
}

TArray<uint32> AcItemReplacement::FindRegisteredSetups(const FString& Directory)
{
	TArray<uint32> Setups;
	for (const TPair<uint32, FString>& Registration : AcItemRegistrations())
	{
		if (!Directory.IsEmpty() && Registration.Value == Directory)
		{
			Setups.Add(Registration.Key);
		}
	}
	Setups.Sort();
	return Setups;
}

const TMap<uint32, uint32>* AcItemReplacement::FindSurfaceMap(uint32 SetupId)
{
	AcItemRegistrations();
	return AcItemSurfaceMaps().Find(SetupId);
}

bool AcItemReplacement::HasMaterials(uint32 SetupId)
{
	AcItemRegistrations();
	return AcItemMaterialSetups().Contains(SetupId);
}

bool AcItemReplacement::DrawsTextureSet(const TMap<uint32, uint32>& Retarget, const TMap<uint32, uint32>& Textures)
{
	int32 Changes = 0;
	for (const TPair<uint32, uint32>& Override : Retarget)
	{
		if (Override.Key == Override.Value)
		{
			continue;
		}
		const uint32* Wanted = Textures.Find(Override.Key);
		if (!Wanted || *Wanted != Override.Value)
		{
			return false;
		}
		++Changes;
	}
	return Changes == Textures.Num();
}

static bool AcReadClassicBinding(uint32 SurfaceId, FAcRuntimeMaterialBindingData& OutBinding, FString& OutError);

// The SurfaceTextures a Setup's Classic mesh draws, from its sections' bindings in the player's corpus; empty without
// the corpus. Cached.
static const TSet<uint32>& AcClassicTextures(uint32 SetupId)
{
	static TMap<uint32, TSet<uint32>> Cache;
	if (const TSet<uint32>* Cached = Cache.Find(SetupId))
	{
		return *Cached;
	}
	TSet<uint32> Textures;
	if (const FAcRuntimeStaticMeshData* Classic = AcItemReplacement::FindClassicMesh(SetupId))
	{
		for (const FAcRuntimeStaticMeshSection& Section : Classic->Sections)
		{
			FAcRuntimeMaterialBindingData Binding;
			FString Error;
			if (AcReadClassicBinding(Section.SurfaceId, Binding, Error) && Binding.TextureSourceId != 0)
			{
				Textures.Add(Binding.TextureSourceId);
			}
		}
	}
	return Cache.Add(SetupId, MoveTemp(Textures));
}

FString AcItemReplacement::FindMaterialPayload(uint32 SetupId, const TMap<uint32, uint32>& Retarget)
{
	const FString Own = FindPayload(SetupId);
	const TArray<FMaterial>* Materials = AcItemMaterialSetups().Find(SetupId);
	if (!Materials)
	{
		return Own;
	}
	// A clothing base can list a change to a texture the world model does not draw (the gauntlets' 0x05002040): it
	// changes nothing here. Without the corpus every override counts.
	const TSet<uint32>& Drawn = AcClassicTextures(SetupId);
	TMap<uint32, uint32> Drawing;
	for (const TPair<uint32, uint32>& Override : Retarget)
	{
		if (Drawn.IsEmpty() || Drawn.Contains(Override.Key))
		{
			Drawing.Add(Override.Key, Override.Value);
		}
	}
	if (DrawsTextureSet(Drawing, {}))
	{
		return Own;
	}
	for (const FMaterial& Material : *Materials)
	{
		if (DrawsTextureSet(Drawing, Material.Textures))
		{
			return Material.Directory;
		}
	}
	return FString();
}

TOptional<FString> AcItemReplacement::FindWeeniePayload(uint32 SetupId, uint32 WeenieClassId)
{
	AcItemRegistrations();
	const TArray<FWeenieVariant>* Variants = AcItemWeenieSetups().Find(SetupId);
	return Variants ? PickWeenieVariant(*Variants, WeenieClassId) : TOptional<FString>();
}

FString AcItemReplacement::FindObjectPayload(uint32 SetupId, uint32 WeenieClassId, const TMap<uint32, uint32>& Retarget)
{
	if (TOptional<FString> Variant = FindWeeniePayload(SetupId, WeenieClassId))
	{
		return MoveTemp(*Variant);
	}
	return FindMaterialPayload(SetupId, Retarget);
}

bool AcItemReplacement::FindVariantWeenies(const FString& Slug, TArray<uint32>& OutWeenieClassIds)
{
	OutWeenieClassIds.Reset();
	AcItemRegistrations();
	const uint32* SetupId = AcItemVariantOwners().Find(Slug);
	const TArray<FWeenieVariant>* Variants = SetupId ? AcItemWeenieSetups().Find(*SetupId) : nullptr;
	if (!Variants)
	{
		return false;
	}
	for (const FWeenieVariant& Variant : *Variants)
	{
		if (!Variant.Directory.IsEmpty() && FPaths::GetCleanFilename(Variant.Directory) == Slug)
		{
			OutWeenieClassIds = Variant.WeenieClassIds;
			return true;
		}
	}
	return false;
}

bool AcItemReplacement::FindMaterialTextures(const FString& Slug, TMap<uint32, uint32>& OutTextures)
{
	OutTextures.Reset();
	AcItemRegistrations();
	const uint32* SetupId = AcItemMaterialOwners().Find(Slug);
	const TArray<FMaterial>* Materials = SetupId ? AcItemMaterialSetups().Find(*SetupId) : nullptr;
	if (!Materials)
	{
		return false;
	}
	for (const FMaterial& Material : *Materials)
	{
		if (FPaths::GetCleanFilename(Material.Directory) == Slug)
		{
			OutTextures = Material.Textures;
			return true;
		}
	}
	return false;
}

static FString& AcCandidateRootOverride()
{
	static FString Root;
	return Root;
}

static FString AcCandidateRoot()
{
#if UE_BUILD_SHIPPING
	return FString();
#else
	const FString& Override = AcCandidateRootOverride();
	return Override.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ItemCandidates")) : Override;
#endif
}

namespace
{
/** The candidates registered under the candidate root, as last read. */
struct FAcItemCandidates
{
	FString Root;
	FDateTime Stamp{FDateTime::MinValue()};
	TMap<uint32, FString> Directories;
	/** Retail-only rows (pipeline batch studio): an item with no payload yet, listed so the studio can draw its
	 *  Classic mesh alone. They name no directory to draw. */
	TSet<uint32> Retail;
	/** Base Setups by directory name, and their batches, as for payloads. */
	TMap<FString, uint32> Bases;
	TMap<FString, FString> Batches;
	/** Authored finishes, by candidate directory, as for payloads. */
	TMap<FString, TMap<uint32, AcItemReplacement::EFinish>> Finishes;
};
}

// Read again whenever the candidate registrations change, so a candidate written during a session lists without
// a restart (its mesh still loads once per session, like a payload's).
static const FAcItemCandidates& AcItemCandidates()
{
	static FAcItemCandidates Candidates;
	const FString Root = AcCandidateRoot();
	const FDateTime Stamp = Root.IsEmpty() ? FDateTime::MinValue()
		: IFileManager::Get().GetTimeStamp(*FPaths::Combine(Root, TEXT("registrations.json")));
	if (Root == Candidates.Root && Stamp == Candidates.Stamp)
	{
		return Candidates;
	}
	Candidates = FAcItemCandidates{};
	Candidates.Root = Root;
	Candidates.Stamp = Stamp;
	if (Stamp != FDateTime::MinValue())
	{
		AcReadRegistrationRows(Root, [&Root](uint32 SetupId, const FString& Directory, const FJsonObject& Row)
		{
			bool bRetail = false;
			TMap<uint32, AcItemReplacement::EFinish> Finishes;
			if (!AcItemReplacement::ReadAuthoredFinishes(Row, Finishes))
			{
				UE_LOG(LogAcObjectMirror, Warning,
					TEXT("AC_ITEM_REPLACEMENT candidate 0x%08X rejected in %s: its finishes are malformed"), SetupId, *Root);
				return;
			}
			if (Row.TryGetBoolField(TEXT("retail"), bRetail) && bRetail)
			{
				Candidates.Retail.Add(SetupId);
			}
			else
			{
				const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(Root, Directory));
				Candidates.Directories.Add(SetupId, Path);
				if (!Finishes.IsEmpty())
				{
					Candidates.Finishes.Add(Path, MoveTemp(Finishes));
				}
			}
			Candidates.Bases.Add(Directory, SetupId);
			FString Batch;
			if (Row.TryGetStringField(TEXT("batch"), Batch) && !Batch.IsEmpty())
			{
				Candidates.Batches.Add(Directory, Batch);
			}
		});
	}
	return Candidates;
}

FString AcItemReplacement::FindCandidate(uint32 SetupId)
{
	const FString* Directory = AcItemCandidates().Directories.Find(SetupId);
	return Directory ? *Directory : FString();
}

#if WITH_DEV_AUTOMATION_TESTS
void AcItemReplacement::SetCandidateRootForTest(const FString& Root)
{
	AcCandidateRootOverride() = Root;
}
#endif

TArray<AcItemReplacement::FRegisteredItem> AcItemReplacement::ListItems()
{
	AcItemRegistrations();
	const FAcItemCandidates& Candidates = AcItemCandidates();
	TArray<FRegisteredItem> Items;
	for (const TPair<FString, uint32>& Base : AcItemBaseSetups())
	{
		const FString* Batch = AcItemBatches().Find(Base.Key);
		Items.Add({Base.Value, Base.Key, Batch ? *Batch : FString(), true, Candidates.Directories.Contains(Base.Value)});
	}
	// A material payload is listed under its own name; it has no candidate (pipeline payload refuses one).
	for (const TPair<uint32, TArray<FMaterial>>& Owned : AcItemMaterialSetups())
	{
		for (const FMaterial& Material : Owned.Value)
		{
			Items.Add({Owned.Key, FPaths::GetCleanFilename(Material.Directory), Material.Batch, true, false});
		}
	}
	// So is a weenie variant; a retail entry draws nothing of its own.
	for (const TPair<uint32, TArray<FWeenieVariant>>& Owned : AcItemWeenieSetups())
	{
		for (const FWeenieVariant& Variant : Owned.Value)
		{
			if (!Variant.Directory.IsEmpty())
			{
				Items.Add({Owned.Key, FPaths::GetCleanFilename(Variant.Directory), Variant.Batch, true, false});
			}
		}
	}
	// An item reviewed for the first time has a candidate and no payload yet; a retail-only row has neither.
	for (const TPair<FString, uint32>& Base : Candidates.Bases)
	{
		if (!AcItemRegistrations().Contains(Base.Value))
		{
			const FString* Batch = Candidates.Batches.Find(Base.Key);
			Items.Add({Base.Value, Base.Key, Batch ? *Batch : FString(), false, Candidates.Directories.Contains(Base.Value)});
		}
	}
	Items.Sort([](const FRegisteredItem& A, const FRegisteredItem& B) { return A.Slug < B.Slug; });
	return Items;
}

uint32 AcItemReplacement::FindItem(const FString& SetupOrSlug)
{
	const FAcItemCandidates& Candidates = AcItemCandidates();
	uint32 SetupId = 0;
	if (AcParseSetupId(SetupOrSlug, SetupId))
	{
		return AcItemRegistrations().Contains(SetupId) || Candidates.Directories.Contains(SetupId) ||
			Candidates.Retail.Contains(SetupId) ? SetupId : 0;
	}
	AcItemRegistrations();
	if (const uint32* Base = AcItemBaseSetups().Find(SetupOrSlug))
	{
		return *Base;
	}
	if (const uint32* Owner = AcItemMaterialOwners().Find(SetupOrSlug))
	{
		return *Owner;
	}
	if (const uint32* Owner = AcItemVariantOwners().Find(SetupOrSlug))
	{
		return *Owner;
	}
	const uint32* Candidate = Candidates.Bases.Find(SetupOrSlug);
	return Candidate ? *Candidate : 0;
}

FString AcItemReplacement::LodDirectory(const FString& Directory, int32 Lod)
{
	return Lod == 0 ? Directory : FPaths::Combine(Directory, FString::Printf(TEXT("lod%d"), Lod));
}

// The player's Classic bound-mesh corpus (Setup meshes and their wield-pose variants), loaded once.
static const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& AcSharedClassicArchive()
{
	static TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive;
	static bool bTried = false;
	if (!bTried)
	{
		bTried = true;
		const FString Path = AcUtil::AcLooseArtifactPath(TEXT("runtime-bound-mesh-corpus.accontent"));
		FString Error;
		Archive = Path.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(Path, Error);
		if (!Archive.IsValid())
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT no Classic mesh corpus (%s): %s"),
				*Path, *Error);
		}
	}
	return Archive;
}

static FAcRuntimeContentArchive* AcClassicArchive()
{
	return AcSharedClassicArchive().Get();
}

// A retail surface's Classic material binding from the player's corpus; false, with the reason, when it has none.
static bool AcReadClassicBinding(uint32 SurfaceId, FAcRuntimeMaterialBindingData& OutBinding, FString& OutError)
{
	FAcRuntimeContentArchive* Archive = AcClassicArchive();
	TArray<uint8> Bytes;
	if (!Archive)
	{
		OutError = TEXT("no Classic mesh corpus");
		return false;
	}
	if (!Archive->Read(EAcRuntimeContentKind::MaterialBinding, SurfaceId, 0, Bytes, OutError) ||
		!FAcRuntimeMaterialBinding::Decode(Bytes, OutBinding, OutError))
	{
		return false;
	}
	if (OutBinding.SurfaceId != SurfaceId)
	{
		OutError = FString::Printf(TEXT("the binding names surface 0x%08X"), OutBinding.SurfaceId);
		return false;
	}
	return true;
}

AcItemReplacement::FFinish AcItemReplacement::FinishFor(const FAcRuntimeMaterialBindingData& Binding)
{
	FFinish Finish;
	Finish.Opacity = 1.0f - FMath::Clamp(Binding.Translucency, 0.0f, 1.0f);
	Finish.Luminosity = FMath::Clamp(Binding.Luminosity, 0.0f, 16.0f);
	// A surface flagged luminous without a luminosity of its own draws full-bright in Classic: lit, plus its own
	// colour once (FAcRuntimeMaterialBinding's EmissiveScale 1), not a glow.
	constexpr uint32 LuminousSurface = 0x40;
	const bool bFlaggedLuminousOnly = (Binding.SurfaceType & LuminousSurface) != 0 && Finish.Luminosity == 0.0f;
	if (bFlaggedLuminousOnly)
	{
		Finish.Luminosity = 1.0f;
	}
	if (Binding.BlendMode == EAcRuntimeMaterialBlendMode::Translucent && Finish.Opacity < 1.0f)
	{
		Finish.Kind = EFinish::Crystal;
	}
	else if (Binding.BlendMode != EAcRuntimeMaterialBlendMode::Additive && Finish.Luminosity > 0.0f)
	{
		Finish.Kind = bFlaggedLuminousOnly ? EFinish::FullBright : EFinish::Glow;
	}
	return Finish;
}

bool AcItemReplacement::ReadAuthoredFinishes(const FJsonObject& Row, TMap<uint32, EFinish>& OutFinishes)
{
	OutFinishes.Reset();
	if (!Row.HasField(TEXT("finishes")))
	{
		return true;
	}
	const TSharedPtr<FJsonObject>* Entries = nullptr;
	if (!Row.TryGetObjectField(TEXT("finishes"), Entries))
	{
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*Entries)->Values)
	{
		FString Name;
		uint32 SurfaceId = 0;
		if (!AcParseSurfaceId(Entry.Key, SurfaceId) || !Entry.Value->TryGetString(Name) ||
			!Name.Equals(TEXT("fullbright"), ESearchCase::CaseSensitive))
		{
			OutFinishes.Reset();
			return false;
		}
		OutFinishes.Add(SurfaceId, EFinish::FullBright);
	}
	return true;
}

bool AcItemReplacement::AuthorFinish(FFinish& InOutFinish, EFinish Authored)
{
	const bool bLuminousOpaque = InOutFinish.Kind == EFinish::Glow || InOutFinish.Kind == EFinish::FullBright;
	if (!bLuminousOpaque || Authored != EFinish::FullBright)
	{
		return false;
	}
	InOutFinish.Kind = Authored;
	return true;
}

static const TCHAR* AcFinishName(AcItemReplacement::EFinish Kind)
{
	switch (Kind)
	{
	case AcItemReplacement::EFinish::FullBright:
		return TEXT("fullbright");
	case AcItemReplacement::EFinish::Glow:
		return TEXT("glow");
	case AcItemReplacement::EFinish::Crystal:
		return TEXT("crystal");
	default:
		return TEXT("plain");
	}
}

// The finishes registrations.json authors for a payload or candidate directory; null when it authors none.
static const TMap<uint32, AcItemReplacement::EFinish>* AcFindAuthoredFinishes(const FString& Directory)
{
	if (const TMap<uint32, AcItemReplacement::EFinish>* Accepted = AcItemAuthoredFinishes().Find(Directory))
	{
		return Accepted;
	}
	return AcItemCandidates().Finishes.Find(Directory);
}

void AcItemReplacement::SplitByFinish(FAcRuntimeStaticMeshData& Mesh, TArray<uint32>& TriangleSurfaces,
	const TMap<uint32, FFinish>& Finishes)
{
	const int32 Triangles = Mesh.Indices.Num() / 3;
	// Each triangle's section key: 0 for Plain, else its surface.
	TArray<uint32> Keys;
	Keys.Init(0, Triangles);
	if (TriangleSurfaces.Num() == Triangles)
	{
		for (int32 Triangle = 0; Triangle < Triangles; ++Triangle)
		{
			const FFinish* Finish = Finishes.Find(TriangleSurfaces[Triangle]);
			Keys[Triangle] = Finish && Finish->Kind != EFinish::Plain ? TriangleSurfaces[Triangle] : 0;
		}
	}
	TArray<uint32> Order;
	for (const uint32 Key : Keys)
	{
		Order.AddUnique(Key);
	}
	Order.Sort();
	TArray<uint32> Indices;
	Indices.Reserve(Mesh.Indices.Num());
	TArray<uint32> Surfaces;
	Surfaces.Reserve(TriangleSurfaces.Num());
	TArray<FAcRuntimeStaticMeshSection> Sections;
	for (const uint32 Key : Order)
	{
		FAcRuntimeStaticMeshSection& Section = Sections.Add_GetRef({Key, static_cast<uint32>(Indices.Num()), 0});
		for (int32 Triangle = 0; Triangle < Triangles; ++Triangle)
		{
			if (Keys[Triangle] != Key)
			{
				continue;
			}
			Indices.Append(&Mesh.Indices[Triangle * 3], 3);
			if (TriangleSurfaces.Num() == Triangles)
			{
				Surfaces.Add(TriangleSurfaces[Triangle]);
			}
		}
		Section.IndexCount = static_cast<uint32>(Indices.Num()) - Section.FirstIndex;
	}
	Mesh.Indices = MoveTemp(Indices);
	Mesh.Sections = MoveTemp(Sections);
	if (TriangleSurfaces.Num() == Triangles)
	{
		TriangleSurfaces = MoveTemp(Surfaces);
	}
}

// The Setup whose payload or candidate Directory is (its base, never an alias): the payload's tags name its surfaces.
static uint32 AcPayloadSetup(const FString& Directory)
{
	const FString Name = FPaths::GetCleanFilename(Directory);
	AcItemRegistrations();
	if (const uint32* Base = AcItemBaseSetups().Find(Name); Base && AcItemReplacement::FindPayload(*Base) == Directory)
	{
		return *Base;
	}
	// A material payload stands in for its Setup's surfaces, as its own payload does (#4293).
	if (const uint32* Owner = AcItemMaterialOwners().Find(Name))
	{
		return *Owner;
	}
	const uint32* Candidate = AcItemCandidates().Bases.Find(Name);
	return Candidate && AcItemReplacement::FindCandidate(*Candidate) == Directory ? *Candidate : 0;
}

TMap<uint32, AcItemReplacement::FFinish> AcItemPayloadFinishes(const FString& Directory,
	const TArray<TArray<uint32>>& TriangleSurfaces)
{
	TMap<uint32, AcItemReplacement::FFinish> Finishes;
	// A directory no registered Setup or candidate owns has no surfaces to look up.
	if (AcPayloadSetup(Directory) == 0 || !AcClassicArchive())
	{
		return Finishes;
	}
	TSet<uint32> Surfaces;
	for (const TArray<uint32>& Lod : TriangleSurfaces)
	{
		Surfaces.Append(Lod);
	}
	Surfaces.Remove(0);
	const TMap<uint32, AcItemReplacement::EFinish>* Authored = AcFindAuthoredFinishes(Directory);
	FString Names;
	for (const uint32 SurfaceId : Surfaces)
	{
		FString Error;
		FAcRuntimeMaterialBindingData Binding;
		if (!AcReadClassicBinding(SurfaceId, Binding, Error))
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s: surface 0x%08X has no Classic binding (%s); "
				"its parts draw plain"), *Directory, SurfaceId, *Error);
			continue;
		}
		AcItemReplacement::FFinish Finish = AcItemReplacement::FinishFor(Binding);
		const TCHAR* Source = TEXT("");
		if (const AcItemReplacement::EFinish* Kind = Authored ? Authored->Find(SurfaceId) : nullptr)
		{
			if (AcItemReplacement::AuthorFinish(Finish, *Kind))
			{
				Source = TEXT(", authored");
			}
			else
			{
				UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s: surface 0x%08X cannot draw %s (retail "
					"draws it %s); keeping that"), *Directory, SurfaceId, AcFinishName(*Kind), AcFinishName(Finish.Kind));
			}
		}
		if (Finish.Kind != AcItemReplacement::EFinish::Plain)
		{
			Finishes.Add(SurfaceId, Finish);
			Names += FString::Printf(TEXT(" 0x%08X=%s(opacity %.2f, luminosity %.2f%s)"), SurfaceId,
				AcFinishName(Finish.Kind), Finish.Opacity, Finish.Luminosity, Source);
		}
	}
	UE_CLOG(!Names.IsEmpty(), LogAcObjectMirror, Log, TEXT("AC_ITEM_REPLACEMENT %s finishes:%s"), *Directory, *Names);
	return Finishes;
}

// How far apart (degrees) two mapped surfaces' dominant hues must be for the alias to shift its parts' hue: the
// Weeping set's pairs keep theirs, the elemental crystals turn a third of the wheel or more. tools/items/retail_mesh.py
// reports the pairs past the same shift when it aliases.
static constexpr float AcSurfaceTintHueShift = 15.0f;

// The sRGB texels a Classic surface shows: its texture's, or its one solid colour when it has none.
static bool AcClassicSurfaceTexels(uint32 SurfaceId, TArray<FColor>& OutTexels, FString& OutError)
{
	FAcRuntimeMaterialBindingData Binding;
	if (!AcReadClassicBinding(SurfaceId, Binding, OutError))
	{
		return false;
	}
	if (Binding.TextureSourceId == 0)
	{
		OutTexels = {FColor(static_cast<uint8>(Binding.ColorArgb >> 16), static_cast<uint8>(Binding.ColorArgb >> 8),
			static_cast<uint8>(Binding.ColorArgb), 255)};
		return true;
	}
	TArray<uint8> Bytes;
	FAcRuntimeTextureData Texture;
	if (!AcClassicArchive()->Read(EAcRuntimeContentKind::Texture2D, Binding.TextureSourceId, Binding.TextureVariant, Bytes,
		OutError) || !FAcRuntimeTexture::Decode(Bytes, Texture, OutError))
	{
		return false;
	}
	if (!FAcRuntimeTexture::DecodeTexels(Texture, OutTexels))
	{
		OutError = FString::Printf(TEXT("texture 0x%08X has no pixels"), Binding.TextureSourceId);
		return false;
	}
	return true;
}

bool AcItemReplacement::FindSurfaceTint(uint32 BaseSurface, TConstArrayView<FColor> VariantTexels,
	FSurfaceTint& OutTint)
{
	// The base surface's hue, unset when it has none (or no Classic colour), per surface.
	static TMap<uint32, TOptional<float>> BaseHues;
	TOptional<float>* BaseHue = BaseHues.Find(BaseSurface);
	if (!BaseHue)
	{
		BaseHue = &BaseHues.Add(BaseSurface);
		TArray<FColor> BaseTexels;
		FString Error;
		float Hue = 0.0f;
		if (!AcClassicSurfaceTexels(BaseSurface, BaseTexels, Error))
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT surface 0x%08X has no Classic colour (%s); "
				"aliases draw its parts as the base does"), BaseSurface, *Error);
		}
		else if (FindDominantHue(BaseTexels, Hue))
		{
			*BaseHue = Hue;
		}
	}
	// A side without a clear hue (the grip's greys) has none to shift from or to; its parts keep their look.
	OutTint = {};
	if (!BaseHue->IsSet() || !FindDominantHue(VariantTexels, OutTint.VariantHue))
	{
		return false;
	}
	OutTint.BaseHue = BaseHue->GetValue();
	return FMath::Abs(FMath::FindDeltaAngleDegrees(OutTint.BaseHue, OutTint.VariantHue)) > AcSurfaceTintHueShift;
}

const TMap<uint32, AcItemReplacement::FSurfaceTint>& AcItemReplacement::FindSurfaceTints(uint32 SetupId)
{
	// Per Setup, on the heap so a reference handed out survives the map growing.
	static TMap<uint32, TUniquePtr<TMap<uint32, FSurfaceTint>>> TintsBySetup;
	if (const TUniquePtr<TMap<uint32, FSurfaceTint>>* Cached = TintsBySetup.Find(SetupId))
	{
		return **Cached;
	}
	TMap<uint32, FSurfaceTint>& Tints = *TintsBySetup.Add(SetupId, MakeUnique<TMap<uint32, FSurfaceTint>>());
	const TMap<uint32, uint32>* SurfaceMap = FindSurfaceMap(SetupId);
	if (!SurfaceMap || !AcClassicArchive())
	{
		return Tints;
	}
	FString Names;
	for (const TPair<uint32, uint32>& Mapped : *SurfaceMap)
	{
		TArray<FColor> VariantTexels;
		FString Error;
		if (!AcClassicSurfaceTexels(Mapped.Key, VariantTexels, Error))
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT setup 0x%08X: no colour for surface 0x%08X (%s); "
				"its parts draw as the base's 0x%08X"), SetupId, Mapped.Key, *Error, Mapped.Value);
			continue;
		}
		FSurfaceTint Tint;
		if (FindSurfaceTint(Mapped.Value, VariantTexels, Tint))
		{
			Tints.Add(Mapped.Value, Tint);
			Names += FString::Printf(TEXT(" 0x%08X->0x%08X hue %.0f->%.0f"), Mapped.Key, Mapped.Value, Tint.BaseHue,
				Tint.VariantHue);
		}
	}
	UE_CLOG(!Names.IsEmpty(), LogAcObjectMirror, Log, TEXT("AC_ITEM_REPLACEMENT setup 0x%08X shifts its surfaces:%s"),
		SetupId, *Names);
	return Tints;
}

using FAcClassicMeshPtr = TSharedPtr<FAcRuntimeStaticMeshData, ESPMode::ThreadSafe>;

/** The Classic meshes read so far, null for one that is missing. Game thread only. */
static TMap<uint32, FAcClassicMeshPtr> AcClassicMeshes;
/** Those PrepareClassicMesh has a worker reading. */
static TMap<uint32, UE::Tasks::TTask<FAcClassicMeshPtr>> AcClassicMeshReads;

static FAcClassicMeshPtr AcReadClassicMesh(const FAcRuntimeContentArchive& Archive, uint32 SetupId)
{
	TArray<uint8> Bytes;
	FString Error;
	FAcRuntimeStaticMeshData Mesh;
	if (!Archive.Read(EAcRuntimeContentKind::StaticMesh, SetupId, 0, Bytes, Error) ||
		!FAcRuntimeStaticMesh::Decode(Bytes, Mesh, Error))
	{
		return nullptr;
	}
	return MakeShared<FAcRuntimeStaticMeshData, ESPMode::ThreadSafe>(MoveTemp(Mesh));
}

const FAcRuntimeStaticMeshData* AcItemReplacement::FindClassicMesh(uint32 SetupId)
{
	if (const FAcClassicMeshPtr* Cached = AcClassicMeshes.Find(SetupId))
	{
		return Cached->Get();
	}
	const FAcRuntimeContentArchive* Archive = AcClassicArchive();
	return AcClassicMeshes.Add(SetupId, Archive ? AcReadClassicMesh(*Archive, SetupId) : nullptr).Get();
}

bool AcItemReplacement::PrepareClassicMesh(uint32 SetupId)
{
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive = AcSharedClassicArchive();
	if (AcClassicMeshes.Contains(SetupId) || !Archive || !Archive->Contains(EAcRuntimeContentKind::StaticMesh, SetupId, 0))
	{
		AcClassicMeshReads.Remove(SetupId);
		return true;
	}
	UE::Tasks::TTask<FAcClassicMeshPtr>* Read = AcClassicMeshReads.Find(SetupId);
	if (!Read)
	{
		Read = &AcClassicMeshReads.Add(SetupId, UE::Tasks::Launch(TEXT("AcClassicMesh"),
			[Archive, SetupId] { return AcReadClassicMesh(*Archive, SetupId); }, UE::Tasks::ETaskPriority::High));
		AcCharacterReads::Add(*Read);
	}
	if (!Read->IsCompleted())
	{
		return false;
	}
	AcClassicMeshes.Add(SetupId, Read->GetResult());
	AcClassicMeshReads.Remove(SetupId);
	return true;
}

AcItemReplacement::FFinish AcItemReplacement::FindClassicFinish(uint32 SurfaceId)
{
	static TMap<uint32, FFinish> Finishes;
	if (const FFinish* Known = Finishes.Find(SurfaceId))
	{
		return *Known;
	}
	FAcRuntimeMaterialBindingData Binding;
	FString Error;
	const FFinish Finish = SurfaceId != 0 && AcReadClassicBinding(SurfaceId, Binding, Error) ? FinishFor(Binding) : FFinish{};
	return Finishes.Add(SurfaceId, Finish);
}

TArray<FVector3f> AcItemReplacement::FindCrystalPoints(const FAcRuntimeStaticMeshData& Mesh,
	TConstArrayView<FVector3f> PosedVerticesCm, const FString& PayloadDirectory)
{
	TArray<FVector3f> Points;
	for (const FAcRuntimeStaticMeshSection& Section : Mesh.Sections)
	{
		const FFinish Finish = PayloadDirectory.IsEmpty() ? FindClassicFinish(Section.SurfaceId)
			: FindPayloadFinish(PayloadDirectory, Section.SurfaceId);
		if (Finish.Kind != EFinish::Crystal)
		{
			continue;
		}
		const uint32 Last = FMath::Min<uint32>(Section.FirstIndex + Section.IndexCount, Mesh.Indices.Num());
		for (uint32 First = Section.FirstIndex; First + 2 < Last; First += 3)
		{
			const uint32 A = Mesh.Indices[First];
			const uint32 B = Mesh.Indices[First + 1];
			const uint32 C = Mesh.Indices[First + 2];
			if (!PosedVerticesCm.IsValidIndex(A) || !PosedVerticesCm.IsValidIndex(B) || !PosedVerticesCm.IsValidIndex(C))
			{
				continue;
			}
			const FVector3f& PA = PosedVerticesCm[A];
			const FVector3f& PB = PosedVerticesCm[B];
			const FVector3f& PC = PosedVerticesCm[C];
			Points.Append({PA, PB, PC, (PA + PB) * 0.5f, (PB + PC) * 0.5f, (PC + PA) * 0.5f, (PA + PB + PC) / 3.0f});
		}
	}
	return Points;
}

bool AcItemReplacement::FindPoseTransform(uint32 SetupId, uint32 Variant, FTransform& OutTransform)
{
	OutTransform = FTransform::Identity;
	if (Variant == 0)
	{
		return true;
	}
	static TMap<uint64, TOptional<FTransform>> Solved;
	const uint64 Key = (static_cast<uint64>(SetupId) << 32) | Variant;
	if (const TOptional<FTransform>* Cached = Solved.Find(Key))
	{
		if (Cached->IsSet())
		{
			OutTransform = Cached->GetValue();
		}
		return Cached->IsSet();
	}
	FAcRuntimeContentArchive* Archive = AcClassicArchive();
	TOptional<FTransform>& Result = Solved.Add(Key);
	if (!Archive)
	{
		return false;
	}
	// A setup that carries no variant for this placement renders its canonical mesh, as Classic does.
	if (!Archive->Contains(EAcRuntimeContentKind::StaticMesh, SetupId, Variant))
	{
		Result = FTransform::Identity;
		return true;
	}
	TArray<uint8> Payload;
	FString Error;
	FAcRuntimeStaticMeshData Canonical, Posed;
	if (Archive->Read(EAcRuntimeContentKind::StaticMesh, SetupId, 0, Payload, Error) &&
		FAcRuntimeStaticMesh::Decode(Payload, Canonical, Error) &&
		Archive->Read(EAcRuntimeContentKind::StaticMesh, SetupId, Variant, Payload, Error) &&
		FAcRuntimeStaticMesh::Decode(Payload, Posed, Error) &&
		SolvePoseTransform(Canonical, Posed, OutTransform))
	{
		Result = OutTransform;
		return true;
	}
	UE_LOG(LogAcObjectMirror, Warning,
		TEXT("AC_ITEM_REPLACEMENT no rigid pose for setup 0x%08X variant %u (%d vs %d vertices, %s); keeping Classic"),
		SetupId, Variant, Canonical.Vertices.Num(), Posed.Vertices.Num(), *Error);
	return false;
}
