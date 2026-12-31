#include "AcChatDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcBridgeInput.h"
#include "AcChat.h"
#include "AcChatRetailLayout.h"
#include "AcChatStartKeys.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcInputActionCatalog.h"
#include "AcNotificationsDomain.h"
#include "AcObjectMirror.h"
#include "AcFrameContext.h" // FAcFrameContextV2 -- Ctx.bInWorld; own the include (unity-blob independence)
#include "Algo/Find.h"
#include "Engine/Console.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SViewport.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "AcRetailUiDomain.h"
#include "Engine/GameInstance.h"
#include "MattekarMapSubsystem.h"

#define LOCTEXT_NAMESPACE "MattekarChat"

static TAutoConsoleVariable<int32> CVarChat(
	TEXT("ac.Chat"), 1, TEXT("Show the native Chat window and its tab windows. 0 disables them."), ECVF_Default);

void UAcChatDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// The model is registered before this domain (AcBridgeSubsystem.cpp): its events reach the log
	// in ring order.
	BindUiModel(Owner.GetUiModel());
	// Notifications registers before Chat (AcBridgeSubsystem.cpp): Mattekar's own lines reach the log too.
	BindNotifications(Owner.GetDomain<UAcNotificationsDomain>());
	ResolvedChatClass = nullptr;
	bChatClassResolved = false;
	Tabs = AcChatTabs::Defaults();
	DetachedTabIds.Reset();
	ShownTabIds.Reset();
	ShownTabIds.Add(FString(), AcChatTabs::MainTabId);
	// ADR 0046 section 5: the tabs and each tab's detached state live in the character's layout
	// profile and are read on each profile generation: synchronously when the window manager pushes
	// one (a reset from Settings runs after this frame's domain ticks), with TickDomain as the fallback.
	LastLayoutGeneration = INDEX_NONE;
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		LayoutPushedHandle = WindowManager->OnLayoutProfilePushed().AddUObject(
			this, &UAcChatDomain::HandleLayoutProfilePushed);
		RegisterChatSettingsHooks(*WindowManager);
	}
	// The player's own chat colours (Chat Settings), saved with their other UI settings.
	LoadKindColors();
	if (FSlateApplication::IsInitialized())
	{
		// Last in line: a key another preprocessor claims (the legacy view's, the overlay's) stays its own.
		StartKeyWatcher = AcChatStartKeys::MakeWatcher(*this);
		FSlateApplication::Get().RegisterInputPreProcessor(StartKeyWatcher, INDEX_NONE);
	}
}

void UAcChatDomain::Deinitialize()
{
	// Stock's shutdown closes an open /log with its closing line; logoff does not.
	CloseLogFile(/*bAnnounce=*/false);
	FinishChatHistorySave(/*bWait=*/true);
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		WindowManager->OnLayoutProfilePushed().Remove(LayoutPushedHandle);
	}
	LayoutPushedHandle.Reset();
	if (StartKeyWatcher.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(StartKeyWatcher);
	}
	StartKeyWatcher.Reset();
	BindUiModel(nullptr);
	BindNotifications(nullptr);
	TeardownChat();
	ChatLog.Clear();
	ResetRetailHistory();
	ResolvedChatClass = nullptr;
	bChatClassResolved = false;
	Subsystem = nullptr;
}

void UAcChatDomain::BindForTesting(UWorld* World, UAcUiWindowManager* WindowManager)
{
	TestWorld = World;
	TestWindowManager = WindowManager;
	if (Tabs.IsEmpty())
	{
		Tabs = AcChatTabs::Defaults();
		ShownTabIds.Add(FString(), AcChatTabs::MainTabId);
	}
	if (WindowManager != nullptr)
	{
		LayoutPushedHandle = WindowManager->OnLayoutProfilePushed().AddUObject(
			this, &UAcChatDomain::HandleLayoutProfilePushed);
		RegisterChatSettingsHooks(*WindowManager);
		if (WindowManager->GetLayoutProfiles().IsActive())
		{
			HandleLayoutProfilePushed();
		}
	}
}

UAcUiWindowManager* UAcChatDomain::GetWindowManager() const
{
	if (Subsystem != nullptr)
	{
		return Subsystem->GetDomain<UAcUiWindowManager>();
	}
	return TestWindowManager;
}

UWorld* UAcChatDomain::GetWidgetWorld() const
{
	return Subsystem != nullptr ? Subsystem->GetWorld() : TestWorld.Get();
}

void UAcChatDomain::HandleLayoutProfilePushed()
{
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	if (WindowManager != nullptr && WindowManager->GetLayoutProfiles().IsActive())
	{
		LastLayoutGeneration = WindowManager->GetLayoutGeneration();
		SyncTabsFromProfile();
		SyncChatHistoryPath();
	}
}

void UAcChatDomain::SyncChatHistoryPath()
{
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	const FAcLayoutProfileStore* Profiles = WindowManager != nullptr ? &WindowManager->GetLayoutProfiles() : nullptr;
	// Next to the layout profiles (Accounts/<token>/), never in them; no token: a read-only account scope.
	const FString Path = Profiles != nullptr && Profiles->IsActive() && !Profiles->GetAccountToken().IsEmpty()
		? FPaths::Combine(Profiles->GetRoot(), TEXT("Accounts"), Profiles->GetAccountToken(), FAcChatHistory::FileName)
		: FString();
	if (Path == ChatHistoryPath)
	{
		return;
	}
	FinishChatHistorySave(/*bWait=*/true);
	ChatHistoryPath = Path;
	bChatHistoryHasUnsavedLines = false;
	FString Error;
	if (Path.IsEmpty())
	{
		ChatHistory.SetLines({});
	}
	else if (!ChatHistory.Load(Path, Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Chat history %s not read (%s); it starts empty"), *Path, *Error);
	}
}

void UAcChatDomain::FinishChatHistorySave(bool bWait)
{
	if (const TOptional<FAcBackgroundSave::FResult> Result = ChatHistorySave.Take(bWait); Result && !Result->bSaved)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Chat history %s"), *Result->Diagnostic);
	}
}

