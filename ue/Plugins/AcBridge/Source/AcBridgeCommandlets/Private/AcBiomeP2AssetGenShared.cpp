#include "AcBiomeP2AssetGenShared.h"

#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY(LogAcBiomeP2AssetGen);

namespace AcBiomeP2AssetGenPrivate
{
	bool SaveAsset(UPackage& Package, UObject& Asset)
	{
		Asset.MarkPackageDirty();
		const FString Filename = FPackageName::LongPackageNameToFilename(
			Package.GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(&Package, &Asset, *Filename, Args);
	}
}
