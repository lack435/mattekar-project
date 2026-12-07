#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

class ACCLIENTNATIVE_API FAcNativeAllegianceTitles final
{
public:
	void Load(const FString& Path);
	void LoadInstalled(const FString& DatDirectory);
	const FString* Find(uint32 Rank, uint32 Heritage, uint32 Gender) const;

private:
	friend class FAcNativeAllegianceTitlesTest;

	void LoadImage(TConstArrayView<uint8> Bytes);
	TArray<FString> Titles;
};
