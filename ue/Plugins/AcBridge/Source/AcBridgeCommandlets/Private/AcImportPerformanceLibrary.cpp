#include "AcImportPerformanceLibrary.h"

#include "FileHelpers.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcImportPerformance, Log, All);

bool UAcImportPerformanceLibrary::SaveDirtyContentPackagesConcurrent(
	const FString& PackagePathPrefix, int32 BatchSize)
{
	if (!IsRunningCommandlet() || !GIsRunningUnattendedScript)
	{
		UE_LOG(LogAcImportPerformance, Error,
			TEXT("Concurrent import saves are restricted to unattended commandlets."));
		return false;
	}
	constexpr int32 MaxBatchSize = 1024;
	if (!PackagePathPrefix.StartsWith(TEXT("/Game/")) || BatchSize < 1 ||
		BatchSize > MaxBatchSize)
	{
		UE_LOG(LogAcImportPerformance, Error,
			TEXT("Invalid concurrent save arguments: prefix='%s', batch=%d."),
			*PackagePathPrefix, BatchSize);
		return false;
	}

	TArray<UPackage*> DirtyPackages;
	FEditorFileUtils::GetDirtyContentPackages(DirtyPackages);

	TArray<FPackageSaveInfo> PackagesToSave;
	PackagesToSave.Reserve(DirtyPackages.Num());
	for (UPackage* Package : DirtyPackages)
	{
		if (!Package || !Package->GetName().StartsWith(PackagePathPrefix) ||
			Package->HasAnyFlags(RF_ClassDefaultObject) ||
			Package->HasAnyPackageFlags(PKG_CompiledIn))
		{
			continue;
		}

		Package = Package->GetOutermost();
		if (UPackage::IsEmptyPackage(Package))
		{
			UE_LOG(LogAcImportPerformance, Warning,
				TEXT("Skipping empty dirty package %s; its deleted file is not recreated."),
				*Package->GetName());
			continue;
		}
		if (!FPackageName::IsValidLongPackageName(Package->GetName()))
		{
			UE_LOG(LogAcImportPerformance, Error,
				TEXT("Cannot concurrently save invalid package %s."), *Package->GetName());
			return false;
		}
		Package->FullyLoad();

		FString Filename;
		if (!FPackageName::DoesPackageExist(Package->GetName(), &Filename))
		{
			Filename = FPackageName::LongPackageNameToFilename(
				Package->GetName(), FPackageName::GetAssetPackageExtension());
		}
		if (Filename.IsEmpty())
		{
			UE_LOG(LogAcImportPerformance, Error,
				TEXT("Could not resolve a filename for package %s."), *Package->GetName());
			return false;
		}

		FPackageSaveInfo& SaveInfo = PackagesToSave.Emplace_GetRef();
		SaveInfo.Package = Package;
		SaveInfo.Asset = Package->FindAssetInPackage();
		SaveInfo.Filename = MoveTemp(Filename);
	}

	const double StartSeconds = FPlatformTime::Seconds();
	int32 SavedPackageCount = 0;
	for (int32 StartIndex = 0; StartIndex < PackagesToSave.Num(); StartIndex += BatchSize)
	{
		const int32 Count = FMath::Min(BatchSize, PackagesToSave.Num() - StartIndex);
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;
		SaveArgs.SaveFlags = SAVE_Concurrent;
		SaveArgs.bSlowTask = false;
		SaveArgs.Error = GError;

		TArray<FSavePackageResultStruct> Results;
		const ESavePackageResult BatchResult = UPackage::SaveConcurrent(
			MakeArrayView(PackagesToSave).Slice(StartIndex, Count), SaveArgs, Results);
		if (!IsSuccessful(BatchResult) || Results.Num() != Count)
		{
			UE_LOG(LogAcImportPerformance, Error,
				TEXT("Concurrent save batch failed at package %d (%d results for %d packages)."),
				StartIndex, Results.Num(), Count);
			return false;
		}
		for (int32 ResultIndex = 0; ResultIndex < Results.Num(); ++ResultIndex)
		{
			const FSavePackageResultStruct& Result = Results[ResultIndex];
			if (!IsSuccessful(Result.Result))
			{
				UE_LOG(LogAcImportPerformance, Error,
					TEXT("Concurrent save for %s returned result %d."),
					*PackagesToSave[StartIndex + ResultIndex].Package->GetName(),
					static_cast<int32>(Result.Result));
				return false;
			}
		}
		SavedPackageCount += Count;
	}

	UE_LOG(LogAcImportPerformance, Display,
		TEXT("Saved %d dirty package(s) below %s in %.3f seconds (batch=%d)."),
		SavedPackageCount, *PackagePathPrefix, FPlatformTime::Seconds() - StartSeconds, BatchSize);
	return true;
}
