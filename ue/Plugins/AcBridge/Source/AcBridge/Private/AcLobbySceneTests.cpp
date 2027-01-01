#include "AcLobbyScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterFigureTurn.h"
#include "AcCharacterLooks.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterSceneSpots.h"
#include "AcLastPlayedLook.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeStatus.h"
#include "AcLobbyStage.h"
#include "AcNativeSessionTypes.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcShellGamepad.h"
#include "AcShellGamepadTestLayer.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiSlateTestHost.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Internationalization/Internationalization.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Layout/ArrangedChildren.h"
#include "Widgets/Text/STextBlock.h"

// #9476: the server list over the last character's place (ac.CharacterScreens 1), with no scene drawn.

/** A lobby over a store of its own, with no password read or kept, and its screen. */
struct FAcLobbySceneTestAccess
{
	FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		TEXT("LobbyScene-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	UAcLobbyScreen* Screen = nullptr;

	explicit FAcLobbySceneTestAccess(const FHudLayoutTestViewport& Viewport)
	{
		Lobby->InitializeForTests(Folder);
		Lobby->Phase = EAcLobbyPhase::Idle;
		Screen = CreateWidget<UAcLobbyScreen>(Viewport.World, UAcLobbyScreen::StaticClass());
		Screen->NativeOnInitialized();
	}
	~FAcLobbySceneTestAccess()
	{
		Screen->SetLobbyDomain(nullptr);
		Screen->RemoveFromParent();
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
	}

	void AddServers(int32 Count, const FString& Description = FString())
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcLobbyServer& Server = Lobby->State.Servers.AddDefaulted_GetRef();
			Server.Id = AcLobbyStore::NewId();
			Server.Name = FString::Printf(TEXT("Holtburg %02d"), Index);
			Server.Host = TEXT("example.invalid");
			Server.Port = 9000 + Index;
			Server.Description = Description;
			Server.WebsiteUrl = Description.IsEmpty() ? FString() : TEXT("https://example.invalid");
		}
		Lobby->Broadcast();
	}
	/** My Servers > New Server, filled in and added; a null port leaves the box as the form shows it. */
	void AddServerByHand(const TCHAR* Name, const TCHAR* Port)
	{
		Screen->LoadServerForm(FString());
		Screen->SetFieldTextForTooling(TEXT("LobbyServerName"), Name);
		Screen->SetFieldTextForTooling(TEXT("LobbyServerHost"), TEXT("example.invalid"));
		if (Port)
		{
			Screen->SetFieldTextForTooling(TEXT("LobbyServerPort"), Port);
		}
		Screen->HandleSaveServer();
	}
	void ChooseLastServer() { Lobby->State.LastServerId = Lobby->State.Servers.Last().Id; Screen->PlayServerId = Lobby->State.LastServerId; Lobby->Broadcast(); }
	void AddAccount(bool bPassword, const TCHAR* UserName = TEXT("ander"))
	{
		FAcLobbyAccount& Account = Lobby->State.Accounts.AddDefaulted_GetRef();
		Account.Id = AcLobbyStore::NewId();
		Account.UserName = UserName;
		if (bPassword)
		{
			SavePassword();
		}
		Lobby->Broadcast();
	}
	void SavePassword() { Lobby->AccountsWithPassword.Add(Lobby->State.Accounts.Last().Id); Lobby->Broadcast(); }
	void SetPhase(EAcLobbyPhase Phase) { Lobby->Phase = Phase; Lobby->Broadcast(); }
	void SetLogin(const FAcLobbyServer& Server) { Lobby->LoginServerHost = Server.Host; Lobby->LoginServerPort = Server.Port; }
	void Say(const TCHAR* Text, EAcUiTone Tone) { Lobby->SetStatus(FText::FromString(Text), Tone); Screen->RefreshStatus(); }
	void SayMessage(const FAcLobbyStatusMessage& Message, EAcUiTone Tone) { Lobby->SetStatus(Message, Tone); Screen->RefreshStatus(); }
	void ClickStatusAction() { Screen->HandleStatusAction(); }
	void ClickToggleServerSaid() { Screen->HandleToggleServerSaid(); }
	bool IsStatusPanelStyle() const { return Screen->bStageStatusPanelStyle; }
	bool IsServerSaidExpanded() const { return Screen->bServerSaidExpanded; }
	UWidget* GetPlayButton() const { return Screen->PlayButton; }
	UWidget* GetStatusActionButton() const { return Screen->StatusActionButton; }
	UWidget* GetServerSaidToggleButton() const { return Screen->ServerSaidToggleButton; }
	UWidget* GetServerDataFolder() const { return Screen->ServerDataFolder; }

	bool HasStage() const { return Screen->Stage != nullptr; }
	EAcLobbyPlayStep GetStep() const { return Screen->GetPlayStep(); }
	void FinishStep(EAcLobbyPlayStep Before) { Screen->FinishPlayStep(Before); }
	void Play() { Screen->HandlePlay(); }
	bool IsPlayEnabled() const { return Screen->PlayButton->GetIsEnabled(); }
	FString GetPlayLabel() const { return Screen->PlayButton->GetLabel().ToString(); }
	FString GetText(const TCHAR* Name) const { return CastChecked<UTextBlock>(Screen->WidgetTree->FindWidget(Name))->GetText().ToString(); }
	bool IsShown(const TCHAR* Name) const
	{
		const UWidget* Widget = Screen->WidgetTree->FindWidget(Name);
		for (const UWidget* At = Widget; At; At = At->GetParent())
		{
			if (At->GetVisibility() == ESlateVisibility::Collapsed || At->GetVisibility() == ESlateVisibility::Hidden)
			{
				return false;
			}
		}
		return Widget != nullptr;
	}
	void Tick(float Seconds, const FVector2D& View = FVector2D(1920.0, 1080.0)) { Screen->TickScene(View, Seconds); }
	float GetServerLight() const { return Screen->PlayEndpoint->GetRenderOpacity(); }
	float GetStatusLight() const { return Screen->Stage ? Screen->Stage->GetStatusOpacity() : 0.0f; }
	UWidget* GetTabStrip() const { return Screen->Tabs; }
	void SetLook(EAcLobbyStageLook Look) { Screen->Stage->SetLook(Look); }
	bool MayTurnFigureFrom(const FVector2D& Position) const { return Screen->MayTurnFigureFrom(Position); }
	FAcCharacterFigureTurn& GetFigureTurn() const { return Screen->FigureTurn; }
	float GetFigureFraction() const { return Screen->Stage ? Screen->Stage->GetFigureFraction() : 0.0f; }
	float GetHeadCover() const { return Screen->Stage ? Screen->Stage->GetHeadCover() : 0.0f; }
	float GetFootCover() const { return Screen->Stage ? Screen->Stage->GetFootCover() : 0.0f; }
	bool IsLeaving() const { return Screen->bLeavingOverScene; }
	bool HasDomain() const { return Screen->Domain != nullptr; }

	void TickPad() { Screen->TickPad(1.0f / 60.0f); }
	UWidget* GetTab(EAcLobbyPage Page) const { return Screen->Tabs->GetTabButton(static_cast<int32>(Page)); }
	UWidget* GetServerRow(int32 Index) const { return Screen->PlayRows[Index]; }
	UWidget* GetPageRow() const { return Screen->GetPage() == EAcLobbyPage::Servers ? Screen->ServersRows[0] : Screen->AccountsRows[0]; }
	UWidget* GetAccountBox() const { return Screen->PlayAccount; }
	UWidget* GetBrowseRefresh() const { return Screen->BrowseRefreshButton; }
	void SetDirectoryLoading(bool bLoading) { Lobby->bDirectoryLoading = bLoading; Lobby->Broadcast(); }
	void SearchForNothing()
	{
		Lobby->Directory.AddDefaulted_GetRef().Name = TEXT("Holtburg");
		Screen->BrowseSearch->SetText(FText::FromString(TEXT("zz")));
		SetDirectoryLoading(false);
	}

	static FSlateRect RectOf(const UWidget* Widget)
	{
		const TSharedPtr<SWidget> Slate = Widget ? Widget->GetCachedWidget() : nullptr;
		return Slate ? FSlateRect(Slate->GetPaintSpaceGeometry().GetLayoutBoundingRect()) : FSlateRect();
	}
	FSlateRect RectOf(const TCHAR* Name) const { return RectOf(Screen->WidgetTree->FindWidget(Name)); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbySceneSwitchTest, "Mattekar.UI.Lobby.Scene.SwitchedOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbySceneSwitchTest::RunTest(const FString&)
{
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	ON_SCOPE_EXIT { Switch.Restore(); };
	FHudLayoutTestViewport Viewport;
	FAcLobbySceneTestAccess Off(Viewport);
	Off.Screen->SetLobbyDomain(Off.Lobby);
	TestFalse(TEXT("off: no stage"), Off.HasStage());
	const UWidgetTree& Tree = *Off.Screen->WidgetTree;
	const UWidget* Frame = Tree.FindWidget(TEXT("LobbyFrame"));
	TArray<UWidget*> InFrame;
	Tree.GetChildWidgets(const_cast<UWidget*>(Frame), InFrame);
	for (const TCHAR* Name : {TEXT("LobbyTabs"), TEXT("LobbyPages"), TEXT("LobbyPlay"), TEXT("LobbyPlayAccount"), TEXT("LobbyPlayDecal"),
		TEXT("LobbyStatus"), TEXT("LobbySettings"), TEXT("LobbyQuit"), TEXT("LobbyEmblemPlate"), TEXT("LobbyPrepareDatFolder")})
	{
		TestTrue(FString::Printf(TEXT("off: %s stays in the frame"), Name), InFrame.Contains(Tree.FindWidget(Name)));
	}
	Tree.ForEachWidget([this](UWidget* Widget)
	{
		TestFalse(FString::Printf(TEXT("off: nothing of the stage is built (%s)"), *Widget->GetName()),
			Widget->GetName().StartsWith(TEXT("LobbyStage")) || Widget->GetName().StartsWith(TEXT("LobbyProject")) || Widget->GetName() == TEXT("LobbyDarkStage"));
	});
	TestEqual(TEXT("off: no servers, today's words"), Off.GetText(TEXT("LobbyPlayName")), FString(TEXT("No server chosen")));
	TestFalse(TEXT("off: Play waits for a server"), Off.IsPlayEnabled());
	Off.Play();
	TestEqual(TEXT("off: and leads nowhere"), Off.Screen->GetPage(), EAcLobbyPage::Play);
	Off.AddServers(1);
	TestTrue(TEXT("off: the address under the name"), Off.GetText(TEXT("LobbyPlayEndpoint")).Contains(TEXT("example.invalid:9000")));
	Off.AddAccount(true);
	Off.SetPhase(EAcLobbyPhase::ClientEnding);
	FText Reason;
	Off.Lobby->CanPlay(Off.Screen->GetPlayServerId(), Off.Screen->GetPlayAccountId(), Reason);
	TestEqual(TEXT("off: today's reason"), Reason.ToString(), FString(TEXT("A login is already under way.")));
	TestFalse(TEXT("off: it goes at once"), Off.Screen->LeaveOverScene());
	TestTrue(TEXT("off: with nothing let go of"), Off.HasDomain());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbySceneFirstLaunchTest, "Mattekar.UI.Lobby.Scene.FirstLaunch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbySceneFirstLaunchTest::RunTest(const FString&)
{
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ON_SCOPE_EXIT { Switch.Restore(); };
	FHudLayoutTestViewport Viewport;
	FAcLobbySceneTestAccess On(Viewport);
	On.Screen->SetLobbyDomain(On.Lobby);
	On.Tick(0.1f);
	TestEqual(TEXT("no server: a welcome"), On.GetText(TEXT("LobbyPlayName")), FString(TEXT("Welcome to Dereth")));
	TestTrue(TEXT("the button finds one"), On.IsPlayEnabled() && On.GetPlayLabel() == TEXT("Browse Servers"));
	TestFalse(TEXT("no empty list beside it"), On.IsShown(TEXT("LobbyStageList")));
	TestFalse(TEXT("nor an account box with nothing in it"), On.IsShown(TEXT("LobbyPlayAccount")));
	On.Play();
	TestEqual(TEXT("to the community's list"), On.Screen->GetPage(), EAcLobbyPage::Browse);

	On.AddServers(1);
	On.FinishStep(EAcLobbyPlayStep::FindServer);
	On.Tick(0.1f);
	TestEqual(TEXT("with one, back to Play"), On.Screen->GetPage(), EAcLobbyPage::Play);
	TestEqual(TEXT("which names it"), On.GetText(TEXT("LobbyPlayName")), FString(TEXT("Holtburg 00")));
	TestFalse(TEXT("its address is on My Servers only"), On.GetText(TEXT("LobbyPlayEndpoint")).Contains(TEXT("example")));
	TestTrue(TEXT("the list is there"), On.IsShown(TEXT("LobbyStageList")));
	TestEqual(TEXT("next, an account"), On.GetPlayLabel(), FString(TEXT("Add Account")));
	On.Play();
	TestEqual(TEXT("where one is added"), On.Screen->GetPage(), EAcLobbyPage::Accounts);

	On.AddAccount(false);
	On.FinishStep(EAcLobbyPlayStep::AddAccount);
	TestEqual(TEXT("one with no password asks for it"), On.GetPlayLabel(), FString(TEXT("Set Password")));
	TestTrue(TEXT("the account box shows"), On.IsShown(TEXT("LobbyPlayAccount")));
	On.Play();
	TestEqual(TEXT("in its form"), On.GetText(TEXT("LobbyAccountFormTitle")), FString(TEXT("Edit Account")));
	On.SavePassword();
	On.FinishStep(EAcLobbyPlayStep::SetPassword);
	TestTrue(TEXT("then it is Play"), On.Screen->GetPage() == EAcLobbyPage::Play && On.GetPlayLabel() == TEXT("Play"));

	const FAcLobbyServer Server = On.Lobby->GetState().Servers[0];
	TestTrue(TEXT("no login yet: no name for select"), On.Lobby->GetSessionServerName().IsEmpty());
	On.SetLogin(Server);
	TestEqual(TEXT("select names the server as the list does"), On.Lobby->GetSessionServerName(), Server.Name);

	On.SetPhase(EAcLobbyPhase::ClientEnding);
	TestFalse(TEXT("while the last session closes Play waits"), On.IsPlayEnabled());
	TestTrue(TEXT("and says for what"), On.GetText(TEXT("LobbyPlayReason")).StartsWith(TEXT("Logging out of the last session.")));
	On.Tick(0.1f);
	TestFalse(TEXT("but not for a moment's close"), On.IsShown(TEXT("LobbyPlayReason")));
	On.Tick(0.6f);
	TestTrue(TEXT("a longer one is told"), On.IsShown(TEXT("LobbyPlayReason")));
	On.SetPhase(EAcLobbyPhase::Idle);

	const auto Settle = [&On](float Seconds)
	{
		for (float Spent = 0.0f; Spent < Seconds; Spent += 0.1f)
		{
			On.Tick(0.1f);
		}
	};
	Settle(1.0f);
	On.Say(TEXT("Logged out."), EAcUiTone::Muted);
	Settle(1.0f);
	TestTrue(TEXT("quiet news shows in the server line's place"), On.GetStatusLight() > 0.99f && On.GetServerLight() < 0.01f);
	Settle(6.0f);
	TestTrue(TEXT("and gives way to it"), On.GetStatusLight() < 0.01f && On.GetServerLight() > 0.99f);
	On.Say(TEXT("The server didn't answer."), EAcUiTone::Negative);
	Settle(20.0f);
	TestTrue(TEXT("an error stays"), On.GetStatusLight() > 0.99f);

	TestTrue(TEXT("over the scene it leaves by itself"), On.Screen->LeaveOverScene() && On.IsLeaving());
	TestTrue(TEXT("with its hands off everything"), !On.HasDomain() &&
		On.Screen->GetVisibility() == ESlateVisibility::HitTestInvisible);
	On.Play();
	Settle(1.0f);
	return true;
}

// #10456: a new server's form starts with the usual port as real text, so a name and an address are enough.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyNewServerPortTest, "Mattekar.UI.Lobby.NewServerPort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyNewServerPortTest::RunTest(const FString&)
{
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	FAcLobbySceneTestAccess On(Viewport);
	On.Screen->SetLobbyDomain(On.Lobby);
	const TArray<FAcLobbyServer>& Servers = On.Lobby->GetState().Servers;
	On.AddServerByHand(TEXT("Untouched"), nullptr);
	TestTrue(TEXT("a name and an address add a server on 9000"), Servers.Num() == 1 && Servers[0].Port == 9000);
	On.AddServerByHand(TEXT("Other"), TEXT("9050"));
	TestTrue(TEXT("a typed port is kept"), Servers.Num() == 2 && Servers[1].Port == 9050);
	for (const TCHAR* Bad : {TEXT(""), TEXT("0"), TEXT("70000")})
	{
		On.AddServerByHand(TEXT("Bad"), Bad);
		TestEqual(FString::Printf(TEXT("'%s' is refused"), Bad), Servers.Num(), 2);
	}
	// A culture that writes its own digits: the untouched box still holds a port the form can read.
	FInternationalization& Internationalization = FInternationalization::Get();
	FInternationalization::FCultureStateSnapshot Culture;
	Internationalization.BackupCultureState(Culture);
	const bool bOwnDigits = Internationalization.SetCurrentLocale(TEXT("fa-IR"))
		&& FText::AsNumber(9).ToString() != TEXT("9");
	On.AddServerByHand(TEXT("Own digits"), nullptr);
	Internationalization.RestoreCultureState(Culture);
	TestTrue(TEXT("the culture under test writes its own digits"), bOwnDigits);
	TestTrue(TEXT("the usual port is added there too"), Servers.Num() == 3 && Servers[2].Port == 9000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbySceneFitTest, "Mattekar.UI.Lobby.Scene.Fit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbySceneFitTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted checks are skipped"));
		return true;
	}
	using namespace AcPreWorldScreenTests;
	ExpectNoPlayerFocus(*this);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorTextScale);
		Switch.Restore();
	};
	struct FCase
	{
		const TCHAR* Name;
		FIntPoint Pixels;
		float Scale;
		float TextScale;
		bool bLikeSelect;
	};
	const FCase Cases[] = {
		{TEXT("1920x1080"), FIntPoint(1920, 1080), 1.0f, 1.0f, true},
		{TEXT("3840x2160 scale 2"), FIntPoint(3840, 2160), 2.0f, 1.0f, true},
		{TEXT("3440x1440"), FIntPoint(3440, 1440), 1.333f, 1.0f, true},
		{TEXT("1280x720"), FIntPoint(1280, 720), 1.0f, 1.0f, false},
		{TEXT("1080p at UI Scale 1.5"), FIntPoint(1920, 1080), 1.5f, 1.0f, false},
		{TEXT("1080p at Text Scale 1.5"), FIntPoint(1920, 1080), 1.0f, 1.5f, true},
		{TEXT("1280x720, UI Scale 1.25, Text Scale 1.5"), FIntPoint(1280, 720), 1.25f, 1.5f, false},
	};
	for (const FCase& Case : Cases)
	{
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		FHudLayoutTestViewport Viewport;
		FAcLobbySceneTestAccess On(Viewport);
		On.Screen->AddToViewport(0);
		On.Screen->SetLobbyDomain(On.Lobby);
		FFramePainter Painter(Case.Pixels);
		Painter.Scale = Case.Scale;
		TArray<FColor> Pixels;
		const auto Paint = [&]()
		{
			for (int32 Frame = 0; Frame < 4; ++Frame)
			{
				Pixels.Reset();
				Painter.Paint(Viewport, Pixels);
			}
		};
		const FSlateRect View(-0.5f, -0.5f, Case.Pixels.X + 0.5f, Case.Pixels.Y + 0.5f);
		using FPart = TPair<const TCHAR*, FSlateRect>;
		const auto Check = [&](const TCHAR* When, const TArray<FPart>& Parts)
		{
			for (int32 Index = 0; Index < Parts.Num(); ++Index)
			{
				const FPart& Part = Parts[Index];
				TestTrue(FString::Printf(TEXT("%s, %s: %s is within the view (%s)"), Case.Name, When, Part.Key, *Part.Value.ToString()),
					Part.Value.GetSize().X > 1.0f && FSlateRect::IsRectangleContained(View, Part.Value));
				for (int32 Other = Index + 1; Other < Parts.Num(); ++Other)
				{
					TestFalse(FString::Printf(TEXT("%s, %s: %s (%s) is clear of %s (%s)"), Case.Name, When, Part.Key,
						*Part.Value.ToString(), Parts[Other].Key, *Parts[Other].Value.ToString()),
						FSlateRect::DoRectanglesIntersect(Part.Value.InsetBy(FMargin(0.5f)), Parts[Other].Value.InsetBy(FMargin(0.5f))));
				}
			}
		};
		Paint();
		TArray<FPart> First{{TEXT("the tabs"), On.RectOf(TEXT("LobbyTabs"))}, {TEXT("the welcome"), On.RectOf(TEXT("LobbyStageCentre"))},
			{TEXT("the quiet actions"), On.RectOf(TEXT("LobbyStageUtilities"))},
			{TEXT("Mattekar's links"), On.RectOf(TEXT("LobbyProjectLinks"))}};
		if (Case.Pixels.X / Case.Scale > 1100.0f)
		{
			First.Emplace(TEXT("the title"), On.RectOf(TEXT("LobbyStageTitle")));
		}
		Check(TEXT("a first launch"), First);

		On.AddServers(1);
		On.AddAccount(true);
		Paint();
		const float ShortList = On.RectOf(TEXT("LobbyStageList")).GetSize().Y;
		TestTrue(FString::Printf(TEXT("%s: one server's panel is no taller than it needs"), Case.Name),
			ShortList > 1.0f && ShortList < Case.Pixels.Y * 0.4f);
		On.AddServers(40, FString::ChrN(12, TEXT('x')) + TEXT(" A server with a good deal to say for itself, and then some more of it."));
		On.ChooseLastServer();
		Paint();
		const FSlateRect Tabs = On.RectOf(TEXT("LobbyTabs"));
		const FSlateRect Play = On.RectOf(TEXT("LobbyPlay"));
		const FSlateRect List = On.RectOf(TEXT("LobbyStageList"));
		Check(TEXT("many servers"), {{TEXT("the tabs"), Tabs}, {TEXT("the list"), List},
			{TEXT("the centre"), On.RectOf(TEXT("LobbyStageCentre"))}, {TEXT("the quiet actions"), On.RectOf(TEXT("LobbyStageUtilities"))},
			{TEXT("Mattekar's links"), On.RectOf(TEXT("LobbyProjectLinks"))}});
		TestTrue(FString::Printf(TEXT("%s: the links stay in the list's panel"), Case.Name),
			FSlateRect::IsRectangleContained(List, On.RectOf(TEXT("LobbyPlayLinks"))));
		if (Case.Pixels.X / Case.Scale > 1100.0f)
		{
			TestEqual(FString::Printf(TEXT("%s: the tabs stand over Play"), Case.Name), Tabs.GetCenter().X, Play.GetCenter().X, 1.5f);
		}

		for (const EAcLobbyPage Page : {EAcLobbyPage::Browse, EAcLobbyPage::Servers, EAcLobbyPage::Accounts})
		{
			On.Screen->ShowPage(Page);
			Paint();
			Check(TEXT("another page"), {{TEXT("the tabs"), On.RectOf(TEXT("LobbyTabs"))}, {TEXT("the page"), On.RectOf(TEXT("LobbyStagePages"))},
				{TEXT("the quiet actions"), On.RectOf(TEXT("LobbyStageUtilities"))},
				{TEXT("Mattekar's links"), On.RectOf(TEXT("LobbyProjectLinks"))}});
			TestEqual(FString::Printf(TEXT("%s: no tab moves with the page"), Case.Name), On.RectOf(TEXT("LobbyTabs")).Left, Tabs.Left, 0.5f);
		}
		// A smaller view, larger words, and back, as a player tries the sizes: everything returns to its place.
		On.Screen->ShowPage(EAcLobbyPage::Play);
		Painter.Scale = Case.Scale * 1.5f;
		AcUiPresentation::SetTextScaleOverride(1.5f);
		Paint();
		Painter.Scale = Case.Scale;
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		Paint();
		const FSlateRect TabsAfter = On.RectOf(TEXT("LobbyTabs"));
		TestTrue(FString::Printf(TEXT("%s: the tabs are as they were after other sizes (%s, %s)"), Case.Name, *Tabs.ToString(),
			*TabsAfter.ToString()), FMath::IsNearlyEqual(Tabs.Left, TabsAfter.Left, 1.0f) &&
			FMath::IsNearlyEqual(Tabs.Right, TabsAfter.Right, 1.0f) && FMath::IsNearlyEqual(Tabs.Bottom, TabsAfter.Bottom, 1.0f));
		if (!Case.bLikeSelect)
		{
			continue;
		}
		// Going on to character select, what both have stays where it is (with the Seasons notice up and dismissed).
		FAcConsoleVariableOverride SeasonsAvailable;
		FAcConsoleVariableOverride SeasonsNotice;
		SeasonsAvailable.Apply(TEXT("ac.Seasons.Available"), TEXT("1"));
		SeasonsNotice.Apply(TEXT("ac.Seasons.Notice"), TEXT("1"));
		ON_SCOPE_EXIT
		{
			SeasonsNotice.Restore();
			SeasonsAvailable.Restore();
		};
		FHudLayoutTestViewport SelectViewport;
		UAcPreWorldScreen* Select = MakeScreen(*this, SelectViewport);
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		PublishRoster(*Domain->GetModel());
		Select->SetPreWorldDomain(Domain);
		// Include the native lobby's Server List utility button so the bottom-left row matches a real lobby transition.
		Find<UWidget>(*Select, TEXT("PreWorldServerList"))->SetVisibility(ESlateVisibility::Visible);
		const auto SettleSelect = [&]()
		{
			for (int32 Frame = 0; Frame < 4; ++Frame)
			{
				Pixels.Reset();
				Painter.Paint(SelectViewport, Pixels);
				FAcPreWorldScreenTestAccess::Tick(*Select);
			}
			Pixels.Reset();
			Painter.Paint(SelectViewport, Pixels);
		};
		SettleSelect();
		const auto Same = [&](const TCHAR* What, const FSlateRect& Here, const TCHAR* There, bool bWhole)
		{
			const FSlateRect Then = FAcLobbySceneTestAccess::RectOf(Find<UWidget>(*Select, There));
			TestTrue(FString::Printf(TEXT("%s: %s stays (%s, %s)"), Case.Name, What, *Here.ToString(), *Then.ToString()),
				FMath::IsNearlyEqual(Here.Left, Then.Left, 1.0f) && FMath::IsNearlyEqual(Here.Top, Then.Top, 1.0f) &&
				FMath::IsNearlyEqual(Here.Right, Then.Right, 1.0f) && (!bWhole || FMath::IsNearlyEqual(Here.Bottom, Then.Bottom, 1.0f)));
		};
		const auto FootY = [](const FAcCharacterSceneView& View)
		{
			const double Under = FMath::Atan(View.Height / View.Distance) + FMath::DegreesToRadians(View.Pitch);
			return 0.5 + 0.5 * FMath::Tan(Under) / AcCharacterSceneFraming::FindHalfHeight(View);
		};
		const auto CheckFeet = [&](const TCHAR* When)
		{
			TestEqual(FString::Printf(TEXT("%s (%s): figure X fraction matches"), Case.Name, When),
				FAcPreWorldScreenTestAccess::SelectFigureFraction(*Select), On.GetFigureFraction(), 0.001f);
			const auto FindWhole = [](const FVector2f& Covered)
			{
				return AcCharacterSceneFraming::FindView(AcCharacterSceneFraming::FindFrame(AcCharacterSceneSpots::Find(1), 1, 1.0,
					AcCharacterSceneFraming::FindShares(AcCharacterSceneFraming::FullFigure), Covered));
			};
			const FAcCharacterSceneView LobbyView = FindWhole(FVector2f(On.GetHeadCover(), On.GetFootCover()));
			const FAcCharacterSceneView SelectView = FindWhole(FVector2f(FAcPreWorldScreenTestAccess::SelectHeadCover(*Select),
				FAcPreWorldScreenTestAccess::SelectFootCover(*Select)));
			TestEqual(FString::Printf(TEXT("%s (%s): figure feet Y matches (lobby %.3f/%.3f, select %.3f/%.3f)"),
				Case.Name, When, On.GetHeadCover(), On.GetFootCover(),
				FAcPreWorldScreenTestAccess::SelectHeadCover(*Select),
				FAcPreWorldScreenTestAccess::SelectFootCover(*Select)),
				FootY(SelectView), FootY(LobbyView), 0.006);
		};
		Same(TEXT("Play, as Enter World,"), Play, TEXT("PreWorldEnter"), true);
		Same(TEXT("the list's panel"), List, TEXT("PreWorldSelectList"), false);
		Same(TEXT("Settings"), On.RectOf(TEXT("LobbySettings")), TEXT("PreWorldSettings"), true);
		Same(TEXT("the link to the website"), On.RectOf(TEXT("LobbyProjectWebsite")), TEXT("PreWorldProjectWebsite"), true);
		Same(TEXT("the link to the Discord"), On.RectOf(TEXT("LobbyProjectDiscord")), TEXT("PreWorldProjectDiscord"), true);
		TestTrue(FString::Printf(TEXT("%s: they stand over the build stamp"), Case.Name), On.RectOf(TEXT("LobbyProjectLinks")).Bottom <=
			On.RectOf(TEXT("LobbyStageBuildStamp")).Top + 5.0f * Case.Scale);
		CheckFeet(TEXT("notice up"));
		Click(*Select, TEXT("PreWorldSeasonsNoticeDismiss"));
		SettleSelect();
		Same(TEXT("Play, as Enter World, after dismiss"), Play, TEXT("PreWorldEnter"), true);
		CheckFeet(TEXT("notice dismissed"));
		Select->RemoveFromParent();
	}
	return true;
}

