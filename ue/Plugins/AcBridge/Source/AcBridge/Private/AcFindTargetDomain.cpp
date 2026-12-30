#include "AcFindTargetDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcChatDomain.h"
#include "AcCompassNavigation.h"
#include "AcFindTargetWidget.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcLocalSettingsScope.h"
#include "AcNativeSession.h"
#include "AcRadarDomain.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcAtomicFile.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

static const FName GAcFindTargetPanelId(TEXT("FindTarget"));
static const FName GAcFindTargetAction(TEXT("ui.find_target"));
/** Meters a map coordinate unit spans (0.1 per 24 m cell). */
static constexpr double GAcMetersPerCoordinate = 240.0;
/** The native nearby list is asked for this long before a look or a build is due, so it is fresh by then. */
static constexpr double GAcNearbyLeadSeconds = 0.1;

void UAcFindTargetDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Input = Owner.GetInputSource();
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

void UAcFindTargetDomain::Deinitialize()
{
	StopWatching();
	HideWorldMarks();
	MarksOverlay.Reset();
	++SoundRequest;
	bChoosingSound = false;
	if (Window)
	{
		Window->RemoveFromParent();
		Window->SetDomain(nullptr);
		Window = nullptr;
	}
	if (UAcChatDomain* Chat = BoundChat.Get())
	{
		Chat->OnTabsChanged().Remove(ChatTabsHandle);
	}
	BoundChat.Reset();
	ChatTabsHandle.Reset();
	Input = nullptr;
	Subsystem = nullptr;
}

void UAcFindTargetDomain::BindForTesting(UWorld* World, UAcUiWindowManager* WindowManager)
{
	TestWorld = World;
	TestWindowManager = WindowManager;
	if (WindowManager)
	{
		RegisterWindowHooks(*WindowManager);
	}
}

bool UAcFindTargetDomain::IsEnabled() const
{
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	return Settings && Settings->GetEnableFindTarget();
}

UAcUiWindowManager* UAcFindTargetDomain::GetWindowManager() const
{
	if (TestWindowManager)
	{
		return TestWindowManager;
	}
	return Subsystem ? Subsystem->GetDomain<UAcUiWindowManager>() : nullptr;
}

void UAcFindTargetDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	BindChatTabs();
	const bool bEnabled = IsEnabled();
	// The key does nothing while Find Target is off (find_target.md "The window"); it is taken either way.
	if (Input && Input->ConsumeActionPressed(GAcFindTargetAction) && bEnabled && Ctx.bInWorld)
	{
		if (IsWindowOpen())
		{
			CloseWindow();
		}
		else
		{
			OpenWindow();
		}
	}
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (!bEnabled || !Ctx.bInWorld || !Model || !Model->GetRadar().bValid)
	{
		// Off, the window closes and the watch, its lines and its marks stop at once; logged out, the targets go.
		if (!bEnabled || !Ctx.bInWorld)
		{
			CloseWindow();
			StopWatching();
			ForgetNativeObjects();
		}
		bWasEnabled = bEnabled && Ctx.bInWorld;
		return;
	}
	const FAcUiRadarState& Radar = Model->GetRadar();
	SyncCharacter(Radar.PlayerIid);
	const double Now = FPlatformTime::Seconds();
	if (!bWasEnabled)
	{
		// Turned on, or back in world: every target is new again and a look runs at once.
		Watch.Reset();
		NextLookSeconds = 0.0;
		bWasEnabled = true;
	}
	const bool bWindowOpen = IsWindowOpen();
	if (!bWindowOpen && (Nearby.HasBuilt() || !OpenGroups.IsEmpty()))
	{
		// Closed, the list, its first-seen times and its open groups are dropped.
		ResetNearby();
	}
	const bool bNearbyWanted = bWindowOpen && bNearbyInFront;
	// The native session lists every named object near the character; ask a moment before it is needed.
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (FAcNativeSession* Session = Lobby ? Lobby->FindNativeInWorldSession() : nullptr)
	{
		if (Now + GAcNearbyLeadSeconds >= NextLookSeconds ||
			(bNearbyWanted && Now + GAcNearbyLeadSeconds >= NextNearbySeconds))
		{
			Session->RequestNearby();
		}
		TArray<FAcNativeNearbyObject> Copied;
		if (Session->CopyNearby(NativeSerial, Copied))
		{
			// In the character's frame, as the radar's contacts are: X right, Y ahead.
			const double Heading = FMath::DegreesToRadians(static_cast<double>(Radar.HeadingDegrees));
			const double Cos = FMath::Cos(Heading);
			const double Sin = FMath::Sin(Heading);
			NativeObjects.Reset(Copied.Num());
			for (const FAcNativeNearbyObject& Source : Copied)
			{
				AcFindTarget::FNearbyObject& Object = NativeObjects.AddDefaulted_GetRef();
				Object.ObjectIid = Source.ObjectId;
				Object.Name = Source.Name;
				Object.Relative = FVector(Source.East * Cos - Source.North * Sin, Source.East * Sin + Source.North * Cos,
					Source.Up);
				Object.DistanceMeters = Source.Distance;
				Object.ItemType = Source.ItemType;
				Object.DescriptionFlags = Source.DescriptionFlags;
				Object.IconId = Source.IconId;
				Object.UnderlayIconId = Source.UnderlayIconId;
				Object.OverlayIconId = Source.OverlayIconId;
				Object.bFellow = Source.bFellow;
				Object.bAttackable = Source.bAttackable;
				Object.bPet = Source.PetOwnerId != 0;
			}
			bNativeObjects = true;
		}
	}
	else
	{
		ForgetNativeObjects();
	}
	if (Now >= NextLookSeconds)
	{
		NextLookSeconds = Now + AcFindTarget::LookIntervalSeconds;
		TArray<AcFindTarget::FCandidate> Candidates;
		if (bNativeObjects)
		{
			Candidates.Reserve(NativeObjects.Num());
			for (const AcFindTarget::FNearbyObject& Object : NativeObjects)
			{
				Candidates.Add({Object.ObjectIid, Object.Name, Object.Relative});
			}
		}
		else
		{
			Candidates.Reserve(Radar.Contacts.Num() + Radar.CompassContacts.Num());
			for (const TArray<FAcUiRadarContact>* List : {&Radar.Contacts, &Radar.CompassContacts})
			{
				for (const FAcUiRadarContact& Contact : *List)
				{
					if (Contact.ObjectIid == Radar.PlayerIid || Contact.Name.TrimStartAndEnd().IsEmpty())
					{
						continue;
					}
					Candidates.Add({Contact.ObjectIid, Contact.Name, Contact.Relative});
				}
			}
		}
		RunLook(Now, Candidates);
	}
	UpdateWorldMarks(Now, Options.bWatch && Options.bMarkInWorld);
	if (bNearbyWanted && Now >= NextNearbySeconds)
	{
		TArray<AcFindTarget::FNearbyObject> Objects;
		GatherNearby(Radar, Objects);
		BuildNearby(Now, Objects);
	}
	SendAlerts(Now);
}

void UAcFindTargetDomain::GatherNearby(const FAcUiRadarState& Radar, TArray<AcFindTarget::FNearbyObject>& Out) const
{
	if (bNativeObjects)
	{
		Out = NativeObjects;
		return;
	}
	// Retail: the radar's contacts, by name only (their kinds are not known here).
	TSet<int64> Listed;
	for (const TArray<FAcUiRadarContact>* List : {&Radar.Contacts, &Radar.CompassContacts})
	{
		for (const FAcUiRadarContact& Contact : *List)
		{
			if (Contact.ObjectIid == Radar.PlayerIid || Contact.Name.TrimStartAndEnd().IsEmpty() ||
				Listed.Contains(Contact.ObjectIid))
			{
				continue;
			}
			Listed.Add(Contact.ObjectIid);
			AcFindTarget::FNearbyObject& Object = Out.AddDefaulted_GetRef();
			Object.ObjectIid = Contact.ObjectIid;
			Object.Name = Contact.Name;
			Object.Relative = Contact.Relative;
			Object.DistanceMeters = Contact.Relative.Size();
		}
	}
}

void UAcFindTargetDomain::BuildNearby(const double Now, const TConstArrayView<AcFindTarget::FNearbyObject> Objects)
{
	Nearby.Build(Now, Objects);
	NearbyBuiltSeconds = Now;
	NextNearbySeconds = Now + AcFindTarget::NearbyBuildSeconds;
	Changed();
}

