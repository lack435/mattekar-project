#pragma once

#include "AcCanyonGround.h"
#include "Async/Future.h"
#include "Containers/Set.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalSceneryData;
class UAcRegionalScenerySubsystem;
class UMaterialInstanceDynamic;
struct FStreamableHandle;

class FAcCanyonStream final
{
public:
	bool Open();
	bool IsPending(uint32 Word) const;
	bool Covers(uint32 Word) const { return Tier->Contains(Word); }
	/** The ground Word is drawn with in place of Native; empty where this region leaves it as it is. */
	FSoftObjectPath FindGround(uint32 Word, const FSoftObjectPath& Native) const;
	/** What the cliffs of any landblock are drawn with. */
	static TArray<FSoftObjectPath> ListReliefMaterials();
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
	/** Behind character select (#9476), what a prepared landblock is made of, on its way in: Realize then finds it in
	 *  memory instead of stopping the frame for it. */
	TMap<uint32, TSharedPtr<FStreamableHandle>> Kits;
	bool IsKitLoaded(uint32 Word, const FPrepared& Prepared);
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, FPrepared& Prepared);
};
