#include "AcCharacterSceneDomain.h"

#include "AcAheadAllowance.h"
#include "AcAssetLibrary.h"
#include "AcBiomeDressingDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneCamera.h"
#include "AcCharacterSceneFigure.h"
#include "AcCharacterSceneLights.h"
#include "AcCharacterSceneSpots.h"
#include "AcCharacterSceneState.h"
#include "AcCharacterSceneStranger.h"
#include "AcCharacterSceneVeil.h"
#include "AcCharacterScreens.h"
#include "AcCore/AcDatContainer.h"
#include "AcFarTerrainDomain.h"
#include "AcGroundWindow.h"
#include "AcHoldPacing.h"
#include "AcLegacyViewDomain.h"
#include "AcLightingController.h"
#include "AcLobbyDomain.h"
#include "AcNativeDatDirectory.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcRegionalScenery.h"
#include "AcTeleportGate.h"
#include "AcWorldStreamer.h"
#include "Algo/StableSort.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "MattekarPlayerSettings.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include "Util/AcFrameMath.h"
#include "ac_weather_presentation.h"

#include <filesystem>

static TAutoConsoleVariable<int32> CVarSceneRadius(TEXT("ac.CharacterScene.Radius"), 1,
	TEXT("Landblocks streamed each side of the character scene's (#9476), 0 to 3. The far terrain draws the rest."));

static TAutoConsoleVariable<int32> CVarSceneAheadMemory(TEXT("ac.CharacterScene.AheadMemoryMB"), 6144,
	TEXT("Physical memory that must be free for the character scene (#9476) to make another place ready ahead of being\n")
	TEXT("asked for; with less than half of it free, the places kept are let go. 0 makes none ready."));

/** A graphics card with less memory than this keeps to the place shown. */
static constexpr int64 LeastAheadVideoMemory = 7LL * 1024 * 1024 * 1024;

/** The stand-in player's id: never a server object's, so nothing about it can reach the session. */
static constexpr uint32 ScenePlayerId = 0x5FFFFFFFu;

/** About how long the camera takes to come in or step back. */
static constexpr float CloseUpSeconds = 0.32f;
/** The camera is never quite still: how far it wanders to each side, in centimetres, the figure held in place. */
static constexpr double DriftRightCm = 6.0;
static constexpr double DriftUpCm = 1.6;
/** A place comes up with the camera this share farther off. */
static constexpr double ArrivalStep = 0.05;
static constexpr float ArrivalSeconds = 0.8f;
/** Entering the world the camera moves in by this share of its distance, slowly enough to last the wait. */
static constexpr double EnterStep = 0.16;
static constexpr float EnterSeconds = 1.5f;
/** How far the key light's colour goes toward white on the whole figure in the creator. */
static constexpr float CreatorKeyWhite = 0.35f;
/** An Umbraen's and a Penumbraen's near-black skin takes this much of the fill up close, and of the rim, or its face has no shape. */
static constexpr float DarkSkinFill = 1.6f;
static constexpr float DarkSkinRim = 2.0f;
/** The game clock the sky's slow drift is read at: broken cloud, nothing falling. */
static constexpr double SceneGameSeconds = 6500.0;
/** ACE's heritage numbers. */
static constexpr uint32 UmbraenHeritage = 5u;
static constexpr uint32 PenumbraenHeritage = 10u;
/** A character model faces -Y. */
static constexpr double FigureForwardYaw = 90.0;
/** A scene that does not stand must stay asked for this long before it is built beside the one shown (a run down the list). */
static constexpr double SwitchDelaySeconds = 0.2;
/** The dressing of a town that stands is waited for this long. */
static constexpr double LongestDressingSeconds = 10.0;
/** A place that seems whole sooner than this after it was asked for has not begun. */
static constexpr double ShortestBuildSeconds = 0.15;
/** The frame held over a cut stays for the first few of the new view; the fade hides the rest. */
static constexpr double SettleSeconds = 0.06;
/** A place not whole yet is out of sight, the figure alone in the view, and takes this long to come up around it. */
static constexpr double VeilSeconds = 0.9;
/** The figure is dressed before its place takes up building, for this long at most. */
static constexpr double LongestFigureFirstSeconds = 3.0;
/** A place shown stands this long before another is made ready beside it. */
static constexpr double AheadDelaySeconds = 1.0;
/** Between one place made ready and the next. */
static constexpr double AheadPauseSeconds = 0.1;
/** And not while the player turns the figure, clicks or types, nor this soon after. */
static constexpr double AheadRestSeconds = 0.3;
/** A player who never lets go gets the places ahead all the same, after this long. */
static constexpr double LongestAheadRestSeconds = 4.0;
static constexpr double FadeSeconds = 0.3;
/** The most of a fade one frame may pass: a slow frame at the cut must not swallow it. */
static constexpr double LongestFadeStepSeconds = 0.05;
/** A change that takes longer than this says that it is on its way. */
static constexpr double OnTheWaySeconds = 0.4;
/** A view that draws nothing (a hidden window) holds no frame: the cut does not wait for one longer than this. */
static constexpr double LongestTakeSeconds = 0.5;

/** The bodies dressed and out of sight, on a computer with room for more than one place and on one without. */
static constexpr int32 MostFiguresReady = 6;
static constexpr int32 FewestFiguresReady = 2;

/** The heritages last on the list, the one played first, in MattekarUser.ini: their places are made ready while the
 *  server list is up. */
static const TCHAR* const SceneConfigSection = TEXT("Mattekar.CharacterScreens");
static const TCHAR* const LastHeritagesKey = TEXT("LastHeritages");

void UAcCharacterSceneDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	State = MakePimpl<FAcCharacterSceneState>();
}

void UAcCharacterSceneDomain::Deinitialize()
{
	Release();
	bShown = false;
	Figure = nullptr;
	State.Reset();
	Streamer = nullptr;
	Subsystem = nullptr;
}

void UAcCharacterSceneDomain::OnBridgeLost()
{
	// Every domain lets go of its world on this same call.
	Release();
}

void UAcCharacterSceneDomain::Show(uint32 Heritage)
{
	const FAcCharacterSceneSpot& Spot = AcCharacterSceneSpots::Find(Heritage);
	if (!State)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (State->Wanted != &Spot)
	{
		State->Wanted = &Spot;
		State->WantedSeconds = Now;
	}
	// One nobody has seen gives way at once.
	const bool bUnseen = State->Step == ESceneStep::Empty && !State->HeldView.IsHeld() && State->Spot != &Spot;
	if (bShown && !bUnseen)
	{
		return;
	}
	if (!bShown)
	{
		State->Places.Show(nullptr);
		State->bPlaceWhole = false;
		State->Step = ESceneStep::Empty;
		++State->SceneEpoch;
	}
	bShown = true;
	State->bLeaving = false;
	GoToPlace(Spot);
}

void UAcCharacterSceneDomain::GoToPlace(const FAcCharacterSceneSpot& Spot)
{
	FAcCharacterSceneState& Scene = *State;
	const double Now = FPlatformTime::Seconds();
	const bool bStands = Scene.Places.IsStanding(&Spot);
	if (!bStands && Scene.Places.GetShown() && !HasRoomAhead())
	{
		Scene.Places.Show(&Spot);
		Scene.bClearing = true;
	}
	else
	{
		Scene.Places.GoTo(&Spot, Scene.bPlaceWhole);
	}
	UE_LOG(LogAcBridge, Verbose, TEXT("Character scene: 0x%04X asked for (epoch %llu, look %u, character 0x%llX)"), Spot.Landblock,
		Scene.SceneEpoch, LookHeritage, FollowedGid);
	Scene.Spot = &Spot;
	Scene.bPlaceWhole = bStands;
	Scene.WholeSeconds = Scene.PlaceSeconds = Now;
	Scene.StreamedSeconds = 0.0;
	Scene.Veil = bStands ? 0.0 : 1.0;
	Scene.bHaveGround = false;
	SampleLight();
}

void UAcCharacterSceneDomain::ShowLook(
	uint32 Place, uint32 Heritage, FAcComposedLook Look, const FAcCharacterSceneStance& Stance)
{
	if (!State || !AcCharacterScreens::IsEnabled())
	{
		return;
	}
	Show(Place);
	LookHeritage = Heritage;
	DressFigure(INDEX_NONE, MoveTemp(Look), Stance);
}

