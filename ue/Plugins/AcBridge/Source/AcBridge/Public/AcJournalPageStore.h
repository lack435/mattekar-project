#pragma once

#include "CoreMinimal.h"
#include "AcJournalModel.h"

/**
 * What the page store could make of a character's journal when it loaded (FAcJournalPageStore::Load).
 * UAcJournalDomain tells the player; the store's detail (which file, what failed) goes to the log.
 */
enum class EAcJournalStoreState : uint8
{
	/** Loaded, or a new journal with no file yet: writable. */
	Ready,
	/** The journal file was missing or damaged, and its backup copy was loaded: writable. */
	Recovered,
	/** This session has no account scope to keep a journal under: one blank page, read-only. */
	ReadOnlyNoAccount,
	/** The journal file and its backup copy are both damaged: one blank page, read-only, files untouched. */
	ReadOnlyDamaged,
};

class ACBRIDGE_API FAcJournalPageStore
{
public:
	static constexpr int32 MaximumPages = 256;
	static constexpr int32 MaximumLabelBytes = 128;
	static constexpr int32 MaximumTitleBytes = 256;
	static constexpr int32 MaximumNotesBytes = 8192;
	static constexpr int64 MaximumDocumentBytes = 1024 * 1024;

	/**
	 * Load PlayerIid's pages (always at least one). OutDiagnostic is the developer's detail for the
	 * log (empty when there is nothing to say); GetState says what happened, for the player.
	 */
	bool Load(uint32 PlayerIid, TArray<FAcJournalPageValue>& OutPages,
		FString& OutDiagnostic);
	/** Save the pages; OutDiagnostic is the developer's detail (a failure, or a backup copy not written). */
	bool Save(const TArray<FAcJournalPageValue>& Pages, FString& OutDiagnostic) const;
	bool IsWritable() const { return bWritable; }
	EAcJournalStoreState GetState() const { return State; }
	const FString& GetPath() const { return JournalPath; }

	static bool LoadDocument(const FString& Path, uint32 PlayerIid,
		TArray<FAcJournalPageValue>& OutPages, FString& OutError);
	static bool SaveDocument(const FString& Path, uint32 PlayerIid,
		const TArray<FAcJournalPageValue>& Pages, FString& OutError);
	static bool ValidatePages(const TArray<FAcJournalPageValue>& Pages,
		FString& OutError);
	static bool MatchesSearch(const FAcJournalPageValue& Page, const FString& Search);
	static FString TruncateUtf8(const FString& Value, int32 MaximumBytes);
	static FString SanitizeSingleLine(const FString& Value, int32 MaximumBytes);
	static int64 RemainingTimerSeconds(const FAcJournalPageValue& Page, int64 NowUtc);
	static bool DeletePage(TArray<FAcJournalPageValue>& Pages, int32 PageNumber);

private:
	/** Automation tests give a domain a writable store in a scratch directory (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	FString JournalPath;
	uint32 LoadedPlayerIid = 0u;
	bool bWritable = false;
	EAcJournalStoreState State = EAcJournalStoreState::ReadOnlyNoAccount;
};
