#pragma once

#include "AcRegionalPageFile.h"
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
	bool IsPending(uint32 Word) const;
	bool Covers(uint32 Word) const { return Pages.Contains(Word); }
	/** The ground Word is drawn with in place of Native; empty where this region leaves it as it is. */
	FSoftObjectPath FindGround(uint32 Word, const FSoftObjectPath& Native) const;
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

		int64 GetImageBytes() const { return int64(MaskSize) + PaintSize; }
		int64 GetBytes() const { return GetImageBytes() + int64(PieceCount) * 41 + int64(CoverCount) * 17; }

		TWeakObjectPtr<UAcRegionalSceneryData> Installed;
		FAcRegionalPageFile::FPageRead Read;
		bool bFailed = false;
	};
	TMap<uint32, FPage> Pages;
	TSharedPtr<FAcRegionalPageFile, ESPMode::ThreadSafe> File;
	TArray<FSoftObjectPath> KitPaths;
	TSharedPtr<FStreamableHandle> KitLoad;
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page, const TArray<uint8>& Bytes);
};