void UAcCharacterSceneDomain::DressFigure(
	int64 Gid, TOptional<FAcComposedLook> Look, const FAcCharacterSceneStance& Stance)
{
	if (!Figure)
	{
		Figure = NewObject<UAcCharacterSceneFigure>(this);
	}
	if (FollowedGid != Gid)
	{
		Figure->ResetTurn();
		if (Gid > 0 && Look && !Stance.bShadowed)
		{
			Figure->Greet();
		}
	}
	const bool bOtherScreen = (FollowedGid == INDEX_NONE) != (Gid == INDEX_NONE) || (State->bNameless && FollowedGid != Gid);
	State->bNameless = false;
	FollowedGid = Gid;
	Figure->SetLook(MoveTemp(Look), Stance, FMath::Max(Gid, static_cast<int64>(0)));
	State->bFigureLeaves = (State->bFigureLeaves || bOtherScreen) && Figure->IsShown() && !Figure->IsWhole();
}

void UAcCharacterSceneDomain::WantPlaces(TConstArrayView<uint32> Heritages, int32 AheadCount)
{
	if (!State)
	{
		return;
	}
	TArray<const FAcCharacterSceneSpot*> Spots;
	for (const uint32 Heritage : Heritages)
	{
		Spots.Add(&AcCharacterSceneSpots::Find(Heritage));
	}
	State->Places.Want(Spots, AheadCount);
}

void UAcCharacterSceneDomain::TrySpot(const FAcCharacterSceneSpot& Spot)
{
	if (!State)
	{
		return;
	}
	// A new entry each time, so one still shown keeps its place.
	const FAcCharacterSceneSpot* Tried = State->Tried.Add_GetRef(MakeUnique<FAcCharacterSceneSpot>(Spot)).Get();
	if (!bShown)
	{
		Show(Spot.Heritage);
	}
	State->Wanted = Tried;
	State->WantedSeconds = 0.0;
}

bool UAcCharacterSceneDomain::CoversEntry() const
{
	return State && State->bCoversEntry;
}

void UAcCharacterSceneDomain::EndEntryCover()
{
	if (CoversEntry())
	{
		State->bCoversEntry = false;
		State->HeldView.SetOpacity(0.0f);
	}
}

void UAcCharacterSceneDomain::PullEntryCover(float Warp, const FLinearColor& Motion)
{
	if (CoversEntry())
	{
		State->HeldView.SetPull(Warp, Motion);
	}
}

bool UAcCharacterSceneDomain::IsComing() const
{
	return AcCharacterScreens::IsEnabled() && !IsRetailScreenUp() && !IsReady();
}

void UAcCharacterSceneDomain::Hide()
{
	bShown = false;
}

bool UAcCharacterSceneDomain::IsReady() const
{
	return State && ((bDrawn && State->Step != ESceneStep::Empty) || State->HeldView.IsHeld());
}

bool UAcCharacterSceneDomain::IsStageInView() const
{
	return bDrawn && State && State->bHaveGround && Veil;
}

TOptional<bool> UAcCharacterSceneDomain::FindLastPlayed() const
{
	return State && State->LastPlayed.HasAnswer() ? TOptional<bool>(State->LastPlayed.Get() != nullptr) : TOptional<bool>();
}

bool UAcCharacterSceneDomain::FindServerListLastPlayed(
	const FString& AccountScope, uint32& OutCharacterId, FString& OutName) const
{
	const FAcLastPlayedLook* Last = State ? State->LastPlayed.Get() : nullptr;
	if (!Last || AccountScope.IsEmpty() || Last->AccountScope != AccountScope || Last->CharacterId == 0u)
	{
		return false;
	}
	OutCharacterId = Last->CharacterId;
	OutName = Last->Look.Name;
	return true;
}

bool UAcCharacterSceneDomain::IsPlaceInView() const
{
	return bDrawn && State && State->bPlaceWhole && State->Veil <= 0.0;
}

bool UAcCharacterSceneDomain::IsOnTheWay() const
{
	return bDrawn && State && State->BehindSeconds > 0.0 && (State->Step == ESceneStep::Empty ||
		FPlatformTime::Seconds() - State->BehindSeconds > OnTheWaySeconds);
}

bool UAcCharacterSceneDomain::IsFigureLeaving() const
{
	return bDrawn && State && (State->bFigureLeaves || State->bFigureFades);
}

uint32 UAcCharacterSceneDomain::GetPlaceHeritage() const
{
	return bShown && State && State->Spot ? State->Spot->Heritage : 0u;
}

bool UAcCharacterSceneDomain::DrawsView() const
{
	return bDrawn || (State && State->HeldView.IsHeld());
}

void UAcCharacterSceneDomain::TurnFigure(float DeltaDegrees)
{
	if (Figure)
	{
		Figure->Turn(DeltaDegrees);
	}
}

void UAcCharacterSceneDomain::TryGesture(uint32 Command)
{
	if (Figure)
	{
		Figure->TryGesture(Command);
	}
}

float UAcCharacterSceneDomain::GetFigureTurned() const
{
	return Figure ? Figure->GetTurn() : 0.0f;
}

void UAcCharacterSceneDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!State)
	{
		return;
	}
	const UAcTeleportGate* Gate = Subsystem ? Subsystem->GetTeleportGate() : nullptr;
	const bool bScreens = AcCharacterScreens::IsEnabled() && !IsRetailScreenUp();
	State->OtherPipelines.Update(bScreens && !Ctx.bInWorld && !State->bPlaceWhole, bScreens && Gate && Gate->IsEntryAhead(),
		FPlatformTime::Seconds());
	if (Ctx.bInWorld)
	{
		AcUtil::KeepWorldFromHold(*Subsystem->GetWorld());
		return;
	}
	if (!bScreens)
	{
		Hide();
		State->HeldView.SetOpacity(0.0f);
		return;
	}
	const UAcPreWorldDomain* PreWorld = Subsystem ? Subsystem->GetDomain<UAcPreWorldDomain>() : nullptr;
	const UAcPreWorldModel* Model = PreWorld ? PreWorld->GetModel() : nullptr;
	const EAcPreWorldPresentationMode Mode = Model ? Model->GetMode() : EAcPreWorldPresentationMode::Disconnected;
	if (Gate && Gate->HasLeftWorld() && Mode != EAcPreWorldPresentationMode::CharacterList)
	{
		// On the way back, whatever the session says until the list is here, the place of whoever was played builds
		// behind portal space, for them to appear in.
		State->HeldView.SetOpacity(0.0f);
		ShowLastPlace();
		return;
	}
	switch (Mode)
	{
	case EAcPreWorldPresentationMode::CharacterList:
		if (State->bLeaving && bShown)
		{
			// An entry that failed: the scene never went, and may change again.
			State->HeldView.SetOpacity(0.0f);
			Show(LookHeritage);
		}
		State->bLeaving = State->bKeepsLatest = false;
		// Whoever is played from here on is the last one when the server list comes back.
		State->LastPlayed.Reset();
		State->ServerListSelectionKey.Reset();
		FollowSelection();
		break;
	case EAcPreWorldPresentationMode::Creating:
		// The creator dresses the figure (ShowLook).
		break;
	case EAcPreWorldPresentationMode::Entering:
		// The scene lives on through the wait, and the world to come gets everything back at its first frame (BeginFrame).
		if (bShown && !State->bLeaving)
		{
			RememberHeritages();
			if (!IsReady())
			{
				// Nobody stands yet, so there is nothing to look at.
				Hide();
				break;
			}
			State->bLeaving = true;
			if (!State->Places.IsStanding(State->Wanted))
			{
				State->Wanted = State->Spot;
			}
			State->Places.DropAhead();
		}
		break;
	default:
		State->HeldView.SetOpacity(0.0f);
		// A session that ended on the way in: the scene stands on behind the server list.
		State->bLeaving = State->bKeepsLatest = false;
		// The likely first scene builds while the server list is up, and stays through the login.
		if (!IsBeforeList())
		{
			Hide();
		}
		else
		{
			FollowServerList();
		}
		break;
	}
}

void UAcCharacterSceneDomain::ShowLastPlace()
{
	if (!bShown)
	{
		const TArray<uint32> Last = FindLastHeritages();
		Show(Last.IsEmpty() ? 0u : Last[0]);
		WantPlaces(Last);
	}
}

