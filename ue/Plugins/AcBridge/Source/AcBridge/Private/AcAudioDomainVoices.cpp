// AcAudioDomainVoices.cpp -- voice spawning + the per-bus/Faithful mixer for UAcAudioDomain, split out
// of AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain members,
// defined out-of-line in their own TU (no behavior change, no header change). Covers RenderVoice (the
// per-event dispatch), SpawnBusVoice (Modern spatialized playback + per-bus concurrency), SpawnFaithful
// Voice (the section-8 rotating-cursor ring), StopAllOwnedVoices, PruneBus, GetListenerPose, and
// GetActiveVoiceCount, plus the file-local Modern placement/volume helpers and per-voice CVars they use.

#include "AcAudioDomain.h"
#include "AcNativePresentationAudit.h"
#include "AcWeatherSoundBank.h" // AcWeatherAudio::IsReplacedRetailWeather
#include "AcAudioWorldPlacement.h"
#include "AcAudioLoudness.h"

#include "AcBridgeSubsystem.h" // Subsystem->GetLastAcceptedFrameIndex (consumer age)
#include "AcBridgeReader.h"
#include "AcFrameContext.h"    // FAcFrameContextV2 (RenderVoice / GetListenerPose inputs)
#include "AcObjectMirror.h"
#include "AcCameraDomain.h"
#include "AcFaithfulMix.h"
#include "AcBridgeLog.h"

#include "Dom/JsonObject.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h" // FParse::HexNumber (ac.audio.Loudness)
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundAttenuation.h" // FSoundAttenuationSettings (per-voice Modern spatialization)
#include "Components/AudioComponent.h"
#include "AudioDevice.h" // FAudioDevice::CreateComponent
#include "Engine/Engine.h" // GEngine->UseSound()
#include "Engine/World.h"
#include "GameFramework/Actor.h" // AActor (emitter GetActorLocation)
#include "HAL/IConsoleManager.h" // TAutoConsoleVariable

#include "ac_bridge_protocol.h" // AC_SOUND_* flags (Modern placement) + FAcSoundVoice scalar fields
#include "MattekarPlayerSettings.h"

