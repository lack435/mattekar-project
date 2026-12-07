// The review's measure action (#4386): how the fitted hands sit against the Local hands, and how far
// each held item's grip is from the fitted fist, as the grips.json position that would seat it.
#include "AcCreatureReviewSession.h"
#include "AcCreaturePilotComponent.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrameDomain.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StaticMeshResources.h"

static TArray<TSharedPtr<FJsonValue>> MeasureVectorJson(const FVector& Vector)
{
	auto Round = [](double Value) { return MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Value * 100.0) / 100.0); };
	return {Round(Vector.X), Round(Vector.Y), Round(Vector.Z)};
}

static double MeasureRound(double Value)
{
	return FMath::RoundToDouble(Value * 100.0) / 100.0;
}

static FString MeasureError(const TCHAR* Text)
{
	return FString::Printf(TEXT("{\"error\":\"%s\"}"), Text);
}

/**
 * The middle of a held item along its longest axis: the centroid of the drawn vertices within a
 * tenth of its length of the centre, in ItemFrame's axes. That is where a bow or staff is held
 * (the Undead's bow grip was measured this way). False when no drawn mesh keeps CPU vertices.
 */
static bool ItemMidBandCentre(const AActor& Item, const FTransform& ItemFrame, FVector& OutCentre)
{
	TArray<FVector> Points;
	TInlineComponentArray<UStaticMeshComponent*> Components(&Item);
	for (const UStaticMeshComponent* Component : Components)
	{
		const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
		const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
		if (!Mesh || !Mesh->bAllowCPUAccess || !RenderData || RenderData->LODResources.IsEmpty() || !Component->IsVisible())
		{
			continue;
		}
		const FPositionVertexBuffer& Positions = RenderData->LODResources[0].VertexBuffers.PositionVertexBuffer;
		if (!Positions.GetVertexData()) { continue; }
		const FTransform& ToWorld = Component->GetComponentTransform();
		for (uint32 Index = 0; Index < Positions.GetNumVertices(); ++Index)
		{
			Points.Add(ItemFrame.InverseTransformPosition(ToWorld.TransformPosition(FVector(Positions.VertexPosition(Index)))));
		}
	}
	if (Points.IsEmpty()) { return false; }
	const FBox Box(Points);
	const FVector Size = Box.GetSize();
	const int32 Axis = Size.X >= Size.Y && Size.X >= Size.Z ? 0 : Size.Y >= Size.Z ? 1 : 2;
	const double Middle = Box.GetCenter()[Axis];
	const double HalfBand = 0.1 * Size[Axis];
	FVector Sum = FVector::ZeroVector;
	int32 Count = 0;
	for (const FVector& Point : Points)
	{
		if (FMath::Abs(Point[Axis] - Middle) <= HalfBand) { Sum += Point; ++Count; }
	}
	if (Count == 0) { return false; }
	OutCentre = Sum / Count;
	return true;
}