// #9992: one way to turn the figure, here and at character select.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFigureTurnTest, "Mattekar.UI.Lobby.Scene.TurnsTheFigure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFigureTurnTest::RunTest(const FString&)
{
	const auto Pointer = [](float X, const FKey& Button)
	{
		return FPointerEvent(0, 0, FVector2D(X, 300.0), FVector2D(X, 300.0), TSet<FKey>(), Button, 0.0f, FModifierKeysState());
	};
	for (const float Scale : {1.0f, 2.0f})
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(1920.0, 1080.0), FSlateLayoutTransform(Scale));
		FAcCharacterFigureTurn Turn;
		TestFalse(TEXT("the right button turns nothing"), Turn.Start(Geometry, Pointer(100.0f, EKeys::RightMouseButton)));
		TestEqual(TEXT("nor does a move with no press"), Turn.Step(Geometry, Pointer(400.0f, FKey())), 0.0f);
		TestTrue(TEXT("the left begins"), Turn.Start(Geometry, Pointer(100.0f * Scale, EKeys::LeftMouseButton)));
		TestEqual(TEXT("a drag turns by layout units, whatever the scale"),
			Turn.Step(Geometry, Pointer(200.0f * Scale, FKey())), -55.0f, 0.01f);
		TestEqual(TEXT("each move from the last"), Turn.Step(Geometry, Pointer(200.0f * Scale, FKey())), 0.0f, 0.01f);
		TestFalse(TEXT("another button's release does not end it"), Turn.Finish(Pointer(0.0f, EKeys::RightMouseButton)));
		TestTrue(TEXT("its own does"), Turn.Finish(Pointer(0.0f, EKeys::LeftMouseButton)) && !Turn.IsDragging());
	}
	TestTrue(TEXT("the stick turns the way a drag does"), FAcCharacterFigureTurn::FindStickDegrees(1.0f, 0.1f) < 0.0f);
	TestFalse(TEXT("no scene, nothing to turn"), FAcCharacterFigureTurn::IsPossible(nullptr));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted checks are skipped"));
		return true;
	}

	using namespace AcPreWorldScreenTests;
	ExpectNoPlayerFocus(*this);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ON_SCOPE_EXIT { Switch.Restore(); };
	const FVector2D View(1920.0, 1080.0);
	FFramePainter Painter(FIntPoint(1920, 1080));
	TArray<FColor> Pixels;
	const auto Middle = [](const FSlateRect& Rect) { return FVector2D(Rect.GetCenter()); };

	FHudLayoutTestViewport Viewport;
	FAcLobbySceneTestAccess On(Viewport);
	On.Screen->AddToViewport(0);
	On.Screen->SetLobbyDomain(On.Lobby);
	On.AddServers(3);
	On.AddAccount(true);
	const auto Paint = [&]()
	{
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			Painter.Paint(Viewport, Pixels);
		}
	};
	Paint();
	const FVector2D OnFigure(View.X * On.GetFigureFraction(), View.Y * 0.4);
	TestTrue(TEXT("server list: from the figure"), On.MayTurnFigureFrom(OnFigure));
	TestFalse(TEXT("server list: not from the servers' panel"), On.MayTurnFigureFrom(Middle(On.RectOf(TEXT("LobbyStageList")))));
	On.GetFigureTurn().Start(FGeometry::MakeRoot(View, FSlateLayoutTransform()), Pointer(100.0f, EKeys::LeftMouseButton));
	On.Screen->ShowPage(EAcLobbyPage::Accounts);
	TestFalse(TEXT("server list: another page ends a drag under way"), On.GetFigureTurn().IsDragging());
	Paint();
	TestFalse(TEXT("server list: nor from another page's"), On.MayTurnFigureFrom(Middle(On.RectOf(TEXT("LobbyStagePages")))));
	On.Screen->ShowPage(EAcLobbyPage::Play);
	FAcLobbyStatusMessage Long;
	Long.Headline = FText::FromString(FString::ChrN(8, TEXT('x')) + TEXT(" the server turned the login away and had a good deal to say about it."));
	Long.Detail = FText::FromString(TEXT("It wants an account made on its own site first, and says to try again once that is done, with the same name."));
	On.SayMessage(Long, EAcUiTone::Negative);
	for (int32 Frame = 0; Frame < 10; ++Frame)
	{
		On.Tick(0.1f);
		Paint();
	}
	TestTrue(TEXT("a long message has a panel"), On.IsStatusPanelStyle());
	TestFalse(TEXT("server list: nor from that"), On.MayTurnFigureFrom(Middle(On.RectOf(TEXT("LobbyStageStatusPanel")))));
	On.GetFigureTurn().Start(FGeometry::MakeRoot(View, FSlateLayoutTransform()), Pointer(100.0f, EKeys::LeftMouseButton));
	On.Screen->LeaveOverScene();
	TestFalse(TEXT("server list: leaving ends one too"), On.GetFigureTurn().IsDragging());
	TestFalse(TEXT("server list: nor once it leaves"), On.MayTurnFigureFrom(OnFigure));

	FHudLayoutTestViewport SelectViewport;
	UAcPreWorldScreen* Select = MakeScreen(*this, SelectViewport);
	ON_SCOPE_EXIT { Select->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishRoster(*Domain->GetModel());
	Select->SetPreWorldDomain(Domain);
	const auto PaintSelect = [&]()
	{
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			Painter.Paint(SelectViewport, Pixels);
			FAcPreWorldScreenTestAccess::Tick(*Select);
		}
		Painter.Paint(SelectViewport, Pixels);
	};
	const auto MaySelectTurn = [Select](const FVector2D& From) { return FAcPreWorldScreenTestAccess::MayTurnFigureFrom(*Select, From); };
	const auto SelectMiddle = [&](const TCHAR* Name) { return Middle(FAcLobbySceneTestAccess::RectOf(Find<UWidget>(*Select, Name))); };
	PaintSelect();
	TestTrue(TEXT("character select: from the figure"), MaySelectTurn(OnFigure));
	TestFalse(TEXT("character select: not from the list's panel"), MaySelectTurn(SelectMiddle(TEXT("PreWorldSelectList"))));
	Click(*Select, TEXT("PreWorldDelete"));
	PaintSelect();
	TestFalse(TEXT("character select: nor from a question"), MaySelectTurn(SelectMiddle(TEXT("PreWorldSelectQuestion"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLastPlayedLookFinderTest, "Mattekar.CharacterScenes.LastPlayedFinder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLastPlayedLookFinderTest::RunTest(const FString&)
{
	TMap<uint32, FAcCharacterLook> Looks;
	Looks.Add(1).LastPlayedUtc = AcCharacterLooks::NeverPlayed;
	TestNull(TEXT("made here and never played: not the last played"), AcCharacterLooks::FindLastPlayed(Looks));
	Looks.Add(2).LastPlayedUtc = FDateTime(2026, 12, 2);
	Looks.Add(3).LastPlayedUtc = FDateTime(2026, 12, 1);
	TestTrue(TEXT("the latest is"), AcCharacterLooks::FindLastPlayed(Looks) == Looks.Find(2));

	FAcLobbyState State;
	FAcLastPlayedLookFinder Finder;
	int32 Searches = 0;
	FString Dats = TEXT("no-such-folder");
	const auto FindDats = [&Searches, &Dats]() { ++Searches; return Dats; };
	const auto Answer = [&Finder](uint32 After)
	{
		const double End = FPlatformTime::Seconds() + 5.0;
		while (Finder.GetRevision() == After && FPlatformTime::Seconds() < End)
		{
			FPlatformProcess::Sleep(0.005f);
		}
		return Finder.GetRevision();
	};
	TestFalse(TEXT("nothing asked: no answer"), Finder.HasAnswer());
	Finder.Follow(State, FindDats, 0.0);
	TestTrue(TEXT("no account: nobody, at once"), Finder.HasAnswer() && !Finder.Get());
	const uint32 First = Finder.GetRevision();

	FAcLobbyServer& Server = State.Servers.AddDefaulted_GetRef();
	Server.Id = State.LastServerId = AcLobbyStore::NewId();
	Server.Host = TEXT("example.invalid");
	Server.Port = 9000;
	for (const TCHAR* Name : {TEXT("no-such-account-a"), TEXT("no-such-account-b")})
	{
		FAcLobbyAccount& Account = State.Accounts.AddDefaulted_GetRef();
		Account.Id = AcLobbyStore::NewId();
		Account.UserName = Name;
	}
	double Now = 10.0;
	for (int32 Click = 0; Click < 10; ++Click, Now += 0.2)
	{
		State.LastAccountId = State.Accounts[Click % 2].Id;
		Finder.Follow(State, FindDats, Now);
		Finder.Follow(State, FindDats, Now + 0.1);
	}
	FPlatformProcess::Sleep(0.05f);
	TestEqual(TEXT("clicked through quickly: not looked for"), Finder.GetRevision(), First);
	Finder.Follow(State, FindDats, Now + FAcLastPlayedLookFinder::SettleSeconds);
	TestEqual(TEXT("settled: looked for once"), Answer(First), First + 1);
	TestTrue(TEXT("nobody was played with it here"), Finder.HasAnswer() && !Finder.Get());
	Finder.Follow(State, FindDats, Now + 60.0);
	FPlatformProcess::Sleep(0.05f);
	TestEqual(TEXT("and not again"), Finder.GetRevision(), First + 1);
	TestEqual(TEXT("the machine was searched for DATs once"), Searches, 1);

	Dats.Reset();
	State.LastAccountId = State.Accounts[0].Id;
	Now += 100.0;
	Finder.Follow(State, FindDats, Now);
	Finder.Follow(State, FindDats, Now + 1.0);
	TestEqual(TEXT("no DATs yet: nobody"), Finder.GetRevision(), First + 2);
	Finder.Follow(State, FindDats, Now + 1.5);
	TestEqual(TEXT("searched for once"), Searches, 2);
	Dats = TEXT("no-such-folder");
	Finder.Follow(State, FindDats, Now + 4.0);
	TestEqual(TEXT("set up since: looked for again"), Answer(First + 2), First + 3);
	return true;
}

// #9910: structured status on server select (short <= 2 lines centered, long/expanded on left-aligned scrolling panel,
// Choose Data Folder opens My Servers focused on Game Data Folder, Escape returns focus to Play).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbySceneStatusMessagesTest, "Mattekar.UI.Lobby.Scene.StatusMessages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbySceneStatusMessagesTest::RunTest(const FString&)
{
	using namespace AcPreWorldScreenTests;
	ExpectNoPlayerFocus(*this);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorTextScale);
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
		Switch.Restore();
	};

	FHudLayoutTestViewport Viewport;
	FAcLobbySceneTestAccess On(Viewport);
	On.Screen->AddToViewport(0);
	On.Screen->SetLobbyDomain(On.Lobby);
	On.AddServers(1);
	On.AddAccount(true);
	On.SetLogin(On.Lobby->GetState().Servers[0]);

	const auto Settle = [&On](const FVector2D& View = FVector2D(1920.0, 1080.0))
	{
		for (int32 Step = 0; Step < 8; ++Step)
		{
			On.Tick(0.1f, View);
		}
	};

	// 1. Short 2-line error stays compact and centered without a panel.
	On.SayMessage(AcLobbyNativeStatus::DescribeError(EAcNativeSessionError::ServerFull), EAcUiTone::Negative);
	Settle();
	TestFalse(TEXT("short 2-line error does not show a panel"), On.IsStatusPanelStyle());
	TestEqual(TEXT("short error headline"), On.GetText(TEXT("LobbyStatus")), FString(TEXT("The server is full")));
	TestEqual(TEXT("short error detail"), On.GetText(TEXT("LobbyStageStatusDetail")), FString(TEXT("Try again later.")));
	TestFalse(TEXT("short error hides action button"), On.IsShown(TEXT("LobbyStageStatusAction")));
	TestFalse(TEXT("short error hides server-said toggle"), On.IsShown(TEXT("LobbyStageServerSaidToggle")));

	// 2. DAT mismatch offers Choose Data Folder + What the Server Said toggle; expanding opens panel with full text.
	const FString Boot = TEXT("You have been booted from Asheron's Call because The location you are attempting to "
		"enter is not present in your data files.");
	On.SayMessage(AcLobbyNativeStatus::DescribeServerEnd(Boot, TEXT("DarkDestiny_dats_Release_1.3")), EAcUiTone::Negative);
	Settle();
	TestTrue(TEXT("DAT mismatch shows Choose Data Folder button"), On.IsShown(TEXT("LobbyStageStatusAction")));
	TestTrue(TEXT("DAT mismatch shows What the Server Said toggle"), On.IsShown(TEXT("LobbyStageServerSaidToggle")));
	TestFalse(TEXT("server words start collapsed"), On.IsShown(TEXT("LobbyStageStatusServerText")));
	On.ClickToggleServerSaid();
	Settle();
	TestTrue(TEXT("toggling expands full server text verbatim"),
		On.IsShown(TEXT("LobbyStageStatusServerText")) && On.GetText(TEXT("LobbyStageStatusServerText")) == Boot);
	TestTrue(TEXT("expanded server text stands on a panel"), On.IsStatusPanelStyle());
	TestTrue(TEXT("Escape collapses What the Server Said"), On.Screen->DismissForEscape());
	TestFalse(TEXT("server words collapsed after Escape"), On.IsServerSaidExpanded());

	// Clicking Choose Data Folder opens My Servers with Game Data Folder visible; Escape returns to Play.
	On.ClickStatusAction();
	Settle();
	TestEqual(TEXT("Choose Data Folder opens My Servers"), On.Screen->GetPage(), EAcLobbyPage::Servers);
	TestTrue(TEXT("Game Data Folder row is shown"), On.IsShown(TEXT("LobbyServerDataFolderRow")));
	TestTrue(TEXT("Escape from My Servers returns to Play"), On.Screen->DismissForEscape());
	Settle();
	TestEqual(TEXT("back on Play page"), On.Screen->GetPage(), EAcLobbyPage::Play);

	// 3. Long unknown server end stands on a left-aligned panel with ordinary-color body and never pushes PlayName up.
	const FString LongBoot = TEXT("You have been booted from Asheron's Call for scheduled server maintenance. "
		"Please download the latest server patch notes and wait while the database finishes saving every character, "
		"allegiance house, and fellowship record. This maintenance window is expected to last about thirty minutes, "
		"after which the server will reopen with updated quest rewards and balance fixes across Dereth. "
		"Check the community Discord for live progress updates and full patch notes before logging back in.");
	On.SayMessage(AcLobbyNativeStatus::DescribeServerEnd(LongBoot, FString()), EAcUiTone::Negative);
	Settle();
	TestTrue(TEXT("long server text stands on a panel"), On.IsStatusPanelStyle());
	TestEqual(TEXT("long server text headline"), On.GetText(TEXT("LobbyStatus")), FString(TEXT("The server ended the session")));
	TestEqual(TEXT("long server text shown whole"), On.GetText(TEXT("LobbyStageStatusDetail")), LongBoot);
	TestFalse(TEXT("unknown server text is not duplicated behind toggle"), On.IsShown(TEXT("LobbyStageServerSaidToggle")));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: painted status layout and focus checks are skipped"));
		return true;
	}

	struct FRenderCase
	{
		const TCHAR* Name;
		FIntPoint Pixels;
		float Scale;
		float TextScale;
		bool bHighContrast;
	};
	const FRenderCase Cases[] = {
		{TEXT("4K scale 2"), FIntPoint(3840, 2160), 2.0f, 1.0f, false},
		{TEXT("1080p scale 1"), FIntPoint(1920, 1080), 1.0f, 1.0f, false},
		{TEXT("1080p Text Scale 1.5"), FIntPoint(1920, 1080), 1.0f, 1.5f, false},
		{TEXT("1080p High Contrast"), FIntPoint(1920, 1080), 1.0f, 1.0f, true},
	};
	for (const FRenderCase& Case : Cases)
	{
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		AcUiPresentation::SetHighContrastOverride(Case.bHighContrast);
		FFramePainter Painter(Case.Pixels);
		Painter.Scale = Case.Scale;
		TArray<FColor> Pixels;
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			On.Tick(0.1f, FVector2D(Case.Pixels) / Case.Scale);
			Pixels.Reset();
			if (!TestTrue(FString::Printf(TEXT("%s: paint succeeded"), Case.Name), Painter.Paint(Viewport, Pixels)))
			{
				return false;
			}
		}
		const FSlateRect View(-0.5f, -0.5f, Case.Pixels.X + 0.5f, Case.Pixels.Y + 0.5f);
		const FSlateRect NameRect = On.RectOf(TEXT("LobbyPlayName"));
		const FSlateRect PanelRect = On.RectOf(TEXT("LobbyStageStatusPanel"));
		const FSlateRect TabsRect = On.RectOf(TEXT("LobbyTabs"));
		TestTrue(FString::Printf(TEXT("%s: status panel fits in view"), Case.Name),
			PanelRect.GetSize().Y > 1.0f && FSlateRect::IsRectangleContained(View, PanelRect));
		TestTrue(FString::Printf(TEXT("%s: PlayName stays below tabs and does not climb into upper figure"), Case.Name),
			NameRect.Top > TabsRect.Bottom && NameRect.Top > Case.Pixels.Y * 0.32f);
	}

	// Verify short and mismatch messages use the gap under the tagline without shifting the logo at 4K/1080p.
	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiPresentation::SetHighContrastOverride(false);
	On.SetLook(EAcLobbyStageLook::Place);
	FFramePainter LogoPainter(FIntPoint(1920, 1080));
	TArray<FColor> LogoPixels;
	const auto MeasureTitleTop = [&](const FAcLobbyStatusMessage& Message)
	{
		On.SayMessage(Message, Message.IsEmpty() ? EAcUiTone::Muted : EAcUiTone::Negative);
		for (int32 Frame = 0; Frame < 6; ++Frame)
		{
			On.Tick(0.1f, FVector2D(1920.0, 1080.0));
			LogoPixels.Reset();
			LogoPainter.Paint(Viewport, LogoPixels);
		}
		return On.RectOf(TEXT("LobbyStageTitleWidth")).Top;
	};
	const float RestLogoTop = MeasureTitleTop(FAcLobbyStatusMessage());
	const float ShortLogoTop = MeasureTitleTop(AcLobbyNativeStatus::DescribeError(EAcNativeSessionError::ServerFull));
	const float MismatchLogoTop = MeasureTitleTop(AcLobbyNativeStatus::DescribeServerEnd(Boot, TEXT("DarkDestiny_dats_Release_1.3")));
	const float MismatchLogoBottom = On.RectOf(TEXT("LobbyStageTitleWidth")).Bottom;
	const float MismatchNameTop = On.RectOf(TEXT("LobbyPlayName")).Top;
	TestEqual(TEXT("short message uses the gap without moving the logo"), ShortLogoTop, RestLogoTop, 0.5f);
	TestTrue(FString::Printf(TEXT("mismatch message uses the gap first (moved %.1f px)"), RestLogoTop - MismatchLogoTop),
		MismatchLogoTop <= RestLogoTop + 0.5f && (RestLogoTop - MismatchLogoTop) < 25.0f);
	TestTrue(TEXT("logo tagline stays clear above server name with mismatch message"),
		MismatchLogoBottom <= MismatchNameTop);

	// Verify keyboard/gamepad focus reaches status action button from Play and returns to Play.
	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiPresentation::SetHighContrastOverride(false);
	On.SayMessage(AcLobbyNativeStatus::DescribeServerEnd(Boot, TEXT("DarkDestiny_dats_Release_1.3")), EAcUiTone::Negative);
	FFramePainter FocusPainter(FIntPoint(1920, 1080));
	TArray<FColor> FocusPixels;
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		On.Tick(0.1f, FVector2D(1920.0, 1080.0));
		FocusPixels.Reset();
		FocusPainter.Paint(Viewport, FocusPixels);
	}
	const TSharedPtr<SWidget> Root = On.Screen->GetCachedWidget();
	const TSharedPtr<SWidget> PlaySlate = On.GetPlayButton() ? On.GetPlayButton()->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> ActionSlate = On.GetStatusActionButton() ? On.GetStatusActionButton()->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> ToggleSlate = On.GetServerSaidToggleButton() ? On.GetServerSaidToggleButton()->GetCachedWidget() : nullptr;
	if (TestTrue(TEXT("Play and status action Slate widgets exist"),
		Root.IsValid() && PlaySlate.IsValid() && ActionSlate.IsValid() && ToggleSlate.IsValid()))
	{
		// Walk upward from Play using the production gamepad directional finder: must reach the status actions row.
		TSharedPtr<SWidget> Cursor = PlaySlate;
		TSharedPtr<SWidget> ReachedStatus;
		for (int32 Step = 0; Step < 6 && Cursor; ++Step)
		{
			Cursor = AcShellGamepad::FindBeside(*Root, Cursor.ToSharedRef(), FIntPoint(0, -1));
			if (Cursor && (AcShellGamepad::IsUnder(Cursor, *ActionSlate) || AcShellGamepad::IsUnder(Cursor, *ToggleSlate)))
			{
				ReachedStatus = Cursor;
				break;
			}
		}
		TestTrue(TEXT("gamepad Up from Play reaches a status action button"), ReachedStatus.IsValid());
		if (ReachedStatus.IsValid())
		{
			const bool bLandedOnAction = AcShellGamepad::IsUnder(ReachedStatus, *ActionSlate);
			const TSharedPtr<SWidget> Side = AcShellGamepad::FindBeside(*Root, ReachedStatus.ToSharedRef(),
				FIntPoint(bLandedOnAction ? 1 : -1, 0));
			TestTrue(TEXT("gamepad Left/Right moves between Choose Data Folder and What the Server Said"),
				Side.IsValid() && AcShellGamepad::IsUnder(Side, bLandedOnAction ? *ToggleSlate : *ActionSlate));
			// Walk downward from the status button: must return to Play.
			Cursor = ReachedStatus;
			bool bReturnedToPlay = false;
			for (int32 Step = 0; Step < 6 && Cursor; ++Step)
			{
				Cursor = AcShellGamepad::FindBeside(*Root, Cursor.ToSharedRef(), FIntPoint(0, 1));
				if (Cursor && AcShellGamepad::IsUnder(Cursor, *PlaySlate))
				{
					bReturnedToPlay = true;
					break;
				}
			}
			TestTrue(TEXT("gamepad Down from status button returns to Play"), bReturnedToPlay);
		}
	}
	return true;
}

