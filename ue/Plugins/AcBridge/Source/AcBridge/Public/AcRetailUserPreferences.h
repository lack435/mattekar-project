#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcBridgeSubsystem;
class UAcRetailOptionsDomain;

/**
 * Retail's UserPreferences.ini, the stock client's own file in the player's documents folder, which the Original View
 * Options > Config page edits (re/wire/ui-options-chat-config.md).
 */
namespace AcRetailUserPreferences
{
	FString GetPath();
	/** A preference's value by "Section.Key" ("Render.FieldOfView"); empty when it or the file is missing or unreadable. */
	FString Read(const TCHAR* Name);
}

/** Tells a reader caching a preference when to read it again: the first time, and after each write in this process. */
class FAcRetailPreferenceWatch final
{
public:
	bool Poll();

private:
	TOptional<uint32> SeenRevision;
};

/**
 * A reader caching preferences that the Options > Config page edits. Stock applies a Config row as it is edited and
 * puts the saved value back on Reset or when the page closes (re/wire/ui-options-chat-config.md), so Read returns the
 * page's unapplied value while there is one, else the file's. Each name previews from its first Read. The callbacks
 * capture this object, so it stays where it was made: hold it as a member.
 */
class FAcRetailPreferenceReader final
{
public:
	FAcRetailPreferenceReader() = default;
	FAcRetailPreferenceReader(const FAcRetailPreferenceReader&) = delete;
	FAcRetailPreferenceReader& operator=(const FAcRetailPreferenceReader&) = delete;
	~FAcRetailPreferenceReader();

	/** True when a cached value is stale: the first time, after a write in this process, and after a preview moves. */
	bool Poll(const UAcBridgeSubsystem* Subsystem);
	/** Poll with the Options domain given; null drops any previews. */
	bool PollOptions(UAcRetailOptionsDomain* Options);
	FString Read(const TCHAR* Name);

private:
	void Release();

	FAcRetailPreferenceWatch Watch;
	TWeakObjectPtr<UAcRetailOptionsDomain> Source;
	TMap<FString, FDelegateHandle> Bindings;
	TMap<FString, FString> Previews;
	bool bBound = false;
	bool bChanged = false;
};
