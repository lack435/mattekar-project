#pragma once

// Win32 contained-file primitives for the pre-mount content bootstrap, split out of
// MattekarContentBootstrap.cpp: the long-path form every raw Win32 call takes, reparse-free
// tree checks, contained read/hash/length handles bound to their trust root, the accepted
// loose-artifact read and the last-known-good pointer restore. They touch no module state
// (the leases, mounts and snapshot stay in the core TU). They live in namespace
// MattekarContentBootstrapPrivate (external linkage) beside the record toolkit so their names
// cannot collide with the amalgamated MattekarRendition parser clone in a unity blob or a
// monolithic Shipping link.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

#include "MattekarContentBootstrapTypes.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace MattekarContentBootstrapPrivate
{
#if PLATFORM_WINDOWS
	// Full, backslashed and (past CreateDirectoryW's limit) extended-length form of a path.
	FString ToWin32Path(const FString& Path);
#endif

	// Directory-tree containment and reparse checks.
	bool ValidateNoReparseTree(const FString& LocalRoot, const FString& Path, FString& OutError);
	bool EnsureOrdinaryDirectoryTree(const FString& TrustRoot,
		const TArray<FString>& Segments, FString& OutPath, FString& OutError);

#if PLATFORM_WINDOWS
	// Handles whose final path must stay inside their trust root.
	bool OpenContainedReadHandle(const FString& TrustRoot, const FString& Path,
		HANDLE& OutHandle, FString& OutError);
	bool ValidateLockHandle(const FString& TrustRoot, const FString& Path,
		HANDLE Handle, FString& OutError);
	bool ReadContainedFile(const FString& TrustRoot, const FString& Path, uint64 MaximumBytes,
		TArray<uint8>& Out, FString& OutError);
	bool Sha256ContainedFile(const FString& TrustRoot, const FString& Path,
		uint64 ExpectedBytes, FString& OutHex, FString& OutError);
	bool ValidateArtifactPresent(const FString& TrustRoot, const FString& ArtifactRoot,
		const MattekarContentBootstrapPrivate::FArtifactRow& Row, FString& OutError);
#endif

	// Read one accepted loose artifact and re-bind its recorded size and SHA-256.
	bool LoadVerifiedLooseArtifact(
		const FString& TrustRoot,
		const FString& Candidate,
		uint64 ExpectedBytes,
		const FString& ExpectedSha256,
		uint64 MaximumBytes,
		TArray<uint8>& OutBytes,
		FString& OutError);

	// Restore the active pointer from its last-known-good backup (flushed, write-through).
	bool RestorePointer(const FString& ActivePath, const FString& BackupPath, FString& OutError);
}
