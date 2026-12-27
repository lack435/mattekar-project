#include "AcFootfallClock.h"

#include "AcBridgeLog.h"
#include "Async/Async.h"

#include <vector>

// The source parts the footstep code reads as feet (AcCharacterPresentationVisualEvents): 4 left, 8 right.
static constexpr int32 LeftFootPart = 4;
static constexpr int32 RightFootPart = 8;
// A foot that rises less than this over the clip (metres) is standing, shuffling or tucked, never stepping.
static constexpr float MinimumSwingMeters = 0.08f;
// A foot has landed once it is back within this share of its swing above its lowest.
static constexpr float ContactShare = 0.25f;
// A cursor that seems to run more than this share of the loop in one frame went back a little instead.
static constexpr double MaximumStepShare = 0.5;
// Feet that come down together (a landing) are one sound; a run's plants are twice this far apart.
static constexpr double MinimumPlantGapSeconds = 0.06;

TArray<FAcFootPlant> FAcFootfallClock::FindPlants(const AcCore::FDatAnimation& Animation)
{
	TArray<FAcFootPlant> Plants;
	const int32 FrameCount = static_cast<int32>(Animation.Frames.size());
	if (FrameCount < 3)
	{
		return Plants;
	}
	for (const int32 Part : {LeftFootPart, RightFootPart})
	{
		TArray<float> Heights;
		Heights.Reserve(FrameCount);
		for (const AcCore::FDatAnimationFrame& Frame : Animation.Frames)
		{
			if (Frame.Parts.size() <= static_cast<size_t>(Part))
			{
				break;
			}
			Heights.Add(Frame.Parts[Part].Origin.Z);
		}
		if (Heights.Num() != FrameCount)
		{
			continue;
		}
		const float Lowest = FMath::Min(Heights);
		const float Swing = FMath::Max(Heights) - Lowest;
		if (Swing < MinimumSwingMeters)
		{
			continue;
		}
		const float Contact = Lowest + ContactShare * Swing;
		for (int32 Index = 0; Index < FrameCount; ++Index)
		{
			const int32 Previous = (Index + FrameCount - 1) % FrameCount;
			const float Before = Heights[Previous];
			const float After = Heights[Index];
			const bool bDescends = Before > Contact && After <= Contact;
			const bool bRises = Before <= Contact && After > Contact;
			if (!bDescends && !bRises)
			{
				continue;
			}
			// Between Previous and Index: a foot coming down plays forward; one leaving the ground is where it comes
			// down when the clip runs in reverse (walking backward, sidestepping left).
			const float Fraction = (Before - Contact) / (Before - After);
			const float Frame = FMath::Fmod(static_cast<float>(Previous) + Fraction, static_cast<float>(FrameCount));
			Plants.Add({Frame, Part == RightFootPart, bDescends});
		}
	}
	return Plants;
}

int32 FAcFootfallClock::CountCrossings(TConstArrayView<FAcFootPlant> Plants, double From, double To, int32 LowFrame,
	int32 HighFrame, bool bForward, double& OutShareSince)
{
	const double Low = static_cast<double>(LowFrame);
	const double Span = static_cast<double>(HighFrame) + 1.0 - Low;
	if (Span <= 0.0)
	{
		return 0;
	}
	// Distance travelled in the play direction, through the loop's wrap.
	double Travel = bForward ? To - From : From - To;
	if (Travel < 0.0)
	{
		Travel += Span;
	}
	if (Travel <= 0.0 || Travel > Span * MaximumStepShare)
	{
		return 0;
	}
	int32 Count = 0;
	for (const FAcFootPlant& Plant : Plants)
	{
		if (Plant.bForward != bForward || Plant.Frame < Low || Plant.Frame >= Low + Span)
		{
			continue;
		}
		double Ahead = bForward ? Plant.Frame - From : From - Plant.Frame;
		if (Ahead <= 0.0)
		{
			Ahead += Span;
		}
		if (Ahead <= Travel)
		{
			const double Share = (Travel - Ahead) / Travel;
			OutShareSince = Count == 0 ? Share : FMath::Min(OutShareSince, Share);
			++Count;
		}
	}
	return Count;
}

const TArray<FAcFootPlant>* FAcFootfallClock::FindClipPlants(uint32 ClipId)
{
	if (const TArray<FAcFootPlant>* Found = Clips.Find(ClipId))
	{
		return Found;
	}
	if (!bTriedPortal)
	{
		// Opened the first time a clip is wanted, so a session that never shows the player pays nothing.
		// Indexing the file takes about 20 ms, so a worker does it (#9279).
		bTriedPortal = true;
		PendingPortal = Async(EAsyncExecution::ThreadPool,
			[Dat = PortalSource]() -> TUniquePtr<AcCore::FDatContainer>
			{
				TUniquePtr<AcCore::FDatContainer> Opened = MakeUnique<AcCore::FDatContainer>();
				return Dat.Open(*Opened, TEXT("client_portal.dat")) ? MoveTemp(Opened) : nullptr;
			});
	}
	if (PendingPortal.IsValid() && PendingPortal.IsReady())
	{
		Portal = PendingPortal.Consume();
	}
	if (!Portal || MissingClips.Contains(ClipId))
	{
		return nullptr;
	}
	std::vector<uint8_t> Bytes;
	AcCore::FDatAnimation Animation;
	if (!Portal->ReadBytes(ClipId, Bytes) || !AcCore::DecodeDatAnimation(Bytes.data(), Bytes.size(), Animation))
	{
		MissingClips.Add(ClipId);
		return nullptr;
	}
	TArray<FAcFootPlant>& Plants = Clips.Add(ClipId, FindPlants(Animation));
	if (AcFootstepDebugLevel() > 0)
	{
		FString Frames;
		for (const FAcFootPlant& Plant : Plants)
		{
			Frames += FString::Printf(TEXT(" %c%s%.2f"), Plant.bRight ? TEXT('R') : TEXT('L'),
				Plant.bForward ? TEXT("+") : TEXT("-"), Plant.Frame);
		}
		UE_LOG(LogAcAudio, Log, TEXT("AC_FOOTSTEP clip=0x%08X frames=%d plants:%s"), ClipId,
			static_cast<int32>(Animation.Frames.size()), *Frames);
	}
	return &Plants;
}

