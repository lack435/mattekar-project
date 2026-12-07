#include "AcLayoutProfileStore.h"

#include "AcBridgeLog.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// ADR 0046 P5-4 (#2304, the user's Q9(a) and Q10(a)): the account's characters by name. Each character file
// carries the additive top-level `character` field, written once its character is in the world, so another
// character's Settings can offer it under Copy layout from without ever showing a hex id.

/** A character file's GID from its name ("5000000A.json"); 0 for anything else (default.json). */
static uint32 AcLayoutGidFromFileName(const FString& FileName)
{
	const FString Base = FPaths::GetBaseFilename(FileName);
	if (Base.Len() != 8 || !FPaths::GetExtension(FileName).Equals(TEXT("json"), ESearchCase::IgnoreCase))
	{
		return 0u;
	}
	for (const TCHAR Char : Base)
	{
		if (!FChar::IsHexDigit(Char))
		{
			return 0u;
		}
	}
	return static_cast<uint32>(FCString::Strtoui64(*Base, nullptr, 16));
}

/** Path as a profile, read only (no .lkg recovery: a file that does not read is skipped). */
static bool AcLayoutReadProfileForListing(const FString& Path, FAcLayoutDocument& OutDocument)
{
	const int64 Size = IFileManager::Get().FileSize(*Path);
	TArray<uint8> Bytes;
	FString Error;
	return Size >= 0 && Size <= AcLayoutProfileFormat::MaxBytes && FFileHelper::LoadFileToArray(Bytes, *Path) &&
		AcLayoutProfileFormat::Parse(Bytes, OutDocument, Error);
}

bool FAcLayoutProfileStore::SetCharacterName(const FString& Name, double Now)
{
	if (!IsActive() || Name.IsEmpty() || Name.Len() > AcLayoutProfileFormat::MaxCharacterNameLength)
	{
		return false;
	}
	CharacterName = Name;
	// A character that follows the account default has no file to name (its first move names the file it makes,
	// MarkCharacterChanged), and a newer version's file is not ours.
	if (!bHasCharacter || Character.IsReadOnly() || Character.Character == Name)
	{
		return true;
	}
	Character.Character = Name;
	MarkCharacterChanged(Now);
	UE_LOG(LogAcUi, Log, TEXT("Layout profile %08X names its character%s"), ActiveGid,
		CanWriteCharacter() ? TEXT(": written with the next write") : TEXT(" in memory only (read-only)"));
	return true;
}

TArray<FAcLayoutCharacterProfile> FAcLayoutProfileStore::ListCharacterProfiles() const
{
	TArray<FAcLayoutCharacterProfile> Profiles;
	if (!IsActive() || !bScopeWritable || AccountToken.IsEmpty())
	{
		return Profiles;
	}
	const FString Directory = GetLayoutDirectory();
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.json")), true, false);
	TArray<FDateTime> Stamps;
	for (const FString& File : Files)
	{
		const uint32 Gid = AcLayoutGidFromFileName(File);
		if (Gid == 0u || Gid == ActiveGid)
		{
			continue;
		}
		const FString Path = FPaths::Combine(Directory, File);
		FAcLayoutDocument Document;
		if (!AcLayoutReadProfileForListing(Path, Document) || Document.Character.IsEmpty())
		{
			continue;
		}
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*Path);
		// One name, two files (a character deleted and made again): the newer is the one the player knows.
		const int32 Existing = Profiles.IndexOfByPredicate([&Document](const FAcLayoutCharacterProfile& Profile)
		{
			return Profile.Name.Equals(Document.Character, ESearchCase::IgnoreCase);
		});
		if (Existing != INDEX_NONE)
		{
			if (Stamp > Stamps[Existing])
			{
				Profiles[Existing].Gid = Gid;
				Profiles[Existing].Name = Document.Character;
				Stamps[Existing] = Stamp;
			}
			continue;
		}
		FAcLayoutCharacterProfile& Profile = Profiles.AddDefaulted_GetRef();
		Profile.Gid = Gid;
		Profile.Name = Document.Character;
		Stamps.Add(Stamp);
	}
	Profiles.Sort([](const FAcLayoutCharacterProfile& A, const FAcLayoutCharacterProfile& B)
	{
		const int32 Order = A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
		return Order != 0 ? Order < 0 : A.Gid < B.Gid;
	});
	return Profiles;
}
