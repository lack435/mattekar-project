#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "MattekarSettingsApplyJournal.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * The saved settings files under one generated-config root: both ini files of the pair, the
 * apply journal, its work folder and any quarantined copies -- everything a settings commit
 * writes, except the writer lock. Captured and restored under the settings writer lock, so no
 * commit runs between reading and writing (#7470).
 */
class FMattekarSettingsRootSnapshot final
{
public:
	bool Capture(const FString& Root, FString& OutError);
	/** True when a file under Root was added, removed or changed since the capture. */
	bool HasChanged(const FString& Root) const;
	/**
	 * Put the captured files back byte for byte and remove the ones created since -- unless the journal
	 * changed since the capture to anything but OwnCommit's record (null: the caller committed nothing),
	 * which is another writer's commit: then nothing is touched and it fails.
	 */
	bool Restore(const FString& Root, const FMattekarSettingsApplyRecord* OwnCommit, FString& OutError);
	bool IsCaptured() const { return bCaptured; }

private:
	TMap<FString, TArray<uint8>> Files;
	TSet<FString> Directories;
	bool bCaptured = false;
};

/**
 * Keeps the automation tests off the developer's saved settings: every test that commits the
 * real pair (Apply in the settings window, SaveSettings, a direct CommitPair) gets the files
 * put back when it ends. Installed by the bootstrap module for the editor's whole lifetime.
 */
class FMattekarSettingsTestIsolation final
{
public:
	static void Install();
	static void Uninstall();
};

#endif
