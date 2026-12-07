#include "AcCreaturePilotBoneMap.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool AcReadCreaturePilotBoneMap(const FString& Json, TConstArrayView<FAcRuntimeSkeletalBone> Bones,
	FAcCreaturePilotBoneMap& OutMap, FString& OutError)
{
	TSharedPtr<FJsonObject> Root;
	FString Format;
	double LocalParts = 0;
	const TSharedPtr<FJsonObject>* BoneParts = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root ||
		!Root->TryGetStringField(TEXT("format"),Format))
	{ OutError = TEXT("bones.json needs a format"); return false; }
	// bones-2 adds keep_parts_attached (a bool), bones-3 twist_shares too; bones-1 keeps the three fields it always had.
	int32 Version = 0;
	for (int32 Candidate = 1; Candidate <= 3; ++Candidate)
	{
		if (Format == FString::Printf(TEXT("mattekar-authored-creature-bones-%d"),Candidate)) { Version = Candidate; }
	}
	bool bKeepPartsAttached = false;
	const TSharedPtr<FJsonObject>* TwistShares = nullptr;
	if (Version == 0 || Root->Values.Num() != 2 + Version ||
		// A JSON boolean, strictly: TryGetBoolField would read a number as one too.
		(Version >= 2 && (!Root->HasTypedField<EJson::Boolean>(TEXT("keep_parts_attached")) ||
			!Root->TryGetBoolField(TEXT("keep_parts_attached"),bKeepPartsAttached))) ||
		(Version >= 3 && !Root->TryGetObjectField(TEXT("twist_shares"),TwistShares)) ||
		!Root->TryGetNumberField(TEXT("local_parts"),LocalParts) || LocalParts != FMath::FloorToDouble(LocalParts) ||
		LocalParts < 1 || LocalParts > 64 || !Root->TryGetObjectField(TEXT("bones"),BoneParts))
	{
		OutError = TEXT("bones.json needs format, local_parts (1-64), a bones object and, for bones-2 and later, keep_parts_attached "
			"(and for bones-3 a twist_shares object)");
		return false;
	}
	if ((*BoneParts)->Values.Num() != Bones.Num())
	{ OutError = TEXT("bones.json must name every authored bone exactly once"); return false; }
	FAcCreaturePilotBoneMap Parsed;
	Parsed.LocalParts = static_cast<int32>(LocalParts);
	Parsed.bKeepPartsAttached = bKeepPartsAttached;
	for (const FAcRuntimeSkeletalBone& Bone : Bones)
	{
		double Part = -1;
		if (!(*BoneParts)->TryGetNumberField(Bone.Name.ToString(),Part) || Part != FMath::FloorToDouble(Part) ||
			Part < 0 || Part >= Parsed.LocalParts)
		{ OutError = FString::Printf(TEXT("bones.json has no valid Local part for %s"),*Bone.Name.ToString()); return false; }
		Parsed.PartOfBone.Add(static_cast<int32>(Part));
	}
	if (TwistShares)
	{
		// Each named bone is an authored bone, sharing more than none and at most all of its child's twist. Which child
		// carries the twist (one on another part) the fit settles, as it holds the hierarchy it poses.
		Parsed.TwistShareOfBone.Init(0.0, Bones.Num());
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*TwistShares)->Values)
		{
			const int32 Bone = Bones.IndexOfByPredicate([&Entry](const FAcRuntimeSkeletalBone& Each) { return Each.Name.ToString() == Entry.Key; });
			double Share = 0;
			if (Bone == INDEX_NONE || !Entry.Value.IsValid() || Entry.Value->Type != EJson::Number ||
				!Entry.Value->TryGetNumber(Share) || !(Share > 0.0 && Share <= 1.0))
			{ OutError = FString::Printf(TEXT("bones.json twist_shares needs an authored bone and a share in (0, 1] for %s"),*Entry.Key); return false; }
			Parsed.TwistShareOfBone[Bone] = Share;
		}
	}
	OutMap = MoveTemp(Parsed);
	return true;
}

bool AcLoadCreaturePilotBoneMap(const FString& Directory, TConstArrayView<FAcRuntimeSkeletalBone> Bones,
	TOptional<FAcCreaturePilotBoneMap>& OutMap, FString& OutError)
{
	OutMap.Reset();
	const FString Path = FPaths::Combine(Directory,TEXT("bones.json"));
	if (!FPaths::FileExists(Path)) { return true; }
	FString Json;
	FAcCreaturePilotBoneMap Map;
	if (!FFileHelper::LoadFileToString(Json,*Path) || !AcReadCreaturePilotBoneMap(Json,Bones,Map,OutError))
	{ OutError = FString::Printf(TEXT("authored bones.json rejected: %s"),*OutError); return false; }
	OutMap = MoveTemp(Map);
	return true;
}
