#pragma once

// File-local parsing helpers extracted from MattekarRenditionRecords.cpp so the record
// parsers (MattekarRenditionRecords.cpp) and the provider-plan fixture parser
// (MattekarRenditionProviderPlanFixture.cpp) share one definition across translation units.
// Everything lives in namespace MattekarRenditionRecordsPrivate; the module uses unity
// builds, so callers pull the names in with a function-local using-directive instead of a
// file-scope one. The bodies live in MattekarRenditionRecordsUtilities.cpp; these are the
// declarations plus the invariant-free constants and the FSlot aggregate.

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FJsonValue;

namespace MattekarRenditionRecordsPrivate
{
	constexpr uint32 MaxRecordBytes = 1024 * 1024;
	constexpr uint32 MaxArtifacts = 262144;
	constexpr uint32 MaxScopeDefaults = 4096;
	constexpr uint32 MaxExactOverrides = 65536;
	constexpr uint32 MaxRequiredCapabilities = 262144;

	void PutU16(TArray<uint8>& Out, uint16 Value);
	bool JsonUint64(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, uint64& Out);
	bool RecordJson(TArrayView<const uint8> Bytes, TSharedPtr<FJsonObject>& OutRoot, FString& OutError);
	bool ExactMembers(const TSharedPtr<FJsonObject>& Object, const TCHAR* const* Names, int32 Count);
	bool AsciiBytesChecked(const FString& Value, TArray<uint8>& Out);
	bool StringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, FString& Out);
	bool SlugField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name);
	bool HexField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, TArray<uint8>& Out);
	bool IsPortableName(const FString& Value);
	FString FoldName(const FString& Value);
	FString HexString(const TArray<uint8>& Bytes);

	struct FSlot
	{
		FString Name;
		uint64 Bytes = 0;
		TArray<uint8> Sha;

		TArray<uint8> Canonical() const;
	};

	bool ParseSlot(const TSharedPtr<FJsonValue>& Value, FSlot& Out, FString& OutError);
	bool BuildKeyFromJson(const TSharedPtr<FJsonObject>& Object, TArray<uint8>& Out, FString& OutError);
	bool NonDecreasing(const TArray<TArray<uint8>>& Rows);
	bool ParseTrioAndLoose(
		const TSharedPtr<FJsonObject>& Root, bool bBase, const FString& EnvelopeName,
		const FString& CatalogName, TArray<FSlot>& OutContainers, TArray<FSlot>& OutLoose,
		FString& OutError);
}