void UAcFindTargetDomain::BuildNearbyForTesting(const double Now,
	const TConstArrayView<AcFindTarget::FNearbyObject> Objects)
{
	BuildNearby(Now, Objects);
}

void UAcFindTargetDomain::ResetNearby()
{
	Nearby.Reset();
	OpenGroups.Reset();
	NextNearbySeconds = 0.0;
	Changed();
}

TArray<AcFindTarget::FNearbyRow> UAcFindTargetDomain::MakeNearbyRows(const FString& Filter) const
{
	return Nearby.MakeRows(NearbyBuiltSeconds, Options, Filter, OpenGroups);
}

UTexture2D* UAcFindTargetDomain::ResolveIcon(const uint32 IconId) const
{
	UAcInventoryDomain* Inventory = Subsystem && IconId ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	return Inventory ? Inventory->ResolveItemIcon(IconId, false) : nullptr;
}

void UAcFindTargetDomain::ToggleNearbyGroup(const FString& GroupKey)
{
	if (GroupKey.IsEmpty())
	{
		return;
	}
	if (OpenGroups.Remove(GroupKey) == 0)
	{
		OpenGroups.Add(GroupKey);
	}
	Changed();
}

void UAcFindTargetDomain::OnBridgeLost()
{
	CloseWindow();
	StopWatching();
	ForgetNativeObjects();
	bWasEnabled = false;
}

void UAcFindTargetDomain::LookForTesting(const double Now, const TConstArrayView<AcFindTarget::FCandidate> Candidates)
{
	RunLook(Now, Candidates);
}

void UAcFindTargetDomain::RunLook(const double Now, const TConstArrayView<AcFindTarget::FCandidate> Candidates)
{
	const TArray<AcFindTarget::FTarget> Before(Watch.GetTargets());
	TArray<AcFindTarget::FTarget> New;
	Watch.Look(Now, Candidates, WatchList, Options, New);
	if (Options.bChatAlert && !New.IsEmpty())
	{
		AlertQueue.Push(AcFindTarget::FormatAlert(New));
	}
	// Once per look that finds new targets, never queued (find_target.md "Alerts").
	if (Options.bSoundAlert && !New.IsEmpty())
	{
		PlayAlertSound();
	}
	const TConstArrayView<AcFindTarget::FTarget> After = Watch.GetTargets();
	bool bSame = Before.Num() == After.Num();
	for (int32 Index = 0; bSame && Index < After.Num(); ++Index)
	{
		bSame = Before[Index].ObjectIid == After[Index].ObjectIid &&
			FMath::FloorToInt32(Before[Index].DistanceMeters) == FMath::FloorToInt32(After[Index].DistanceMeters);
	}
	if (!bSame)
	{
		Changed();
	}
	PushMarks();
}

void UAcFindTargetDomain::PushMarks()
{
	UAcRadarDomain* Radar = Subsystem ? Subsystem->GetDomain<UAcRadarDomain>() : nullptr;
	if (!Radar)
	{
		return;
	}
	TArray<int64> Marks;
	for (const AcFindTarget::FTarget& Target : Watch.GetTargets())
	{
		if (Marks.Num() >= AcFindTarget::MaxCompassMarks)
		{
			break;
		}
		Marks.Add(Target.ObjectIid);
	}
	const bool bWatching = IsEnabled() && Options.bWatch && WatchList.ContainsByPredicate(
		[](const AcFindTarget::FWatchName& Name) { return Name.bEnabled; });
	Radar->SetFindTargetMarks(MoveTemp(Marks), bWatching ? static_cast<float>(Options.DetectionRange) : 0.0f);
}

void UAcFindTargetDomain::SendAlerts(const double Now)
{
	FString Line;
	if (!AlertQueue.Pop(Now, Line))
	{
		return;
	}
	// Only in the chosen chat tab, whatever its filters say; in Main Chat while that tab is gone or its window hidden
	// (find_target.md "Alerts").
	if (UAcChatDomain* Chat = FindChat())
	{
		Chat->PostTabNotice(Line, Options.ChatTabId);
	}
}

UAcChatDomain* UAcFindTargetDomain::FindChat() const
{
	if (ChatForTesting)
	{
		return ChatForTesting;
	}
	return Subsystem ? Subsystem->GetDomain<UAcChatDomain>() : nullptr;
}

