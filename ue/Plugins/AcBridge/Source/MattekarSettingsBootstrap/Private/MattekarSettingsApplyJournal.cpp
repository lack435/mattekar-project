#include "MattekarSettingsApplyJournal.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr TCHAR Schema[] = TEXT("mattekar.settings-apply.v1");
	constexpr TCHAR Journal[] = TEXT("MattekarSettingsApplyV1.json");
	constexpr TCHAR WorkDirectory[] = TEXT("MattekarSettingsApplyV1");
	constexpr TCHAR GameUser[] = TEXT("GameUserSettings.ini");
	constexpr TCHAR MattekarUser[] = TEXT("MattekarUser.ini");
	constexpr TCHAR ZeroHash[] =
		TEXT("0000000000000000000000000000000000000000000000000000000000000000");

	bool Fail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}

	bool IsLowerHex64(const FString& Value)
	{
		if (Value.Len() != SHA256_DIGEST_LENGTH * 2)
		{
			return false;
		}
		for (const TCHAR Character : Value)
		{
			if (!((Character >= TEXT('0') && Character <= TEXT('9')) ||
				(Character >= TEXT('a') && Character <= TEXT('f'))))
			{
				return false;
			}
		}
		return true;
	}

	bool IsNormalizedRelativePath(const FString& Value)
	{
		FTCHARToUTF8 Utf8(*Value);
		if (Value.IsEmpty() || Utf8.Length() > 240 || Value.StartsWith(TEXT("/")) ||
			Value.Contains(TEXT("\\")) || Value.Contains(TEXT(":")))
		{
			return false;
		}
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			if (Value[Index] > 0x7f)
			{
				return false;
			}
		}
		TArray<FString> Parts;
		Value.ParseIntoArray(Parts, TEXT("/"), false);
		if (Parts.IsEmpty())
		{
			return false;
		}
		for (const FString& Part : Parts)
		{
			if (Part.IsEmpty() || Part == TEXT(".") || Part == TEXT(".."))
			{
				return false;
			}
		}
		return FString::Join(Parts, TEXT("/")) == Value;
	}

	bool EqualsExact(const FString& Left, const TCHAR* Right)
	{
		return Left.Equals(Right, ESearchCase::CaseSensitive);
	}

	bool IsKnownPhase(EMattekarSettingsApplyPhase Phase)
	{
		return Phase == EMattekarSettingsApplyPhase::Prepared ||
			Phase == EMattekarSettingsApplyPhase::FilesReplaced ||
			Phase == EMattekarSettingsApplyPhase::Committed;
	}

	bool IsKnownPair(EMattekarSettingsCommittedPair Pair)
	{
		return Pair == EMattekarSettingsCommittedPair::None ||
			Pair == EMattekarSettingsCommittedPair::Candidate ||
			Pair == EMattekarSettingsCommittedPair::Baseline;
	}

	const TCHAR* PhaseText(EMattekarSettingsApplyPhase Phase)
	{
		switch (Phase)
		{
		case EMattekarSettingsApplyPhase::Prepared: return TEXT("Prepared");
		case EMattekarSettingsApplyPhase::FilesReplaced: return TEXT("FilesReplaced");
		case EMattekarSettingsApplyPhase::Committed: return TEXT("Committed");
		}
		return TEXT("");
	}

	const TCHAR* PairText(EMattekarSettingsCommittedPair Pair)
	{
		switch (Pair)
		{
		case EMattekarSettingsCommittedPair::None: return TEXT("None");
		case EMattekarSettingsCommittedPair::Candidate: return TEXT("Candidate");
		case EMattekarSettingsCommittedPair::Baseline: return TEXT("Baseline");
		}
		return TEXT("");
	}

	bool ParsePhase(const FString& Value, EMattekarSettingsApplyPhase& Out)
	{
		if (EqualsExact(Value, TEXT("Prepared"))) { Out = EMattekarSettingsApplyPhase::Prepared; return true; }
		if (EqualsExact(Value, TEXT("FilesReplaced"))) { Out = EMattekarSettingsApplyPhase::FilesReplaced; return true; }
		if (EqualsExact(Value, TEXT("Committed"))) { Out = EMattekarSettingsApplyPhase::Committed; return true; }
		return false;
	}

	bool ParsePair(const FString& Value, EMattekarSettingsCommittedPair& Out)
	{
		if (EqualsExact(Value, TEXT("None"))) { Out = EMattekarSettingsCommittedPair::None; return true; }
		if (EqualsExact(Value, TEXT("Candidate"))) { Out = EMattekarSettingsCommittedPair::Candidate; return true; }
		if (EqualsExact(Value, TEXT("Baseline"))) { Out = EMattekarSettingsCommittedPair::Baseline; return true; }
		return false;
	}

	bool SameIdentity(
		const FMattekarSettingsFileRef& Left,
		const FMattekarSettingsFileRef& Right)
	{
		return Left.bExists == Right.bExists &&
			Left.ByteCount == Right.ByteCount && Left.Sha256 == Right.Sha256;
	}

	bool ValidateFileRef(const FMattekarSettingsFileRef& Ref, FString& OutError)
	{
		if (!IsNormalizedRelativePath(Ref.Path))
		{
			return Fail(OutError, TEXT("settings file path is not normalized bounded ASCII"));
		}
		if (Ref.ByteCount > FMattekarSettingsApplyJournal::MaximumSettingsFileBytes ||
			!IsLowerHex64(Ref.Sha256))
		{
			return Fail(OutError, TEXT("settings file identity is invalid"));
		}
		if (!Ref.bExists && (Ref.ByteCount != 0 || Ref.Sha256 != ZeroHash))
		{
			return Fail(OutError, TEXT("missing settings file identity is noncanonical"));
		}
		return true;
	}

	bool ValidateRecord(const FMattekarSettingsApplyRecord& Record, FString& OutError)
	{
		if (!IsKnownPhase(Record.Phase) || !IsKnownPair(Record.CommittedPair))
		{
			return Fail(OutError, TEXT("settings phase or committed pair is unknown"));
		}
		if (Record.TransactionId == 0 || Record.SettingsCommitGeneration == 0)
		{
			return Fail(OutError, TEXT("settings transaction ids and generations start at one"));
		}
		for (const FMattekarSettingsFileRef* Ref : {
			&Record.Baseline.GameUser, &Record.Baseline.MattekarUser,
			&Record.Backup.GameUser, &Record.Backup.MattekarUser,
			&Record.Candidate.GameUser, &Record.Candidate.MattekarUser})
		{
			if (!ValidateFileRef(*Ref, OutError))
			{
				return false;
			}
		}
		if (!EqualsExact(Record.Baseline.GameUser.Path, GameUser) ||
			!EqualsExact(Record.Baseline.MattekarUser.Path, MattekarUser))
		{
			return Fail(OutError, TEXT("baseline paths are not the fixed active pair"));
		}
		FString ExpectedGame;
		FString ExpectedMattekar;
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			Record.TransactionId, TEXT("backup"), ExpectedGame, ExpectedMattekar);
		if (!Record.Backup.GameUser.Path.Equals(ExpectedGame, ESearchCase::CaseSensitive) ||
			!Record.Backup.MattekarUser.Path.Equals(ExpectedMattekar, ESearchCase::CaseSensitive))
		{
			return Fail(OutError, TEXT("backup paths do not match the transaction id"));
		}
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			Record.TransactionId, TEXT("candidate"), ExpectedGame, ExpectedMattekar);
		if (!Record.Candidate.GameUser.Path.Equals(ExpectedGame, ESearchCase::CaseSensitive) ||
			!Record.Candidate.MattekarUser.Path.Equals(ExpectedMattekar, ESearchCase::CaseSensitive))
		{
			return Fail(OutError, TEXT("candidate paths do not match the transaction id"));
		}
		if (!SameIdentity(Record.Baseline.GameUser, Record.Backup.GameUser) ||
			!SameIdentity(Record.Baseline.MattekarUser, Record.Backup.MattekarUser))
		{
			return Fail(OutError, TEXT("baseline and backup identities disagree"));
		}
		if ((Record.Phase == EMattekarSettingsApplyPhase::Committed) !=
			(Record.CommittedPair != EMattekarSettingsCommittedPair::None))
		{
			return Fail(OutError, TEXT("settings phase and committed pair disagree"));
		}
		return true;
	}

	FString JsonAsciiString(const FString& Value)
	{
		FString Out(TEXT("\""));
		for (const TCHAR Character : Value)
		{
			switch (Character)
			{
			case TEXT('"'): Out += TEXT("\\\""); break;
			case TEXT('\\'): Out += TEXT("\\\\"); break;
			case TEXT('\b'): Out += TEXT("\\b"); break;
			case TEXT('\f'): Out += TEXT("\\f"); break;
			case TEXT('\n'): Out += TEXT("\\n"); break;
			case TEXT('\r'): Out += TEXT("\\r"); break;
			case TEXT('\t'): Out += TEXT("\\t"); break;
			default:
				if (Character < 0x20)
				{
					Out += FString::Printf(TEXT("\\u%04x"), static_cast<uint32>(Character));
				}
				else
				{
					Out.AppendChar(Character);
				}
				break;
			}
		}
		Out += TEXT("\"");
		return Out;
	}

	void AppendFileRef(FString& Out, const FMattekarSettingsFileRef& Ref, int32 Indent)
	{
		const FString Pad = FString::ChrN(Indent, TEXT(' '));
		const FString Child = FString::ChrN(Indent + 2, TEXT(' '));
		Out += TEXT("{\n");
		Out += FString::Printf(TEXT("%s\"bytes\": %llu,\n"), *Child, Ref.ByteCount);
		Out += FString::Printf(TEXT("%s\"exists\": %s,\n"), *Child,
			Ref.bExists ? TEXT("true") : TEXT("false"));
		Out += FString::Printf(TEXT("%s\"path\": %s,\n"),
			*Child, *JsonAsciiString(Ref.Path));
		Out += FString::Printf(TEXT("%s\"sha256\": \"%s\"\n"), *Child, *Ref.Sha256);
		Out += Pad + TEXT("}");
	}

	void AppendPairRef(FString& Out, const FMattekarSettingsPairRef& Pair, int32 Indent)
	{
		const FString Pad = FString::ChrN(Indent, TEXT(' '));
		const FString Child = FString::ChrN(Indent + 2, TEXT(' '));
		Out += TEXT("{\n");
		Out += Child + TEXT("\"game_user\": ");
		AppendFileRef(Out, Pair.GameUser, Indent + 2);
		Out += TEXT(",\n");
		Out += Child + TEXT("\"mattekar_user\": ");
		AppendFileRef(Out, Pair.MattekarUser, Indent + 2);
		Out += TEXT("\n") + Pad + TEXT("}");
	}

	FString SerializeRecordText(
		const FMattekarSettingsApplyRecord& Record,
		const FString* Checksum)
	{
		FString Out(TEXT("{\n  \"backup\": "));
		AppendPairRef(Out, Record.Backup, 2);
		Out += TEXT(",\n  \"baseline\": ");
		AppendPairRef(Out, Record.Baseline, 2);
		Out += TEXT(",\n  \"candidate\": ");
		AppendPairRef(Out, Record.Candidate, 2);
		if (Checksum != nullptr)
		{
			Out += FString::Printf(TEXT(",\n  \"checksum\": \"%s\""), **Checksum);
		}
		Out += FString::Printf(TEXT(",\n  \"committed_pair\": \"%s\""),
			PairText(Record.CommittedPair));
		Out += FString::Printf(TEXT(",\n  \"phase\": \"%s\""), PhaseText(Record.Phase));
		Out += FString::Printf(TEXT(",\n  \"schema\": \"%s\""), Schema);
		Out += FString::Printf(TEXT(",\n  \"settings_commit_generation\": %llu"),
			Record.SettingsCommitGeneration);
		Out += FString::Printf(TEXT(",\n  \"transaction_id\": %llu"), Record.TransactionId);
		Out += FString::Printf(TEXT(",\n  \"version\": %llu\n}\n"),
			FMattekarSettingsApplyJournal::SchemaVersion);
		return Out;
	}

	void TextToBytes(const FString& Text, TArray<uint8>& OutBytes)
	{
		FTCHARToUTF8 Utf8(*Text);
		OutBytes.SetNumUninitialized(Utf8.Length());
		if (Utf8.Length() > 0)
		{
			FMemory::Memcpy(OutBytes.GetData(), Utf8.Get(), Utf8.Length());
		}
	}

	bool HasExactMembers(
		const TSharedPtr<FJsonObject>& Object,
		std::initializer_list<const TCHAR*> Names)
	{
		if (!Object.IsValid() || Object->Values.Num() != static_cast<int32>(Names.size()))
		{
			return false;
		}
		// FString-keyed TMap lookup folds case. Match each actual key against the
		// expected set explicitly because the Python reference is case-sensitive.
		for (auto It = Object->Values.CreateConstIterator(); It; ++It)
		{
			const FStringView Key(It.Key());
			bool bMatched = false;
			for (const TCHAR* Name : Names)
			{
				if (Key.Equals(FStringView(Name), ESearchCase::CaseSensitive))
				{
					bMatched = true;
					break;
				}
			}
			if (!bMatched) { return false; }
		}
		return true;
	}

	bool ValidateJsonPreparseBounds(const TArray<uint8>& Bytes, FString& OutError)
	{
		constexpr int32 MaximumDepth = 16;
		constexpr int32 MaximumRawStringBytes = 4096;
		int32 Depth = 0;
		int32 StringBytes = 0;
		bool bInString = false;
		bool bEscaped = false;
		for (const uint8 Byte : Bytes)
		{
			if (bInString)
			{
				if (++StringBytes > MaximumRawStringBytes)
				{
					return Fail(OutError, TEXT("JSON string exceeds the v1 bound"));
				}
				if (bEscaped) { bEscaped = false; continue; }
				if (Byte == '\\') { bEscaped = true; continue; }
				if (Byte == '"') { bInString = false; StringBytes = 0; }
				continue;
			}
			if (Byte == '"') { bInString = true; StringBytes = 0; continue; }
			if (Byte == '{' || Byte == '[')
			{
				if (++Depth > MaximumDepth)
				{
					return Fail(OutError, TEXT("JSON nesting exceeds the v1 bound"));
				}
			}
			else if (Byte == '}' || Byte == ']')
			{
				if (Depth <= 0)
				{
					return Fail(OutError, TEXT("JSON nesting is unbalanced"));
				}
				--Depth;
			}
		}
		return true;
	}

	bool ReadFileRef(
		const TSharedPtr<FJsonObject>& Object,
		FMattekarSettingsFileRef& Out,
		FString& OutError)
	{
		if (!HasExactMembers(Object, {TEXT("bytes"), TEXT("exists"), TEXT("path"), TEXT("sha256")}))
		{
			return Fail(OutError, TEXT("settings file identity members differ"));
		}
		double ByteCount = 0.0;
		if (!Object->TryGetNumberField(TEXT("bytes"), ByteCount) ||
			ByteCount < 0.0 || ByteCount > static_cast<double>(
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes) ||
			FMath::FloorToDouble(ByteCount) != ByteCount ||
			!Object->TryGetBoolField(TEXT("exists"), Out.bExists) ||
			!Object->TryGetStringField(TEXT("path"), Out.Path) ||
			!Object->TryGetStringField(TEXT("sha256"), Out.Sha256))
		{
			return Fail(OutError, TEXT("settings file identity has invalid values"));
		}
		Out.ByteCount = static_cast<uint64>(ByteCount);
		return ValidateFileRef(Out, OutError);
	}

	bool ReadPairRef(
		const TSharedPtr<FJsonObject>& Object,
		FMattekarSettingsPairRef& Out,
		FString& OutError)
	{
		if (!HasExactMembers(Object, {TEXT("game_user"), TEXT("mattekar_user")}))
		{
			return Fail(OutError, TEXT("settings pair members differ"));
		}
		const TSharedPtr<FJsonObject>* GameObject = nullptr;
		const TSharedPtr<FJsonObject>* MattekarObject = nullptr;
		return Object->TryGetObjectField(TEXT("game_user"), GameObject) &&
			Object->TryGetObjectField(TEXT("mattekar_user"), MattekarObject) &&
			ReadFileRef(*GameObject, Out.GameUser, OutError) &&
			ReadFileRef(*MattekarObject, Out.MattekarUser, OutError);
	}

	bool ExtractCanonicalUint64(
		const FString& Text,
		const TCHAR* Field,
		uint64& Out,
		FString& OutError)
	{
		const FString Needle = FString::Printf(TEXT("\"%s\": "), Field);
		const int32 Start = Text.Find(Needle, ESearchCase::CaseSensitive);
		if (Start == INDEX_NONE || Text.Find(
			Needle, ESearchCase::CaseSensitive, ESearchDir::FromStart,
			Start + Needle.Len()) != INDEX_NONE)
		{
			return Fail(OutError, FString::Printf(TEXT("%s must occur exactly once"), Field));
		}
		const int32 ValueStart = Start + Needle.Len();
		int32 ValueEnd = ValueStart;
		while (ValueEnd < Text.Len() && Text[ValueEnd] >= TEXT('0') &&
			Text[ValueEnd] <= TEXT('9'))
		{
			++ValueEnd;
		}
		const FString Lexeme = Text.Mid(ValueStart, ValueEnd - ValueStart);
		if (Lexeme.IsEmpty() || (Lexeme.Len() > 1 && Lexeme[0] == TEXT('0')) ||
			!LexTryParseString(Out, *Lexeme))
		{
			return Fail(OutError, FString::Printf(TEXT("%s is not canonical uint64"), Field));
		}
		return true;
	}
}

