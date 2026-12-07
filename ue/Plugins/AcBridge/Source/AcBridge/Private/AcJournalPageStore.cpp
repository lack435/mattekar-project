#include "AcJournalPageStore.h"

#include "AcLocalSettingsScope.h"
#include "AcMapCoordinates.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Util/AcAtomicFile.h"

namespace
{
	bool IsBoundedText(const FString& Value, int32 MaximumBytes, bool bAllowLineBreaks)
	{
		if (Value.Len() > MaximumBytes) return false;
		const FTCHARToUTF8 Converted(*Value);
		if (Converted.Length() > MaximumBytes) return false;
		return bAllowLineBreaks ||
			(!Value.Contains(TEXT("\r")) && !Value.Contains(TEXT("\n")));
	}

	FAcJournalPageValue BlankPage()
	{
		FAcJournalPageValue Page;
		Page.PageNumber = 1;
		return Page;
	}

	bool ReadInteger(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name,
		int64 Minimum, int64 Maximum, int64& Out)
	{
		double Value = 0.0;
		if (!Object.IsValid() || !Object->TryGetNumberField(Name, Value) ||
			!FMath::IsFinite(Value) || FMath::FloorToDouble(Value) != Value ||
			Value < static_cast<double>(Minimum) || Value > static_cast<double>(Maximum))
		{
			return false;
		}
		Out = static_cast<int64>(Value);
		return true;
	}

	bool WriteText(const FString& Path, const FString& Text, FString& OutError)
	{
		FTCHARToUTF8 Utf8(*Text);
		if (Utf8.Length() <= 0 || Utf8.Length() > FAcJournalPageStore::MaximumDocumentBytes)
		{
			OutError = TEXT("journal document exceeds its bounded size");
			return false;
		}
		switch (AcUtil::AcWriteFileAtomically(Path, TArrayView<const uint8>(
			reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length())))
		{
		case AcUtil::EAcAtomicWriteResult::Written:
			return true;
		case AcUtil::EAcAtomicWriteResult::DirectoryFailed:
			OutError = TEXT("journal directory could not be created");
			return false;
		case AcUtil::EAcAtomicWriteResult::WriteFailed:
			OutError = TEXT("journal temporary file could not be written");
			return false;
		default:
			OutError = TEXT("journal file could not be published atomically");
			return false;
		}
	}
}

bool FAcJournalPageStore::ValidatePages(
	const TArray<FAcJournalPageValue>& Pages, FString& OutError)
{
	OutError.Reset();
	if (Pages.IsEmpty() || Pages.Num() > MaximumPages)
	{
		OutError = TEXT("journal page count is outside the supported bound");
		return false;
	}
	for (int32 Index = 0; Index < Pages.Num(); ++Index)
	{
		const FAcJournalPageValue& Page = Pages[Index];
		if (Page.PageNumber != Index + 1 ||
			!IsBoundedText(Page.Label, MaximumLabelBytes, false) ||
			!IsBoundedText(Page.Title, MaximumTitleBytes, false) ||
			!IsBoundedText(Page.Notes, MaximumNotesBytes, true) ||
			Page.Days < 0 || Page.Days > 3650 || Page.Hours < 0 || Page.Hours > 23 ||
			Page.Minutes < 0 || Page.Minutes > 59 || Page.TimerEndUtc < 0 ||
			Page.TimerEndUtc > 32503680000ll ||
			!FMath::IsFinite(Page.EastWest) || !FMath::IsFinite(Page.NorthSouth) ||
			(Page.bLocationSet && !AcMapCoordinates::IsWithinContentExtent(
				Page.EastWest, Page.NorthSouth)) ||
			(!Page.bLocationSet && (Page.EastWest != 0.0 || Page.NorthSouth != 0.0)) ||
			(!Page.bTimerRunning && Page.TimerEndUtc != 0))
		{
			OutError = FString::Printf(TEXT("journal page %d is invalid"), Index + 1);
			return false;
		}
	}
	return true;
}

bool FAcJournalPageStore::SaveDocument(const FString& Path, uint32 PlayerIid,
	const TArray<FAcJournalPageValue>& Pages, FString& OutError)
{
	if (Path.IsEmpty() || PlayerIid == 0u || !ValidatePages(Pages, OutError)) return false;
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema"), 1);
	Root->SetStringField(TEXT("player_iid"), FString::Printf(TEXT("0x%08X"), PlayerIid));
	TArray<TSharedPtr<FJsonValue>> Values;
	Values.Reserve(Pages.Num());
	for (const FAcJournalPageValue& Page : Pages)
	{
		TSharedRef<FJsonObject> Value = MakeShared<FJsonObject>();
		Value->SetNumberField(TEXT("page"), Page.PageNumber);
		Value->SetStringField(TEXT("label"), Page.Label);
		Value->SetStringField(TEXT("title"), Page.Title);
		Value->SetStringField(TEXT("notes"), Page.Notes);
		Value->SetBoolField(TEXT("timer_running"), Page.bTimerRunning);
		Value->SetNumberField(TEXT("timer_end_utc"), static_cast<double>(Page.TimerEndUtc));
		Value->SetNumberField(TEXT("days"), Page.Days);
		Value->SetNumberField(TEXT("hours"), Page.Hours);
		Value->SetNumberField(TEXT("minutes"), Page.Minutes);
		Value->SetBoolField(TEXT("location_set"), Page.bLocationSet);
		Value->SetNumberField(TEXT("east_west"), Page.EastWest);
		Value->SetNumberField(TEXT("north_south"), Page.NorthSouth);
		Values.Add(MakeShared<FJsonValueObject>(Value));
	}
	Root->SetArrayField(TEXT("pages"), MoveTemp(Values));
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	if (!FJsonSerializer::Serialize(Root, Writer))
	{
		OutError = TEXT("journal document could not be serialized");
		return false;
	}
	Text.AppendChar(TEXT('\n'));
	return WriteText(Path, Text, OutError);
}

