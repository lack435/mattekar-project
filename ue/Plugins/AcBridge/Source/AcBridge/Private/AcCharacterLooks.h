#pragma once

#include "AcBackgroundSave.h"
#include "AcNativeCharacterLook.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Misc/DateTime.h"

/** Where a character was: its cell and the place's name as the client knew it then. */
struct FAcCharacterPlace
{
	/** The full cell id (0: unknown) and the position in its landblock, in AC's metres. */
	uint32 CellId = 0;
	FVector Local = FVector::ZeroVector;
	/** Underground or otherwise closed off from the landscape, where no map coordinates apply. */
	bool bDungeon = false;
	/** The dungeon's or the town's name; empty in the wilderness and in a dungeon the name table lacks. */
	FString Name;
};

/**
 * What character select needs to draw and describe a character it cannot ask the server about (#9476, ADR 0020): how
 * they looked when they were last in world on this PC. Display only: the server's roster alone says which characters
 * exist. Ids only, resolved through the player's DATs when drawn; no account name and no art.
 *
 * No DAT version is kept. The records are per server, and a server's ids are its own DATs' ids: after a DAT patch the
 * same ids draw the patched art, as the game does when the character enters. Ids the DATs no longer have draw nothing.
 */
struct FAcCharacterLook
{
	/** As the roster gives it. Another name (IsSameName) on the same id is another character. */
	FString Name;
	FAcNativeCharacterLook Look;
	FAcCharacterPlace Place;
	FDateTime LastPlayedUtc = FDateTime(0);
};

namespace AcCharacterLooks
{
	/** The file format's version. A file of any other version reads as no record. */
	constexpr int32 Version = 1;
	constexpr int64 MaximumFileBytes = 128 * 1024;
	/** LastPlayedUtc of a character made here and not yet played (Unix time 0, which the file can hold). */
	inline const FDateTime NeverPlayed = FDateTime(1970, 1, 1);

	FString Encode(const FAcCharacterLook& Look);
	/** False, with Out reset, for text that is damaged, of another version, or another character's. */
	bool Decode(const FString& Text, uint32 CharacterId, FAcCharacterLook& Out);
	/** The items of a record's "held" list on their own, however many. False, with Out empty, for damaged text. */
	bool DecodeHeld(const FString& Text, TArray<FAcNativeHeldLook>& Out);

	/** Saved/Mattekar/Accounts/<scope>/CharacterLooks: AccountScope covers the server and the account. */
	FString Directory(const FString& AccountScope);
	FString FilePath(const FString& Directory, uint32 CharacterId);
	/** Every readable record in Directory, by character id. */
	TMap<uint32, FAcCharacterLook> LoadAll(const FString& Directory);
	/** The one of Looks played last, or null when none has been in the world yet. */
	const FAcCharacterLook* FindLastPlayed(const TMap<uint32, FAcCharacterLook>& Looks);
	/** Deletes the records in Directory of characters not in Roster, so a reused id starts with none. */
	void DeleteOthers(const FString& Directory, const TArray<uint32>& Roster);
	/** Writes Look to its file in Directory, whole or not at all. */
	FAcBackgroundSave::FResult Write(const FString& Directory, const FAcCharacterLook& Look);

	/** A server puts a "+" before an administrator's name after the character is made, so one says nothing of who it is. */
	bool IsSameName(const FString& Left, const FString& Right);

	/** Something is in the left hand, as a bow is. */
	bool IsLeftHanded(const TArray<FAcNativeHeldLook>& Held);

	/** The place in words: its name, or its map coordinates; empty when unknown, as a dungeon with no known name is. */
	FText DescribePlace(const FAcCharacterPlace& Place);
	/** When they were last played, as a player says it at NowUtc: "Just now", "3 hr", "Yesterday", then a date. */
	FText DescribeLastPlayed(const FDateTime& LastPlayedUtc, const FDateTime& NowUtc);
}

/**
 * When the character in world is recorded: once their look has stood still for SettleSeconds (the login's gear arrives
 * over several messages, and a change of gear is several more), every RefreshSeconds after that for the place and the
 * time, and as they leave. The file is written on a worker.
 */
class FAcCharacterLookRecorder
{
public:
	static constexpr double SettleSeconds = 5.0;
	static constexpr double RefreshSeconds = 300.0;

	/** A character entered the world; their records go in Directory. */
	void Begin(const FString& Directory);
	bool IsRecording() const { return !Directory.IsEmpty(); }
	/** The character as they are at Now. True when a write of it started. */
	bool Observe(FAcCharacterLook&& Look, double Now);
	/**
	 * The character left: writes them as last observed, unless their look never settled (the gear may not all have
	 * arrived, and an older record is better than half of one). True when the record is to be written.
	 */
	bool End();
	/** Writes a record that is not the character in world's: one just created. */
	void Save(const FString& InDirectory, const FAcCharacterLook& Look);
	/** Starts a write that had to wait for the last one, and reports one that failed. */
	void Pump();
	/** True when neither a worker write nor a queued write is pending. */
	bool IsIdle() const { return !BackgroundSave.IsPending() && QueuedDirectory.IsEmpty(); }
	/** Waits until everything is written (the game is closing). */
	void Finish();

	/** The character as last observed. */
	const FAcCharacterLook& GetCurrent() const { return Current; }

private:
	void Queue();

	FAcBackgroundSave BackgroundSave;
	FString Directory;
	FAcCharacterLook Current;
	bool bObserved = false;
	bool bSettled = false;
	bool bEverSettled = false;
	double ChangedSeconds = 0.0;
	double SavedSeconds = 0.0;
	/** What to write next, and where: at most one waits, the newest. */
	FAcCharacterLook Queued;
	FString QueuedDirectory;
};