void UAcFindTargetDomain::BindChatTabs()
{
	UAcChatDomain* Chat = FindChat();
	if (BoundChat.Get() == Chat)
	{
		return;
	}
	if (UAcChatDomain* Old = BoundChat.Get())
	{
		Old->OnTabsChanged().Remove(ChatTabsHandle);
	}
	ChatTabsHandle.Reset();
	BoundChat = Chat;
	if (Chat)
	{
		// A tab added, renamed, removed or moved: the Options tab's list follows.
		ChatTabsHandle = Chat->OnTabsChanged().AddWeakLambda(this, [this]() { Changed(); });
	}
	Changed();
}

TArray<AcFindTarget::FChatTabChoice> UAcFindTargetDomain::GetChatTabChoices() const
{
	TArray<AcFindTarget::FChatTabChoice> Choices;
	const UAcChatDomain* Chat = FindChat();
	if (!Chat)
	{
		return Choices;
	}
	const FString MainTab = Chat->GetMainChatTabId();
	for (const FAcLayoutChatTab& Tab : Chat->GetTabs())
	{
		if (!Tab.Id.Equals(MainTab, ESearchCase::IgnoreCase))
		{
			Choices.Add({Tab.Id, Tab.Name});
		}
	}
	return Choices;
}

FString UAcFindTargetDomain::ResolveAlertTab() const
{
	const UAcChatDomain* Chat = FindChat();
	return Chat ? Chat->ResolveNoticeTab(Options.ChatTabId) : FString();
}

void UAcFindTargetDomain::StopWatching()
{
	const bool bHadTargets = !Watch.GetTargets().IsEmpty();
	Watch.Reset();
	AlertQueue.Clear();
	WorldMarks.Reset();
	HideWorldMarks();
	if (UAcRadarDomain* Radar = Subsystem ? Subsystem->GetDomain<UAcRadarDomain>() : nullptr)
	{
		Radar->SetFindTargetMarks({}, 0.0f);
	}
	if (bHadTargets)
	{
		Changed();
	}
}

FString UAcFindTargetDomain::GetSelectedName() const
{
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (!Model || !Model->GetSelection().bValid || Model->GetSelection().SelectedIid == 0)
	{
		return FString();
	}
	return Model->GetSelection().Name.TrimStartAndEnd();
}

AcFindTarget::EAddResult UAcFindTargetDomain::AddWatchName(const FString& Text, const bool bExact)
{
	const AcFindTarget::EAddResult Result = AcFindTarget::Add(WatchList, Text, bExact);
	if (Result == AcFindTarget::EAddResult::Added)
	{
		Save();
		Changed();
		PushMarks();
	}
	return Result;
}

void UAcFindTargetDomain::RemoveWatchName(const int32 Index)
{
	if (WatchList.IsValidIndex(Index))
	{
		WatchList.RemoveAt(Index);
		Save();
		Changed();
	}
}

void UAcFindTargetDomain::SetWatchNameEnabled(const int32 Index, const bool bEnabled)
{
	if (WatchList.IsValidIndex(Index) && WatchList[Index].bEnabled != bEnabled)
	{
		WatchList[Index].bEnabled = bEnabled;
		Save();
		Changed();
	}
}

void UAcFindTargetDomain::SetOptions(const AcFindTarget::FOptions& InOptions)
{
	AcFindTarget::FOptions Next = InOptions;
	Next.DetectionRange = AcFindTarget::ClampDetectionRange(Next.DetectionRange);
	Next.AlertVolume = AcFindTarget::ClampAlertVolume(Next.AlertVolume);
	if (Next == Options)
	{
		return;
	}
	Options = Next;
	// The watch or the chat alert turned off empties the queue; the watch off empties Detected at once.
	if (!Options.bWatch || !Options.bChatAlert)
	{
		AlertQueue.Clear();
	}
	if (!Options.bWatch)
	{
		Watch.Reset();
	}
	NextLookSeconds = 0.0;
	Save();
	Changed();
	PushMarks();
}

