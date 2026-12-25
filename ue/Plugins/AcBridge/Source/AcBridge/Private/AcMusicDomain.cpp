#include "AcMusicDomain.h"

#include "AcAssetLibrary.h"
#include "AcAudioDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcFrameContext.h"
#include "AcMusicStream.h"
#include "AcMusicSynthComponent.h"
#include "AcMusicInteriorTable.h"
#include "AcMusicNamedRegionTable.h"
#include "AcMusicResidentTable.h"
#include "AcMusicLabWidget.h"
#include "AcMusicShore.h"
#include "AcMusicWorldState.h"
#include "AcMusicTownContext.h"
#include "AcPreWorldModel.h"
#include "AcTeleportGate.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcFrameMath.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Sound/SoundSubmix.h"

static TAutoConsoleVariable<int32> CVarMusicEnabled(TEXT("ac.music.Enabled"), 1,
	TEXT("Enable the original adaptive score in Remastered audio (0/1). Music Volume controls its level."));
static TAutoConsoleVariable<int32> CVarMusicPreview(TEXT("ac.music.Preview"), 0,
	TEXT("Audition music in an existing live game world regardless of Audio Sources rendition (0/1)."));
static TAutoConsoleVariable<int32> CVarMusicBiome(TEXT("ac.music.Biome"), -1,
	TEXT("-1 follows terrain; 0 grassland, 1 forest, 2 desert, 3 snow, 4 interior, 5 highlands, 6 marsh, 7 coast."));
static TAutoConsoleVariable<int32> CVarMusicInterior(TEXT("ac.music.Interior"), -1,
	TEXT("-1 follows the interior table; which interior score plays inside: 0 dungeon, 1 hive, 2 cavern, 3 delve, 4 citadel, 5 ancient, 6 sewer, 7 forge, 8 housing, 9 friendly, 10 tavern, 11 casino, 12 academy, 13 meeting hall, 14 marketplace, 15 wedding hall, 16 arena, 17 library (a tavern, meeting hall or library plays its town's culture, ac.music.Region)."));
static TAutoConsoleVariable<int32> CVarMusicNamedRegion(TEXT("ac.music.NamedRegion"), -1,
	TEXT("-1 follows the named region table; the named region reported outdoors: 0 none, 1 Aerlinthe, 2 Dark Isle, 3 Vissidal, 4 Asheron's Isle, 5 Aphus Lassel, 6 Marae Lassel, 7 Singularity Caul, 8 Vesayen Isles, 9 Halaetan Isles, 10 Obsidian Plains, 11 Northern Direlands. A region with a score of its own plays it (see docs/dynamic-music.md); the others are reported only."));
static TAutoConsoleVariable<float> CVarMusicDanger(TEXT("ac.music.Danger"), -1.0f,
	TEXT("-1 follows nearby creatures/combat/vitals; 0..1 auditions a danger level."));
static TAutoConsoleVariable<int32> CVarMusicCreature(TEXT("ac.music.Creature"), -1,
	TEXT("-1 follows radar; 0 none, 1 drudge, 2 insect, 3 beast, 4 undead, 5 other, 6 lugian, 7 virindi, 8 banderling, 9 tusker, 10 golem, 11 shadow, 12 grievver, 13 tumerok, 14 monouga, 15 burun, 16 mosswart, 17 idol, 18 olthoi, 19 shreth, 20 armoredillo, 21 wisp, 22 sclavus, 23 rat, 24 moarsman, 25 elemental, 26 hollow minion, 27 simulacrum, 28 touched (plays hollow minion), 29 niffis, 30 reedshark, 31 crystal, 32 ursuin, 33 gromnie, 34 shallows shark, 35 viamontian knight, 36 slithis, 37 eater, 38 zefir, 39 mattekar, 40 carenzi, 41 remoran, 42 ruschk, 43 mite, 44 chittick, 45 thrungus, 46 mukkir, 47 k'nath, 48 fiun, 49 gear knight, 50 margul, 51 siraluun, 52 harvest, 53 toys, 54 snowman, 55 fire elemental, 56 frost elemental, 57 lightning elemental, 58 acid elemental, 59 outlaw, 60 anekshay, 61 gurog."));
static TAutoConsoleVariable<int32> CVarMusicResident(TEXT("ac.music.Resident"), -1,
	TEXT("-1 follows the dungeon resident table; the family (as ac.music.Creature) whose cue a quiet dungeon hints at. 0 none."));
static TAutoConsoleVariable<int32> CVarMusicServant(TEXT("ac.music.Servant"), -1,
	TEXT("-1 follows radar; a servant family (as ac.music.Creature) accenting the leading creature's cue. 0 none."));
static TAutoConsoleVariable<int32> CVarMusicInstrument(TEXT("ac.music.Instrument"), 0,
	TEXT("Local synchronized instrument: 0 off, 1 lute, 2 flute, 3 drum. No network performance is sent."));
