// Forced retail clips for the creature review: the reviewer picks one of the creature's own
// Local clips and scrubs or plays it while the client keeps simulating; only presentation
// changes. The presentation domain applies the clip where live playback would be applied.

#include "AcCreatureReviewSession.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCreaturePilotComponent.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"

static UAcCharacterPresentationDomain* ReviewCharacters(UWorld* World)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
}

uint32 FAcCreatureReviewSession::ReviewSetupId() const
{
	const UAcCharacterPresentationDomain* Characters = ReviewCharacters(GetWorld());
	const FAcActorMirrorState* State = (Characters && TargetObjectId)
		? Characters->GetPresentationStates().Find(TargetObjectId) : nullptr;
	return State ? State->AppliedRuntimeSetupId : 0;
}

const TArray<uint32>& FAcCreatureReviewSession::GetClips()
{
	const uint32 SetupId = ReviewSetupId();
	if (SetupId != ClipSetupId)
	{
		ClipSetupId = SetupId;
		Clips.Reset();
		UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		if (const UAcRuntimeSkeletalCacheDomain* Cache = Bridge ? Bridge->GetDomain<UAcRuntimeSkeletalCacheDomain>() : nullptr)
		{
			Clips = Cache->EnumerateRawClips(SetupId);
		}
	}
	return Clips;
}

static const UAcCharacterPresentationDomain::FAcReviewClip* FindReviewClip(UWorld* World, uint32 ObjectId)
{
	const UAcCharacterPresentationDomain* Characters = ReviewCharacters(World);
	return Characters ? Characters->FindReviewClip(ObjectId) : nullptr;
}

double FAcCreatureReviewSession::GetClipFrameCount() const
{
	const UAcCharacterPresentationDomain::FAcReviewClip* Clip = ClipId ? FindReviewClip(GetWorld(), TargetObjectId) : nullptr;
	return Clip && Clip->AnimId == ClipId && Clip->PosedFrame.IsSet() ? Clip->FrameCount : 0;
}

bool FAcCreatureReviewSession::IsClipReady(bool bAllowPlayingFrame) const
{
	const UAcCharacterPresentationDomain::FAcReviewClip* Clip = FindReviewClip(GetWorld(), TargetObjectId);
	if (!Clip)
	{
		return !ClipId;
	}
	if (ClipId && Clip->AnimId != ClipId)
	{
		return false;
	}
	const bool bPlayingFrame = bAllowPlayingFrame && bClipPlaying;
	const bool bRequestedFrame = Clip->IsRequestedFramePosed() &&
		(!ClipId || Clip->Frame == static_cast<float>(ClipFrame));
	return (bPlayingFrame ? Clip->PosedFrame.IsSet() : bRequestedFrame) &&
		Pilot.IsValid() && Pilot->HasPresentedSourcePose();
}

bool FAcCreatureReviewSession::ClipControl(const FString& Action, const FString& Property, double Value)
{
	if (!Pilot.IsValid() || bCapturing || !FMath::IsFinite(Value)) { return false; }
	if (Action == TEXT("clip"))
	{
		const TArray<uint32>& Available = GetClips();
		if (Available.IsEmpty()) { Message = TEXT("This creature has no Local clips to force."); return false; }
		uint32 Next = 0;
		if (Property == TEXT("next") || Property == TEXT("previous"))
		{
			const int32 Index = Available.IndexOfByKey(ClipId);
			const int32 Step = Property == TEXT("next") ? 1 : -1;
			Next = Available[Index == INDEX_NONE ? (Step > 0 ? 0 : Available.Num() - 1)
				: (Index + Step + Available.Num()) % Available.Num()];
		}
		else
		{
			Next = static_cast<uint32>(FCString::Strtoui64(*Property, nullptr, 0));
			if (!Available.Contains(Next)) { Message = TEXT("Not one of this creature's clips; see status.clips."); return false; }
		}
		// The recorded timeline shows the solved pilot; a forced clip drives the rig underneath it.
		SetFrozen(false);
		ClipId = Next;
		ClipFrame = 0;
		bClipPlaying = true;
	}
	else if (Action == TEXT("clip_off"))
	{
		ClearClip();
		Message = TEXT("Live playback.");
		return true;
	}
	else if (!ClipId) { Message = TEXT("Pick a clip first."); return false; }
	else if (Action == TEXT("clip_play")) { bClipPlaying = true; }
	else if (Action == TEXT("clip_pause")) { bClipPlaying = false; }
	else if (Action == TEXT("clip_seek")) { bClipPlaying = false; ClipFrame = FMath::Max(0.0, Value); }
	else if (Action == TEXT("clip_step")) { bClipPlaying = false; ClipFrame = FMath::Max(0.0, FMath::FloorToDouble(ClipFrame) + Value); }
	else if (Action == TEXT("clip_speed")) { ClipSpeed = FMath::Clamp(Value, -4.0, 4.0); }
	else if (Action == TEXT("clip_loop")) { bClipLoop = Value != 0; }
	else { return false; }
	if (const double Frames = GetClipFrameCount(); Frames > 0)
	{
		ClipFrame = FMath::Min(ClipFrame, Frames);
	}
	PushClip();
	Message = FString::Printf(TEXT("Forcing clip 0x%08X; the game keeps running underneath. Live returns to it."), ClipId);
	return true;
}

