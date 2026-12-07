#include "MattekarRenditionRecordsUtilities.h"

#include "MattekarRenditionCatalogUtilities.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace MattekarRenditionRecordsPrivate
{
	void PutU16(TArray<uint8>& Out, uint16 Value)
	{
		Out.Add(static_cast<uint8>(Value & 0xFF));
		Out.Add(static_cast<uint8>((Value >> 8) & 0xFF));
	}

	// Exact uint64 read. FJsonValue stores numbers as double, which loses precision
	// above 2^53 and can round toward 2^64; the Python reference keeps exact ints, so
	// records are deserialized with StoreNumbersAsStrings and the digit lexeme (which
	// PreflightEnvelopeJson already proved canonical) is parsed straight into uint64.
	bool JsonUint64(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, uint64& Out)
	{
		const TSharedPtr<FJsonValue> Value = Object.IsValid() ? Object->TryGetField(Name) : nullptr;
		FString Lexeme;
		if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetString(Lexeme) ||
			Lexeme.IsEmpty())
		{
			return false;
		}
		uint64 Result = 0;
		for (TCHAR Ch : Lexeme)
		{
			if (Ch < '0' || Ch > '9') { return false; }
			const uint64 Digit = static_cast<uint64>(Ch - '0');
			if (Result > (MAX_uint64 - Digit) / 10) { return false; }
			Result = Result * 10 + Digit;
		}
		Out = Result;
		return true;
	}

	bool RecordJson(TArrayView<const uint8> Bytes, TSharedPtr<FJsonObject>& OutRoot, FString& OutError)
	{
		if (Bytes.IsEmpty() || Bytes.Num() > static_cast<int32>(MaxRecordBytes) || !MattekarRenditionCatalogPrivate::IsUtf8(Bytes))
		{
			OutError = TEXT("record bytes are outside v1 bounds");
			return false;
		}
		const FUTF8ToTCHAR Converted(
			reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
		const FString Text(Converted.Length(), Converted.Get());
		if (!MattekarRenditionCatalogPrivate::PreflightEnvelopeJson(Text, OutError)) { return false; }
		TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
		if (!FJsonSerializer::Deserialize(
				Reader, OutRoot, FJsonSerializer::EFlags::StoreNumbersAsStrings) ||
			!OutRoot.IsValid())
		{
			OutError = TEXT("record root is not a JSON object");
			return false;
		}
		return true;
	}

	bool ExactMembers(const TSharedPtr<FJsonObject>& Object, const TCHAR* const* Names, int32 Count)
	{
		// Case-sensitive: TMap<FString> lookup (and HasField) fold case, but the Python
		// reference matches JSON member names exactly. Count + a case-sensitive match of
		// every actual key against the expected set is a bijection (keys are unique).
		if (!Object.IsValid() || Object->Values.Num() != Count) { return false; }
		for (auto It = Object->Values.CreateConstIterator(); It; ++It)
		{
			const FStringView Key(It.Key());
			bool bMatched = false;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (Key.Equals(FStringView(Names[Index]), ESearchCase::CaseSensitive)) { bMatched = true; break; }
			}
			if (!bMatched) { return false; }
		}
		return true;
	}

	bool AsciiBytesChecked(const FString& Value, TArray<uint8>& Out)
	{
		Out.Reset(Value.Len());
		for (TCHAR Ch : Value)
		{
			if (Ch == 0 || Ch > 0x7F) { return false; }
			Out.Add(static_cast<uint8>(Ch));
		}
		return true;
	}

	bool StringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, FString& Out)
	{
		// Require an actual JSON string: Unreal's TryGetString would coerce a number
		// or boolean to text, which the Python reference rejects by type.
		const TSharedPtr<FJsonValue> Field = Object.IsValid() ? Object->TryGetField(Name) : nullptr;
		if (!Field.IsValid() || Field->Type != EJson::String) { return false; }
		return Field->TryGetString(Out);
	}

	bool SlugField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name)
	{
		FString Text;
		TArray<uint8> Bytes;
		return StringField(Object, Name, Text) && AsciiBytesChecked(Text, Bytes) && MattekarRenditionCatalogPrivate::IsProjectSlug(Bytes);
	}

	bool HexField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, TArray<uint8>& Out)
	{
		FString Text;
		return StringField(Object, Name, Text) && MattekarRenditionCatalogPrivate::DecodeHex32(Text, Out);
	}

	bool IsPortableName(const FString& Value)
	{
		TArray<uint8> Bytes;
		if (!AsciiBytesChecked(Value, Bytes) || Bytes.IsEmpty() || Bytes.Num() > 240)
		{
			return false;
		}
		if (Value.StartsWith(TEXT("/")) || Value.Contains(TEXT("\\")) || Value.Contains(TEXT(":")))
		{
			return false;
		}
		for (uint8 Ch : Bytes)
		{
			const bool bOk = (Ch >= 'A' && Ch <= 'Z') || (Ch >= 'a' && Ch <= 'z') ||
				(Ch >= '0' && Ch <= '9') || Ch == '.' || Ch == '_' || Ch == '/' || Ch == '-';
			if (!bOk) { return false; }
		}
		TArray<FString> Segments;
		Value.ParseIntoArray(Segments, TEXT("/"), false);
		for (const FString& Segment : Segments)
		{
			if (Segment.IsEmpty() || Segment == TEXT(".") || Segment == TEXT("..") ||
				Segment.EndsWith(TEXT(".")) || Segment.EndsWith(TEXT(" ")))
			{
				return false;
			}
		}
		return true;
	}

	FString FoldName(const FString& Value) { return Value.ToLower(); }

	FString HexString(const TArray<uint8>& Bytes)
	{
		static const TCHAR* Digits = TEXT("0123456789abcdef");
		FString Result;
		Result.Reserve(Bytes.Num() * 2);
		for (uint8 Byte : Bytes)
		{
			Result.AppendChar(Digits[Byte >> 4]);
			Result.AppendChar(Digits[Byte & 0xF]);
		}
		return Result;
	}

	TArray<uint8> FSlot::Canonical() const
	{
		TArray<uint8> Row;
		TArray<uint8> NameBytes;
		AsciiBytesChecked(Name, NameBytes);
		Row.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(NameBytes.Num())));
		Row.Append(NameBytes);
		Row.Append(MattekarRenditionCatalogPrivate::U64Bytes(Bytes));
		Row.Append(Sha);
		return Row;
	}

	bool ParseSlot(const TSharedPtr<FJsonValue>& Value, FSlot& Out, FString& OutError)
	{
		const TCHAR* Names[] = {TEXT("bytes"), TEXT("name"), TEXT("sha256")};
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Object) || !ExactMembers(*Object, Names, 3))
		{
			OutError = TEXT("file slot has unknown or missing members");
			return false;
		}
		uint64 Bytes = 0;
		if (!StringField(*Object, TEXT("name"), Out.Name) || !IsPortableName(Out.Name) ||
			!JsonUint64(*Object, TEXT("bytes"), Bytes) ||
			!HexField(*Object, TEXT("sha256"), Out.Sha))
		{
			OutError = TEXT("file slot name, bytes, or sha256 is invalid");
			return false;
		}
		Out.Bytes = Bytes;
		return true;
	}

	bool BuildKeyFromJson(const TSharedPtr<FJsonObject>& Object, TArray<uint8>& Out, FString& OutError)
	{
		uint64 Namespace = 0;
		uint64 Kind = 0;
		if (!Object.IsValid() || !MattekarRenditionCatalogPrivate::JsonUint(Object, TEXT("namespace"), 5, Namespace) ||
			!MattekarRenditionCatalogPrivate::JsonUint(Object, TEXT("kind"), 12, Kind))
		{
			OutError = TEXT("asset key namespace or kind is invalid");
			return false;
		}
		const bool bLanguage = Namespace == 3;
		// Closed schema, case-sensitive keys: {namespace, kind, identity} plus locale
		// (iff language) plus an optional qualifiers member, and nothing else.
		for (auto It = Object->Values.CreateConstIterator(); It; ++It)
		{
			const FStringView Key(It.Key());
			const bool bKnown = Key.Equals(FStringView(TEXT("namespace")), ESearchCase::CaseSensitive) ||
				Key.Equals(FStringView(TEXT("kind")), ESearchCase::CaseSensitive) ||
				Key.Equals(FStringView(TEXT("identity")), ESearchCase::CaseSensitive) ||
				Key.Equals(FStringView(TEXT("qualifiers")), ESearchCase::CaseSensitive) ||
				(bLanguage && Key.Equals(FStringView(TEXT("locale")), ESearchCase::CaseSensitive));
			if (!bKnown) { OutError = TEXT("asset key has unknown or missing members"); return false; }
		}
		if (!Object->HasField(TEXT("identity")) || (bLanguage && !Object->HasField(TEXT("locale"))))
		{
			OutError = TEXT("asset key has unknown or missing members");
			return false;
		}
		const TSharedPtr<FJsonObject>* Identity = nullptr;
		if (!Object->TryGetObjectField(TEXT("identity"), Identity) || !Identity->IsValid() ||
			(*Identity)->Values.Num() != 1)
		{
			OutError = TEXT("asset key identity must name exactly one variant");
			return false;
		}
		FStringView IdentityVariant;
		for (auto It = (*Identity)->Values.CreateConstIterator(); It; ++It) { IdentityVariant = FStringView(It.Key()); }
		uint8 IdentityKind = 0;
		TArray<uint8> IdentityBytes;
		if (IdentityVariant.Equals(FStringView(TEXT("did32")), ESearchCase::CaseSensitive))
		{
			uint64 Did = 0;
			if (!MattekarRenditionCatalogPrivate::JsonUint(*Identity, TEXT("did32"), MAX_uint32, Did)) { OutError = TEXT("did32 invalid"); return false; }
			IdentityKind = 0;
			IdentityBytes = MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Did));
		}
		else if (IdentityVariant.Equals(FStringView(TEXT("project_slug")), ESearchCase::CaseSensitive))
		{
			FString Slug;
			TArray<uint8> SlugBytes;
			if (!StringField(*Identity, TEXT("project_slug"), Slug) || !AsciiBytesChecked(Slug, SlugBytes))
			{
				OutError = TEXT("project_slug invalid");
				return false;
			}
			IdentityKind = 1;
			PutU16(IdentityBytes, static_cast<uint16>(SlugBytes.Num()));
			IdentityBytes.Append(SlugBytes);
		}
		else if (IdentityVariant.Equals(FStringView(TEXT("composite_digest")), ESearchCase::CaseSensitive))
		{
			if (!HexField(*Identity, TEXT("composite_digest"), IdentityBytes)) { OutError = TEXT("composite_digest invalid"); return false; }
			IdentityKind = 2;
		}
		else { OutError = TEXT("asset key identity variant is unknown"); return false; }

		TArray<uint8> LocaleBytes;
		if (bLanguage)
		{
			FString Locale;
			if (!StringField(Object, TEXT("locale"), Locale) || !AsciiBytesChecked(Locale, LocaleBytes))
			{
				OutError = TEXT("asset key locale invalid");
				return false;
			}
		}

		TArray<TArray<uint8>> Qualifiers;
		if (Object->HasField(TEXT("qualifiers")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (!Object->TryGetArrayField(TEXT("qualifiers"), Rows) || Rows->Num() == 0)
			{
				OutError = TEXT("asset key qualifiers must be a nonempty array when present");
				return false;
			}
			for (const TSharedPtr<FJsonValue>& Element : *Rows)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				uint64 Tag = 0;
				if (!Element.IsValid() || !Element->TryGetObject(Row) || (*Row)->Values.Num() != 2 ||
					!MattekarRenditionCatalogPrivate::JsonUint(*Row, TEXT("tag"), 6, Tag))
				{
					OutError = TEXT("asset key qualifier is malformed");
					return false;
				}
				bool bTag = false, bUint = false, bSlug = false;
				for (auto It = (*Row)->Values.CreateConstIterator(); It; ++It)
				{
					const FStringView Key(It.Key());
					if (Key.Equals(FStringView(TEXT("tag")), ESearchCase::CaseSensitive)) { bTag = true; }
					else if (Key.Equals(FStringView(TEXT("uint32")), ESearchCase::CaseSensitive)) { bUint = true; }
					else if (Key.Equals(FStringView(TEXT("slug")), ESearchCase::CaseSensitive)) { bSlug = true; }
					else { OutError = TEXT("asset key qualifier has unknown member"); return false; }
				}
				if (!bTag)
				{
					OutError = TEXT("asset key qualifier is malformed");
					return false;
				}
				TArray<uint8> Qualifier;
				PutU16(Qualifier, static_cast<uint16>(Tag));
				if (bUint && !bSlug)
				{
					uint64 Value = 0;
					if (!MattekarRenditionCatalogPrivate::JsonUint(*Row, TEXT("uint32"), MAX_uint32, Value)) { OutError = TEXT("qualifier uint32 invalid"); return false; }
					Qualifier.Add(0);
					Qualifier.Add(0);
					Qualifier.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Value)));
				}
				else if (bSlug && !bUint)
				{
					FString Slug;
					TArray<uint8> SlugBytes;
					if (!StringField(*Row, TEXT("slug"), Slug) || !AsciiBytesChecked(Slug, SlugBytes)) { OutError = TEXT("qualifier slug invalid"); return false; }
					Qualifier.Add(2);
					Qualifier.Add(0);
					PutU16(Qualifier, static_cast<uint16>(SlugBytes.Num()));
					Qualifier.Append(SlugBytes);
				}
				else { OutError = TEXT("asset key qualifier has unknown or missing members"); return false; }
				Qualifiers.Add(MoveTemp(Qualifier));
			}
		}

		Out.Reset();
		PutU16(Out, 1);
		Out.Add(static_cast<uint8>(Namespace));
		Out.Add(static_cast<uint8>(Kind));
		Out.Add(IdentityKind);
		Out.Add(0);
		PutU16(Out, static_cast<uint16>(Qualifiers.Num()));
		PutU16(Out, static_cast<uint16>(LocaleBytes.Num()));
		Out.Append(LocaleBytes);
		Out.Append(IdentityBytes);
		for (const TArray<uint8>& Qualifier : Qualifiers) { Out.Append(Qualifier); }
		if (!MattekarRenditionCatalogPrivate::ValidateKey(Out, 0, OutError)) { return false; }
		return true;
	}

	bool NonDecreasing(const TArray<TArray<uint8>>& Rows)
	{
		for (int32 Index = 1; Index < Rows.Num(); ++Index)
		{
			if (MattekarRenditionCatalogPrivate::CompareBytes(Rows[Index - 1], Rows[Index]) > 0) { return false; }
		}
		return true;
	}

	bool ParseTrioAndLoose(
		const TSharedPtr<FJsonObject>& Root, bool bBase, const FString& EnvelopeName,
		const FString& CatalogName, TArray<FSlot>& OutContainers, TArray<FSlot>& OutLoose,
		FString& OutError)
	{
		const TArray<TSharedPtr<FJsonValue>>* Containers = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Loose = nullptr;
		// Base requires the 3-container trio. A Local set is either the trio (hybrid)
		// or zero containers (cookless, loose corpora only) -- no partial trio.
		if (!Root->TryGetArrayField(TEXT("containers"), Containers) ||
			(bBase ? Containers->Num() != 3
				   : (Containers->Num() != 0 && Containers->Num() != 3)) ||
			!Root->TryGetArrayField(TEXT("loose"), Loose) ||
			Containers->Num() + Loose->Num() > static_cast<int32>(MaxArtifacts))
		{
			OutError = TEXT("payload table containers/loose arrays are invalid or excessive");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Element : *Containers)
		{
			FSlot Slot;
			if (!ParseSlot(Element, Slot, OutError)) { return false; }
			OutContainers.Add(MoveTemp(Slot));
		}
		// Trio order/stem/chunk checks only apply when a trio is present; a cookless
		// Local set has zero containers and skips them.
		if (OutContainers.Num() == 3)
		{
			const TCHAR* Suffixes[3] = {TEXT(".pak"), TEXT(".utoc"), TEXT(".ucas")};
			FString SharedStem;
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const FString& Name = OutContainers[Index].Name;
				int32 Dot = INDEX_NONE;
				if (!Name.EndsWith(Suffixes[Index], ESearchCase::CaseSensitive) || !Name.FindLastChar('.', Dot))
				{
					OutError = TEXT("IoStore trio is not in pak/utoc/ucas order");
					return false;
				}
				const FString Stem = Name.Left(Dot);
				if (Index == 0) { SharedStem = Stem; }
				else if (!Stem.Equals(SharedStem, ESearchCase::CaseSensitive))
				{
					OutError = TEXT("IoStore trio does not share one stem");
					return false;
				}
			}
			int32 Slash = INDEX_NONE;
			const FString BaseName = SharedStem.FindLastChar('/', Slash)
				? SharedStem.RightChop(Slash + 1).ToLower() : SharedStem.ToLower();
			const bool bValidRoleStem = bBase
				? BaseName == TEXT("mattekar-windows")
				: (BaseName == TEXT("pakchunk1") || BaseName.StartsWith(TEXT("pakchunk1-")));
			if (!bValidRoleStem)
			{
				OutError = TEXT("IoStore trio has the wrong role-specific chunk");
				return false;
			}
		}

		TSet<FString> Reserved;
		if (bBase)
		{
			Reserved = {TEXT("rendition_pack.json"), TEXT("rendition_catalog.bin"), TEXT("rendition_manifest.json")};
		}
		else
		{
			Reserved = {TEXT("install.json"), TEXT("active.json"), TEXT("active.backup.json"),
				TEXT("rendition_pack.json"), TEXT("rendition_catalog.bin")};
		}
		TArray<TArray<uint8>> LooseNames;
		bool bHasAuthority = false;
		uint64 LooseTotal = 0;
		constexpr uint64 LooseByteCap = 16ull * 1024 * 1024 * 1024;
		for (const TSharedPtr<FJsonValue>& Element : *Loose)
		{
			FSlot Slot;
			if (!ParseSlot(Element, Slot, OutError)) { return false; }
			if (Slot.Bytes > LooseByteCap || LooseTotal > LooseByteCap - Slot.Bytes)
			{
				OutError = TEXT("loose artifact bytes exceed v1 bound");
				return false;
			}
			LooseTotal += Slot.Bytes;
			if (Reserved.Contains(FoldName(Slot.Name)))
			{
				OutError = TEXT("payload table reserves the sidecar name from payloads");
				return false;
			}
			if (Slot.Name.Equals(TEXT("rendition_authority.json"), ESearchCase::CaseSensitive)) { bHasAuthority = true; }
			TArray<uint8> NameBytes;
			AsciiBytesChecked(Slot.Name, NameBytes);
			LooseNames.Add(NameBytes);
			OutLoose.Add(MoveTemp(Slot));
		}
		for (int32 Index = 1; Index < LooseNames.Num(); ++Index)
		{
			if (MattekarRenditionCatalogPrivate::CompareBytes(LooseNames[Index - 1], LooseNames[Index]) >= 0)
			{
				OutError = TEXT("loose payloads are duplicate or not in canonical order");
				return false;
			}
		}
		if (bBase && !bHasAuthority)
		{
			OutError = TEXT("Base manifest loose table must include the authority policy sidecar");
			return false;
		}
		TSet<FString> Fold;
		bool bAlready = false;
		const FString ExtraNames[] = {EnvelopeName, CatalogName};
		for (const FString& Name : ExtraNames)
		{
			Fold.Add(FoldName(Name), &bAlready);
			if (bAlready) { OutError = TEXT("slot names collide under case folding"); return false; }
		}
		for (const FSlot& Slot : OutContainers)
		{
			Fold.Add(FoldName(Slot.Name), &bAlready);
			if (bAlready) { OutError = TEXT("slot names collide under case folding"); return false; }
		}
		for (const FSlot& Slot : OutLoose)
		{
			Fold.Add(FoldName(Slot.Name), &bAlready);
			if (bAlready) { OutError = TEXT("slot names collide under case folding"); return false; }
		}
		return true;
	}
}
