// Stateless parse / hash / record-model toolkit for the pre-mount content bootstrap.
// Pure code motion split from MattekarContentBootstrap.cpp -- the function bodies are moved
// verbatim; only their enclosing namespace (MattekarContentBootstrapPrivate) is made explicit.
// These helpers depend only on Core/Json/OpenSSL and the amalgamated MattekarRendition parser
// clone; they touch no module state and no Win32 HANDLE.

#include "MattekarContentBootstrapRecords.h"
#include "MattekarContentBootstrapTypes.h"
#include "MattekarRenditionParserClone.h"

#include "Algo/AllOf.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <openssl/evp.h>

namespace MattekarContentBootstrapPrivate
{
	bool IsLowerHex64(const FString& Value)
	{
		if (Value.Len() != 64)
		{
			return false;
		}
		for (TCHAR Character : Value)
		{
			if (!((Character >= TEXT('0') && Character <= TEXT('9')) ||
				(Character >= TEXT('a') && Character <= TEXT('f'))))
			{
				return false;
			}
		}
		return true;
	}

	bool IsSlug(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 96) { return false; }
		return Algo::AllOf(Value, [](TCHAR Character)
		{
			return FChar::IsAlnum(Character) || Character == TEXT('.') ||
				Character == TEXT('_') || Character == TEXT('-');
		});
	}

	bool IsUtf8(TArrayView<const uint8> Value)
	{
		for (int32 Index = 0; Index < Value.Num();)
		{
			const uint8 First = Value[Index++];
			if (First == 0) { return false; }
			if (First < 0x80) { continue; }
			int32 Extra = 0;
			uint32 Codepoint = 0;
			uint32 Minimum = 0;
			if ((First & 0xE0) == 0xC0) { Extra = 1; Codepoint = First & 0x1F; Minimum = 0x80; }
			else if ((First & 0xF0) == 0xE0) { Extra = 2; Codepoint = First & 0x0F; Minimum = 0x800; }
			else if ((First & 0xF8) == 0xF0) { Extra = 3; Codepoint = First & 0x07; Minimum = 0x10000; }
			else { return false; }
			if (Index + Extra > Value.Num()) { return false; }
			for (int32 Tail = 0; Tail < Extra; ++Tail)
			{
				const uint8 Next = Value[Index++];
				if ((Next & 0xC0) != 0x80) { return false; }
				Codepoint = (Codepoint << 6) | (Next & 0x3F);
			}
			if (Codepoint < Minimum || Codepoint > 0x10FFFF ||
				(Codepoint >= 0xD800 && Codepoint <= 0xDFFF)) { return false; }
		}
		return true;
	}

	bool IsValidJsonString(const FString& Value, int32& OutUtf8Bytes)
	{
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			const uint32 Ch = Value[Index];
			if (Ch == 0 || (Ch >= 0xDC00 && Ch <= 0xDFFF)) { return false; }
			if (Ch >= 0xD800 && Ch <= 0xDBFF &&
				(++Index >= Value.Len() || Value[Index] < 0xDC00 || Value[Index] > 0xDFFF))
			{
				return false;
			}
		}
		const FTCHARToUTF8 Converted(*Value, Value.Len());
		OutUtf8Bytes = Converted.Length();
		return true;
	}

	bool PreflightJson(const FString& Text, FString& OutError)
	{
		struct FScope { bool bObject = false; uint32 Values = 0; TSet<FString> Keys; };
		TArray<FScope> Scopes;
		TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
		EJsonNotation Notation;
		while (Reader->ReadNext(Notation))
		{
			if (Notation == EJsonNotation::Error) { OutError = TEXT("record JSON is malformed"); return false; }
			if (!Scopes.IsEmpty() && Scopes.Last().bObject && Notation != EJsonNotation::ObjectEnd)
			{
				const FString Identifier = Reader->GetIdentifier();
				int32 Utf8Bytes = 0;
				if (!IsValidJsonString(Identifier, Utf8Bytes) || Utf8Bytes > 4096 ||
					Scopes.Last().Keys.Contains(Identifier) || Scopes.Last().Keys.Num() >= 65536)
				{
					OutError = TEXT("record has an invalid, duplicate, or excessive member"); return false;
				}
				Scopes.Last().Keys.Add(Identifier);
			}
			else if (!Scopes.IsEmpty() && !Scopes.Last().bObject &&
				Notation != EJsonNotation::ArrayEnd && ++Scopes.Last().Values > 1048576)
			{
				OutError = TEXT("record array exceeds v1 bound"); return false;
			}
			if (Notation == EJsonNotation::String)
			{
				int32 Utf8Bytes = 0;
				if (!IsValidJsonString(Reader->GetValueAsString(), Utf8Bytes) || Utf8Bytes > 4096)
				{
					OutError = TEXT("record string is invalid or excessive"); return false;
				}
			}
			else if (Notation == EJsonNotation::Number)
			{
				const FString& Number = Reader->GetValueAsNumberString();
				if (Number.IsEmpty() || (Number.Len() > 1 && Number[0] == '0') ||
					!Algo::AllOf(Number, [](TCHAR Ch) { return Ch >= '0' && Ch <= '9'; }) ||
					!FMath::IsFinite(Reader->GetValueAsNumber()))
				{
					OutError = TEXT("record number is not a canonical unsigned integer"); return false;
				}
			}
			if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart)
			{
				if (Scopes.Num() >= 16) { OutError = TEXT("record nesting exceeds v1 bound"); return false; }
				FScope& Scope = Scopes.AddDefaulted_GetRef();
				Scope.bObject = Notation == EJsonNotation::ObjectStart;
			}
			else if (Notation == EJsonNotation::ObjectEnd || Notation == EJsonNotation::ArrayEnd)
			{
				if (Scopes.IsEmpty()) { OutError = TEXT("record JSON scope is malformed"); return false; }
				Scopes.Pop(EAllowShrinking::No);
			}
		}
		if (!Reader->GetErrorMessage().IsEmpty() || !Scopes.IsEmpty())
		{
			OutError = TEXT("record JSON is incomplete"); return false;
		}
		return true;
	}

	bool ExactBootstrapMembers(
		const TSharedPtr<FJsonObject>& Object,
		const TCHAR* const* Names,
		int32 Count)
	{
		if (!Object || Object->Values.Num() != Count) { return false; }
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (!Object->Values.Contains(Names[Index]))
			{
				return false;
			}
		}
		return true;
	}

	bool Sha256Bytes(TConstArrayView<uint8> Bytes, FString& OutHex)
	{
		uint8 Digest[32];
		unsigned int DigestBytes = 0;
		if (EVP_Digest(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), Digest,
				&DigestBytes, EVP_sha256(), nullptr) != 1 || DigestBytes != 32)
		{
			OutHex.Reset();
			return false;
		}
		OutHex = Hex32(Digest);
		return true;
	}

	bool LoadRecord(const FString& Path, TArray<uint8>& Out, FString& OutError)
	{
		const int64 Size = IFileManager::Get().FileSize(*Path);
		if (Size < 0 || Size > MaxRecordBytes ||
			!FFileHelper::LoadFileToArray(Out, *Path) || Out.Num() != Size)
		{
			OutError = FString::Printf(TEXT("record is missing or excessive: %s"), *Path);
			return false;
		}
		return true;
	}

	bool Sha256File(const FString& Path, FString& OutHex, FString& OutError)
	{
		TUniquePtr<FArchive> Stream(IFileManager::Get().CreateFileReader(*Path));
		if (!Stream)
		{
			OutError = FString::Printf(TEXT("artifact cannot open: %s"), *Path);
			return false;
		}
		EVP_MD_CTX* Context = EVP_MD_CTX_new();
		if (!Context || EVP_DigestInit_ex(Context, EVP_sha256(), nullptr) != 1)
		{
			if (Context) { EVP_MD_CTX_free(Context); }
			OutError = TEXT("OpenSSL SHA-256 initialization failed");
			return false;
		}
		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(1024 * 1024);
		while (!Stream->AtEnd() && !Stream->IsError())
		{
			const int64 Count = FMath::Min<int64>(Buffer.Num(), Stream->TotalSize() - Stream->Tell());
			Stream->Serialize(Buffer.GetData(), Count);
			if (EVP_DigestUpdate(Context, Buffer.GetData(), Count) != 1)
			{
				EVP_MD_CTX_free(Context);
				OutError = TEXT("OpenSSL SHA-256 update failed");
				return false;
			}
		}
		uint8 Digest[32];
		unsigned int DigestBytes = 0;
		const bool bOk = !Stream->IsError() &&
			EVP_DigestFinal_ex(Context, Digest, &DigestBytes) == 1 && DigestBytes == 32;
		EVP_MD_CTX_free(Context);
		if (!bOk)
		{
			OutError = TEXT("artifact SHA-256 read failed");
			return false;
		}
		OutHex.Reset(64);
		for (uint8 Byte : Digest)
		{
			OutHex += FString::Printf(TEXT("%02x"), Byte);
		}
		return true;
	}

	bool Sha256Bytes(TArrayView<const uint8> Bytes, uint8 OutDigest[32])
	{
		EVP_MD_CTX* Context = EVP_MD_CTX_new();
		unsigned int DigestBytes = 0;
		const bool bOk = Context && EVP_DigestInit_ex(Context, EVP_sha256(), nullptr) == 1 &&
			EVP_DigestUpdate(Context, Bytes.GetData(), Bytes.Num()) == 1 &&
			EVP_DigestFinal_ex(Context, OutDigest, &DigestBytes) == 1 && DigestBytes == 32;
		if (Context) { EVP_MD_CTX_free(Context); }
		return bOk;
	}

	FString Hex32(const uint8* Bytes)
	{
		FString Result;
		Result.Reserve(64);
		for (int32 Index = 0; Index < 32; ++Index)
		{
			Result += FString::Printf(TEXT("%02x"), Bytes[Index]);
		}
		return Result;
	}

	TArray<uint8> Le32(uint32 Value)
	{
		return {static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24)};
	}

	TArray<uint8> Le64(uint64 Value)
	{
		TArray<uint8> Result;
		Result.Reserve(8);
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Result.Add(static_cast<uint8>(Value >> (Index * 8)));
		}
		return Result;
	}

	bool AsciiBytes(const FString& Value, TArray<uint8>& Out)
	{
		Out.Reset(Value.Len());
		for (TCHAR Character : Value)
		{
			if (Character > 0x7f) { return false; }
			Out.Add(static_cast<uint8>(Character));
		}
		return true;
	}

	bool DecodeHex32(const FString& Value, TArray<uint8>& Out)
	{
		if (!IsLowerHex64(Value)) { return false; }
		Out.Reset(32);
		auto Nibble = [](TCHAR Character) -> uint8
		{
			return Character <= TEXT('9') ? static_cast<uint8>(Character - TEXT('0'))
				: static_cast<uint8>(Character - TEXT('a') + 10);
		};
		for (int32 Index = 0; Index < 64; Index += 2)
		{
			Out.Add(static_cast<uint8>((Nibble(Value[Index]) << 4) | Nibble(Value[Index + 1])));
		}
		return true;
	}

	bool CanonicalHash(const FString& Domain, const TArray<TArray<uint8>>& Fields, FString& OutHex)
	{
		TArray<uint8> Preimage;
		TArray<uint8> Encoded;
		if (!AsciiBytes(Domain, Preimage)) { return false; }
		Preimage.Add(0);
		Preimage.Append(Le32(Fields.Num()));
		for (const TArray<uint8>& Field : Fields)
		{
			Preimage.Append(Le32(Field.Num()));
			Preimage.Append(Field);
		}
		uint8 Digest[32];
		if (!Sha256Bytes(Preimage, Digest)) { return false; }
		OutHex = Hex32(Digest);
		return true;
	}

	bool ArtifactCanonical(const FArtifactRow& Row, TArray<uint8>& Out)
	{
		TArray<uint8> Name;
		TArray<uint8> Digest;
		if (!AsciiBytes(Row.Name, Name) || !DecodeHex32(Row.Sha256, Digest)) { return false; }
		Out = Le32(Name.Num());
		Out.Append(Name);
		Out.Append(Le64(Row.Bytes));
		Out.Append(Digest);
		return true;
	}

	bool LengthPrefixedAscii(const FString& Value, TArray<uint8>& Out)
	{
		TArray<uint8> Encoded;
		if (!AsciiBytes(Value, Encoded)) { return false; }
		Out = Le32(Encoded.Num());
		Out.Append(Encoded);
		return true;
	}

	bool IsPortableRelative(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 240 || FPaths::IsRelative(Value) == false ||
			Value.Contains(TEXT("\\")) || Value.Contains(TEXT(":")))
		{
			return false;
		}
		TArray<FString> Segments;
		Value.ParseIntoArray(Segments, TEXT("/"), false);
		if (Segments.Num() == 0)
		{
			return false;
		}
		for (const FString& Segment : Segments)
		{
			if (Segment.IsEmpty() || Segment == TEXT(".") || Segment == TEXT("..") ||
				Segment.EndsWith(TEXT(".")) || Segment.EndsWith(TEXT(" ")))
			{
				return false;
			}
			for (TCHAR Character : Segment)
			{
				if (!FChar::IsAlnum(Character) && Character != TEXT('.') &&
					Character != TEXT('_') && Character != TEXT('-'))
				{
					return false;
				}
			}
		}
		return true;
	}

	bool ParseJson(const TArray<uint8>& Bytes, TSharedPtr<FJsonObject>& Out, FString& OutError)
	{
		if (Bytes.IsEmpty() || Bytes.Num() > MaxRecordBytes || !IsUtf8(Bytes))
		{
			OutError = TEXT("record is not bounded strict UTF-8 JSON");
			return false;
		}
		FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
		const FString JsonText(Text.Length(), Text.Get());
		if (!PreflightJson(JsonText, OutError) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(
			JsonText), Out) || !Out)
		{
			OutError = TEXT("record is not valid JSON");
			return false;
		}
		return true;
	}

	bool ExactUint64(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, uint64& Out)
	{
		return Object->TryGetNumberField(Field, Out);
	}

	bool ParseArtifact(const TSharedPtr<FJsonObject>& Object, FArtifactRow& Out)
	{
		constexpr const TCHAR* Fields[] = {TEXT("name"), TEXT("bytes"), TEXT("sha256")};
		if (!ExactMembers(Object, Fields) || !Object->TryGetStringField(TEXT("name"), Out.Name) ||
			!Object->TryGetStringField(TEXT("sha256"), Out.Sha256) ||
			!ExactUint64(Object, TEXT("bytes"), Out.Bytes) || !IsPortableRelative(Out.Name) ||
			!IsLowerHex64(Out.Sha256))
		{
			return false;
		}
		return true;
	}

	bool ParseArtifactArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field,
		TArray<FArtifactRow>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object->TryGetArrayField(Field, Values) || !Values)
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			FArtifactRow Row;
			if (!ParseArtifact(Value->AsObject(), Row))
			{
				return false;
			}
			Out.Add(MoveTemp(Row));
		}
		return true;
	}

	bool ParseActive(const TArray<uint8>& Bytes, FActive& Out, FString& OutError)
	{
		TSharedPtr<FJsonObject> Object;
		constexpr const TCHAR* ActiveFields[] = {
			TEXT("schema"), TEXT("record_version"), TEXT("commit_generation"),
			TEXT("set_relative_path"), TEXT("pack_id"), TEXT("content_id"),
			TEXT("install_record_path"), TEXT("install_record_sha256"),
			TEXT("previous_content_id"), TEXT("previous_generation"), TEXT("active_checksum")};
		FString Schema;
		FString DeclaredChecksum;
		uint32 RecordVersion = 0;
		if (!ParseJson(Bytes, Object, OutError) || !ExactMembers(Object, ActiveFields) ||
			!Object->TryGetStringField(TEXT("schema"), Schema) ||
			Schema != TEXT("mattekar.rendition-active.v1") ||
			!Object->TryGetNumberField(TEXT("record_version"), RecordVersion) || RecordVersion != 1 ||
			!Object->TryGetStringField(TEXT("pack_id"), Out.PackId) ||
			!Object->TryGetStringField(TEXT("content_id"), Out.ContentId) ||
			!Object->TryGetStringField(TEXT("set_relative_path"), Out.SetRelativePath) ||
			!Object->TryGetStringField(TEXT("install_record_path"), Out.InstallRecordPath) ||
			!Object->TryGetStringField(TEXT("install_record_sha256"), Out.InstallRecordSha256) ||
			!Object->TryGetStringField(TEXT("active_checksum"), DeclaredChecksum) ||
			!IsLowerHex64(DeclaredChecksum) ||
			!ExactUint64(Object, TEXT("commit_generation"), Out.Generation) ||
			!IsLowerHex64(Out.ContentId) || !IsLowerHex64(Out.InstallRecordSha256) ||
			Out.SetRelativePath != TEXT("Sets/") + Out.ContentId ||
			Out.InstallRecordPath != Out.SetRelativePath + TEXT("/install.json"))
		{
			OutError = TEXT("active record identity/path fields are invalid");
			return false;
		}
		const bool bNullPreviousId = Object->HasTypedField<EJson::Null>(TEXT("previous_content_id"));
		const bool bNullPreviousGeneration = Object->HasTypedField<EJson::Null>(TEXT("previous_generation"));
		if (bNullPreviousId != bNullPreviousGeneration ||
			(!bNullPreviousId &&
				(!Object->TryGetStringField(TEXT("previous_content_id"), Out.PreviousContentId) ||
				 !ExactUint64(Object, TEXT("previous_generation"), Out.PreviousGeneration) ||
				 !IsLowerHex64(Out.PreviousContentId) ||
				 Out.PreviousGeneration >= Out.Generation ||
				 Out.PreviousContentId == Out.ContentId)))
		{
			OutError = TEXT("active previous identity fields are invalid");
			return false;
		}
		Out.bHasPrevious = !bNullPreviousId;
		TArray<TArray<uint8>> Fields;
		Fields.SetNum(9);
		Fields[1] = Le32(RecordVersion);
		Fields[2] = Le64(Out.Generation);
		TArray<uint8> PreviousId;
		if (!AsciiBytes(Schema, Fields[0]) ||
			!LengthPrefixedAscii(Out.SetRelativePath, Fields[3]) ||
			!AsciiBytes(Out.PackId, Fields[4]) ||
			!DecodeHex32(Out.ContentId, Fields[5]) ||
			!LengthPrefixedAscii(Out.InstallRecordPath, Fields[6]) ||
			!DecodeHex32(Out.InstallRecordSha256, Fields[7]) ||
			(Out.bHasPrevious && !DecodeHex32(Out.PreviousContentId, PreviousId)))
		{
			OutError = TEXT("active record checksum fields are invalid");
			return false;
		}
		if (!Out.bHasPrevious) { PreviousId.Init(0, 32); }
		Fields[8].Add(Out.bHasPrevious ? 1 : 0);
		Fields[8].Append(PreviousId);
		Fields[8].Append(Le64(Out.bHasPrevious ? Out.PreviousGeneration : 0));
		FString ComputedChecksum;
		if (!CanonicalHash(TEXT("MattekarActivePackV1"), Fields, ComputedChecksum) ||
			ComputedChecksum != DeclaredChecksum)
		{
			OutError = TEXT("active record checksum mismatch");
			return false;
		}
		return true;
	}

	bool ParseInstall(const TArray<uint8>& Bytes, FInstall& Out, FString& OutError,
		bool bRequireCurrentContract)
	{
		FMattekarInstallRecordSummary StrictSummary;
		if (!FMattekarBootstrapRenditionRecords::ParseInstallRecord(Bytes, OutError, &StrictSummary))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("Complete install record failed canonical parsing"); }
			return false;
		}
		const uint32 ContractRevision = StrictSummary.AcceptedContractRevision;
		// Ancestry is identity-only evidence, not a payload we mount. A current set
		// may legitimately descend from an older contract after an installer upgrade.
		if (!StrictSummary.bComplete || ContractRevision == 0 ||
			ContractRevision > LocalContentContractRevision ||
			(bRequireCurrentContract && ContractRevision != LocalContentContractRevision))
		{
			OutError = FString::Printf(TEXT("Local install contract %u is not accepted (current %u)"),
				ContractRevision, LocalContentContractRevision);
			return false;
		}
		TSharedPtr<FJsonObject> Object;
		constexpr const TCHAR* InstallFields[] = {
			TEXT("schema"), TEXT("record_version"), TEXT("state"),
			TEXT("accepted_contract_revision"), TEXT("accepted_contract_min"),
			TEXT("accepted_contract_max"), TEXT("built_against_base_content_id"),
			TEXT("required_capabilities"), TEXT("local_pack_id"), TEXT("local_content_id"),
			TEXT("envelope"), TEXT("catalog"), TEXT("containers"), TEXT("loose"),
			TEXT("producer_id"), TEXT("producer_version"), TEXT("corpus_id"),
			TEXT("commit_generation"), TEXT("install_record_checksum")};
		FString Schema;
		FString CorpusId;
		FString DeclaredChecksum;
		uint32 RecordVersion = 0;
		uint32 AcceptedRevision = 0;
		uint32 AcceptedMinimum = 0;
		uint32 AcceptedMaximum = 0;
		uint8 State = 0;
		const TSharedPtr<FJsonObject>* Envelope = nullptr;
		const TSharedPtr<FJsonObject>* Catalog = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* RequiredCapabilities = nullptr;
		if (!ParseJson(Bytes, Object, OutError) || !ExactMembers(Object, InstallFields) ||
			!Object->TryGetStringField(TEXT("schema"), Schema) ||
			Schema != TEXT("mattekar.rendition-install.v1") ||
			!Object->TryGetNumberField(TEXT("record_version"), RecordVersion) || RecordVersion != 1 ||
			!Object->TryGetNumberField(TEXT("state"), State) || State != 1 ||
			!Object->TryGetNumberField(TEXT("accepted_contract_revision"), AcceptedRevision) ||
			!Object->TryGetNumberField(TEXT("accepted_contract_min"), AcceptedMinimum) ||
			!Object->TryGetNumberField(TEXT("accepted_contract_max"), AcceptedMaximum) ||
			AcceptedRevision != ContractRevision ||
			AcceptedMinimum > ContractRevision ||
			AcceptedMaximum < ContractRevision ||
			!Object->TryGetStringField(TEXT("built_against_base_content_id"),
				Out.BuiltAgainstBaseContentId) || !IsLowerHex64(Out.BuiltAgainstBaseContentId) ||
			!Object->TryGetArrayField(TEXT("required_capabilities"), RequiredCapabilities) ||
			!RequiredCapabilities || RequiredCapabilities->Num() > 262144 ||
			!Object->TryGetStringField(TEXT("local_pack_id"), Out.PackId) ||
			!Object->TryGetStringField(TEXT("local_content_id"), Out.ContentId) ||
			!IsLowerHex64(Out.ContentId) ||
			!Object->TryGetStringField(TEXT("producer_id"), Out.ProducerId) ||
			!Object->TryGetStringField(TEXT("producer_version"), Out.ProducerVersion) ||
			!Object->TryGetStringField(TEXT("corpus_id"), CorpusId) || !IsLowerHex64(CorpusId) ||
			!Object->TryGetStringField(TEXT("install_record_checksum"), DeclaredChecksum) ||
			!IsLowerHex64(DeclaredChecksum) ||
			!ExactUint64(Object, TEXT("commit_generation"), Out.Generation) ||
			!Object->TryGetObjectField(TEXT("envelope"), Envelope) ||
			!Object->TryGetObjectField(TEXT("catalog"), Catalog) ||
			!ParseArtifact(*Envelope, Out.Envelope) || !ParseArtifact(*Catalog, Out.Catalog) ||
			!ParseArtifactArray(Object, TEXT("containers"), Out.Containers) ||
			!ParseArtifactArray(Object, TEXT("loose"), Out.Loose) ||
			Out.Loose.Num() > 262144 ||
			Out.Envelope.Name != TEXT("rendition_pack.json") ||
			Out.Catalog.Name != TEXT("rendition_catalog.bin"))
		{
			OutError = TEXT("Complete install record is invalid");
			return false;
		}
		// A Local set carries either the 3-container pakchunk1 trio (hybrid) or zero
		// containers (cookless, loose corpora only). No partial trio is accepted.
		if (Out.Containers.Num() == 3)
		{
			if (Out.Containers[0].Name != TEXT("Paks/pakchunk1-Windows.pak") ||
				Out.Containers[1].Name != TEXT("Paks/pakchunk1-Windows.utoc") ||
				Out.Containers[2].Name != TEXT("Paks/pakchunk1-Windows.ucas"))
			{
				OutError = TEXT("Complete install record is invalid");
				return false;
			}
		}
		else if (Out.Containers.Num() != 0)
		{
			OutError = TEXT("Complete install record is invalid");
			return false;
		}
		for (int32 Index = 1; Index < Out.Loose.Num(); ++Index)
		{
			if (Out.Loose[Index - 1].Name >= Out.Loose[Index].Name)
			{
				OutError = TEXT("Complete install loose artifacts are not canonical");
				return false;
			}
		}
		Out.ContractMinimum = AcceptedMinimum;
		Out.ContractMaximum = AcceptedMaximum;
		if (StrictSummary.CommitGeneration != Out.Generation ||
			StrictSummary.PackId != Out.PackId || StrictSummary.ContentId != Out.ContentId)
		{
			OutError = TEXT("Complete install record canonical summary disagrees");
			return false;
		}
		return true;
	}

	bool ArtifactTableHash(uint8 Role, const TArray<FArtifactRow>& Containers,
		const TArray<FArtifactRow>& Loose, FString& OutHex)
	{
		TArray<TArray<uint8>> Fields;
		Fields.Add(TArray<uint8>({Role}));
		Fields.Add(Le32(Containers.Num()));
		for (const FArtifactRow& Row : Containers)
		{
			TArray<uint8> Encoded;
			if (!ArtifactCanonical(Row, Encoded)) { return false; }
			Fields.Add(MoveTemp(Encoded));
		}
		Fields.Add(Le32(Loose.Num()));
		for (const FArtifactRow& Row : Loose)
		{
			TArray<uint8> Encoded;
			if (!ArtifactCanonical(Row, Encoded)) { return false; }
			Fields.Add(MoveTemp(Encoded));
		}
		return CanonicalHash(TEXT("MattekarArtifactTableV1"), Fields, OutHex);
	}

	template <typename T>
	bool ReadPod(TArrayView<const uint8> Bytes, uint64 Offset, T& Out)
	{
		if (Offset > static_cast<uint64>(Bytes.Num()) || sizeof(T) >
			static_cast<uint64>(Bytes.Num()) - Offset) { return false; }
		FMemory::Memcpy(&Out, Bytes.GetData() + Offset, sizeof(T));
		return true;
	}

	bool CatalogSummary(TArrayView<const uint8> Bytes, uint32 OutCounts[11],
		uint32 OutProvenance[4], FString& OutError)
	{
		constexpr uint32 Limits[11] = {
			1048576, 524288, 524288, 1048576, 262144,
			1048576, 1048576, 262144, 524288, 262144, 262144};
		constexpr uint32 Strides[11] = {0, 0, 144, 4, 72, 8, 12, 48, 12, 0, 0};
		if (Bytes.Num() < 384 || static_cast<uint64>(Bytes.Num()) > 512ull * 1024ull * 1024ull ||
			FMemory::Memcmp(Bytes.GetData(), "MTRD", 4) != 0)
		{
			OutError = TEXT("MTRD catalog header is unavailable"); return false;
		}
		uint16 Schema = 0, HeaderSize = 0;
		uint64 FileSize = 0, DirectoryOffset = 0, DirectorySize = 0;
		uint32 Sections = 0, Flags = 0;
		if (!ReadPod(Bytes, 4, Schema) || !ReadPod(Bytes, 6, HeaderSize) ||
			!ReadPod(Bytes, 8, FileSize) || !ReadPod(Bytes, 16, Sections) ||
			!ReadPod(Bytes, 20, Flags) || !ReadPod(Bytes, 24, DirectoryOffset) ||
			!ReadPod(Bytes, 32, DirectorySize) || (Schema != 1 && Schema != 2) ||
			HeaderSize != 64 || FileSize != static_cast<uint64>(Bytes.Num()) ||
			Sections != (Schema == 2 ? 11u : 10u) || Flags != 0 ||
			DirectoryOffset != 64 || DirectorySize != Sections * 32)
		{
			OutError = TEXT("MTRD catalog header is invalid"); return false;
		}
		FMemory::Memzero(OutCounts, sizeof(uint32) * 11);
		uint64 ClaimedEnd = 64 + DirectorySize;
		uint64 RecordsOffset = 0;
		for (uint32 Index = 0; Index < Sections; ++Index)
		{
			const uint64 Descriptor = 64 + Index * 32;
			uint16 Kind = 0, Version = 0;
			uint32 SectionFlags = 0, Count = 0, Stride = 0;
			uint64 Offset = 0, Size = 0;
			if (!ReadPod(Bytes, Descriptor, Kind) || !ReadPod(Bytes, Descriptor + 2, Version) ||
				!ReadPod(Bytes, Descriptor + 4, SectionFlags) ||
				!ReadPod(Bytes, Descriptor + 8, Offset) || !ReadPod(Bytes, Descriptor + 16, Size) ||
				!ReadPod(Bytes, Descriptor + 24, Count) || !ReadPod(Bytes, Descriptor + 28, Stride) ||
				Kind != Index + 1 || Version != 1 || SectionFlags != 0 || Count > Limits[Index] ||
				Stride != Strides[Index] || Offset % 8 != 0 || Offset < ClaimedEnd ||
				Offset > static_cast<uint64>(Bytes.Num()) || Size > static_cast<uint64>(Bytes.Num()) - Offset ||
				(Stride != 0 && Size != static_cast<uint64>(Count) * Stride))
			{
				OutError = TEXT("MTRD catalog section directory is invalid"); return false;
			}
			OutCounts[Index] = Count;
			if (Index == 2) { RecordsOffset = Offset; }
			ClaimedEnd = Offset + Size;
		}
		if (ClaimedEnd != static_cast<uint64>(Bytes.Num()))
		{
			OutError = TEXT("MTRD catalog has trailing bytes"); return false;
		}
		FMemory::Memzero(OutProvenance, sizeof(uint32) * 4);
		for (uint32 Index = 0; Index < OutCounts[2]; ++Index)
		{
			const uint8 Provenance = Bytes[RecordsOffset + static_cast<uint64>(Index) * 144 + 43];
			if (Provenance > 3) { OutError = TEXT("MTRD catalog provenance is unknown"); return false; }
			++OutProvenance[Provenance];
		}
		return true;
	}
}