void FAcCreatureReviewSession::TickClip(float DeltaTime)
{
	if (!ClipId) { return; }
	const double Frames = GetClipFrameCount();
	if (bClipPlaying && Frames > 0)
	{
		ClipFrame += DeltaTime * 30.0 * ClipSpeed;
		if (ClipFrame > Frames || ClipFrame < 0)
		{
			if (bClipLoop)
			{
				ClipFrame = FMath::Fmod(ClipFrame, Frames);
				if (ClipFrame < 0) { ClipFrame += Frames; }
			}
			else { ClipFrame = FMath::Clamp(ClipFrame, 0.0, Frames); bClipPlaying = false; }
		}
	}
	PushClip();
}

void FAcCreatureReviewSession::PushClip() const
{
	if (UAcCharacterPresentationDomain* Characters = ReviewCharacters(GetWorld()); Characters && TargetObjectId && ClipId)
	{
		Characters->SetReviewClip(TargetObjectId, ClipId, static_cast<float>(ClipFrame));
	}
}

void FAcCreatureReviewSession::ClearClip()
{
	// Keyed by the creature, not the pilot: a clip forced before the pilot went away still clears.
	if (UAcCharacterPresentationDomain* Characters = ReviewCharacters(GetWorld()); Characters && TargetObjectId)
	{
		Characters->ClearReviewClip(TargetObjectId);
	}
	ClipId = 0;
	ClipFrame = 0;
	bClipPlaying = false;
}

void FAcCreatureReviewSession::AddClipStatus(FJsonObject& Json) const
{
	TArray<TSharedPtr<FJsonValue>> Listed;
	for (const uint32 Clip : Clips)
	{
		Listed.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("0x%08X"), Clip)));
	}
	Json.SetArrayField(TEXT("clips"), Listed);
	Json.SetStringField(TEXT("clip"), ClipId ? FString::Printf(TEXT("0x%08X"), ClipId) : FString());
	Json.SetNumberField(TEXT("clip_frame"), ClipFrame);
	Json.SetBoolField(TEXT("clip_playing"), bClipPlaying);
	Json.SetNumberField(TEXT("clip_speed"), ClipSpeed);
	Json.SetBoolField(TEXT("clip_loop"), bClipLoop);
	Json.SetBoolField(TEXT("clip_posed"), ClipId && IsClipReady(/*bAllowPlayingFrame=*/false));
	if (const UAcCharacterPresentationDomain::FAcReviewClip* Clip = ClipId ? FindReviewClip(GetWorld(), TargetObjectId) : nullptr;
		Clip && Clip->AnimId == ClipId)
	{
		Json.SetNumberField(TEXT("clip_frames"), Clip->FrameCount);
		Json.SetBoolField(TEXT("clip_partial"), Clip->ClipParts > 0 && Clip->ClipParts < Clip->RigParts);
	}
}

static uint32 ParseReviewClipId(const FString& Text)
{
	TCHAR* End = nullptr;
	const uint64 Id = FCString::Strtoui64(*Text, &End, 0);
	return End && *End == 0 && Id <= MAX_uint32 ? static_cast<uint32>(Id) : 0;
}

static void RunCreatureClip(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcCharacterPresentationDomain* Characters = ReviewCharacters(World);
	if (!World || !Characters)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CREATURE_CLIP requires a bridge world (start PIE)."));
		return;
	}
	const uint32 ObjectId = Arguments.Num() >= 2 ? ParseReviewClipId(Arguments[0]) : 0;
	if (!ObjectId)
	{
		Output.Log(ELogVerbosity::Error, TEXT("Usage: ac.CreatureClip <object id> <clip id> [frame] | status | off"));
		return;
	}
	if (Arguments[1] == TEXT("off"))
	{
		Characters->ClearReviewClip(ObjectId);
	}
	else if (Arguments[1] != TEXT("status"))
	{
		const uint32 ClipId = ParseReviewClipId(Arguments[1]);
		float Frame = 0.0f;
		if ((ClipId >> 24) != 0x03 ||
			(Arguments.Num() > 2 && !LexTryParseString(Frame, *Arguments[2])) || !FMath::IsFinite(Frame))
		{
			Output.Log(ELogVerbosity::Error, TEXT("AC_CREATURE_CLIP requires a raw 0x03 animation ID and a finite frame."));
			return;
		}
		Characters->SetReviewClip(ObjectId, ClipId, Frame);
	}
	const UAcCharacterPresentationDomain::FAcReviewClip* Clip = Characters->FindReviewClip(ObjectId);
	if (!Clip)
	{
		Output.Logf(TEXT("AC_CREATURE_CLIP object=0x%08X clip=off clip_posed=0"), ObjectId);
		return;
	}
	bool bPosed = Clip->IsRequestedFramePosed() && Characters->GetPresentationStates().Contains(ObjectId);
	bool bFrozen = false;
	if (const UAcCreaturePilotComponent* Pilot = UAcCreaturePilotComponent::FindPresenting(*World, ObjectId))
	{
		bPosed = bPosed && Pilot->HasPresentedSourcePose();
		bFrozen = Pilot->HasFrozenReviewPose();
	}
	Output.Logf(TEXT("AC_CREATURE_CLIP object=0x%08X clip=0x%08X frame=%.9g clip_posed=%d%s"),
		ObjectId, Clip->AnimId, Clip->Frame, static_cast<int32>(bPosed),
		!bPosed && bFrozen ? TEXT(" blocked=frozen") : TEXT(""));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GCreatureClipCommand(
	TEXT("ac.CreatureClip"),
	TEXT("Hold a Local clip: ac.CreatureClip <object id> <clip id> [frame]. Poll with <object id> status; clear with <object id> off."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCreatureClip));
