#pragma once

#include "MattekarSettingsApplyStorage.h"
#include "MattekarSettingsApplyTransaction.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

/**
 * ADR 0028 P1D transaction steps shared by the commit unit (MattekarSettingsApplyTransaction.cpp,
 * which defines them) and the startup-recovery unit (MattekarSettingsApplyRecovery.cpp, which
 * repairs through the same locked commit). Windows-only, like their callers.
 */
namespace MattekarSettingsApplyStorage
{
	class FWriterLock final
	{
	public:
		FWriterLock() = default;
		FWriterLock(const FWriterLock&) = delete;
		FWriterLock& operator=(const FWriterLock&) = delete;

		~FWriterLock();

		bool Acquire(
			const FString& Root,
			bool& bOutContended,
			bool& bOutStructuralConflict,
			FString& OutError);

	private:
#if PLATFORM_WINDOWS
		HANDLE Handle = INVALID_HANDLE_VALUE;
#endif
	};

	bool ValidateCandidatePair(
		const TArray<uint8>& GameUserBytes,
		const TArray<uint8>& MattekarUserBytes,
		FString& OutError);

	bool CrashAt(
		EMattekarSettingsApplyFailpoint Actual,
		EMattekarSettingsApplyFailpoint Expected,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError);

	enum class EMatchResult : uint8 { Match, Mismatch, Unavailable };

	EMatchResult PairMatches(const FString& Root, const FMattekarSettingsPairRef& Pair);
	EMatchResult ActiveMatches(const FString& Root, const FMattekarSettingsPairRef& Pair);

	bool Materialize(
		const FString& Root,
		const FMattekarSettingsFileRef& Ref,
		const FOptionalBytes& Bytes,
		FString& OutError,
		EMattekarSettingsApplyFailure* OutFailure = nullptr);

	void FindTransactionDirectories(const FString& Root, TMap<uint64, FString>& Out);
	void CleanupOldTransactions(const FString& Root, uint64 KeepTransactionId);

	bool CommitLocked(
		const FString& Root,
		const TArray<uint8>& GameUserBytes,
		const TArray<uint8>& MattekarUserBytes,
		uint64 Generation,
		uint64 MinimumTransactionId,
		EMattekarSettingsApplyFailpoint Failpoint,
		FMattekarSettingsApplyRecord& OutRecord,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError);
}
