#include "AcCreaturePilotPayload.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static bool PilotNumbers(const TArray<TSharedPtr<FJsonValue>>& Row, int32 Start, TArray<double>& Out)
{
	Out.Reset();
	for (int32 Index = Start; Index < Row.Num(); ++Index)
	{
		double Number = 0;
		if (!Row[Index]->TryGetNumber(Number) || !FMath::IsFinite(Number)) { return false; }
		Out.Add(Number);
	}
	return true;
}

bool AcReadCreaturePilotPayload(const FString& Json, FAcRuntimeSkeletalMeshData& OutMesh, FString& OutError)
{
	OutMesh = {};
	OutError = TEXT("invalid authored pilot payload");
	TSharedPtr<FJsonObject> Root;
	if (Json.Len() > 32 * 1024 * 1024 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
	{ return false; }
	// Reject animation/Local compatibility fields, including unrecognized extensions.
	if (Root->Values.Num() != 4 || !Root->HasField(TEXT("format")) || !Root->HasField(TEXT("bones")) ||
		!Root->HasField(TEXT("vertices")) || !Root->HasField(TEXT("indices"))) { return false; }
	FString Format;
	if (!Root->TryGetStringField(TEXT("format"), Format) || Format != TEXT("mattekar-authored-creature-pilot-1")) { return false; }
	const TArray<TSharedPtr<FJsonValue>> *Bones = nullptr, *Vertices = nullptr, *Indices = nullptr;
	if (!Root->TryGetArrayField(TEXT("bones"), Bones) || !Root->TryGetArrayField(TEXT("vertices"), Vertices) ||
		!Root->TryGetArrayField(TEXT("indices"), Indices) || Bones->Num() < 1 || Bones->Num() > 256 ||
		Vertices->Num() < 3 || Vertices->Num() > 100000 || Indices->IsEmpty() || Indices->Num() > 600000 || Indices->Num() % 3 != 0)
	{ return false; }
	FAcRuntimeSkeletalMeshData Parsed;
	TSet<FName> Names;
	TArray<double> Values;
	for (const TSharedPtr<FJsonValue>& Item : *Bones)
	{
		const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
		FString Name;
		if (!Item->TryGetArray(Row) || Row->Num() != 9 || !(*Row)[0]->TryGetString(Name) ||
			Name.IsEmpty() || Name.Len() > 64 || Name.StartsWith(TEXT("Part")) ||
			!PilotNumbers(*Row, 1, Values)) { return false; }
		const FName BoneName(*Name);
		const double Parent = Values[0];
		if (Names.Contains(BoneName) || Parent != FMath::FloorToDouble(Parent) || Parent < -1 || Parent >= Parsed.Bones.Num() ||
			(Parsed.Bones.IsEmpty() ? Parent != -1 : Parent < 0)) { return false; }
		const FQuat Rotation(Values[4], Values[5], Values[6], Values[7]);
		const FVector Position(Values[1], Values[2], Values[3]);
		if (FMath::Abs(Rotation.SizeSquared()-1) > 0.001 || Position.GetAbsMax() > 10000) { return false; }
		Parsed.Bones.Add({BoneName, static_cast<int32>(Parent), FTransform(Rotation.GetNormalized(), Position)});
		Names.Add(BoneName);
	}
	// A row may carry a 21st value, the vertex's fur sway weight (0 holds still, 1 moves freely with
	// the wind); every row then does. It rides the vertex colour's red channel to the material.
	int32 Columns = 0;
	for (const TSharedPtr<FJsonValue>& Item : *Vertices)
	{
		const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
		if (!Item->TryGetArray(Row) || (Row->Num() != 20 && Row->Num() != 21) || (Columns && Row->Num() != Columns) ||
			!PilotNumbers(*Row, 0, Values)) { return false; }
		Columns = Row->Num();
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(Values[0],Values[1],Values[2]);
		Vertex.TangentZ = FVector3f(Values[3],Values[4],Values[5]);
		Vertex.TangentX = FVector3f(Values[6],Values[7],Values[8]);
		Vertex.TangentSign = Values[9]; Vertex.UV = FVector2f(Values[10],Values[11]);
		if (Vertex.Position.GetAbsMax() > 10000 || !FMath::IsNearlyEqual(Vertex.TangentZ.SizeSquared(),1.0f,0.01f) ||
			!FMath::IsNearlyEqual(Vertex.TangentX.SizeSquared(),1.0f,0.01f) || FMath::Abs(Vertex.TangentSign) != 1) { return false; }
		double Sum = 0;
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			const double Bone = Values[12+Influence], Weight = Values[16+Influence];
			if (Bone != FMath::FloorToDouble(Bone) || Bone < 0 || Bone >= Parsed.Bones.Num() || Weight < 0 || Weight > 1) { return false; }
			if (Influence == 0) { Vertex.BoneIndex = static_cast<uint16>(Bone); }
			else { Vertex.AdditionalBoneIndices[Influence-1] = static_cast<uint16>(Bone); }
			Vertex.BoneWeights[Influence] = Weight; Sum += Weight;
		}
		if (!FMath::IsNearlyEqual(Sum, 1.0, 0.00001)) { return false; }
		if (Columns == 21)
		{
			if (Values[20] < 0 || Values[20] > 1) { return false; }
			Vertex.Color = FColor(static_cast<uint8>(FMath::RoundToInt32(Values[20] * 255.0)), 0, 0, 255);
		}
		Parsed.Vertices.Add(Vertex);
	}
	for (const TSharedPtr<FJsonValue>& Item : *Indices)
	{
		double Index = 0;
		if (!Item->TryGetNumber(Index) || !FMath::IsFinite(Index) || Index != FMath::FloorToDouble(Index) || Index < 0 || Index >= Parsed.Vertices.Num()) { return false; }
		Parsed.Indices.Add(static_cast<uint32>(Index));
	}
	Parsed.bVertexColors = Columns == 21;
	OutMesh = MoveTemp(Parsed); OutError.Reset();
	return true;
}