// #10350: however the pad comes back to Play, the selected server has the focus, as when the lobby opened.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyPadPagesTest, "Mattekar.UI.Lobby.GamepadPages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyPadPagesTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	const FScopedPad Pad(true);
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	for (const TCHAR* Screens : {TEXT("1"), TEXT("0")})
	{
		Switch.Apply(TEXT("ac.CharacterScreens"), Screens);
		const FString Layout = FString::Printf(TEXT("ac.CharacterScreens %s: "), Screens);
		FHudLayoutTestViewport Viewport;
		FAcLobbySceneTestAccess On(Viewport);
		On.AddServers(3);
		On.AddAccount(false);
		On.ChooseLastServer();
		On.Screen->SetLobbyDomain(On.Lobby);
		FAcUiSlateTestHost Host(On.Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
		FTestLayer Layer;
		const auto Frame = [&](int32 Count = 3)
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Layer.Frame();
				On.TickPad();
				On.Tick(1.0f / 60.0f);
				Host.Paint(FVector2D(1920.0, 1080.0), 1.0f / 60.0f);
			}
		};
		const auto Press = [&](const FKey& Key, int32 Times = 1)
		{
			for (int32 Index = 0; Index < Times; ++Index)
			{
				Layer.Press(Key);
				Frame();
			}
		};
		const auto ExpectHome = [&](const FString& What, int32 Server = 2)
		{
			TestEqual(Layout + What + TEXT(": Play"), On.Screen->GetPage(), EAcLobbyPage::Play);
			TestTrue(Layout + What + TEXT(": the selected server has the focus"), On.GetServerRow(Server)->HasKeyboardFocus());
			TestEqual(Layout + What + TEXT(": and is the one chosen"), On.Screen->GetPlayServerId(), On.Lobby->GetState().Servers[Server].Id);
		};
		On.Tick(0.1f);
		Frame();
		if (!On.GetServerRow(2)->HasKeyboardFocus())
		{
			// The page gave Play the keyboard's focus before a pad was used.
			Press(EKeys::Gamepad_DPad_Down);
		}
		ExpectHome(TEXT("the lobby opens"));

		const TPair<FKey, FKey> Ways[] = {{EKeys::Gamepad_RightShoulder, EKeys::Gamepad_LeftShoulder},
			{EKeys::Gamepad_DPad_Right, EKeys::Gamepad_DPad_Left}};
		for (const TPair<FKey, FKey>& Way : Ways)
		{
			for (const TPair<FKey, FKey>& Turn : {Way, TPair<FKey, FKey>(Way.Value, Way.Key)})
			{
				const FString Name = Turn.Key.ToString();
				for (int32 Steps = 1; Steps < static_cast<int32>(EAcLobbyPage::Count); ++Steps)
				{
					Press(Turn.Key, Steps);
					TestNotEqual(Layout + Name + TEXT(" turns the page"), On.Screen->GetPage(), EAcLobbyPage::Play);
					Press(Turn.Value, Steps);
					ExpectHome(FString::Printf(TEXT("%s %d and back"), *Name, Steps));
				}
				Press(Turn.Key, static_cast<int32>(EAcLobbyPage::Count));
				ExpectHome(Name + TEXT(" all the way round"));
			}
		}
		for (const double Side : {1.0, -1.0})
		{
			const auto Tap = [&](double X)
			{
				Layer.PushStick(FVector2D(X, 0.0));
				Frame();
				Layer.PushStick(FVector2D::ZeroVector);
				Frame();
			};
			Tap(Side);
			TestNotEqual(Layout + TEXT("the stick turns the page"), On.Screen->GetPage(), EAcLobbyPage::Play);
			Tap(-Side);
			ExpectHome(FString::Printf(TEXT("the stick %.0f and back"), Side));
			int32 Turns = 0;
			EAcLobbyPage Before = EAcLobbyPage::Play;
			for (int32 Index = 0; Index < 1200 && Turns < static_cast<int32>(EAcLobbyPage::Count); ++Index)
			{
				Layer.PushStick(FVector2D(Side, 0.0));
				Frame(1);
				Turns += On.Screen->GetPage() != Before ? 1 : 0;
				Before = On.Screen->GetPage();
			}
			Layer.PushStick(FVector2D::ZeroVector);
			Frame();
			ExpectHome(FString::Printf(TEXT("the stick held %.0f, round to it"), Side));
		}

		// At once, too: a key right after the bumper goes to the servers, not to what had the focus before.
		Press(EKeys::Gamepad_RightShoulder);
		Layer.Press(EKeys::Gamepad_LeftShoulder);
		ExpectHome(TEXT("back in the same frame"));
		Layer.Press(EKeys::Gamepad_DPad_Up);
		Frame();
		ExpectHome(TEXT("and up right after it"), 1);
		Press(EKeys::Gamepad_DPad_Down);

		// Each other page: its own list, and a lost focus never on another page's tab.
		On.SetDirectoryLoading(true);
		for (const EAcLobbyPage Page : {EAcLobbyPage::Browse, EAcLobbyPage::Servers, EAcLobbyPage::Accounts})
		{
			Press(EKeys::Gamepad_RightShoulder);
			const FString Name = FString::Printf(TEXT("page %d: "), static_cast<int32>(Page));
			// The community list is on its way: nothing on the page takes the focus yet.
			const UWidget* const Expected = Page == EAcLobbyPage::Browse ? On.GetTab(Page) : On.GetPageRow();
			TestTrue(Layout + Name + TEXT("its list has the focus"), On.Screen->GetPage() == Page && Expected->HasKeyboardFocus());
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
			Frame();
			TestTrue(Layout + Name + TEXT("a lost focus comes back to it"), Expected->HasKeyboardFocus());
			if (Page == EAcLobbyPage::Browse)
			{
				On.SetDirectoryLoading(false);
				Frame();
				TestTrue(Layout + Name + TEXT("no list came: Refresh"), On.GetBrowseRefresh()->HasKeyboardFocus());
				On.SearchForNothing();
				Press(EKeys::Gamepad_LeftShoulder);
				Press(EKeys::Gamepad_RightShoulder);
				TestTrue(Layout + Name + TEXT("no server matches: Refresh"), On.GetBrowseRefresh()->HasKeyboardFocus());
				Press(EKeys::Gamepad_LeftShoulder);
				Press(EKeys::Gamepad_DPad_Right);
				TestTrue(Layout + Name + TEXT("along the tabs: the tab"), Expected->HasKeyboardFocus());
			}
		}
		Press(EKeys::Gamepad_FaceButton_Right);
		ExpectHome(TEXT("B from the last page"));

		// The servers are one step from the account under them and the tabs over them.
		Press(EKeys::Gamepad_DPad_Down);
		TestTrue(Layout + TEXT("down from the last server: the account"), On.GetAccountBox()->HasKeyboardFocus());
		Press(EKeys::Gamepad_DPad_Up);
		ExpectHome(TEXT("up from the account"));
		Press(EKeys::Gamepad_DPad_Up);
		ExpectHome(TEXT("up chooses the server before"), 1);
		Press(EKeys::Gamepad_DPad_Up);
		ExpectHome(TEXT("and the first"), 0);
		Press(EKeys::Gamepad_DPad_Up);
		TestTrue(Layout + TEXT("up from the first: the page's own tab"), On.GetTab(EAcLobbyPage::Play)->HasKeyboardFocus());
		Press(EKeys::Gamepad_DPad_Down);
		ExpectHome(TEXT("down from the tabs"), 0);
		if (On.IsPlayEnabled())
		{
			Press(EKeys::Gamepad_FaceButton_Bottom);
			TestEqual(Layout + TEXT("A does what Play does: this account's password is missing"), On.Screen->GetPage(), EAcLobbyPage::Accounts);
		}
	}
	return true;
}

