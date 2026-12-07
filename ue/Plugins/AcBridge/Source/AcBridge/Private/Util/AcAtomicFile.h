#pragma once

#include "CoreMinimal.h"

// Stateless atomic file publication shared by the account-scoped stores (journal, map markers,
// user POIs): free functions only. Callers bound and validate their bytes first.
namespace AcUtil
{
	// Which step failed, so each store can keep its own diagnostic wording.
	enum class EAcAtomicWriteResult : uint8
	{
		Written,
		DirectoryFailed, // the parent directory tree could not be created
		WriteFailed,     // Path + ".tmp" could not be opened, written or flushed to disk
		PublishFailed,   // the flushed temporary could not replace Path
	};

	// Writes Bytes to Path + ".tmp", flushes it to disk, then replaces Path in one rename
	// (MoveFileExW REPLACE_EXISTING | WRITE_THROUGH on Windows). On any failure the temporary is
	// removed and an existing Path is left untouched.
	EAcAtomicWriteResult AcWriteFileAtomically(const FString& Path, TArrayView<const uint8> Bytes);
}