bool UAcFindTargetDomain::ActivateTarget(const int64 ObjectIid)
{
	UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	UAcRadarDomain* RadarDomain = Subsystem ? Subsystem->GetDomain<UAcRadarDomain>() : nullptr;
	if (!Model || !RadarDomain)
	{
		return false;
	}
	const FAcUiRadarState& Radar = Model->GetRadar();
	FVector Relative{FVector::ZeroVector};
	if (!FindRelative(ObjectIid, Relative))
	{
		return false;
	}
	Model->Select(ObjectIid);
	// The place where it is now: the character's frame (X right, Y ahead) turned to east and north.
	const double Heading = FMath::DegreesToRadians(static_cast<double>(Radar.HeadingDegrees));
	const double East = Relative.X * FMath::Cos(Heading) + Relative.Y * FMath::Sin(Heading);
	const double North = -Relative.X * FMath::Sin(Heading) + Relative.Y * FMath::Cos(Heading);
	const AcCompassNavigation::FPlayerPlace& Place = RadarDomain->GetPlayerPlace();
	if (Place.bCoordinatesKnown && !Place.bInDungeon)
	{
		RadarDomain->SetDestination(AcCompassNavigation::MakeOutdoor(Place.NorthSouth + North / GAcMetersPerCoordinate,
			Place.EastWest + East / GAcMetersPerCoordinate));
	}
	else if (Place.bKnown)
	{
		RadarDomain->SetDestination(AcCompassNavigation::MakeDungeon(Place.Landblock,
			Place.LocalMeters + FVector2D(East, North)));
	}
	return true;
}

bool UAcFindTargetDomain::FindRelative(const int64 ObjectIid, FVector& OutRelative) const
{
	if (const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr)
	{
		const FAcUiRadarState& Radar = Model->GetRadar();
		for (const TArray<FAcUiRadarContact>* List : {&Radar.Contacts, &Radar.CompassContacts})
		{
			if (const FAcUiRadarContact* Contact = List->FindByPredicate([ObjectIid](const FAcUiRadarContact& Candidate)
			{
				return Candidate.ObjectIid == ObjectIid;
			}))
			{
				OutRelative = Contact->Relative;
				return true;
			}
		}
	}
	// Not on the radar (a door, a sign, past its range): where the native list last saw it.
	if (const AcFindTarget::FNearbyObject* Object = NativeObjects.FindByPredicate(
		[ObjectIid](const AcFindTarget::FNearbyObject& Candidate) { return Candidate.ObjectIid == ObjectIid; }))
	{
		OutRelative = Object->Relative;
		return true;
	}
	if (const AcFindTarget::FNearbyObject* Object = Nearby.Find(ObjectIid))
	{
		OutRelative = Object->Relative;
		return true;
	}
	return false;
}

//~ The per-character list

bool UAcFindTargetDomain::IsWriteBlocked() const
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		return true;
	}
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	return WindowManager && WindowManager->GetLayoutProfiles().IsSessionReadOnly();
}

void UAcFindTargetDomain::SyncCharacter(const int64 PlayerIid)
{
	if (PlayerIid == LoadedPlayerIid)
	{
		return;
	}
	FString Path;
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	if (Scope.bWritable && !Scope.Token.IsEmpty() && PlayerIid != 0)
	{
		Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("Accounts"), Scope.Token,
			TEXT("FindTarget"), FString::Printf(TEXT("%08X.json"), static_cast<uint32>(PlayerIid)));
	}
	LoadStore(PlayerIid, Path);
}

void UAcFindTargetDomain::UseStoreForTesting(const int64 PlayerIid, const FString& Path)
{
	LoadStore(PlayerIid, Path);
}

void UAcFindTargetDomain::ForgetNativeObjects()
{
	// Until the next list comes, the watch reads the radar: an earlier world's or character's objects are never
	// looked at again (they would be announced as new).
	NativeObjects.Reset();
	bNativeObjects = false;
}