// #10350: a click, then the pad. Its first press marks the same control, with the kit's edge and never Slate's box.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyPadAfterClickTest, "Mattekar.UI.Lobby.GamepadAfterClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyPadAfterClickTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	const FScopedPad Pad(true);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(PriorStyle);
		Switch.Restore();
	};
	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic, EAcUiStyle::Acui})
	{
		AcUiPresentation::SetUiStyleOverride(Style);
		FHudLayoutTestViewport Viewport;
		FAcLobbySceneTestAccess On(Viewport);
		On.AddServers(3);
		On.AddAccount(false);
		On.Screen->SetLobbyDomain(On.Lobby);
		FAcUiSlateTestHost Host(On.Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
		On.Tick(0.1f);
		FTestLayer Layer;
		const TPair<const TCHAR*, UWidget*> Controls[] = {{TEXT("the selected server"), On.GetServerRow(0)},
			{TEXT("another server"), On.GetServerRow(1)}, {TEXT("the page's tab"), On.GetTab(EAcLobbyPage::Play)},
			{TEXT("the account"), On.GetAccountBox()}, {TEXT("Play"), On.GetPlayButton()}};
		for (const TPair<const TCHAR*, UWidget*>& Control : Controls)
		{
			const TSharedRef<SWidget> Widget = Control.Value->TakeWidget();
			const FString Name = FString::Printf(TEXT("style %d, %s: "), static_cast<int32>(Style), Control.Key);
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
			TestTrue(Name + TEXT("the click lands"), Layer.Click(Widget));
			// The rows and the account are the mouse's alone without a pad (#10651).
			const bool bKeyboardToo = !Control.Value->IsA<UAcUiListRow>() && !Control.Value->IsA<UAcUiDropdown>();
			TestEqual(Name + TEXT("the click gives it the focus"), Control.Value->HasKeyboardFocus(), bKeyboardToo);
			TestFalse(Name + TEXT("Slate's box after the click"), FFocusMark::Has(*Widget));
			Layer.Press(EKeys::Gamepad_DPad_Down);
			Layer.NoteFocusChanging(EFocusCause::Navigation);
			Layer.Device = EAcInputDevice::Gamepad;
			Layer.Frame();
			TestTrue(Name + TEXT("the first press stays on it"), Control.Value->HasKeyboardFocus());
			TestFalse(Name + TEXT("Slate's box after the press"), FFocusMark::Has(*Widget));
			TestTrue(Name + TEXT("the kit's edge"), FFocusMark::DrawsEdge(*Widget, Host.Window));
		}

		// The keyboard turns the page with no pad about.
		const FScopedPad Off(false);
		Layer.Frame();
		FAcUiSlateTestHost::PressKey(EKeys::PageDown);
		TestEqual(TEXT("Page Down: the next page"), On.Screen->GetPage(), EAcLobbyPage::Browse);
		UWidget* const Tab = On.GetTab(EAcLobbyPage::Browse);
		TestTrue(FString::Printf(TEXT("style %d: its tab has the focus and marks it"), static_cast<int32>(Style)),
			Tab->HasKeyboardFocus() && FFocusMark::DrawsEdge(*Tab->TakeWidget(), Host.Window));
		FAcUiSlateTestHost::PressKey(EKeys::Escape);
		TestEqual(TEXT("Escape: back to the servers"), On.Screen->GetPage(), EAcLobbyPage::Play);
		const TSharedPtr<SWidget> Back = FSlateApplication::Get().GetKeyboardFocusedWidget();
		TestTrue(FString::Printf(TEXT("style %d: which marks where it is, too"), static_cast<int32>(Style)),
			Back && FFocusMark::DrawsEdge(*Back, Host.Window));
	}
	return true;
}