void UAcCharacterSceneDomain::FollowServerList()
{
	if (!bShown)
	{
		ShowLastPlace();
		State->LastPlayed.Reset();
		State->ServerListSelectionKey.Reset();
	}
	// A few times a second is soon enough for a click, and the answer waits for it to settle anyway.
	static constexpr double FollowSeconds = 0.1;
	const double Now = FPlatformTime::Seconds();
	const FAcLobbyState& LobbyState = Subsystem->GetDomain<UAcLobbyDomain>()->GetState();
	const FAcLobbyServer* Server = LobbyState.FindServer(LobbyState.LastServerId);
	const FString SelectionKey = FString::Printf(TEXT("%s|%s|%s"), *LobbyState.LastServerId, *LobbyState.LastAccountId,
		Server ? *Server->DatFolderId : TEXT(""));
	const bool bSelectionChanged = State->ServerListSelectionKey != SelectionKey;
	if (bSelectionChanged)
	{
		State->ServerListSelectionKey = SelectionKey;
		State->Grounds.CancelPendingLoad();
	}
	if (bSelectionChanged || !State->LastPlayed.HasAnswer() || Now - State->LastPlayedSeconds >= FollowSeconds)
	{
		State->LastPlayedSeconds = Now;
		State->LastPlayed.Follow(LobbyState,
			[this]() { return AcResolveSessionDatDirectory(Subsystem); }, Now);
	}
	const uint32 Revision = State->LastPlayed.GetRevision();
	const FAcLastPlayedLook* Last = State->LastPlayed.Get();
	if (Revision == State->LastPlayedRevision)
	{
		return;
	}
	State->LastPlayedRevision = Revision;
	if (!Last)
	{
		// Nobody was played with this account: clear the entry and any prior wanted places so the
		// starting-town fallback applies, keeping the place alone as shown.
		State->EntryLandblock = 0u;
		WantPlaces({});
		LookHeritage = 0;
		bHasLook = false;
		DressFigure(0, {}, FAcCharacterSceneStance());
		return;
	}
	State->EntryLandblock = !Last->Look.Place.bDungeon ? Last->Look.Place.CellId >> 16 : 0u;
	const TArray<uint32> LastHeritages = FindLastHeritages();
	WantPlaces(LastHeritages.IsEmpty() ? TArray<uint32>({Last->Heritage}) : LastHeritages);
	LookHeritage = Last->Heritage;
	Show(Last->Heritage);
	FAcCharacterSceneStance Stance;
	Stance.bMirrored = AcCharacterLooks::IsLeftHanded(Last->Look.Look.Held);
	bHasLook = true;
	FollowedPlayed = Last->Look.LastPlayedUtc;
	DressFigure(Last->CharacterId, FAcComposedLook(Last->Composed), Stance);
	State->bNameless = true;
}

bool UAcCharacterSceneDomain::IsRetailScreenUp() const
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	return Legacy && Legacy->GetMode() != EAcLegacyViewMode::Remastered;
}

bool UAcCharacterSceneDomain::IsBeforeList() const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Lobby || !Lobby->IsNativeBackend())
	{
		return false;
	}
	const EAcLobbyPhase Phase = Lobby->GetPhase();
	// From character select back to the list the place stays; after the world there is none, and it is built once idle.
	return Phase == EAcLobbyPhase::Idle || Phase == EAcLobbyPhase::LoggingIn || Phase == EAcLobbyPhase::Ready ||
		(Phase == EAcLobbyPhase::ClientEnding && bShown && State && !State->bLeaving);
}

bool UAcCharacterSceneDomain::UsesOtherDats() const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Lobby)
	{
		return false;
	}
	if (const FString* SessionDats = Lobby->FindNativeSessionDatDirectory())
	{
		return FAcCharacterSceneGrounds::UsesOtherDatDirectory(State->DatDirectory, *SessionDats);
	}
	if (!IsBeforeList())
	{
		return false;
	}
	const FAcLobbyState& LobbyState = Lobby->GetState();
	const FAcLobbyServer* Server = LobbyState.FindServer(LobbyState.LastServerId);
	// An empty DatFolderId means the default DAT folder; still resolve and compare it so a scene
	// left over from a custom-DAT session never prewarms grounds for a default-folder server.
	const FString FolderId = Server ? Server->DatFolderId : FString();
	if (!State->bCheckedServerDats || State->CheckedServerDatFolderId != FolderId ||
		State->CheckedServerDatDirectory != State->DatDirectory)
	{
		State->bCheckedServerDats = true;
		State->CheckedServerDatFolderId = FolderId;
		State->CheckedServerDatDirectory = State->DatDirectory;
		const FString ServerDats = AcResolveNativeDatDirectory(FolderId);
		State->bServerUsesOtherDats = FAcCharacterSceneGrounds::UsesOtherDatDirectory(State->DatDirectory, ServerDats);
	}
	return State->bServerUsesOtherDats;
}

TArray<uint32> UAcCharacterSceneDomain::FindLastHeritages()
{
	FString Saved;
	if (GConfig)
	{
		GConfig->GetString(SceneConfigSection, LastHeritagesKey, Saved, UMattekarPlayerSettings::GetUserConfigFilename());
	}
	TArray<FString> Numbers;
	Saved.ParseIntoArray(Numbers, TEXT(","));
	TArray<uint32> Heritages;
	for (const FString& Number : Numbers)
	{
		Heritages.AddUnique(static_cast<uint32>(FMath::Max(FCString::Atoi(*Number), 0)));
	}
	return Heritages;
}

void UAcCharacterSceneDomain::RememberHeritages() const
{
	TArray<uint32> Heritages = {State->Spot->Heritage};
	for (const FAcCharacterSceneSpot* Place : State->Places.GetWanted())
	{
		Heritages.AddUnique(Place->Heritage);
	}
	const FString Now = FString::JoinBy(Heritages, TEXT(","), [](uint32 Heritage) { return FString::FromInt(Heritage); });
	FString Saved;
	const FString& File = UMattekarPlayerSettings::GetUserConfigFilename();
	if (GConfig && (!GConfig->GetString(SceneConfigSection, LastHeritagesKey, Saved, File) || Saved != Now))
	{
		GConfig->SetString(SceneConfigSection, LastHeritagesKey, *Now, File);
		FString Error;
		if (!UMattekarPlayerSettings::FlushUserConfig(Error))
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Character scene: the last heritages were not saved: %s"), *Error);
		}
	}
}

void UAcCharacterSceneDomain::FollowSelection()
{
	const UAcPreWorldModel& Model = *Subsystem->GetDomain<UAcPreWorldDomain>()->GetModel();
	UAcCharacterLookDomain* Looks = Subsystem->GetDomain<UAcCharacterLookDomain>();
	const int64 Gid = Model.GetSelectedGid();
	const uint32 Revision = Looks ? Looks->GetRevision() : 0u;
	// Only a native login can bring DATs of its own.
	const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	const FString* SessionDats = Lobby ? Lobby->FindNativeSessionDatDirectory() : nullptr;
	if (bShown && SessionDats && !FPaths::IsSamePath(State->DatDirectory, *SessionDats))
	{
		// Let go of the world built from the other DATs first; the next frame starts again.
		Hide();
		return;
	}
	if (Looks && Looks->IsLoading())
	{
		// Neither the wrong heritage's scene nor a stranger, for the moment the records take to read.
		return;
	}
	// Another character than the one who stood on the server list goes at once, not under this one's name.
	if (State->bNameless && Gid != 0)
	{
		State->bFigureLeaves = FollowedGid != Gid && Figure && Figure->IsShown();
	}
	if (bShown && Figure && FollowedGid == Gid && FollowedRevision == Revision)
	{
		return;
	}
	FAcPreWorldIdentityValue Identity;
	const FAcCharacterLook* Look = Looks && Model.FindIdentity(Gid, Identity)
		? Looks->FindLook(static_cast<uint32>(Gid), Identity.RawName) : nullptr;
	if (Figure && FollowedRevision != Revision)
	{
		// The records are read again at each login: who stood on the server list stands on, by the same record.
		Figure->ForgetReady(Look && FollowedGid == Gid && FollowedPlayed == Look->LastPlayedUtc);
	}
	FollowedRevision = Revision;
	FollowedPlayed = Look ? Look->LastPlayedUtc : FDateTime(0);
	State->EntryLandblock = Look && !Look->Place.bDungeon ? Look->Place.CellId >> 16 : 0u;
	WantRosterPlaces();
	// With nobody to show, the place that stands will do, framed as it was for its own.
	LookHeritage = Look ? static_cast<uint32>(Look->Look.Heritage) : Gid == 0 ? GetPlaceHeritage() : 0u;
	Show(LookHeritage);
	FAcComposedLook Composed;
	FAcCharacterSceneStance Stance;
	const bool bSomebody = ComposeFigure(Gid, Composed, Stance);
	bHasLook = bSomebody && !Stance.bShadowed;
	DressFigure(Gid, bSomebody ? MoveTemp(Composed) : TOptional<FAcComposedLook>(), Stance);
}

