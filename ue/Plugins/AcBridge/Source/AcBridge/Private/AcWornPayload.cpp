#include "AcWornGarments.h"

#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotPayload.h"
#include "Algo/Compare.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// A payload's files, read off the game thread: its levels, maps, reference widths and the shape a man's body wears it in.

// One level's reshaped vertices over Level: {"vertices": <Level's count>, "moved": [[index, position, normal, tangent]]}.
static bool AcWornReadMoved(const FJsonObject& Shape, const TCHAR* Field, const FAcRuntimeSkeletalMeshData& Level,
	FAcRuntimeSkeletalMeshData& OutLevel)
{
	const TSharedPtr<FJsonObject>* Row = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Moved = nullptr;
	int32 Count = 0;
	if (!Shape.TryGetObjectField(Field, Row) || !(*Row)->TryGetNumberField(TEXT("vertices"), Count) ||
		Count != Level.Vertices.Num() || !(*Row)->TryGetArrayField(TEXT("moved"), Moved))
	{
		return false;
	}
	OutLevel = Level;
	for (const TSharedPtr<FJsonValue>& Item : *Moved)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		double Numbers[10] = {};
		if (!Item || !Item->TryGetArray(Values) || Values->Num() != UE_ARRAY_COUNT(Numbers))
		{
			return false;
		}
		for (int32 Index = 0; Index < Values->Num(); ++Index)
		{
			if (!(*Values)[Index] || !(*Values)[Index]->TryGetNumber(Numbers[Index]) || !FMath::IsFinite(Numbers[Index]) ||
				FMath::Abs(Numbers[Index]) > 100000.0)
			{
				return false;
			}
		}
		const int32 VertexIndex = static_cast<int32>(Numbers[0]);
		if (Numbers[0] != VertexIndex || !OutLevel.Vertices.IsValidIndex(VertexIndex))
		{
			return false;
		}
		FAcRuntimeSkinnedVertex& Vertex = OutLevel.Vertices[VertexIndex];
		Vertex.Position = FVector3f(Numbers[1], Numbers[2], Numbers[3]);
		Vertex.TangentZ = FVector3f(Numbers[4], Numbers[5], Numbers[6]);
		Vertex.TangentX = FVector3f(Numbers[7], Numbers[8], Numbers[9]);
		if (!FMath::IsNearlyEqual(Vertex.TangentZ.SizeSquared(), 1.0f, 0.01f) ||
			!FMath::IsNearlyEqual(Vertex.TangentX.SizeSquared(), 1.0f, 0.01f))
		{
			return false;
		}
	}
	return true;
}

bool FAcWornShape::IsFor(uint32 SetupId, TConstArrayView<uint32> PartGfx) const
{
	return Setups.Contains(SetupId) && !Unless.ContainsByPredicate([PartGfx](const TPair<int32, uint32>& Entry)
	{
		return PartGfx.IsValidIndex(Entry.Key) && PartGfx[Entry.Key] == Entry.Value;
	});
}

bool AcWornGarments::ReadShape(const FString& Json, const FAcRuntimeSkeletalMeshData& Mesh,
	const FAcRuntimeSkeletalMeshData* Coarse, FAcWornShape& Out, FString& OutError)
{
	Out = FAcWornShape();
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Setups = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Unless = nullptr;
	double Version = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root ||
		!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
		!Root->TryGetArrayField(TEXT("setups"), Setups) || Setups->IsEmpty() ||
		!Root->TryGetArrayField(TEXT("unless"), Unless))
	{
		OutError = TEXT("needs version 1, a setups array and an unless array");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Setups)
	{
		FString Text;
		uint32 SetupId = 0;
		if (!Value || !Value->TryGetString(Text) || !ParseId(Text, 0x02, SetupId))
		{
			OutError = TEXT("each setup must be \"0x02xxxxxx\"");
			return false;
		}
		Out.Setups.Add(SetupId);
	}
	for (const TSharedPtr<FJsonValue>& Value : *Unless)
	{
		const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
		int32 Part = INDEX_NONE;
		FString Text;
		uint32 GfxObj = 0;
		if (!Value || !Value->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Part) || Part < 0 ||
			!(*Pair)[1]->TryGetString(Text) || !ParseId(Text, 0x01, GfxObj))
		{
			OutError = TEXT("each unless entry must be [part, \"0x01xxxxxx\"]");
			return false;
		}
		Out.Unless.Add({Part, GfxObj});
	}
	if (!AcWornReadMoved(*Root, TEXT("mesh"), Mesh, Out.Mesh) ||
		(Coarse && !AcWornReadMoved(*Root, TEXT("coarse"), *Coarse, Out.Coarse.Emplace())))
	{
		OutError = TEXT("does not match its mesh.json levels");
		return false;
	}
	return true;
}

