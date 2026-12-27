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
struct FStreamableHandle;

class FAcBarrenMountainStream final
{
public:
	bool Open();
	bool IsPending(uint32 Word) const;
	bool Covers(uint32 Word) const { return Pages.Contains(Word); }
	/** The ground Word is drawn with in place of Native; empty where this region leaves it as it is. */
	FSoftObjectPath FindGround(uint32 Word, const FSoftObjectPath& Native, bool bUnderTundra) const;
	/** Pure native-to-mountain variant mapping (Common under tundra uses Ob=0 Tundra; NoVolcanic keeps Ob=1). */
	static FSoftObjectPath ResolveGroundVariant(const FSoftObjectPath& Native, bool bUnderTundra);
	void Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident);

private:
	struct FPage
	{
		int64 Offset = 0;
		uint32 ContextBytes = 0;
		uint32 SurfaceBytes = 0;
		uint32 GrassBytes = 0;
		uint32 Count = 0;
		uint32 PlacementBytes = 0;
		TWeakObjectPtr<UAcRegionalSceneryData> Installed;
		bool bFailed = false;
	};
	TUniquePtr<IFileHandle> File;
	TMap<uint32, FPage> Pages;
	TArray<FSoftObjectPath> Assets;
	TSharedPtr<FStreamableHandle> KitLoad;
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page) const;
};
