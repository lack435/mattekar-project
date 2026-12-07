#pragma once

// Stateless parse / hash / record-model toolkit for the pre-mount content bootstrap, split
// out of MattekarContentBootstrap.cpp. These helpers depend only on Core/Json/OpenSSL and
// the shared record structs; they touch no module state and no Win32 HANDLE, so the
// stateful validation/mount core and any future test can share one definition. They live in
// namespace MattekarContentBootstrapPrivate (external linkage) so their names cannot collide
// with the amalgamated MattekarRendition parser clone across the module's unity blobs or a
// monolithic Shipping link. Pure code motion split from the former single anonymous
// namespace -- behavior is unchanged; callers in the core TU qualify with
// MattekarContentBootstrapPrivate::.

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

#include "MattekarContentBootstrapTypes.h"

namespace MattekarContentBootstrapPrivate
{
	// Largest single JSON record the pre-mount parser will admit.
	constexpr int64 MaxRecordBytes = 1024 * 1024;
	// Local revision 11 drops the install-generated wide Olthoi file; the rooms generate at run time (ADR 0055).
	// (Base remains independently versioned at revision 8 in MattekarContentBootstrapValidation.cpp, which
	// owns base-identity validation.)
	constexpr uint32 LocalContentContractRevision = 11;

	// String / identity validation.
	bool IsLowerHex64(const FString& Value);
	bool IsSlug(const FString& Value);
	bool IsUtf8(TArrayView<const uint8> Value);
	bool IsValidJsonString(const FString& Value, int32& OutUtf8Bytes);
	bool IsPortableRelative(const FString& Value);

	// Bounded strict-JSON preflight and exact-member shape checks.
	bool PreflightJson(const FString& Text, FString& OutError);

	template <uint32 N>
	bool ExactMembers(const TSharedPtr<FJsonObject>& Object, const TCHAR* const (&Names)[N])
	{
		if (!Object || Object->Values.Num() != static_cast<int32>(N)) { return false; }
		for (const TCHAR* Name : Names) { if (!Object->Values.Contains(Name)) { return false; } }
		return true;
	}

	bool ExactBootstrapMembers(
		const TSharedPtr<FJsonObject>& Object,
		const TCHAR* const* Names,
		int32 Count);

	// SHA-256 and little-endian / ASCII / hex encoding primitives.
	bool Sha256Bytes(TConstArrayView<uint8> Bytes, FString& OutHex);
	bool Sha256Bytes(TArrayView<const uint8> Bytes, uint8 OutDigest[32]);
	bool Sha256File(const FString& Path, FString& OutHex, FString& OutError);
	FString Hex32(const uint8* Bytes);
	TArray<uint8> Le32(uint32 Value);
	TArray<uint8> Le64(uint64 Value);
	bool AsciiBytes(const FString& Value, TArray<uint8>& Out);
	bool DecodeHex32(const FString& Value, TArray<uint8>& Out);
	bool CanonicalHash(const FString& Domain, const TArray<TArray<uint8>>& Fields, FString& OutHex);
	bool ArtifactCanonical(const FArtifactRow& Row, TArray<uint8>& Out);
	bool LengthPrefixedAscii(const FString& Value, TArray<uint8>& Out);
	bool ArtifactTableHash(uint8 Role, const TArray<FArtifactRow>& Containers,
		const TArray<FArtifactRow>& Loose, FString& OutHex);

	// Record loading and JSON deserialization.
	bool LoadRecord(const FString& Path, TArray<uint8>& Out, FString& OutError);
	bool ParseJson(const TArray<uint8>& Bytes, TSharedPtr<FJsonObject>& Out, FString& OutError);
	bool ExactUint64(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, uint64& Out);

	// Record-model parsers.
	bool ParseArtifact(const TSharedPtr<FJsonObject>& Object, FArtifactRow& Out);
	bool ParseArtifactArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field,
		TArray<FArtifactRow>& Out);
	bool ParseActive(const TArray<uint8>& Bytes, FActive& Out, FString& OutError);
	bool ParseInstall(const TArray<uint8>& Bytes, FInstall& Out, FString& OutError,
		bool bRequireCurrentContract);

	// Binary MTRD catalog section-directory summary.
	bool CatalogSummary(TArrayView<const uint8> Bytes, uint32 OutCounts[11],
		uint32 OutProvenance[4], FString& OutError);
}