void UAcFindTargetDomain::LoadStore(const int64 PlayerIid, const FString& Path)
{
	ForgetNativeObjects();
	LoadedPlayerIid = PlayerIid;
	WatchList.Reset();
	Options = AcFindTarget::FOptions();
	Watch.Reset();
	AlertQueue.Clear();
	StorePath = Path;
	NextLookSeconds = 0.0;
	AlertWave = nullptr;
	SoundMessage = FText::GetEmpty();
	// A dialog still open answers for the character it was opened for: drop its answer.
	++SoundRequest;
	bChoosingSound = false;
	Changed();
	if (StorePath.IsEmpty())
	{
		return;
	}
	if (!FPaths::FileExists(StorePath))
	{
		return;
	}
	FString Text;
	if (FFileHelper::LoadFileToString(Text, *StorePath) && AcFindTarget::Decode(Text, WatchList, Options))
	{
		LoadSoundCopy();
		return;
	}
	// Unreadable, or saved by another version: never overwrite it. Set it aside so the next save starts a new
	// file, and keep the list unsaved if it cannot be moved.
	WatchList.Reset();
	Options = AcFindTarget::FOptions();
	// A name of its own, so an earlier set-aside file is never replaced.
	FString SetAside = StorePath + TEXT(".unreadable");
	for (int32 Suffix = 1; FPaths::FileExists(SetAside) && Suffix < 100; ++Suffix)
	{
		SetAside = FString::Printf(TEXT("%s.unreadable.%d"), *StorePath, Suffix);
	}
	if (!FPaths::FileExists(SetAside) && IFileManager::Get().Move(*SetAside, *StorePath, false, true))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Find Target: %s is not a watch list this version reads; it is kept as %s and the list starts empty"),
			*StorePath, *SetAside);
	}
	else
	{
		UE_LOG(LogAcUi, Warning, TEXT("Find Target: %s is not a watch list this version reads; the list starts empty and is not saved"),
			*StorePath);
		StorePath.Reset();
	}
}

void UAcFindTargetDomain::Save()
{
	if (StorePath.IsEmpty() || IsWriteBlocked())
	{
		return;
	}
	const FTCHARToUTF8 Utf8(*AcFindTarget::Encode(WatchList, Options));
	if (AcUtil::AcWriteFileAtomically(StorePath, TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()),
		Utf8.Length())) != AcUtil::EAcAtomicWriteResult::Written)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Find Target: %s could not be written"), *StorePath);
	}
}

//~ The window

void UAcFindTargetDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	const TWeakObjectPtr<UAcFindTargetDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		Outcome.Via = TEXT("UAcFindTargetDomain::OpenWindow");
		if (!Weak.IsValid() || !Weak->OpenWindow())
		{
			return false;
		}
		if (Tab != INDEX_NONE && Weak->Window)
		{
			Weak->Window->ShowTab(Tab);
		}
		return true;
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		if (!Weak.IsValid() || !Weak->IsWindowOpen())
		{
			return false;
		}
		Weak->CloseWindow();
		Outcome.Via = TEXT("UAcFindTargetDomain::CloseWindow");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		if (!Weak.IsValid())
		{
			return false;
		}
		if (Weak->IsWindowOpen())
		{
			Weak->CloseWindow();
			Outcome.Via = TEXT("UAcFindTargetDomain::CloseWindow");
			return true;
		}
		Outcome.Via = TEXT("UAcFindTargetDomain::OpenWindow");
		return Weak->OpenWindow();
	};
	Hooks.TabCount = UAcFindTargetWidget::TabCount;
	WindowManager.RegisterWindowHooks(GAcFindTargetPanelId, MoveTemp(Hooks));
}

bool UAcFindTargetDomain::OpenWindow()
{
	if (!IsEnabled())
	{
		return false;
	}
	if (!Window)
	{
		UWorld* World = TestWorld ? TestWorld.Get() : (Subsystem ? Subsystem->GetWorld() : nullptr);
		if (!World || (!TestWorld && (!GEngine || !GEngine->GameViewport)))
		{
			return false;
		}
		Window = CreateWidget<UAcFindTargetWidget>(World, UAcFindTargetWidget::StaticClass());
		if (!Window)
		{
			return false;
		}
		Window->SetDomain(this);
		if (TestWindowManager)
		{
			TestWindowManager->Present(Window);
		}
		else
		{
			UAcUiWindowManager::PresentIn(Subsystem, Window);
		}
	}
	Window->SetWindowOpen(true);
	return true;
}

void UAcFindTargetDomain::CloseWindow()
{
	if (Window)
	{
		Window->SetWindowOpen(false);
	}
	if (Nearby.HasBuilt() || !OpenGroups.IsEmpty())
	{
		ResetNearby();
	}
}

bool UAcFindTargetDomain::IsWindowOpen() const
{
	return Window && Window->IsWindowOpen();
}
