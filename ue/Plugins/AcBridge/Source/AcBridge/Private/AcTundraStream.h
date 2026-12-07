#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalSceneryData;
class UAcRegionalScenerySubsystem;
struct FStreamableHandle;

class FAcTundraStream final
{
public:
	bool Open();
	void Clear(UAcRegionalScenerySubsystem& Owner);
	void Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident);

private:
	struct FPage
	{
		FVector MaterialOrigin = FVector::ZeroVector;
		int32 MaskOffset = 0;
		int32 MaskSize = 0;
		int32 PaintSize = 0;
		int32 CoverCount = 0;
		int32 PieceCount = 0;
		TWeakObjectPtr<UAcRegionalSceneryData> Installed;
		bool bFailed = false;
	};
	TMap<uint32, FPage> Pages;
	TArray<uint8> Bytes;
	TArray<FSoftObjectPath> KitPaths;
	TSharedPtr<FStreamableHandle> KitLoad;
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page);
};