static TAutoConsoleVariable<int32> CVarMusicMelody(TEXT("ac.music.Melody"), 0,
	TEXT("Local instrument figure (0..9). Joins the shared musical clock."));
static TAutoConsoleVariable<int32> CVarMusicSeed(TEXT("ac.music.Seed"), 1,
	TEXT("Deterministic phrase-variation seed."));
static TAutoConsoleVariable<int32> CVarMusicAcoustic(TEXT("ac.music.Acoustic"), 2,
	TEXT("Developer comparison: 0 synthesis, 1 mixed, 2 shipped samples-only playback (default). Changes join on a bar."));
static TAutoConsoleVariable<float> CVarMusicTown(TEXT("ac.music.Town"), -1.0f,
	TEXT("-1 follows proximity to canonical cities; 0 wilderness, 1 busy town. Arranged for Desert, Sho, Aluvian and Gharu'ndim."));
static TAutoConsoleVariable<int32> CVarMusicRegion(TEXT("ac.music.Region"), -1,
	TEXT("-1 follows nearby towns; 0 biome palette, 1 Sho, 2 Aluvian, 3 Gharu'ndim. Independent of town activity and terrain."));

// Console output goes to the caller's device (so the editor's ExecConsole returns it)
// and to the log when that device is not already the log.
static void LogAcMusicConsole(FOutputDevice& Ar, const FString& Line)
{
	Ar.Log(Line);
	if (&Ar != GLog)
	{
		UE_LOG(LogAcAudio, Display, TEXT("%s"), *Line);
	}
}

static UAcMusicDomain* FindAcMusicDomain(UWorld* World)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcMusicDomain>() : nullptr;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMusicStatusCommand(TEXT("ac.music.Status"),
	TEXT("Report adaptive music inputs and audio-renderer state."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
	{
		const UAcMusicDomain* Music = FindAcMusicDomain(World);
		LogAcMusicConsole(Ar, FString(TEXT("AC_MUSIC ")) +
			(Music ? Music->DescribeState() : FString(TEXT("unavailable (start PIE or enter a game world)"))));
	}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMusicRecordCommand(TEXT("ac.music.Record"),
	TEXT("Capture the Music bus: start [seconds], then stop (or let it stop itself) to export a unique WAV and its audition report in Saved/Music. At most 60 seconds."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Ar)
	{
		UAcMusicDomain* Music = FindAcMusicDomain(World);
		const bool bStart = Arguments.Num() >= 1 && Arguments[0] == TEXT("start");
		const bool bStop = Arguments.Num() == 1 && Arguments[0] == TEXT("stop");
		if (!Music || !(bStart || bStop) || Arguments.Num() > 2)
		{
			LogAcMusicConsole(Ar, TEXT("AC_MUSIC_RECORD requires a live game world and start [seconds] or stop"));
			return;
		}
		const float Seconds = Arguments.Num() == 2 ? FCString::Atof(*Arguments[1]) : 60.0f;
		const bool bAccepted = Music->SetRecording(bStart, Seconds);
		LogAcMusicConsole(Ar, FString::Printf(TEXT("AC_MUSIC_RECORD %s %s"), bAccepted ? TEXT("ok") : TEXT("refused"),
			*Music->GetLabState().StatusText.ToString()));
	}));

void UAcMusicDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Audio = Owner.GetDomain<UAcAudioDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	UiModel = Owner.GetDomain<UAcUiModel>();
	if (UiModel)
	{
		UiModel->OnCombatHit.AddUniqueDynamic(this, &UAcMusicDomain::HandleCombatHit);
	}
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	FString NamedRegionError;
	TSharedRef<FAcMusicNamedRegionTable> NamedRegions = MakeShared<FAcMusicNamedRegionTable>();
	if (!NamedRegions->LoadShipped(NamedRegionError))
	{
		// Every landblock then reports no named region.
		UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC_NAMED_REGIONS No named region table loaded: %s"), *NamedRegionError);
	}
	NamedRegionTable = NamedRegions;
	FString TownError;
	TSharedRef<FAcMusicTownCatalog> Towns = MakeShared<FAcMusicTownCatalog>();
	if (!LoadAcMusicTownCatalog(*Towns, *NamedRegions, TownError))
	{
		UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC_TOWNS No town centers loaded: %s"), *TownError);
	}
	TownCatalog = Towns;
	FString CreatureError;
	TSharedRef<FAcMusicCreatureTable> Creatures = MakeShared<FAcMusicCreatureTable>();
	if (!Creatures->LoadShipped(CreatureError))
	{
		// Creature families then follow display names only.
		UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC_CREATURES No creature type table loaded: %s"), *CreatureError);
	}
	CreatureTable = Creatures;
	FString InteriorError;
	TSharedRef<FAcMusicInteriorTable> Interiors = MakeShared<FAcMusicInteriorTable>();
	if (!Interiors->LoadShipped(InteriorError))
	{
		// Every enclosed interior then plays the generic dungeon, and no building has its own score.
		UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC_INTERIORS No interior class table loaded: %s"), *InteriorError);
	}
	InteriorTable = Interiors;
	FString ResidentError;
	TSharedRef<FAcMusicResidentTable> Residents = MakeShared<FAcMusicResidentTable>();
	if (!Residents->LoadShipped(*Interiors, ResidentError))
	{
		// Dungeons then simply have no resident hint.
		UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC_RESIDENTS No dungeon resident table loaded: %s"), *ResidentError);
	}
	else
	{
		UE_LOG(LogAcAudio, Log, TEXT("AC_MUSIC_RESIDENTS %d dungeons have a resident family"), Residents->Num());
	}
	ResidentTable = Residents;
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

void UAcMusicDomain::Deinitialize()
{
	SetRecording(false);
	// The writer joins its pending work on destruction and has no UObject callback.
	// A take still saving then gets its report like any other.
	RecordingWriter.Reset();
	if (bSavingRecording)
	{
		FinishRecordingExport();
	}
	bSavingRecording = false;
	RecordingBus = nullptr;
	if (LabWidget)
	{
		LabWidget->RemoveFromParent();
		LabWidget = nullptr;
	}
	DestroySynth();
	Audio = nullptr;
	LegacyView = nullptr;
	if (UiModel)
	{
		UiModel->OnCombatHit.RemoveDynamic(this, &UAcMusicDomain::HandleCombatHit);
	}
	UiModel = nullptr;
	Streamer = nullptr;
	Assets = nullptr;
	Subsystem = nullptr;
}

void UAcMusicDomain::DestroySynth()
{
	if (Synth)
	{
		Synth->Stop();
		Synth->DestroyComponent();
		Synth = nullptr;
	}
	if (MusicActor)
	{
		MusicActor->Destroy();
		MusicActor = nullptr;
	}
}

void UAcMusicDomain::OnBridgeLost()
{
	SetRecording(false);
	CloseLab();
	// A teardown may be followed by no further domain ticks. Destroy the source now, unless the
	// lobby is up: its main theme carries on into character select, and the teardown on the first
	// frame out of the world must not restart it (#7208). The lobby's ticks keep or end it.
	if (!IsLobbyScreenUp())
	{
		DestroySynth();
		Parameters = FAcMusicParameters{};
	}
	SmoothedDanger = 0.0f;
	SmoothedTownActivity = 0.0f;
	bAtOpenAirWedding = false;
	ResolvedBiome = Parameters.Biome;
	SampleCountdown = 0.0f;
	NearbyCreatures = 0;
	LastHealth = -1;
	bAttackedSinceSample = false;
	DamageDanger = 0.0f;
	PlayerId = 0;
	BiomeEpoch = {};
}

bool UAcMusicDomain::IsLobbyScreenUp() const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsScreenPresent();
}