FString FAcCreatureReviewSession::Measure() const
{
	if (!Pilot.IsValid()) { return MeasureError(TEXT("No reviewed pilot")); }
	const UAcCreaturePilotComponent& Fitted = *Pilot;
	FAcCreaturePilotHandMeasure Hands[2];
	double SpreadError = 0;
	if (Fitted.LastPose.IsEmpty() || !Fitted.Fit.MeasureHands(Fitted.LastPose, Fitted.LastFitted, Hands, SpreadError))
	{
		return MeasureError(Fitted.Fit.IsRigid() ? TEXT("This rigid creature has no LeftHand and RightHand bones to measure")
			: TEXT("No fitted pose to measure yet; see status.message"));
	}
	// The fit works in the Local rig's unscaled space; the pilot draws it at the instance's scale.
	const double Scale = Fitted.GetComponentScale().X;
	const FTransform& CreatureToWorld = Fitted.GetComponentTransform();
	auto Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("object"), FString::Printf(TEXT("0x%08X"), Fitted.TargetObjectId));
	Root->SetStringField(TEXT("pose"), Fitted.bReviewFrozen ? TEXT("frozen") : TEXT("live"));
	TArray<TSharedPtr<FJsonValue>> HandJson;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		auto Hand = MakeShared<FJsonObject>();
		Hand->SetStringField(TEXT("side"), Side ? TEXT("right") : TEXT("left"));
		Hand->SetArrayField(TEXT("offset_cm"), MeasureVectorJson(Hands[Side].Offset * Scale));
		Hand->SetNumberField(TEXT("distance_cm"), MeasureRound(Hands[Side].Offset.Size() * Scale));
		Hand->SetNumberField(TEXT("rotation_deg"), MeasureRound(Hands[Side].RotationDegrees));
		HandJson.Add(MakeShared<FJsonValueObject>(Hand));
	}
	Root->SetArrayField(TEXT("hands"), HandJson);
	Root->SetNumberField(TEXT("spread_error_cm"), MeasureRound(SpreadError * Scale));

	TArray<TSharedPtr<FJsonValue>> ItemJson;
	const auto Frame = Fitted.Presentation.IsValid() ? Fitted.Presentation->GetPresentationFrame() : nullptr;
	if (Frame)
	{
		for (const FAcObjectAttachmentV1& Attachment : Fitted.bReviewFrozen ? Fitted.ReviewFrozenAttachments : Frame->Attachments)
		{
			int32 Side = 0, Bone = INDEX_NONE;
			FQuat PartFromBone;
			if (Attachment.ParentId != Fitted.TargetObjectId ||
				!Fitted.Fit.HandBasis(Attachment.ParentPart, Side, Bone, PartFromBone)) { continue; }
			// A frozen pose keeps its old attachments; one that has since left this hand is no longer
			// seated there (SeatAttachments skips it the same way), so it is not measured either.
			if (Fitted.bReviewFrozen && !Frame->Attachments.ContainsByPredicate([&](const FAcObjectAttachmentV1& Current)
				{ return Current.ObjectId == Attachment.ObjectId && Current.ParentId == Fitted.TargetObjectId &&
					Current.ParentPart == Attachment.ParentPart && Current.LocationId == Attachment.LocationId; })) { continue; }
			// An item SeatAttachments leaves on the retail hand part (a rigid creature's hand its grips.json does
			// not name) is not where these numbers would place it.
			if (!Fitted.SeatsHand(Side))
			{
				Root->SetStringField(TEXT("items_note"),
					TEXT("an item is not seated until the payload's grips.json names its hand; add an identity entry to measure it"));
				continue;
			}
			if (!Hands[Side].bHaveFist) { continue; }
			// The item frame before the grip correction, as AcSeatCreatureAttachment composes it.
			FTransform PartWorld = Fitted.GetBoneTransform(Bone);
			PartWorld.SetRotation((PartWorld.GetRotation() * PartFromBone).GetNormalized());
			PartWorld.SetScale3D(FVector::OneVector);
			const FTransform Uncorrected = Attachment.PartRelative * PartWorld;
			const FTransform& Grip = Fitted.Grips.Hand[Side];
			const FTransform Seated = Grip * Uncorrected;
			const FVector Fist = CreatureToWorld.TransformPosition(Hands[Side].FistCentre);
			const FVector FistInFrame = Uncorrected.InverseTransformPosition(Fist);
			auto Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("object"), FString::Printf(TEXT("0x%08X"), Attachment.ObjectId));
			Item->SetStringField(TEXT("side"), Side ? TEXT("right") : TEXT("left"));
			Item->SetNumberField(TEXT("location"), Attachment.LocationId);
			Item->SetArrayField(TEXT("grips_position"), MeasureVectorJson(Grip.GetTranslation()));
			// grips.json position T puts item point G (item axes) at F(T + R*G); solve for the fist.
			Item->SetArrayField(TEXT("fist_from_origin_cm"), MeasureVectorJson(Seated.InverseTransformPosition(Fist)));
			Item->SetArrayField(TEXT("origin_grip_position"), MeasureVectorJson(FistInFrame));
			const AActor* Child = Fitted.Mirror.IsValid() ? Fitted.Mirror->FindMirroredActor(Attachment.ObjectId) : nullptr;
			FVector Band = FVector::ZeroVector;
			if (Child && ItemMidBandCentre(*Child, Seated, Band))
			{
				Item->SetArrayField(TEXT("mid_band_cm"), MeasureVectorJson(Band));
				Item->SetArrayField(TEXT("fist_from_mid_band_cm"), MeasureVectorJson(Seated.InverseTransformPosition(Fist) - Band));
				Item->SetArrayField(TEXT("mid_band_grip_position"),
					MeasureVectorJson(FistInFrame - Grip.GetRotation().RotateVector(Band)));
			}
			ItemJson.Add(MakeShared<FJsonValueObject>(Item));
		}
	}
	Root->SetArrayField(TEXT("items"), ItemJson);
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Root, Writer);
	return Text;
}
