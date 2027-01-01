#include "AcUiModData.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

static constexpr int32 ModDataVersion = 1;

static bool IsUsableKey(const FString& Key)
{
	for (const TCHAR Character : Key)
	{
		if (FChar::IsControl(Character))
		{
			return false;
		}
	}
	return Key.Len() <= FAcUiModData::MaxKeyLength && !Key.TrimStartAndEnd().IsEmpty();
}

bool FAcUiModData::FValue::operator==(const FValue& Other) const
{
	return Type == Other.Type && Text.Equals(Other.Text, ESearchCase::CaseSensitive) && Number == Other.Number &&
		bFlag == Other.bFlag;
}

int32 FAcUiModData::CountBytes(const FString& Key, const FValue& Value)
{
	return FPlatformString::ConvertedLength<UTF8CHAR>(*Key, Key.Len()) +
		FPlatformString::ConvertedLength<UTF8CHAR>(*Value.Text, Value.Text.Len());
}

bool FAcUiModData::Set(const FString& Key, const FValue& Value)
{
	const FValue* Existing = Values.Find(Key);
	if (!IsUsableKey(Key) || Value.Text.Len() > MaxTextLength || !FMath::IsFinite(Value.Number) ||
		(!Existing && Values.Num() >= MaxKeys))
	{
		return false;
	}
	const int32 NewBytes = Bytes + CountBytes(Key, Value) - (Existing ? CountBytes(Key, *Existing) : 0);
	if (NewBytes > MaxBytes)
	{
		return false;
	}
	Bytes = NewBytes;
	Values.Add(Key, Value);
	return true;
}

bool FAcUiModData::Remove(const FString& Key)
{
	FValue Removed;
	if (!Values.RemoveAndCopyValue(Key, Removed))
	{
		return false;
	}
	Bytes -= CountBytes(Key, Removed);
	return true;
}

FString FAcUiModData::Serialize() const
{
	const TSharedRef<FJsonObject> Saved = MakeShared<FJsonObject>();
	for (const TPair<FString, FValue>& Pair : Values)
	{
		switch (Pair.Value.Type)
		{
		case EType::Text:
			Saved->SetStringField(Pair.Key, Pair.Value.Text);
			break;
		case EType::Number:
			Saved->SetNumberField(Pair.Key, Pair.Value.Number);
			break;
		case EType::Bool:
			Saved->SetBoolField(Pair.Key, Pair.Value.bFlag);
			break;
		}
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), ModDataVersion);
	Root->SetObjectField(TEXT("values"), Saved);
	FString Text;
	FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
	return Text + TEXT("\n");
}

FAcUiModData::EParse FAcUiModData::Parse(const FString& Text, int32& OutLeftOut)
{
	Values.Reset();
	Bytes = 0;
	OutLeftOut = 0;
	TSharedPtr<FJsonObject> Root;
	int32 Version = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid() ||
		!Root->TryGetNumberField(TEXT("version"), Version) || Version < 1)
	{
		return EParse::Corrupt;
	}
	if (Version > ModDataVersion)
	{
		return EParse::Newer;
	}
	const TSharedPtr<FJsonObject>* Saved = nullptr;
	if (!Root->TryGetObjectField(TEXT("values"), Saved))
	{
		return EParse::Corrupt;
	}
	for (const auto& Pair : (*Saved)->Values)
	{
		FValue Value;
		bool bKnown = Pair.Value.IsValid();
		switch (bKnown ? Pair.Value->Type : EJson::None)
		{
		case EJson::String:
			Value.Text = Pair.Value->AsString();
			break;
		case EJson::Number:
			Value.Type = EType::Number;
			Value.Number = Pair.Value->AsNumber();
			break;
		case EJson::Boolean:
			Value.Type = EType::Bool;
			Value.bFlag = Pair.Value->AsBool();
			break;
		default:
			bKnown = false;
			break;
		}
		if (!bKnown || !Set(FString(Pair.Key), Value))
		{
			++OutLeftOut;
		}
	}
	return EParse::Read;
}