void UAcChatDomain::RecordSentChat(const FString& Line)
{
	if (!ChatHistoryPath.IsEmpty() && IsColorWriteBlocked())
	{
		// Tooling or a read-only session: recalled this session, never saved.
		bChatHistoryHasUnsavedLines |= ChatHistory.Record(Line);
		return;
	}
	// Lines are typed, so the last one's write is as good as always done by now.
	FinishChatHistorySave(/*bWait=*/true);
	if (bChatHistoryHasUnsavedLines)
	{
		FString Error;
		// The next saved line never carries those: the file's own lines come back first.
		bChatHistoryHasUnsavedLines = false;
		if (!ChatHistory.Load(ChatHistoryPath, Error))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Chat history %s not read (%s); it starts empty"), *ChatHistoryPath, *Error);
		}
	}
	if (!ChatHistory.Record(Line) || ChatHistoryPath.IsEmpty())
	{
		return;
	}
	ChatHistorySave.Start([History = ChatHistory, Path = ChatHistoryPath]
	{
		FAcBackgroundSave::FResult Result;
		FString Error;
		Result.bSaved = History.Save(Path, Error);
		if (!Result.bSaved)
		{
			Result.Diagnostic = FString::Printf(TEXT("%s not saved: %s"), *Path, *Error);
		}
		return Result;
	});
}

bool UAcChatDomain::RecallChatHistory(bool bOlder, const FString& Current, FString& OutText)
{
	return bOlder ? ChatHistory.RecallOlder(Current, OutText) : ChatHistory.RecallNewer(OutText);
}

void UAcChatDomain::SyncTabsFromProfile()
{
	// A pushed profile replaces the tabs: a drag in progress ends first.
	CancelTabDrag();
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	if (WindowManager == nullptr)
	{
		return;
	}
	TArray<FAcLayoutChatTab> ProfileTabs;
	Tabs = WindowManager->GetChatTabs(ProfileTabs) ? MoveTemp(ProfileTabs) : AcChatTabs::Defaults();
	// A pushed tab with timestamps on stamps every line it shows, as one read at start does (#7805).
	TimestampTabSerials.Reset();
	// That can stamp lines a selection's offsets name unstamped: every selection ends with the push.
	ClearLogSelections(nullptr);
	TSet<FString> DetachedEntries;
	for (const FAcLayoutChatTab& Tab : Tabs)
	{
		if (WindowManager->IsPanelDetached(TabPanelId(Tab.Id)))
		{
			DetachedEntries.Add(Tab.Id);
		}
	}
	ResolveTabWindows(DetachedEntries);
	// #10035: a profile from before the numbers has its windows numbered in list order; the next edit saves them.
	AcChatTabs::NumberWindows(Tabs, DetachedTabIds);
	NormalizeSessionState();
	// Windows no longer some tab's (or gone) close now; new ones open on the in-world tick.
	TArray<FString> Open;
	DetachedWindows.GetKeys(Open);
	for (const FString& TabId : Open)
	{
		if (!DetachedTabIds.Contains(TabId))
		{
			CloseTabWindow(TabId);
		}
	}
	TabsChanged.Broadcast();
}

void UAcChatDomain::ResolveTabWindows(const TSet<FString>& DetachedEntries)
{
	TArray<FString> Named;
	for (const FAcLayoutChatTab& Tab : Tabs)
	{
		Named.Add(Tab.Window);
	}
	TSet<FString> Entries = DetachedEntries;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		DetachedTabIds.Reset();
		bool bChatHasTab = false;
		for (int32 Index = 0; Index < Tabs.Num(); ++Index)
		{
			FAcLayoutChatTab& Tab = Tabs[Index];
			Tab.Window.Reset();
			if (!Named[Index].IsEmpty())
			{
				// Docked to an earlier main tab (in the list's own spelling); a dangling name is Chat's.
				if (const FString* Main = DetachedTabIds.Find(Named[Index]))
				{
					Tab.Window = *Main;
				}
				else
				{
					bChatHasTab = true;
				}
			}
			else if (Entries.Contains(Tab.Id))
			{
				DetachedTabIds.Add(Tab.Id);
			}
			else
			{
				bChatHasTab = true;
			}
		}
		if (bChatHasTab || Tabs.IsEmpty())
		{
			return;
		}
		// Every tab would be off the Chat window: its first tab stays on it (tabs docked to it read as Chat's).
		Entries.Remove(Tabs[0].Id);
	}
}

void UAcChatDomain::NormalizeSessionState()
{
	if (Tabs.IsEmpty())
	{
		Tabs = AcChatTabs::Defaults();
		DetachedTabIds.Reset();
	}
	// Tab ids compare ignoring case (the format's rule): keep the sets in the list's own spelling.
	TSet<FString> Known;
	for (const FAcLayoutChatTab& Tab : Tabs)
	{
		Known.Add(Tab.Id);
	}
	for (auto It = DetachedTabIds.CreateIterator(); It; ++It)
	{
		if (!Known.Contains(*It))
		{
			It.RemoveCurrent();
		}
	}
	// Each window shows one of its own tabs: the one it showed, else its first.
	TArray<FString> WindowKeys = {FString()};
	WindowKeys.Append(DetachedTabIds.Array());
	TMap<FString, FString> Shown;
	for (const FString& Key : WindowKeys)
	{
		const TArray<FString> WindowTabs = GetWindowTabIds(Key);
		if (WindowTabs.IsEmpty())
		{
			continue;
		}
		const FString* Current = ShownTabIds.Find(Key);
		const int32 Kept = Current != nullptr ? WindowTabs.IndexOfByKey(*Current) : INDEX_NONE;
		Shown.Add(Key, WindowTabs[Kept != INDEX_NONE ? Kept : 0]);
	}
	ShownTabIds = MoveTemp(Shown);
	for (auto It = UnreadCounts.CreateIterator(); It; ++It)
	{
		const FAcLayoutChatTab* Tab = FindTab(It.Key());
		if (Tab == nullptr || IsShownTab(*Tab) || !AcChatTabs::CountsUnread(*Tab))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = TellAlertTabIds.CreateIterator(); It; ++It)
	{
		if (!UnreadCounts.Contains(*It))
		{
			It.RemoveCurrent();
		}
	}
}

void UAcChatDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	FinishChatHistorySave(/*bWait=*/false);
	if (TabDrag.IsSourceLost())
	{
		// The window the tab was dragged from is gone (its tab can no longer end the drag).
		CancelTabDrag();
	}
	if (const UAcUiWindowManager* WindowManager = GetWindowManager();
		WindowManager != nullptr && WindowManager->GetLayoutProfiles().IsActive() &&
		WindowManager->GetLayoutGeneration() != LastLayoutGeneration)
	{
		// Fallback: a generation that moved without a push is followed here.
		HandleLayoutProfilePushed();
	}
	// #2676: the player whose spell words are their own (the id, else the character's name).
	FAcChatSelf Self;
	if (Ctx.bInWorld)
	{
		Self.Iid = Ctx.PlayerGuid;
		if (const UAcUiWindowManager* WindowManager = GetWindowManager())
		{
			Self.Name = WindowManager->GetLayoutProfiles().GetCharacterName();
		}
	}
	if (Self.Iid != ChatLog.GetSelf().Iid || !Self.Name.Equals(ChatLog.GetSelf().Name, ESearchCase::CaseSensitive))
	{
		if (Self.Iid != ChatLog.GetSelf().Iid)
		{
			ResetRetailHistory();
		}
		ChatLog.SetSelf(Self);
	}
	TickChatScript(Ctx.bInWorld);
	if (CVarChat.GetValueOnGameThread() == 0)
	{
		TeardownChat();
		return;
	}
	if (Ctx.bInWorld)
	{
		EnsureWindows();
		// Original View's native UI preview draws retail's main chat with the player's DAT art (#5142).
		const UAcLegacyViewDomain* LegacyView = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
		if (MainChatWidget)
		{
			const bool bRetail = LegacyView && LegacyView->IsRetailUiHosted();
			TickRetailHistory(Ctx, bRetail);
			const bool bFontPreferenceChanged = bRetail
				? RetailFontPreferences.Poll(Subsystem.Get()) : RetailFontPreferences.PollOptions(nullptr);
			if (bRetail && bFontPreferenceChanged)
			{
				RetailLogFontFace = RetailFontPreferences.Read(AcChatRetail::FontFacePreference);
			}
			// On Original View's retail UI host (#5387).
			MainChatWidget->SetRetailUiHost(bRetail ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr);
			MainChatWidget->SetOriginalViewAppearance(bRetail
				? LegacyView->GetNativeUiPreviewAppearance() : nullptr);
			MainChatWidget->RefreshRetailLogFont();
			MainChatWidget->SyncRetailFloatingWindows();
		}
	}
}

void UAcChatDomain::OnBridgeLost()
{
	TeardownChat();
	// As the model forgets its recent lines (UAcUiModel::OnBridgeLost).
	ChatLog.Clear();
	ChatScript.Clear();
	ResetRetailHistory();
	NativeChatFilterRevision = 0;
	NativeChatFilterPlayer = 0;
	NativeChatFilters.Reset();
	UnreadCounts.Reset();
	TellAlertTabIds.Reset();
}

FString UAcChatDomain::GetResolvedChatClassPath() const
{
	return ResolvedChatClass ? ResolvedChatClass->GetPathName() : FString();
}

void UAcChatDomain::BindUiModel(UAcUiModel* Model)
{
	if (UiModel != nullptr)
	{
		UiModel->OnChatMessage.RemoveDynamic(this, &UAcChatDomain::HandleChatMessage);
		UiModel->OnSystemMessage.RemoveDynamic(this, &UAcChatDomain::HandleSystemMessage);
		UiModel->OnCombatHit.RemoveDynamic(this, &UAcChatDomain::HandleCombatHit);
	}
	UiModel = Model;
	if (UiModel != nullptr)
	{
		UiModel->OnChatMessage.AddUniqueDynamic(this, &UAcChatDomain::HandleChatMessage);
		UiModel->OnSystemMessage.AddUniqueDynamic(this, &UAcChatDomain::HandleSystemMessage);
		UiModel->OnCombatHit.AddUniqueDynamic(this, &UAcChatDomain::HandleCombatHit);
	}
}

void UAcChatDomain::BindNotifications(UAcNotificationsDomain* Notifications)
{
	if (BoundNotifications != nullptr)
	{
		BoundNotifications->OnPosted().Remove(NotificationPostedHandle);
	}
	NotificationPostedHandle.Reset();
	BoundNotifications = Notifications;
	if (BoundNotifications != nullptr)
	{
		NotificationPostedHandle = BoundNotifications->OnPosted().AddUObject(this, &UAcChatDomain::HandleNotificationPosted);
	}
}

void UAcChatDomain::HandleNotificationPosted(const FText& Text)
{
	// Mattekar's own lines (a use the client refused before it reached the server) show centre-screen,
	// so they are screen lines, as the game's own centre-screen lines are (review C9-2).
	if (ChatLog.AddNotification(Text.ToString()))
	{
		AnnounceNewestLine();
	}
}

void UAcChatDomain::HandleChatMessage(const FAcUiChatMessage& Message)
{
	if (ChatLog.AddChat(Message))
	{
		AnnounceNewestLine(UiModel->GetDispatchRetailSequence());
	}
}

void UAcChatDomain::HandleSystemMessage(const FAcUiSystemMessage& Message)
{
	if (ChatLog.AddSystem(Message))
	{
		// A copy: a listener may add to the log.
		const FAcChatLogLine Line = ChatLog.GetLines().Last();
		AnnounceNewestLine(UiModel->GetDispatchRetailSequence(), ResolveDecalChatTarget(Message.DecalChatTarget));
		if (Message.bRefusal && !Message.bScreen && BoundNotifications != nullptr && !IsNewestLineInView(Line))
		{
			BoundNotifications->ShowChatRefusal(Line.Line);
		}
	}
}

void UAcChatDomain::HandleCombatHit(const FAcUiCombatHit& Hit)
{
	// Chat Settings' combat options (#2114) keep a record out of Chat alone: the model's other listeners
	// (floating combat text, Loot All's damage stop) still get it.
	if (!CombatOptions.Hides(Hit) && ChatLog.AddCombat(Hit))
	{
		AnnounceNewestLine(UiModel->GetDispatchRetailSequence());
	}
}

void UAcChatDomain::AddToolingLine(EAcChatKind Kind, int32 ChatType, FString Line)
{
	if (!Line.IsEmpty())
	{
		ChatLog.Add(Kind, MoveTemp(Line), ChatType);
		AnnounceNewestLine();
	}
}