void UAcMusicDomain::TickWithoutFrame(UWorld* World, float DeltaSeconds)
{
	// While the lobby is up, and while its theme still plays so that it can end once nothing before
	// the world remains. No frame means nothing of the world: only the main theme's path runs.
	if (!World || !(Parameters.bMainTheme || IsLobbyScreenUp()))
	{
		return;
	}
	FAcFrameContextV2 Context{};
	Context.World = World;
	Context.DeltaTime = DeltaSeconds;
	TickDomain(Context, DeltaSeconds);
}

void UAcMusicDomain::HandleCombatHit(const FAcUiCombatHit& Hit)
{
	// Every record without the outgoing flag is something done to the character: a blow landed or
	// evaded, a spell's damage, or a spell it resisted (the bridge records a resist as an evasion).
	if (!Hit.bOutgoing)
	{
		bAttackedSinceSample = true;
	}
}

bool UAcMusicDomain::EnsureSynth(UWorld& World)
{
	if (Synth)
	{
		return true;
	}
	if (!Audio || !Audio->HasBusGraph())
	{
		if (!bLoggedRouteFailure)
		{
			UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC waiting for the authored Music bus"));
			bLoggedRouteFailure = true;
		}
		return false;
	}
	FActorSpawnParameters SpawnParameters{};
	SpawnParameters.ObjectFlags |= RF_Transient;
	MusicActor = World.SpawnActor<AActor>(SpawnParameters);
	if (!MusicActor)
	{
		return false;
	}
	Synth = NewObject<UAcMusicSynthComponent>(MusicActor);
	MusicActor->SetRootComponent(Synth);
	Synth->SoundClass = Audio->GetBusClass(TEXT("Music"));
	Synth->SoundSubmix = Audio->GetBusSubmix(TEXT("Music"));
	Synth->RegisterComponent();
	bLoggedRouteFailure = false;
	UE_LOG(LogAcAudio, Log, TEXT("AC_MUSIC started: original adaptive score, regional meter and tempo, Music bus"));
	return true;
}

