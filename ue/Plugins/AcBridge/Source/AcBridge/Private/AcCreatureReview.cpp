#include "AcCreatureReview.h"
#include "AcCreatureReviewSession.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"

FString AcControlCreatureReview(UWorld& World, const FString& Action, const FString& ObjectId,
	const FString& Property, double Value)
{
	return FAcCreatureReviewSession::Get()->Control(World, Action, ObjectId, Property, Value);
}

FString FAcCreatureReviewSession::Control(UWorld& World, const FString& Action, const FString& ObjectId,
	const FString& Property, double Value)
{
	if (Action == TEXT("open"))
	{
		TCHAR* End = nullptr;
		const uint64 Id = ObjectId.IsEmpty() ? 0 : FCString::Strtoui64(*ObjectId, &End, 0);
		if ((!ObjectId.IsEmpty() && (!End || *End != 0)) || Id > MAX_uint32)
		{
			return TEXT("{\"error\":\"Invalid object ID\"}");
		}
		Open(World, static_cast<uint32>(Id));
	}
	else if (Action == TEXT("status")) { return Status(); }
	else if (!IsOpen() || GetWorld() != &World) { return TEXT("{\"error\":\"No review session in this world\"}"); }
	else if (Action == TEXT("close")) { Close(); }
	else if (Action == TEXT("cancel_capture")) { CancelCapture(); }
	else if (Action == TEXT("measure")) { return Measure(); }
	else if (bWaitingForPilot) { return TEXT("{\"error\":\"Waiting for the creature's pilot to return; see status.message\"}"); }
	else if (bCapturing) { return TEXT("{\"error\":\"Capture in progress; cancel_capture or close first\"}"); }
	else if (Action == TEXT("apply")) { ApplyAndClose(); }
	else if (Action == TEXT("capture"))
	{
		if (Property != TEXT("neutral") && Property != TEXT("world") && !Property.IsEmpty())
		{ return TEXT("{\"error\":\"Capture property must be neutral or world\"}"); }
		StartCapture(Property == TEXT("neutral"));
	}
	else if (Action == TEXT("play") || Action == TEXT("pause") || Action == TEXT("step") || Action == TEXT("seek") || Action == TEXT("live"))
	{
		if (!Playback(Action, Value)) { return TEXT("{\"error\":\"Playback unavailable; see status.message\"}"); }
	}
	else if (Action == TEXT("clips")) { GetClips(); }
	else if (Action == TEXT("clip") || Action.StartsWith(TEXT("clip_")))
	{
		if (!ClipControl(Action, Property, Value)) { return TEXT("{\"error\":\"Clip control unavailable; see status.message\"}"); }
	}
	else if (!HasHands() && (Action == TEXT("side") || Action == TEXT("mode") ||
		(Action == TEXT("set") && Property != TEXT("exposure") && !Property.StartsWith(TEXT("camera_")))))
	{ return TEXT("{\"error\":\"A rigid (non-humanoid) creature has no fitted hands; grip, hand and arm edits do not apply\"}"); }
	else if (Action == TEXT("set"))
	{
		const FAcCreatureReviewEdit Before = Edit;
		if (!SetValue(Property, Value)) { return TEXT("{\"error\":\"Unknown property, wrong hand, or nonfinite value\"}"); }
		if (Property != TEXT("exposure") && !Property.StartsWith(TEXT("camera_")))
		{
			if (UndoStack.Num() >= 64) { UndoStack.RemoveAt(0); }
			UndoStack.Add(Before);
		}
	}
	else if (Action == TEXT("undo")) { Undo(); }
	else if (Action == TEXT("reset")) { Reset(); }
	else if (Action == TEXT("baseline")) { SetBaseline(Value != 0); }
	else if (Action == TEXT("freeze")) { SetFrozen(Value != 0); }
	else if (Action == TEXT("side")) { SetSide(Value == 0 ? 0 : 1); }
	else if (Action == TEXT("mode") && (Property == TEXT("hand") || Property == TEXT("grip"))) { SetMoveHand(Property == TEXT("hand")); }
	else if (Action == TEXT("point")) { SetPointing(true); }
	else if (Action == TEXT("camera")) { SetCamera(Property); }
	else if (Action == TEXT("contrast"))
	{
		if (!SetContrast(Property)) { return TEXT("{\"error\":\"Contrast unavailable; use normal/objects/slots/regions. See status.message for missing mask or shader.\"}"); }
	}
	else if (Action == TEXT("copy")) { return CopyEdits(); }
	else { return TEXT("{\"error\":\"Unknown review action\"}"); }
	return Status();
}

static FAutoConsoleCommandWithWorldAndArgs CreatureReviewCommand(
	TEXT("ac.CreatureReview"), TEXT("Shared authored-creature review. Optional object ID, or close."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World) { return; }
		AcControlCreatureReview(*World, Args.Num() && Args[0] == TEXT("close") ? TEXT("close") : TEXT("open"),
			Args.Num() && Args[0] != TEXT("close") ? Args[0] : FString(), FString(), 0);
	}));