void UAcChatDomain::AddToolingChat(const FAcUiChatMessage& Message)
{
	if (ChatLog.AddChat(Message))
	{
		AnnounceNewestLine();
	}
}

void UAcChatDomain::AddModLocalLine(const FString& Line, EAcUiChatLineTone Tone)
{
	if (Line.IsEmpty())
	{
		return;
	}
	FName ColorToken = TEXT("color.info");
	int32 RetailTextType = 14;
	switch (Tone)
	{
	case EAcUiChatLineTone::Positive:
		ColorToken = TEXT("color.positive");
		RetailTextType = 0;
		break;
	case EAcUiChatLineTone::Warning:
		ColorToken = TEXT("color.warning");
		RetailTextType = 18;
		break;
	case EAcUiChatLineTone::Error:
		ColorToken = TEXT("color.negative");
		RetailTextType = 6;
		break;
	case EAcUiChatLineTone::Normal:
	default:
		break;
	}
	ChatLog.AddModLine(Line, ColorToken, RetailTextType);
	// On Original View's retail surface, route to main chat (bit 0).
	AnnounceNewestLine({}, uint8{1});
}

void UAcChatDomain::AnnounceNewestLine(TOptional<uint32> RetailSequence, TOptional<uint8> RetailRoutes)
{
	// Chat events arrive before the Settings domain projects player options for this frame.
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	uint32 BridgeEpoch = 0u;
	if (Reader && RetailSequence)
	{
		Reader->GetBridgeEpoch(BridgeEpoch);
	}
	ChatLog.SetNewestRetailEventSequence(RetailSequence, BridgeEpoch);
	if (RetailRoutes || Reader)
	{
		ChatLog.SetNewestRetailWindowRoutes(RetailRoutes ? RetailRoutes :
			ResolveRetailWindowRoutes(*Reader, ChatLog.GetLines().Last().RetailTextType));
	}
	const FDateTime Now = FDateTime::Now();
	// Every line keeps its arrival time: a Remastered tab with timestamps on shows it (#7805).
	ChatLog.SetNewestArrivalTimestamp(Now);
	if (Reader && UiModel && AcChatRetail::IsTimestampEnabled(*Reader, UiModel->GetVitals().PlayerIid))
	{
		ChatLog.SetNewestRetailTimestamp(Now);
	}
	// A copy: a listener may add to the log.
	const FAcChatLogLine Newest = ChatLog.GetLines().Last();
	// Unread: every tab that shows the line and is not the one its window shows (P3-27c: every window's
	// strip counts; a window of one tab shows it, so counts nothing), unless the tab counts none (#2621).
	for (const FAcLayoutChatTab& Tab : Tabs)
	{
		if (!IsShownTab(Tab) && AcChatTabs::CountsUnread(Tab) && Newest.ShowsIn(Tab.Id, Tab.Filters))
		{
			++UnreadCounts.FindOrAdd(Tab.Id);
			if (Newest.Kind == EAcChatKind::Tell)
			{
				TellAlertTabIds.Add(Tab.Id);
			}
		}
	}
	WriteToLogFile(Newest);
	ChatLineAdded.Broadcast(Newest);
}

//~ Tabs

FName UAcChatDomain::TabPanelId(const FString& TabId)
{
	return FName(*(FString(AcLayoutProfileFormat::ChatPanelKey) + TEXT(".") + TabId));
}

int32 UAcChatDomain::IndexOfTab(const FString& TabId) const
{
	return Tabs.IndexOfByPredicate([&TabId](const FAcLayoutChatTab& Tab)
	{
		return Tab.Id.Equals(TabId, ESearchCase::IgnoreCase);
	});
}

const FAcLayoutChatTab* UAcChatDomain::FindTab(const FString& TabId) const
{
	const int32 Index = IndexOfTab(TabId);
	return Tabs.IsValidIndex(Index) ? &Tabs[Index] : nullptr;
}

FString UAcChatDomain::GetTabWindow(const FString& TabId) const
{
	const FAcLayoutChatTab* Tab = FindTab(TabId);
	if (Tab == nullptr)
	{
		return FString();
	}
	return DetachedTabIds.Contains(Tab->Id) ? Tab->Id : Tab->Window;
}

bool UAcChatDomain::IsMainTab(const FString& TabId) const
{
	const TArray<FString> WindowTabs = GetWindowTabIds(GetTabWindow(TabId));
	return !WindowTabs.IsEmpty() && WindowTabs[0].Equals(TabId, ESearchCase::IgnoreCase);
}

TArray<FString> UAcChatDomain::GetWindowTabIds(const FString& WindowKey) const
{
	TArray<FString> WindowTabs;
	for (const FAcLayoutChatTab& Tab : Tabs)
	{
		const FString& Key = DetachedTabIds.Contains(Tab.Id) ? Tab.Id : Tab.Window;
		if (Key.Equals(WindowKey, ESearchCase::IgnoreCase))
		{
			WindowTabs.Add(Tab.Id);
		}
	}
	return WindowTabs;
}

int32 UAcChatDomain::CountAttachedTabs() const
{
	return GetAttachedTabIds().Num();
}

FString UAcChatDomain::GetShownTabId(const FString& WindowKey) const
{
	return ShownTabIds.FindRef(WindowKey);
}

bool UAcChatDomain::IsShownTab(const FAcLayoutChatTab& Tab) const
{
	return GetShownTabId(GetTabWindow(Tab.Id)).Equals(Tab.Id, ESearchCase::IgnoreCase);
}

int32 UAcChatDomain::GetUnreadCount(const FString& TabId) const
{
	const int32* Count = UnreadCounts.Find(TabId);
	return Count != nullptr ? *Count : 0;
}

bool UAcChatDomain::IsNewestLineInView(const FAcChatLogLine& Line) const
{
	if (MainChatWidget != nullptr && MainChatWidget->IsNewestLineInView(Line))
	{
		return true;
	}
	for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Window : DetachedWindows)
	{
		if (Window.Value != nullptr && Window.Value->IsNewestLineInView(Line))
		{
			return true;
		}
	}
	return false;
}

UAcChatWidget* UAcChatDomain::FindWindow(const FString& WindowKey) const
{
	if (WindowKey.IsEmpty())
	{
		return MainChatWidget;
	}
	const TObjectPtr<UAcChatWidget>* Window = DetachedWindows.Find(WindowKey);
	return Window != nullptr ? Window->Get() : nullptr;
}

