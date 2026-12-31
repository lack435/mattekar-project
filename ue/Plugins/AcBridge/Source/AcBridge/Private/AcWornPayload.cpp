#include "AcWornGarments.h"

#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotPayload.h"
#include "Algo/AnyOf.h"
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

// Coarser levels a garment may carry, as many as the comfort thresholds step through (AcCharacterLod::ScreenSizes).
static constexpr int32 AcWornCoarserLevels = 3;

static bool AcWornDrawsAny(TConstArrayView<TPair<int32, uint32>> Pairs, TConstArrayView<uint32> PartGfx)
{
	return Algo::AnyOf(Pairs, [PartGfx](const TPair<int32, uint32>& Entry)
	{
		return PartGfx.IsValidIndex(Entry.Key) && PartGfx[Entry.Key] == Entry.Value;
	});
}

bool FAcWornShape::IsFor(uint32 SetupId, TConstArrayView<uint32> PartGfx) const
{
	return (Setups.Contains(SetupId) || AcWornDrawsAny(Cuts, PartGfx)) && !AcWornDrawsAny(Unless, PartGfx);
}

// [[part, "0x01xxxxxx"], ...]
static bool AcWornReadPairs(const TArray<TSharedPtr<FJsonValue>>& Values, TArray<TPair<int32, uint32>>& Out)
{
	for (const TSharedPtr<FJsonValue>& Value : Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
		int32 Part = INDEX_NONE;
		FString Text;
		uint32 GfxObj = 0;
		if (!Value || !Value->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Part) || Part < 0 ||
			!(*Pair)[1]->TryGetString(Text) || !AcWornGarments::ParseId(Text, 0x01, GfxObj))
		{
			return false;
		}
		Out.Add({Part, GfxObj});
	}
	return true;
}

bool AcWornGarments::ReadMail(const FString& Json, float& OutUvCm, FString& OutError)
{
	OutUvCm = 0.0f;
	TSharedPtr<FJsonObject> Root;
	double Version = 0, UvCm = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root ||
		!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
		!Root->TryGetNumberField(TEXT("uv_cm"), UvCm) || !(UvCm > 1.0 && UvCm < 10000.0))
	{
		OutError = TEXT("needs version 1 and uv_cm, the unwrap's size in cm");
		return false;
	}
	OutUvCm = static_cast<float>(UvCm);
	return true;
}