EAcMusicBiome UAcMusicDomain::ResolveBiome(const FAcFrameContextV2& Context, EAcMusicInterior& OutInterior) const
{
	const FWorldPresentationContextV1& Presentation = Context.WorldPresentation();
	if (ResolveAcMusicInterior(*InteriorTable, Presentation.bInEnvCell, Presentation.bEnclosedInteriorKnown,
		Presentation.PlayerCellId, OutInterior))
	{
		return EAcMusicBiome::Interior;
	}
	const FAcCoherentPresentationFrameV1& Frame = Context.PresentationFrame();
	uint8 TerrainType = 0xff;
	if (Assets && Streamer && Frame.bHavePlayerLandblock &&
		Streamer->SampleTerrainType(Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin, TerrainType))
	{
		const EAcTerrainFootingV1 Footing = Assets->FindTerrainFooting(TerrainType);
		// A beach or a lake shore: sand or water underfoot and water close by. The previous
		// biome holds the coast while the water stays within reach, unless the player teleported.
		if (IsAcMusicCoast(Footing, FindNearestWaterMeters(Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin),
			IsAcMusicCoastHeld(ResolvedBiome, BiomeEpoch, Frame.SourceEpoch)))
		{
			return EAcMusicBiome::Coast;
		}
		switch (Footing)
		{
		case EAcTerrainFootingV1::Forest:
			return EAcMusicBiome::Forest;
		case EAcTerrainFootingV1::Marsh:
			return EAcMusicBiome::Marsh;
		case EAcTerrainFootingV1::YellowSand:
		case EAcTerrainFootingV1::GreySand:
		case EAcTerrainFootingV1::Volcanic:
			return EAcMusicBiome::Desert;
		case EAcTerrainFootingV1::Snow:
		case EAcTerrainFootingV1::Ice:
			return EAcMusicBiome::Snow;
		case EAcTerrainFootingV1::Rock:
			// Barren and sedimentary rock, obsidian plains and rock-strewn sand: highlands.
			return EAcMusicBiome::Highlands;
		default:
			break;
		}
	}
	return EAcMusicBiome::Grassland;
}

float UAcMusicDomain::FindNearestWaterMeters(uint32 Landblock, const FVector& AcLocalOrigin) const
{
	const int32 BlockX = static_cast<int32>((Landblock >> 8) & 0xFFu);
	const int32 BlockY = static_cast<int32>(Landblock & 0xFFu);
	for (const float Radius : AcMusicShoreRings)
	{
		for (int32 Direction = 0; Direction < 8; ++Direction)
		{
			const float Angle = Direction * UE_PI / 4.0f;
			const float X = AcLocalOrigin.X + Radius * FMath::Cos(Angle);
			const float Y = AcLocalOrigin.Y + Radius * FMath::Sin(Angle);
			// A sample past the landblock edge reads the neighbouring landblock.
			const int32 StepX = FMath::FloorToInt32(X / AcUtil::AcLandblockMeters);
			const int32 StepY = FMath::FloorToInt32(Y / AcUtil::AcLandblockMeters);
			const int32 SampleX = BlockX + StepX;
			const int32 SampleY = BlockY + StepY;
			uint8 TerrainType = 0xff;
			// A point outside the world, or not streamed, is not water.
			if (SampleX < 0 || SampleX > 0xFE || SampleY < 0 || SampleY > 0xFE
				|| !Streamer->SampleTerrainType(static_cast<uint32>((SampleX << 8) | SampleY),
					FVector(X - StepX * AcUtil::AcLandblockMeters, Y - StepY * AcUtil::AcLandblockMeters, 0.0f), TerrainType))
			{
				continue;
			}
			if (Assets->FindTerrainFooting(TerrainType) == EAcTerrainFootingV1::Water)
			{
				return Radius;
			}
		}
	}
	return MAX_flt;
}

