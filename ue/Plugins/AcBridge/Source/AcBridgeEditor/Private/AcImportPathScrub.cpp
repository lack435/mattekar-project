#include "AcImportPathScrub.h"

#include "Editor.h"
#include "EditorFramework/AssetImportData.h"
#include "InterchangeAssetImportData.h"
#include "InterchangeManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Subsystems/ImportSubsystem.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcImportPathScrub, Log, All);

namespace
{
	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle InterchangePostImportHandle;
	FDelegateHandle InterchangePreDestroyHandle;
	FDelegateHandle LegacyPostImportHandle;
	FDelegateHandle LegacyReimportHandle;

	FString ScrubProjectDir()
	{
		FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		FPaths::NormalizeDirectoryName(ProjectDir);
		return ProjectDir;
	}

	/** A checkout-relative stand-in for a recorded source file. */
	FString NeutralSource(const FString& Recorded, const FString& ProjectDir)
	{
		FString Path = Recorded;
		FPaths::NormalizeFilename(Path);
		const int32 SourceArt = Path.Find(TEXT("/SourceArt/"));
		if (SourceArt != INDEX_NONE)
		{
			return ProjectDir / Path.Mid(SourceArt + 1);
		}
		return ProjectDir / TEXT("Saved/GeneratedImport") / FPaths::GetCleanFilename(Path);
	}

	/**
	 * The import data the asset references (its AssetImportData property), which is what Reimport
	 * reads and what the package saves. Not just any inner UAssetImportData: an Interchange import
	 * assigns a new object rather than filling in the old one, and the one it replaced (for a new
	 * texture, the empty one UTexture creates for itself) stays an inner of the asset until a
	 * garbage collection, or longer while the undo buffer holds it.
	 */
	UAssetImportData* FindImportData(UObject& Asset)
	{
		for (TFieldIterator<FObjectPropertyBase> Property(Asset.GetClass()); Property; ++Property)
		{
			if (Property->ArrayDim != 1 || !Property->PropertyClass
				|| !Property->PropertyClass->IsChildOf(UAssetImportData::StaticClass()))
			{
				continue;
			}
			if (UAssetImportData* Data =
				Cast<UAssetImportData>(Property->GetObjectPropertyValue_InContainer(&Asset)))
			{
				return Data;
			}
		}
		return nullptr;
	}

	/** A long package name from a /Game/... package or object path, or a repo path
	    (ue/Content/....uasset). */
	FString ToPackageName(const FString& Entry)
	{
		FString Name = Entry.TrimStartAndEnd();
		Name.ReplaceInline(TEXT("\\"), TEXT("/"));
		const int32 Content = Name.Find(TEXT("ue/Content/"));
		if (Name.EndsWith(TEXT(".uasset")) && Content != INDEX_NONE)
		{
			return TEXT("/Game/") + FPaths::ChangeExtension(Name.Mid(Content + 11), TEXT(""));
		}
		return FPackageName::ObjectPathToPackageName(Name);
	}

	/** The checkout-relative stand-in for each of Data's recorded sources. */
	TArray<FString> NeutralSources(const UAssetImportData& Data, TArray<FString>& OutSources)
	{
		const FString ProjectDir = ScrubProjectDir();
		OutSources = Data.ExtractFilenames();
		TArray<FString> Neutral;
		for (const FString& Source : OutSources)
		{
			Neutral.Add(NeutralSource(Source, ProjectDir));
		}
		return Neutral;
	}