bool UAcCharacterSceneDomain::ComposeFigure(int64 Gid, FAcComposedLook& OutLook, FAcCharacterSceneStance& OutStance) const
{
	UAcCharacterLookDomain* Looks = Subsystem->GetDomain<UAcCharacterLookDomain>();
	FAcPreWorldIdentityValue Identity;
	const FAcCharacterLook* Look = Looks && Subsystem->GetDomain<UAcPreWorldDomain>()->GetModel()->FindIdentity(Gid, Identity)
		? Looks->FindLook(static_cast<uint32>(Gid), Identity.RawName) : nullptr;
	OutStance = FAcCharacterSceneStance();
	if (Look && Looks->ComposeLook(FAcCharacterLook(*Look), OutLook))
	{
		OutStance.bMirrored = AcCharacterLooks::IsLeftHanded(Look->Look.Held);
		return true;
	}
	OutStance.bShadowed = true;
	return Gid != 0 && Looks && Looks->ComposeLook(AcCharacterSceneStranger::GetLook(), OutLook);
}

void UAcCharacterSceneDomain::MakeFiguresReady()
{
	if (!Figure || FollowedGid <= 0 || !Figure->IsWhole() || Figure->IsMakingReady())
	{
		return;
	}
	const TArray<FAcPreWorldIdentityValue> Identities = Subsystem->GetDomain<UAcPreWorldDomain>()->GetModel()->GetIdentities();
	const int32 Selected = Identities.IndexOfByPredicate(
		[this](const FAcPreWorldIdentityValue& Identity) { return static_cast<int64>(Identity.Gid) == FollowedGid; });
	if (Selected == INDEX_NONE)
	{
		return;
	}
	const int32 Most = FMath::Min(HasRoomAhead() ? MostFiguresReady : FewestFiguresReady, Identities.Num() - 1);
	TArray<int64> Near;
	for (int32 Step = 1; Near.Num() < Most; ++Step)
	{
		// The next one down, the one above, and so on outward, round the ends as the arrows go.
		const int32 Offset = (Step + 1) / 2 * (Step % 2 ? 1 : -1);
		Near.AddUnique(static_cast<int64>(Identities[((Selected + Offset) % Identities.Num() + Identities.Num()) % Identities.Num()].Gid));
	}
	Figure->KeepReady(Near);
	for (const int64 Gid : Near)
	{
		if (Figure->Holds(Gid))
		{
			continue;
		}
		FAcComposedLook Look;
		FAcCharacterSceneStance Stance;
		if (ComposeFigure(Gid, Look, Stance))
		{
			Figure->MakeReady(Gid, MoveTemp(Look));
			return;
		}
	}
}

void UAcCharacterSceneDomain::WantRosterPlaces()
{
	UAcCharacterLookDomain* Looks = Subsystem->GetDomain<UAcCharacterLookDomain>();
	TArray<TPair<FDateTime, uint32>> Played;
	if (Looks)
	{
		for (const FAcPreWorldIdentityValue& Identity : Subsystem->GetDomain<UAcPreWorldDomain>()->GetModel()->GetIdentities())
		{
			if (const FAcCharacterLook* Look = Looks->FindLook(static_cast<uint32>(Identity.Gid), Identity.RawName))
			{
				Played.Emplace(Look->LastPlayedUtc, static_cast<uint32>(Look->Look.Heritage));
			}
		}
	}
	Algo::StableSort(Played, [](const TPair<FDateTime, uint32>& A, const TPair<FDateTime, uint32>& B) { return A.Key > B.Key; });
	TArray<uint32> Heritages;
	for (const TPair<FDateTime, uint32>& Character : Played)
	{
		Heritages.AddUnique(Character.Value);
	}
	WantPlaces(Heritages);
}

bool UAcCharacterSceneDomain::IsRestingForPlayer()
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	const FSlateApplication& Slate = FSlateApplication::Get();
	const double Now = Slate.GetCurrentTime();
	if (Now - Slate.GetLastUserInteractionTime() >= AheadRestSeconds)
	{
		AtControlsSince = 0.0;
		return false;
	}
	if (AtControlsSince <= 0.0)
	{
		AtControlsSince = Now;
	}
	return Now - AtControlsSince < LongestAheadRestSeconds;
}

bool UAcCharacterSceneDomain::HasRoomAhead() const
{
	const uint64 Needed = static_cast<uint64>(FMath::Max(CVarSceneAheadMemory.GetValueOnGameThread(), 0)) * 1024 * 1024;
	FTextureMemoryStats Video;
	RHIGetTextureMemoryStats(Video);
	return Needed > 0 && FPlatformMemory::GetStats().AvailablePhysical >= Needed &&
		(Video.DedicatedVideoMemory <= 0 || Video.DedicatedVideoMemory >= LeastAheadVideoMemory);
}

const AcBridgeFrame* UAcCharacterSceneDomain::GetFrame() const
{
	return bDrawn && State ? State->Frame.Get() : nullptr;
}

const FAcFrameContextV2* UAcCharacterSceneDomain::BeginFrame(const FAcFrameContextV2& Session, bool& bOutReleased)
{
	bOutReleased = false;
	if (Session.bInWorld)
	{
		if (State && bDrawn && State->bLeaving)
		{
			// The frame drawn last, for portal space to come up over (UAcTeleportGate).
			State->bCoversEntry = State->HeldView.ShowLatest();
		}
		else if (State && State->HeldView.IsHeld() && !State->bCoversEntry)
		{
			State->HeldView.SetOpacity(0.0f);
		}
		bShown = false;
	}
	else
	{
		EndEntryCover();
	}
	if (!bShown || !State || !Session.World)
	{
		bOutReleased = bDrawn;
		Release();
		return nullptr;
	}
	if (!Streamer)
	{
		Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	}
	TArray<AcGroundWindow::FScenePlace, TInlineAllocator<6>> Places;
	for (const FAcCharacterSceneSpot* Place : State->Places.GetAll())
	{
		Places.Add(AcCharacterSceneSpots::FindScenePlace(*Place));
	}
	AcGroundWindow::SetScene(FMath::Clamp(CVarSceneRadius.GetValueOnGameThread(), 0, 3), Places);
	if (!bDrawn)
	{
		bDrawn = true;
	}
	State->LampShadows.Sync();
	PublishFrame(Session);
	// What a place made ready ahead loads shows as a longer frame of the one the player looks at (#9552).
	State->AssetPacer.Tick(!State->bPlaceWhole || State->Places.IsBuildingAhead(),
		AcHoldPacing::GetSceneBudgetScale(State->Context.bStreamsCovered), State->bPlaceWhole);
	return &State->Context;
}