FString FMattekarSettingsApplyJournal::SchemaName() { return Schema; }
FString FMattekarSettingsApplyJournal::JournalName() { return Journal; }
FString FMattekarSettingsApplyJournal::WorkDirectoryName() { return WorkDirectory; }
FString FMattekarSettingsApplyJournal::GameUserName() { return GameUser; }
FString FMattekarSettingsApplyJournal::MattekarUserName() { return MattekarUser; }
FString FMattekarSettingsApplyJournal::ZeroSha256() { return ZeroHash; }

FString FMattekarSettingsApplyJournal::HashBytes(const TArray<uint8>& Bytes)
{
	uint8 Digest[SHA256_DIGEST_LENGTH]{};
	static constexpr uint8 EmptyInput = 0;
	const uint8* Data = Bytes.IsEmpty() ? &EmptyInput : Bytes.GetData();
	SHA256(Data, static_cast<size_t>(Bytes.Num()), Digest);
	FString Result;
	Result.Reserve(SHA256_DIGEST_LENGTH * 2);
	for (const uint8 Byte : Digest)
	{
		Result += FString::Printf(TEXT("%02x"), Byte);
	}
	return Result;
}

FMattekarSettingsFileRef FMattekarSettingsApplyJournal::MakeFileRef(
	const FString& RelativePath,
	const TArray<uint8>* Bytes,
	FString& OutError)
{
	OutError.Reset();
	FMattekarSettingsFileRef Result;
	Result.Path = RelativePath;
	if (Bytes != nullptr)
	{
		if (static_cast<uint64>(Bytes->Num()) > MaximumSettingsFileBytes)
		{
			Fail(OutError, TEXT("settings file bytes exceed the v1 bound"));
			return Result;
		}
		Result.bExists = true;
		Result.ByteCount = static_cast<uint64>(Bytes->Num());
		Result.Sha256 = HashBytes(*Bytes);
	}
	else
	{
		Result.Sha256 = ZeroHash;
	}
	ValidateFileRef(Result, OutError);
	return Result;
}

