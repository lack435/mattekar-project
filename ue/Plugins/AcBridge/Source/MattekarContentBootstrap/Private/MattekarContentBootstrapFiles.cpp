// Win32 contained-file primitives for the pre-mount content bootstrap: long-path form,
// reparse-free tree checks, contained read/hash/length handles, the accepted loose-artifact
// read and the last-known-good pointer restore. Pure code motion split from
// MattekarContentBootstrap.cpp -- the function bodies are moved verbatim; only their enclosing
// namespace (MattekarContentBootstrapPrivate) is made explicit. They touch no module state.

#include "MattekarContentBootstrapFiles.h"
#include "MattekarContentBootstrapRecords.h"
#include "MattekarContentBootstrapTypes.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <openssl/evp.h>

namespace MattekarContentBootstrapPrivate
{
#if PLATFORM_WINDOWS
	// The form of a path that the raw Win32 file calls here accept past MAX_PATH. A Local set's
	// deepest artifact paths pass MAX_PATH under an ordinary player root, and most machines are
	// not opted in to Windows long paths, so every raw Win32 call takes its path through this:
	// full and backslashed and, once long enough to matter, extended-length (\\?\ or \\?\UNC\),
	// which Win32 takes verbatim. The engine's platform file does the same at MAX_PATH; this
	// threshold is CreateDirectoryW's lower limit (MAX_PATH - 12), which covers files too.
	FString ToWin32Path(const FString& Path)
	{
		FString Result = FPaths::ConvertRelativePathToFull(Path);
		Result.ReplaceInline(TEXT("/"), TEXT("\\"));
		if (Result.Len() < MAX_PATH - 12 || Result.StartsWith(TEXT("\\\\?\\")))
		{
			return Result;
		}
		if (Result.StartsWith(TEXT("\\\\")))
		{
			return TEXT("\\\\?\\UNC\\") + Result.Mid(2);
		}
		return TEXT("\\\\?\\") + Result;
	}
#endif

