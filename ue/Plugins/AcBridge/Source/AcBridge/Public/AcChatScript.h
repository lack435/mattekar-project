#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"

/**
 * Retail's /loadfile (#5983; re/wire/native-gameplay-input.md "Chat scripts"): each line of a text file runs as
 * typed chat, after retail's substitutions and an echo. The chat domain feeds the lines back through its own chat
 * submission, one a frame, so the Decal plugins see each first and nothing waits on the file.
 *
 * Retail runs a script a script loads in place, before the rest of its own lines. A /loadfile line here comes
 * back as a request a few frames later, so the script waits for it (NestedLoadWaitSeconds) before its next line.
 */
class FAcChatScript final
{
public:
	/** The most lines one chain runs, the scripts it loads included, before it stops. */
	static constexpr int32 MaxChainLines = 1000;
	/** Retail's fgets buffer (0x400 bytes, its terminator included): a longer line runs as pieces of this length. */
	static constexpr int32 MaxLineLength = 0x3FF;
	/** How long a script waits for the request its own /loadfile line makes before it goes on without it. */
	static constexpr double NestedLoadWaitSeconds = 2.0;

	/**
	 * Where a script name resolves: a relative name in the game folder (stock's working folder), an absolute
	 * path only inside the game folder or the player's documents. Empty when refused.
	 */
	static FString ResolvePath(const FString& Name, const FString& GameFolder, const FString& DocumentsFolder);
	/**
	 * Where Path really is, its links and junctions followed, or empty when it cannot be opened: a file is used only when
	 * its real place is inside the real game folder or documents, since a link inside them may point anywhere.
	 */
	static FString FindRealPath(const FString& Path);
	/**
	 * ResolvePath, then the real places checked as well: Name's own when the file exists, else its folder's with the
	 * name (a file /log will create). Empty when refused.
	 */
	static FString ResolveRealPath(const FString& Name, const FString& GameFolder, const FString& DocumentsFolder);
	/** Retail's MakeLoadFileVariableSubstitutions: the line ending goes and %DATE% becomes the local date. */
	static FString Substitute(FString Line, const FDateTime& Now);
	/** The line is a /loadfile (or @loadfile) command. */
	static bool IsLoadFileCommand(const FString& Line);

	/**
	 * Queue the file's lines ahead of any waiting (a script a script loads runs in its place). False, queueing
	 * nothing, when the file is already part of the running chain (a script that loads itself).
	 */
	bool Start(const FString& Path, const TArray<FString>& FileLines, double NowSeconds);
	/**
	 * The next line to run (substituted), or unset when none waits or the script waits for a load its last line
	 * asked for. bOutCapped: the chain reached MaxChainLines and stopped (nothing is returned).
	 */
	TOptional<FString> TakeNextLine(const FDateTime& Now, double NowSeconds, bool& bOutCapped);
	/** A /loadfile request arrived: a script waiting on its own load goes on, even when the request fails. */
	void NoteLoadRequest();
	void Clear();
	bool IsRunning(double NowSeconds) const;

private:
	static bool IsBlank(const FString& Line);

	/**
	 * The lines waiting, a stack: the next one is last. Blank lines never enter it, and it holds no more than the
	 * chain's cap can still run, plus one.
	 */
	TArray<FString> Pending;
	/** The scripts this chain has started, by full path. */
	TArray<FString> ChainFiles;
	int32 ChainLines = 0;
	/** The last line taken was a /loadfile: no line runs before its request arrives or this time passes. */
	double NestedLoadDeadline = 0.0;
};