FMattekarSettingsPairRef FMattekarSettingsApplyJournal::MakePairRef(
	const FString& GamePath,
	const FString& MattekarPath,
	const TArray<uint8>* GameBytes,
	const TArray<uint8>* MattekarBytes,
	FString& OutError)
{
	OutError.Reset();
	FMattekarSettingsPairRef Result;
	Result.GameUser = MakeFileRef(GamePath, GameBytes, OutError);
	if (OutError.IsEmpty())
	{
		Result.MattekarUser = MakeFileRef(MattekarPath, MattekarBytes, OutError);
	}
	return Result;
}

void FMattekarSettingsApplyJournal::GetTransactionPairPaths(
	uint64 TransactionId,
	const TCHAR* Kind,
	FString& OutGamePath,
	FString& OutMattekarPath)
{
	const FString Prefix = FString::Printf(
		TEXT("%s/%020llu"), WorkDirectory, TransactionId);
	OutGamePath = FString::Printf(TEXT("%s/%s.%s"), *Prefix, GameUser, Kind);
	OutMattekarPath = FString::Printf(TEXT("%s/%s.%s"), *Prefix, MattekarUser, Kind);
}

bool FMattekarSettingsApplyJournal::EncodeRecord(
	const FMattekarSettingsApplyRecord& Record,
	TArray<uint8>& OutBytes,
	FString& OutError)
{
	OutBytes.Reset();
	OutError.Reset();
	if (!ValidateRecord(Record, OutError))
	{
		return false;
	}
	TArray<uint8> BodyBytes;
	TextToBytes(SerializeRecordText(Record, nullptr), BodyBytes);
	const FString Checksum = HashBytes(BodyBytes);
	TextToBytes(SerializeRecordText(Record, &Checksum), OutBytes);
	if (static_cast<uint64>(OutBytes.Num()) > MaximumJournalBytes)
	{
		return Fail(OutError, TEXT("settings apply record exceeds the v1 bound"));
	}
	return true;
}