	bool ValidateNoReparseTree(const FString& LocalRoot, const FString& Path, FString& OutError)
	{
#if PLATFORM_WINDOWS
		FString FullRoot = FPaths::ConvertRelativePathToFull(LocalRoot);
		FString FullPath = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeDirectoryName(FullRoot);
		FPaths::NormalizeFilename(FullPath);
		const FString RootPrefix = FullRoot + TEXT("/");
		if (!FullPath.Equals(FullRoot, ESearchCase::IgnoreCase) &&
			!FullPath.StartsWith(RootPrefix, ESearchCase::IgnoreCase))
		{
			OutError = TEXT("Local path escapes the activation root");
			return false;
		}
		FString Relative = FullPath.Mid(FullRoot.Len());
		Relative.RemoveFromStart(TEXT("/"));
		TArray<FString> Segments;
		Relative.ParseIntoArray(Segments, TEXT("/"), true);
		FString Current = FullRoot;
		TArray<FString> Paths = {FullRoot};
		for (const FString& Segment : Segments)
		{
			Current = FPaths::Combine(Current, Segment);
			Paths.Add(Current);
		}
		for (const FString& Candidate : Paths)
		{
			const DWORD Attributes = GetFileAttributesW(*ToWin32Path(Candidate));
			if (Attributes == INVALID_FILE_ATTRIBUTES)
			{
				// An access failure is not evidence that the path is absent.
				const DWORD LastError = GetLastError();
				OutError = LastError == ERROR_FILE_NOT_FOUND || LastError == ERROR_PATH_NOT_FOUND
					? TEXT("Local path is missing: ") + Candidate
					: FString::Printf(TEXT("Local path is unreadable (Win32 error %u): %s"), LastError, *Candidate);
				return false;
			}
			if ((Attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
			{
				OutError = TEXT("Local path is reparse-backed: ") + Candidate;
				return false;
			}
		}
		return true;
#else
		OutError = TEXT("Local activation is Win64-only");
		return false;
#endif
	}

	bool EnsureOrdinaryDirectoryTree(const FString& TrustRoot,
		const TArray<FString>& Segments, FString& OutPath, FString& OutError)
	{
#if PLATFORM_WINDOWS
		OutPath = FPaths::ConvertRelativePathToFull(TrustRoot);
		DWORD Attributes = GetFileAttributesW(*ToWin32Path(OutPath));
		if (Attributes == INVALID_FILE_ATTRIBUTES ||
			(Attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
			(Attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
		{
			OutError = TEXT("Content root is missing, non-directory, or reparse-backed");
			return false;
		}
		for (const FString& Segment : Segments)
		{
			OutPath = FPaths::Combine(OutPath, Segment);
			Attributes = GetFileAttributesW(*ToWin32Path(OutPath));
			if (Attributes == INVALID_FILE_ATTRIBUTES)
			{
				if (!CreateDirectoryW(*ToWin32Path(OutPath), nullptr))
				{
					OutError = TEXT("rendition directory could not be created: ") + OutPath;
					return false;
				}
				Attributes = GetFileAttributesW(*ToWin32Path(OutPath));
			}
			if (Attributes == INVALID_FILE_ATTRIBUTES ||
				(Attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
				(Attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
			{
				OutError = TEXT("rendition directory is non-directory or reparse-backed: ") + OutPath;
				return false;
			}
		}
		return true;
#else
		OutError = TEXT("Local activation is Win64-only");
		return false;
#endif
	}

#if PLATFORM_WINDOWS
	static FString NormalizeFinalPath(FString Value)
	{
		// Use the same spelling for drive and UNC forms returned by Win32.
		Value.ReplaceInline(TEXT("/"), TEXT("\\"));
		if (Value.StartsWith(TEXT("\\\\?\\UNC\\"), ESearchCase::IgnoreCase))
		{
			Value = TEXT("\\\\") + Value.Mid(8);
		}
		else
		{
			Value.RemoveFromStart(TEXT("\\\\?\\"), ESearchCase::CaseSensitive);
		}
		while (Value.EndsWith(TEXT("\\"))) { Value.LeftChopInline(1); }
		return Value;
	}

	static bool TryGetFinalPath(HANDLE Handle, FString& OutPath)
	{
		constexpr DWORD Flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
		const DWORD Required = GetFinalPathNameByHandleW(Handle, nullptr, 0, Flags);
		if (Required == 0 || Required > MAX_int32)
		{
			return false;
		}
		TArray<TCHAR> Buffer;
		Buffer.SetNumUninitialized(static_cast<int32>(Required));
		const DWORD Written = GetFinalPathNameByHandleW(Handle, Buffer.GetData(), Required, Flags);
		if (Written == 0 || Written >= Required)
		{
			return false;
		}
		OutPath = NormalizeFinalPath(FString(static_cast<int32>(Written), Buffer.GetData()));
		return !OutPath.IsEmpty();
	}

	static bool ValidateFinalContainment(const FString& TrustRoot, HANDLE File, FString& OutError)
	{
		// A substituted drive or an alias above the install can give the same directory
		// two spellings. Resolve both handles in the same namespace and keep the root open
		// without delete sharing until the comparison is complete.
		const HANDLE Root = CreateFileW(*ToWin32Path(TrustRoot), FILE_READ_ATTRIBUTES,
			FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
			FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (Root == INVALID_HANDLE_VALUE)
		{
			OutError = TEXT("containment root cannot open: ") + TrustRoot;
			return false;
		}
		ON_SCOPE_EXIT { CloseHandle(Root); };
		FILE_ATTRIBUTE_TAG_INFO Tag = {};
		if (!GetFileInformationByHandleEx(Root, FileAttributeTagInfo, &Tag, sizeof(Tag)) ||
			(Tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
			(Tag.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
		{
			OutError = TEXT("containment root is reparse-backed or not a directory: ") + TrustRoot;
			return false;
		}
		FString FinalRoot;
		FString FinalFile;
		if (!TryGetFinalPath(Root, FinalRoot) || !TryGetFinalPath(File, FinalFile))
		{
			OutError = TEXT("containment final path is unavailable");
			return false;
		}
		if (!FinalFile.StartsWith(FinalRoot + TEXT("\\"), ESearchCase::IgnoreCase))
		{
			OutError = TEXT("final handle escapes its trust root");
			return false;
		}
		return true;
	}

	bool OpenContainedReadHandle(const FString& TrustRoot, const FString& Path,
		HANDLE& OutHandle, FString& OutError)
	{
		OutHandle = CreateFileW(*ToWin32Path(Path), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
		if (OutHandle == INVALID_HANDLE_VALUE)
		{
			OutError = TEXT("contained artifact cannot open: ") + Path; return false;
		}
		FILE_ATTRIBUTE_TAG_INFO Tag = {};
		if (!GetFileInformationByHandleEx(OutHandle, FileAttributeTagInfo, &Tag, sizeof(Tag)) ||
			(Tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
			(Tag.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
		{
			CloseHandle(OutHandle); OutHandle = INVALID_HANDLE_VALUE;
			OutError = TEXT("contained artifact is reparse-backed or not a file: ") + Path; return false;
		}
		if (!ValidateFinalContainment(TrustRoot, OutHandle, OutError))
		{
			CloseHandle(OutHandle);
			OutHandle = INVALID_HANDLE_VALUE;
			OutError += TEXT(": ") + Path;
			return false;
		}
		return true;
	}

	bool ValidateLockHandle(const FString& TrustRoot, const FString& Path,
		HANDLE Handle, FString& OutError)
	{
		FILE_ATTRIBUTE_TAG_INFO Tag = {};
		if (!GetFileInformationByHandleEx(Handle, FileAttributeTagInfo, &Tag, sizeof(Tag)) ||
			(Tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
		{
			OutError = TEXT("install lock is reparse-backed"); return false;
		}
		if (!ValidateFinalContainment(TrustRoot, Handle, OutError))
		{
			OutError += TEXT(": ") + Path;
			return false;
		}
		return true;
	}

	bool ReadContainedFile(const FString& TrustRoot, const FString& Path, uint64 MaximumBytes,
		TArray<uint8>& Out, FString& OutError)
	{
		HANDLE Handle = INVALID_HANDLE_VALUE;
		if (!OpenContainedReadHandle(TrustRoot, Path, Handle, OutError)) { return false; }
		LARGE_INTEGER Size = {};
		if (!GetFileSizeEx(Handle, &Size) || Size.QuadPart < 0 ||
			static_cast<uint64>(Size.QuadPart) > MaximumBytes || Size.QuadPart > MAX_int32)
		{
			CloseHandle(Handle); OutError = TEXT("contained artifact size is excessive"); return false;
		}
		Out.SetNumUninitialized(static_cast<int32>(Size.QuadPart));
		DWORD Read = 0;
		const bool bRead = Out.IsEmpty() ||
			(ReadFile(Handle, Out.GetData(), Out.Num(), &Read, nullptr) && Read == static_cast<DWORD>(Out.Num()));
		CloseHandle(Handle);
		if (!bRead) { Out.Reset(); OutError = TEXT("contained artifact read failed"); return false; }
		return true;
	}

	bool Sha256ContainedFile(const FString& TrustRoot, const FString& Path,
		uint64 ExpectedBytes, FString& OutHex, FString& OutError)
	{
		HANDLE Handle = INVALID_HANDLE_VALUE;
		if (!OpenContainedReadHandle(TrustRoot, Path, Handle, OutError)) { return false; }
		LARGE_INTEGER Size = {};
		if (!GetFileSizeEx(Handle, &Size) || Size.QuadPart < 0 ||
			static_cast<uint64>(Size.QuadPart) != ExpectedBytes)
		{
			CloseHandle(Handle); OutError = TEXT("contained artifact length mismatch"); return false;
		}
		EVP_MD_CTX* Context = EVP_MD_CTX_new();
		bool bOk = Context && EVP_DigestInit_ex(Context, EVP_sha256(), nullptr) == 1;
		TArray<uint8> Buffer; Buffer.SetNumUninitialized(1024 * 1024);
		while (bOk)
		{
			DWORD Read = 0;
			if (!ReadFile(Handle, Buffer.GetData(), Buffer.Num(), &Read, nullptr)) { bOk = false; break; }
			if (Read == 0) { break; }
			bOk = EVP_DigestUpdate(Context, Buffer.GetData(), Read) == 1;
		}
		uint8 Digest[32]; unsigned int DigestBytes = 0;
		bOk = bOk && EVP_DigestFinal_ex(Context, Digest, &DigestBytes) == 1 && DigestBytes == 32;
		if (Context) { EVP_MD_CTX_free(Context); }
		CloseHandle(Handle);
		if (!bOk) { OutError = TEXT("contained artifact SHA-256 read failed"); return false; }
		OutHex = MattekarContentBootstrapPrivate::Hex32(Digest); return true;
	}

	static bool ContainedFileHasLength(const FString& TrustRoot, const FString& Path,
		uint64 ExpectedBytes, FString& OutError)
	{
		HANDLE Handle = INVALID_HANDLE_VALUE;
		if (!OpenContainedReadHandle(TrustRoot, Path, Handle, OutError)) { return false; }
		LARGE_INTEGER Size = {};
		const bool bLengthMatches = GetFileSizeEx(Handle, &Size) && Size.QuadPart >= 0 &&
			static_cast<uint64>(Size.QuadPart) == ExpectedBytes;
		CloseHandle(Handle);
		if (!bLengthMatches) { OutError = TEXT("contained artifact length mismatch"); return false; }
		return true;
	}

	bool ValidateArtifactPresent(const FString& TrustRoot, const FString& ArtifactRoot,
		const MattekarContentBootstrapPrivate::FArtifactRow& Row, FString& OutError)
	{
		if (!ContainedFileHasLength(TrustRoot, FPaths::Combine(ArtifactRoot, Row.Name), Row.Bytes, OutError))
		{
			OutError += TEXT(": ") + Row.Name;
			return false;
		}
		return true;
	}
#endif

	bool LoadVerifiedLooseArtifact(
		const FString& TrustRoot,
		const FString& Candidate,
		uint64 ExpectedBytes,
		const FString& ExpectedSha256,
		uint64 MaximumBytes,
		TArray<uint8>& OutBytes,
		FString& OutError)
	{
		if (ExpectedBytes > MaximumBytes)
		{
			OutError = TEXT("loose artifact exceeds its read bound");
			return false;
		}
#if PLATFORM_WINDOWS
		if (!ReadContainedFile(TrustRoot, Candidate, MaximumBytes, OutBytes, OutError))
		{
			return false;
		}
#else
		const int64 Size = IFileManager::Get().FileSize(*Candidate);
		if (Size < 0 || static_cast<uint64>(Size) > MaximumBytes ||
			!FFileHelper::LoadFileToArray(OutBytes, *Candidate))
		{
			OutError = TEXT("loose artifact read failed");
			return false;
		}
#endif
		FString ActualSha256;
		if (static_cast<uint64>(OutBytes.Num()) != ExpectedBytes ||
			!MattekarContentBootstrapPrivate::Sha256Bytes(OutBytes, ActualSha256) ||
			!ActualSha256.Equals(ExpectedSha256, ESearchCase::CaseSensitive))
		{
			OutBytes.Reset();
			OutError = TEXT("loose artifact bytes do not match the accepted install record");
			return false;
		}
		return true;
	}

	bool RestorePointer(const FString& ActivePath, const FString& BackupPath, FString& OutError)
	{
#if PLATFORM_WINDOWS
		const FString Temporary = ActivePath + TEXT(".recovery.tmp");
		if (!CopyFileW(*ToWin32Path(BackupPath), *ToWin32Path(Temporary), 0))
		{
			OutError = TEXT("last-known-good pointer copy failed");
			return false;
		}
		HANDLE TemporaryHandle = CreateFileW(*ToWin32Path(Temporary), GENERIC_WRITE, FILE_SHARE_READ,
			nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		const bool bFlushed = TemporaryHandle != INVALID_HANDLE_VALUE && FlushFileBuffers(TemporaryHandle);
		if (TemporaryHandle != INVALID_HANDLE_VALUE) { CloseHandle(TemporaryHandle); }
		if (!bFlushed || !MoveFileExW(*ToWin32Path(Temporary), *ToWin32Path(ActivePath),
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			DeleteFileW(*ToWin32Path(Temporary));
			OutError = TEXT("last-known-good active pointer restore failed");
			return false;
		}
		return true;
#else
		OutError = TEXT("Local activation is Win64-only");
		return false;
#endif
	}
}
