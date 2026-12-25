#include "AcLobbyScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterLooks.h"
#include "AcLastPlayedLook.h"
#include "AcLobbyDomain.h"
#include "AcLobbyStage.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiPresentation.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTabStrip.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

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
	void ChooseLastServer() { Lobby->State.LastServerId = Lobby->State.Servers.Last().Id; Screen->PlayServerId = Lobby->State.LastServerId; Lobby->Broadcast(); }
	void AddAccount(bool bPassword)
	{
		FAcLobbyAccount& Account = Lobby->State.Accounts.AddDefaulted_GetRef();
		Account.Id = AcLobbyStore::NewId();
		Account.UserName = TEXT("ander");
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
	float GetStatusLight() const { return Screen->StatusText->GetRenderOpacity(); }
	UWidget* GetTabStrip() const { return Screen->Tabs; }
	void SetLook(EAcLobbyStageLook Look) { Screen->Stage->SetLook(Look); }
	bool IsLeaving() const { return Screen->bLeavingOverScene; }
	bool HasDomain() const { return Screen->Domain != nullptr; }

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
			Widget->GetName().StartsWith(TEXT("LobbyStage")) || Widget->GetName() == TEXT("LobbyDarkStage"));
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
		{TEXT("3440x1440"), FIntPoint(3440, 1440), 1.333f, 1.0f, true},
		{TEXT("1280x720"), FIntPoint(1280, 720), 1.0f, 1.0f, false},
		{TEXT("1080p at UI Scale 1.5"), FIntPoint(1920, 1080), 1.5f, 1.0f, false},
		{TEXT("1080p at Text Scale 1.5"), FIntPoint(1920, 1080), 1.0f, 1.5f, false},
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
			{TEXT("the quiet actions"), On.RectOf(TEXT("LobbyStageUtilities"))}};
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
			{TEXT("the centre"), On.RectOf(TEXT("LobbyStageCentre"))}, {TEXT("the quiet actions"), On.RectOf(TEXT("LobbyStageUtilities"))}});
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
				{TEXT("the quiet actions"), On.RectOf(TEXT("LobbyStageUtilities"))}});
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
		// Going on to character select, what both have stays where it is.
		FHudLayoutTestViewport SelectViewport;
		UAcPreWorldScreen* Select = MakeScreen(*this, SelectViewport);
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		PublishRoster(*Domain->GetModel());
		Select->SetPreWorldDomain(Domain);
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			Pixels.Reset();
			Painter.Paint(SelectViewport, Pixels);
		}
		const auto Same = [&](const TCHAR* What, const FSlateRect& Here, const TCHAR* There, bool bWhole)
		{
			const FSlateRect Then = FAcLobbySceneTestAccess::RectOf(Find<UWidget>(*Select, There));
			TestTrue(FString::Printf(TEXT("%s: %s stays (%s, %s)"), Case.Name, What, *Here.ToString(), *Then.ToString()),
				FMath::IsNearlyEqual(Here.Left, Then.Left, 1.0f) && FMath::IsNearlyEqual(Here.Top, Then.Top, 1.0f) &&
				FMath::IsNearlyEqual(Here.Right, Then.Right, 1.0f) && (!bWhole || FMath::IsNearlyEqual(Here.Bottom, Then.Bottom, 1.0f)));
		};
		Same(TEXT("Play, as Enter World,"), Play, TEXT("PreWorldEnter"), true);
		Same(TEXT("the list's panel"), List, TEXT("PreWorldSelectList"), false);
		Same(TEXT("Settings"), On.RectOf(TEXT("LobbySettings")), TEXT("PreWorldSettings"), true);
		Select->RemoveFromParent();
	}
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

#endif // WITH_DEV_AUTOMATION_TESTS
