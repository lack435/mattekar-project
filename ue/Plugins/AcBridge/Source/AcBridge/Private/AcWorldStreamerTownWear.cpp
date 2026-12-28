#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcWorldStreamerTurfDials.h"
#include "AcBiomeArtifactBinary.h"
#include "AcBridgeLog.h"
#include "AcCharacterSceneClearing.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldSet.h"
#include "Engine/StaticMesh.h"
#include "MattekarMeshRepresentation.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcFrameMath.h"

void UAcWorldStreamer::LoadTownWear()
{
	TownWearZeroTexture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
	State().WorldTierRoot = AcWorldSet::GetTierRoot();
	MattekarMeshRepresentation::SetMeshRepresentationShippedCacheDirectoryOverride(
		State().WorldTierRoot.IsEmpty() ? FString() : State().WorldTierRoot / TEXT("MeshRepCache"));
	State().TownWearTextures.Reset();
	TownWearTextureRoots.Reset();
	if (State().WorldTierRoot.IsEmpty())
	{
		State().TownWear.Reset();
		return;
	}
	FString Error;
	State().TownWear = FAcTownWearArtifact::OpenFile(State().WorldTierRoot / TEXT("BiomeTownWear/acbw_0000_255.acbw"), Error);
	if (!State().TownWear)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("[town wear] no BiomeTownWear tier; terrain and planting neutral: %s"),
			Error.IsEmpty() ? TEXT("not installed") : *Error);
		return;
	}
	UE_LOG(LogAcWorldStream, Display, TEXT("[town wear] accepted ACBW %s, %d towns, %d failed (neutral)"),
		*BytesToHex(State().TownWear->GetIdentity().Bytes.GetData(), 32).ToLower(), State().TownWear->Num(), State().TownWear->NumFailed());
}

void UAcWorldStreamer::AddUncoveredFootprint(FAcPendingSceneBuild& Pending, const FAcScenePlacement& Placement,
	const UStaticMesh& Mesh)
{
	const FBox Bounds = Mesh.GetBoundingBox();
	const FQuat Rotation(Placement.AcRot.X, -Placement.AcRot.Y, Placement.AcRot.Z, -Placement.AcRot.W);
	const FTransform Transform(Rotation, FVector(Placement.AcPos.X, -Placement.AcPos.Y, 0.0) * AcUtil::AcToUe, FVector(Placement.Scale));
	FAcCharacterSceneClearing Footprint;
	if (Rotation.GetUpVector().Z > 0.99)
	{
		Footprint.Figure = FVector2D(Transform.TransformPosition(Bounds.GetCenter()));
		Footprint.Ahead = FVector2D(Rotation.GetForwardVector()).GetSafeNormal();
		Footprint.HalfSize = FVector2D(Bounds.GetExtent()) * Placement.Scale;
	}
	else
	{
		const FBox Tilted = Bounds.TransformBy(Transform);
		Footprint.Figure = FVector2D(Tilted.GetCenter());
		Footprint.HalfSize = FVector2D(Tilted.GetExtent());
	}
	constexpr double BlockCm = static_cast<double>(AcUtil::AcLandblockMeters) * AcUtil::AcToUe;
	for (int32 Next = 0; Next < 9; ++Next)
	{
		FAcCharacterSceneClearing Moved = Footprint;
		Moved.Figure -= FVector2D(Next / 3 - 1, 1 - Next % 3) * BlockCm;
		if (Next != 4 && Moved.TouchesLandblock())
		{
			Pending.Footprints.Add(Footprint);
			return;
		}
	}
}

void UAcWorldStreamer::AppendUncoveredFootprints(uint32 Word, TArray<FAcCharacterSceneClearing>& OutClearings) const
{
	if (State().UncoveredFootprints.IsEmpty())
	{
		return;
	}
	constexpr double BlockCm = static_cast<double>(AcUtil::AcLandblockMeters) * AcUtil::AcToUe;
	const int32 X = static_cast<int32>(Word >> 8), Y = static_cast<int32>(Word & 0xFF);
	for (int32 NearX = FMath::Max(X - 1, 0); NearX <= FMath::Min(X + 1, 0xFF); ++NearX)
	{
		for (int32 NearY = FMath::Max(Y - 1, 0); NearY <= FMath::Min(Y + 1, 0xFF); ++NearY)
		{
			const uint32 Near = static_cast<uint32>((NearX << 8) | NearY);
			const TArray<FAcCharacterSceneClearing>* Footprints = Near != Word ? State().UncoveredFootprints.Find(Near) : nullptr;
			if (!Footprints || AcWorldSet::CoversLandblock(Near))
			{
				continue;
			}
			for (FAcCharacterSceneClearing Footprint : *Footprints)
			{
				Footprint.Figure += FVector2D(NearX - X, Y - NearY) * BlockCm;
				if (Footprint.TouchesLandblock())
				{
					OutClearings.Add(Footprint);
				}
			}
		}
	}
}

float UAcWorldStreamer::SampleTownWear(uint32 Word, double Xcm, double Ycm) const
{
	return State().TownWear && AcWorldSet::CoversLandblock(Word) ? State().TownWear->Sample(Word, Xcm, Ycm) : 0;
}

FAcBiomeDigest UAcWorldStreamer::GetTownWearIdentity() const
{
	return State().TownWear ? State().TownWear->GetIdentity() : FAcBiomeDigest{};
}

void UAcWorldStreamer::BindTownWear(UMaterialInstanceDynamic* Material, uint32 Word)
{
	if (!Material) { return; }
	const bool bCovered = AcWorldSet::CoversLandblock(Word);
	UTexture2D* Texture = bCovered ? State().TownWearTextures.FindRef(Word) : nullptr;
	const auto* Block = State().TownWear && bCovered ? State().TownWear->Find(Word) : nullptr;
	if (!Texture && Block && !Block->Status && !Block->Pixels.IsEmpty())
	{
		Texture = AcWorldStreamerPrivate::MakeControlTexture(FAcTownWearArtifact::Side,
			Block->Pixels.GetData(), 1, false);
		if (Texture) { State().TownWearTextures.Add(Word, Texture); TownWearTextureRoots.Add(Texture); }
	}
	Material->SetTextureParameterValue(TEXT("TownWear"), Texture ? Texture : TownWearZeroTexture.Get());
	Material->SetScalarParameterValue(TEXT("TownWearStrength"), Texture ? AcWorldStreamerTurf::TrafficWear() : 0.0f);
	Material->SetVectorParameterValue(TEXT("TownWearScale"), FLinearColor(1.0f / 19200, -1.0f / 19200, 0, 0));
	Material->SetVectorParameterValue(TEXT("TownWearOffset"), FLinearColor(-float(Word >> 8), -float(Word & 255), 0, 0));
}

void UAcWorldStreamer::PruneTownWear(const TSet<uint32>& KeepWords)
{
	for (auto It = State().TownWearTextures.CreateIterator(); It; ++It)
	{
		if (!KeepWords.Contains(It.Key())) { It.RemoveCurrent(); }
	}
	TownWearTextureRoots.Reset();
	for (const auto& Pair : State().TownWearTextures) { TownWearTextureRoots.Add(Pair.Value); }
}
