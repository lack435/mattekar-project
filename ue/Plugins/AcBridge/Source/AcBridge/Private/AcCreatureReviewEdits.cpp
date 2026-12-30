#include "AcCreatureReviewSession.h"
#include "AcCreaturePilotComponent.h"
#include "AcPresentationFrameDomain.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	TArray<TSharedPtr<FJsonValue>> VectorJson(const FVector& V)
	{
		return {MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)};
	}
	TSharedRef<FJsonObject> GripJson(const FTransform& T)
	{
		auto Json = MakeShared<FJsonObject>();
		Json->SetArrayField(TEXT("position"), VectorJson(T.GetTranslation()));
		const FQuat Q = T.GetRotation();
		Json->SetArrayField(TEXT("rotation"), {MakeShared<FJsonValueNumber>(Q.X), MakeShared<FJsonValueNumber>(Q.Y),
			MakeShared<FJsonValueNumber>(Q.Z), MakeShared<FJsonValueNumber>(Q.W)});
		return Json;
	}
	FString WriteJson(const TSharedRef<FJsonObject>& Json)
	{
		FString Text;
		FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
		return Text;
	}
}

double FAcCreatureReviewSession::GetValue(const FString& Property) const
{
	const FTransform& Grip = Edit.Grips.Hand[HandSide];
	const FRotator Rotation = Grip.Rotator();
	if (Property == TEXT("grip_x")) { return Grip.GetTranslation().X; }
	if (Property == TEXT("grip_y")) { return Grip.GetTranslation().Y; }
	if (Property == TEXT("grip_z")) { return Grip.GetTranslation().Z; }
	if (Property == TEXT("grip_pitch")) { return Rotation.Pitch; }
	if (Property == TEXT("grip_yaw")) { return Rotation.Yaw; }
	if (Property == TEXT("grip_roll")) { return Rotation.Roll; }
	if (Property == TEXT("hand_x")) { return Edit.Fit.HandOffset[HandSide].X; }
	if (Property == TEXT("hand_y")) { return Edit.Fit.HandOffset[HandSide].Y; }
	if (Property == TEXT("hand_z")) { return Edit.Fit.HandOffset[HandSide].Z; }
	if (Property == TEXT("elbow")) { return Edit.Fit.ElbowSwivelDegrees[HandSide]; }
	if (Property == TEXT("wrist_tilt")) { return HandSide ? 0.0 : Edit.Fit.LeftTiltDegrees; }
	if (Property == TEXT("exposure")) { return Exposure; }
	if (Property == TEXT("camera_yaw")) { return bFreeCamera ? FreeCameraRotation.Yaw : CameraYaw; }
	if (Property == TEXT("camera_pitch")) { return bFreeCamera ? FreeCameraRotation.Pitch : CameraPitch; }
	if (Property == TEXT("camera_speed")) { return CameraSpeed; }
	if (Property == TEXT("camera_x")) { return FreeCameraPosition.X; }
	if (Property == TEXT("camera_y")) { return FreeCameraPosition.Y; }
	if (Property == TEXT("camera_z")) { return FreeCameraPosition.Z; }
	if (Property == TEXT("camera_distance")) { return CameraDistance; }
	return 0;
}

bool FAcCreatureReviewSession::SetValue(const FString& Property, double Value)
{
	if (!IsOpen() || bCapturing || !FMath::IsFinite(Value)) { return false; }
	FTransform& Grip = Edit.Grips.Hand[HandSide];
	FVector Position = Grip.GetTranslation();
	FRotator Rotation = Grip.Rotator();
	const double Cm = FMath::Clamp(Value, -50.0, 50.0);
	const double Degrees = FMath::Clamp(Value, -180.0, 180.0);
	if (Property == TEXT("grip_x")) { Position.X = Cm; }
	else if (Property == TEXT("grip_y")) { Position.Y = Cm; }
	else if (Property == TEXT("grip_z")) { Position.Z = Cm; }
	else if (Property == TEXT("grip_pitch")) { Rotation.Pitch = FMath::Clamp(Value, -89.9, 89.9); }
	else if (Property == TEXT("grip_yaw")) { Rotation.Yaw = Degrees; }
	else if (Property == TEXT("grip_roll")) { Rotation.Roll = Degrees; }
	else if (Property == TEXT("hand_x")) { Edit.Fit.HandOffset[HandSide].X = Cm; }
	else if (Property == TEXT("hand_y")) { Edit.Fit.HandOffset[HandSide].Y = Cm; }
	else if (Property == TEXT("hand_z")) { Edit.Fit.HandOffset[HandSide].Z = Cm; }
	else if (Property == TEXT("elbow")) { Edit.Fit.ElbowSwivelDegrees[HandSide] = Degrees; }
	else if (Property == TEXT("wrist_tilt") && HandSide == 0) { Edit.Fit.LeftTiltDegrees = Degrees; }
	else if (Property == TEXT("exposure")) { SetExposure(Value); return true; }
	else if (Property == TEXT("camera_yaw")) { (bFreeCamera ? FreeCameraRotation.Yaw : CameraYaw) = Degrees; return true; }
	else if (Property == TEXT("camera_pitch")) { (bFreeCamera ? FreeCameraRotation.Pitch : CameraPitch) = FMath::Clamp(Value, -85.0, 85.0); return true; }
	else if (Property == TEXT("camera_distance") && !bFreeCamera) { CameraDistance = FMath::Clamp(Value, 30.0, 600.0); return true; }
	else if (Property == TEXT("camera_speed")) { CameraSpeed = FMath::Clamp(Value, 1.0, 2000.0); return true; }
	else if (Property == TEXT("camera_x") && bFreeCamera) { FreeCameraPosition.X = Value; return true; }
	else if (Property == TEXT("camera_y") && bFreeCamera) { FreeCameraPosition.Y = Value; return true; }
	else if (Property == TEXT("camera_z") && bFreeCamera) { FreeCameraPosition.Z = Value; return true; }
	else { return false; }
	Grip.SetTranslation(Position);
	Grip.SetRotation(Rotation.Quaternion());
	bBaseline = false;
	Apply();
	return true;
}

