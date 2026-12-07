#include "MattekarRenditionCatalogFormat.h"

#include "MattekarRepresentationPlanning.h"
#include "Containers/StringConv.h"

#include "MattekarRenditionCatalogUtilities.h"

#include <openssl/sha.h>

namespace MattekarRenditionCatalogPrivate
{
	bool ReadU64(TArrayView<const uint8> Bytes, uint64& Offset, uint64& Out)
	{
		uint32 Low = 0;
		uint32 High = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, Low) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, High)) { return false; }
		Out = static_cast<uint64>(Low) | (static_cast<uint64>(High) << 32);
		return true;
	}

	bool IsZero(TArrayView<const uint8> Bytes, uint64 Offset, uint64 Count)
	{
		if (!MattekarRenditionCatalogPrivate::HasRange(Bytes, Offset, Count)) { return false; }
		for (uint64 Index = 0; Index < Count; ++Index)
		{
			if (Bytes[static_cast<int32>(Offset + Index)] != 0) { return false; }
		}
		return true;
	}

	bool IsAsciiField(TArrayView<const uint8> Value)
	{
		if (Value.IsEmpty()) { return false; }
		for (uint8 Ch : Value) { if (Ch == 0 || Ch > 0x7F) { return false; } }
		return true;
	}

	bool IsApprovedObjectPath(TArrayView<const uint8> Value)
	{
		constexpr ANSICHAR GamePrefix[] = "/Game/";
		constexpr ANSICHAR PluginPrefix[] = "/AcBridge/";
		auto StartsWith = [Value](const ANSICHAR* Prefix)
		{
			const int32 PrefixBytes = FCStringAnsi::Strlen(Prefix);
			if (Value.Num() < PrefixBytes) { return false; }
			for (int32 Index = 0; Index < PrefixBytes; ++Index)
			{
				if (Value[Index] != static_cast<uint8>(Prefix[Index])) { return false; }
			}
			return true;
		};
		return IsAsciiField(Value) && (StartsWith(GamePrefix) || StartsWith(PluginPrefix));
	}

	bool ReadCountedBytes(
		TArrayView<const uint8> Bytes, uint64& Offset, TArray<uint8>& Out,
		uint32 Maximum)
	{
		uint32 Count = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, Count) || Count > Maximum || !MattekarRenditionCatalogPrivate::HasRange(Bytes, Offset, Count))
		{
			return false;
		}
		Out = TArray<uint8>(Bytes.Slice(static_cast<int32>(Offset), static_cast<int32>(Count)));
		Offset += Count;
		return true;
	}

	bool ReadCountedAscii(
		TArrayView<const uint8> Bytes, uint64& Offset, FString& Out,
		uint32 Maximum)
	{
		TArray<uint8> Raw;
		if (!ReadCountedBytes(Bytes, Offset, Raw, Maximum) || !IsAsciiField(Raw))
		{
			return false;
		}
		const FUTF8ToTCHAR Converted(
			reinterpret_cast<const UTF8CHAR*>(Raw.GetData()), Raw.Num());
		Out = FString(Converted.Length(), Converted.Get());
		return true;
	}

	bool ParseRepresentationCandidate(
		TArrayView<const uint8> Entry,
		FMattekarCandidateRepresentationsV2& OutCandidate,
		FString& OutCandidateCoreId,
		FString& OutError)
	{
		OutCandidate = {};
		OutCandidateCoreId.Reset();
		uint64 Cursor = 0;
		if (!MattekarRenditionCatalogPrivate::HasRange(Entry, Cursor, SHA256_DIGEST_LENGTH))
		{
			OutError = TEXT("schema-v2 representation candidate is truncated");
			return false;
		}
		OutCandidate.SemanticCandidateCoreId.Append(
			Entry.GetData() + Cursor, SHA256_DIGEST_LENGTH);
		Cursor += SHA256_DIGEST_LENGTH;
		uint32 RouteCount = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Entry, Cursor, RouteCount) || RouteCount < 1 || RouteCount > 2)
		{
			OutError = TEXT("schema-v2 representation route count is outside bounds");
			return false;
		}
		for (uint32 RouteIndex = 0; RouteIndex < RouteCount; ++RouteIndex)
		{
			uint8 RouteKind = 0;
			uint32 RecordCount = 0;
			FMattekarRepresentationRouteV1& Route =
				OutCandidate.Routes.AddDefaulted_GetRef();
			if (!MattekarRenditionCatalogPrivate::ReadU8(Entry, Cursor, RouteKind) || RouteKind > 1 ||
				!MattekarRenditionCatalogPrivate::HasRange(Entry, Cursor, SHA256_DIGEST_LENGTH))
			{
				OutError = TEXT("schema-v2 representation route header is invalid");
				return false;
			}
			Route.Kind = static_cast<EMattekarRepresentationKind>(RouteKind);
			Route.RouteId.Append(Entry.GetData() + Cursor, SHA256_DIGEST_LENGTH);
			Cursor += SHA256_DIGEST_LENGTH;
			if (!MattekarRenditionCatalogPrivate::ReadU32(Entry, Cursor, RecordCount) || RecordCount < 1 || RecordCount > 262144)
			{
				OutError = TEXT("schema-v2 representation record count is outside bounds");
				return false;
			}
			for (uint32 RecordIndex = 0; RecordIndex < RecordCount; ++RecordIndex)
			{
				FMattekarRepresentationRecordV2& Record =
					Route.Records.AddDefaulted_GetRef();
				uint8 RecordKind = 0;
				uint32 Capabilities = 0;
				if (!MattekarRenditionCatalogPrivate::HasRange(Entry, Cursor, SHA256_DIGEST_LENGTH))
				{
					OutError = TEXT("schema-v2 representation record is truncated");
					return false;
				}
				Record.SemanticCoreId.Append(Entry.GetData() + Cursor, SHA256_DIGEST_LENGTH);
				Cursor += SHA256_DIGEST_LENGTH;
				if (!MattekarRenditionCatalogPrivate::ReadU8(Entry, Cursor, RecordKind) || RecordKind > 1 ||
					!MattekarRenditionCatalogPrivate::ReadU32(Entry, Cursor, Capabilities))
				{
					OutError = TEXT("schema-v2 representation record header is invalid");
					return false;
				}
				Record.Kind = static_cast<EMattekarRepresentationKind>(RecordKind);
				Record.ProvidedRendererCapabilities =
					static_cast<EMattekarRendererCapability>(Capabilities);
				if (Record.Kind == EMattekarRepresentationKind::CookedObject)
				{
					if (!ReadCountedAscii(Entry, Cursor, Record.CookedObjectPath))
					{
						OutError = TEXT("schema-v2 cooked object path is invalid");
						return false;
					}
					continue;
				}
				FMattekarRuntimeRecordReferenceV1& Runtime = Record.Runtime;
				if (!MattekarRenditionCatalogPrivate::HasRange(Entry, Cursor, SHA256_DIGEST_LENGTH))
				{
					OutError = TEXT("schema-v2 runtime artifact identity is truncated");
					return false;
				}
				Runtime.Artifact.PackContentId.Append(
					Entry.GetData() + Cursor, SHA256_DIGEST_LENGTH);
				Cursor += SHA256_DIGEST_LENGTH;
				uint8 PackRole = 0, ArchiveKind = 0, ObjectKind = 0;
				if (!MattekarRenditionCatalogPrivate::ReadU8(Entry, Cursor, PackRole) ||
					!ReadCountedAscii(Entry, Cursor, Runtime.Artifact.SetRelativePath) ||
					!ReadU64(Entry, Cursor, Runtime.Artifact.Bytes) ||
					!MattekarRenditionCatalogPrivate::HasRange(Entry, Cursor, SHA256_DIGEST_LENGTH))
				{
					OutError = TEXT("schema-v2 runtime artifact is invalid");
					return false;
				}
				Runtime.Artifact.PackRole = PackRole;
				Runtime.Artifact.Sha256.Append(Entry.GetData() + Cursor, SHA256_DIGEST_LENGTH);
				Cursor += SHA256_DIGEST_LENGTH;
				if (!ReadCountedAscii(Entry, Cursor, Runtime.ArchiveContract) ||
					!MattekarRenditionCatalogPrivate::ReadU32(Entry, Cursor, Runtime.ArchiveVersion) ||
					!MattekarRenditionCatalogPrivate::ReadU8(Entry, Cursor, ArchiveKind) ||
						ArchiveKind > static_cast<uint8>(EMattekarArchiveRecordKind::AcwvV1) ||
					!MattekarRenditionCatalogPrivate::ReadU8(Entry, Cursor, ObjectKind) ||
						ObjectKind > static_cast<uint8>(EMattekarPresentationObjectKind::Sound) ||
					!ReadCountedBytes(Entry, Cursor, Runtime.SemanticRecordKey, MattekarRenditionCatalogPrivate::MaxKeyBytes))
				{
					OutError = TEXT("schema-v2 runtime record payload is invalid");
					return false;
				}
				Runtime.RecordKind = static_cast<EMattekarArchiveRecordKind>(ArchiveKind);
				Runtime.ObjectKind = static_cast<EMattekarPresentationObjectKind>(ObjectKind);
				uint32 DependencyCount = 0;
				if (!MattekarRenditionCatalogPrivate::ReadU32(Entry, Cursor, DependencyCount) || DependencyCount > 1048576)
				{
					OutError = TEXT("schema-v2 runtime dependency count is outside bounds");
					return false;
				}
				for (uint32 DependencyIndex = 0; DependencyIndex < DependencyCount; ++DependencyIndex)
				{
					TArray<uint8> Dependency;
					if (!ReadCountedBytes(Entry, Cursor, Dependency, MattekarRenditionCatalogPrivate::MaxKeyBytes))
					{
						OutError = TEXT("schema-v2 runtime dependency key is invalid");
						return false;
					}
					if (!Runtime.DependencyKeys.IsEmpty() &&
						MattekarRenditionCatalogPrivate::CompareBytes(Runtime.DependencyKeys.Last(), Dependency) >= 0)
					{
						OutError = TEXT("schema-v2 runtime dependency keys are duplicate or noncanonical");
						return false;
					}
					Runtime.DependencyKeys.Add(MoveTemp(Dependency));
				}
			}
		}
		if (Cursor != static_cast<uint64>(Entry.Num()))
		{
			OutError = TEXT("schema-v2 representation candidate has trailing bytes");
			return false;
		}
		TArray<uint8> CandidateCoreId;
		if (!FMattekarRepresentationPlannerV1::HashCandidateV2(
				OutCandidate, CandidateCoreId, OutError))
		{
			return false;
		}
		static constexpr TCHAR Digits[] = TEXT("0123456789abcdef");
		OutCandidateCoreId.Reserve(64);
		for (uint8 Byte : CandidateCoreId)
		{
			OutCandidateCoreId.AppendChar(Digits[Byte >> 4]);
			OutCandidateCoreId.AppendChar(Digits[Byte & 0x0F]);
		}
		return true;
	}
}