bool FAcJournalPageStore::LoadDocument(const FString& Path, uint32 PlayerIid,
	TArray<FAcJournalPageValue>& OutPages, FString& OutError)
{
	OutPages.Reset();
	OutError.Reset();
	const int64 Size = IFileManager::Get().FileSize(*Path);
	if (Size <= 0 || Size > MaximumDocumentBytes)
	{
		OutError = TEXT("journal document is missing, empty, or oversized");
		return false;
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = TEXT("journal document could not be read");
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	double Schema = 0.0;
	FString Identity;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1.0 ||
		!Root->TryGetStringField(TEXT("player_iid"), Identity) ||
		Identity != FString::Printf(TEXT("0x%08X"), PlayerIid) ||
		!Root->TryGetArrayField(TEXT("pages"), Values) || Values == nullptr ||
		Values->IsEmpty() || Values->Num() > MaximumPages)
	{
		OutError = TEXT("journal document header is invalid");
		return false;
	}
	OutPages.Reserve(Values->Num());
	for (int32 Index = 0; Index < Values->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject> Object = (*Values)[Index]->AsObject();
		FAcJournalPageValue Page;
		int64 PageNumber = 0;
		int64 TimerEnd = 0;
		int64 Days = 0;
		int64 Hours = 0;
		int64 Minutes = 0;
		if (!Object.IsValid() ||
			!ReadInteger(Object, TEXT("page"), 1, MaximumPages, PageNumber) ||
			!Object->TryGetStringField(TEXT("label"), Page.Label) ||
			!Object->TryGetStringField(TEXT("title"), Page.Title) ||
			!Object->TryGetStringField(TEXT("notes"), Page.Notes) ||
			!Object->TryGetBoolField(TEXT("timer_running"), Page.bTimerRunning) ||
			!ReadInteger(Object, TEXT("timer_end_utc"), 0, 32503680000ll, TimerEnd) ||
			!ReadInteger(Object, TEXT("days"), 0, 3650, Days) ||
			!ReadInteger(Object, TEXT("hours"), 0, 23, Hours) ||
			!ReadInteger(Object, TEXT("minutes"), 0, 59, Minutes) ||
			!Object->TryGetBoolField(TEXT("location_set"), Page.bLocationSet) ||
			!Object->TryGetNumberField(TEXT("east_west"), Page.EastWest) ||
			!Object->TryGetNumberField(TEXT("north_south"), Page.NorthSouth))
		{
			OutPages.Reset();
			OutError = FString::Printf(TEXT("journal page %d is malformed"), Index + 1);
			return false;
		}
		Page.PageNumber = static_cast<int32>(PageNumber);
		Page.TimerEndUtc = TimerEnd;
		Page.Days = static_cast<int32>(Days);
		Page.Hours = static_cast<int32>(Hours);
		Page.Minutes = static_cast<int32>(Minutes);
		OutPages.Add(MoveTemp(Page));
	}
	if (!ValidatePages(OutPages, OutError))
	{
		OutPages.Reset();
		return false;
	}
	return true;
}

