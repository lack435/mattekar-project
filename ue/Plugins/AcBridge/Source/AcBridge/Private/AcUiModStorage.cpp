#include "AcUiModStorage.h"

#include "AcBridgeLog.h"
#include "AcFrameContext.h"
#include "AcLocalSettingsScope.h"
#include "AcUiModData.h"
#include "AcUiModOwner.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Util/AcAtomicFile.h"

/** A change waits this long for the ones that come with it, and a mod that never stops changing writes this often. */
static constexpr double WriteDelaySeconds = 2.0;
static constexpr double WriteSpacingSeconds = 5.0;

struct UAcUiModStorage::FFile
{
	FString Path;
	FAcUiModData Data;
	/** Names set or removed since the last write: the write puts only these over what another client saved meanwhile. */
	TSet<FString> Changed;
	double ChangedAt = 0.0;
	double WrittenAt = 0.0;
	/** The file is a later game's, or could not be read: it is left as it is, and changes last for this session. */
	bool bKeepFile = false;
};

UAcUiModStorage::UAcUiModStorage() = default;
UAcUiModStorage::UAcUiModStorage(FVTableHelper& Helper)
	: Super(Helper)
{
}
UAcUiModStorage::~UAcUiModStorage() = default;

void UAcUiModStorage::Initialize(UAcBridgeSubsystem& Owner)
{
	(void)Owner;
	Root = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("ModData"));
}

void UAcUiModStorage::Deinitialize()
{
	LeaveWorld();
	Files.Reset();
}

void UAcUiModStorage::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	if (Ctx.bInWorld)
	{
		SetCharacter(Ctx.PlayerGuid);
	}
	WriteChanged(false);
}

void UAcUiModStorage::LeaveWorld()
{
	WriteChanged(true);
	CharacterFile.Reset();
	// Read again next time: another client may have saved meanwhile.
	for (auto It = Files.CreateIterator(); It; ++It)
	{
		if (It.Value()->Changed.IsEmpty() && !It.Value()->bKeepFile)
		{
			It.RemoveCurrent();
		}
	}
}

void UAcUiModStorage::SetCharacter(uint32 PlayerId)
{
	if (PlayerId == CharacterId && !CharacterFile.IsEmpty())
	{
		return;
	}
	CharacterId = PlayerId;
	const FAcLocalAccountScope Account = PlayerId != 0u ? AcLocalSettingsScope::ResolveAccountScope() : FAcLocalAccountScope();
	CharacterFile = Account.bWritable ? FString::Printf(TEXT("%s-%08X.json"), *Account.Token, PlayerId) : FString();
}

UAcUiModStorage::FFile* UAcUiModStorage::FindFile(const UObject* Owner, EAcUiModStorageScope Scope)
{
	const bool bShared = Scope == EAcUiModStorageScope::AllCharacters;
	if (!IsValid(Owner) || Root.IsEmpty() || (!bShared && CharacterFile.IsEmpty()))
	{
		return nullptr;
	}
	const FString Path = FPaths::Combine(Root, AcUiModOwner::MakeFolderName(Owner),
		bShared ? FString(TEXT("shared.json")) : FPaths::Combine(TEXT("Characters"), CharacterFile));
	TUniquePtr<FFile>& File = Files.FindOrAdd(Path);
	if (!File)
	{
		File = MakeUnique<FFile>();
		File->Path = Path;
		File->WrittenAt = -WriteSpacingSeconds;
		Read(*File);
	}
	return File.Get();
}

void UAcUiModStorage::Read(FFile& File)
{
	if (!FPaths::FileExists(File.Path))
	{
		return;
	}
	const bool bTooLarge = IFileManager::Get().FileSize(*File.Path) > FAcUiModData::MaxFileBytes;
	TArray<uint8> Bytes;
	if (!bTooLarge && !AcUtil::AcReadFileWithRetry(File.Path, Bytes, FAcUiModData::MaxFileBytes))
	{
		File.bKeepFile = true;
		UE_LOG(LogAcUi, Warning, TEXT("Mod settings %s could not be read; changes last for this session only"), *File.Path);
		return;
	}
	FString Text;
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	int32 LeftOut = 0;
	switch (bTooLarge ? FAcUiModData::EParse::Corrupt : File.Data.Parse(Text, LeftOut))
	{
	case FAcUiModData::EParse::Read:
		if (LeftOut > 0)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Mod settings %s: %d values could not be used and are left out"), *File.Path, LeftOut);
		}
		break;
	case FAcUiModData::EParse::Newer:
		File.bKeepFile = true;
		UE_LOG(LogAcUi, Warning, TEXT("Mod settings %s are from a later version of the game; changes last for this session only"),
			*File.Path);
		break;
	case FAcUiModData::EParse::Corrupt:
	{
		const FString Aside = File.Path + TEXT(".bad");
		const bool bMoved = IFileManager::Get().Move(*Aside, *File.Path, true, true);
		File.bKeepFile = !bMoved;
		UE_LOG(LogAcUi, Warning, TEXT("Mod settings %s are damaged; the mod starts with its defaults%s"), *File.Path,
			bMoved ? TEXT(" and the file is kept beside it as .bad") : TEXT(" for this session"));
		break;
	}
	}
}