void UAcMusicDomain::TickDomain(const FAcFrameContextV2& Context, float DeltaSeconds)
{
	TickLab(DeltaSeconds);
	const bool bOriginalView = LegacyView && LegacyView->GetHudPresentationMode() == EAcLegacyViewMode::Original;
	if (bOriginalView && Synth && Synth->IsPlaying())
	{
		Synth->Stop();
	}
	const bool bGameWorld = Context.World && Context.World->IsGameWorld();
	const bool bRemastered = UMattekarPlayerSettings::Get()->GetAudioSourcesRendition() ==
		EMattekarRendition::Remastered;
	const bool bEnabled = !bOriginalView && CVarMusicEnabled.GetValueOnGameThread() != 0 &&
		(bRemastered || CVarMusicPreview.GetValueOnGameThread() != 0);
	// The lobby, the character list, creation and the walk into the world play the main theme
	// (Music card 92), one piece from the lobby's first frame on (#7208). The pre-world model's
	// mode tells character select apart from a disconnect or a stalled writer, which bInWorld
	// alone cannot; a stale or invalid snapshot keeps its last mode, so only a valid, fresh one
	// counts. The lobby counts while its screen is up.
	const UAcPreWorldModel* PreWorld = Subsystem ? Subsystem->GetPreWorldModel() : nullptr;
	const EAcPreWorldPresentationMode PreWorldMode = PreWorld && PreWorld->IsValid() && !PreWorld->IsStale()
		? PreWorld->GetMode() : EAcPreWorldPresentationMode::Disconnected;
	const UAcTeleportGate* Gate = Subsystem ? Subsystem->GetTeleportGate() : nullptr;
	const bool bAtSelect = bGameWorld && !Context.bInWorld && (IsLobbyScreenUp() || (Gate && Gate->HasLeftWorld())
		|| PreWorldMode == EAcPreWorldPresentationMode::CharacterList
		|| PreWorldMode == EAcPreWorldPresentationMode::Creating || PreWorldMode == EAcPreWorldPresentationMode::Entering);
	if (!bGameWorld || !(Context.bInWorld || bAtSelect) || !bEnabled || !UiModel)
	{
		Parameters.bActive = false;
		if (Synth)
		{
			Synth->SetParameters(Parameters);
		}
		SmoothedDanger = 0.0f;
		SmoothedTownActivity = 0.0f;
		// An attack while the music is off is no fight to resume with.
		bAttackedSinceSample = false;
		// The venue's edge holds only across consecutive samples.
		bAtOpenAirWedding = false;
		if (!Context.bInWorld && !bAtSelect)
		{
			SetRecording(false);
		}
		return;
	}
	if (PlayerId != Context.PlayerGuid)
	{
		SmoothedDanger = 0.0f;
		SmoothedTownActivity = 0.0f;
		PlayerId = Context.PlayerGuid;
		Parameters.Region = EAcMusicRegion::Biome;
		Parameters.Creature = EAcMusicCreature::None;
		Parameters.Servant = EAcMusicCreature::None;
		Parameters.ResidentCreature = EAcMusicCreature::None;
		Parameters.bHostilePresent = false;
		SampleCountdown = 0.0f;
		LastHealth = -1;
		bAttackedSinceSample = false;
		DamageDanger = 0.0f;
		BiomeEpoch = {};
		bAtOpenAirWedding = false;
	}
	const float SafeDelta = FMath::IsFinite(DeltaSeconds) ? FMath::Clamp(DeltaSeconds, 0.0f, 0.25f) : 0.0f;
	if (bAtSelect)
	{
		// Before the world: the main theme alone, nothing of a world around it.
		Parameters.bMainTheme = true;
		Parameters.Biome = EAcMusicBiome::Interior;
		ResolvedBiome = EAcMusicBiome::Interior;
		bAtOpenAirWedding = false;
		Parameters.Interior = EAcMusicInterior::Friendly;
		Parameters.Region = EAcMusicRegion::Biome;
		Parameters.NamedRegion = EAcMusicNamedRegion::None;
		Parameters.Danger = 0.0f;
		Parameters.TownActivity = 0.0f;
		Parameters.Creature = EAcMusicCreature::None;
		Parameters.Servant = EAcMusicCreature::None;
		Parameters.ResidentCreature = EAcMusicCreature::None;
		Parameters.bHostilePresent = false;
		bAttackedSinceSample = false;
		// Entering the world samples it at once.
		SampleCountdown = 0.0f;
	}
	else
	{
		Parameters.bMainTheme = false;
		SampleCountdown -= SafeDelta;
	}
	if (!bAtSelect && SampleCountdown <= 0.0f)
	{
		SampleCountdown = 0.2f;
		const FAcCoherentPresentationFrameV1& Objects = Context.PresentationFrame();
		FAcMusicWorldState Previous{};
		Previous.Creature = Parameters.Creature;
		Previous.Servant = Parameters.Servant;
		const FAcUiVitals& Vitals = UiModel->GetVitals();
		const FAcMusicWorldState State = ResolveAcMusicWorldState(
			UiModel->GetRadar(), UiModel->GetNameplates(), Vitals, UiModel->GetActionBar(), *CreatureTable,
			[&Objects](int64 ObjectIid)
			{
				const FAcAnimatedObjectPresentationFrameV1* Object = ObjectIid > 0 && ObjectIid <= MAX_uint32
					? Objects.FindObject(static_cast<uint32>(ObjectIid)) : nullptr;
				return Object ? Object->Object.weenie_class_id : 0u;
			}, Previous);
		const int32 Health = Vitals.bValid && Vitals.HealthMax > 0 ? Vitals.HealthCurrent : -1;
		DamageDanger = UpdateAcMusicDamageDanger(DamageDanger, LastHealth, Health, bAttackedSinceSample, 0.2f);
		LastHealth = Health;
		bAttackedSinceSample = false;
		NearbyCreatures = State.Hostiles;
		// Being attacked escalates only while something threatens, as low health does.
		Parameters.Danger = State.Danger > 0.0f ? FMath::Min(1.0f, State.Danger + DamageDanger) : 0.0f;
		Parameters.Creature = State.Creature;
		Parameters.Servant = State.Servant;
		Parameters.bHostilePresent = State.Hostiles > 0;
		ResolvedBiome = ResolveBiome(Context, Parameters.Interior);
		Parameters.Biome = ResolvedBiome;
		BiomeEpoch = Objects.SourceEpoch;
		const FAcCoherentPresentationFrameV1& Frame = Context.PresentationFrame();
		const FWorldPresentationContextV1& Presentation = Context.WorldPresentation();
		// The open-air wedding venues (Music card 94) play the Wedding Hall's score outdoors: a
		// venue, so it answers no danger, ahead of any town or named region around it.
		bAtOpenAirWedding = Parameters.Biome != EAcMusicBiome::Interior && Presentation.bCoherent
			&& !Presentation.bSuppressOverworld && Frame.bHavePlayerLandblock
			&& IsAcMusicAtOpenAirWedding(Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin, bAtOpenAirWedding);
		if (bAtOpenAirWedding)
		{
			Parameters.Biome = EAcMusicBiome::Interior;
			Parameters.Interior = EAcMusicInterior::WeddingHall;
		}
		Parameters.ResidentCreature = Parameters.Biome == EAcMusicBiome::Interior
			&& CanAcMusicInteriorHaveResident(Parameters.Interior)
			? ResidentTable->Find(Presentation.PlayerCellId >> 16) : EAcMusicCreature::None;
		Parameters.TownActivity = Presentation.bCoherent && !Presentation.bSuppressOverworld && Frame.bHavePlayerLandblock
			? ResolveAcMusicTownActivity(TownCatalog->Towns, Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin) : 0.0f;
		Parameters.Region = Presentation.bCoherent && !Presentation.bSuppressOverworld && Frame.bHavePlayerLandblock
			? ResolveAcMusicRegion(*TownCatalog, Frame.PlayerLandblock, Frame.PlayerAcLocalOrigin, Parameters.Region)
			: EAcMusicRegion::Biome;
		// A meeting hall lies off the overworld, and a great library may stand just outside its town;
		// each plays its own town's culture.
		if (Parameters.Biome == EAcMusicBiome::Interior
			&& (Parameters.Interior == EAcMusicInterior::MeetingHall || Parameters.Interior == EAcMusicInterior::Library))
		{
			const FString* Town = InteriorTable->FindTown(Presentation.PlayerCellId);
			Parameters.Region = Town ? GetAcMusicTownCulture(*Town) : EAcMusicRegion::Biome;
		}
		Parameters.NamedRegion = ResolveAcMusicNamedRegion(*NamedRegionTable,
			Presentation.bCoherent && !Presentation.bSuppressOverworld && Parameters.Biome != EAcMusicBiome::Interior,
			Frame.bHavePlayerLandblock, Frame.PlayerLandblock);
	}
	const float ForcedDanger = CVarMusicDanger.GetValueOnGameThread();
	const float TargetDanger = FMath::IsFinite(ForcedDanger) && ForcedDanger >= 0.0f
		? FMath::Clamp(ForcedDanger, 0.0f, 1.0f) : Parameters.Danger;
	SmoothedDanger = SmoothAcMusicDanger(SmoothedDanger, TargetDanger, SafeDelta);
	FAcMusicParameters RenderParameters = Parameters;
	RenderParameters.bActive = true;
	const int32 AcousticMode = FMath::Clamp(CVarMusicAcoustic.GetValueOnGameThread(), 0, 2);
	RenderParameters.bAcoustic = AcousticMode != 0;
	RenderParameters.bSamplesOnly = AcousticMode == 2;
	RenderParameters.Danger = SmoothedDanger;
	const float ForcedTown = CVarMusicTown.GetValueOnGameThread();
	const float TargetTown = FMath::IsFinite(ForcedTown) && ForcedTown >= 0.0f
		? FMath::Clamp(ForcedTown, 0.0f, 1.0f) : Parameters.TownActivity;
	SmoothedTownActivity = SmoothAcMusicTownActivity(SmoothedTownActivity, TargetTown, SafeDelta);
	RenderParameters.TownActivity = SmoothedTownActivity;
	const int32 ForcedRegion = CVarMusicRegion.GetValueOnGameThread();
	if (ForcedRegion >= 0)
	{
		RenderParameters.Region = static_cast<EAcMusicRegion>(FMath::Clamp(ForcedRegion, 0, static_cast<int32>(EAcMusicRegion::Gharundim)));
	}
	const int32 ForcedBiome = CVarMusicBiome.GetValueOnGameThread();
	if (ForcedBiome >= 0)
	{
		RenderParameters.Biome = static_cast<EAcMusicBiome>(FMath::Clamp(ForcedBiome, 0, static_cast<int32>(EAcMusicBiome::Coast)));
	}
	const int32 ForcedNamedRegion = CVarMusicNamedRegion.GetValueOnGameThread();
	if (ForcedNamedRegion >= 0)
	{
		RenderParameters.NamedRegion = static_cast<EAcMusicNamedRegion>(FMath::Clamp(ForcedNamedRegion, 0, AcMusicNamedRegionCount - 1));
	}
	const int32 ForcedInterior = CVarMusicInterior.GetValueOnGameThread();
	if (ForcedInterior >= 0)
	{
		RenderParameters.Interior = static_cast<EAcMusicInterior>(FMath::Clamp(ForcedInterior, 0, AcMusicInteriorCount - 1));
	}
	const int32 ForcedCreature = CVarMusicCreature.GetValueOnGameThread();
	if (ForcedCreature >= 0)
	{
		RenderParameters.Creature = static_cast<EAcMusicCreature>(FMath::Clamp(ForcedCreature, 0, (AcMusicCreatureCount - 1)));
		// The radar's servant belongs to the radar's leader; only ac.music.Servant pairs one
		// with a forced cue.
		RenderParameters.Servant = EAcMusicCreature::None;
	}
	const int32 ForcedResident = CVarMusicResident.GetValueOnGameThread();
	if (ForcedResident >= 0)
	{
		RenderParameters.ResidentCreature = static_cast<EAcMusicCreature>(FMath::Clamp(ForcedResident, 0, (AcMusicCreatureCount - 1)));
	}
	const int32 ForcedServant = CVarMusicServant.GetValueOnGameThread();
	if (ForcedServant >= 0)
	{
		RenderParameters.Servant = static_cast<EAcMusicCreature>(FMath::Clamp(ForcedServant, 0, (AcMusicCreatureCount - 1)));
	}
	RenderParameters.Instrument = static_cast<EAcMusicInstrument>(
		FMath::Clamp(CVarMusicInstrument.GetValueOnGameThread(), 0, 3));
	RenderParameters.Melody = FMath::Clamp(CVarMusicMelody.GetValueOnGameThread(), 0, 9);
	RenderParameters.Seed = static_cast<uint32>(CVarMusicSeed.GetValueOnGameThread());
	Parameters.bActive = true;
	if (EnsureSynth(*Context.World))
	{
		Synth->SetParameters(RenderParameters);
		if (!Synth->IsPlaying())
		{
			Synth->Start();
		}
	}
}