bool FAcJournalPageStore::Load(uint32 PlayerIid,
	TArray<FAcJournalPageValue>& OutPages, FString& OutDiagnostic)
{
	OutPages.Reset();
	OutDiagnostic.Reset();
	LoadedPlayerIid = PlayerIid;
	bWritable = false;
	State = EAcJournalStoreState::ReadOnlyNoAccount;
	JournalPath.Reset();
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	if (!Scope.bWritable || Scope.Token.IsEmpty() || PlayerIid == 0u)
	{
		OutPages.Add(BlankPage());
		OutDiagnostic = FString::Printf(TEXT("Personal journal is read-only: %s"),
			*Scope.Diagnostic);
		return true;
	}
	JournalPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"),
		TEXT("Accounts"), Scope.Token, TEXT("Journal"),
		FString::Printf(TEXT("%08X.json"), PlayerIid));
	if (!FPaths::FileExists(JournalPath))
	{
		const FString Recovery = JournalPath + TEXT(".lkg");
		FString RecoveryError;
		if (FPaths::FileExists(Recovery))
		{
			if (LoadDocument(Recovery, PlayerIid, OutPages, RecoveryError))
			{
				bWritable = true;
				State = EAcJournalStoreState::Recovered;
				OutDiagnostic = TEXT("Personal journal recovered from its last-known-good copy.");
				return true;
			}
			OutPages.Add(BlankPage());
			State = EAcJournalStoreState::ReadOnlyDamaged;
			OutDiagnostic = FString::Printf(
				TEXT("Personal journal is read-only; recovery file is invalid: %s"),
				*RecoveryError);
			return true;
		}
		OutPages.Add(BlankPage());
		bWritable = true;
		State = EAcJournalStoreState::Ready;
		return true;
	}
	FString Error;
	if (LoadDocument(JournalPath, PlayerIid, OutPages, Error))
	{
		bWritable = true;
		State = EAcJournalStoreState::Ready;
		return true;
	}
	const FString Recovery = JournalPath + TEXT(".lkg");
	FString RecoveryError;
	if (LoadDocument(Recovery, PlayerIid, OutPages, RecoveryError))
	{
		bWritable = true;
		State = EAcJournalStoreState::Recovered;
		OutDiagnostic = FString::Printf(
			TEXT("Personal journal recovered after the current file failed validation: %s"),
			*Error);
		return true;
	}
	OutPages.Add(BlankPage());
	State = EAcJournalStoreState::ReadOnlyDamaged;
	OutDiagnostic = FString::Printf(
		TEXT("Personal journal is read-only; current and recovery files are invalid: %s"),
		*Error);
	return true;
}

bool FAcJournalPageStore::Save(const TArray<FAcJournalPageValue>& Pages,
	FString& OutDiagnostic) const
{
	OutDiagnostic.Reset();
	if (!bWritable || JournalPath.IsEmpty() || LoadedPlayerIid == 0u)
	{
		OutDiagnostic = TEXT("personal journal path is read-only");
		return false;
	}
	FString Error;
	if (!SaveDocument(JournalPath, LoadedPlayerIid, Pages, Error))
	{
		OutDiagnostic = Error;
		return false;
	}
	FString RecoveryError;
	if (!SaveDocument(JournalPath + TEXT(".lkg"), LoadedPlayerIid, Pages, RecoveryError))
	{
		OutDiagnostic = FString::Printf(TEXT("saved; recovery copy unavailable: %s"),
			*RecoveryError);
	}
	return true;
}

bool FAcJournalPageStore::MatchesSearch(
	const FAcJournalPageValue& Page, const FString& Search)
{
	const FString Needle = Search.TrimStartAndEnd();
	return Needle.IsEmpty() || Page.Label.Contains(Needle, ESearchCase::IgnoreCase) ||
		Page.Title.Contains(Needle, ESearchCase::IgnoreCase) ||
		Page.Notes.Contains(Needle, ESearchCase::IgnoreCase);
}

FString FAcJournalPageStore::TruncateUtf8(const FString& Value, int32 MaximumBytes)
{
	if (MaximumBytes <= 0) return FString();
	const FTCHARToUTF8 Whole(*Value);
	if (Whole.Length() <= MaximumBytes) return Value;
	FString Result;
	Result.Reserve(FMath::Min(Value.Len(), MaximumBytes));
	int32 Bytes = 0;
	for (int32 Index = 0; Index < Value.Len();)
	{
		int32 Units = 1;
		const uint32 First = static_cast<uint32>(Value[Index]);
		if (First >= 0xD800u && First <= 0xDBFFu && Index + 1 < Value.Len())
		{
			const uint32 Second = static_cast<uint32>(Value[Index + 1]);
			if (Second >= 0xDC00u && Second <= 0xDFFFu) Units = 2;
		}
		const FString Character = Value.Mid(Index, Units);
		const FTCHARToUTF8 Encoded(*Character);
		if (Bytes + Encoded.Length() > MaximumBytes) break;
		Result.AppendChars(*Value + Index, Units);
		Bytes += Encoded.Length();
		Index += Units;
	}
	return Result;
}

FString FAcJournalPageStore::SanitizeSingleLine(
	const FString& Value, int32 MaximumBytes)
{
	FString Sanitized = Value.Replace(TEXT("\r"), TEXT(""));
	Sanitized.ReplaceInline(TEXT("\n"), TEXT(" "));
	return TruncateUtf8(Sanitized, MaximumBytes);
}

int64 FAcJournalPageStore::RemainingTimerSeconds(
	const FAcJournalPageValue& Page, int64 NowUtc)
{
	return Page.bTimerRunning ? FMath::Max<int64>(0, Page.TimerEndUtc - NowUtc) : 0;
}

bool FAcJournalPageStore::DeletePage(
	TArray<FAcJournalPageValue>& Pages, int32 PageNumber)
{
	if (!Pages.IsValidIndex(PageNumber - 1)) return false;
	if (Pages.Num() == 1)
	{
		Pages[0] = FAcJournalPageValue{};
		Pages[0].PageNumber = 1;
		return true;
	}
	Pages.RemoveAt(PageNumber - 1);
	for (int32 Index = 0; Index < Pages.Num(); ++Index) Pages[Index].PageNumber = Index + 1;
	return true;
}
