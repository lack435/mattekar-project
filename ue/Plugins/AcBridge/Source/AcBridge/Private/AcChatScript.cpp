#include "AcChatScript.h"

#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

static bool IsInsideFolder(const FString& Path, const FString& Folder)
{
	if (Folder.IsEmpty())
	{
		return false;
	}
	const FString FullFolder = FPaths::ConvertRelativePathToFull(Folder);
	return FPaths::IsUnderDirectory(Path, FullFolder) && !FPaths::IsSamePath(Path, FullFolder);
}

FString FAcChatScript::ResolvePath(const FString& Name, const FString& GameFolder, const FString& DocumentsFolder)
{
	if (Name.IsEmpty())
	{
		return FString();
	}
	if (FPaths::IsRelative(Name))
	{
		// Stock opens the name from its working folder, the game's own.
		if (GameFolder.IsEmpty())
		{
			return FString();
		}
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ConvertRelativePathToFull(GameFolder), Name));
		return IsInsideFolder(Path, GameFolder) ? Path : FString();
	}
	const FString Path = FPaths::ConvertRelativePathToFull(Name);
	return IsInsideFolder(Path, GameFolder) || IsInsideFolder(Path, DocumentsFolder) ? Path : FString();
}

/** Something, a file, folder or link (followed or not), is at Path itself. */
static bool HasDirectoryEntry(const FString& Path)
{
#if PLATFORM_WINDOWS
	// GetFileAttributes does not follow a final link, so a link to nowhere still counts.
	return ::GetFileAttributesW(*FPaths::ConvertRelativePathToFull(Path)) != INVALID_FILE_ATTRIBUTES;
#else
	return FPaths::FileExists(Path) || FPaths::DirectoryExists(Path);
#endif
}

