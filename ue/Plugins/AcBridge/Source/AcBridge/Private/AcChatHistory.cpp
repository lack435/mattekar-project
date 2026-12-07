#include "AcChatHistory.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Util/AcAtomicFile.h"

static bool AcChatHistoryIsBlank(const FString& Line)
{
	return Line.TrimStartAndEnd().IsEmpty();
}

bool FAcChatHistory::Record(const FString& Line)
{
	EndRecall();
	if (AcChatHistoryIsBlank(Line) || (!Lines.IsEmpty() && Lines.Last() == Line))
	{
		return false;
	}
	Lines.Add(Line);
	if (Lines.Num() > LineLimit)
	{
		Lines.RemoveAt(0, Lines.Num() - LineLimit, EAllowShrinking::No);
	}
	return true;
}

bool FAcChatHistory::RecallOlder(const FString& Current, FString& OutText)
{
	if (Lines.IsEmpty() || RecallIndex == 0)
	{
		return false;
	}
	if (RecallIndex == INDEX_NONE)
	{
		Draft = Current;
		RecallIndex = Lines.Num() - 1;
	}
	else
	{
		--RecallIndex;
	}
	OutText = Lines[RecallIndex];
	return true;
}

bool FAcChatHistory::RecallNewer(FString& OutText)
{
	if (RecallIndex == INDEX_NONE)
	{
		return false;
	}
	if (RecallIndex >= Lines.Num() - 1)
	{
		OutText = Draft;
		EndRecall();
		return true;
	}
	++RecallIndex;
	OutText = Lines[RecallIndex];
	return true;
}

void FAcChatHistory::EndRecall()
{
	RecallIndex = INDEX_NONE;
	Draft.Reset();
}

void FAcChatHistory::SetLines(TConstArrayView<FString> InLines)
{
	EndRecall();
	Lines.Reset();
	for (const FString& Line : InLines)
	{
		if (!AcChatHistoryIsBlank(Line))
		{
			Lines.Add(Line);
		}
	}
	if (Lines.Num() > LineLimit)
	{
		Lines.RemoveAt(0, Lines.Num() - LineLimit);
	}
}

FString FAcChatHistory::Serialize(TConstArrayView<FString> InLines)
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema"), Schema);
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FString& Line : InLines)
	{
		Values.Add(MakeShared<FJsonValueString>(Line));
	}
	Root->SetArrayField(TEXT("lines"), MoveTemp(Values));
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(Root, Writer);
	return Text + TEXT("\n");
}

bool FAcChatHistory::Parse(const FString& Text, TArray<FString>& OutLines, FString& OutError)
{
	OutLines.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	double SchemaNumber = 0.0;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("not a JSON object");
		return false;
	}
	if (!Root->TryGetNumberField(TEXT("schema"), SchemaNumber) || SchemaNumber != static_cast<double>(Schema))
	{
		OutError = TEXT("not schema 1");
		return false;
	}
	if (!Root->TryGetArrayField(TEXT("lines"), Values) || Values == nullptr)
	{
		OutError = TEXT("no lines array");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		FString Line;
		if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Line))
		{
			OutLines.Reset();
			OutError = TEXT("a line is not a string");
			return false;
		}
		OutLines.Add(MoveTemp(Line));
	}
	return true;
}

bool FAcChatHistory::Load(const FString& Path, FString& OutError)
{
	SetLines({});
	if (!FPaths::FileExists(Path))
	{
		return true;
	}
	const int64 Size = IFileManager::Get().FileSize(*Path);
	FString Text;
	if (Size < 0 || Size > MaxFileBytes)
	{
		OutError = TEXT("the file is too large");
		return false;
	}
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = TEXT("the file could not be read");
		return false;
	}
	TArray<FString> Read;
	if (!Parse(Text, Read, OutError))
	{
		return false;
	}
	SetLines(Read);
	return true;
}

bool FAcChatHistory::Save(const FString& Path, FString& OutError) const
{
	const FTCHARToUTF8 Utf8(*Serialize(Lines));
	const TArrayView<const uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	switch (AcUtil::AcWriteFileAtomically(Path, Bytes))
	{
	case AcUtil::EAcAtomicWriteResult::Written:
		return true;
	case AcUtil::EAcAtomicWriteResult::DirectoryFailed:
		OutError = TEXT("the account directory could not be created");
		return false;
	default:
		OutError = TEXT("the file could not be written");
		return false;
	}
}