static TAutoConsoleVariable<int32> CVarAudioNormalizeEffects(
	TEXT("ac.audio.NormalizeEffects"), -1,
	TEXT("Turn loud retail waves down toward the corpus level in Remastered: -1 = player setting, 0 = off, 1 = on. "
	     "Original View never applies it. Applies to voices that start after the change."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarAudioNormalizeThresholdDb(
	TEXT("ac.audio.NormalizeThresholdDb"), -10.0f,
	TEXT("Loud-part level (dBFS) above which a retail wave is turned down; the corpus median is about -11."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarAudioNormalizeMaxCutDb(
	TEXT("ac.audio.NormalizeMaxCutDb"), 9.0f,
	TEXT("The deepest cut (dB) a loud retail wave takes."),
	ECVF_Default);

float UAcAudioDomain::FindRemasteredLoudnessTrim(uint32 Did) const
{
	const int32 Override = CVarAudioNormalizeEffects.GetValueOnGameThread();
	bool bEnabled = Override != 0;
	if (Override < 0)
	{
		const UMattekarPlayerSettings* const Settings = UMattekarPlayerSettings::Get();
		bEnabled = Settings && Settings->GetNormalizeEffects();
	}
	const float* const LevelDb = bEnabled ? RetailWaveActiveLevelDb.Find(static_cast<int32>(Did)) : nullptr;
	return LevelDb
		? AcAudioLoudness::ComputeTrimGain(*LevelDb, CVarAudioNormalizeThresholdDb.GetValueOnGameThread(),
			CVarAudioNormalizeMaxCutDb.GetValueOnGameThread())
		: 1.0f;
}

// #5954: the volume category an Original View voice plays under, as Remastered's World, Ambience and Interface buses
// are: the audio settings' interface volume for the client's interface sounds, its ambience volume for the ambient path,
// and its world volume for every other dispatch. Remastered's sound mix sets the same values on those buses' classes;
// an Original View voice stays on its own bus (its crossfade gate), so the value is applied as the voice's level.
static float FindOriginalViewCategoryVolume(uint32 Flags)
{
	const UMattekarPlayerSettings* const Settings = UMattekarPlayerSettings::Get();
	if (!Settings)
	{
		return 1.0f;
	}
	if ((Flags & AC_SOUND_INTERFACE) != 0u)
	{
		return Settings->GetInterfaceVolume();
	}
	if ((Flags & AC_SOUND_AMBIENT) != 0u)
	{
		return Settings->GetAmbienceVolume();
	}
	return Settings->GetWorldVolume();
}

namespace
{
	// Modern concurrency class from the retail SoundType (the sound-table slot a play resolved from;
	// values are the client's own Sound enum). Retail content leaves ring_priority 0 on nearly every
	// play, so the category is what separates a room's idle chatter from a fight (#1498). Untyped plays
	// (0: a DID passed directly) and anything not listed are Normal.
	constexpr EAcVoiceClass ClassifySoundType(uint32 SoundType)
	{
		if ((SoundType >= 0x03u && SoundType <= 0x11u) ||  // Attack1..3, SpecialAttack1..3, Damage1..3,
		                                                   // Wound1..3, Death1..3
			(SoundType >= 0x1Bu && SoundType <= 0x2Eu) ||  // Knockdown1..3, Swoosh1..3, Thump, Smash,
		                                                   // Scratch, Spear..ThrownWeaponRelease, ArrowLand
			(SoundType >= 0x30u && SoundType <= 0x36u) ||  // HitFlesh..HitPlate, HitMissile1..3
			(SoundType >= 0x52u && SoundType <= 0x66u))    // Attrib/Skill/Health/Shield/Enchant/Vision
		                                                   // Up/Down, Fizzle, Launch, Explode, TransUp/Down,
		                                                   // Breathe*
		{
			return EAcVoiceClass::Combat;
		}
		if ((SoundType >= 0x42u && SoundType <= 0x45u) ||  // Open, Close, OpenSlam, CloseSlam
			(SoundType >= 0x4Fu && SoundType <= 0x51u) ||  // LogOut, LogIn, LifestoneOn
			(SoundType >= 0x67u && SoundType <= 0x69u))    // Create, Destroy, Lockpicking
		{
			return EAcVoiceClass::Interaction;
		}
		if (SoundType == 0x01u || SoundType == 0x02u ||    // Speak1, Random
			(SoundType >= 0x37u && SoundType <= 0x3Cu) ||  // Footstep1..2, Walk1, Dance1..3
			SoundType == 0x40u || SoundType == 0x41u ||    // Eat1, Drink1
			(SoundType >= 0x46u && SoundType <= 0x4Eu))    // Ambient1..8, Waterfall
		{
			return EAcVoiceClass::Idle;
		}
		return EAcVoiceClass::Normal;
	}
	// Live wasp-room samples (#1498): wing buzz, swing, struck-wasp impact, death, untyped environment.
	static_assert(ClassifySoundType(0x39u) == EAcVoiceClass::Idle);        // Walk1 (wing buzz)
	static_assert(ClassifySoundType(0x01u) == EAcVoiceClass::Idle);        // Speak1
	static_assert(ClassifySoundType(0x1Eu) == EAcVoiceClass::Combat);      // Swoosh1 (sword swing)
	static_assert(ClassifySoundType(0x0Cu) == EAcVoiceClass::Combat);      // Wound1
	static_assert(ClassifySoundType(0x0Fu) == EAcVoiceClass::Combat);      // Death1
	static_assert(ClassifySoundType(0x5Fu) == EAcVoiceClass::Combat);      // Launch
	static_assert(ClassifySoundType(0x42u) == EAcVoiceClass::Interaction); // Open
	static_assert(ClassifySoundType(0x12u) == EAcVoiceClass::Normal);      // Grunt1 (unclassed)
	static_assert(ClassifySoundType(0x2Fu) == EAcVoiceClass::Normal);      // Collision (unclassed)
	static_assert(ClassifySoundType(0x00u) == EAcVoiceClass::Normal);      // untyped DID play

	// Modern concurrency rank (#1498): class first, then player focus -- voices emitted by the local
	// player (their swing, their cast) or their current target (its impact and death) -- then
	// ring_priority. An EQUAL rank does not outrank: retail's own rule, so a full bus culls an equal
	// newcomer instead of cutting an incumbent off.
	struct FVoiceRank
	{
		EAcVoiceClass Class;
		bool bFocus;
		float Priority;
	};
	constexpr bool OutranksVoice(const FVoiceRank& A, const FVoiceRank& B)
	{
		return A.Class != B.Class ? A.Class > B.Class
			: A.bFocus != B.bFocus ? A.bFocus
			: A.Priority > B.Priority;
	}
	constexpr FVoiceRank kIdle{ EAcVoiceClass::Idle, false, 0.0f };
	constexpr FVoiceRank kIdleFocus{ EAcVoiceClass::Idle, true, 0.0f };
	constexpr FVoiceRank kCombat{ EAcVoiceClass::Combat, false, 0.0f };
	constexpr FVoiceRank kCombatFocus{ EAcVoiceClass::Combat, true, 0.0f };
	static_assert(OutranksVoice(kCombat, kIdleFocus));      // class beats focus: a target's buzz stays idle
	static_assert(OutranksVoice(kCombatFocus, kCombat));    // within a class, the player's fight wins
	static_assert(OutranksVoice({ EAcVoiceClass::Idle, false, 1.0f }, kIdle)); // then strictly higher priority
	static_assert(!OutranksVoice(kIdle, kIdle));            // an equal newcomer never evicts
	static_assert(!OutranksVoice(kCombatFocus, kCombatFocus));

	// The eviction victim among incumbents: the lowest rank, and among equal ranks the quietest at spawn,
	// so the cut an outranking voice makes lands on the least audible voice.
	constexpr bool IsBetterVictim(const FVoiceRank& A, float LevelA, const FVoiceRank& B, float LevelB)
	{
		return OutranksVoice(B, A) || (!OutranksVoice(A, B) && LevelA < LevelB);
	}
	static_assert(IsBetterVictim(kIdle, 1.0f, kCombat, 0.01f));  // lower class first
	static_assert(IsBetterVictim(kIdle, 0.01f, kIdle, 0.5f));    // then the quieter one
	static_assert(IsBetterVictim(kIdle, 1.0f, kIdleFocus, 0.01f)); // rank before level: non-focus goes first

	// PR-C: Modern distance attenuation for Attenuated voices (P4 ambience beds placed in the scene).
	// World voices do not use it: their level is the client's resolved gain (#1498). Live-tunable. Units
	// are UE centimeters (AcUtil::AcToUe = 100 cm per AC meter): 4 m full, ~60 m falloff to -60 dB.
	TAutoConsoleVariable<float> CVarAudioAttenInnerCm(
		TEXT("ac.audio.AttenInnerCm"), 400.0f,
		TEXT("Modern ambience attenuation inner radius (UE cm) -- full volume within this range."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarAudioAttenFalloffCm(
		TEXT("ac.audio.AttenFalloffCm"), 6000.0f,
		TEXT("Modern ambience attenuation falloff distance (UE cm) beyond the inner radius."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarAudioAttenAtMaxDb(
		TEXT("ac.audio.AttenAtMaxDb"), -60.0f,
		TEXT("Modern ambience attenuation (dB) at the falloff edge."),
		ECVF_Default);

	// PR-D: Modern per-bus voice concurrency ceiling (ADR 0025 sec 4 / "Voice budget"). Keeps a burst
	// (a crowded town, a dungeon pull) bounded per bus. At the cap a new voice is admitted only by
	// evicting an active voice it strictly outranks (OutranksVoice: class, then player focus, then
	// ring_priority), else it is culled -- both counted as POLICY drops, never loss. The default 16 is a tuning result (#1498): 32 sat
	// saturated by one wasp buzz in a dense room. Live-tunable; 0 disables the cap entirely.
	TAutoConsoleVariable<int32> CVarAudioMaxVoicesPerBus(
		TEXT("ac.audio.MaxVoicesPerBus"), 16,
		TEXT("ADR 0025 P3 Modern voice concurrency: max simultaneous voices per bus (0 = unlimited). A "
		     "burst beyond this evicts an outranked active voice (by sound class, then the player and "
		     "their target, then priority) or culls the incoming one (policy drop)."),
		ECVF_Default);

	// Diagnostic (issue #1472): log one line per owned NON-ambient/NON-interface (world) voice with its
	// full disposition -- ordinal, frame, object_id, Wave DID, flags, and the routing/spawn outcome. The
	// ambient/interface filter isolates a war-magic cast from the ambient-saturated ring that defeated
	// manual cast-timing, so the first-cast-after-arm event can be pinned deterministically. 0 = off.
	TAutoConsoleVariable<int32> CVarAudioTraceCast(
		TEXT("ac.audio.TraceCast"), 0,
		TEXT("Diagnostic: log every owned world (non-ambient/non-interface) voice's disposition so a "
		     "war-magic cast is isolated past the ambient ring (issue #1472). 0 = off."),
		ECVF_Default);

}

UAcAudioDomain::EVoiceDisposition UAcAudioDomain::RenderVoiceInternal(
	const FAcSoundVoice& Voice, const FAcFrameContextV2& Ctx)
{
	const EVoiceDisposition Disposition = RouteVoice(Voice, Ctx);
	if (Disposition != EVoiceDisposition::AwaitingEmitter)
	{
		RecordVoice(Voice, Disposition);
	}
	return Disposition;
}

void UAcAudioDomain::RecordVoice(const FAcSoundVoice& Voice, EVoiceDisposition Disposition)
{
	const FDateTime Now = FDateTime::UtcNow();
	VoiceHistory.Append({0u, Now.ToUnixTimestamp() * 1000 + Now.GetMillisecond(), Voice.SoundId, Voice.ObjectId,
		Voice.Flags, Voice.SoundType, Disposition});
}

FString UAcAudioDomain::DescribeVoiceHistory(int32 Limit) const
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetNumberField(TEXT("capacity"), decltype(VoiceHistory)::Capacity);
	Json->SetNumberField(TEXT("generation"), static_cast<double>(VoiceHistory.GetGeneration()));
	Json->SetNumberField(TEXT("retained"), VoiceHistory.Num());
	Json->SetNumberField(TEXT("overwritten"), static_cast<double>(VoiceHistory.GetOverwrittenCount()));
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FAcVoiceHistoryEvent& Event : VoiceHistory.ReadRecent(Limit))
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("sequence"), static_cast<double>(Event.Sequence));
		Row->SetNumberField(TEXT("time_ms"), static_cast<double>(Event.TimeMilliseconds));
		Row->SetStringField(TEXT("sound_id"), FString::Printf(TEXT("0x%08X"), Event.SoundId));
		Row->SetStringField(TEXT("object_id"), FString::Printf(TEXT("0x%08X"), Event.ObjectId));
		Row->SetNumberField(TEXT("flags"), Event.Flags);
		Row->SetNumberField(TEXT("sound_type"), Event.SoundType);
		Row->SetStringField(TEXT("disposition"), VoiceDispositionName(Event.Disposition));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Json->SetArrayField(TEXT("events"), MoveTemp(Rows));
	FString Output;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output));
	return FString(TEXT("audio_voice_events ")) + Output;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice AudioVoiceEventsCommand(
	TEXT("ac.audio.Events"), TEXT("Read-only history of the voices the audio domain routed: ac.audio.Events [N]."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			const UAcAudioDomain* Audio = Bridge ? Bridge->GetDomain<UAcAudioDomain>() : nullptr;
			int32 Limit = 64;
			if (Args.Num() > 1 || (Args.Num() == 1 && (!LexTryParseString(Limit, *Args[0]) || Limit < 0)))
			{
				Output.Log(TEXT("Usage: ac.audio.Events [N]"));
				return;
			}
			Output.Log(Audio ? *Audio->DescribeVoiceHistory(Limit) : TEXT("audio_voice_events unavailable"));
		}));

FString UAcAudioDomain::DescribeLoudness(uint32 Did, int32 Limit) const
{
	TArray<TPair<int32, float>> Rows;
	for (const TPair<int32, float>& Entry : RetailWaveActiveLevelDb)
	{
		if (Did == 0u || Entry.Key == static_cast<int32>(Did))
		{
			Rows.Emplace(Entry.Key, Entry.Value);
		}
	}
	Rows.Sort([](const TPair<int32, float>& A, const TPair<int32, float>& B) { return A.Value > B.Value; });
	FString Output = FString::Printf(TEXT("audio_loudness measured=%d"), RetailWaveActiveLevelDb.Num());
	for (int32 Index = 0; Index < Rows.Num() && Index < Limit; ++Index)
	{
		const float Trim = FindRemasteredLoudnessTrim(static_cast<uint32>(Rows[Index].Key));
		Output += FString::Printf(TEXT("\n  0x%08X level=%.1f dBFS trim=%.1f dB"), static_cast<uint32>(Rows[Index].Key),
			Rows[Index].Value, 20.0f * FMath::LogX(10.0f, FMath::Max(Trim, 1.0e-6f)));
	}
	return Output;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice AudioLoudnessCommand(
	TEXT("ac.audio.Loudness"),
	TEXT("Measured retail wave levels and their Remastered trim: ac.audio.Loudness [WaveDid] (default: the 16 loudest)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			const UAcAudioDomain* Audio = Bridge ? Bridge->GetDomain<UAcAudioDomain>() : nullptr;
			if (Args.Num() > 1)
			{
				Output.Log(TEXT("Usage: ac.audio.Loudness [WaveDid]"));
				return;
			}
			const uint32 Did = Args.Num() == 1 ? FParse::HexNumber(*Args[0]) : 0u; // hex, 0x optional
			Output.Log(Audio ? *Audio->DescribeLoudness(Did, Did != 0u ? 1 : 16) : TEXT("audio_loudness unavailable"));
		}));

UAcAudioDomain::EVoiceDisposition UAcAudioDomain::RouteVoice(
	const FAcSoundVoice& Voice, const FAcFrameContextV2& Ctx)
{
	// Out-of-world owned-event loss is a DOCUMENTED, COUNTED, CERTIFICATION-EXCLUDED policy (rv-708-1 #3,
	// rv-708-2 #2): there is no world/listener/mirror to place a positional voice against, and deferring
	// world audio across an unbounded out-of-world gap would replay it stale, so it is dropped and
	// counted (OutOfWorldDropped) rather than mis-rendered or silently lost. The ADR loss accounting
	// treats it as a policy loss; a Faithful certification run that records any OutOfWorldDropped in its
	// window is disqualified for that window (ADR sec 8), the honest outcome. In practice world/physics
	// sound does not fire out-of-world, so this stays ~0 outside a transient load blip. (The bounded,
	// recent retained window from an out-of-world ARM is NOT dropped here -- it is deferred to the first
	// in-world tick by the Active consume path.)
	if ((!Ctx.bInWorld && !Voice.bWorldIndependent) || Ctx.World == nullptr)
	{
		++OutOfWorldDropped;
		return EVoiceDisposition::OutOfWorld;
	}

	// frame_index accounting: measure producer-to-UE-consumer age (feeds the P5 late bound) and count
	// events whose frame is already superseded. P3 only COUNTS late events; the regression gate is P5.
	// The consumption frame is the accepted-frame index (same client render-thread counter as
	// AcSoundEvent.frame_index); Ctx.Frame is the frame POINTER, not the index.
	const uint64 CurFrame = Subsystem ? Subsystem->GetLastAcceptedFrameIndex() : 0;
	if (!Voice.bCertificationBoundaryStimulus && CurFrame != 0 &&
		Voice.FrameIndex != 0 && CurFrame >= Voice.FrameIndex)
	{
		const uint64 Age = CurFrame - Voice.FrameIndex;
		if (Age > 0u)
		{
			if (Age > MaxConsumerAgeFrames)
			{
				MaxConsumerAgeFrames = Age;
			}
			++LateEvents;
		}
		if (bCertificationWindowActive)
		{
			++CertificationAgeSamples;
			CertificationMaxConsumerAgeFrames = FMath::Max(
				CertificationMaxConsumerAgeFrames, Age);
		}
	}
	// Original View takes the complete dispatch stream. Native Remastered also takes its worker's
	// terrain ambience. The separate Remastered producers own interface and retail-backed ambience.
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const bool bNativeAmbience = (Voice.Flags & AC_SOUND_AMBIENT) != 0u && Reader && Reader->IsNative();
	const bool bModeScoped = (Voice.Flags & AC_SOUND_INTERFACE) != 0u ||
		((Voice.Flags & AC_SOUND_AMBIENT) != 0u && !bNativeAmbience);
	const uint32 BoundaryCurrentEpoch = Ownership == EOwnership::Direct
		? SoundEpoch
		: (SoundEpoch == RenderEpoch ? RenderEpoch : 0u);
	const EAcAudioBoundaryDisposition BoundaryDisposition = FAcAudioBoundaryPolicy::Classify(
		bModeScoped,
		Voice.bOriginalView, Voice.FrameIndex, CurFrame, Voice.PresentationGeneration,
		PresentationPolicy.GetCommittedGeneration(), PresentationCutoverFrame,
		PresentationCutoverEpoch, BoundaryCurrentEpoch);
	if (Voice.bCertificationBoundaryStimulus &&
		BoundaryDisposition != EAcAudioBoundaryDisposition::BoundaryDrop)
	{
		++CertificationBoundaryEscaped;
	}
	// On Winter ground the Winter bed is Remastered's ambience (ADR 0062, #7941): the region's terrain ambience
	// is mode-scoped while it plays, except a settlement's own sounds (#10010). Original View never sees Winter.
	const bool bWinterReplacedAmbience = bWinterBedOwnsAmbience && !Voice.bOriginalView &&
		(Voice.Flags & AC_SOUND_AMBIENT) != 0u && !FAcAmbientScheduler::IsSettlementSound(Voice.SoundId);
	if (BoundaryDisposition == EAcAudioBoundaryDisposition::ModeScopedDiscard ||
		AcWeatherAudio::IsReplacedRetailWeather(Voice.SoundId, Voice.Flags, Voice.bOriginalView) || bWinterReplacedAmbience)
	{
		// Remastered's weather sound is the Weather bus's recorded rain and thunder, so retail's own
		// storm-sky rain and thunder are mode-scoped like ambience (ADR sec 10, #2851).
		++ModeScopedDiscarded;
		return EVoiceDisposition::ModeScoped;
	}
	if (BoundaryDisposition == EAcAudioBoundaryDisposition::BoundaryDrop)
	{
		// The eligible event predates the presentation generation stamped at consumption. Dropping it
		// prevents a pre-cut attack from sounding under the new presentation; boundary policy, not loss.
		++BoundaryDropped;
		if (Voice.bCertificationBoundaryStimulus)
		{
			++CertificationBoundaryDropped;
		}
		return EVoiceDisposition::BoundaryDrop;
	}
	// A backstop dispatch (no live context) carries no Wave DID -- a defect already counted in
	// BackstopCount; nothing to resolve, so drop it.
	if (Voice.SoundId == 0u)
	{
		return EVoiceDisposition::ZeroDid;
	}

	UWorld* const World = Ctx.World; // non-null: guaranteed by the out-of-world guard at the top

	USoundWave* const Wave = ResolveSound(Voice.SoundId, Voice.bOriginalView || bNativeAmbience);
	if (Wave == nullptr)
	{
		return EVoiceDisposition::Unresolved; // async-loading/unresolvable -- counted by the resolver
	}
	if (Voice.bOriginalView)
	{
		return RenderOriginalViewVoice(*World, *Wave, Voice);
	}

	const FName BusName(bNativeAmbience ? TEXT("Ambience") : TEXT("World"));
	USoundClass* const Bus = GetBusClass(BusName);
	// Remastered only, Faithful fidelity included: the Original View voice returned above.
	const float LoudnessTrim = FindRemasteredLoudnessTrim(Voice.SoundId);
	const float ClientLevel = AcFaithfulMix::GainToLinear(Voice.ClientGain) * LoudnessTrim;

	// PR-E: the Faithful model (ADR sec 8) replays the client's own dry 2D mix (client_pan/client_gain),
	// admitted through the section-8 rotating-cursor ring -- INDEPENDENT of the Modern emitter/center
	// distinction (which is spatialization). Route every World/physics event straight to the Faithful voice
	// and account by ESpawnResult. (No EmitterLost in Faithful: it reproduces the retail mix, which never
	// needed the mirrored emitter.)
	if (!bNativeAmbience && IsFaithful())
	{
		const bool bIs3D = (Voice.Flags & AC_SOUND_3D) != 0u;
		switch (SpawnFaithfulVoice(World, Wave, Bus, Voice.Priority, Voice.ClientPan, Voice.ClientGain, bIs3D, Voice.SoundId,
			LoudnessTrim))
		{
		case ESpawnResult::Played:         ++VoicesRendered; return EVoiceDisposition::FaithfulPlayed;
		case ESpawnResult::DeviceDeclined: ++DeviceDropped;   return EVoiceDisposition::FaithfulDeviceDeclined;
		case ESpawnResult::PolicyCulled:   ++PolicyDropped;   return EVoiceDisposition::FaithfulPolicyCulled;
		}
		return EVoiceDisposition::FaithfulDeviceDeclined;
	}

	// Placement policy (principle 4). FROM_CENTER is explicitly 2D at the listener. A null object id
	// alone is not a center signal: environment entries such as torches expose no emitter id, yet their
	// captured client pan/gain varies with listener position. Preserve that resolved mix as a bounded
	// Modern fallback. A nonzero id requires a placed mirror or a current published object position;
	// actor spawn budgets must not drop audio for objects whose authoritative pose is already known.
	AActor* const Emitter = ObjectMirror ? ObjectMirror->FindMirroredActor(Voice.ObjectId) : nullptr;
	const FVector MirroredLocation = Emitter ? Emitter->GetActorLocation() : FVector::ZeroVector;
	const FAcWorldSoundPlacement Placement = ResolveAcWorldSoundPlacement(Voice.ObjectId, Voice.Flags,
		Emitter ? &MirroredLocation : nullptr, Ctx.PresentationFrame(), World->OriginLocation);
	const EAcVoiceClass Class = ClassifySoundType(Voice.SoundType);
	if (Placement.Kind == EAcWorldSoundPlacement::Center)
	{
		// No current admitted World hook sets FROM_CENTER; retain this reserved policy for future
		// producers rather than interpreting object_id == 0 as centered. A zero center= diagnostic is normal.
		// Account in exactly one terminal category: an accepted-for-playback voice counts rendered; a
		// device-declined spawn (audio off / playback disallowed / CreateComponent null / failed to start)
		// is a device drop (rv-708-4 #1); a concurrency cull is a POLICY drop (PR-D) -- never loss.
		switch (SpawnBusVoice(World, Wave, Bus, BusName, EBusVoiceMix::Flat, FVector::ZeroVector,
			Voice.Priority, ClientLevel, /*bIsUiSound=*/false,
			/*ClientPan=*/0, /*bIs3D=*/false, /*SoundId=*/0u, Class))
		{
		case ESpawnResult::Played:         ++VoicesCenter; ++VoicesRendered; return EVoiceDisposition::CenterPlayed;
		case ESpawnResult::DeviceDeclined: ++DeviceDropped; return EVoiceDisposition::CenterDeviceDeclined;
		case ESpawnResult::PolicyCulled:   ++PolicyDropped; return EVoiceDisposition::CenterPolicyCulled;
		}
		return EVoiceDisposition::CenterDeviceDeclined;
	}
	if (Placement.Kind == EAcWorldSoundPlacement::ClientResolved)
	{
		const bool bIs3D = (Voice.Flags & AC_SOUND_3D) != 0u;
		switch (SpawnBusVoice(World, Wave, Bus, BusName, EBusVoiceMix::ClientResolved, FVector::ZeroVector,
			Voice.Priority, ClientLevel, /*bIsUiSound=*/false,
			Voice.ClientPan, bIs3D, Voice.SoundId, Class))
		{
		case ESpawnResult::Played:         ++VoicesClientResolved; ++VoicesRendered; return EVoiceDisposition::ClientResolvedPlayed;
		case ESpawnResult::DeviceDeclined: ++DeviceDropped; return EVoiceDisposition::ClientResolvedDeviceDeclined;
		case ESpawnResult::PolicyCulled:   ++PolicyDropped; return EVoiceDisposition::ClientResolvedPolicyCulled;
		}
		return EVoiceDisposition::ClientResolvedDeviceDeclined;
	}
	if (Placement.Kind == EAcWorldSoundPlacement::Missing)
	{
		if (!Voice.bAwaitedEmitter && IsAcSoundNewerThanFrame(Voice.FrameIndex, Ctx.PresentationFrame()))
		{
			return EVoiceDisposition::AwaitingEmitter;
		}
		++EmitterLost; // no valid position in either source -- never played at the listener
		return EVoiceDisposition::EmitterLost;
	}
	// Loudness is the client's resolved level for this play (#1498): the sound table's authored volume --
	// which the typed entries resolve internally and never put on the wire -- times retail's distance
	// falloff and indoor factor. Unreal places the voice at the resolved emitter for direction
	// only (reverb/occlusion: #1567). Neutral volume under Unreal distance attenuation played a -26 dB wasp buzz at 0 dB up close.
	const bool bPlayerFocus = Voice.ObjectId == Ctx.PlayerGuid ||
		(PlayerTargetId != 0u && Voice.ObjectId == PlayerTargetId);
	switch (SpawnBusVoice(World, Wave, Bus, BusName, EBusVoiceMix::ClientLevel,
		Placement.Location, Voice.Priority, ClientLevel,
		/*bIsUiSound=*/false, /*ClientPan=*/0, /*bIs3D=*/false, /*SoundId=*/0u, Class, bPlayerFocus))
	{
	case ESpawnResult::Played:
		++VoicesRendered;
		return Placement.Kind == EAcWorldSoundPlacement::Published
			? EVoiceDisposition::PublishedPlayed : EVoiceDisposition::MirroredPlayed;
	case ESpawnResult::DeviceDeclined: ++DeviceDropped; return EVoiceDisposition::MirroredDeviceDeclined;
	case ESpawnResult::PolicyCulled:   ++PolicyDropped; return EVoiceDisposition::MirroredPolicyCulled;
	}
	return EVoiceDisposition::MirroredDeviceDeclined;
}

UAcAudioDomain::EVoiceDisposition UAcAudioDomain::RenderOriginalViewVoice(
	UWorld& World, USoundWave& Wave, const FAcSoundVoice& Voice)
{
	USoundClass* const Bus = GetBusClass(FName(TEXT("OriginalView")));
	const bool bIs3D = (Voice.Flags & AC_SOUND_3D) != 0u;
	switch (SpawnFaithfulVoice(&World, &Wave, Bus, Voice.Priority, Voice.ClientPan, Voice.ClientGain, bIs3D,
		Voice.SoundId, FindOriginalViewCategoryVolume(Voice.Flags)))
	{
	case ESpawnResult::Played:
		++VoicesRendered;
		++OriginalViewRendered;
		return EVoiceDisposition::OriginalViewPlayed;
	case ESpawnResult::DeviceDeclined:
		++DeviceDropped;
		return EVoiceDisposition::OriginalViewDeviceDeclined;
	case ESpawnResult::PolicyCulled:
		++PolicyDropped;
		return EVoiceDisposition::OriginalViewPolicyCulled;
	}
	return EVoiceDisposition::OriginalViewDeviceDeclined;
}

bool UAcAudioDomain::PlayNativeOriginalViewInterfaceSound(EAcInterfaceSoundCue Cue)
{
	if (GetPresentationTarget() != EAcAudioPresentation::OriginalView || Ownership != EOwnership::Active)
	{
		return false;
	}
	FAcBridgeReader* const Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	UWorld* const World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!Reader || !Reader->IsNative() || !World)
	{
		return false;
	}

	// Stock UI_ButtonPress is centered at -20 dB; the two portal cues are centered at full gain.
	FAcSoundVoice Voice{};
	Voice.Flags = AC_SOUND_INTERFACE | AC_SOUND_FROM_CENTER;
	Voice.SoundId = GetInterfaceSoundDid(Cue);
	switch (Cue)
	{
	case EAcInterfaceSoundCue::ButtonPress:
		Voice.ClientGain = -2000;
		break;
	case EAcInterfaceSoundCue::TeleportEnter:
	case EAcInterfaceSoundCue::TeleportExit:
		break;
	default:
		return false;
	}

	USoundWave* const Wave = ResolveSound(Voice.SoundId, /*bRetailOnly=*/true);
	const EVoiceDisposition Disposition = Wave
		? RenderOriginalViewVoice(*World, *Wave, Voice)
		: EVoiceDisposition::Unresolved;
	if (CVarAudioTraceCast.GetValueOnGameThread() >= 2)
	{
		UE_LOG(LogAcAudio, Log, TEXT("[audio] local Original View cue: did=0x%08X gain=%d -> %s"),
			Voice.SoundId, Voice.ClientGain, VoiceDispositionName(Disposition));
	}
	RecordVoice(Voice, Disposition);
	WarnIfVoiceDropped(Voice, Disposition);
	if (Disposition == EVoiceDisposition::OriginalViewPlayed)
	{
		++InterfaceRendered;
		return true;
	}
	++InterfaceRejected;
	return false;
}

const TCHAR* UAcAudioDomain::VoiceDispositionName(EVoiceDisposition Disposition)
{
	switch (Disposition)
	{
	case EVoiceDisposition::OutOfWorld:                  return TEXT("OUT-OF-WORLD");
	case EVoiceDisposition::ModeScoped:                  return TEXT("MODE-SCOPED");
	case EVoiceDisposition::BoundaryDrop:                return TEXT("BOUNDARY-DROP");
	case EVoiceDisposition::ZeroDid:                     return TEXT("ZERO-DID");
	case EVoiceDisposition::Unresolved:                  return TEXT("UNRESOLVED");
	case EVoiceDisposition::OriginalViewPlayed:          return TEXT("OV-PLAYED");
	case EVoiceDisposition::OriginalViewDeviceDeclined:  return TEXT("OV-DEVICE-DECLINED");
	case EVoiceDisposition::OriginalViewPolicyCulled:    return TEXT("OV-POLICY-CULLED");
	case EVoiceDisposition::FaithfulPlayed:              return TEXT("FAITHFUL-PLAYED");
	case EVoiceDisposition::FaithfulDeviceDeclined:      return TEXT("FAITHFUL-DEVICE-DECLINED");
	case EVoiceDisposition::FaithfulPolicyCulled:        return TEXT("FAITHFUL-POLICY-CULLED");
	case EVoiceDisposition::CenterPlayed:                return TEXT("CENTER-PLAYED");
	case EVoiceDisposition::CenterDeviceDeclined:        return TEXT("CENTER-DEVICE-DECLINED");
	case EVoiceDisposition::CenterPolicyCulled:          return TEXT("CENTER-POLICY-CULLED");
	case EVoiceDisposition::ClientResolvedPlayed:        return TEXT("CLIENTMIX-PLAYED");
	case EVoiceDisposition::ClientResolvedDeviceDeclined:return TEXT("CLIENTMIX-DEVICE-DECLINED");
	case EVoiceDisposition::ClientResolvedPolicyCulled:  return TEXT("CLIENTMIX-POLICY-CULLED");
	case EVoiceDisposition::AwaitingEmitter:             return TEXT("AWAITING-EMITTER");
	case EVoiceDisposition::EmitterLost:                 return TEXT("EMITTER-LOST");
	case EVoiceDisposition::MirroredPlayed:              return TEXT("MIRRORED-PLAYED");
	case EVoiceDisposition::PublishedPlayed:             return TEXT("PUBLISHED-PLAYED");
	case EVoiceDisposition::MirroredDeviceDeclined:      return TEXT("MIRRORED-DEVICE-DECLINED");
	case EVoiceDisposition::MirroredPolicyCulled:        return TEXT("MIRRORED-POLICY-CULLED");
	}
	return TEXT("?");
}

void UAcAudioDomain::WarnIfVoiceDropped(const FAcSoundVoice& Voice, EVoiceDisposition Disposition)
{
	const FString Identity = FString::Printf(TEXT("did=0x%08X obj=0x%08X flags=0x%02X"),
		Voice.SoundId, Voice.ObjectId, Voice.Flags);
	switch (Disposition)
	{
	case EVoiceDisposition::Unresolved:
		WarnDroppedSound(EAcAudioDropClass::Unresolved, FString::Printf(
			TEXT("%s -- no playable wave (registry=%d/%d archive_ready=%d ov=%d)"), *Identity,
			CountResidentRegistryWaves(), GetRegistryEntryCount(), bRuntimeSoundReady ? 1 : 0, Voice.bOriginalView ? 1 : 0));
		return;
	case EVoiceDisposition::OriginalViewDeviceDeclined:
	case EVoiceDisposition::FaithfulDeviceDeclined:
	case EVoiceDisposition::CenterDeviceDeclined:
	case EVoiceDisposition::ClientResolvedDeviceDeclined:
	case EVoiceDisposition::MirroredDeviceDeclined:
		WarnDroppedSound(EAcAudioDropClass::DeviceDeclined, FString::Printf(
			TEXT("%s -- the audio device declined the voice (use_sound=%d)"), *Identity,
			(GEngine && GEngine->UseSound()) ? 1 : 0));
		return;
	case EVoiceDisposition::EmitterLost:
		WarnDroppedSound(EAcAudioDropClass::EmitterLost, Identity + TEXT(" -- no position for the emitting object"));
		return;
	case EVoiceDisposition::FaithfulPlayed:
	case EVoiceDisposition::CenterPlayed:
	case EVoiceDisposition::ClientResolvedPlayed:
	case EVoiceDisposition::PublishedPlayed:
	case EVoiceDisposition::MirroredPlayed:
		break;
	default:
		// Out of world, mode-scoped, boundary, zero-DID and policy culls are by design, and Original View plays
		// on its own bus with no player volume of its own.
		return;
	}
	const UMattekarPlayerSettings* const Settings = UMattekarPlayerSettings::Get();
	if (!Settings)
	{
		return;
	}
	const bool bAmbience = (Voice.Flags & AC_SOUND_AMBIENT) != 0u;
	const float Master = Settings->GetMattekarEffectsVolume();
	const float BusVolume = bAmbience ? Settings->GetAmbienceVolume() : Settings->GetWorldVolume();
	if (Master <= 0.0f || BusVolume <= 0.0f)
	{
		WarnDroppedSound(EAcAudioDropClass::Muted, FString::Printf(TEXT("%s -- played at zero volume (master=%.2f %s=%.2f)"),
			*Identity, Master, bAmbience ? TEXT("ambience") : TEXT("world"), BusVolume));
	}
}

void UAcAudioDomain::RetryAwaitingEmitter(const FAcFrameContextV2& Ctx)
{
	if (AwaitingEmitter.IsEmpty())
	{
		return;
	}
	// The session or the view they were meant for ended while they waited: never play them in the next one. One
	// tick held them all, so they share a generation.
	if (SoundEpoch != AwaitingEmitterEpoch ||
		AwaitingEmitter[0].PresentationGeneration != PresentationPolicy.GetCommittedGeneration())
	{
		DiscardAwaitingEmitter();
		return;
	}
	const TArray<FAcSoundVoice> Voices = MoveTemp(AwaitingEmitter);
	AwaitingEmitter.Reset();
	for (const FAcSoundVoice& Voice : Voices)
	{
		RenderVoice(Voice, Ctx);
	}
}

void UAcAudioDomain::DiscardAwaitingEmitter()
{
	const FAcBridgeReader* const Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> Audit =
		Reader ? Reader->GetNativePresentationAudit() : nullptr;
	for (const FAcSoundVoice& Voice : AwaitingEmitter)
	{
		++EmitterLost;
		RecordVoice(Voice, EVoiceDisposition::EmitterLost);
		if (Audit)
		{
			Audit->CompleteDelivery(EAcNativePresentationKind::Sound,
				(static_cast<uint64>(AwaitingEmitterEpoch) << 32) | Voice.Ordinal, EAcNativePresentationResult::Failed,
				FPlatformTime::Seconds(), VoiceDispositionName(EVoiceDisposition::EmitterLost));
		}
	}
	AwaitingEmitter.Reset();
}

void UAcAudioDomain::RenderVoice(const FAcSoundVoice& Voice, const FAcFrameContextV2& Ctx)
{
	const EVoiceDisposition Disposition = RenderVoiceInternal(Voice, Ctx);
	if (Disposition == EVoiceDisposition::AwaitingEmitter)
	{
		AwaitingEmitter.Add_GetRef(Voice).bAwaitedEmitter = true;
		AwaitingEmitterEpoch = SoundEpoch;
		if (CVarAudioTraceCast.GetValueOnGameThread() != 0)
		{
			UE_LOG(LogAcAudio, Log, TEXT("[audio] cast-trace: ord=%u frame=%llu obj=0x%08X did=0x%08X -> %s"),
				Voice.Ordinal, Voice.FrameIndex, Voice.ObjectId, Voice.SoundId, VoiceDispositionName(Disposition));
		}
		return;
	}
	WarnIfVoiceDropped(Voice, Disposition);
	if (const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> Audit =
		Ctx.Reader ? Ctx.Reader->GetNativePresentationAudit() : nullptr)
	{
		EAcNativePresentationResult Result = EAcNativePresentationResult::Failed;
		switch (Disposition)
		{
		case EVoiceDisposition::OriginalViewPlayed:
		case EVoiceDisposition::FaithfulPlayed:
		case EVoiceDisposition::CenterPlayed:
		case EVoiceDisposition::ClientResolvedPlayed:
		case EVoiceDisposition::PublishedPlayed:
		case EVoiceDisposition::MirroredPlayed:
			Result = EAcNativePresentationResult::Started;
			break;
		case EVoiceDisposition::ModeScoped:
		case EVoiceDisposition::BoundaryDrop:
		case EVoiceDisposition::OriginalViewPolicyCulled:
		case EVoiceDisposition::FaithfulPolicyCulled:
		case EVoiceDisposition::CenterPolicyCulled:
		case EVoiceDisposition::ClientResolvedPolicyCulled:
		case EVoiceDisposition::MirroredPolicyCulled:
			Result = EAcNativePresentationResult::Skipped;
			break;
		default:
			break;
		}
		Audit->CompleteDelivery(EAcNativePresentationKind::Sound,
			(static_cast<uint64>(SoundEpoch) << 32) | Voice.Ordinal, Result, FPlatformTime::Seconds(),
			VoiceDispositionName(Disposition));
	}

	// Diagnostic (issue #1472): isolate a war-magic cast from the ambient-saturated ring. Ambient and
	// interface dispatches are the flood that defeated manual cast-timing, so filter them out and log
	// only world dispatches -- a cast is then one deterministic line carrying its DID/flags/emitter and
	// the exact branch it took (rendered vs which discard/drop).
	const int32 TraceMode = CVarAudioTraceCast.GetValueOnGameThread();
	if (TraceMode == 0)
	{
		return;
	}
	// TraceMode 1 (default): world dispatches only -- the ambient/interface flood is filtered so a cast
	// stands out. TraceMode 2: log EVERY owned voice, including ambient/interface, to catch a cast that
	// the client itself tagged ambient/interface (which Remastered mode-scopes away before it renders).
	if (TraceMode < 2 && (Voice.Flags & (AC_SOUND_AMBIENT | AC_SOUND_INTERFACE)) != 0u)
	{
		return;
	}
	AActor* const Emitter = ObjectMirror ? ObjectMirror->FindMirroredActor(Voice.ObjectId) : nullptr;
	UE_LOG(LogAcAudio, Log,
		TEXT("[audio] cast-trace: ord=%u frame=%llu obj=0x%08X did=0x%08X type=%u flags=0x%02X vol=%.3f pan=%d gain=%d gen=%u ov=%d emitter=%s -> %s"),
		Voice.Ordinal, Voice.FrameIndex, Voice.ObjectId, Voice.SoundId, Voice.SoundType, Voice.Flags,
		Voice.Volume, Voice.ClientPan, Voice.ClientGain, Voice.PresentationGeneration,
		Voice.bOriginalView ? 1 : 0,
		Emitter ? *Emitter->GetName() : TEXT("<none>"),
		VoiceDispositionName(Disposition));
}

UAcAudioDomain::ESpawnResult UAcAudioDomain::SpawnBusVoice(UWorld* World, USoundWave* Wave,
	USoundClass* Bus, FName BusName, EBusVoiceMix Mix, const FVector& Location, float Priority,
	float VolumeMultiplier, bool bIsUiSound, int32 ClientPan, bool bIs3D, uint32 SoundId, EAcVoiceClass Class,
	bool bPlayerFocus, UAudioComponent** OutComponent)
{
	if (Wave == nullptr || Bus == nullptr || World == nullptr || GEngine == nullptr || !GEngine->UseSound())
	{
		return ESpawnResult::DeviceDeclined;
	}
	if (!World->bAllowAudioPlayback || World->IsNetMode(NM_DedicatedServer))
	{
		return ESpawnResult::DeviceDeclined;
	}

	// PR-D concurrency admission (Modern bounded-cost; ADR sec 4 / "Voice budget"). Prune finished voices,
	// then enforce the per-bus cap. At the cap, admit the incoming voice ONLY by evicting an active voice
	// it strictly outranks (OutranksVoice: class, then player focus, then ring_priority); the victim is the
	// weakest by rank, then the quietest. An equal newcomer is culled -- the retail funnel's own rule --
	// so a full bus of idle monster noise sheds its quietest voice for any fight, but never churns among
	// itself. Ranking every tie by loudness instead cut ~4 voices/s off mid-sound in a dense room and
	// sounded busier than Original View (#1498). Both are POLICY drops, never loss. Decide the eviction here but perform it only after the
	// component is created, so a device-declined spawn never needlessly stops a voice.
	const float Level = FMath::Max(0.0f, VolumeMultiplier);
	const FVoiceRank Rank{ Class, bPlayerFocus, Priority };
	auto RankOf = [](const FAcActiveVoice& V) { return FVoiceRank{ V.Class, V.bPlayerFocus, V.Priority }; };
	TArray<FAcActiveVoice>& Voices = BusVoices.FindOrAdd(BusName);
	PruneBus(Voices);
	const int32 Cap = CVarAudioMaxVoicesPerBus.GetValueOnGameThread();
	int32 EvictIdx = INDEX_NONE;
	if (Cap > 0 && Voices.Num() >= Cap)
	{
		int32 VictimIdx = 0;
		for (int32 i = 1; i < Voices.Num(); ++i)
		{
			if (IsBetterVictim(RankOf(Voices[i]), Voices[i].Level,
				RankOf(Voices[VictimIdx]), Voices[VictimIdx].Level))
			{
				VictimIdx = i;
			}
		}
		if (!OutranksVoice(Rank, RankOf(Voices[VictimIdx])))
		{
			return ESpawnResult::PolicyCulled; // outranks nothing: cull it, keep incumbents
		}
		EvictIdx = VictimIdx; // the incoming voice strictly outranks the victim -- evict it below
	}

	// A placed voice is spatialized at Location; only an Attenuated one also takes Modern distance
	// falloff. A ClientLevel voice's multiplier already carries retail's falloff, so attenuating it again
	// would double it -- Unreal contributes direction only.
	const bool bPlaced = Mix == EBusVoiceMix::Attenuated || Mix == EBusVoiceMix::ClientLevel;
	float Occlusion = 0.0f;

	// Fire-and-forget: create the component so SoundClassOverride can be set BEFORE Play (the class is
	// read when the active sound starts -- SpawnSoundAtLocation cannot, it plays on spawn). The World
	// bus class routes the voice into SMX_AcWorld (its DefaultSubmix) AND, because World's parent is the
	// Mattekar Effects class, makes the ADR 0021 durable MattekarEffectsVolume govern it. bAutoDestroy
	// reaps the component when the one-shot finishes (retail voices are one-shots).
	FAudioDevice::FCreateComponentParams Params(World);
	if (bPlaced)
	{
		Params.SetLocation(Location);
	}
	UAudioComponent* Comp = FAudioDevice::CreateComponent(Wave, Params);
	if (Comp == nullptr)
	{
		return ESpawnResult::DeviceDeclined; // device declined -- fail-open, one voice dropped (nothing evicted)
	}
	Comp->SoundClassOverride = Bus;
	Comp->bAutoDestroy = true;
	Comp->bStopWhenOwnerDestroyed = false;
	Comp->bIsUISound = bIsUiSound;
	Comp->SetVolumeMultiplier(Level);
	switch (Mix)
	{
	case EBusVoiceMix::ClientResolved:
		// The missing-emitter fallback stays on the Modern World bus and under its concurrency cap, but
		// uses the client's final pan/gain because there is no trustworthy Unreal position to place.
		AcFaithfulMix::ConfigureClientPan(
			*Comp, ListenerLocation, ListenerRotation, ClientPan, bIs3D);
		break;
	case EBusVoiceMix::Attenuated:
	case EBusVoiceMix::ClientLevel:
		Comp->SetWorldLocation(Location);
		Comp->bAllowSpatialization = true;
		Comp->bOverrideAttenuation = true;
		{
			FSoundAttenuationSettings& Atten = Comp->AttenuationOverrides;
			Atten.bAttenuate = Mix == EBusVoiceMix::Attenuated;
			Atten.bSpatialize = true;
			Atten.AttenuationShape = EAttenuationShape::Sphere;
			if (Mix == EBusVoiceMix::Attenuated)
			{
				Atten.DistanceAlgorithm = EAttenuationDistanceModel::NaturalSound;
				Atten.AttenuationShapeExtents =
					FVector(FMath::Max(0.0f, CVarAudioAttenInnerCm.GetValueOnGameThread()), 0.0f, 0.0f);
				Atten.FalloffDistance = FMath::Max(1.0f, CVarAudioAttenFalloffCm.GetValueOnGameThread());
				Atten.dBAttenuationAtMax = CVarAudioAttenAtMaxDb.GetValueOnGameThread();
			}
		}
		// #1567: distance low-pass, reverb send, and starting occlusion (Modern only -- Faithful and
		// Original View never spawn through this path).
		Occlusion = ConfigureModernSpatialVoice(*World, *Comp, Location, Level);
		break;
	case EBusVoiceMix::Flat:
		Comp->bAllowSpatialization = false;
		break;
	}
	// Bind the engine's authoritative success signal BEFORE Play(). OnAudioFinishedNative broadcasts ONLY on
	// a successful completion (UAudioComponent::PlaybackCompleted broadcasts it iff !bFailedToStart), so it
	// is the precise "did this actually render" answer -- not the asset's duration (rv-15572-3). The handle
	// is removed before we return, so the by-ref capture can never dangle past this scope: an ongoing voice
	// finishes later, but we have already unbound (and only want the result observable within Play()).
	bool bFinishedOk = false;
	const FDelegateHandle FinishedHandle = Comp->OnAudioFinishedNative.AddLambda(
		[&bFinishedOk](UAudioComponent*) { bFinishedOk = true; });
	Comp->Play();
	const bool bPlaying = Comp->IsPlaying(); // == IsActive(), set synchronously in PlayInternal
	Comp->OnAudioFinishedNative.Remove(FinishedHandle);

	// Confirm the voice actually STARTED before committing anything (rv-15572-1 #2). CreateComponent does not
	// play, and Play() can return without activating. `!IsActive()` alone is ambiguous (rv-15572-2/-3): the
	// device may have DECLINED the sound (failed to start -> a device drop), OR it may have COMPLETED
	// synchronously during Play() in the editor's game-thread audio path (a successful render). bFinishedOk
	// disambiguates from the engine's own bFailedToStart result. Either non-playing outcome occupies no slot,
	// so NEVER evict an incumbent or track it here.
	if (!bPlaying)
	{
		Comp->DestroyComponent();
		return bFinishedOk ? ESpawnResult::Played : ESpawnResult::DeviceDeclined;
	}
	// The new voice is accepted for playback, so now enact the eviction chosen above (stop the weakest
	// incumbent to make room). Its early stop is a policy action, not loss -- it had already counted as
	// accepted (rendered) when it began. (Admission is committed synchronously: a per-tick cap must bound
	// the burst this frame. If a separate audio thread later rejects this accepted voice, it stops and
	// PruneBus reclaims its slot on the next admission to this bus, so the cap stays correct -- see the
	// ESpawnResult "Played" note.)
	if (EvictIdx != INDEX_NONE && Voices.IsValidIndex(EvictIdx))
	{
		if (UAudioComponent* Old = Voices[EvictIdx].Comp.Get())
		{
			Old->Stop();
			Old->DestroyComponent();
		}
		Voices.RemoveAtSwap(EvictIdx);
		++PolicyEvicted;
	}
	// Track the live voice so it counts toward this bus's concurrency budget until it finishes (bAutoDestroy
	// reaps it -> the weak ref goes stale -> PruneBus drops it).
	Voices.Add(FAcActiveVoice{ Comp, Priority, Level, Class, SoundId, bPlayerFocus, bPlaced, Occlusion });
	if (OutComponent)
	{
		*OutComponent = Comp;
	}
	return ESpawnResult::Played;
}

UAcAudioDomain::ESpawnResult UAcAudioDomain::SpawnFaithfulVoice(UWorld* World, USoundWave* Wave,
	USoundClass* Bus, float RingPriority, int32 ClientPan, int32 ClientGain, bool bIs3D, uint32 SoundId,
	float CategoryVolume)
{
	if (Wave == nullptr || Bus == nullptr || World == nullptr || GEngine == nullptr || !GEngine->UseSound())
	{
		return ESpawnResult::DeviceDeclined;
	}
	if (!World->bAllowAudioPlayback || World->IsNetMode(NM_DedicatedServer))
	{
		return ESpawnResult::DeviceDeclined;
	}

	// Section-8 admission (ADR sec 8): refresh occupancy from live voices, then a PURE decision. The
	// cursor/occupancy are committed only after the voice is confirmed playing (Decide/Commit split), so a
	// failed spawn leaves the ring untouched. A deny means the retail funnel's ring would have dropped this
	// play (all 16 slots occupied at equal-or-higher priority) -- a policy drop, not loss.
	FaithfulRing.Refresh();
	bool bEvicted = false;
	const int32 Slot = FaithfulRing.Decide(RingPriority, bEvicted);
	if (Slot == INDEX_NONE)
	{
		++FaithfulDenied;
		return ESpawnResult::PolicyCulled;
	}

	// Dry presentation: apply the client's own gain + pan directly, no reverb/occlusion/Modern distance.
	FAudioDevice::FCreateComponentParams Params(World);
	UAudioComponent* Comp = FAudioDevice::CreateComponent(Wave, Params);
	if (Comp == nullptr)
	{
		return ESpawnResult::DeviceDeclined; // ring not committed -> cursor/occupancy untouched
	}
	Comp->SoundClassOverride = Bus;
	Comp->bAutoDestroy = true;
	Comp->bStopWhenOwnerDestroyed = false;
	Comp->bIsUISound = false;
	Comp->SetVolumeMultiplier(AcFaithfulMix::GainToLinear(ClientGain) * CategoryVolume);
	AcFaithfulMix::ConfigureClientPan(
		*Comp, ListenerLocation, ListenerRotation, ClientPan, bIs3D);

	// Confirmed-play discipline (rv-15572): commit the ring + evict only on a confirmed start.
	bool bFinishedOk = false;
	const FDelegateHandle FinishedHandle = Comp->OnAudioFinishedNative.AddLambda(
		[&bFinishedOk](UAudioComponent*) { bFinishedOk = true; });
	Comp->Play();
	const bool bPlaying = Comp->IsPlaying();
	Comp->OnAudioFinishedNative.Remove(FinishedHandle);
	if (!bPlaying)
	{
		Comp->DestroyComponent();
		if (bFinishedOk)
		{
			++FaithfulRendered; // completed synchronously during Play() -> a render, but occupies no slot
			return ESpawnResult::Played;
		}
		return ESpawnResult::DeviceDeclined;
	}
	// Confirmed playing -> enact the eviction (stop the displaced incumbent) and commit the placement
	// (advances the ring cursor to Slot+1 and records the voice).
	if (bEvicted)
	{
		if (UAudioComponent* Old = FaithfulRing.Slots[Slot].Comp.Get())
		{
			Old->Stop();
			Old->DestroyComponent();
		}
		++PolicyEvicted;
	}
	FaithfulRing.Commit(Slot, RingPriority, Comp);
	FaithfulRing.Slots[Slot].SoundId = SoundId; // tag for stop-by-DID (issue #1502); Commit occupied it just above
	++FaithfulRendered;
	return ESpawnResult::Played;
}

void UAcAudioDomain::StopAllOwnedVoices(bool bKeepInterfaceSounds)
{
	static const FName InterfaceBus(TEXT("Interface"));
	TArray<FAcActiveVoice> KeptVoices;
	TArray<EAcInterfaceSoundCue> KeptCues;
	if (bKeepInterfaceSounds)
	{
		BusVoices.RemoveAndCopyValue(InterfaceBus, KeptVoices);
		KeptCues = MoveTemp(DeferredInterfaceCues);
	}
	// Stop every Modern per-bus voice and drop the tracking. Our components set bStopWhenOwnerDestroyed
	// =false and are world-registered, so a genuine reset must stop them explicitly (else the prior
	// session's audio bleeds into the next, and resetting only the tracking would let the cap be
	// transiently exceeded by still-playing orphans).
	for (TPair<FName, TArray<FAcActiveVoice>>& Bus : BusVoices)
	{
		for (FAcActiveVoice& V : Bus.Value)
		{
			if (UAudioComponent* Comp = V.Comp.Get())
			{
				Comp->Stop();
				Comp->DestroyComponent();
			}
		}
	}
	BusVoices.Empty();
	if (!KeptVoices.IsEmpty())
	{
		BusVoices.Add(InterfaceBus, MoveTemp(KeptVoices));
	}
	DeferredInterfaceCues = MoveTemp(KeptCues);
	DiscardAwaitingEmitter();

	// Stop every Faithful ring voice and reset the ring (cursor + occupancy).
	for (FAcFaithfulVoiceRing::FSlot& Slot : FaithfulRing.Slots)
	{
		if (UAudioComponent* Comp = Slot.Comp.Get())
		{
			Comp->Stop();
			Comp->DestroyComponent();
		}
	}
	FaithfulRing.Reset();
	PortalFillLastSeconds = 0.0;
	bPortalFillActive = false;
	NativeRainNextSeconds = 0.0;
	AmbientScheduler.Reset();
	bAmbientRuntimeActive = false;
}

void UAcAudioDomain::StopVoicesByDid(uint32 Did)
{
	if (Did == 0u)
	{
		return; // 0 is the untagged default; never mass-stop on it
	}
	// Modern per-bus voices: stop + drop every tracked voice carrying this DID across all buses.
	for (TPair<FName, TArray<FAcActiveVoice>>& Bus : BusVoices)
	{
		Bus.Value.RemoveAll([Did](const FAcActiveVoice& V)
		{
			if (V.SoundId != Did)
			{
				return false;
			}
			if (UAudioComponent* Comp = V.Comp.Get())
			{
				Comp->Stop();
				Comp->DestroyComponent();
			}
			return true;
		});
	}
	// Faithful ring: stop + free every occupied slot carrying this DID (the cursor is left as-is; a freed
	// slot is reused by the next Decide()).
	for (FAcFaithfulVoiceRing::FSlot& Slot : FaithfulRing.Slots)
	{
		if (Slot.bOccupied && Slot.SoundId == Did)
		{
			if (UAudioComponent* Comp = Slot.Comp.Get())
			{
				Comp->Stop();
				Comp->DestroyComponent();
			}
			Slot.bOccupied = false;
			Slot.Priority = 0.0f;
			Slot.SoundId = 0;
			Slot.Comp = nullptr;
		}
	}
}

void UAcAudioDomain::PruneBus(TArray<FAcActiveVoice>& Voices)
{
	Voices.RemoveAll([](const FAcActiveVoice& V)
	{
		const UAudioComponent* C = V.Comp.Get();
		return C == nullptr || !C->IsPlaying();
	});
}

bool UAcAudioDomain::GetListenerPose(const FAcFrameContextV2& Ctx, FVector& OutLoc, FRotator& OutRot) const
{
	if (!Ctx.bInWorld || Camera == nullptr)
	{
		return false;
	}
	if (const AActor* Cam = Camera->GetCameraActor())
	{
		OutLoc = Cam->GetActorLocation();
		OutRot = Cam->GetActorRotation();
		return true;
	}
	return false;
}

int32 UAcAudioDomain::GetActiveVoiceCount(FName Bus) const
{
	const TArray<FAcActiveVoice>* Voices = BusVoices.Find(Bus);
	if (Voices == nullptr)
	{
		return 0;
	}
	int32 Live = 0;
	for (const FAcActiveVoice& V : *Voices)
	{
		const UAudioComponent* C = V.Comp.Get();
		if (C != nullptr && C->IsPlaying())
		{
			++Live;
		}
	}
	return Live;
}
