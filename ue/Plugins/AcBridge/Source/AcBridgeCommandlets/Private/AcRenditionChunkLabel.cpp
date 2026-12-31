#include "AcRenditionChunkLabel.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/PrimaryAssetLabel.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcRenditionChunkLabel, Log, All);

namespace
{
	bool IsLowerHexSha256(const FString& Value)
	{
		if (Value.Len() != 64)
		{
			return false;
		}
		for (const TCHAR Ch : Value)
		{
			if (!((Ch >= TEXT('0') && Ch <= TEXT('9')) ||
				(Ch >= TEXT('a') && Ch <= TEXT('f'))))
			{
				return false;
			}
		}
		return true;
	}
}

int32 UAcRenditionChunkLabelCommandlet::Main(const FString& Params)
{
	FString SelectionPath;
	if (!FParse::Value(*Params, TEXT("Selection="), SelectionPath) || SelectionPath.IsEmpty())
	{
		UE_LOG(LogAcRenditionChunkLabel, Error, TEXT("-Selection=<cook_selection.json> is required"));
		return 1;
	}
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *SelectionPath))
	{
		UE_LOG(LogAcRenditionChunkLabel, Error, TEXT("selection is unavailable: %s"), *SelectionPath);
		return 1;
	}
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	FString Schema;
	FString CatalogSha256;
	FString SelectionSha256;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root ||
		Root->Values.Num() != 4 ||
		!Root->TryGetStringField(TEXT("schema"), Schema) ||
		Schema != TEXT("mattekar.rendition-cook-selection.v1") ||
		!Root->TryGetStringField(TEXT("catalog_sha256"), CatalogSha256) ||
		!Root->TryGetStringField(TEXT("selection_sha256"), SelectionSha256) ||
		!IsLowerHexSha256(CatalogSha256) || !IsLowerHexSha256(SelectionSha256) ||
		!Root->TryGetArrayField(TEXT("objects"), Rows) || !Rows ||
		Rows->IsEmpty() || Rows->Num() > 262144)
	{
		UE_LOG(LogAcRenditionChunkLabel, Error, TEXT("selection schema/objects are invalid"));
		return 1;
	}
	TArray<TSoftObjectPtr<UObject>> Assets;
	Assets.Reserve(Rows->Num());
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(
		TEXT("AssetRegistry")).Get();
	FString Previous;
	for (const TSharedPtr<FJsonValue>& Value : *Rows)
	{
		const TSharedPtr<FJsonObject> Row = Value->AsObject();
		FString ObjectPath;
		FString ExpectedClass;
		if (!Row || Row->Values.Num() != 2 ||
			!Row->TryGetStringField(TEXT("object_path"), ObjectPath) ||
			!Row->TryGetStringField(TEXT("expected_class"), ExpectedClass) ||
			!ObjectPath.StartsWith(TEXT("/Game/AcAssets/")) ||
			!ExpectedClass.StartsWith(TEXT("/Script/")) ||
			(!Previous.IsEmpty() && ObjectPath.Compare(Previous, ESearchCase::CaseSensitive) <= 0))
		{
			UE_LOG(LogAcRenditionChunkLabel, Error, TEXT("selection object paths are invalid/noncanonical"));
			return 1;
		}
		const FSoftObjectPath SoftPath(ObjectPath);
		const FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(SoftPath);
		if (!SoftPath.IsValid() || !AssetData.IsValid() ||
			AssetData.AssetClassPath.ToString() != ExpectedClass)
		{
			UE_LOG(LogAcRenditionChunkLabel, Error,
				TEXT("selection object is missing or has the wrong class: %s expected %s"),
				*ObjectPath, *ExpectedClass);
			return 1;
		}
		Assets.Emplace(SoftPath);
		Previous = MoveTemp(ObjectPath);
	}

	const FString PackageName = TEXT("/Game/AcAssets/PA_AcAssetsChunk");
	const FName AssetName(TEXT("PA_AcAssetsChunk"));
	UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
	if (!Package)
	{
		Package = CreatePackage(*PackageName);
	}
	UPrimaryAssetLabel* Label = FindObject<UPrimaryAssetLabel>(Package, *AssetName.ToString());
	const bool bCreated = Label == nullptr;
	if (!Label)
	{
		Label = NewObject<UPrimaryAssetLabel>(
			Package, AssetName, RF_Public | RF_Standalone | RF_Transactional);
	}
	if (!Label)
	{
		UE_LOG(LogAcRenditionChunkLabel, Error, TEXT("PrimaryAssetLabel allocation failed"));
		return 1;
	}
	Label->Rules.Priority = 0;
	Label->Rules.ChunkId = 1;
	// The roots are the exact catalog selection; recurse only through their dependency
	// graph so shared material shaders follow those roots into chunk 1. Directory
	// membership never widens the selected roots.
	Label->Rules.bApplyRecursively = true;
	Label->Rules.CookRule = EPrimaryAssetCookRule::AlwaysCook;
	Label->bLabelAssetsInMyDirectory = false;
	Label->bIsRuntimeLabel = false;
	Label->bIncludeRedirectors = false;
	Label->ExplicitAssets = MoveTemp(Assets);
	Label->UpdateAssetBundleData();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Label);
	}
	Label->MarkPackageDirty();
	const FString Filename = FPackageName::LongPackageNameToFilename(
		PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	if (!UPackage::SavePackage(Package, Label, *Filename, SaveArgs))
	{
		UE_LOG(LogAcRenditionChunkLabel, Error, TEXT("PrimaryAssetLabel save failed: %s"), *Filename);
		return 1;
	}
	UE_LOG(LogAcRenditionChunkLabel, Display,
		TEXT("MATTEKAR_RENDITION_CHUNK_LABEL PASS objects=%d"), Label->ExplicitAssets.Num());
	return 0;
}
