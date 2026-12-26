#include "AcCharacterSceneGestures.h"

#include "AcCharacterPresentationDomain.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatAnimation.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatMotionTable.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcRetainedPartAnimInstance.h"
#include "Async/Async.h"
#include "Components/SkeletalMeshComponent.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <filesystem>
#include <vector>

/** What a player can be created as. */
static constexpr uint32 CharacterGenerationId = 0x0E000002u;
/** Retail's motion commands: standing at ease, and the emotes played from it. */
static constexpr uint32 PeaceStyle = 0x8000003Du;
static constexpr uint32 Ready = 0x41000003u;
static constexpr uint32 FirstEmote = 0x13000079u;
static constexpr uint32 LastEmote = 0x1300009Au;
static constexpr uint32 Nod = 0x13000083u;
/** The combat styles, whose stand (Ready) is kept by the style's own number. */
static constexpr uint32 FirstStyle = 0x8000003Cu;
static constexpr uint32 LastStyle = 0x8000013Cu;
/** The weight moved to one leg: the one that leaves a weapon where it is. */
static constexpr uint32 ShiftWeight = 0x13000096u;
/** Hands on the hips, a scratch of the head, arms folded with a foot tapping. */
static constexpr uint32 IdleGestures[] = {ShiftWeight, 0x13000088u, 0x1300008Bu, 0x1300008Du};

/** Seen this close, retail's pace is brisk. */
static constexpr double GesturePlayRate = 0.8;
static constexpr double BlendSeconds = 0.35;
/** Taking up a stance, or leaving it, is a larger move. */
static constexpr double StanceBlendSeconds = 0.5;
/** Between one idle gesture and the next. */
static constexpr float ShortestIdleSeconds = 14.0f;
static constexpr float LongestIdleSeconds = 26.0f;
/** A clip that has not loaded by then is left out. */
static constexpr double LongestLoadSeconds = 3.0;

float FAcCharacterSceneGestures::FindWeight(double Seconds, double Length)
{
	const double Edge = FMath::Min(BlendSeconds, Length * 0.5);
	return Edge > 0.0 ? static_cast<float>(FMath::SmoothStep(0.0, 1.0, FMath::Min(Seconds, Length - Seconds) / Edge)) : 0.0f;
}

uint32 FAcCharacterSceneGestures::FindMotionTable(const AcCore::FDatContainer& Portal, uint32 SetupId)
{
	std::vector<uint8_t> Bytes;
	AcCore::FDatSetup Setup;
	if (Portal.ReadBytes(SetupId, Bytes) && AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup) &&
		Setup.DefaultMotionTableId != 0)
	{
		return Setup.DefaultMotionTableId;
	}
	AcCore::FCharacterGenerationDat Generation;
	if (Portal.ReadBytes(CharacterGenerationId, Bytes) &&
		AcCore::DecodeCharacterGenerationDat(Bytes.data(), Bytes.size(), Generation))
	{
		for (const auto& [HeritageId, Heritage] : Generation.Heritages)
		{
			for (const auto& [GenderId, Gender] : Heritage.Genders)
			{
				// Some hair is a body of its own: an Undead's burning skull, say.
				const bool bByHair = std::any_of(Gender.HairStyles.begin(), Gender.HairStyles.end(),
					[SetupId](const AcCore::FCreationHairStyle& Hair) { return Hair.AlternateSetupId == SetupId; });
				if (Gender.SetupId == SetupId || bByHair)
				{
					return Gender.MotionTableId;
				}
			}
		}
	}
	return 0;
}

