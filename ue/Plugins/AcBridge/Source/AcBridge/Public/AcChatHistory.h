#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

/**
 * The chat entry's command history (review C9-5): the lines the player sent, as typed, newest last,
 * the newest lines kept within its limit. While the entry has the keyboard, Up recalls the previous line (newest
 * first) and Down the next; Down past the newest restores the draft the entry held before recalling.
 *
 * Saved per account as <Root>/Accounts/<token>/chat-history.json, next to the layout profiles and never
 * in them: {"schema":1,"lines":["oldest", ..., "newest"]}, written atomically. Plain C++: the chat
 * domain owns one and decides when a write is allowed.
 */
class ACBRIDGE_API FAcChatHistory
{
public:
	static constexpr int32 MaxLines = 50;
	static constexpr int32 Schema = 1;
	/** A file past this is refused unread. */
	static constexpr int64 MaxFileBytes = 1024 * 1024;
	static constexpr const TCHAR* FileName = TEXT("chat-history.json");

	FAcChatHistory() = default;
	explicit FAcChatHistory(int32 InLineLimit) : LineLimit(InLineLimit > 0 ? InLineLimit : MaxLines) {}

	/**
	 * A sent line, as the player typed it. An empty (or blank) line, or one equal to the newest, is not
	 * added. Beyond the limit, the oldest goes. Any recall ends. True when the history changed.
	 */
	bool Record(const FString& Line);
	/**
	 * Up: the line before the one recalled (the newest when none is), into OutText. Current is the
	 * entry's text now: the draft Down restores, kept when the recall starts. False at the oldest line
	 * or with no history (OutText untouched).
	 */
	bool RecallOlder(const FString& Current, FString& OutText);
	/** Down: the line after the one recalled, or past the newest the draft (the recall ends). False when not recalling. */
	bool RecallNewer(FString& OutText);
	/** The entry was sent, cleared or left: the next Up starts from the newest again. */
	void EndRecall();
	bool IsRecalling() const { return RecallIndex != INDEX_NONE; }

	/** Oldest first. */
	const TArray<FString>& GetLines() const { return Lines; }
	/** Replace the lines from a file, keeping the newest nonblank lines within the limit. Ends recall. */
	void SetLines(TConstArrayView<FString> InLines);

	/** The file's text for Lines. */
	static FString Serialize(TConstArrayView<FString> Lines);
	/** Read a file's text; false (with OutError, OutLines empty) when it is not schema 1 with a lines array of strings. */
	static bool Parse(const FString& Text, TArray<FString>& OutLines, FString& OutError);
	/** Read Path into the lines; a missing file is an empty history (true). False, lines emptied, when unreadable. */
	bool Load(const FString& Path, FString& OutError);
	/** Write the lines to Path atomically (its directory made as needed). */
	bool Save(const FString& Path, FString& OutError) const;

private:
	int32 LineLimit = MaxLines;
	TArray<FString> Lines;
	/** The line recalled, or INDEX_NONE. */
	int32 RecallIndex = INDEX_NONE;
	/** The entry's text when the recall started. */
	FString Draft;
};