FAcMusicLabState UAcMusicDomain::GetLabState() const
{
	FAcMusicLabState State{};
	State.Controls.bEnabled = CVarMusicEnabled.GetValueOnGameThread() != 0;
	State.Controls.bPreview = CVarMusicPreview.GetValueOnGameThread() != 0;
	State.Controls.BiomeOverride = CVarMusicBiome.GetValueOnGameThread();
	State.Controls.DangerOverride = CVarMusicDanger.GetValueOnGameThread();
	State.Controls.CreatureOverride = CVarMusicCreature.GetValueOnGameThread();
	State.Controls.Instrument = static_cast<EAcMusicInstrument>(FMath::Clamp(CVarMusicInstrument.GetValueOnGameThread(), 0, 3));
	State.Controls.Melody = FMath::Clamp(CVarMusicMelody.GetValueOnGameThread(), 0, 9);
	State.Diagnostics = Synth ? Synth->GetDiagnostics() : FAcMusicDiagnostics{};
	State.bActive = Parameters.bActive;
	State.bSourceAvailable = Synth != nullptr;
	State.bRecording = bRecording;
	State.bSavingRecording = bSavingRecording;
	State.RecordingSeconds = RecordingSeconds;
	State.Danger = SmoothedDanger;
	State.MusicVolume = UMattekarPlayerSettings::Get()->GetMusicVolume();
	State.PresentationGain = Audio ? Audio->GetRemasteredPresentationGain() : 0.0f;
	State.NearbyCreatures = NearbyCreatures;
	State.Biome = State.Diagnostics.Biome;
	State.Creature = State.Controls.CreatureOverride >= 0
		? static_cast<EAcMusicCreature>(FMath::Clamp(State.Controls.CreatureOverride, 0, (AcMusicCreatureCount - 1)))
		: Parameters.Creature;
	State.StatusText = LabStatus;
	return State;
}

