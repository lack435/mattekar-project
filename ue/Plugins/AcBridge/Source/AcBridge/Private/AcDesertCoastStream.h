#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalSceneryData;
class UAcRegionalScenerySubsystem;
class UMaterialInstanceDynamic;
struct FStreamableHandle;

class FAcDesertCoastStream final
{
public:
	bool Open();
	bool IsPending(uint32 Word) const;
	void Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident);
	static void ApplyFields(UMaterialInstanceDynamic& Material, const UAcRegionalSceneryData& Region, uint32 Word);

private:
	struct FPage
	{
		int64 Offset = 0;
		uint32 Fields[4]{};
		uint32 GrassBytes = 0;
		uint32 StrandCount = 0;
		uint32 CatchCount = 0;
		uint32 PlacementBytes = 0;
		TWeakObjectPtr<UAcRegionalSceneryData> Installed;
		bool bFailed = false;
	};
	TUniquePtr<IFileHandle> File;
	TMap<uint32, FPage> Pages;
	TArray<FSoftObjectPath> Kit;
	TSharedPtr<FStreamableHandle> KitLoad;
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page) const;
};
