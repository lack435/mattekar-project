#pragma once

#include "AcCanyonGround.h"
#include "Async/Future.h"
#include "Containers/Set.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalSceneryData;
class UAcRegionalScenerySubsystem;
class UMaterialInstanceDynamic;

class FAcCanyonStream final
{
public:
	bool Open();
	bool IsPending(uint32 Word) const;
	void Clear(UAcRegionalScenerySubsystem& Owner);
	void Update(UAcRegionalScenerySubsystem& Owner, const UAcWorldStreamer& Streamer, const TSet<uint32>& Resident, uint32 PlayerWord);
	static void ApplyFields(UMaterialInstanceDynamic& Material, const UAcRegionalSceneryData& Region);

private:
	struct FPrepared
	{
		FAcCanyonTile Fields;
		TArray<uint8> Grass;
		TMap<int32, TArray<FTransform>> Groups;
		TSharedPtr<class FAcCanyonRelief> Relief;
	};
	TSharedPtr<FAcCanyonTier> Tier;
	TMap<uint32, TFuture<TSharedPtr<FPrepared>>> Loads;
	TMap<uint32, TWeakObjectPtr<UAcRegionalSceneryData>> Installed;
	TSet<uint32> Failed;
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, FPrepared& Prepared);
};
