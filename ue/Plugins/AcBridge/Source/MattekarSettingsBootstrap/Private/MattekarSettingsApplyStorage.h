#pragma once

#include "CoreMinimal.h"
#include "MattekarSettingsApplyJournal.h"

/**
 * ADR 0028 P1D durable-storage layer for the settings apply transaction: the Windows atomic
 * read/write primitives and the on-disk pair/journal I/O that the transaction and its recovery
 * build on. Split out of MattekarSettingsApplyTransaction.cpp so the transaction algorithm reads
 * without the Win32 durability mechanics inline. Windows-only, like its caller.
 */
namespace MattekarSettingsApplyStorage
{
	using FOptionalBytes = TOptional<TArray<uint8>>;

	struct FPairBytes
	{
		FOptionalBytes GameUser;
		FOptionalBytes MattekarUser;
	};

	bool TransactionFail(FString& OutError, const FString& Message);

	FString NormalizeRoot(const FString& RootDirectory);
	FString RootPath(const FString& Root, const FString& Relative);
	FString JournalPath(const FString& Root);
	bool PathExists(const FString& Path);
	bool EnsureDirectory(
		const FString& Directory,
		FString& OutError,
		bool* bOutStructuralConflict = nullptr);

	bool ReadOptionalFile(
		const FString& Path,
		uint64 MaximumBytes,
		FOptionalBytes& OutBytes,
		FString& OutError,
		bool* bOutCorrupt = nullptr);
	bool AtomicWrite(
		const FString& Path,
		const TArray<uint8>& Bytes,
		FString& OutError,
		bool* bOutStructuralConflict = nullptr);
	bool DeleteOptional(const FString& Path, FString& OutError);
	bool MoveNoReplace(const FString& Source, const FString& Destination, FString& OutError);
	bool RestoreQuarantine(
		const FString& Root,
		const FString& Suffix,
		bool bGameUser,
		bool bMattekarUser,
		bool bJournal,
		FString& OutError);

	bool ReadActivePair(
		const FString& Root,
		FPairBytes& Out,
		FString& OutError,
		bool* bOutCorrupt = nullptr);
	bool ReadRetainedPair(
		const FString& Root,
		uint64 TransactionId,
		const TCHAR* Kind,
		FPairBytes& Out,
		FString& OutError);
	bool ReadRecord(
		const FString& Root,
		FMattekarSettingsApplyRecord& OutRecord,
		bool& bOutExists,
		FString& OutError,
		bool* bOutCorrupt = nullptr);
	bool PublishRecord(
		const FString& Root,
		const FMattekarSettingsApplyRecord& Record,
		FString& OutError);
}
