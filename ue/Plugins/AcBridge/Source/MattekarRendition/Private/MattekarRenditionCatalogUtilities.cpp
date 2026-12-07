#include "MattekarRenditionCatalogUtilities.h"

#include "Algo/AllOf.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"

namespace MattekarRenditionCatalogPrivate
{
	bool ReadU16(TArrayView<const uint8> Bytes, uint64& Offset, uint16& Out)
	{
		if (!HasRange(Bytes, Offset, 2)) { return false; }
		const uint8* Ptr = Bytes.GetData() + Offset;
		Out = static_cast<uint16>(Ptr[0]) |
			(static_cast<uint16>(Ptr[1]) << 8);
		Offset += 2;
		return true;
	}

	bool ReadU32(TArrayView<const uint8> Bytes, uint64& Offset, uint32& Out)
	{
		if (!HasRange(Bytes, Offset, 4)) { return false; }
		const uint8* Ptr = Bytes.GetData() + Offset;
		Out = static_cast<uint32>(Ptr[0]) |
			(static_cast<uint32>(Ptr[1]) << 8) |
			(static_cast<uint32>(Ptr[2]) << 16) |
			(static_cast<uint32>(Ptr[3]) << 24);
		Offset += 4;
		return true;
	}

	int32 CompareBytes(TArrayView<const uint8> A, TArrayView<const uint8> B)
	{
		const int32 Shared = FMath::Min(A.Num(), B.Num());
		for (int32 Index = 0; Index < Shared; ++Index)
		{
			if (A[Index] != B[Index]) { return A[Index] < B[Index] ? -1 : 1; }
		}
		return A.Num() == B.Num() ? 0 : (A.Num() < B.Num() ? -1 : 1);
	}

	bool IsProjectSlug(TArrayView<const uint8> Value)
	{
		if (Value.Num() < 1 || Value.Num() > 64 || !IsAsciiLowerAlnum(Value[0])) { return false; }
		for (int32 Index = 1; Index < Value.Num(); ++Index)
		{
			const uint8 Ch = Value[Index];
			if (!IsAsciiLowerAlnum(Ch) && Ch != '.' && Ch != '-') { return false; }
		}
		return true;
	}

	bool IsLocalePart(
		TArrayView<const uint8> Part,
		int32 Position,
		bool& bSawScript,
		bool& bSawRegion,
		bool& bSawVariant)
	{
		if (Position == 0)
		{
			if (Part.Num() < 2 || Part.Num() > 3) { return false; }
			for (uint8 Ch : Part) { if (!IsAsciiLower(Ch)) { return false; } }
			return true;
		}
		if (!bSawScript && !bSawRegion && !bSawVariant &&
			Part.Num() == 4 && IsAsciiUpper(Part[0]))
		{
			for (int32 Index = 1; Index < 4; ++Index) { if (!IsAsciiLower(Part[Index])) { return false; } }
			bSawScript = true;
			return true;
		}
		if (!bSawRegion && !bSawVariant &&
			((Part.Num() == 2 && IsAsciiUpper(Part[0]) && IsAsciiUpper(Part[1])) ||
			(Part.Num() == 3 && IsAsciiDigit(Part[0]) && IsAsciiDigit(Part[1]) && IsAsciiDigit(Part[2]))))
		{
			bSawRegion = true;
			return true;
		}
		const bool bDigitVariant = Part.Num() == 4 && IsAsciiDigit(Part[0]);
		if (!bDigitVariant && (Part.Num() < 5 || Part.Num() > 8)) { return false; }
		for (int32 Index = bDigitVariant ? 1 : 0; Index < Part.Num(); ++Index)
		{
			if (!IsAsciiLowerAlnum(Part[Index])) { return false; }
		}
		bSawVariant = true;
		return true;
	}