FAcCharacterSceneGestures::FClips FAcCharacterSceneGestures::Read(const FString& DatDirectory, uint32 SetupId)
{
	FClips Found;
	AcCore::FDatContainer Portal;
	std::vector<uint8_t> Bytes;
	AcCore::FDatMotionTable Table;
	if (!Portal.Open(std::filesystem::path(*FPaths::Combine(DatDirectory, TEXT("client_portal.dat")))) ||
		!Portal.ReadBytes(FindMotionTable(Portal, SetupId), Bytes) ||
		!AcCore::DecodeDatMotionTable(Bytes.data(), Bytes.size(), Table))
	{
		return Found;
	}
	// From standing at ease, or from anything in that style.
	const uint32 From[] = {(PeaceStyle << 16) | (Ready & 0xFFFFFFu), PeaceStyle << 16};
	const auto FindMotion = [&Table, &From](uint32 Command) -> const AcCore::FDatMotion*
	{
		for (const uint32 Key : From)
		{
			if (const auto Links = Table.Links.find(Key); Links != Table.Links.end())
			{
				if (const auto Motion = Links->second.find(Command); Motion != Links->second.end())
				{
					return &Motion->second;
				}
			}
		}
		return nullptr;
	};
	for (uint32 Command = FirstEmote; Command <= LastEmote; ++Command)
	{
		const AcCore::FDatMotion* Motion = FindMotion(Command);
		FGesture Gesture;
		for (const AcCore::FDatMotionClip& Clip : Motion ? Motion->Clips : std::vector<AcCore::FDatMotionClip>())
		{
			AcCore::FDatAnimation Animation;
			if (!Portal.ReadBytes(Clip.AnimationId, Bytes) ||
				!AcCore::DecodeDatAnimation(Bytes.data(), Bytes.size(), Animation))
			{
				Gesture.Reset();
				break;
			}
			const int32 Last = static_cast<int32>(Animation.Frames.size()) - 1;
			const int32 High = Clip.HighFrame < 0 ? Last : FMath::Min(Clip.HighFrame, Last);
			if (High > Clip.LowFrame && Clip.LowFrame >= 0 && Clip.FrameRate != 0.0f)
			{
				FClip Part{Clip.AnimationId, static_cast<float>(Clip.LowFrame) / Last, static_cast<float>(High) / Last,
					(High - Clip.LowFrame) / FMath::Abs(static_cast<double>(Clip.FrameRate))};
				if (Clip.FrameRate < 0.0f)
				{
					Swap(Part.From, Part.To);
				}
				Gesture.Add(Part);
			}
		}
		// Into a stance, the stance, and out again: here it is held a while.
		if (Gesture.Num() == 3)
		{
			const FClip Stance = Gesture[1];
			Gesture.Insert(Stance, 1);
			Gesture.Insert(Stance, 1);
		}
		if (!Gesture.IsEmpty())
		{
			Found.Add(Command, MoveTemp(Gesture));
		}
	}
	for (const auto& [Key, Motion] : Table.Cycles)
	{
		const uint32 Style = 0x80000000u | (Key >> 16);
		if ((Key & 0xFFFFu) != (Ready & 0xFFFFu) || Style < FirstStyle || Style > LastStyle || Motion.Clips.empty())
		{
			continue;
		}
		const AcCore::FDatMotionClip& Clip = Motion.Clips.front();
		AcCore::FDatAnimation Animation;
		if (Portal.ReadBytes(Clip.AnimationId, Bytes) && AcCore::DecodeDatAnimation(Bytes.data(), Bytes.size(), Animation) &&
			!Animation.Frames.empty() && Clip.FrameRate > 0.0f)
		{
			Found.Add(Style, {FClip{Clip.AnimationId, 0.0f, 1.0f, Animation.Frames.size() / static_cast<double>(Clip.FrameRate)}});
		}
	}
	return Found;
}

void FAcCharacterSceneGestures::SetBody(const FString& DatDirectory, uint32 InSetupId, bool bInArmed)
{
	const bool bOther = Directory != DatDirectory || SetupId != InSetupId;
	// The same person dressed another way goes on with what they were doing.
	if (bOther || bGreets)
	{
		Reset();
	}
	bArmed = bInArmed;
	if (bOther)
	{
		Directory = DatDirectory;
		SetupId = InSetupId;
		Clips.Reset();
		ShownStance = 0u;
		StanceShare = 0.0;
		Reading = Async(EAsyncExecution::ThreadPool, [DatDirectory, InSetupId] { return Read(DatDirectory, InSetupId); });
	}
}

void FAcCharacterSceneGestures::Reset()
{
	Playing.Reset();
	NextIdleSeconds = 0.0;
}

bool FAcCharacterSceneGestures::UpdateStance(UAcCharacterPresentationDomain& Presentation,
	UAcRetainedPartAnimInstance& Instance, const USkeletalMesh& Mesh, double Now)
{
	const double Delta = FMath::Clamp(Now - LastSeconds, 0.0, 0.1);
	LastSeconds = Now;
	const uint32 Wanted = Clips.Contains(Stance) ? Stance : 0u;
	if (Wanted != 0u && Wanted != ShownStance)
	{
		// Asked for until it is loaded; the body stays as it is meanwhile.
		TArray<FTransform> First;
		if (Presentation.SampleRuntimeClip(SetupId, Clips[Wanted][0].AnimationId, 0.0f, Mesh, First))
		{
			BeforeStance = StanceShare > 0.0 ? StancePose : TArray<FTransform>();
			StanceChange = BeforeStance.IsEmpty() ? 1.0 : 0.0;
			ShownStance = Wanted;
			StanceSeconds = 0.0;
		}
	}
	if (ShownStance == 0u)
	{
		return false;
	}
	StanceShare = FMath::Clamp(StanceShare + (Wanted != 0u ? Delta : -Delta) / StanceBlendSeconds, 0.0, 1.0);
	StanceChange = FMath::Min(1.0, StanceChange + Delta / StanceBlendSeconds);
	StanceSeconds += Delta;
	if (StanceShare <= 0.0)
	{
		ShownStance = 0u;
		Instance.SetClipBlend({}, 0.0f);
		return false;
	}
	const FClip& Clip = Clips[ShownStance][0];
	const double Share = FMath::Frac(StanceSeconds * GesturePlayRate / Clip.Seconds);
	if (Presentation.SampleRuntimeClip(SetupId, Clip.AnimationId, static_cast<float>(Share), Mesh, StancePose) &&
		StanceChange < 1.0 && BeforeStance.Num() == StancePose.Num())
	{
		const float Alpha = static_cast<float>(FMath::SmoothStep(0.0, 1.0, StanceChange));
		for (int32 Index = 0; Index < StancePose.Num(); ++Index)
		{
			StancePose[Index].Blend(BeforeStance[Index], FTransform(StancePose[Index]), Alpha);
		}
	}
	Instance.SetClipBlend(StancePose, static_cast<float>(FMath::SmoothStep(0.0, 1.0, StanceShare)));
	return true;
}