	/** True when scrubbing would change nothing: every source is already stored in its
	    checkout-relative form and no Interchange node id or pipeline is left. */
	bool IsImportDataNeutral(const UObject& Asset, const UAssetImportData& Data)
	{
		if (const UInterchangeAssetImportData* Interchange = Cast<UInterchangeAssetImportData>(&Data))
		{
			if (!Interchange->NodeUniqueID.IsEmpty() || Interchange->GetPipelines().Num() > 0)
			{
				return false;
			}
		}
		TArray<FString> Sources;
		const TArray<FString> Neutral = NeutralSources(Data, Sources);
		const TArray<FAssetImportInfo::FSourceFile>& Stored = Data.SourceData.SourceFiles;
		if (Stored.Num() != Neutral.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Neutral.Num(); ++Index)
		{
			if (Stored[Index].RelativeFilename !=
				UAssetImportData::SanitizeImportFilename(Neutral[Index], Asset.GetPackage()))
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * Re-points Data's sources at checkout-relative paths and clears the Interchange node id,
	 * node graph and pipelines, in memory. OutChange reads "<sources> -> <neutral sources>".
	 */
	void ScrubImportData(UObject& Asset, UAssetImportData& Data, bool bDryRun, FString& OutChange)
	{
		TArray<FString> Sources;
		const TArray<FString> Neutral = NeutralSources(Data, Sources);
		OutChange = FString::Printf(TEXT("%s -> %s"),
			*FString::Join(Sources, TEXT(", ")), *FString::Join(Neutral, TEXT(", ")));
		if (bDryRun)
		{
			return;
		}

		Asset.Modify();
		if (UInterchangeAssetImportData* Interchange = Cast<UInterchangeAssetImportData>(&Data))
		{
			Interchange->NodeUniqueID.Reset();
			Interchange->SetNodeContainer(NewObject<UInterchangeBaseNodeContainer>(GetTransientPackage()));
			Interchange->SetPipelines({});
		}
		for (int32 Index = 0; Index < Neutral.Num(); ++Index)
		{
			Data.UpdateFilenameOnly(Neutral[Index], Index);
		}
		Asset.GetPackage()->MarkPackageDirty();
	}

	void AutoScrubImportedAsset(UObject* Asset)
	{
		FString Change;
		if (UAcImportPathScrub::ScrubImportedAsset(Asset, Change))
		{
			UE_LOG(LogAcImportPathScrub, Display, TEXT("scrubbed import paths of %s: %s"),
				*Asset->GetPackage()->GetName(), *Change);
		}
	}

	void BindAutoScrub()
	{
		if (!InterchangePostImportHandle.IsValid())
		{
			UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();
			InterchangePostImportHandle = Manager.OnAssetPostImport.AddStatic(&AutoScrubImportedAsset);
			// The manager and its delegates go away at engine pre-exit, usually before module
			// shutdown; after that there is nothing left to unbind from.
			InterchangePreDestroyHandle = Manager.OnPreDestroyInterchangeManager.AddLambda([]()
			{
				InterchangePostImportHandle.Reset();
				InterchangePreDestroyHandle.Reset();
			});
		}
		UImportSubsystem* ImportSubsystem =
			GEditor ? GEditor->GetEditorSubsystem<UImportSubsystem>() : nullptr;
		if (ImportSubsystem && !LegacyPostImportHandle.IsValid())
		{
			LegacyPostImportHandle = ImportSubsystem->OnAssetPostImport.AddLambda(
				[](UFactory*, UObject* Asset) { AutoScrubImportedAsset(Asset); });
			LegacyReimportHandle = ImportSubsystem->OnAssetReimport.AddStatic(&AutoScrubImportedAsset);
		}
	}
}

bool UAcImportPathScrub::IsCommittedContentPackage(const FString& PackageName)
{
	return PackageName.StartsWith(TEXT("/Game/Mattekar/"));
}

bool UAcImportPathScrub::ScrubImportedAsset(UObject* Asset, FString& OutChange)
{
	if (!IsValid(Asset) || !IsCommittedContentPackage(Asset->GetPackage()->GetName()))
	{
		return false;
	}
	UAssetImportData* Data = FindImportData(*Asset);
	// Import completion can report the same asset more than once; only the first call changes it.
	if (!Data || IsImportDataNeutral(*Asset, *Data))
	{
		return false;
	}
	ScrubImportData(*Asset, *Data, /*bDryRun*/ false, OutChange);
	return true;
}

void UAcImportPathScrub::RegisterAutoScrub()
{
	// The import subsystem and the Interchange manager exist once the engine is up.
	if (GEngine && GEngine->IsInitialized())
	{
		BindAutoScrub();
	}
	else if (!PostEngineInitHandle.IsValid())
	{
		PostEngineInitHandle = FCoreDelegates::OnPostEngineInit.AddStatic(&BindAutoScrub);
	}
}

void UAcImportPathScrub::UnregisterAutoScrub()
{
	FCoreDelegates::OnPostEngineInit.Remove(PostEngineInitHandle);
	PostEngineInitHandle.Reset();
	// Both handles are reset together when the manager is destroyed, so a valid handle means
	// the manager is still alive (a module unload before engine exit).
	if (InterchangePostImportHandle.IsValid())
	{
		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();
		Manager.OnAssetPostImport.Remove(InterchangePostImportHandle);
		Manager.OnPreDestroyInterchangeManager.Remove(InterchangePreDestroyHandle);
	}
	InterchangePostImportHandle.Reset();
	InterchangePreDestroyHandle.Reset();
	if (UImportSubsystem* ImportSubsystem = GEditor ? GEditor->GetEditorSubsystem<UImportSubsystem>() : nullptr)
	{
		ImportSubsystem->OnAssetPostImport.Remove(LegacyPostImportHandle);
		ImportSubsystem->OnAssetReimport.Remove(LegacyReimportHandle);
	}
	LegacyPostImportHandle.Reset();
	LegacyReimportHandle.Reset();
}

int32 UAcImportPathScrub::ScrubImportPaths(const TArray<FString>& Packages, bool bDryRun, TArray<FString>& OutReport)
{
	int32 Failed = 0;
	for (const FString& Entry : Packages)
	{
		if (Entry.TrimStartAndEnd().IsEmpty())
		{
			continue;
		}
		const FString PackageName = ToPackageName(Entry);
		// LoadPackage accepts short and absolute names that LongPackageNameToFilename then
		// rejects fatally, so only long package names get this far.
		if (!FPackageName::IsValidLongPackageName(PackageName))
		{
			OutReport.Add(FString::Printf(TEXT("FAIL %s: not a long package name"), *Entry));
			++Failed;
			continue;
		}
		// A package already in memory (an import not saved yet) is scrubbed as it is there.
		UPackage* Package = FindPackage(nullptr, *PackageName);
		if (!Package)
		{
			Package = LoadPackage(nullptr, *PackageName, LOAD_None);
		}
		UObject* Asset = Package ? Package->FindAssetInPackage() : nullptr;
		UAssetImportData* Data = Asset ? FindImportData(*Asset) : nullptr;
		if (!Data)
		{
			OutReport.Add(FString::Printf(TEXT("FAIL %s: no asset or import data"), *PackageName));
			++Failed;
			continue;
		}
		// An imported asset records at least one source. Import data with none is not what the
		// package saves, so scrubbing it would leave the real paths in place and report success.
		if (Data->SourceData.SourceFiles.IsEmpty())
		{
			OutReport.Add(FString::Printf(TEXT("FAIL %s: import data records no source"), *PackageName));
			++Failed;
			continue;
		}

		FString Sources;
		ScrubImportData(*Asset, *Data, bDryRun, Sources);
		const FString Change = PackageName + TEXT(": ") + Sources;
		if (bDryRun)
		{
			OutReport.Add(TEXT("WOULD ") + Change);
			continue;
		}

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		const FString Filename = FPackageName::LongPackageNameToFilename(
			Package->GetName(), FPackageName::GetAssetPackageExtension());
		if (!UPackage::SavePackage(Package, Asset, *Filename, SaveArgs))
		{
			OutReport.Add(FString::Printf(TEXT("FAIL %s: save failed"), *PackageName));
			++Failed;
			continue;
		}
		OutReport.Add(TEXT("SCRUBBED ") + Change);
	}
	return Failed;
}
