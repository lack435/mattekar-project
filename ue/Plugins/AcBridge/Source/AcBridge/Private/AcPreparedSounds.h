#pragma once

#include "AcRuntimeSound.h" // FAcRuntimeSoundData
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

// A folder of prepared recordings Mattekar ships itself (weather #2851, the Sho gate bells #3452): PCM16
// WAVs beside a manifest.json listing each file and its role, tracked under ue/SourceArt/Mattekar/Audio/
// <Folder> and staged to Content/Mattekar/Audio/<Folder> by AcBridge.Build.cs. The originals and the
// preparation recipe live in the private art repository; see each folder's README.
namespace AcPreparedSounds
{
	struct FSound
	{
		FString Role;
		FAcRuntimeSoundData Data;
	};

	// The editor reads the tracked folder; a packaged build reads the staged copy.
	FString ShippedDirectory(const TCHAR* Folder);

	// Every listed sound in manifest order. False with OutError on a missing or malformed manifest, an
	// entry that is not a local WAV filename with a role, or a WAV that is not small PCM16 mono/stereo.
	// Roles are not checked here: each bank decides which it accepts.
	bool Load(const FString& Directory, TArray<FSound>& OutSounds, FString& OutError);
}