void UAcWornGarments::ReadPayload(const FString& Directory, FPayloadRead& Out)
{
	FString Json;
	FPayload& Payload = Out.Payload;
	if (!FFileHelper::LoadFileToString(Json, *FPaths::Combine(Directory, TEXT("mesh.json"))))
	{
		Out.Error = TEXT("cannot read mesh.json");
		return;
	}
	if (!AcReadCreaturePilotPayload(Json, Payload.Mesh, Out.Error) ||
		!AcReadCreaturePilotMaterialMaps(Directory, Out.Maps, Out.Error) || !AcPrepareCreaturePilotMaterialMaps(Out.Maps, Out.Error))
	{
		return;
	}
	Out.Error.Reset();
	Payload.Surface = MakeShared<const FAcCreaturePilotSurface>(FAcCreaturePilotSurface::Measure(Payload.Mesh, {}));
	for (const FAcRuntimeSkeletalBone& Bone : Payload.Mesh.Bones)
	{
		Payload.Rest.Add(Bone.ParentIndex >= 0 ? Bone.Pose * Payload.Rest[Bone.ParentIndex] : Bone.Pose);
	}
	// An optional coarser level, drawn far away: the same bones, unwrap and maps with fewer triangles.
	const FString CoarsePath = FPaths::Combine(Directory, TEXT("lod1"), TEXT("mesh.json"));
	FAcRuntimeSkeletalMeshData Coarse;
	FString Error;
	if (FPaths::FileExists(CoarsePath))
	{
		const bool bRead = FFileHelper::LoadFileToString(Json, *CoarsePath) && AcReadCreaturePilotPayload(Json, Coarse, Error);
		const bool bSameBones = bRead && Coarse.Bones.Num() == Payload.Mesh.Bones.Num() &&
			Algo::Compare(Coarse.Bones, Payload.Mesh.Bones, [](const FAcRuntimeSkeletalBone& Left, const FAcRuntimeSkeletalBone& Right)
			{
				return Left.Name == Right.Name && Left.ParentIndex == Right.ParentIndex;
			});
		if (bSameBones)
		{
			Payload.Coarse = MoveTemp(Coarse);
		}
		else
		{
			Out.Warnings.Add(FString::Printf(TEXT("AC_WORN garment %s draws its detail level everywhere: lod1 %s"),
				*Directory, bRead ? TEXT("has other bones") : *Error));
		}
	}
	// Optional: the retail part widths of the body it was made on, which widening on other bodies compares to (#4892).
	const FString WidthsPath = FPaths::Combine(Directory, TEXT("widths.json"));
	Error = TEXT("cannot be read");
	if (FPaths::FileExists(WidthsPath) &&
		!(FFileHelper::LoadFileToString(Json, *WidthsPath) && AcWornGarments::ReadWidths(Json, Payload.ReferenceWidths, Error)))
	{
		Out.Warnings.Add(FString::Printf(TEXT("AC_WORN garment %s does not widen to other bodies: widths.json %s"),
			*Directory, *Error));
		Payload.ReferenceWidths.Reset();
	}
	// Optional: the shape a man's body wears it in (#4940).
	const FString MalePath = FPaths::Combine(Directory, TEXT("male.json"));
	Error = TEXT("cannot be read");
	FAcWornShape Male;
	if (FPaths::FileExists(MalePath))
	{
		if (FFileHelper::LoadFileToString(Json, *MalePath) &&
			AcWornGarments::ReadShape(Json, Payload.Mesh, Payload.Coarse.GetPtrOrNull(), Male, Error))
		{
			Payload.Male = MoveTemp(Male);
		}
		else
		{
			Out.Warnings.Add(FString::Printf(TEXT("AC_WORN garment %s has one shape for every body: male.json %s"),
				*Directory, *Error));
		}
	}
}