	bool IsLocale(TArrayView<const uint8> Value)
	{
		if (Value.Num() < 2 || Value.Num() > 35) { return false; }
		bool bSawScript = false;
		bool bSawRegion = false;
		bool bSawVariant = false;
		int32 Start = 0;
		int32 Position = 0;
		for (int32 Index = 0; Index <= Value.Num(); ++Index)
		{
			if (Index == Value.Num() || Value[Index] == '-')
			{
				if (!IsLocalePart(
					Value.Slice(Start, Index - Start), Position++,
					bSawScript, bSawRegion, bSawVariant))
				{
					return false;
				}
				Start = Index + 1;
			}
		}
		return true;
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

	bool CanonicalHash(
		const ANSICHAR* Domain,
		const TArray<TArray<uint8>>& Fields,
		uint8 (&OutDigest)[SHA256_DIGEST_LENGTH])
	{
		FCanonicalHasher Hasher(Domain, static_cast<uint32>(Fields.Num()));
		for (const TArray<uint8>& Field : Fields)
		{
			Hasher.AddField(Field);
		}
		return Hasher.Finish(OutDigest);
	}

	FCanonicalHasher::FCanonicalHasher(const ANSICHAR* Domain, uint32 FieldCount)
		: FieldsLeft(FieldCount)
	{
		bValid = SHA256_Init(&Context) == 1;
		Update(Domain, static_cast<uint32>(FCStringAnsi::Strlen(Domain)));
		const uint8 Zero = 0;
		Update(&Zero, 1);
		UpdateU32(FieldCount);
	}

	void FCanonicalHasher::AddField(TArrayView<const uint8> Field)
	{
		BeginField(static_cast<uint32>(Field.Num()));
		Append(Field);
	}

	void FCanonicalHasher::AddU32Field(uint32 Value)
	{
		const uint8 Bytes[4] = {
			static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24),
		};
		AddField(Bytes);
	}

	void FCanonicalHasher::BeginField(uint32 Length)
	{
		if (FieldsLeft == 0 || FieldBytesLeft != 0)
		{
			bValid = false;
			return;
		}
		--FieldsLeft;
		FieldBytesLeft = Length;
		UpdateU32(Length);
	}

	void FCanonicalHasher::Append(TArrayView<const uint8> Part)
	{
		if (static_cast<uint32>(Part.Num()) > FieldBytesLeft)
		{
			bValid = false;
			return;
		}
		FieldBytesLeft -= static_cast<uint32>(Part.Num());
		Update(Part.GetData(), static_cast<uint32>(Part.Num()));
	}

	void FCanonicalHasher::AppendU8(uint8 Value)
	{
		Append(TArrayView<const uint8>(&Value, 1));
	}

	bool FCanonicalHasher::Finish(uint8 (&OutDigest)[SHA256_DIGEST_LENGTH])
	{
		return SHA256_Final(OutDigest, &Context) == 1 && bValid && FieldsLeft == 0 && FieldBytesLeft == 0;
	}

	void FCanonicalHasher::Update(const void* Data, uint32 Length)
	{
		if (bValid && Length != 0 && SHA256_Update(&Context, Data, Length) != 1)
		{
			bValid = false;
		}
	}