bool FMattekarSettingsApplyJournal::ParseRecord(
	const TArray<uint8>& Bytes,
	FMattekarSettingsApplyRecord& OutRecord,
	FString& OutError)
{
	OutRecord = {};
	OutError.Reset();
	if (Bytes.IsEmpty() || static_cast<uint64>(Bytes.Num()) > MaximumJournalBytes)
	{
		return Fail(OutError, TEXT("settings apply record exceeds the v1 bound"));
	}
	FString Text;
	Text.Reserve(Bytes.Num());
	for (const uint8 Byte : Bytes)
	{
		if (Byte > 0x7f || Byte == '\r' || Byte == 0)
		{
			return Fail(OutError, TEXT("settings apply record is not canonical ASCII"));
		}
		Text.AppendChar(static_cast<TCHAR>(Byte));
	}
	if (!Text.EndsWith(TEXT("\n"), ESearchCase::CaseSensitive))
	{
		return Fail(OutError, TEXT("settings apply record lacks its canonical LF"));
	}
	if (!ValidateJsonPreparseBounds(Bytes, OutError))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) ||
		!HasExactMembers(Root, {
			TEXT("backup"), TEXT("baseline"), TEXT("candidate"), TEXT("checksum"),
			TEXT("committed_pair"), TEXT("phase"), TEXT("schema"),
			TEXT("settings_commit_generation"), TEXT("transaction_id"), TEXT("version")}))
	{
		return Fail(OutError, TEXT("settings apply record members differ"));
	}
	FString SchemaValue;
	FString PhaseValue;
	FString PairValue;
	FString Checksum;
	const TSharedPtr<FJsonValue>* VersionValue = Root->Values.Find(TEXT("version"));
	const TSharedPtr<FJsonValue>* GenerationValue =
		Root->Values.Find(TEXT("settings_commit_generation"));
	const TSharedPtr<FJsonValue>* TransactionValue = Root->Values.Find(TEXT("transaction_id"));
	if (!Root->TryGetStringField(TEXT("schema"), SchemaValue) ||
		!SchemaValue.Equals(Schema, ESearchCase::CaseSensitive) ||
		!Root->TryGetStringField(TEXT("phase"), PhaseValue) ||
		!Root->TryGetStringField(TEXT("committed_pair"), PairValue) ||
		!Root->TryGetStringField(TEXT("checksum"), Checksum) || !IsLowerHex64(Checksum) ||
		VersionValue == nullptr || (*VersionValue)->Type != EJson::Number ||
		(*VersionValue)->AsNumber() != static_cast<double>(SchemaVersion) ||
		GenerationValue == nullptr || (*GenerationValue)->Type != EJson::Number ||
		TransactionValue == nullptr || (*TransactionValue)->Type != EJson::Number ||
		!ParsePhase(PhaseValue, OutRecord.Phase) ||
		!ParsePair(PairValue, OutRecord.CommittedPair) ||
		!ExtractCanonicalUint64(Text, TEXT("settings_commit_generation"),
			OutRecord.SettingsCommitGeneration, OutError) ||
		!ExtractCanonicalUint64(Text, TEXT("transaction_id"),
			OutRecord.TransactionId, OutError))
	{
		return OutError.IsEmpty()
			? Fail(OutError, TEXT("settings apply record has invalid scalar values")) : false;
	}
	const TSharedPtr<FJsonObject>* Baseline = nullptr;
	const TSharedPtr<FJsonObject>* Backup = nullptr;
	const TSharedPtr<FJsonObject>* Candidate = nullptr;
	if (!Root->TryGetObjectField(TEXT("baseline"), Baseline) ||
		!Root->TryGetObjectField(TEXT("backup"), Backup) ||
		!Root->TryGetObjectField(TEXT("candidate"), Candidate) ||
		!ReadPairRef(*Baseline, OutRecord.Baseline, OutError) ||
		!ReadPairRef(*Backup, OutRecord.Backup, OutError) ||
		!ReadPairRef(*Candidate, OutRecord.Candidate, OutError) ||
		!ValidateRecord(OutRecord, OutError))
	{
		return OutError.IsEmpty()
			? Fail(OutError, TEXT("settings apply record has invalid pair values")) : false;
	}
	TArray<uint8> BodyBytes;
	TextToBytes(SerializeRecordText(OutRecord, nullptr), BodyBytes);
	if (Checksum != HashBytes(BodyBytes))
	{
		return Fail(OutError, TEXT("settings apply checksum mismatch"));
	}
	TArray<uint8> Canonical;
	if (!EncodeRecord(OutRecord, Canonical, OutError) || Canonical != Bytes)
	{
		return OutError.IsEmpty()
			? Fail(OutError, TEXT("settings apply record is not canonical")) : false;
	}
	return true;
}
