#pragma once

#include "CoreMinimal.h"

enum class EMattekarSettingsApplyPhase : uint8
{
	Prepared,
	FilesReplaced,
	Committed
};

enum class EMattekarSettingsCommittedPair : uint8
{
	None,
	Candidate,
	Baseline
};

struct FMattekarSettingsFileRef
{
	FString Path;
	bool bExists = false;
	uint64 ByteCount = 0;
	FString Sha256;

	bool operator==(const FMattekarSettingsFileRef& Other) const = default;
};

struct FMattekarSettingsPairRef
{
	FMattekarSettingsFileRef GameUser;
	FMattekarSettingsFileRef MattekarUser;

	bool operator==(const FMattekarSettingsPairRef& Other) const = default;
};

struct FMattekarSettingsApplyRecord
{
	uint64 TransactionId = 0;
	uint64 SettingsCommitGeneration = 0;
	EMattekarSettingsApplyPhase Phase = EMattekarSettingsApplyPhase::Prepared;
	EMattekarSettingsCommittedPair CommittedPair = EMattekarSettingsCommittedPair::None;
	FMattekarSettingsPairRef Baseline;
	FMattekarSettingsPairRef Backup;
	FMattekarSettingsPairRef Candidate;

	bool operator==(const FMattekarSettingsApplyRecord& Other) const = default;
};

/** Strict canonical codec shared by the native P1D journal and its automation. */
class MATTEKARSETTINGSBOOTSTRAP_API FMattekarSettingsApplyJournal final
{
public:
	static constexpr uint64 MaximumSettingsFileBytes = 1024ull * 1024ull;
	static constexpr uint64 MaximumJournalBytes = 1024ull * 1024ull;
	static constexpr uint64 SchemaVersion = 1;

	static FString SchemaName();
	static FString JournalName();
	static FString WorkDirectoryName();
	static FString GameUserName();
	static FString MattekarUserName();
	static FString ZeroSha256();

	static FMattekarSettingsFileRef MakeFileRef(
		const FString& RelativePath, const TArray<uint8>* Bytes, FString& OutError);
	static FMattekarSettingsPairRef MakePairRef(
		const FString& GamePath,
		const FString& MattekarPath,
		const TArray<uint8>* GameBytes,
		const TArray<uint8>* MattekarBytes,
		FString& OutError);
	static void GetTransactionPairPaths(
		uint64 TransactionId,
		const TCHAR* Kind,
		FString& OutGamePath,
		FString& OutMattekarPath);

	static bool EncodeRecord(
		const FMattekarSettingsApplyRecord& Record,
		TArray<uint8>& OutBytes,
		FString& OutError);
	static bool ParseRecord(
		const TArray<uint8>& Bytes,
		FMattekarSettingsApplyRecord& OutRecord,
		FString& OutError);
	static FString HashBytes(const TArray<uint8>& Bytes);
};
