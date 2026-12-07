#include "MattekarSettingsApplyJournal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	TArray<uint8> AsciiBytes(const ANSICHAR* Text)
	{
		TArray<uint8> Result;
		const int32 Length = FCStringAnsi::Strlen(Text);
		Result.Append(reinterpret_cast<const uint8*>(Text), Length);
		return Result;
	}

	FString AsciiText(const TArray<uint8>& Bytes)
	{
		FString Result;
		Result.Reserve(Bytes.Num());
		for (const uint8 Byte : Bytes)
		{
			Result.AppendChar(static_cast<TCHAR>(Byte));
		}
		return Result;
	}

	FMattekarSettingsApplyRecord MakeGoldenRecord(FString& OutError)
	{
		const TArray<uint8> BaselineGame = AsciiBytes("[Game]\nBase=1\n");
		const TArray<uint8> BaselineMattekar = AsciiBytes("[Mattekar]\nBase=1\n");
		const TArray<uint8> CandidateGame = AsciiBytes("[Game]\nCandidate=2\n");
		const TArray<uint8> CandidateMattekar = AsciiBytes("[Mattekar]\nCandidate=2\n");
		FString BackupGamePath;
		FString BackupMattekarPath;
		FString CandidateGamePath;
		FString CandidateMattekarPath;
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			42, TEXT("backup"), BackupGamePath, BackupMattekarPath);
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			42, TEXT("candidate"), CandidateGamePath, CandidateMattekarPath);

		FMattekarSettingsApplyRecord Record;
		Record.TransactionId = 42;
		Record.SettingsCommitGeneration = 7;
		Record.Baseline = FMattekarSettingsApplyJournal::MakePairRef(
			FMattekarSettingsApplyJournal::GameUserName(),
			FMattekarSettingsApplyJournal::MattekarUserName(),
			&BaselineGame, &BaselineMattekar, OutError);
		if (OutError.IsEmpty())
		{
			Record.Backup = FMattekarSettingsApplyJournal::MakePairRef(
				BackupGamePath, BackupMattekarPath,
				&BaselineGame, &BaselineMattekar, OutError);
		}
		if (OutError.IsEmpty())
		{
			Record.Candidate = FMattekarSettingsApplyJournal::MakePairRef(
				CandidateGamePath, CandidateMattekarPath,
				&CandidateGame, &CandidateMattekar, OutError);
		}
		return Record;
	}

	TArray<uint8> ReplaceAscii(
		const TArray<uint8>& Source,
		const FString& Search,
		const FString& Replacement)
	{
		FString Text = AsciiText(Source);
		Text.ReplaceInline(*Search, *Replacement, ESearchCase::CaseSensitive);
		FTCHARToUTF8 Utf8(*Text);
		TArray<uint8> Result;
		Result.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyJournalGoldenTest,
	"Mattekar.Presentation.Settings.ApplyJournal.GoldenCodec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyJournalGoldenTest::RunTest(const FString&)
{
	FString Error;
	const FMattekarSettingsApplyRecord Record = MakeGoldenRecord(Error);
	TestTrue(TEXT("golden record construction succeeds"), Error.IsEmpty());

	TArray<uint8> Encoded;
	TestTrue(TEXT("golden record encodes"),
		FMattekarSettingsApplyJournal::EncodeRecord(Record, Encoded, Error));
	TestTrue(TEXT("golden encode error stays empty"), Error.IsEmpty());
	TestEqual(TEXT("Python/native golden byte count"), Encoded.Num(), 1654);
	TestEqual(TEXT("Python/native golden canonical SHA-256"),
		FMattekarSettingsApplyJournal::HashBytes(Encoded),
		FString(TEXT("6f54c65f1ef787fef549118d630fbcb8a4bf12446691fb58721dcdd5b9485952")));
	TestTrue(TEXT("Python body checksum is embedded"), AsciiText(Encoded).Contains(
		TEXT("\"checksum\": \"e9e75241aa5bac66edef613f9dc743914731c8856489776e8a8b668751b2b406\""),
		ESearchCase::CaseSensitive));

	FMattekarSettingsApplyRecord Parsed;
	TestTrue(TEXT("golden record parses"),
		FMattekarSettingsApplyJournal::ParseRecord(Encoded, Parsed, Error));
	TestEqual(TEXT("golden round trip preserves every field"), Parsed, Record);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyJournalUint64Test,
	"Mattekar.Presentation.Settings.ApplyJournal.Uint64RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyJournalUint64Test::RunTest(const FString&)
{
	FString Error;
	FMattekarSettingsApplyRecord Record = MakeGoldenRecord(Error);
	Record.TransactionId = MAX_uint64;
	Record.SettingsCommitGeneration = MAX_uint64;
	Record.Phase = EMattekarSettingsApplyPhase::Committed;
	Record.CommittedPair = EMattekarSettingsCommittedPair::Candidate;
	FString BackupGamePath;
	FString BackupMattekarPath;
	FString CandidateGamePath;
	FString CandidateMattekarPath;
	FMattekarSettingsApplyJournal::GetTransactionPairPaths(
		Record.TransactionId, TEXT("backup"), BackupGamePath, BackupMattekarPath);
	FMattekarSettingsApplyJournal::GetTransactionPairPaths(
		Record.TransactionId, TEXT("candidate"), CandidateGamePath, CandidateMattekarPath);
	const TArray<uint8> CandidateGame = AsciiBytes("[Game]\nCandidate=2\n");
	const TArray<uint8> CandidateMattekar = AsciiBytes("[Mattekar]\nCandidate=2\n");
	Record.Baseline = FMattekarSettingsApplyJournal::MakePairRef(
		FMattekarSettingsApplyJournal::GameUserName(),
		FMattekarSettingsApplyJournal::MattekarUserName(),
		nullptr, nullptr, Error);
	Record.Backup = FMattekarSettingsApplyJournal::MakePairRef(
		BackupGamePath, BackupMattekarPath, nullptr, nullptr, Error);
	Record.Candidate = FMattekarSettingsApplyJournal::MakePairRef(
		CandidateGamePath, CandidateMattekarPath,
		&CandidateGame, &CandidateMattekar, Error);

	TArray<uint8> Encoded;
	TestTrue(TEXT("maximum uint64 record encodes"),
		FMattekarSettingsApplyJournal::EncodeRecord(Record, Encoded, Error));
	TestEqual(TEXT("Python/native maximum/fresh golden byte count"),
		Encoded.Num(), 1697);
	TestEqual(TEXT("Python/native maximum/fresh canonical SHA-256"),
		FMattekarSettingsApplyJournal::HashBytes(Encoded),
		FString(TEXT("c2cd32b1449c2dca0b1676acd92961491feddd5d31449eca4d0c9abe0d5114cd")));
	TestTrue(TEXT("Python maximum/fresh body checksum is embedded"),
		AsciiText(Encoded).Contains(
			TEXT("\"checksum\": \"c30c8dd93f7c40b7ec5a193183233939b7adcd1f142770cc1d30b1e44e544aa5\""),
			ESearchCase::CaseSensitive));
	FMattekarSettingsApplyRecord Parsed;
	TestTrue(TEXT("maximum uint64 record parses without double truncation"),
		FMattekarSettingsApplyJournal::ParseRecord(Encoded, Parsed, Error));
	TestEqual(TEXT("maximum transaction id is exact"), Parsed.TransactionId, MAX_uint64);
	TestEqual(TEXT("maximum generation is exact"),
		Parsed.SettingsCommitGeneration, MAX_uint64);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyJournalRejectsMalformedTest,
	"Mattekar.Presentation.Settings.ApplyJournal.RejectsMalformed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyJournalRejectsMalformedTest::RunTest(const FString&)
{
	FString Error;
	FMattekarSettingsApplyRecord Record = MakeGoldenRecord(Error);
	TArray<uint8> Encoded;
	TestTrue(TEXT("malformed-test seed encodes"),
		FMattekarSettingsApplyJournal::EncodeRecord(Record, Encoded, Error));

	FMattekarSettingsApplyRecord Parsed;
	TArray<uint8> Malformed = ReplaceAscii(
		Encoded, TEXT("{\n  \"backup\":"),
		TEXT("{\n  \"unknown\": 1,\n  \"backup\":"));
	TestFalse(TEXT("unknown member is rejected"),
		FMattekarSettingsApplyJournal::ParseRecord(Malformed, Parsed, Error));
	Malformed = ReplaceAscii(
		Encoded, TEXT("{\n  \"backup\":"),
		TEXT("{\n  \"phase\": \"Prepared\",\n  \"backup\":"));
	TestFalse(TEXT("noncanonical duplicated member is rejected"),
		FMattekarSettingsApplyJournal::ParseRecord(Malformed, Parsed, Error));
	Malformed = ReplaceAscii(
		Encoded,
		TEXT("e9e75241aa5bac66edef613f9dc743914731c8856489776e8a8b668751b2b406"),
		TEXT("f9e75241aa5bac66edef613f9dc743914731c8856489776e8a8b668751b2b406"));
	TestFalse(TEXT("checksum mismatch is rejected"),
		FMattekarSettingsApplyJournal::ParseRecord(Malformed, Parsed, Error));

	FMattekarSettingsApplyRecord Traversal = Record;
	Traversal.Backup.GameUser.Path = TEXT("../GameUserSettings.ini");
	TestFalse(TEXT("traversal path is rejected before encode"),
		FMattekarSettingsApplyJournal::EncodeRecord(Traversal, Malformed, Error));
	FMattekarSettingsApplyRecord Unicode = Record;
	Unicode.Backup.GameUser.Path = FString(TEXT("unicode-")) + FString::Chr(0x2603) + TEXT(".ini");
	TestFalse(TEXT("non-ASCII path is rejected before encode"),
		FMattekarSettingsApplyJournal::EncodeRecord(Unicode, Malformed, Error));
	FMattekarSettingsApplyRecord PairMismatch = Record;
	PairMismatch.CommittedPair = EMattekarSettingsCommittedPair::Candidate;
	TestFalse(TEXT("incomplete phase cannot name a committed pair"),
		FMattekarSettingsApplyJournal::EncodeRecord(PairMismatch, Malformed, Error));
	FMattekarSettingsApplyRecord CaseVariant = Record;
	CaseVariant.Baseline.GameUser.Path = TEXT("gameusersettings.ini");
	TestFalse(TEXT("fixed paths are case-sensitive before encode"),
		FMattekarSettingsApplyJournal::EncodeRecord(CaseVariant, Malformed, Error));
	FMattekarSettingsApplyRecord UnknownPhase = Record;
	UnknownPhase.Phase = static_cast<EMattekarSettingsApplyPhase>(9);
	TestFalse(TEXT("unknown phase is rejected before encode"),
		FMattekarSettingsApplyJournal::EncodeRecord(UnknownPhase, Malformed, Error));
	TArray<uint8> OversizedFile;
	OversizedFile.Init(
		static_cast<uint8>('x'),
		static_cast<int32>(FMattekarSettingsApplyJournal::MaximumSettingsFileBytes + 1));
	Error.Reset();
	FMattekarSettingsApplyJournal::MakeFileRef(
		FMattekarSettingsApplyJournal::GameUserName(), &OversizedFile, Error);
	TestTrue(TEXT("oversized settings bytes fail before hashing"), !Error.IsEmpty());
	Error = TEXT("stale caller error");
	const TArray<uint8> SmallFile = AsciiBytes("ok");
	FMattekarSettingsApplyJournal::MakeFileRef(
		FMattekarSettingsApplyJournal::GameUserName(), &SmallFile, Error);
	TestTrue(TEXT("successful file-ref construction resets caller error"), Error.IsEmpty());

	FString DeepJson;
	for (int32 Index = 0; Index < 17; ++Index) { DeepJson += TEXT("["); }
	DeepJson += TEXT("0");
	for (int32 Index = 0; Index < 17; ++Index) { DeepJson += TEXT("]"); }
	DeepJson += TEXT("\n");
	FTCHARToUTF8 DeepUtf8(*DeepJson);
	Malformed.Reset();
	Malformed.Append(
		reinterpret_cast<const uint8*>(DeepUtf8.Get()), DeepUtf8.Length());
	TestFalse(TEXT("JSON nesting is bounded before parse"),
		FMattekarSettingsApplyJournal::ParseRecord(Malformed, Parsed, Error));
	TestTrue(TEXT("nesting rejection reports its bound"),
		Error.Contains(TEXT("nesting"), ESearchCase::CaseSensitive));
	Malformed = AsciiBytes("}[[[[[[[[[[[[[[[[[0]]]]]]]]]]]]]]]]]\n");
	TestFalse(TEXT("unmatched closer cannot buy back nesting depth"),
		FMattekarSettingsApplyJournal::ParseRecord(Malformed, Parsed, Error));
	TestTrue(TEXT("unbalanced nesting is reported before parse"),
		Error.Contains(TEXT("unbalanced"), ESearchCase::CaseSensitive));

	Malformed.Init(static_cast<uint8>(' '),
		static_cast<int32>(FMattekarSettingsApplyJournal::MaximumJournalBytes + 1));
	TestFalse(TEXT("oversized journal is rejected before parse"),
		FMattekarSettingsApplyJournal::ParseRecord(Malformed, Parsed, Error));
	return true;
}

#endif