FAcFootfall FAcFootfallClock::Advance(const FAcBridgeReader* Reader, const FAcAnimationCursorSampler::FSample& Cursor,
	uint32 AnimState, double NowSeconds)
{
	FAcFootfall Footfall;
	Footfall.bAirborne = IsAirborneMotion(AnimState);
	if (Footfall.bAirborne != bWasAirborne && AcFootstepDebugLevel() > 0)
	{
		UE_LOG(LogAcAudio, Log, TEXT("AC_FOOTSTEP audio airborne=%d motion=0x%08X"), Footfall.bAirborne ? 1 : 0, AnimState);
	}
	bWasAirborne = Footfall.bAirborne;
	const AcOriginalView::FDatSource DatSource = AcOriginalView::FDatSource::Resolve(Reader);
	if (Source.Refresh(DatSource))
	{
		Clips.Reset();
		MissingClips.Reset();
		Portal.Reset();
		PendingPortal.Reset();
		bTriedPortal = false;
		PortalSource = DatSource;
	}
	if (!Cursor.IsValid())
	{
		bHaveCursor = false;
		return Footfall;
	}
	const double Now = Cursor.RawCursor;
	const double Before = LastCursor;
	const double BeforeSeconds = LastCursorSeconds;
	const bool bSameNode = bHaveCursor && ContinuesNode(LastNode, Cursor.Node);
	const TArray<FAcFootPlant>* Plants = FindClipPlants(Cursor.Node.AnimationId);
	// While the DAT opens (a frame or two), the clock keeps the steps and holds its place, so the first frame with
	// plants counts one passed meanwhile and the speed timer never sounds the same step (#9279).
	const bool bOpening = PendingPortal.IsValid();
	if (!bOpening || !bSameNode)
	{
		LastNode = Cursor.Node;
		LastCursor = Now;
		LastCursorSeconds = NowSeconds;
		bHaveCursor = true;
	}
	if (bOpening)
	{
		Footfall.bClocked = true;
		return Footfall;
	}
	if (!Plants)
	{
		return Footfall;
	}
	Footfall.bClocked = true;
	const bool bForward = Cursor.Node.SignedFps >= 0.0;
	double ShareSince = 0.0;
	const int32 Passed = bSameNode ? CountCrossings(*Plants, Before, Now, Cursor.Node.LowFrame,
		Cursor.Node.HighFrame, bForward, ShareSince) : 0;
	// Compare when the feet came down, not when a frame noticed: a long frame reports its plant late, and the next
	// real step then follows it closely (#9825). It lies between the two samples, so a rate change cannot put it
	// before an earlier plant.
	const double PlantSeconds = NowSeconds - ShareSince * (NowSeconds - BeforeSeconds);
	const bool bTogether = LastPlantSeconds >= 0.0 && PlantSeconds - LastPlantSeconds < MinimumPlantGapSeconds;
	Footfall.bPlant = Passed > 0 && !Footfall.bAirborne && !bTogether;
	if (Footfall.bPlant)
	{
		// A long frame can pass several plants and sound one: the pace is still each foot's.
		Footfall.StepSeconds = LastPlantSeconds >= 0.0 ? static_cast<float>((PlantSeconds - LastPlantSeconds) / Passed) : 0.0f;
		LastPlantSeconds = PlantSeconds;
	}
	if (Passed > 0 && AcFootstepDebugLevel() > 0)
	{
		UE_LOG(LogAcAudio, Log, TEXT("AC_FOOTSTEP audio plant clip=0x%08X cursor=%.2f fps=%.1f passed=%d airborne=%d sounds=%d"),
			Cursor.Node.AnimationId, Now, Cursor.Node.SignedFps, Passed, Footfall.bAirborne ? 1 : 0, Footfall.bPlant ? 1 : 0);
	}
	return Footfall;
}

bool FAcFootfallClock::ContinuesNode(const FAcAnimationCursorSampler::FObservation& Previous,
	const FAcAnimationCursorSampler::FObservation& Current)
{
	// Generation counts per object, so a respawned object or a new source epoch can repeat it.
	return Previous.AnimationId == Current.AnimationId && Previous.Generation == Current.Generation &&
		Previous.ObjectEpoch == Current.ObjectEpoch && Previous.SourceEpoch == Current.SourceEpoch;
}

void FAcFootfallClock::Reset()
{
	LastNode = {};
	LastCursor = 0.0;
	LastCursorSeconds = 0.0;
	bHaveCursor = false;
	bWasAirborne = false;
	LastPlantSeconds = -1.0;
}