void UAcMusicDomain::ApplyLabControls(const FAcMusicLabControls& Controls)
{
	CVarMusicEnabled->Set(Controls.bEnabled ? 1 : 0, ECVF_SetByConsole);
	CVarMusicPreview->Set(Controls.bPreview ? 1 : 0, ECVF_SetByConsole);
	CVarMusicBiome->Set(FMath::Clamp(Controls.BiomeOverride, -1, static_cast<int32>(EAcMusicBiome::Coast)), ECVF_SetByConsole);
	CVarMusicDanger->Set(FMath::IsFinite(Controls.DangerOverride)
		? FMath::Clamp(Controls.DangerOverride, -1.0f, 1.0f) : -1.0f, ECVF_SetByConsole);
	CVarMusicCreature->Set(FMath::Clamp(Controls.CreatureOverride, -1, (AcMusicCreatureCount - 1)), ECVF_SetByConsole);
	CVarMusicInstrument->Set(FMath::Clamp(static_cast<int32>(Controls.Instrument), 0, 3), ECVF_SetByConsole);
	CVarMusicMelody->Set(FMath::Clamp(Controls.Melody, 0, 9), ECVF_SetByConsole);
}

void UAcMusicDomain::ResetLabControls()
{
	ApplyLabControls(FAcMusicLabControls{});
	CVarMusicTown->Set(-1.0f, ECVF_SetByConsole);
	CVarMusicRegion->Set(-1, ECVF_SetByConsole);
	LabStatus = NSLOCTEXT("AcMusicLab", "AutomaticRestored", "Following the world again.");
}

