#include "AcCreatureReviewSession.h"
#include "AcCreaturePilotComponent.h"
#include "Dom/JsonObject.h"

int32 FAcCreatureReviewSession::FrameCount() const
{
	return Pilot.IsValid() ? Pilot->ReviewPlayback.Num() : 0;
}

int32 FAcCreatureReviewSession::FrameIndex() const
{
	return Pilot.IsValid() ? Pilot->ReviewPlayback.Index() : INDEX_NONE;
}

bool FAcCreatureReviewSession::Playback(const FString& Action, double Value)
{
	if (!Pilot.IsValid() || bCapturing || !FMath::IsFinite(Value)) { return false; }
	auto& Timeline = Pilot->ReviewPlayback;
	if (Action == TEXT("live"))
	{
		SetFrozen(false);
		ClearClip();
		Message = TEXT("Live presentation; recording up to 600 samples at 30 Hz in memory.");
		return true;
	}
	if (Timeline.Num() == 0) { Message = TEXT("No recorded samples yet. Return to live presentation first."); return false; }
	if (Action == TEXT("pause")) { Timeline.Seek(Timeline.IsLive() ? Timeline.Num() - 1 : Timeline.Index()); }
	else if (Action == TEXT("play")) { Timeline.Play(); }
	else if (Action == TEXT("seek")) { Timeline.Seek(static_cast<int32>(FMath::Clamp(Value, 0.0, double(Timeline.Num() - 1)))); }
	else if (Action == TEXT("step"))
	{
		const int32 Start = Timeline.IsLive() ? Timeline.Num() - 1 : Timeline.Index();
		Timeline.Seek(Start + static_cast<int32>(FMath::Clamp(Value, -double(Timeline.Num()), double(Timeline.Num()))));
	}
	else { return false; }
	if (const auto* Selected = Timeline.Selected())
	{
		bFrozen = Pilot->bReviewFrozen = true;
		Pilot->ReviewFrozenPose = Selected->Pose;
		Pilot->ReviewFrozenWorld = Selected->World;
		Pilot->ReviewFrozenAttachments = Selected->Attachments;
		Pilot->bReviewDirty = true;
		RememberHeldPose();
	}
	Message = TEXT("Reviewing recorded presentation only. Live returns to the running game.");
	return true;
}

void FAcCreatureReviewSession::AddInspectionStatus(FJsonObject& Json) const
{
	Json.SetNumberField(TEXT("frame_count"), FrameCount());
	Json.SetNumberField(TEXT("frame_index"), FrameIndex());
	Json.SetStringField(TEXT("playback"), Pilot.IsValid() && Pilot->ReviewPlayback.IsPlaying() ? TEXT("playing") :
		bFrozen ? TEXT("paused") : TEXT("live"));
	if (Pilot.IsValid())
	{
		Json.SetBoolField(TEXT("equipment_changed"), Pilot->bReviewEquipmentChanged);
		if (const auto* Selected = Pilot->ReviewPlayback.Selected()) { Json.SetNumberField(TEXT("sample_time"), Selected->Time); }
	}
	Json.SetStringField(TEXT("capture_state"), CaptureState);
	Json.SetStringField(TEXT("capture_directory"), CaptureDirectory);
	Json.SetNumberField(TEXT("capture_resolution"), 1024);
	Json.SetBoolField(TEXT("capture_neutral"), bCaptureNeutral);
	TArray<TSharedPtr<FJsonValue>> Views;
	for (const auto& View : CaptureViews)
	{
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("angle"), View.Angle);
		Item->SetStringField(TEXT("path"), View.Path);
		Item->SetStringField(TEXT("result"), View.Result);
		Views.Add(MakeShared<FJsonValueObject>(Item));
	}
	Json.SetArrayField(TEXT("capture_views"), Views);
}