bool AcWornGarments::ReadShape(const FString& Json, const FAcRuntimeSkeletalMeshData& Mesh,
	TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser, FAcWornShape& Out, FString& OutError)
{
	Out = FAcWornShape();
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Setups = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Unless = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Cuts = nullptr;
	double Version = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root ||
		!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
		!Root->TryGetArrayField(TEXT("setups"), Setups) || !Root->TryGetArrayField(TEXT("unless"), Unless) ||
		(Root->HasField(TEXT("cuts")) && !Root->TryGetArrayField(TEXT("cuts"), Cuts)) ||
		(Setups->IsEmpty() && (!Cuts || Cuts->IsEmpty())))
	{
		OutError = TEXT("needs version 1, a setups array and an unless array, and a body named by setups or cuts");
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
	if (!AcWornReadPairs(*Unless, Out.Unless) || (Cuts && !AcWornReadPairs(*Cuts, Out.Cuts)))
	{
		OutError = TEXT("each unless and cuts entry must be [part, \"0x01xxxxxx\"]");
		return false;
	}
	const TSharedPtr<FJsonObject>* HingeAt = nullptr;
	bool bHingeAt = !Root->HasField(TEXT("at")) || Root->TryGetObjectField(TEXT("at"), HingeAt);
	if (HingeAt)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*HingeAt)->Values)
		{
			const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
			FVector At = FVector::ZeroVector;
			bHingeAt = bHingeAt && Entry.Value && Entry.Value->TryGetArray(Row) && Row->Num() == 3 && (*Row)[0]->TryGetNumber(At.X) &&
				(*Row)[1]->TryGetNumber(At.Y) && (*Row)[2]->TryGetNumber(At.Z);
			Out.HingeAt.Add(FName(*Entry.Key), At);
		}
	}
	if (!bHingeAt)
	{
		OutError = TEXT("each entry of at must be a hinge bone's [x, y, z]");
		return false;
	}
	bool bMatches = AcWornReadMoved(*Root, TEXT("mesh"), Mesh, Out.Mesh);
	for (int32 Level = 0; bMatches && Level < Coarser.Num(); ++Level)
	{
		const FString Field = Level == 0 ? FString(TEXT("coarse")) : FString::Printf(TEXT("lod%d"), Level + 1);
		if (Level > 0 && !Root->HasField(Field))
		{
			break;
		}
		bMatches = AcWornReadMoved(*Root, *Field, Coarser[Level], Out.Coarser.AddDefaulted_GetRef());
	}
	if (!bMatches)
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
	// Optional coarser levels, drawn far away: the same bones, unwrap and maps with fewer triangles.
	FString Error;
	for (int32 Level = 1; Level <= AcWornCoarserLevels; ++Level)
	{
		const FString LevelPath = FPaths::Combine(Directory, FString::Printf(TEXT("lod%d"), Level), TEXT("mesh.json"));
		if (!FPaths::FileExists(LevelPath))
		{
			break;
		}
		FAcRuntimeSkeletalMeshData Coarse;
		const bool bRead = FFileHelper::LoadFileToString(Json, *LevelPath) && AcReadCreaturePilotPayload(Json, Coarse, Error);
		const bool bSameBones = bRead && Coarse.Bones.Num() == Payload.Mesh.Bones.Num() &&
			Algo::Compare(Coarse.Bones, Payload.Mesh.Bones, [](const FAcRuntimeSkeletalBone& Left, const FAcRuntimeSkeletalBone& Right)
			{
				return Left.Name == Right.Name && Left.ParentIndex == Right.ParentIndex;
			});
		if (!bSameBones)
		{
			Out.Warnings.Add(FString::Printf(TEXT("AC_WORN garment %s draws its level %d from there on: lod%d %s"),
				*Directory, Level - 1, Level, bRead ? TEXT("has other bones") : *Error));
			break;
		}
		Payload.Coarser.Add(MoveTemp(Coarse));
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
	// Optional: the stiff plates that hang from hinges at the belt (#4486).
	const FString HingesPath = FPaths::Combine(Directory, TEXT("hinges.json"));
	Error = TEXT("cannot be read");
	if (FPaths::FileExists(HingesPath) &&
		!(FFileHelper::LoadFileToString(Json, *HingesPath) && AcWornGarments::ReadHinges(Json, Payload.Mesh, Payload.Hinges, Error)))
	{
		Out.Warnings.Add(FString::Printf(TEXT("AC_WORN garment %s draws its plates without hinges: hinges.json %s"), *Directory, *Error));
	}
	// Optional: how the shared mail lies along its unwrap (#4485).
	const FString MailPath = FPaths::Combine(Directory, TEXT("mail.json"));
	Error = TEXT("cannot be read");
	if (FPaths::FileExists(MailPath) &&
		!(FFileHelper::LoadFileToString(Json, *MailPath) && AcWornGarments::ReadMail(Json, Payload.MailUvCm, Error)))
	{
		Out.Warnings.Add(FString::Printf(TEXT("AC_WORN garment %s has its mail projected: mail.json %s"), *Directory, *Error));
	}
	// Optional: the shapes other bodies wear it in (#4940), the other sex's and a broad heritage's (a Lugian).
	for (const TCHAR* Name : {TEXT("male.json"), TEXT("broad.json")})
	{
		const FString ShapePath = FPaths::Combine(Directory, Name);
		if (!FPaths::FileExists(ShapePath))
		{
			continue;
		}
		Error = TEXT("cannot be read");
		FAcWornShape Shape;
		if (FFileHelper::LoadFileToString(Json, *ShapePath) &&
			AcWornGarments::ReadShape(Json, Payload.Mesh, Payload.Coarser, Shape, Error))
		{
			Payload.Shapes.Add(MoveTemp(Shape));
		}
		else
		{
			Out.Warnings.Add(FString::Printf(TEXT("AC_WORN garment %s has no shape of its own for the bodies %s is for: it %s"),
				*Directory, Name, *Error));
		}
	}
}