void FAcCharacterSceneGestures::Begin(uint32 Command, double Now)
{
	if (const FGesture* Gesture = Clips.Find(Command))
	{
		Playing = *Gesture;
		StartSeconds = 0.0;
		AskedSeconds = Now;
	}
}

void FAcCharacterSceneGestures::Update(UAcCharacterPresentationDomain& Presentation, USkeletalMeshComponent& Rig, bool bMayMove)
{
	UAcRetainedPartAnimInstance* Instance = Cast<UAcRetainedPartAnimInstance>(Rig.GetAnimInstance());
	const USkeletalMesh* Mesh = Rig.GetSkeletalMeshAsset();
	if (Reading.IsValid() && Reading.IsReady())
	{
		Clips = Reading.Consume();
	}
	if (!Instance || !Mesh || Reading.IsValid())
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	// One thing at a time: a gesture ends before a stance is taken up, and none begins in one.
	if (Playing.IsEmpty() && UpdateStance(Presentation, *Instance, *Mesh, Now))
	{
		return;
	}
	bMayMove = bMayMove && Stance == 0u;
	if (Playing.IsEmpty() && bMayMove)
	{
		if (Tried != 0)
		{
			Begin(Tried, Now);
			Tried = 0;
		}
		else if (bGreets)
		{
			bGreets = false;
			Begin(Nod, Now);
		}
		else if (NextIdleSeconds == 0.0)
		{
			NextIdleSeconds = Now + FMath::FRandRange(ShortestIdleSeconds, LongestIdleSeconds);
		}
		else if (Now >= NextIdleSeconds)
		{
			NextIdleSeconds = 0.0;
			TArray<uint32> Others(MakeArrayView(IdleGestures));
			Others.RemoveAll([this](uint32 Command)
			{
				return !Clips.Contains(Command) || (bArmed ? Command != ShiftWeight : Command == LastIdle);
			});
			if (!Others.IsEmpty())
			{
				LastIdle = Others[FMath::RandHelper(Others.Num())];
				Begin(LastIdle, Now);
			}
		}
	}
	if (Playing.IsEmpty())
	{
		return;
	}
	double Length = 0.0;
	for (const FClip& Clip : Playing)
	{
		Length += Clip.Seconds / GesturePlayRate;
	}
	if (!bMayMove && StartSeconds != 0.0)
	{
		// Out over the usual blend, from wherever it is.
		StartSeconds = FMath::Min(StartSeconds, Now - (Length - FMath::Min(BlendSeconds, Length - (Now - StartSeconds))));
	}
	const double Seconds = StartSeconds == 0.0 ? 0.0 : Now - StartSeconds;
	double Within = FMath::Clamp(Seconds, 0.0, Length) * GesturePlayRate;
	int32 Part = 0;
	while (Part + 1 < Playing.Num() && Within > Playing[Part].Seconds)
	{
		Within -= Playing[Part++].Seconds;
	}
	const FClip& Clip = Playing[Part];
	const float Fraction = FMath::Lerp(Clip.From, Clip.To, static_cast<float>(FMath::Min(Within / Clip.Seconds, 1.0)));
	const bool bPosed = Presentation.SampleRuntimeClip(SetupId, Clip.AnimationId, Fraction, *Mesh, Pose);
	if (StartSeconds == 0.0)
	{
		// The later ones are asked for now, so none is missing when its turn comes.
		for (int32 Later = 1; Later < Playing.Num(); ++Later)
		{
			TArray<FTransform> Unused;
			Presentation.SampleRuntimeClip(SetupId, Playing[Later].AnimationId, 0.0f, *Mesh, Unused);
		}
	}
	if (bPosed && StartSeconds == 0.0)
	{
		StartSeconds = Now;
	}
	if (Seconds >= Length || (!bPosed && (StartSeconds != 0.0 || Now - AskedSeconds > LongestLoadSeconds)))
	{
		Playing.Reset();
		Instance->SetClipBlend({}, 0.0f);
	}
	else if (bPosed)
	{
		Instance->SetClipBlend(Pose, FindWeight(Seconds, Length));
	}
}
