#include "AcCreaturePilotOwnedParts.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool FAcCreaturePilotOwnedParts::OwnsEverySwap(TConstArrayView<uint32> PartGfx) const
{
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		if (PartGfx[Part] != 0 && GfxByPart.FindRef(Part) != PartGfx[Part])
		{
			return false;
		}
	}
	return true;
}

static bool ReadOwnedPart(const TSharedPtr<FJsonValue>& Value, int32& OutPart, uint32& OutGfx, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	double Part = -1;
	FString Gfx;
	const TSharedPtr<FJsonValue> PartField = Value && Value->TryGetObject(Object) ? (*Object)->TryGetField(TEXT("part")) : nullptr;
	if (!PartField || (*Object)->Values.Num() != 2 || PartField->Type != EJson::Number || !PartField->TryGetNumber(Part) ||
		!(*Object)->TryGetStringField(TEXT("gfx"),Gfx))
	{ OutError = TEXT("a parts.json entry is a part index and a gfx id"); return false; }
	if (Part != FMath::FloorToDouble(Part) || Part < 0 || Part >= FAcCreaturePilotOwnedParts::PartLimit)
	{ OutError = TEXT("parts.json part indices are whole numbers 0 to 255"); return false; }
	// A GfxObj id: 0x01 followed by six hex digits, not the null object.
	bool bHex = Gfx.Len() == 10 && Gfx.StartsWith(TEXT("0x01"),ESearchCase::CaseSensitive);
	for (int32 Index = 2; bHex && Index < Gfx.Len(); ++Index)
	{
		bHex = FChar::IsHexDigit(Gfx[Index]);
	}
	OutGfx = bHex ? static_cast<uint32>(FCString::Strtoui64(*Gfx.RightChop(2),nullptr,16)) : 0;
	if (!bHex || OutGfx == 0x01000000)
	{ OutError = FString::Printf(TEXT("parts.json gfx %s is not a GfxObj id (0x01xxxxxx)"),*Gfx); return false; }
	OutPart = static_cast<int32>(Part);
	return true;
}

bool AcReadCreaturePilotOwnedParts(const FString& Json, FAcCreaturePilotOwnedParts& OutParts, FString& OutError)
{
	TSharedPtr<FJsonObject> Root;
	FString Format;
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root || Root->Values.Num() != 2 ||
		!Root->TryGetStringField(TEXT("format"),Format) || Format != TEXT("mattekar-authored-creature-parts-1") ||
		!Root->TryGetArrayField(TEXT("parts"),Entries))
	{ OutError = TEXT("parts.json is format mattekar-authored-creature-parts-1 with a parts list, nothing else"); return false; }
	if (Entries->IsEmpty())
	{ OutError = TEXT("parts.json lists at least one part"); return false; }
	FAcCreaturePilotOwnedParts Parsed;
	for (const TSharedPtr<FJsonValue>& Entry : *Entries)
	{
		int32 Part = 0;
		uint32 Gfx = 0;
		if (!ReadOwnedPart(Entry,Part,Gfx,OutError)) { return false; }
		if (Parsed.GfxByPart.Contains(Part))
		{ OutError = FString::Printf(TEXT("parts.json lists part %d twice"),Part); return false; }
		Parsed.GfxByPart.Add(Part,Gfx);
	}
	OutParts = MoveTemp(Parsed);
	return true;
}

bool AcLoadCreaturePilotOwnedParts(const FString& Directory, FAcCreaturePilotOwnedParts& OutParts, FString& OutError)
{
	OutParts = {};
	const FString Path = FPaths::Combine(Directory,TEXT("parts.json"));
	if (!FPaths::FileExists(Path)) { return true; }
	FString Json;
	if (!FFileHelper::LoadFileToString(Json,*Path) || !AcReadCreaturePilotOwnedParts(Json,OutParts,OutError))
	{ OutError = FString::Printf(TEXT("authored parts.json rejected: %s"),*OutError); return false; }
	return true;
}