UAcChatWidget* UAcChatDomain::FindTabWindow(const FString& TabId) const
{
	const FString Key = GetTabWindow(TabId);
	return Key.IsEmpty() ? nullptr : FindWindow(Key);
}

void UAcChatDomain::SelectTab(const FString& TabId)
{
	const FAcLayoutChatTab* Tab = FindTab(TabId);
	if (Tab == nullptr)
	{
		return;
	}
	if (!IsShownTab(*Tab))
	{
		// Lines that seem to come late, all at once, may have come while another tab was open.
		UE_LOG(LogAcUi, Log, TEXT("Chat tab %s shown: %d unread lines"), *Tab->Id, GetUnreadCount(Tab->Id));
	}
	ShownTabIds.Add(GetTabWindow(Tab->Id), Tab->Id);
	UnreadCounts.Remove(Tab->Id);
	TellAlertTabIds.Remove(Tab->Id);
	TabsChanged.Broadcast();
}

void UAcChatDomain::CommitTabs()
{
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		WindowManager->RecordChatTabs(Tabs);
	}
	TabsChanged.Broadcast();
}

FText UAcChatDomain::WhyCannotAddTab() const
{
	return Tabs.Num() >= AcLayoutProfileFormat::MaxChatTabs
		? FText::Format(LOCTEXT("TabLimit", "Chat has room for {0} tabs."), AcLayoutProfileFormat::MaxChatTabs)
		: FText::GetEmpty();
}

FText UAcChatDomain::WhyCannotRemoveTab(const FString& TabId) const
{
	const FAcLayoutChatTab* Tab = FindTab(TabId);
	if (Tab == nullptr)
	{
		return LOCTEXT("TabGone", "That tab is gone.");
	}
	return !IsTabDetached(Tab->Id) && CountAttachedTabs() <= 1
		? LOCTEXT("KeepOneTab", "Chat keeps at least one tab.") : FText::GetEmpty();
}

FText UAcChatDomain::WhyCannotDetachTab(const FString& TabId) const
{
	const FAcLayoutChatTab* Tab = FindTab(TabId);
	if (Tab == nullptr)
	{
		return LOCTEXT("TabGone", "That tab is gone.");
	}
	const FString Key = GetTabWindow(Tab->Id);
	if (GetWindowTabIds(Key).Num() > 1)
	{
		return FText::GetEmpty();
	}
	return Key.IsEmpty() ? LOCTEXT("KeepOneTab", "Chat keeps at least one tab.")
		: LOCTEXT("AlreadyOwnWindow", "This tab is already its own window.");
}

FString UAcChatDomain::MakeNewTabId() const
{
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	FRandomStream Random(static_cast<int32>(FPlatformTime::Cycles()));
	return AcChatTabs::MakeTabId(Random, [this, WindowManager](const FString& Candidate)
	{
		return IndexOfTab(Candidate) != INDEX_NONE ||
			(WindowManager != nullptr && WindowManager->GetLayoutProfiles().IsChatTabIdTaken(Candidate));
	});
}

FString UAcChatDomain::AddTab()
{
	CancelTabDrag();
	if (!WhyCannotAddTab().IsEmpty())
	{
		return FString();
	}
	const FString Id = MakeNewTabId();
	if (Id.IsEmpty())
	{
		return FString();
	}
	FAcLayoutChatTab& Tab = Tabs.AddDefaulted_GetRef();
	Tab.Id = Id;
	Tab.Name = LOCTEXT("NewTab", "New Tab").ToString();
	Tab.Filters = {AcChatTabs::ChatGroupKey};
	// On the Chat window's strip (after every tab, so no window's main tab changes), on view.
	ShownTabIds.Add(FString(), Id);
	CommitTabs();
	return Id;
}

bool UAcChatDomain::RenameTab(const FString& TabId, const FString& EnteredName)
{
	const int32 Index = IndexOfTab(TabId);
	FString Name;
	if (!Tabs.IsValidIndex(Index) || !AcChatTabs::NormalizeName(EnteredName, Name))
	{
		return false;
	}
	if (!Tabs[Index].Name.Equals(Name, ESearchCase::CaseSensitive))
	{
		Tabs[Index].Name = Name;
		CommitTabs();
	}
	return true;
}

bool UAcChatDomain::RemoveTab(const FString& TabId)
{
	CancelTabDrag();
	const int32 Index = IndexOfTab(TabId);
	if (!Tabs.IsValidIndex(Index) || !WhyCannotRemoveTab(TabId).IsEmpty())
	{
		return false;
	}
	const FString Id = Tabs[Index].Id;
	// A main tab's window passes to its next tab, which inherits its place: before its entry goes.
	TArray<FAcLayoutChatTab> Next = GetTabsByWindow();
	Next.RemoveAt(Index);
	if (!CommitArrangement(MoveTemp(Next)))
	{
		return false;
	}
	PendingPlacements.Remove(Id);
	ClearedTabSerials.Remove(Id);
	TimestampTabSerials.Remove(Id);
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		WindowManager->RecordPanelRemoved(TabPanelId(Id));
	}
	return true;
}

bool UAcChatDomain::MoveTab(const FString& TabId, int32 Direction)
{
	CancelTabDrag();
	const FString Key = GetTabWindow(TabId);
	const TArray<FString> Strip = GetWindowTabIds(Key);
	const int32 Index = Strip.IndexOfByKey(TabId);
	const int32 Target = Index + (Direction < 0 ? -1 : 1);
	if (Index == INDEX_NONE || !Strip.IsValidIndex(Target))
	{
		return false;
	}
	// The gap before the tab to its left, or after the tab to its right.
	return MoveTabToWindow(TabId, Key, Direction < 0 ? Target : Target + 1);
}

bool UAcChatDomain::SetTabFilter(const FString& TabId, EAcChatKind Kind, bool bOn)
{
	const int32 Index = IndexOfTab(TabId);
	if (!Tabs.IsValidIndex(Index) || AcChatTabs::Selects(Tabs[Index].Filters, Kind) == bOn)
	{
		return false;
	}
	Tabs[Index].Filters = AcChatTabs::ToggleKind(Tabs[Index].Filters, Kind, bOn);
	CommitTabs();
	return true;
}