void UAcCharacterSceneDomain::SampleLight()
{
	if (!State->Frame)
	{
		State->Frame = MakeUnique<AcBridgeFrame>();
	}
	AcBridgeFrame& Frame = *State->Frame;
	FMemory::Memzero(Frame);
	const FString DatDirectory = AcResolveSessionDatDirectory(Subsystem);
	if (!State->bLightLoaded || State->DatDirectory != DatDirectory)
	{
		State->DatDirectory = DatDirectory;
		State->Light = AcCore::FDatRegionLighting();
		AcCore::FDatContainer Portal;
		const FString Path = FPaths::Combine(DatDirectory, TEXT("client_portal.dat"));
		State->bLightLoaded = Portal.Open(std::filesystem::path(*Path)) && State->Light.Load(Portal);
	}
	// Without the region's table the domains keep their own default light.
	const AcCore::FRegionDayPhase Day{State->Spot->DayGroup, State->Spot->DayPhase};
	if (const std::optional<AcCore::FRegionLightingSample> Sample = State->bLightLoaded
		? State->Light.Sample(Day, false) : std::nullopt)
	{
		AcLighting& Lighting = Frame.header.lighting;
		Lighting.sun_direction = {Sample->SunDirection[0], Sample->SunDirection[1], Sample->SunDirection[2]};
		Lighting.sun_color = Sample->SunColor;
		Lighting.ambient_color = Sample->AmbientColor;
		Lighting.ambient_level = Sample->AmbientLevel;
		Lighting.ambient_source_color = Sample->AmbientSourceColor;
		Lighting.game_time = SceneGameSeconds;
		Lighting.flags = AC_LIGHTING_STATE_VALID | AC_LIGHTING_AMBIENT_VALID;
	}
	Frame.weather = AcWeatherPublication().Publish(Day.DayGroup, true, false);
	AcSky& Sky = Frame.sky;
	Sky.day_fraction = Day.Phase;
	Sky.flags = AC_SKY_DAY_FRACTION_VALID;
	std::vector<AcCore::FRegionSkyRow> Rows;
	if (State->bLightLoaded && State->Light.SampleSkyRows(Day, Rows))
	{
		AcCore::FCelestialBody Bodies[AC_BRIDGE_MAX_CELESTIAL_BODIES] = {};
		const size_t Count = AcCore::SelectCelestialBodies(Rows, Bodies, AC_BRIDGE_MAX_CELESTIAL_BODIES);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			Sky.bodies[Index] = {Bodies[Index].GfxId, Bodies[Index].Heading, Bodies[Index].Arc, Bodies[Index].Transparency};
		}
		Sky.body_count = static_cast<uint32_t>(Count);
		Sky.flags |= AC_SKY_VALID;
	}
	Sky.sky_epoch = static_cast<uint32_t>(State->SceneEpoch);
}

void UAcCharacterSceneDomain::PublishFrame(const FAcFrameContextV2& Session)
{
	const FAcCharacterSceneSpot& Spot = *State->Spot;
	const double BlockX = (Spot.Landblock >> 8) * static_cast<double>(AcUtil::AcLandblockMeters);
	const double BlockY = (Spot.Landblock & 0xFF) * static_cast<double>(AcUtil::AcLandblockMeters);
	if (!State->bHaveGround && Streamer)
	{
		State->bHaveGround = Streamer->GetTerrainHeightAtAcCm(
			(BlockX + Spot.X) * 100.0, (BlockY + Spot.Y) * 100.0, State->GroundCm);
	}
	const float GroundM = State->GroundCm / 100.0f;

	// An outdoor cell is 24 m square, numbered from 1 with Y fastest.
	const uint32 Cell = (static_cast<uint32>(Spot.Landblock) << 16) |
		(static_cast<uint32>(Spot.X / 24.0) * 8u + static_cast<uint32>(Spot.Y / 24.0) + 1u);
	AcBridgeFrame& Frame = *State->Frame;
	Frame.header.flags = AC_FRAME_IN_WORLD;
	Frame.header.frame_index = ++State->FrameIndex;
	Frame.header.player_object_id = ScenePlayerId;
	Frame.header.object_count = 1;
	AcObject& Player = Frame.objects[0];
	Player.object_id = ScenePlayerId;
	Player.cell_id = Cell;
	Player.origin = {static_cast<float>(Spot.X), static_cast<float>(Spot.Y), GroundM};
	Player.rotation = {1.0f, 0.0f, 0.0f, 0.0f};
	Player.scale = 1.0f;
	Player.flags = AC_OBJ_IS_PLAYER;
	Frame.header.camera.mode = 1;
	Frame.header.camera.cell_id = Cell;
	Frame.header.camera.origin = Player.origin;
	if (Subsystem)
	{
		Subsystem->RebaseForFrame(Frame);
	}

	TSharedRef<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Next =
		MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();
	// A bridge epoch no session has, so arriving in the world is always a change of source.
	Next->SourceEpoch = {MAX_uint32, State->SceneEpoch, 0};
	Next->SourceFrameIndex = State->FrameIndex;
	Next->SourceObservationTimeSeconds = Session.PresentationNowSeconds;
	Next->bCoherent = true;
	Next->bInWorld = true;
	Next->bObjectTableComplete = true;
	Next->bAttachmentsComplete = true;
	Next->PlayerGuid = ScenePlayerId;
	Next->Objects.Add({Player, 1});
	Next->ObjectIndexById.Add(ScenePlayerId, 0);
	Next->SeenLandblocks.Add(Spot.Landblock);
	Next->bHavePlayerLandblock = true;
	Next->PlayerLandblock = Spot.Landblock;
	Next->PlayerCellId = Cell;
	Next->PlayerAcLocalOrigin = FVector(Spot.X, Spot.Y, GroundM);
	Next->bHavePlayerPose = true;
	Next->PlayerUeLocation = AcUtil::AcWorldToUe(FVector(BlockX + Spot.X, BlockY + Spot.Y, GroundM), Session.World);

	TSharedRef<FWorldPresentationContextV1, ESPMode::ThreadSafe> World =
		MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>();
	World->SourceEpoch = Next->SourceEpoch;
	World->SourceFrameIndex = Next->SourceFrameIndex;
	World->bCoherent = true;
	World->bInWorld = true;
	World->bHavePlayerLandblock = true;
	World->PlayerLandblock = Next->PlayerLandblock;
	World->PlayerCellId = Next->PlayerCellId;
	World->PlayerAcLocalOrigin = Next->PlayerAcLocalOrigin;
	World->bHavePlayerPose = true;
	World->PlayerUeLocation = Next->PlayerUeLocation;
	World->SeenLandblocks = Next->SeenLandblocks;
	State->Presentation = Next;
	State->World = World;

	FAcFrameContextV2& Context = State->Context;
	Context = FAcFrameContextV2();
	Context.Frame = &Frame;
	Context.BridgeEpoch = MAX_uint32;
	Context.PlayerGuid = ScenePlayerId;
	Context.World = Session.World;
	Context.DeltaTime = Session.DeltaTime;
	Context.PresentationNowSeconds = Session.PresentationNowSeconds;
	Context.bInWorld = true;
	Context.bCharacterScene = true;
	// One the player waits for is no longer ahead of anything.
	Context.bStreamsAhead = State->Places.IsBuildingAhead() && !State->Places.IsBuilding(State->Wanted);
	// The figure needs little, and is there for the player while its place is built.
	const bool bDressing = Figure && !Figure->IsNextWhole();
	State->DressingSeconds = !bDressing ? 0.0 : State->DressingSeconds > 0.0 ? State->DressingSeconds : FPlatformTime::Seconds();
	const bool bFigureFirst = bDressing && !State->bPlaceWhole &&
		FPlatformTime::Seconds() - State->DressingSeconds < LongestFigureFirstSeconds;
	Context.bStreamRests = State->bClearing || bFigureFirst || (Context.bStreamsAhead && IsRestingForPlayer());
	// With the place out of sight and nobody at the controls, little in motion is disturbed; the server list has things to click.
	Context.bStreamsCovered = !State->bPlaceWhole && !IsBeforeList() &&
		(State->Step == ESceneStep::Empty || !IsRestingForPlayer());
	Context.PresentationProvider.Provider = State.Get();
}

bool UAcCharacterSceneDomain::FindFigurePlace(FTransform& OutPlace) const
{
	if (!bDrawn || !State || !State->bHaveGround || !State->Presentation)
	{
		return false;
	}
	// A turn toward the camera's right is one toward smaller yaws, for a figure facing the camera.
	const double Yaw = State->Spot->CameraYaw + 180.0 + FigureForwardYaw - GetFigureTurn();
	OutPlace = FTransform(FRotator(0.0, Yaw, 0.0), State->Presentation->PlayerUeLocation);
	return true;
}

FVector UAcCharacterSceneDomain::FindFieldBehind(const FVector& FigurePlace, double HalfSizeCm) const
{
	return State && State->Spot
		? AcCharacterSceneSpots::FindFieldBehind(FigurePlace, State->Spot->CameraYaw, HalfSizeCm) : FigurePlace;
}

double UAcCharacterSceneDomain::GetFigureTurn() const
{
	return Figure ? Figure->FindStandTurn(State->Spot->FigureTurn) : State->Spot->FigureTurn;
}