void UAcUiModStorage::Write(FFile& File)
{
	File.WrittenAt = NowSeconds();
	const FAcUiModData Mine = File.Data;
	if (!File.bKeepFile)
	{
		Read(File);
	}
	if (File.bKeepFile)
	{
		File.Data = Mine;
		File.Changed.Reset();
		return;
	}
	if (!FPaths::FileExists(File.Path))
	{
		File.Data = Mine;
	}
	else
	{
		for (const FString& Name : File.Changed)
		{
			const FAcUiModData::FValue* Value = Mine.Find(Name);
			if (!Value)
			{
				File.Data.Remove(Name);
			}
			else if (!File.Data.Set(Name, *Value))
			{
				UE_LOG(LogAcUi, Warning, TEXT("Mod settings %s are full; %s is not saved"), *File.Path, *Name);
			}
		}
	}
	const FTCHARToUTF8 Utf8(*File.Data.Serialize());
	const TArrayView<const uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	if (AcUtil::AcWriteFileAtomically(File.Path, Bytes) == AcUtil::EAcAtomicWriteResult::Written)
	{
		File.Changed.Reset();
	}
	else
	{
		// Tried again after the usual wait.
		File.ChangedAt = NowSeconds();
		UE_LOG(LogAcUi, Warning, TEXT("Mod settings %s could not be written"), *File.Path);
	}
}

void UAcUiModStorage::WriteChanged(bool bNow)
{
	const double Now = NowSeconds();
	for (const TPair<FString, TUniquePtr<FFile>>& Pair : Files)
	{
		FFile& File = *Pair.Value;
		if (!File.Changed.IsEmpty() &&
			(bNow || (Now - File.ChangedAt >= WriteDelaySeconds && Now - File.WrittenAt >= WriteSpacingSeconds)))
		{
			Write(File);
		}
	}
}

double UAcUiModStorage::NowSeconds() const
{
	return ClockForTesting ? ClockForTesting() : FPlatformTime::Seconds();
}

/** Put Value under Name; the file is written later (WriteChanged). */
template <typename FileType>
static bool SetValue(FileType* File, const FString& Name, const FAcUiModData::FValue& Value, double Now)
{
	if (!File)
	{
		return false;
	}
	const FAcUiModData::FValue* Existing = File->Data.Find(Name);
	if (Existing && *Existing == Value)
	{
		return true;
	}
	if (!File->Data.Set(Name, Value))
	{
		return false;
	}
	File->ChangedAt = File->Changed.IsEmpty() ? Now : File->ChangedAt;
	File->Changed.Add(Name);
	return true;
}

bool UAcUiModStorage::SetText(UObject* Owner, const FString& Name, const FString& Value, EAcUiModStorageScope Scope)
{
	FAcUiModData::FValue Saved;
	Saved.Text = Value;
	return SetValue(FindFile(Owner, Scope), Name, Saved, NowSeconds());
}

bool UAcUiModStorage::SetNumber(UObject* Owner, const FString& Name, double Value, EAcUiModStorageScope Scope)
{
	FAcUiModData::FValue Saved;
	Saved.Type = FAcUiModData::EType::Number;
	Saved.Number = Value;
	return SetValue(FindFile(Owner, Scope), Name, Saved, NowSeconds());
}

bool UAcUiModStorage::SetBool(UObject* Owner, const FString& Name, bool bValue, EAcUiModStorageScope Scope)
{
	FAcUiModData::FValue Saved;
	Saved.Type = FAcUiModData::EType::Bool;
	Saved.bFlag = bValue;
	return SetValue(FindFile(Owner, Scope), Name, Saved, NowSeconds());
}

FString UAcUiModStorage::GetText(UObject* Owner, const FString& Name, const FString& Default, EAcUiModStorageScope Scope)
{
	const FFile* File = FindFile(Owner, Scope);
	const FAcUiModData::FValue* Value = File ? File->Data.Find(Name) : nullptr;
	return Value && Value->Type == FAcUiModData::EType::Text ? Value->Text : Default;
}

double UAcUiModStorage::GetNumber(UObject* Owner, const FString& Name, double Default, EAcUiModStorageScope Scope)
{
	const FFile* File = FindFile(Owner, Scope);
	const FAcUiModData::FValue* Value = File ? File->Data.Find(Name) : nullptr;
	return Value && Value->Type == FAcUiModData::EType::Number ? Value->Number : Default;
}

bool UAcUiModStorage::GetBool(UObject* Owner, const FString& Name, bool bDefault, EAcUiModStorageScope Scope)
{
	const FFile* File = FindFile(Owner, Scope);
	const FAcUiModData::FValue* Value = File ? File->Data.Find(Name) : nullptr;
	return Value && Value->Type == FAcUiModData::EType::Bool ? Value->bFlag : bDefault;
}

bool UAcUiModStorage::HasValue(UObject* Owner, const FString& Name, EAcUiModStorageScope Scope)
{
	const FFile* File = FindFile(Owner, Scope);
	return File && File->Data.Find(Name);
}

bool UAcUiModStorage::RemoveValue(UObject* Owner, const FString& Name, EAcUiModStorageScope Scope)
{
	FFile* File = FindFile(Owner, Scope);
	if (!File || !File->Data.Remove(Name))
	{
		return false;
	}
	File->ChangedAt = File->Changed.IsEmpty() ? NowSeconds() : File->ChangedAt;
	File->Changed.Add(Name);
	return true;
}

TArray<FString> UAcUiModStorage::GetNames(UObject* Owner, EAcUiModStorageScope Scope)
{
	TArray<FString> Names;
	if (const FFile* File = FindFile(Owner, Scope))
	{
		File->Data.GetValues().GenerateKeyArray(Names);
		Names.Sort();
	}
	return Names;
}