bool UAcChatDomain::SetTabCountsUnread(const FString& TabId, bool bOn)
{
	const int32 Index = IndexOfTab(TabId);
	if (!Tabs.IsValidIndex(Index) || AcChatTabs::CountsUnread(Tabs[Index]) == bOn)
	{
		return false;
	}
	// The player's choice is kept even where it matches the default, so a later default never overrides it.
	Tabs[Index].CountUnread = bOn;
	// Off forgets what the tab had counted; on counts from now (the lines it missed stay uncounted).
	UnreadCounts.Remove(Tabs[Index].Id);
	TellAlertTabIds.Remove(Tabs[Index].Id);
	CommitTabs();
	return true;
}

bool UAcChatDomain::SetTabShowsTimestamps(const FString& TabId, bool bOn)
{
	const int32 Index = IndexOfTab(TabId);
	if (!Tabs.IsValidIndex(Index) || Tabs[Index].bShowTimestamps == bOn)
	{
		return false;
	}
	Tabs[Index].bShowTimestamps = bOn;
	if (bOn)
	{
		// Lines from now on: the ones already shown keep their look, as Original View's option does.
		TimestampTabSerials.Add(Tabs[Index].Id, ChatLog.GetNextSerial());
	}
	else
	{
		TimestampTabSerials.Remove(Tabs[Index].Id);
	}
	// The stamps move the tab's text under a selection: one on it ends (its offsets name the old text).
	ClearLogSelections(&Tabs[Index].Id);
	CommitTabs();
	return true;
}

void UAcChatDomain::ClearLogSelections(const FString* TabId)
{
	TArray<UAcChatWidget*> Windows = {MainChatWidget.Get()};
	for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Detached : DetachedWindows)
	{
		Windows.Add(Detached.Value.Get());
	}
	for (UAcChatWidget* Window : Windows)
	{
		if (Window && (!TabId || Window->GetShownTabId() == *TabId))
		{
			// The Remastered log's alone: Original View's logs show their own lines, which neither change touches.
			Window->ClearRemasteredLogSelection();
		}
	}
}

bool UAcChatDomain::ConsumeInputAction(FName ActionId)
{
	UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	return Input != nullptr && Input->ConsumeActionPressed(ActionId);
}

bool UAcChatDomain::IsChatEntryFocused() const
{
	return FindFocusedEntryWindow() != nullptr;
}

UAcChatWidget* UAcChatDomain::FindFocusedEntryWindow() const
{
	if (MainChatWidget && MainChatWidget->IsChatEntryFocused())
	{
		return MainChatWidget;
	}
	for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Window : DetachedWindows)
	{
		if (Window.Value && Window.Value->IsChatEntryFocused())
		{
			return Window.Value;
		}
	}
	return nullptr;
}

void UAcChatDomain::DismissRetailTalkFocusOutside(const FVector2D& ScreenPosition)
{
	if (MainChatWidget)
	{
		MainChatWidget->DismissRetailTalkFocusOutside(ScreenPosition);
	}
}

bool UAcChatDomain::HandleStartKeyDown(const FKeyEvent& Event)
{
	if (Event.IsRepeat())
	{
		// A held bound start key's repeats stay claimed until its release opens the entry.
		return PendingStartCharacter != 0 && PendingStartKey == Event.GetKey();
	}
	// A new press of the held key ends one whose release never came here (the keyboard went elsewhere). Another key
	// pressed while it is held leaves it pending: its release still opens the entry, the gates checked again then.
	if (PendingStartKey == Event.GetKey())
	{
		PendingStartCharacter = 0;
		PendingStartKey = FKey();
	}
	const UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	if (MainChatWidget == nullptr || Input == nullptr || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	// #8569: a key the player bound to a start action, else the key that types "/" or "@" on the player's layout
	// while its action keeps the layout key. Neither: the key is the game's. A binding comes first, so a start action
	// rebound to the other character's layout key (slash on Shift+2) is not masked by that layout key.
	TCHAR Character = 0;
	const TCHAR* Bound = Algo::FindByPredicate(AcChatStartKeys::Characters, [Input, &Event](const TCHAR Candidate)
	{
		return Input->MatchesCommittedAction(AcChatStartKeys::ActionOf(Candidate), Event);
	});
	const bool bLayoutKey = Bound == nullptr;
	if (Bound != nullptr)
	{
		Character = *Bound;
	}
	else
	{
		Character = AcChatStartKeys::FindTypedCharacter(Event);
		if (Character == 0 ||
			!Input->HasCommittedKey(AcChatStartKeys::ActionOf(Character), AcChatStartKeys::LayoutKeyOf(Character)))
		{
			return false;
		}
	}
	// Why a start key stays the game's (Verbose: the key was one, so the line is rare).
	const auto Decline = [&Event](const TCHAR* Reason)
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Chat start key %s not taken: %s"), *Event.GetKey().ToString(), Reason);
		return false;
	};
	if (const TCHAR* Reason = FindStartKeyDeclineReason(*Input))
	{
		return Decline(Reason);
	}
	if (bLayoutKey)
	{
		// A key the player bound to an action, modifiers and all, is that action's.
		FAcInputChord Chord;
		if (!AcInputActionCatalog::TryBuildCaptureChord(Event, Chord) || Input->HasExactCommittedChord(Chord))
		{
			return Decline(TEXT("bound exactly to an action"));
		}
		return OpenEntryForStart(0) || Decline(TEXT("the entry is hidden, cannot take the keyboard or no tab shows chat"));
	}
	if (!MainChatWidget->CanOpenEntryForStartKey())
	{
		return Decline(TEXT("the entry is hidden or cannot take the keyboard"));
	}
	// A bound key may type a character of its own: the entry opens at its release, so that one reaches the world.
	PendingStartKey = Event.GetKey();
	PendingStartCharacter = Character;
	return true;
}

const TCHAR* UAcChatDomain::FindStartKeyDeclineReason(const UAcBridgeInput& Input) const
{
	const UWorld* World = GetWidgetWorld();
	const UGameViewportClient* Viewport = World != nullptr ? World->GetGameViewport() : nullptr;
	if (Viewport == nullptr)
	{
		return TEXT("no viewport");
	}
	if (Input.IsKeyboardOwnedElsewhere())
	{
		return TEXT("a modal, the review panel, the legacy view, the ejected editor camera or another application has the keyboard");
	}
	if (Viewport->ViewportConsole != nullptr && Viewport->ViewportConsole->ConsoleActive())
	{
		return TEXT("the console is open");
	}
	// Only a key pressed over the world: a text field, or any other widget, with the keyboard keeps it.
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	const TSharedPtr<SViewport> GameViewport = Viewport->GetGameViewportWidget();
	if (!Focused.IsValid() || Focused != GameViewport)
	{
		return TEXT("the game viewport does not have the keyboard");
	}
	return nullptr;
}