FString FAcChatScript::FindRealPath(const FString& Path)
{
#if PLATFORM_WINDOWS
	const HANDLE Handle = ::CreateFileW(*FPaths::ConvertRelativePathToFull(Path), 0,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (Handle == INVALID_HANDLE_VALUE)
	{
		return FString();
	}
	TCHAR Buffer[MAX_PATH * 4] = {};
	const DWORD Length = ::GetFinalPathNameByHandleW(Handle, Buffer, UE_ARRAY_COUNT(Buffer), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	::CloseHandle(Handle);
	if (Length == 0 || Length >= UE_ARRAY_COUNT(Buffer))
	{
		return FString();
	}
	FString Real(Buffer);
	// GetFinalPathNameByHandle names a path in its long form: \\?\C:\... or \\?\UNC\server\share\...
	if (Real.StartsWith(TEXT("\\\\?\\UNC\\")))
	{
		Real = TEXT("\\\\") + Real.Mid(8);
	}
	else if (Real.StartsWith(TEXT("\\\\?\\")))
	{
		Real.RightChopInline(4);
	}
	FPaths::NormalizeFilename(Real);
	return Real;
#else
	return FPaths::ConvertRelativePathToFull(Path);
#endif
}

FString FAcChatScript::ResolveRealPath(const FString& Name, const FString& GameFolder, const FString& DocumentsFolder)
{
	// The name's folder by its text first, then the file's real place against the folders' real places.
	const FString Named = ResolvePath(Name, GameFolder, DocumentsFolder);
	if (Named.IsEmpty())
	{
		return FString();
	}
	FString Real = FindRealPath(Named);
	if (Real.IsEmpty())
	{
		// Only a name with nothing at all there is "not there yet". Something that is there but cannot be resolved (a
		// link whose target is missing, a path past the buffer) is refused: writing to it would follow it anywhere.
		if (HasDirectoryEntry(Named))
		{
			return FString();
		}
		// Not there yet: where it would be made, its folder's real place.
		const FString Folder = FindRealPath(FPaths::GetPath(Named));
		Real = Folder.IsEmpty() ? FString() : FPaths::Combine(Folder, FPaths::GetCleanFilename(Named));
	}
	return Real.IsEmpty() ? FString() : ResolvePath(Real, FindRealPath(GameFolder), FindRealPath(DocumentsFolder));
}

FString FAcChatScript::Substitute(FString Line, const FDateTime& Now)
{
	while (Line.EndsWith(TEXT("\n")) || Line.EndsWith(TEXT("\r")))
	{
		Line.LeftChopInline(1, EAllowShrinking::No);
	}
	if (Line.Contains(TEXT("%DATE%"), ESearchCase::CaseSensitive))
	{
		// strftime's "%Y-%m-%d-%a" in the C locale.
		static const TCHAR* const DayNames[] = {
			TEXT("Mon"), TEXT("Tue"), TEXT("Wed"), TEXT("Thu"), TEXT("Fri"), TEXT("Sat"), TEXT("Sun")};
		const FString Date = FString::Printf(TEXT("%04d-%02d-%02d-%s"), Now.GetYear(), Now.GetMonth(), Now.GetDay(),
			DayNames[static_cast<int32>(Now.GetDayOfWeek())]);
		Line.ReplaceInline(TEXT("%DATE%"), *Date, ESearchCase::CaseSensitive);
	}
	return Line;
}

bool FAcChatScript::IsLoadFileCommand(const FString& Line)
{
	const FString Trimmed = Line.TrimStart();
	if (Trimmed.Len() < 2 || (Trimmed[0] != TEXT('/') && Trimmed[0] != TEXT('@')))
	{
		return false;
	}
	int32 VerbEnd = 1;
	while (VerbEnd < Trimmed.Len() && !FChar::IsWhitespace(Trimmed[VerbEnd]))
	{
		++VerbEnd;
	}
	// As the native parser reads a verb: trailing commas are not part of it.
	while (VerbEnd > 1 && Trimmed[VerbEnd - 1] == TEXT(','))
	{
		--VerbEnd;
	}
	return Trimmed.Mid(1, VerbEnd - 1).Equals(TEXT("loadfile"), ESearchCase::IgnoreCase);
}

bool FAcChatScript::Start(const FString& Path, const TArray<FString>& FileLines, double NowSeconds)
{
	if (!IsRunning(NowSeconds))
	{
		ChainFiles.Reset();
		ChainLines = 0;
	}
	NoteLoadRequest();
	if (ChainFiles.ContainsByPredicate([&Path](const FString& File) { return File.Equals(Path, ESearchCase::IgnoreCase); }))
	{
		return false;
	}
	ChainFiles.Add(Path);
	// The chain runs at most this many more lines; one past it is kept so the cap is seen and said.
	const int32 Budget = MaxChainLines - ChainLines + 1;
	TArray<FString> Kept;
	for (const FString& Line : FileLines)
	{
		// Retail reads a line with fgets into 0x400 bytes, so a longer one runs as several.
		for (int32 PieceStart = 0; PieceStart < Line.Len() && Kept.Num() < Budget; PieceStart += MaxLineLength)
		{
			FString Piece = Line.Mid(PieceStart, MaxLineLength);
			// Nothing to say: retail would echo an empty line and send nothing.
			if (!IsBlank(Piece))
			{
				Kept.Add(MoveTemp(Piece));
			}
		}
		if (Kept.Num() == Budget)
		{
			break;
		}
	}
	// Pending is a stack (the next line last), so the file's lines go on top, its first line last.
	for (int32 Index = Kept.Num() - 1; Index >= 0; --Index)
	{
		Pending.Add(MoveTemp(Kept[Index]));
	}
	if (Pending.Num() > Budget)
	{
		// What a waiting script would run after these is past the cap.
		Pending.RemoveAt(0, Pending.Num() - Budget);
	}
	return true;
}

TOptional<FString> FAcChatScript::TakeNextLine(const FDateTime& Now, double NowSeconds, bool& bOutCapped)
{
	bOutCapped = false;
	if (NowSeconds < NestedLoadDeadline || Pending.IsEmpty())
	{
		return {};
	}
	if (ChainLines >= MaxChainLines)
	{
		Clear();
		bOutCapped = true;
		return {};
	}
	++ChainLines;
	FString Line = Substitute(Pending.Pop(EAllowShrinking::No), Now);
	if (IsLoadFileCommand(Line))
	{
		NestedLoadDeadline = NowSeconds + NestedLoadWaitSeconds;
	}
	return Line;
}

bool FAcChatScript::IsBlank(const FString& Line)
{
	for (const TCHAR Character : Line)
	{
		if (!FChar::IsWhitespace(Character))
		{
			return false;
		}
	}
	return true;
}

void FAcChatScript::NoteLoadRequest()
{
	// The request a script's /loadfile line waited for has come, whatever becomes of it.
	NestedLoadDeadline = 0.0;
}

void FAcChatScript::Clear()
{
	Pending.Reset();
	ChainFiles.Reset();
	ChainLines = 0;
	NestedLoadDeadline = 0.0;
}

bool FAcChatScript::IsRunning(double NowSeconds) const
{
	return !Pending.IsEmpty() || NowSeconds < NestedLoadDeadline;
}