/** The labels of an open list's rows under Widget that are drawn as its marked row, and with bAll every row's. */
static void CollectLobbyListRows(const TSharedRef<SWidget>& Widget, const FGeometry& Geometry, bool bInRow, bool bAll, TArray<FString>& OutLabels)
{
	bInRow |= Widget->GetType().ToString().StartsWith(TEXT("SComboRow"));
	if (bInRow && Widget->GetType() == FName(TEXT("STextBlock")))
	{
		const STextBlock& Label = static_cast<const STextBlock&>(*Widget);
		if (bAll || Label.GetColorAndOpacity() == FSlateColor(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, false)))
		{
			OutLabels.Add(Label.GetText().ToString());
		}
	}
	FArrangedChildren Arranged(EVisibility::Visible);
	Widget->ArrangeChildren(Geometry, Arranged);
	for (int32 Index = 0; Index < Arranged.Num(); ++Index)
	{
		CollectLobbyListRows(Arranged[Index].Widget, Arranged[Index].Geometry, bInRow, bAll, OutLabels);
	}
}

// #10635: under ACUI the pad moved through the open account list, and the list went on marking the account in use.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyPadAccountListTest, "Mattekar.UI.Lobby.GamepadAccountList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyPadAccountListTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	const FScopedPad Pad(true);
	FAcConsoleVariableOverride Switch;
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(PriorStyle);
		Switch.Restore();
	};
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	const FVector2D Size(1920.0, 1080.0);
	FHudLayoutTestViewport Viewport;
	FAcLobbySceneTestAccess On(Viewport);
	On.AddServers(1);
	for (const TCHAR* Name : {TEXT("ander"), TEXT("bryn"), TEXT("celia")})
	{
		On.AddAccount(false, Name);
	}
	On.Screen->SetLobbyDomain(On.Lobby);
	FAcUiSlateTestHost Host(On.Screen->TakeWidget(), Size);
	ON_SCOPE_EXIT { FSlateApplication::Get().DismissAllMenus(); };
	// Among Slate's own input processors, as in the game: a stick's step comes back through them.
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedRef<FTestLayer> SharedLayer = MakeShared<FTestLayer>();
	FTestLayer& Layer = *SharedLayer;
	Slate.RegisterInputPreProcessor(SharedLayer);
	ON_SCOPE_EXIT { Slate.UnregisterInputPreProcessor(SharedLayer); };
	const auto Frame = [&]()
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Layer.Frame();
			On.TickPad();
			On.Tick(1.0f / 60.0f);
			// The server's status and the accounts are told again all the while.
			On.Lobby->OnChanged().Broadcast();
			Host.Prepass();
			Host.Paint(Size, 1.0f / 60.0f);
		}
	};
	const auto Rows = [&](bool bAll)
	{
		TArray<FString> Labels;
		CollectLobbyListRows(Host.Window, FGeometry::MakeRoot(Size, FSlateLayoutTransform()), false, bAll, Labels);
		return FString::Join(Labels, TEXT(" "));
	};
	const auto Press = [&](const FKey& Key)
	{
		FAcUiSlateTestHost::PressKey(Key);
		Frame();
	};
	const auto Tap = [&](double Y)
	{
		Layer.PushStick(FVector2D(0.0, Y));
		Frame();
		Layer.PushStick(FVector2D::ZeroVector);
		Frame();
	};
	UAcUiDropdown& Box = *CastChecked<UAcUiDropdown>(On.GetAccountBox());
	Frame();
	Box.SetKeyboardFocus();
	Press(EKeys::Gamepad_DPad_Right);
	TestEqual(TEXT("right on the shut box: the next account"), Box.GetSelectedOption(), FString(TEXT("bryn")));

	Press(EKeys::Gamepad_FaceButton_Bottom);
	if (!TestTrue(TEXT("A opens the list"), Box.IsOpen()))
	{
		return false;
	}
	TestEqual(TEXT("with every account"), Rows(true), FString(TEXT("ander bryn celia")));
	TestEqual(TEXT("the one in use marked"), Rows(false), FString(TEXT("bryn")));
	Press(EKeys::Gamepad_DPad_Down);
	TestEqual(TEXT("down marks the next"), Rows(false), FString(TEXT("celia")));
	Press(EKeys::Gamepad_DPad_Down);
	TestEqual(TEXT("round from the last to the first"), Rows(false), FString(TEXT("ander")));
	Tap(1.0);
	TestEqual(TEXT("the stick up, round to the last"), Rows(false), FString(TEXT("celia")));
	Tap(-1.0);
	TestEqual(TEXT("and down again"), Rows(false), FString(TEXT("ander")));
	TestTrue(TEXT("with nothing chosen yet"), Box.IsOpen() && Box.GetSelectedOption() == TEXT("bryn"));
	Press(EKeys::Gamepad_FaceButton_Right);
	TestTrue(TEXT("B shuts the list and chooses nothing"), !Box.IsOpen() && Box.GetSelectedOption() == TEXT("bryn"));
	Box.SetKeyboardFocus();
	Press(EKeys::Gamepad_FaceButton_Bottom);
	TestEqual(TEXT("opened again: the one in use"), Rows(false), FString(TEXT("bryn")));
	Press(EKeys::Gamepad_DPad_Up);
	Press(EKeys::Gamepad_FaceButton_Bottom);
	TestTrue(TEXT("A chooses the marked one"), !Box.IsOpen() && Box.GetSelectedOption() == TEXT("ander"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