	void FCanonicalHasher::UpdateU32(uint32 Value)
	{
		const uint8 Bytes[4] = {
			static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24),
		};
		Update(Bytes, 4);
	}

	bool ValidateKey(TArrayView<const uint8> Key, uint32 Depth, FString& OutError)
	{
		if (Depth >= MaxKeyDepth || Key.Num() < 10 || Key.Num() > static_cast<int32>(MaxKeyBytes))
		{
			OutError = TEXT("MTRD key byte length or nesting is invalid");
			return false;
		}
		uint64 Offset = 0;
		uint16 Schema = 0;
		uint8 Namespace = 0, Kind = 0, Identity = 0, Reserved = 0;
		uint16 QualifierCount = 0, LocaleBytes = 0;
		if (!ReadU16(Key, Offset, Schema) || !ReadU8(Key, Offset, Namespace) ||
			!ReadU8(Key, Offset, Kind) || !ReadU8(Key, Offset, Identity) ||
			!ReadU8(Key, Offset, Reserved) || !ReadU16(Key, Offset, QualifierCount) ||
			!ReadU16(Key, Offset, LocaleBytes) || Schema != 1 || Namespace > 5 ||
			Kind > 12 || Identity > 2 || Reserved != 0 || QualifierCount > MaxQualifiers ||
			!HasRange(Key, Offset, LocaleBytes))
		{
			OutError = TEXT("MTRD key prefix is invalid");
			return false;
		}
		const TArrayView<const uint8> Locale = Key.Slice(static_cast<int32>(Offset), LocaleBytes);
		Offset += LocaleBytes;
		if ((Namespace == 3 && !IsLocale(Locale)) || (Namespace != 3 && LocaleBytes != 0) ||
			(Namespace == 4 && Identity != 2) || (Namespace != 4 && Identity == 2) ||
			(Namespace == 5 && Identity != 1) || (Namespace != 5 && Identity == 1))
		{
			OutError = TEXT("MTRD key namespace identity is invalid");
			return false;
		}
		if (Identity == 0)
		{
			uint32 Did = 0;
			if (!ReadU32(Key, Offset, Did)) { OutError = TEXT("MTRD key DID is truncated"); return false; }
		}
		else if (Identity == 1)
		{
			uint16 SlugBytes = 0;
			if (!ReadU16(Key, Offset, SlugBytes) || !HasRange(Key, Offset, SlugBytes) ||
				!IsProjectSlug(Key.Slice(static_cast<int32>(Offset), SlugBytes)))
			{
				OutError = TEXT("MTRD project slug is invalid");
				return false;
			}
			Offset += SlugBytes;
		}
		else if (!HasRange(Key, Offset, 32))
		{
			OutError = TEXT("MTRD composite digest is truncated");
			return false;
		}
		else { Offset += 32; }

		int32 PreviousTag = -1;
		constexpr uint8 QualifierTypes[] = {0, 2, 0, 2, 2, 0, 2};
		for (uint16 Index = 0; Index < QualifierCount; ++Index)
		{
			uint16 Tag = 0;
			uint8 ValueKind = 0, QualifierReserved = 0;
			if (!ReadU16(Key, Offset, Tag) || !ReadU8(Key, Offset, ValueKind) ||
				!ReadU8(Key, Offset, QualifierReserved) || Tag >= UE_ARRAY_COUNT(QualifierTypes) ||
				static_cast<int32>(Tag) <= PreviousTag || ValueKind != QualifierTypes[Tag] ||
				QualifierReserved != 0)
			{
				OutError = TEXT("MTRD key qualifier is noncanonical");
				return false;
			}
			PreviousTag = Tag;
			if (ValueKind == 0)
			{
				uint32 Value = 0;
				if (!ReadU32(Key, Offset, Value)) { OutError = TEXT("MTRD uint qualifier is truncated"); return false; }
			}
			else if (ValueKind == 2)
			{
				uint16 SlugBytes = 0;
				if (!ReadU16(Key, Offset, SlugBytes) || !HasRange(Key, Offset, SlugBytes))
				{
					OutError = TEXT("MTRD slug qualifier is truncated");
					return false;
				}
				const TArrayView<const uint8> Slug = Key.Slice(static_cast<int32>(Offset), SlugBytes);
				if ((Tag == 3 && !IsLocale(Slug)) || (Tag != 3 && !IsProjectSlug(Slug)))
				{
					OutError = TEXT("MTRD slug qualifier is invalid");
					return false;
				}
				Offset += SlugBytes;
			}
		}
		if (Offset != static_cast<uint64>(Key.Num()))
		{
			OutError = TEXT("MTRD key has trailing bytes");
			return false;
		}
		return true;
	}

	bool IsValidJsonString(const FString& Value, int32& OutUtf8Bytes)
	{
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			const uint32 Ch = Value[Index];
			if (Ch == 0 || (Ch >= 0xDC00 && Ch <= 0xDFFF)) { return false; }
			if (Ch >= 0xD800 && Ch <= 0xDBFF)
			{
				if (++Index >= Value.Len() || Value[Index] < 0xDC00 || Value[Index] > 0xDFFF)
				{
					return false;
				}
			}
		}
		const FTCHARToUTF8 Converted(*Value, Value.Len());
		OutUtf8Bytes = Converted.Length();
		return true;
	}

	bool PreflightEnvelopeJson(const FString& Text, FString& OutError)
	{
		struct FScope
		{
			bool bObject = false;
			uint32 Values = 0;
			TSet<FString> Keys;
		};
		TArray<FScope> Scopes;
		TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
		EJsonNotation Notation;
		while (Reader->ReadNext(Notation))
		{
			if (Notation == EJsonNotation::Error)
			{
				OutError = FString::Printf(TEXT("rendition envelope JSON is malformed: %s"),
					*Reader->GetErrorMessage());
				return false;
			}
			if (!Scopes.IsEmpty() && Scopes.Last().bObject && Notation != EJsonNotation::ObjectEnd)
			{
				const FString Identifier = Reader->GetIdentifier();
				int32 IdentifierBytes = 0;
				if (!IsValidJsonString(Identifier, IdentifierBytes) || IdentifierBytes > 4096 ||
					Scopes.Last().Keys.Contains(Identifier) || Scopes.Last().Keys.Num() >= 65536)
				{
					OutError = TEXT("rendition envelope has an invalid, duplicate, or excessive member");
					return false;
				}
				Scopes.Last().Keys.Add(Identifier);
			}
			else if (!Scopes.IsEmpty() && !Scopes.Last().bObject &&
				Notation != EJsonNotation::ArrayEnd && ++Scopes.Last().Values > 1048576)
			{
				OutError = TEXT("rendition envelope array exceeds v1 bound");
				return false;
			}
			if (Notation == EJsonNotation::String)
			{
				int32 StringBytes = 0;
				if (!IsValidJsonString(Reader->GetValueAsString(), StringBytes) || StringBytes > 4096)
				{
					OutError = TEXT("rendition envelope string is invalid or excessive");
					return false;
				}
			}
			else if (Notation == EJsonNotation::Number)
			{
				const FString& NumberText = Reader->GetValueAsNumberString();
				const bool bCanonicalUnsignedInteger = !NumberText.IsEmpty() &&
					(NumberText.Len() == 1 || NumberText[0] != '0') &&
					Algo::AllOf(NumberText, [](TCHAR Ch) { return Ch >= '0' && Ch <= '9'; });
				if (!bCanonicalUnsignedInteger || !FMath::IsFinite(Reader->GetValueAsNumber()))
				{
					OutError = TEXT("rendition envelope number is not a canonical unsigned integer");
					return false;
				}
			}
			if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart)
			{
				if (Scopes.Num() >= 16)
				{
					OutError = TEXT("rendition envelope nesting exceeds v1 bound");
					return false;
				}
				FScope& Scope = Scopes.AddDefaulted_GetRef();
				Scope.bObject = Notation == EJsonNotation::ObjectStart;
			}
			else if (Notation == EJsonNotation::ObjectEnd || Notation == EJsonNotation::ArrayEnd)
			{
				if (Scopes.IsEmpty())
				{
					OutError = TEXT("rendition envelope JSON scope is malformed");
					return false;
				}
				Scopes.Pop(EAllowShrinking::No);
			}
		}
		if (!Reader->GetErrorMessage().IsEmpty() || !Scopes.IsEmpty())
		{
			OutError = TEXT("rendition envelope JSON is incomplete");
			return false;
		}
		return true;
	}

	bool JsonUint(
		const TSharedPtr<FJsonObject>& Object,
		const TCHAR* Name,
		uint64 Maximum,
		uint64& OutValue)
	{
		// Require an actual JSON number: Unreal's TryGetNumberField would coerce a
		// numeric string or boolean, which the Python reference rejects by type.
		const TSharedPtr<FJsonValue> Field = Object.IsValid() ? Object->TryGetField(Name) : nullptr;
		double Value = 0.0;
		if (!Field.IsValid() || Field->Type != EJson::Number || !Field->TryGetNumber(Value) ||
			!FMath::IsFinite(Value) || Value < 0.0 || Value > static_cast<double>(Maximum) ||
			FMath::FloorToDouble(Value) != Value)
		{
			return false;
		}
		OutValue = static_cast<uint64>(Value);
		return true;
	}

	bool DecodeHex32(const FString& Value, TArray<uint8>& OutBytes)
	{
		if (Value.Len() != 64) { return false; }
		OutBytes.Reset(32);
		for (int32 Index = 0; Index < 64; Index += 2)
		{
			auto Nibble = [](TCHAR Ch) -> int32
			{
				if (Ch >= '0' && Ch <= '9') { return Ch - '0'; }
				if (Ch >= 'a' && Ch <= 'f') { return Ch - 'a' + 10; }
				return -1;
			};
			const int32 High = Nibble(Value[Index]);
			const int32 Low = Nibble(Value[Index + 1]);
			if (High < 0 || Low < 0) { return false; }
			OutBytes.Add(static_cast<uint8>((High << 4) | Low));
		}
		return true;
	}
}
