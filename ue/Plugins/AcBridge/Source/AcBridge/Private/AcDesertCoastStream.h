#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Transform.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FAcRegionalPageFile;
class UAcRegionalSceneryData;
class UAcRegionalScenerySubsystem;
class UMaterialInstanceDynamic;
struct FStreamableHandle;

class FAcDesertCoastStream final
{
public:
	bool Open();
	bool IsPending(uint32 Word) const;
	bool Covers(uint32 Word) const { return Pages.Contains(Word); }
	/** The ground Word is drawn with in place of Native; empty where this region leaves it as it is. */
	FSoftObjectPath FindGround(uint32 Word, const FSoftObjectPath& Native, bool bOnMountain) const;
	void Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident);
	static void ApplyFields(UMaterialInstanceDynamic& Material, const UAcRegionalSceneryData& Region, uint32 Word);

private:
	static constexpr int32 FieldCount = 4;
	/** A page unpacked on a worker, down to what only the game thread may make: its textures and its meshes' groups. */
	struct FDecodedPage
	{
		struct FGroup
		{
			uint8 Slot = 0;
			TArray<FTransform> Instances;
		};
		TArray64<uint8> Fields[FieldCount];
		TArray<uint8> Exclusion;
		TArray<FGroup> Groups;
		bool bValid = false;
	};
	/** Where a page is in the file, and the sizes its parts have there. */
	struct FLayout
	{
		int64 Offset = 0;
		uint32 Fields[FieldCount]{};
		uint32 GrassBytes = 0;
		uint32 StrandCount = 0;
		uint32 CatchCount = 0;
		uint32 PlacementBytes = 0;

		int64 GetFieldBytes() const { return int64(Fields[0]) + Fields[1] + Fields[2] + Fields[3]; }
		int64 GetBytes() const { return GetFieldBytes() + GrassBytes + PlacementBytes; }
	};
	struct FPage
	{
		FLayout Layout;
		UE::Tasks::TTask<FDecodedPage> Read;
		TWeakObjectPtr<UAcRegionalSceneryData> Installed;
		bool bFailed = false;
	};
	TSharedPtr<FAcRegionalPageFile, ESPMode::ThreadSafe> File;
	TMap<uint32, FPage> Pages;
	TArray<FSoftObjectPath> Kit;
	TSharedPtr<FStreamableHandle> KitLoad;
	/** Any thread. */
	static FDecodedPage Decode(const FLayout& Layout, const TArray<uint8>& Bytes);
	static bool DecodePieces(const FLayout& Layout, const uint8* Data, TArray<FDecodedPage::FGroup>& OutGroups);
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, FDecodedPage&& Page) const;
};