void UAcChatDomain::HandleStartKeyUp(const FKeyEvent& Event)
{
	if (PendingStartCharacter == 0 || PendingStartKey != Event.GetKey())
	{
		return;
	}
	const TCHAR Character = PendingStartCharacter;
	PendingStartCharacter = 0;
	PendingStartKey = FKey();
	// The keyboard may have gone elsewhere (a modal, another widget, the console) while the key was held: it keeps it.
	const UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	if (MainChatWidget == nullptr || Input == nullptr || !FSlateApplication::IsInitialized())
	{
		return;
	}
	if (const TCHAR* Reason = FindStartKeyDeclineReason(*Input))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Chat start key %s released, not opened: %s"), *Event.GetKey().ToString(), Reason);
		return;
	}
	if (!OpenEntryForStart(Character))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Chat start key %s released: the entry cannot open"), *Event.GetKey().ToString());
	}
}

bool UAcChatDomain::OpenEntryForStart(TCHAR Character)
{
	// A Chat window on a tab that shows no chat (Combat) has no entry: its first tab that shows chat comes
	// forward, as for a tell.
	const FAcLayoutChatTab* Shown = FindTab(GetSelectedTabId());
	if (!MainChatWidget->RetailWindow && (Shown == nullptr || !AcChatTabs::SelectsAnyChat(Shown->Filters)))
	{
		const TArray<FString> Attached = GetAttachedTabIds();
		const FString* ChatTab = Attached.FindByPredicate([this](const FString& Id)
		{
			return AcChatTabs::SelectsAnyChat(FindTab(Id)->Filters);
		});
		if (ChatTab == nullptr)
		{
			return false;
		}
		SelectTab(*ChatTab);
	}
	return MainChatWidget->OpenEntryForStartKey(Character);
}

UAcChatWidget* UAcChatDomain::FindLogSelectionWindow() const
{
	if (MainChatWidget && MainChatWidget->HasLogSelection())
	{
		return MainChatWidget;
	}
	for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Window : DetachedWindows)
	{
		if (Window.Value && Window.Value->HasLogSelection())
		{
			return Window.Value;
		}
	}
	return nullptr;
}

void UAcChatDomain::ClearOtherLogSelections(const UAcChatWidget& Keep)
{
	if (MainChatWidget && MainChatWidget != &Keep)
	{
		MainChatWidget->ClearLogSelection();
	}
	for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Window : DetachedWindows)
	{
		if (Window.Value && Window.Value != &Keep)
		{
			Window.Value->ClearLogSelection();
		}
	}
}

bool UAcChatDomain::HandleCopyKeyDown(const FKeyEvent& Event)
{
	const FModifierKeysState& Modifiers = Event.GetModifierKeys();
	if (Event.GetKey() != EKeys::C || !Modifiers.IsControlDown() || Modifiers.IsAltDown() || Modifiers.IsShiftDown() ||
		Subsystem == nullptr || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	UAcChatWidget* Window = FindLogSelectionWindow();
	if (!Window)
	{
		return false;
	}
	const auto Decline = [](const TCHAR* Reason)
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Chat selection copy key not taken: %s"), Reason);
		return false;
	};
	const UAcBridgeInput* Input = Subsystem->GetInputSource();
	if (Input && Input->IsKeyboardOwnedElsewhere())
	{
		return Decline(TEXT("a modal, the review panel, the legacy view or another application has the keyboard"));
	}
	const UWorld* World = GetWidgetWorld();
	const UGameViewportClient* Viewport = World != nullptr ? World->GetGameViewport() : nullptr;
	if (Viewport && Viewport->ViewportConsole && Viewport->ViewportConsole->ConsoleActive())
	{
		return Decline(TEXT("the console is open"));
	}
	// A text field with selected text copies its own (the entry, a rename, Settings' fields).
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (Focused.IsValid())
	{
		const FName Type = Focused->GetType();
		if ((Type == TEXT("SEditableText") && StaticCastSharedPtr<SEditableText>(Focused)->AnyTextSelected()) ||
			(Type == TEXT("SMultiLineEditableText") && StaticCastSharedPtr<SMultiLineEditableText>(Focused)->AnyTextSelected()))
		{
			return Decline(TEXT("a text field with selected text has the keyboard"));
		}
	}
	FAcInputChord Chord;
	if (Input && AcInputActionCatalog::TryBuildCaptureChord(Event, Chord) && Input->HasExactCommittedChord(Chord))
	{
		return Decline(TEXT("bound exactly to an action"));
	}
	return Window->CopyLogSelection();
}

bool UAcChatDomain::BeginTellRecipient(const FString& Recipient, bool bFromRetailLog)
{
	EnsureChat();
	if (MainChatWidget == nullptr)
	{
		return false;
	}
	if (!MainChatWidget->RetailWindow)
	{
		const FString Target = FindTellTab();
		if (Target.IsEmpty())
		{
			// Every tab on the strip shows combat only: there is no chat view, so no entry to fill.
			return false;
		}
		SelectTab(Target);
	}
	return MainChatWidget->BeginTellRecipient(Recipient, bFromRetailLog);
}

bool UAcChatDomain::OpenEntryForGamepad()
{
	EnsureChat();
	if (!MainChatWidget)
	{
		return false;
	}
	if (!MainChatWidget->CanOpenEntryForStartKey() && !MainChatWidget->RetailWindow)
	{
		// The tab on view shows no chat, and has no entry.
		const FString Target = FindTellTab();
		if (Target.IsEmpty())
		{
			return false;
		}
		SelectTab(Target);
	}
	return MainChatWidget->OpenEntryForStartKey();
}