bool FAcCreatureReviewSession::AttachmentFrame(FTransform& OutFrame, uint32& OutItemId) const
{
	if (!Pilot.IsValid() || !Pilot->Presentation.IsValid()) { return false; }
	const auto Frame = Pilot->Presentation->GetPresentationFrame();
	if (!Frame) { return false; }
	for (const FAcObjectAttachmentV1& Attachment : Pilot->bReviewFrozen ? Pilot->ReviewFrozenAttachments : Frame->Attachments)
	{
		int32 Side = 0, Bone = INDEX_NONE;
		FQuat PartFromBone;
		if (Attachment.ParentId != Pilot->TargetObjectId ||
			!Pilot->Fit.HandBasis(Attachment.ParentPart, Side, Bone, PartFromBone) || Side != HandSide || !Pilot->SeatsHand(Side)) { continue; }
		FTransform PartWorld = Pilot->GetBoneTransform(Bone);
		PartWorld.SetRotation(PartWorld.GetRotation() * PartFromBone);
		PartWorld.SetScale3D(FVector::OneVector);
		OutFrame = Attachment.PartRelative * PartWorld;
		OutItemId = Attachment.ObjectId;
		return true;
	}
	return false;
}

bool FAcCreatureReviewSession::GetHandFrame(FTransform& OutFrame) const
{
	if (!Pilot.IsValid()) { return false; }
	OutFrame = Pilot->GetComponentTransform();
	OutFrame.SetLocation(Pilot->GetBoneLocation(HandSide ? TEXT("RightHand") : TEXT("LeftHand")));
	OutFrame.SetScale3D(FVector::OneVector);
	return true;
}

bool FAcCreatureReviewSession::GetHandle(FTransform& OutFrame) const
{
	if (bMoveHand) { return GetHandFrame(OutFrame); }
	uint32 ItemId = 0;
	if (!AttachmentFrame(OutFrame, ItemId)) { return false; }
	const auto& Current = bBaseline ? Baseline : Edit;
	OutFrame.SetLocation(OutFrame.TransformPosition(Current.Grips.Hand[HandSide].GetTranslation()));
	return true;
}

void FAcCreatureReviewSession::MoveHandle(const FVector& WorldDelta)
{
	if (!Pilot.IsValid() || WorldDelta.ContainsNaN()) { return; }
	FTransform Frame;
	if (!GetHandle(Frame)) { return; }
	const FVector LocalDelta = bMoveHand ? Pilot->GetComponentTransform().InverseTransformVector(WorldDelta)
		: Frame.InverseTransformVectorNoScale(WorldDelta);
	const FString Prefix = bMoveHand ? TEXT("hand_") : TEXT("grip_");
	SetValue(Prefix + TEXT("x"), GetValue(Prefix + TEXT("x")) + LocalDelta.X);
	SetValue(Prefix + TEXT("y"), GetValue(Prefix + TEXT("y")) + LocalDelta.Y);
	SetValue(Prefix + TEXT("z"), GetValue(Prefix + TEXT("z")) + LocalDelta.Z);
}

bool FAcCreatureReviewSession::PickMarker(const FVector& RayOrigin, const FVector& RayDirection)
{
	if (!Pilot.IsValid() || bCapturing) { return false; }
	FAcCreatureReviewSurfacePoint Point;
	if (!AcPickCreatureReviewSurface(*Pilot, RayOrigin, RayDirection, Point))
	{
		Message = TEXT("No creature surface under the cursor. Click the creature to mark its surface.");
		return false;
	}
	MarkerSurface = Point;
	bHaveMarker = true;
	bPointing = false;
	Message = FString::Printf(TEXT("Marked creature surface. Texture UV: %.5f, %.5f. Triangle %d."),
		Point.UV.X, Point.UV.Y, Point.Triangle);
	return true;
}

bool FAcCreatureReviewSession::GetMarker(FVector& OutWorldPosition) const
{
	if (!Pilot.IsValid() || !bHaveMarker) { return false; }
	return AcCreatureReviewSurfacePosition(*Pilot, MarkerSurface, OutWorldPosition);
}