void UAcCharacterSceneDomain::EndFrame(UWorld& World)
{
	// The next frame's: its first users run before BeginFrame.
	FAcAheadAllowance::StartFrame(bDrawn && State->Context.bStreamsAhead,
		AcHoldPacing::ScaleSeconds(FAcAheadAllowance::FrameSeconds, AcHoldPacing::GetBudgetScale()) +
			FMath::Clamp(0.5 * FApp::GetIdleTime(), 0.0, FAcAheadAllowance::MostIdleSeconds));
	if (bDrawn)
	{
		State->WorldLights.SyncEnabled();
	}
	if (!bDrawn || !State->bHaveGround)
	{
		return;
	}
	PlaceCamera(World);
	FTransform Place;
	if (Figure && FindFigurePlace(Place))
	{
		// Where nobody sees the change, or the creator's body only takes another option, it needs no fade.
		const bool bInPlace = State->Wanted == State->Spot;
		Figure->Update(World, *Subsystem, Place, Camera ? Camera->GetActorLocation() : Place.GetLocation(), State->Spot->FigureTurn,
			State->Step != ESceneStep::Empty && bInPlace && !IsShowingLook() && !State->bLeaving,
			bInPlace && (State->Step == ESceneStep::Empty || (IsShowingLook() && Figure->IsShown() && !State->bFigureLeaves)));
		if (Figure->IsWhole())
		{
			ShownHeritage = LookHeritage;
		}
		if (!Lights)
		{
			Lights = NewObject<UAcCharacterSceneLights>(this);
		}
		// The player is choosing skin, eyes and hair: the place's own light turns toward white, and up close to the
		// light that shows a skin as its swatch does.
		FAcCharacterSceneSpot Spot = *State->Spot;
		const bool bDarkSkin = ShownHeritage == UmbraenHeritage || ShownHeritage == PenumbraenHeritage;
		Spot.KeyColor = FMath::Lerp(Spot.KeyColor, FLinearColor::White, IsShowingLook() ? CreatorKeyWhite : 0.0f);
		Spot.KeyColor = FMath::Lerp(Spot.KeyColor, Spot.Face.KeyColor, CameraCloseUp);
		Spot.KeyScale = FMath::Lerp(Spot.KeyScale, bDarkSkin ? Spot.KeyScale : Spot.Face.KeyScale, CameraCloseUp);
		Spot.FillColor = FMath::Lerp(Spot.FillColor, Spot.Face.FillColor, CameraCloseUp);
		Spot.FillScale = FMath::Lerp(Spot.FillScale, Spot.Face.FillScale, CameraCloseUp);
		Spot.RimScale = FMath::Lerp(Spot.RimScale, Spot.Face.RimScale, CameraCloseUp);
		if (bDarkSkin)
		{
			Spot.FillScale = FMath::Lerp(State->Spot->FillScale, DarkSkinFill, CameraCloseUp);
			Spot.RimScale = DarkSkinRim;
		}
		const FAcComposedLook* Look = Figure->GetShownLook();
		const float Metering = Look ? UAcCharacterSceneLights::MeterFigure(*Look, CameraCloseUp) : 1.0f;
		Lights->Update(World, Place.GetLocation(), Spot, FMath::Clamp(GetFigureTurn() / FMath::Abs(State->Spot->FigureTurn), -1.0, 1.0), Metering,
			Figure->GetStance().bShadowed, UAcLightingController::GetGlowExposureCompensation());
	}
	AdvanceSwitch(World.GetDeltaSeconds());
	if (Camera && FindFigurePlace(Place))
	{
		if (!Veil)
		{
			Veil = NewObject<UAcCharacterSceneVeil>(this);
		}
		Veil->Update(*Camera, Place.GetLocation(), static_cast<float>(FMath::SmoothStep(0.0, 1.0, State->Veil)));
		if (Figure) { Figure->SetCustomDepth(Veil->IsVisible()); }
		TArray<const AActor*> FigureActors;
		if (Figure) { Figure->AppendActors(FigureActors); }
		State->WorldLights.Update(World, *Camera, Lights ? Lights->GetRig() : nullptr, FigureActors, FPlatformTime::Seconds());
	}
}

/** Half the height of what Spot's view takes in at the figure, in centimetres. */
static double FindViewReach(const FAcCharacterSceneSpot& Spot, uint32 Heritage, double Closeness, const FVector2f& Covered)
{
	const FAcCharacterSceneView View = AcCharacterSceneSpots::FindView(Spot, Heritage, Closeness, Covered);
	return View.Distance * AcCharacterSceneSpots::FindHalfHeight(View);
}

