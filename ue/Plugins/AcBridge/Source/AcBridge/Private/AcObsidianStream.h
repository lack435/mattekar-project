#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalSceneryData;
class UAcRegionalScenerySubsystem;
class UTexture2D;
struct FStreamableHandle;

class FAcObsidianStream final
{
public:
	bool Open();
	UTexture2D* MakeSurface() const;
	void Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident);
	void Clear(UAcRegionalScenerySubsystem& Owner);

private:
	struct FPage
	{
		int32 Offset = 0;
		uint16 Count = 0;
		TWeakObjectPtr<UAcRegionalSceneryData> Installed;
	};
	TMap<uint32, FPage> Pages;
	TArray<uint8> Bytes;
	uint32 SurfaceSize = 0;
	TArray<int32> AtmosphereWords;
	TWeakObjectPtr<UAcRegionalSceneryData> Atmosphere;
	TArray<FSoftObjectPath> KitPaths;
	TSharedPtr<FStreamableHandle> KitLoad;
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page);
};