FString UAcMusicDomain::DescribeState() const
{
	const FAcMusicDiagnostics Diagnostics = Synth ? Synth->GetDiagnostics() : FAcMusicDiagnostics{};
	const FAcMusicStreamStats StreamStats = Synth ? Synth->GetStreamStats() : FAcMusicStreamStats{};
	return FString::Printf(TEXT("active=%d source=%d biome=%d danger=%.3f creatures=%d creature=%d instrument=%d melody=%d music_volume=%.2f frames=%llu bar=%llu peak=%.5f voices=%d dark=%d presentation_gain=%.2f phrase=%d phrase_bar=%d remaining=%d ambient=%d creature_voices=%d danger_voices=%d instrument_voices=%d recording=%d acoustic=%d samples=%d sample_voices=%d town=%.3f town_auto=%.3f"),
		Parameters.bActive ? 1 : 0, Synth ? 1 : 0, static_cast<int32>(Diagnostics.Biome),
		SmoothedDanger, NearbyCreatures, static_cast<int32>(Parameters.Creature),
		CVarMusicInstrument.GetValueOnGameThread(), CVarMusicMelody.GetValueOnGameThread(),
		UMattekarPlayerSettings::Get()->GetMusicVolume(), Diagnostics.RenderedFrames, Diagnostics.Bar,
		Diagnostics.Peak, Diagnostics.ActiveVoices, Diagnostics.bDarkMode ? 1 : 0,
		Audio ? Audio->GetRemasteredPresentationGain() : 0.0f,
		static_cast<int32>(Diagnostics.Phrase), Diagnostics.PhraseBar, Diagnostics.PhraseBarsRemaining,
		Diagnostics.AmbientVoices, Diagnostics.CreatureVoices, Diagnostics.DangerVoices, Diagnostics.InstrumentVoices,
		bRecording ? 1 : 0, CVarMusicAcoustic.GetValueOnGameThread(), Diagnostics.LoadedSamples, Diagnostics.SampleVoices,
		Diagnostics.TownActivity, Parameters.TownActivity)
		+ FString::Printf(TEXT(" main_theme=%d region=%d region_auto=%d meter=%d/%d bpm=%d score_bar=%llu transition=%d missing_samples=%llu servant=%d damage_danger=%.3f interior=%d interior_auto=%d resident=%d resident_auto=%d resident_hint=%d named_region=%d named_region_auto=%d root=%d drive=%d"),
			Parameters.bMainTheme ? 1 : 0, static_cast<int32>(Diagnostics.Region), static_cast<int32>(Parameters.Region),
			Diagnostics.MeterNumerator,
			Diagnostics.MeterDenominator, Diagnostics.BeatsPerMinute, Diagnostics.ScoreBar, Diagnostics.bTransitionPending ? 1 : 0,
			Diagnostics.MissingSamples, static_cast<int32>(Parameters.Servant), DamageDanger,
			static_cast<int32>(Diagnostics.Interior), static_cast<int32>(Parameters.Interior),
			static_cast<int32>(Diagnostics.ResidentCreature), static_cast<int32>(Parameters.ResidentCreature),
			Diagnostics.bResidentHint ? 1 : 0,
			CVarMusicNamedRegion.GetValueOnGameThread() >= 0
				? FMath::Clamp(CVarMusicNamedRegion.GetValueOnGameThread(), 0, AcMusicNamedRegionCount - 1)
				: static_cast<int32>(Parameters.NamedRegion),
			static_cast<int32>(Parameters.NamedRegion), Diagnostics.RootMidi, static_cast<int32>(Diagnostics.DangerDrive))
		+ FString::Printf(TEXT(" late_streams=%llu stream_blocks=%u stream_failed=%u stream_slowest_s=%.3f stream_margin_s=%.2f"),
			Diagnostics.LateStreams, StreamStats.Blocks, StreamStats.FailedReads, StreamStats.SlowestReadSeconds,
			StreamStats.Blocks > 0 ? StreamStats.TightestMarginSeconds : 0.0f)
		// The recording path stays last: it may contain spaces.
		+ FString::Printf(TEXT(" theme=%d saving=%d record_limit=%.0f last_recording=%s"), Diagnostics.Theme,
			bSavingRecording ? 1 : 0,
			RecordingLimitSeconds, LastRecordingPath.IsEmpty() ? TEXT("none") : *LastRecordingPath);
}