void UAcCharacterSceneDomain::AdvanceSwitch(float DeltaSeconds)
{
	FAcCharacterSceneState& Scene = *State;
	const double Now = FPlatformTime::Seconds();
	if (!Streamer || !Streamer->IsStreamingSettled())
	{
		Scene.StreamedSeconds = 0.0;
	}
	else if (Scene.StreamedSeconds == 0.0)
	{
		Scene.StreamedSeconds = Now;
	}
	AdvanceClearing();
	// Snow on the roofs and drifts against the walls are built once the buildings stand, the grass once the ground does.
	const UAcBiomeDressingDomain* GroundCover = Subsystem ? Subsystem->GetDomain<UAcBiomeDressingDomain>() : nullptr;
	const UAcFarTerrainDomain* FarHills = Subsystem ? Subsystem->GetDomain<UAcFarTerrainDomain>() : nullptr;
	const TCHAR* Missing = Scene.StreamedSeconds == 0.0 || Scene.bClearing ? TEXT("streaming")
		: Streamer->FindUnsettledDressing() ? Streamer->FindUnsettledDressing()
		: GroundCover && !GroundCover->IsSettled() ? TEXT("ground cover")
		: FarHills && !FarHills->IsSettled() ? TEXT("far hills") : nullptr;
	const bool bBuilt = !Missing || (Scene.StreamedSeconds != 0.0 && Now - Scene.StreamedSeconds > LongestDressingSeconds);
	// Last, what the driver still compiles for it.
	const bool bSettled = Scene.Pipelines.Update(AcUtil::BoostScenePipelines(*Subsystem->GetWorld()), bBuilt, Now);
	Missing = bBuilt && !bSettled ? TEXT("pipelines") : Missing;
	if (Missing != Scene.Missing)
	{
		if (Scene.Missing)
		{
			UE_LOG(LogAcBridge, Verbose, TEXT("Character scene: %s ready after %.0f ms, %s next"), Scene.Missing,
				(Now - Scene.MissingSeconds) * 1000.0, Missing ? Missing : TEXT("nothing"));
		}
		Scene.Missing = Missing;
		Scene.MissingSeconds = Now;
	}
	if (!Scene.bPlaceWhole && bSettled && Now - Scene.PlaceSeconds >= ShortestBuildSeconds)
	{
		UE_LOG(LogAcBridge, Log, TEXT("Character scene 0x%04X built in %.0f ms"), Scene.Spot->Landblock,
			(Now - Scene.PlaceSeconds) * 1000.0);
		Scene.bPlaceWhole = true;
		Scene.WholeSeconds = Now;
	}
	const auto Enter = [&Scene, Now](ESceneStep Step)
	{
		Scene.Step = Step;
		Scene.StepSeconds = Now;
		Scene.FadedSeconds = 0.0;
	};
	// Until the new picture itself starts to show: a cut under the held frame changes nothing the player sees.
	const bool bBehind = (Scene.Wanted != Scene.Spot && (!Figure || !Figure->IsShown())) || (Figure && !Figure->IsWhole()) ||
		(Scene.Step != ESceneStep::Standing && Scene.Step != ESceneStep::Fading);
	Scene.BehindSeconds = !bBehind ? 0.0 : Scene.BehindSeconds > 0.0 ? Scene.BehindSeconds : Now;
	if (Scene.bPlaceWhole)
	{
		// Nobody saw it hidden while nobody stood before it, but on the server list.
		Scene.Veil = Scene.Step == ESceneStep::Empty && !IsBeforeList() ? 0.0
			: FMath::Max(0.0, Scene.Veil - FMath::Min(static_cast<double>(DeltaSeconds), LongestFadeStepSeconds) / VeilSeconds);
	}
	CompileGroundsAhead();
	switch (Scene.Step)
	{
	case ESceneStep::Empty:
		if (Figure && Figure->IsWhole() && (Figure->IsShown() || Scene.bPlaceWhole))
		{
			UE_LOG(LogAcBridge, Log, TEXT("Character scene: a figure stands after %.0f ms, %.0f ms after its place was asked for, %s"),
				Scene.DressingSeconds > 0.0 ? (Now - Scene.DressingSeconds) * 1000.0 : 0.0, (Now - Scene.PlaceSeconds) * 1000.0,
				Scene.bPlaceWhole ? TEXT("in it") : TEXT("before it"));
			Enter(Scene.HeldView.IsHeld() ? ESceneStep::Fading : ESceneStep::Standing);
		}
		else if (!Figure && Scene.bPlaceWhole)
		{
			PrepareAhead(bSettled);
		}
		break;
	case ESceneStep::Standing:
		BeginChange(bSettled);
		break;
	case ESceneStep::Taking:
		if (!Scene.HeldView.IsHeld() && Now - Scene.StepSeconds <= LongestTakeSeconds)
		{
			break;
		}
		if (Figure && Scene.bFigureLeaves)
		{
			// Also when the next one could stand at once: two people never stand side by side.
			Scene.bFigureLeaves = false;
			Scene.bFigureFades = true;
			Figure->Leave();
			Enter(ESceneStep::Settling);
			break;
		}
		if (Figure && !Figure->IsNextWhole())
		{
			// Another was chosen meanwhile, and only the last one counts: what shows is what is held.
			Enter(ESceneStep::Fading);
			break;
		}
		{
			const bool bFigureStays = Figure && Figure->IsShown() && Figure->IsWhole();
			if (Figure)
			{
				Figure->TakeNext(*Subsystem);
				ShownHeritage = LookHeritage;
			}
			// Else another figure stands in the place shown until its own can come up behind it.
			if (MayGoToPlace(bSettled))
			{
				const double Before = FindViewReach(*Scene.Spot, ShownHeritage, CameraCloseUp, CameraCover) * (1.0 + CameraStep);
				GoToPlace(*Scene.Wanted);
				// The camera moves in on whoever is new. One who stays keeps their size while the place changes.
				CameraArrival = bFigureStays ? CameraArrival : 1.0f;
				CameraStep = bFigureStays ? static_cast<float>(FMath::Clamp(
					Before / FindViewReach(*Scene.Spot, ShownHeritage, CameraCloseUp, CameraCover), 0.6, 1.1) - 1.0) : 0.0f;
				CameraArrivalRate = bFigureStays ? CameraArrivalRate : 0.0f;
				CameraStepRate = 0.0f;
				UE_LOG(LogAcBridge, Log, TEXT("Character scene: over to 0x%04X, %s"), Scene.Spot->Landblock,
					Scene.bPlaceWhole ? TEXT("which stands") : TEXT("to be built"));
			}
		}
		if (Figure && !Figure->IsShown())
		{
			// The last one was deleted: a stage with nobody on it is not shown, only the place once it stands.
			Scene.Veil = IsBeforeList() ? Scene.Veil : 0.0;
			if (!Scene.bPlaceWhole)
			{
				Scene.HeldView.SetOpacity(0.0f);
				Enter(ESceneStep::Empty);
				break;
			}
		}
		Enter(ESceneStep::Settling);
		break;
	case ESceneStep::Settling:
		if (Now - Scene.StepSeconds >= SettleSeconds)
		{
			Enter(ESceneStep::Fading);
		}
		break;
	case ESceneStep::Fading:
	{
		Scene.FadedSeconds += FMath::Min(static_cast<double>(DeltaSeconds), LongestFadeStepSeconds);
		const float Left = static_cast<float>(1.0 - Scene.FadedSeconds / FadeSeconds);
		Scene.HeldView.SetOpacity(FMath::SmoothStep(0.0f, 1.0f, FMath::Max(Left, 0.0f)));
		// Most of it gone, the next screen may come.
		static constexpr float LeavingLeft = 0.35f;
		Scene.bFigureFades &= Left > LeavingLeft;
		if (Left <= 0.0f)
		{
			Enter(ESceneStep::Standing);
		}
		BeginChange(bSettled);
		break;
	}
	}
	if (Scene.Step == ESceneStep::Standing && Scene.bLeaving)
	{
		if (!Scene.bKeepsLatest)
		{
			Scene.bKeepsLatest = true;
			Scene.HeldView.KeepLatest();
		}
	}
	else if (Scene.Step == ESceneStep::Standing)
	{
		MakeFiguresReady();
	}
}

void UAcCharacterSceneDomain::AdvanceClearing()
{
	FAcCharacterSceneState& Scene = *State;
	if (Scene.bClearing && Streamer && !Streamer->IsRetiring() && FPlatformTime::Seconds() - Scene.PlaceSeconds > 0.1)
	{
		Scene.bClearing = false;
		if (GEngine)
		{
			GEngine->ForceGarbageCollection(true);
		}
	}
}

void UAcCharacterSceneDomain::BeginChange(bool bSettled)
{
	FAcCharacterSceneState& Scene = *State;
	if (Scene.Step == ESceneStep::Fading && Figure && !Figure->IsShown())
	{
		// The last of who left goes first: held again, it would stay.
		return;
	}
	const bool bLeaves = Scene.bFigureLeaves && Figure && Figure->IsShown();
	const bool bGoes = MayGoToPlace(bSettled);
	if (!bLeaves && !bGoes && Scene.Wanted != Scene.Spot && !HasRoomAhead())
	{
		// The stage it stands on while its place is built is the only one there is: figure and place go together.
		return;
	}
	const bool bChanges = bGoes || (Figure && !Figure->IsWhole());
	if (bLeaves || (bChanges && (!Figure || Figure->IsNextWhole())))
	{
		Scene.HeldView.Take();
		Scene.Step = ESceneStep::Taking;
		Scene.StepSeconds = FPlatformTime::Seconds();
	}
	else if (!bChanges && Scene.Wanted == Scene.Spot && Scene.bPlaceWhole && Scene.Step == ESceneStep::Standing)
	{
		PrepareAhead(bSettled);
	}
}

bool UAcCharacterSceneDomain::MayGoToPlace(bool bSettled)
{
	const FAcCharacterSceneState& Scene = *State;
	return Scene.Wanted != Scene.Spot && (Scene.Places.IsStanding(Scene.Wanted) ||
		(FPlatformTime::Seconds() - Scene.WantedSeconds >= SwitchDelaySeconds && !WaitsForPlace(bSettled)));
}

bool UAcCharacterSceneDomain::WaitsForPlace(bool bSettled)
{
	FAcCharacterSceneState& Scene = *State;
	if (!Scene.bPlaceWhole || !Figure || !Figure->IsShown())
	{
		return false;
	}
	if (!Scene.Places.IsBuilding(Scene.Wanted))
	{
		if (!HasRoomAhead())
		{
			return false;
		}
		Scene.Places.BuildNext(Scene.Wanted);
		Scene.Pipelines.Restart();
		Scene.AheadSeconds = FPlatformTime::Seconds();
		return true;
	}
	if (!bSettled || FPlatformTime::Seconds() - Scene.AheadSeconds < ShortestBuildSeconds)
	{
		return true;
	}
	UE_LOG(LogAcBridge, Log, TEXT("Character scene: 0x%04X built out of sight in %.0f ms"), Scene.Wanted->Landblock,
		(FPlatformTime::Seconds() - Scene.AheadSeconds) * 1000.0);
	Scene.Places.FinishAhead();
	return false;
}

