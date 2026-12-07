#include "AcCreaturePilotGrip.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static bool GripNumbers(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32 Count, TArray<double>& Out)
{
	Out.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
	if (!Object->TryGetArrayField(Field, Row) || Row->Num() != Count) { return false; }
	for (const TSharedPtr<FJsonValue>& Value : *Row)
	{
		double Number = 0;
		if (!Value.IsValid() || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number)) { return false; }
		Out.Add(Number);
	}
	return true;
}

bool AcReadCreaturePilotGrips(const FString& Json, FAcCreaturePilotGrips& OutGrips, FString& OutError)
{
	OutGrips = {};
	OutError = TEXT("invalid authored grip payload");
	TSharedPtr<FJsonObject> Root;
	if (Json.Len() > 64 * 1024 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
	{ return false; }
	FString Format;
	if (!Root->TryGetStringField(TEXT("format"), Format) || Format != TEXT("mattekar-authored-creature-grips-1"))
	{ return false; }
	// Only the format and the two optional hands: an unrecognized field is refused so no Local
	// placement frame or pose can ride along under another name.
	const TCHAR* Hands[2] = {TEXT("left_hand"), TEXT("right_hand")};
	int32 Recognized = 1;
	FAcCreaturePilotGrips Parsed;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		if (!Root->HasField(Hands[Side])) { continue; }
		++Recognized;
		const TSharedPtr<FJsonObject>* Hand = nullptr;
		if (!Root->TryGetObjectField(Hands[Side], Hand) || !Hand || !Hand->IsValid() || (*Hand)->Values.Num() != 2)
		{ return false; }
		TArray<double> Position, Rotation;
		if (!GripNumbers(*Hand, TEXT("position"), 3, Position) || !GripNumbers(*Hand, TEXT("rotation"), 4, Rotation))
		{ return false; }
		const FQuat Quat(Rotation[0], Rotation[1], Rotation[2], Rotation[3]);
		const FVector Offset(Position[0], Position[1], Position[2]);
		// Centimeters in the object's own axes; a correction, not a relocation.
		if (FMath::Abs(Quat.SizeSquared() - 1) > 0.001 || Offset.GetAbsMax() > 100) { return false; }
		Parsed.Hand[Side] = FTransform(Quat.GetNormalized(), Offset);
		Parsed.bHandAuthored[Side] = true;
	}
	if (Root->Values.Num() != Recognized) { return false; }
	Parsed.bAuthored = true;
	OutGrips = Parsed;
	OutError.Reset();
	return true;
}

FTransform AcSeatCreatureAttachment(const FTransform& HandWorld, const FQuat& PartFromBone,
	const FAcObjectAttachmentV1& Attachment, const FTransform& Grip, const FVector& Scale)
{
	// The client composes child = frame * part (child frame in the Local part's axes). The fit
	// calibrated the authored hand as hand.rot = part.rot * (Bind^-1 * Rest), so the Local part
	// frame equivalent on the independent mesh is the authored hand rotated by PartFromBone at
	// the authored hand's position. Grip is then the authored correction in the object's axes.
	FTransform PartWorld = HandWorld;
	PartWorld.SetRotation((HandWorld.GetRotation() * PartFromBone).GetNormalized());
	PartWorld.SetScale3D(FVector::OneVector);
	FTransform Seated = Grip * Attachment.PartRelative * PartWorld;
	Seated.SetScale3D(Scale);
	return Seated;
}