FString FAcCreatureReviewSession::GetLabel() const
{
	if (bWaitingForPilot) { return FString::Printf(TEXT("Creature 0x%08X | waiting for it to return"), TargetObjectId); }
	if (!Pilot.IsValid()) { return TEXT("Creature review closed"); }
	FTransform Frame;
	uint32 ItemId = 0;
	AttachmentFrame(Frame, ItemId);
	return FString::Printf(TEXT("Creature 0x%08X | %s hand\nItem 0x%08X%s"), Pilot->TargetObjectId,
		HandSide ? TEXT("RIGHT") : TEXT("LEFT"), ItemId, ItemId ? TEXT("") : TEXT(" (empty)"));
}

FString FAcCreatureReviewSession::FormatEdits() const
{
	auto Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("kind"), TEXT("authored-creature-review-parameters"));
	Root->SetObjectField(TEXT("left_hand"), GripJson(Edit.Grips.Hand[0]));
	Root->SetObjectField(TEXT("right_hand"), GripJson(Edit.Grips.Hand[1]));
	// A complete fit-4 fit.json, so pasting it keeps the payload's pull-in and wrist limits.
	auto Fit = MakeShared<FJsonObject>();
	Fit->SetStringField(TEXT("format"), TEXT("mattekar-authored-creature-fit-4"));
	Fit->SetNumberField(TEXT("hand_pull_in"), Edit.Fit.HandPullIn);
	Fit->SetNumberField(TEXT("left_wrist_limit_degrees"), Edit.Fit.WristLimitDegrees[0]);
	Fit->SetNumberField(TEXT("right_wrist_limit_degrees"), Edit.Fit.WristLimitDegrees[1]);
	Fit->SetNumberField(TEXT("left_tilt_degrees"), Edit.Fit.LeftTiltDegrees);
	Fit->SetArrayField(TEXT("left_hand_offset"), VectorJson(Edit.Fit.HandOffset[0]));
	Fit->SetArrayField(TEXT("right_hand_offset"), VectorJson(Edit.Fit.HandOffset[1]));
	Fit->SetNumberField(TEXT("left_elbow_degrees"), Edit.Fit.ElbowSwivelDegrees[0]);
	Fit->SetNumberField(TEXT("right_elbow_degrees"), Edit.Fit.ElbowSwivelDegrees[1]);
	Root->SetObjectField(TEXT("fit"), Fit);
	return WriteJson(Root);
}

FString FAcCreatureReviewSession::CopyEdits()
{
	const FString Json = FormatEdits();
	FPlatformApplicationMisc::ClipboardCopy(*Json);
	Message = TEXT("Copied authored parameters. Paste to save; no sampled pose or Local attachment frame is included.");
	return Json;
}

FString FAcCreatureReviewSession::Status() const
{
	auto Json = MakeShared<FJsonObject>();
	AddInspectionStatus(*Json);
	AddClipStatus(*Json);
	Json->SetBoolField(TEXT("open"), IsOpen());
	Json->SetStringField(TEXT("label"), GetLabel());
	Json->SetStringField(TEXT("message"), Message);
	Json->SetBoolField(TEXT("frozen"), bFrozen);
	Json->SetStringField(TEXT("contrast_mode"), ContrastMode);
	Json->SetStringField(TEXT("contrast_legend"), ContrastLegend);
	Json->SetStringField(TEXT("camera_mode"), bFreeCamera ? TEXT("free") : bCameraActive ? TEXT("orbit") : TEXT("normal"));
	Json->SetBoolField(TEXT("baseline"), bBaseline);
	Json->SetStringField(TEXT("mode"), bMoveHand ? TEXT("hand") : TEXT("grip"));
	Json->SetNumberField(TEXT("side"), HandSide);
	Json->SetNumberField(TEXT("undo_count"), UndoStack.Num());
	auto Values = MakeShared<FJsonObject>();
	for (const TCHAR* Property : {TEXT("grip_x"), TEXT("grip_y"), TEXT("grip_z"), TEXT("grip_pitch"), TEXT("grip_yaw"), TEXT("grip_roll"),
		TEXT("hand_x"), TEXT("hand_y"), TEXT("hand_z"), TEXT("elbow"), TEXT("wrist_tilt"),
		TEXT("exposure"), TEXT("camera_yaw"), TEXT("camera_pitch"), TEXT("camera_distance"), TEXT("camera_speed"),
		TEXT("camera_x"), TEXT("camera_y"), TEXT("camera_z")})
	{
		Values->SetNumberField(Property, GetValue(Property));
	}
	Json->SetObjectField(TEXT("values"), Values);
	FVector Marker;
	if (GetMarker(Marker))
	{
		Json->SetArrayField(TEXT("marker_creature_cm"), VectorJson(Pilot->GetComponentTransform().InverseTransformPosition(Marker)));
		Json->SetArrayField(TEXT("marker_uv"), {MakeShared<FJsonValueNumber>(MarkerSurface.UV.X), MakeShared<FJsonValueNumber>(MarkerSurface.UV.Y)});
		Json->SetNumberField(TEXT("marker_triangle"), MarkerSurface.Triangle);
	}
	return WriteJson(Json);
}