void UAcCharacterSceneDomain::CompileGroundsAhead()
{
	FAcCharacterSceneState& Scene = *State;
	if (!Scene.bPlaceWhole || Scene.bLeaving || Scene.Wanted != Scene.Spot)
	{
		return;
	}
	const AActor* Terrain = Streamer ? Streamer->GetTerrainActorForBiome(Scene.Spot->Landblock) : nullptr;
	const UStaticMeshComponent* Surface = Terrain ? Terrain->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	const UAcRegionalScenerySubsystem* Scenery = Subsystem->GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>();
	if (!Surface || !Scenery)
	{
		return;
	}
	const UAcPreWorldDomain* PreWorld = Subsystem ? Subsystem->GetDomain<UAcPreWorldDomain>() : nullptr;
	const UAcPreWorldModel* Model = PreWorld ? PreWorld->GetModel() : nullptr;
	const EAcPreWorldPresentationMode Mode = Model ? Model->GetMode() : EAcPreWorldPresentationMode::Disconnected;
	const bool bBeforeList = Mode != EAcPreWorldPresentationMode::CharacterList &&
		Mode != EAcPreWorldPresentationMode::Creating && Mode != EAcPreWorldPresentationMode::Entering;
	if (bBeforeList && !Scene.LastPlayed.IsCurrent())
	{
		Scene.Grounds.CancelPendingLoad();
		return;
	}
	FAcCharacterSceneGrounds::FPlanInput Plan;
	Plan.EntryLandblock = FollowedGid > 0 ? Scene.EntryLandblock : 0u;
	Plan.EntryRadius = AcGroundWindow::GetPlayerRadius();
	Plan.ShownHeritage = Scene.Spot->Heritage;
	Plan.SceneRadius = FMath::Clamp(CVarSceneRadius.GetValueOnGameThread(), 0, 3);
	Plan.WantedPlaces = Scene.Places.GetWanted();
	Plan.bBeforeList = bBeforeList;
	Plan.bUsesOtherDats = UsesOtherDats();
	constexpr uint32 HoltburgLandblock = 0xA9B4u;
	if (!Plan.bUsesOtherDats && (Plan.EntryLandblock == HoltburgLandblock || Scene.Spot->Landblock == HoltburgLandblock))
	{
		if (UAcAssetLibrary* Assets = Subsystem->GetDomain<UAcAssetLibrary>())
		{
			Assets->RequestTownInteriorPipelines();
		}
	}
	Scene.Grounds.Update(*Streamer, *Scenery, *Surface, FAcCharacterSceneGrounds::PlanAreas(Plan));
}

void UAcCharacterSceneDomain::PrepareAhead(bool bSettled)
{
	FAcCharacterSceneState& Scene = *State;
	const double Now = FPlatformTime::Seconds();
	if (Scene.bLeaving)
	{
		return;
	}
	if (Scene.Places.IsBuildingAhead())
	{
		if (bSettled)
		{
			UE_LOG(LogAcBridge, Log, TEXT("Character scene: another place made ready in %.0f ms"), (Now - Scene.AheadSeconds) * 1000.0);
			Scene.Places.FinishAhead();
			// The next one may follow at once.
			Scene.AheadSeconds = Now - AheadDelaySeconds + AheadPauseSeconds;
		}
		return;
	}
	if (Now - FMath::Max3(Scene.StepSeconds, Scene.WholeSeconds, Scene.AheadSeconds) < AheadDelaySeconds)
	{
		return;
	}
	Scene.AheadSeconds = Now;
	if (HasRoomAhead())
	{
		if (bSettled && !IsRestingForPlayer())
		{
			Scene.Places.StartAhead();
			Scene.Pipelines.Restart();
		}
	}
	else if (FPlatformMemory::GetStats().AvailablePhysical <
		static_cast<uint64>(FMath::Max(CVarSceneAheadMemory.GetValueOnGameThread(), 0)) * 512 * 1024)
	{
		Scene.Places.DropLast();
	}
}

void UAcCharacterSceneDomain::PlaceCamera(UWorld& World)
{
	APlayerController* Controller = World.GetFirstPlayerController();
	FTransform Feet;
	if (!Controller || !FindFigurePlace(Feet))
	{
		return;
	}
	if (!Camera)
	{
		Camera = AcCharacterSceneCamera::Spawn(World);
		if (!Camera)
		{
			return;
		}
	}
	const FAcCharacterSceneSpot& Spot = *State->Spot;
	FMath::CriticallyDampedSmoothing(CameraCloseUp, CameraCloseUpRate, CloseUp, 0.0f, World.GetDeltaSeconds(), CloseUpSeconds);
	const bool bStill = UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion();
	FMath::CriticallyDampedSmoothing(CameraArrival, CameraArrivalRate, 0.0f, 0.0f, World.GetDeltaSeconds(), ArrivalSeconds);
	FMath::CriticallyDampedSmoothing(CameraStep, CameraStepRate, 0.0f, 0.0f, World.GetDeltaSeconds(), ArrivalSeconds);
	FMath::CriticallyDampedSmoothing(
		CameraEntry, CameraEntryRate, State->bLeaving ? 1.0f : 0.0f, 0.0f, World.GetDeltaSeconds(), EnterSeconds);
	FMath::CriticallyDampedSmoothing(
		CameraCover, CameraCoverRate, Cover, FVector2f::ZeroVector, World.GetDeltaSeconds(), CloseUpSeconds);
	FAcCharacterSceneView View = AcCharacterSceneSpots::FindView(Spot, ShownHeritage, CameraCloseUp, CameraCover);
	if (!bStill)
	{
		View.Distance *= (1.0 + CameraStep) * (1.0 + ArrivalStep * CameraArrival) * (1.0 - EnterStep * CameraEntry);
	}
	// Two slow swings each way that do not repeat together, less of them the closer the camera is.
	const double Now = World.GetTimeSeconds();
	const double Sway = bStill ? 0.0 : View.Distance / Spot.CameraDistance;
	const double DriftRight = Sway * DriftRightCm * (0.65 * FMath::Sin(Now * 0.21) + 0.35 * FMath::Sin(Now * 0.47));
	const double DriftUp = Sway * DriftUpCm * FMath::Sin(Now * 0.33);
	const FRotator Look(View.Pitch - FMath::RadiansToDegrees(DriftUp / View.Distance),
		Spot.CameraYaw - FMath::RadiansToDegrees(DriftRight / View.Distance), 0.0);
	FVector2D Size(16.0, 9.0);
	if (const UGameViewportClient* Viewport = World.GetGameViewport())
	{
		Viewport->GetViewportSize(Size);
	}
	const double Aspect = Size.X > 0.0 && Size.Y > 0.0 ? Size.X / Size.Y : 16.0 / 9.0;
	const double HalfWidth = AcCharacterSceneSpots::FindHalfHeight(View) * Aspect;
	const FRotationMatrix Level(FRotator(0.0, Spot.CameraYaw, 0.0));
	// The camera steps to the figure's side rather than turning, so the figure stands clear of the panels.
	const FVector Place = Feet.GetLocation() - Level.GetUnitAxis(EAxis::X) * View.Distance +
		Level.GetUnitAxis(EAxis::Y) * ((1.0 - 2.0 * FigureFraction) * HalfWidth * View.Distance + DriftRight) +
		FVector(0.0, 0.0, View.Height + DriftUp);
	Camera->GetCameraComponent()->SetFieldOfView(static_cast<float>(View.FieldOfView));
	Camera->SetActorLocationAndRotation(Place, Look);
	AcCharacterSceneCamera::HideOtherGround(*Controller, Spot.Landblock, *Subsystem);
	if (Controller->GetViewTarget() != Camera)
	{
		PreviousView = Controller->GetViewTarget();
		Controller->SetViewTarget(Camera);
	}
}

void UAcCharacterSceneDomain::Release()
{
	if (!bDrawn)
	{
		return;
	}
	bDrawn = false;
	CloseUp = CameraCloseUp = CameraCloseUpRate = 0.0f;
	CameraArrival = CameraArrivalRate = CameraStep = CameraStepRate = 0.0f;
	CameraEntry = CameraEntryRate = 0.0f;
	State->bLeaving = State->bKeepsLatest = State->bFigureLeaves = State->bFigureFades = false;
	if (!State->bCoversEntry)
	{
		State->HeldView.SetOpacity(0.0f);
	}
	State->LampShadows.Restore();
	State->Places.Show(State->Spot);
	State->Grounds.Reset();
	State->EntryLandblock = 0u;
	State->bCheckedServerDats = false;
	State->CheckedServerDatFolderId.Reset();
	State->CheckedServerDatDirectory.Reset();
	State->bServerUsesOtherDats = false;
	State->ServerListSelectionKey.Reset();
	State->bClearing = false;
	State->AssetPacer.Tick(false, 1.0);
	FAcAheadAllowance::StartFrame(false);
	AcGroundWindow::ClearScene();
	if (Figure)
	{
		Figure->Clear();
		Figure = nullptr;
	}
	State->WorldLights.Restore();
	if (Lights)
	{
		Lights->Clear();
		Lights = nullptr;
	}
	UAcCharacterSceneVeil::Clear();
	Veil = nullptr;
	if (Camera)
	{
		AcCharacterSceneCamera::Retire(*Camera, PreviousView.Get());
		Camera = nullptr;
	}
}
