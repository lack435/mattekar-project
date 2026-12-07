#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/UniquePtr.h"

class IFileHandle;

/**
 * The file `/log` copies chat into (#5984; re/wire/ui-chat.md, "Logging chat to a file"): opened for appending
 * as retail's fopen "a+" does, one line per call ending CRLF, in Windows-1252 (a character it lacks as '?').
 */
class ACBRIDGE_API FAcChatLogFile final
{
public:
	FAcChatLogFile();
	~FAcChatLogFile();
	FAcChatLogFile(const FAcChatLogFile&) = delete;
	FAcChatLogFile& operator=(const FAcChatLogFile&) = delete;

	/** Opens Path for appending, creating the file (not its folder, as fopen); false, with nothing open, when it cannot. */
	bool Open(const FString& Path);
	bool IsOpen() const { return Handle.IsValid(); }
	/** Writes Line and a line end, flushed; false when no file is open or the write fails. */
	bool WriteLine(const FString& Line);
	void Close();

	/** Retail's name rule: ".txt" is appended to a name whose extension is empty. */
	static FString WithDefaultExtension(const FString& Name);
	/** Text in Windows-1252, a character outside it as '?'. */
	static TArray<uint8> ToWindows1252(const FString& Text);

private:
	TUniquePtr<IFileHandle> Handle;
};