bool UAcChatDomain::BeginTellSpeaker(const FString& Name, uint32 Iid)
{
	constexpr uint32 FirstPlayerId = 0x50000001u;
	constexpr uint32 LastPlayerId = 0x6FFFFFFFu;
	if (Iid != 0 && (Iid < FirstPlayerId || Iid > LastPlayerId) && IsSpeakerNearby(Iid) && UiModel != nullptr &&
		UiModel->GetSelection().SelectedIid != Iid)
	{
		SelectSpeaker(Iid);
	}
	return BeginTellRecipient(Name);
}

FString UAcChatDomain::FindTellTab() const
{
	// The tab the tell shows in: the first attached one that shows tells, else one that shows chat.
	const TArray<FString> Attached = GetAttachedTabIds();
	const FString* Target = Attached.FindByPredicate([this](const FString& Id)
	{
		return AcChatTabs::Selects(FindTab(Id)->Filters, EAcChatKind::Tell);
	});
	if (Target == nullptr)
	{
		Target = Attached.FindByPredicate([this](const FString& Id)
		{
			return AcChatTabs::SelectsAnyChat(FindTab(Id)->Filters);
		});
	}
	return Target != nullptr ? *Target : FString();
}

bool UAcChatDomain::IsSpeakerNearby(uint32 Iid) const
{
	if (Iid == 0)
	{
		return false;
	}
	if (NearbyForTesting)
	{
		return NearbyForTesting(Iid);
	}
	const UAcObjectMirror* Mirror = Subsystem != nullptr ? Subsystem->GetDomain<UAcObjectMirror>() : nullptr;
	return Mirror != nullptr && Mirror->FindMirroredActor(Iid) != nullptr;
}

bool UAcChatDomain::SelectSpeaker(uint32 Iid)
{
	// UAcUiModel::Select(0) deselects: a line with no speaker id never reaches it.
	if (UiModel == nullptr || !IsSpeakerNearby(Iid))
	{
		return false;
	}
	UiModel->Select(static_cast<int64>(Iid));
	return true;
}

bool UAcChatDomain::ClickLink(const FAcChatLink& Link)
{
	if (LinkClickForTests)
	{
		return LinkClickForTests(Link);
	}
	if (Link.Kind == EAcChatLinkKind::Coordinate)
	{
		const bool bPluginTook = CoordinateClickForTests ? CoordinateClickForTests(Link.NorthSouth, Link.EastWest)
			: Subsystem && Subsystem->RequestChatCoordinateClick(Link.NorthSouth, Link.EastWest);
		if (bPluginTook)
		{
			return true;
		}
		const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		UMattekarMapSubsystem* Map = TestMap ? TestMap.Get()
			: GameInstance ? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
		return Map && Map->ShowPlace(Link.EastWest, Link.NorthSouth);
	}
	return Subsystem && Subsystem->RequestChatLinkClick(Link.Id, Link.Text);
}

void UAcChatDomain::SetCoordinateClickForTests(TFunction<bool(double, double)> Handler, UMattekarMapSubsystem* Map)
{
	CoordinateClickForTests = MoveTemp(Handler);
	TestMap = Map;
}

//~ Windows

void UAcChatDomain::EnsureWindows()
{
	EnsureChat();
	for (const FString& TabId : DetachedTabIds)
	{
		EnsureTabWindow(TabId);
	}
}

UAcChatWidget* UAcChatDomain::CreateChatWindow(FName PanelId, bool bPrimary, const FString& TabId)
{
	UWorld* World = GetWidgetWorld();
	if (World == nullptr || (TestWorld == nullptr && (GEngine == nullptr || GEngine->GameViewport == nullptr)))
	{
		return nullptr;
	}
	UAcChatWidget* Window = CreateWidget<UAcChatWidget>(World, ResolveChatClass());
	if (Window == nullptr)
	{
		return nullptr;
	}
	Window->ConfigureChatWindow(this, PanelId, bPrimary ? EAcChatWindowRole::Primary : EAcChatWindowRole::Detached, TabId);
	if (TestWindowManager != nullptr)
	{
		TestWindowManager->Present(Window);
	}
	else
	{
		UAcUiWindowManager::PresentIn(Subsystem, Window);
	}
	return Window;
}

void UAcChatDomain::EnsureChat()
{
	if (MainChatWidget == nullptr)
	{
		MainChatWidget = CreateChatWindow(TEXT("Chat"), true, FString());
	}
}

void UAcChatDomain::EnsureTabWindow(const FString& TabId)
{
	if (DetachedWindows.Contains(TabId) || !DetachedTabIds.Contains(TabId))
	{
		return;
	}
	// Placed by Present from the tab's saved entry; a drop or a pop out places it once laid out.
	if (UAcChatWidget* Window = CreateChatWindow(TabPanelId(TabId), false, TabId))
	{
		DetachedWindows.Add(TabId, Window);
		FVector2D Placement = FVector2D::ZeroVector;
		if (PendingPlacements.RemoveAndCopyValue(TabId, Placement))
		{
			Window->SetInitialWindowScreenPosition(Placement);
		}
	}
}

void UAcChatDomain::CloseTabWindow(const FString& TabId)
{
	TObjectPtr<UAcChatWidget> Window = nullptr;
	if (DetachedWindows.RemoveAndCopyValue(TabId, Window) && Window != nullptr)
	{
		Window->RemoveFromParent();
	}
}

TSubclassOf<UAcChatWidget> UAcChatDomain::ResolveChatClass()
{
	if (!bChatClassResolved)
	{
		bChatClassResolved = true;
		ResolvedChatClass = UAcChatWidget::StaticClass();
		if (!ChatWidgetClass.IsNull())
		{
			if (UClass* Loaded = ChatWidgetClass.LoadSynchronous();
				Loaded != nullptr && Loaded->IsChildOf(UAcChatWidget::StaticClass()))
			{
				ResolvedChatClass = Loaded;
			}
		}
	}
	return ResolvedChatClass;
}

void UAcChatDomain::TeardownChat()
{
	RetailFontPreferences.PollOptions(nullptr);
	ClaimedChatActionKeys.Reset();
	CancelTabDrag();
	CloseSettingsWindow();
	TArray<FString> Open;
	DetachedWindows.GetKeys(Open);
	for (const FString& TabId : Open)
	{
		CloseTabWindow(TabId);
	}
	if (MainChatWidget != nullptr)
	{
		MainChatWidget->RemoveFromParent();
		MainChatWidget = nullptr;
	}
}

#undef LOCTEXT_NAMESPACE
