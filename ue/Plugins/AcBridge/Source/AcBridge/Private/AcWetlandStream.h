#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalSceneryData;
class UAcRegionalScenerySubsystem;
struct FStreamableHandle;

class FAcWetlandStream final
{
public:
	bool Open();
	bool IsPending(uint32 Word) const;
	void Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident);

private:
	struct FPage
	{
		FVector2f OffsetMetres = FVector2f::ZeroVector;
		int32 Offset = 0;
		uint32 BankBytes = 0;
		uint32 FloorBytes = 0;
		uint32 FloodBytes = 0;
		uint32 GrassBytes = 0;
		uint32 Count = 0;
		uint8 Site = 0;
		TWeakObjectPtr<UAcRegionalSceneryData> Installed;
		bool bFailed = false;
	};

	TArray<uint8> Bytes;
	TMap<uint32, FPage> Pages;
	TArray<FSoftObjectPath> KitPaths;
	TSharedPtr<FStreamableHandle> KitLoad;
	UAcRegionalSceneryData* Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page) const;
};
