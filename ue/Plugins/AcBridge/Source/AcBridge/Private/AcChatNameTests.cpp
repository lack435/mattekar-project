#include "AcChatNameHit.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderHelpers.h"
#include "AcChatTestFixture.h"
#include "AcUiCommandPointer.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"

#include "Components/EditableTextBox.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P4-8 (#2226): a speaker's name in the chat log. Its span is set from a chat record's sender
// (never on a system, screen, notification or combat line); a left click on it starts a tell, a right
// click opens its menu (Tell, Select: Select off without the speaker's id or with the speaker not
// nearby, and Copy line), and a click elsewhere does what it did before (nothing; the log's menu). Copying
// from the log (Copy line, Copy all lines) is tested here too, on the same lines.

namespace AcChatNameTests
{
	using AcChatDragTests::FDragFixture;

	constexpr uint32 AnnIid = 0x50000101u;

	FAcUiChatMessage Speech(const TCHAR* Sender, const TCHAR* Text, int64 SenderIid = 0, bool bDirect = false)
	{
		FAcUiChatMessage Message;
		Message.SenderName = Sender;
		Message.Text = Text;
		Message.SenderIid = SenderIid;
		Message.bDirect = bDirect;
		Message.ChatType = bDirect ? 0x03 : 0x02;
		return Message;
	}

	/** The Chat window's shown line whose text starts with Prefix, or INDEX_NONE. */
	int32 FindShown(const UAcChatWidget& Chat, const FString& Prefix)
	{
		for (int32 Index = 0; Index < Chat.GetShownLineCount(); ++Index)
		{
			FString Text;
			FLinearColor Color;
			if (Chat.GetShownLine(Index, Text, Color) && Text.StartsWith(Prefix))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	UTextBlock* LineBlock(const UAcChatWidget& Chat, int32 Index)
	{
		return Cast<UTextBlock>(Chat.FindLogLine(FString::Printf(TEXT("ChatLogLine%d"), Index)));
	}

	FPointerEvent Pointer(const FVector2D& At, const FKey& Button, bool bHeld)
	{
		TSet<FKey> Pressed;
		if (bHeld)
		{
			Pressed.Add(Button);
		}
		return FPointerEvent(0, At, At, Pressed, Button, 0.0f, FModifierKeysState());
	}

	/** A press and release of Button at At on Chat, as Slate routes them to the window. */
	bool Click(UAcChatWidget& Chat, const FVector2D& At, const FKey& Button)
	{
		const bool bPress = Chat.NativeOnMouseButtonDown(Chat.GetCachedGeometry(), Pointer(At, Button, true)).IsEventHandled();
		const bool bRelease = Chat.NativeOnMouseButtonUp(Chat.GetCachedGeometry(), Pointer(At, Button, false)).IsEventHandled();
		return bPress && bRelease;
	}

	FString EntryText(const UAcChatWidget& Chat)
	{
		const UEditableTextBox* Entry = Cast<UEditableTextBox>(Chat.WidgetTree->FindWidget(TEXT("ChatEntry")));
		return Entry != nullptr ? Entry->GetText().ToString() : TEXT("<no entry>");
	}

	void ClearEntry(const UAcChatWidget& Chat)
	{
		if (UEditableTextBox* Entry = Cast<UEditableTextBox>(Chat.WidgetTree->FindWidget(TEXT("ChatEntry"))))
		{
			Entry->SetText(FText::GetEmpty());
		}
	}

	const FAcUiMenuItem* FindItem(const UAcUiContextMenu& Menu, const TCHAR* Key)
	{
		return Menu.GetItems().FindByPredicate([Key](const FAcUiMenuItem& Item) { return Item.Payload.Key == FName(Key); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameSpanTest,
	"Mattekar.UI.Chat.Names.Span",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameSpanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	FAcChatLog Log;
	Log.AddChat(Speech(TEXT("Ann"), TEXT("Well met."), AnnIid));
	const FAcChatLogLine& Said = Log.GetLines().Last();
	TestEqual(TEXT("speech reads Name: text"), Said.Line, FString(TEXT("Ann: Well met.")));
	TestTrue(TEXT("its speaker's name is the line's first characters"), Said.HasSpeaker() && Said.SpeakerStart == 0 &&
		Said.SpeakerLength == 3 && Said.Line.Mid(Said.SpeakerStart, Said.SpeakerLength) == TEXT("Ann"));
	TestEqual(TEXT("with the speaker's id"), static_cast<int64>(Said.SpeakerIid), static_cast<int64>(AnnIid));
	TestEqual(TEXT("and name"), Said.SpeakerName, FString(TEXT("Ann")));

	Log.AddChat(Speech(TEXT("+Rethree"), TEXT("hi"), 0, /*bDirect=*/true));
	const FAcChatLogLine& Told = Log.GetLines().Last();
	TestTrue(TEXT("a tell has its speaker too, with no id"), Told.Kind == EAcChatKind::Tell && Told.SpeakerLength == 8 &&
		Told.SpeakerIid == 0 && Told.SpeakerName == TEXT("+Rethree"));

	Log.AddChat(Speech(TEXT(""), TEXT("who?")));
	TestFalse(TEXT("a record with no sender shows Unknown, which names no one"), Log.GetLines().Last().HasSpeaker());

	FAcUiSystemMessage System;
	System.Text = TEXT("Ann: is not a speaker here.");
	System.ChatType = 0x00;
	Log.AddSystem(System);
	TestFalse(TEXT("a system line has no speaker"), Log.GetLines().Last().HasSpeaker());
	FAcUiSystemMessage Screen;
	Screen.Text = TEXT("You're too busy!");
	Screen.ChatType = 0x1A;
	Screen.bScreen = true;
	Log.AddSystem(Screen);
	TestTrue(TEXT("nor a centre-screen line"), Log.GetLines().Last().Kind == EAcChatKind::Screen &&
		!Log.GetLines().Last().HasSpeaker());
	Log.AddNotification(TEXT("Mattekar says this."));
	TestFalse(TEXT("nor a notification"), Log.GetLines().Last().HasSpeaker());
	FAcUiCombatHit Hit;
	Hit.Name = TEXT("Drudge Skulker");
	Hit.Amount = 4;
	Log.AddCombat(Hit);
	TestFalse(TEXT("nor a combat line"), Log.GetLines().Last().HasSpeaker());
	return true;
}

// P4-8b (#2226, protocol v118): a room line carries the speaker its retail link named. The reader turns the
// bridge's UTF-8 byte span into the FString's characters; the log keeps it on a room line, never on a
// centre-screen one, and drops a span that does not lie on the line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameRoomSpeakerTest,
	"Mattekar.UI.Chat.Names.RoomSpeaker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameRoomSpeakerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The byte span as characters: "[General] " is 10 bytes and 10 characters; "C" e-acute "o" is 4 bytes and
	// 3 characters; a 4-byte code point is one run of bytes and two TCHARs (UTF-16).
	const char Room[] = "[General] C\xC3\xA9o says, \"hi\"";
	int32 Start = -1;
	int32 Length = -1;
	TestTrue(TEXT("a multibyte name's span converts"), AcUtf8SpanToTchar(Room, sizeof(Room), 10, 4, Start, Length) &&
		Start == 10 && Length == 3);
	const FString RoomText = AcCopyInlineName(Room, sizeof(Room));
	TestEqual(TEXT("onto the converted text"), RoomText.Mid(Start, Length), FString(TEXT("C\x00E9o")));
	const char After[] = "\xC3\xA9 [Trade] Ann says";
	TestTrue(TEXT("a multibyte character ahead of the name counts once"),
		AcUtf8SpanToTchar(After, sizeof(After), 11, 3, Start, Length) && Start == 10 && Length == 3 &&
		AcCopyInlineName(After, sizeof(After)).Mid(Start, Length) == TEXT("Ann"));
	const char Astral[] = "\xF0\x9F\x98\x80 Bo";
	TestTrue(TEXT("a 4-byte code point is two TCHARs ahead"), AcUtf8SpanToTchar(Astral, sizeof(Astral), 5, 2, Start, Length) &&
		Start == 3 && Length == 2);
	TestFalse(TEXT("a span starting inside a character is dropped"), AcUtf8SpanToTchar(Room, sizeof(Room), 12, 2, Start, Length));
	TestFalse(TEXT("and one ending inside a character"), AcUtf8SpanToTchar(Room, sizeof(Room), 10, 2, Start, Length));
	TestFalse(TEXT("one past the text"), AcUtf8SpanToTchar(Room, sizeof(Room), 20, 40, Start, Length));
	TestFalse(TEXT("an empty one"), AcUtf8SpanToTchar(Room, sizeof(Room), 10, 0, Start, Length) || Start != 0 || Length != 0);

	FAcChatLog Log;
	FAcUiSystemMessage General;
	General.Text = TEXT("[General] +Rethree says, \"hi\"");
	General.ChatType = 0x1B;
	General.SpeakerStart = 10;
	General.SpeakerLength = 8;
	General.SpeakerName = TEXT("+Rethree");
	Log.AddSystem(General);
	const FAcChatLogLine& Said = Log.GetLines().Last();
	TestTrue(TEXT("a speaker-bearing room line is actionable"), Said.HasSpeaker() && Said.SpeakerStart == 10 &&
		Said.Line.Mid(Said.SpeakerStart, Said.SpeakerLength) == TEXT("+Rethree"));
	TestTrue(TEXT("with no id (live: every room link carries 0) and the link's name"), Said.SpeakerIid == 0 &&
		Said.SpeakerName == TEXT("+Rethree") && Said.Kind == EAcChatKind::General);
	General.SpeakerIid = 0x50000016;
	Log.AddSystem(General);
	TestEqual(TEXT("an id the link carried is kept"), static_cast<int64>(Log.GetLines().Last().SpeakerIid), static_cast<int64>(0x50000016));

	FAcUiSystemMessage Screen = General;
	Screen.ChatType = 0x1A;
	Screen.bScreen = true;
	Screen.Text = TEXT("+Rethree is too busy!");
	Screen.SpeakerStart = 0;
	Log.AddSystem(Screen);
	TestTrue(TEXT("a screen line is not actionable"), Log.GetLines().Last().Kind == EAcChatKind::Screen &&
		!Log.GetLines().Last().HasSpeaker());
	FAcUiSystemMessage Past = General;
	Past.SpeakerStart = 25;
	Log.AddSystem(Past);
	TestFalse(TEXT("a span past the line is dropped"), Log.GetLines().Last().HasSpeaker());
	FAcUiSystemMessage Plain;
	Plain.Text = TEXT("You have created the Fellowship of Probe.");
	Log.AddSystem(Plain);
	TestFalse(TEXT("a line with no link has no speaker"), Log.GetLines().Last().HasSpeaker());
	return true;
}

// #2319 (Review 23): an actionable name shows in square brackets, display only. The log keeps the game's words
// and the bare name; the shown line carries the brackets, its span covering them; a line with no actionable
// name is unchanged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameBracketsTest,
	"Mattekar.UI.Chat.Names.Brackets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameBracketsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	FAcChatLog Log;
	Log.AddChat(Speech(TEXT("Ann"), TEXT("Well met."), AnnIid));
	const FAcChatLogLine Said = Log.GetLines().Last();
	const FAcChatLogLine SaidShown = Said.WithBracketedSpeaker();
	TestEqual(TEXT("a speech line shows its speaker in brackets"), SaidShown.Line, FString(TEXT("[Ann]: Well met.")));
	TestTrue(TEXT("the span covers the brackets"), SaidShown.SpeakerStart == 0 && SaidShown.SpeakerLength == 5 &&
		SaidShown.Line.Mid(SaidShown.SpeakerStart, SaidShown.SpeakerLength) == TEXT("[Ann]"));
	TestTrue(TEXT("the name a tell goes to is bare, and the id kept"), SaidShown.SpeakerName == TEXT("Ann") &&
		SaidShown.SpeakerIid == AnnIid);
	TestEqual(TEXT("the log keeps the game's words"), Said.Line, FString(TEXT("Ann: Well met.")));

	FAcUiSystemMessage General;
	General.Text = TEXT("[General] +Rethree says, \"hi\"");
	General.ChatType = 0x1B;
	General.SpeakerStart = 10;
	General.SpeakerLength = 8;
	General.SpeakerName = TEXT("+Rethree");
	Log.AddSystem(General);
	const FAcChatLogLine RoomShown = Log.GetLines().Last().WithBracketedSpeaker();
	TestEqual(TEXT("a room line brackets the name where it stands"), RoomShown.Line,
		FString(TEXT("[General] [+Rethree] says, \"hi\"")));
	TestTrue(TEXT("its span on the bracketed name"), RoomShown.Line.Mid(RoomShown.SpeakerStart, RoomShown.SpeakerLength) ==
		TEXT("[+Rethree]") && RoomShown.SpeakerName == TEXT("+Rethree"));

	FAcUiSystemMessage Emote;
	Emote.Text = TEXT("+Rethree waves.");
	Emote.ChatType = 0x0C;
	Log.AddSystem(Emote);
	TestEqual(TEXT("a line with no actionable name (an emote the bridge found no actor for) is unchanged"),
		Log.GetLines().Last().WithBracketedSpeaker().Line, FString(TEXT("+Rethree waves.")));
	Log.AddChat(Speech(TEXT(""), TEXT("who?")));
	TestEqual(TEXT("nor is Unknown bracketed"), Log.GetLines().Last().WithBracketedSpeaker().Line, FString(TEXT("Unknown: who?")));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the bracketed name's click checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	FAcUiSystemMessage System;
	System.Text = TEXT("Welcome to Asheron's Call!");
	Fixture.Model->OnSystemMessage.Broadcast(System);
	Fixture.Model->OnSystemMessage.Broadcast(Emote);
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler."), 0));
	Fixture.Settle(Chat);
	const int32 AnnIndex = FindShown(*Chat, TEXT("[Ann]: Well met, traveler."));
	UTextBlock* AnnLine = LineBlock(*Chat, AnnIndex);
	FGeometry Geometry;
	if (!TestTrue(TEXT("the speech line is shown bracketed and laid out"), AnnLine != nullptr &&
		Chat->GetLineGeometry(AnnIndex, Geometry)))
	{
		return false;
	}
	TestTrue(TEXT("the system and emote lines show no brackets"), FindShown(*Chat, TEXT("Welcome to Asheron's Call!")) != INDEX_NONE &&
		FindShown(*Chat, TEXT("+Rethree waves.")) != INDEX_NONE);
	FVector2D OnAnn = FVector2D::ZeroVector;
	TestTrue(TEXT("the bracketed name has a press point"), Chat->GetSpeakerPressPoint(*AnnLine, OnAnn));

	// Each bracket is on the name: the click and hover target is the whole bracketed span.
	const FString Text = AnnLine->GetText().ToString();
	const float Width = static_cast<float>(Geometry.GetLocalSize().X);
	const double RowY = Geometry.AbsoluteToLocal(OnAnn).Y;
	AcChatNameHit::FExtent Open;
	AcChatNameHit::FExtent Close;
	if (!TestTrue(TEXT("the brackets measure"), AcChatNameHit::MeasureName(Text, 0, 1, AnnLine->GetFont(), Width, Open) &&
		AcChatNameHit::MeasureName(Text, 4, 1, AnnLine->GetFont(), Width, Close)))
	{
		return false;
	}
	const FVector2D OnOpen(Geometry.LocalToAbsolute(FVector2D((Open.Left + Open.Right) * 0.5f, RowY)));
	const FVector2D OnClose(Geometry.LocalToAbsolute(FVector2D((Close.Left + Close.Right) * 0.5f, RowY)));
	const FVector2D PastClose(Geometry.LocalToAbsolute(FVector2D(Close.Right + 1.0f, RowY)));
	TestEqual(TEXT("the opening bracket is on the name"), Chat->FindSpeakerAt(OnOpen), AnnIndex);
	TestEqual(TEXT("and the closing one"), Chat->FindSpeakerAt(OnClose), AnnIndex);
	TestEqual(TEXT("the colon after it is not"), Chat->FindSpeakerAt(PastClose), static_cast<int32>(INDEX_NONE));
	const FCursorReply OverClose = Chat->NativeOnCursorQuery(Chat->GetCachedGeometry(), Pointer(OnClose, EKeys::Invalid, false));
	TestTrue(TEXT("the hand shows over the closing bracket"), OverClose.IsEventHandled() &&
		OverClose.GetCursorType() == EMouseCursor::Hand);

	// A click on a bracket targets the bare name.
	ClearEntry(*Chat);
	TestTrue(TEXT("a left click on the opening bracket is the window's"), Click(*Chat, OnOpen, EKeys::LeftMouseButton));
	TestEqual(TEXT("and starts a tell to the bare name"), EntryText(*Chat), FString(TEXT("/tell Ann, ")));
	ClearEntry(*Chat);
	UAcUiContextMenu* NameMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatNameMenu")));
	TestTrue(TEXT("a right click on the closing bracket"), NameMenu != nullptr && Click(*Chat, OnClose, EKeys::RightMouseButton) &&
		NameMenu->IsOpen());
	const FAcUiMenuItem* Tell = NameMenu != nullptr ? FindItem(*NameMenu, TEXT("Tell")) : nullptr;
	if (TestNotNull(TEXT("opens the name's menu with Tell"), Tell))
	{
		NameMenu->OnItemChosen().Broadcast(*NameMenu, Tell->Payload);
		TestEqual(TEXT("whose Tell goes to the bare name"), EntryText(*Chat), FString(TEXT("/tell Ann, ")));
		NameMenu->Close();
	}
	TestTrue(TEXT("the log behind the window keeps the bare words"),
		Fixture.Domain->GetChatLog().GetLines().Last().Line == TEXT("Ann: Well met, traveler."));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameHitUnitTest,
	"Mattekar.UI.Chat.Names.HitUnit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameHitUnitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcChatNameHit::IsOnName;
	TestTrue(TEXT("inside the name"), IsOnName(FVector2D(10.0, 5.0), 0.0f, 30.0f, 16.0f));
	TestTrue(TEXT("its left edge is on it"), IsOnName(FVector2D(0.0, 0.0), 0.0f, 30.0f, 16.0f));
	TestFalse(TEXT("its right edge is past it"), IsOnName(FVector2D(30.0, 5.0), 0.0f, 30.0f, 16.0f));
	TestFalse(TEXT("left of it"), IsOnName(FVector2D(-1.0, 5.0), 0.0f, 30.0f, 16.0f));
	TestFalse(TEXT("on the second row"), IsOnName(FVector2D(10.0, 16.0), 0.0f, 30.0f, 16.0f));
	TestFalse(TEXT("above the line"), IsOnName(FVector2D(10.0, -0.5), 0.0f, 30.0f, 16.0f));
	TestFalse(TEXT("an empty name is never hit"), IsOnName(FVector2D(0.0, 5.0), 0.0f, 0.0f, 16.0f));
	TestFalse(TEXT("nor a row with no height"), IsOnName(FVector2D(5.0, 0.0), 0.0f, 30.0f, 0.0f));
	TestTrue(TEXT("a name further along its row"), IsOnName(FVector2D(45.0, 5.0), 40.0f, 60.0f, 16.0f) &&
		!IsOnName(FVector2D(35.0, 5.0), 40.0f, 60.0f, 16.0f));
	return true;
}

// A left press and release on the name: the entry reads "/tell Ann, ". Off the name: nothing. A right click on
// the name: its menu (Tell; Select off at id 0, on for a nearby speaker, off with "Not nearby." otherwise).
// A right click elsewhere on the log: the log's menu. A system line's text is no name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameClicksTest,
	"Mattekar.UI.Chat.Names.Clicks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameClicksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat name checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	FAcUiSystemMessage System;
	System.Text = TEXT("Welcome to Asheron's Call!");
	Fixture.Model->OnSystemMessage.Broadcast(System);
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler."), 0));
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Bo"), TEXT("Over here."), AnnIid + 1));
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Cy"), TEXT("Far away."), AnnIid + 2));
	Fixture.Settle(Chat);
	Fixture.Domain->SetNearbyForTesting([](uint32 Iid) { return Iid == AnnIid + 1; });

	const int32 SystemIndex = FindShown(*Chat, TEXT("Welcome"));
	const int32 AnnIndex = FindShown(*Chat, TEXT("[Ann]: "));
	const int32 BoIndex = FindShown(*Chat, TEXT("[Bo]: "));
	const int32 CyIndex = FindShown(*Chat, TEXT("[Cy]: "));
	UTextBlock* AnnLine = LineBlock(*Chat, AnnIndex);
	UAcUiContextMenu* NameMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatNameMenu")));
	UAcUiContextMenu* LogMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatLogMenu")));
	if (!TestTrue(TEXT("the lines and the menus"), SystemIndex != INDEX_NONE && AnnIndex != INDEX_NONE &&
		BoIndex != INDEX_NONE && CyIndex != INDEX_NONE && AnnLine != nullptr && NameMenu != nullptr && LogMenu != nullptr))
	{
		return false;
	}
	FVector2D OnAnn = FVector2D::ZeroVector;
	if (!TestTrue(TEXT("Ann's name has a press point"), Chat->GetSpeakerPressPoint(*AnnLine, OnAnn)))
	{
		return false;
	}
	TestEqual(TEXT("which is on her line's name"), Chat->FindSpeakerAt(OnAnn), AnnIndex);
	FVector2D OnSystem = FVector2D::ZeroVector;
	TestFalse(TEXT("a system line shows no name"), Chat->GetSpeakerPressPoint(*LineBlock(*Chat, SystemIndex), OnSystem));
	const FGeometry& AnnGeometry = AnnLine->GetCachedGeometry();
	const FVector2D OffAnn(AnnGeometry.LocalToAbsolute(FVector2D(AnnGeometry.GetLocalSize().X * 0.8,
		AnnGeometry.AbsoluteToLocal(OnAnn).Y)));
	TestEqual(TEXT("her message's words are not her name"), Chat->FindSpeakerAt(OffAnn), static_cast<int32>(INDEX_NONE));

	// Left: on the name a tell, off it nothing.
	ClearEntry(*Chat);
	TestTrue(TEXT("a left press and release on the name are the window's"), Click(*Chat, OnAnn, EKeys::LeftMouseButton));
	TestEqual(TEXT("and start a tell to her"), EntryText(*Chat), FString(TEXT("/tell Ann, ")));
	ClearEntry(*Chat);
	Click(*Chat, OffAnn, EKeys::LeftMouseButton);
	TestEqual(TEXT("a click off the name does nothing"), EntryText(*Chat), FString());
	TestFalse(TEXT("and opens no menu"), NameMenu->IsOpen() || LogMenu->IsOpen());
	// A press on the name released off it starts nothing.
	Chat->NativeOnMouseButtonDown(Chat->GetCachedGeometry(), Pointer(OnAnn, EKeys::LeftMouseButton, true));
	Chat->NativeOnMouseButtonUp(Chat->GetCachedGeometry(), Pointer(OffAnn, EKeys::LeftMouseButton, false));
	TestEqual(TEXT("a press released off the name starts no tell"), EntryText(*Chat), FString());

	// Right: on the name its menu; Select needs an id and a nearby speaker.
	TestTrue(TEXT("a right click on the name is the window's"), Click(*Chat, OnAnn, EKeys::RightMouseButton));
	TestTrue(TEXT("and opens the name's menu, not the log's"), NameMenu->IsOpen() && !LogMenu->IsOpen());
	const FAcUiMenuItem* Tell = FindItem(*NameMenu, TEXT("Tell"));
	const FAcUiMenuItem* Select = FindItem(*NameMenu, TEXT("Select"));
	if (!TestTrue(TEXT("Tell, Select and Copy line"), NameMenu->GetItems().Num() == 3 && Tell != nullptr && Select != nullptr &&
		FindItem(*NameMenu, TEXT("CopyLine")) != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("Tell is on"), Tell->bEnabled);
	TestTrue(TEXT("Select is off at id 0 (Select(0) deselects), saying why"), !Select->bEnabled && !Select->DisabledReason.IsEmpty());
	NameMenu->OnItemChosen().Broadcast(*NameMenu, Tell->Payload);
	TestEqual(TEXT("its Tell starts a tell"), EntryText(*Chat), FString(TEXT("/tell Ann, ")));
	NameMenu->Close();

	FVector2D OnBo = FVector2D::ZeroVector;
	TestTrue(TEXT("Bo's name"), Chat->GetSpeakerPressPoint(*LineBlock(*Chat, BoIndex), OnBo));
	Click(*Chat, OnBo, EKeys::RightMouseButton);
	Select = FindItem(*NameMenu, TEXT("Select"));
	TestTrue(TEXT("a nearby speaker's Select is on"), NameMenu->IsOpen() && Select != nullptr && Select->bEnabled);
	NameMenu->Close();
	FVector2D OnCy = FVector2D::ZeroVector;
	TestTrue(TEXT("Cy's name"), Chat->GetSpeakerPressPoint(*LineBlock(*Chat, CyIndex), OnCy));
	Click(*Chat, OnCy, EKeys::RightMouseButton);
	Select = FindItem(*NameMenu, TEXT("Select"));
	TestTrue(TEXT("one not nearby is off: Not nearby."), Select != nullptr && !Select->bEnabled &&
		Select->DisabledReason.ToString() == TEXT("Not nearby."));
	NameMenu->Close();
	TestFalse(TEXT("SelectSpeaker refuses id 0"), Fixture.Domain->SelectSpeaker(0));
	TestFalse(TEXT("and one not nearby"), Fixture.Domain->SelectSpeaker(AnnIid + 2));
	TestTrue(TEXT("and sends for one nearby"), Fixture.Domain->SelectSpeaker(AnnIid + 1));

	// A right press carried off the window is abandoned: its later release over the log opens nothing.
	Chat->NativeOnMouseButtonDown(Chat->GetCachedGeometry(), Pointer(OnAnn, EKeys::RightMouseButton, true));
	Chat->NativeOnMouseLeave(Pointer(OnAnn, EKeys::RightMouseButton, true));
	Chat->NativeOnMouseButtonUp(Chat->GetCachedGeometry(), Pointer(OnAnn, EKeys::RightMouseButton, false));
	TestFalse(TEXT("a right press that left the window opens no menu"), NameMenu->IsOpen() || LogMenu->IsOpen());

	// Right off the name: the log's menu, as before.
	TestTrue(TEXT("a right click off the name"), Click(*Chat, OffAnn, EKeys::RightMouseButton));
	TestTrue(TEXT("opens the log's menu"), LogMenu->IsOpen() && !NameMenu->IsOpen());
	LogMenu->Close();
	return true;
}

// Copying from the log: a right-click on a line offers Copy line (the log's menu, or the name's on a speaker's
// name), which copies that line as it showed when the menu opened; Copy all lines copies the tab's lines;
// a right-click off every line offers Copy all lines alone, off on an empty tab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatCopyTest,
	"Mattekar.UI.Chat.Copy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatCopyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat copy checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	UAcUiContextMenu* NameMenu = Chat != nullptr ? Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatNameMenu"))) : nullptr;
	UAcUiContextMenu* LogMenu = Chat != nullptr ? Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatLogMenu"))) : nullptr;
	if (!TestTrue(TEXT("Chat and its menus"), Chat != nullptr && NameMenu != nullptr && LogMenu != nullptr))
	{
		return false;
	}
	FString Copied;
	Chat->SetClipboardForTesting([&Copied](const FString& Text) { Copied = Text; });
	const auto Choose = [](UAcUiContextMenu& Menu, const TCHAR* Key)
	{
		const FAcUiMenuItem* Item = FindItem(Menu, Key);
		if (Item == nullptr || !Item->bEnabled)
		{
			return false;
		}
		Menu.OnItemChosen().Broadcast(Menu, Item->Payload);
		return true;
	};

	// An empty tab: nothing to copy.
	UScrollBox* Log = Cast<UScrollBox>(Chat->WidgetTree->FindWidget(TEXT("ChatScroll")));
	if (!TestNotNull(TEXT("the log"), Log))
	{
		return false;
	}
	const FGeometry& LogGeometry = Log->GetCachedGeometry();
	const FVector2D LogTop(LogGeometry.LocalToAbsolute(FVector2D(LogGeometry.GetLocalSize().X * 0.5, 2.0)));
	TestEqual(TEXT("the tab starts empty"), Chat->GetShownLineCount(), 0);
	Chat->OpenLogMenu(LogTop);
	const FAcUiMenuItem* EmptyCopyAll = FindItem(*LogMenu, TEXT("CopyAll"));
	TestTrue(TEXT("an empty tab offers no Copy line"), FindItem(*LogMenu, TEXT("CopyLine")) == nullptr);
	TestTrue(TEXT("and its Copy all lines is off, saying why"), EmptyCopyAll != nullptr && !EmptyCopyAll->bEnabled &&
		!EmptyCopyAll->DisabledReason.IsEmpty());
	LogMenu->Close();

	FAcUiSystemMessage System;
	System.Text = TEXT("Welcome to Asheron's Call!");
	Fixture.Model->OnSystemMessage.Broadcast(System);
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler."), 0));
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Bo"), TEXT("Over here."), AnnIid + 1));
	Fixture.Settle(Chat);
	const int32 AnnIndex = FindShown(*Chat, TEXT("[Ann]: "));
	UTextBlock* AnnLine = LineBlock(*Chat, AnnIndex);
	FVector2D OnAnn = FVector2D::ZeroVector;
	if (!TestTrue(TEXT("Ann's line and name"), AnnLine != nullptr && Chat->GetSpeakerPressPoint(*AnnLine, OnAnn)))
	{
		return false;
	}
	FString AnnText;
	FLinearColor Color;
	Chat->GetShownLine(AnnIndex, AnnText, Color);
	const FGeometry& AnnGeometry = AnnLine->GetCachedGeometry();
	const FVector2D OnAnnWords(AnnGeometry.LocalToAbsolute(FVector2D(AnnGeometry.GetLocalSize().X * 0.8,
		AnnGeometry.AbsoluteToLocal(OnAnn).Y)));
	TestEqual(TEXT("a point on her words is on her line"), Chat->FindLineAt(OnAnnWords), AnnIndex);

	// On her words: the log's menu, Copy line copying her line as shown, even after a line arrives.
	Click(*Chat, OnAnnWords, EKeys::RightMouseButton);
	TestTrue(TEXT("a right click on a line opens the log's menu"), LogMenu->IsOpen());
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Cy"), TEXT("Late arrival."), 0));
	Fixture.Settle(Chat);
	TestTrue(TEXT("with Copy line"), Choose(*LogMenu, TEXT("CopyLine")));
	TestEqual(TEXT("which copies her line as shown"), Copied, AnnText);
	TestEqual(TEXT("bracketed name and all"), Copied, FString(TEXT("[Ann]: Well met, traveler.")));

	// Copy all lines: the tab's lines in order.
	Copied.Reset();
	TestTrue(TEXT("Copy all lines"), Choose(*LogMenu, TEXT("CopyAll")));
	TestEqual(TEXT("copies every shown line"), Copied, Chat->GetShownLogText());
	TestTrue(TEXT("each on its own line, oldest first"), Copied.Contains(TEXT("[Ann]: Well met, traveler.\n[Bo]: Over here.")) &&
		Copied.EndsWith(TEXT("[Cy]: Late arrival.")));
	LogMenu->Close();

	// On her name (found again: Cy's line may have moved the log): the name's menu, whose Copy line copies her line too.
	Copied.Reset();
	TestTrue(TEXT("Ann's name after Cy's line"), Chat->GetSpeakerPressPoint(*AnnLine, OnAnn));
	Click(*Chat, OnAnn, EKeys::RightMouseButton);
	TestTrue(TEXT("a right click on the name opens the name's menu"), NameMenu->IsOpen());
	TestTrue(TEXT("with Copy line"), Choose(*NameMenu, TEXT("CopyLine")));
	TestEqual(TEXT("which copies her line"), Copied, AnnText);
	NameMenu->Close();

	// Off every line (below the last): Copy all lines alone.
	const FVector2D LogBottom(LogGeometry.LocalToAbsolute(FVector2D(LogGeometry.GetLocalSize().X * 0.5,
		LogGeometry.GetLocalSize().Y - 2.0)));
	TestEqual(TEXT("four short lines leave room below them"), Chat->FindLineAt(LogBottom), static_cast<int32>(INDEX_NONE));
	Chat->OpenLogMenu(LogBottom);
	const FAcUiMenuItem* CopyAll = FindItem(*LogMenu, TEXT("CopyAll"));
	TestTrue(TEXT("off every line there is no Copy line"), FindItem(*LogMenu, TEXT("CopyLine")) == nullptr);
	TestTrue(TEXT("but Copy all lines is on"), CopyAll != nullptr && CopyAll->bEnabled);
	LogMenu->Close();
	return true;
}

// #2261 (protocol v120): a room line's speaker carries the real sender id (the bridge reads it from retail's
// OnSendToRoom when the link carries 0), so its name's menu has Select on for a nearby speaker and choosing it
// selects that id; a room line with id 0 (the hook off) keeps Select off, saying why.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameRoomSelectTest,
	"Mattekar.UI.Chat.Names.RoomSelect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameRoomSelectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat room-speaker checks are skipped"));
		return true;
	}
	constexpr uint32 RethreeIid = 0x50000016u;
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	FAcUiSystemMessage General;
	General.Text = TEXT("[General] +Rethree says, \"hi\"");
	General.ChatType = 0x1B;
	General.SpeakerStart = 10;
	General.SpeakerLength = 8;
	General.SpeakerName = TEXT("+Rethree");
	General.SpeakerIid = RethreeIid;
	Fixture.Model->OnSystemMessage.Broadcast(General);
	FAcUiSystemMessage Trade = General;
	Trade.Text = TEXT("[Trade] +Rethree says, \"wts\"");
	Trade.ChatType = 0x1C;
	Trade.SpeakerStart = 8;
	Trade.SpeakerIid = 0;
	Fixture.Model->OnSystemMessage.Broadcast(Trade);
	Fixture.Settle(Chat);
	Fixture.Domain->SetNearbyForTesting([](uint32 Iid) { return Iid == RethreeIid; });

	const int32 GeneralIndex = FindShown(*Chat, TEXT("[General] [+Rethree]"));
	const int32 TradeIndex = FindShown(*Chat, TEXT("[Trade] [+Rethree]"));
	UAcUiContextMenu* NameMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatNameMenu")));
	FVector2D OnGeneral = FVector2D::ZeroVector;
	FVector2D OnTrade = FVector2D::ZeroVector;
	if (!TestTrue(TEXT("both room lines show their speaker's name"), GeneralIndex != INDEX_NONE && TradeIndex != INDEX_NONE &&
		NameMenu != nullptr && Chat->GetSpeakerPressPoint(*LineBlock(*Chat, GeneralIndex), OnGeneral) &&
		Chat->GetSpeakerPressPoint(*LineBlock(*Chat, TradeIndex), OnTrade)))
	{
		return false;
	}

	TestTrue(TEXT("a right click on the General speaker"), Click(*Chat, OnGeneral, EKeys::RightMouseButton));
	const FAcUiMenuItem* Select = FindItem(*NameMenu, TEXT("Select"));
	if (!TestTrue(TEXT("opens the name's menu with Select on for the real, nearby sender id"),
		NameMenu->IsOpen() && Select != nullptr && Select->bEnabled))
	{
		return false;
	}
	TestTrue(TEXT("and the domain selects that id"), Fixture.Domain->SelectSpeaker(RethreeIid));
	NameMenu->OnItemChosen().Broadcast(*NameMenu, Select->Payload);
	NameMenu->Close();

	Click(*Chat, OnTrade, EKeys::RightMouseButton);
	Select = FindItem(*NameMenu, TEXT("Select"));
	TestTrue(TEXT("a room line with id 0 keeps Select off, saying why"), NameMenu->IsOpen() && Select != nullptr &&
		!Select->bEnabled && !Select->DisabledReason.IsEmpty());
	NameMenu->Close();
	return true;
}

// #2330 (protocol v124): an emote line's actor and a sent tell's recipient act like a speaker's name. The bridge
// publishes the emote's actor (the leading name, with the id retail's emote handler was handed); the log finds a
// sent tell's recipient in "You tell X, ..." itself (no id). Each shows bracketed, a left click starts a tell to
// the bare name, and the rest of the line keeps the game's words. "You" never acts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameEmoteAndSentTellTest,
	"Mattekar.UI.Chat.Names.EmoteAndSentTell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameEmoteAndSentTellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	constexpr uint32 RethreeIid = 0x50000016u;
	FAcUiSystemMessage Emote;
	Emote.Text = TEXT("+Rethree waves at the bracket check");
	Emote.ChatType = 0x0C;
	Emote.SpeakerStart = 0;
	Emote.SpeakerLength = 8;
	Emote.SpeakerName = TEXT("+Rethree");
	Emote.SpeakerIid = RethreeIid;
	FAcUiSystemMessage SentTell;
	SentTell.Text = TEXT("You tell +Retwo, \"hi there, friend\"");
	SentTell.ChatType = 0x04;

	FAcChatLog Log;
	Log.AddSystem(Emote);
	const FAcChatLogLine Emoted = Log.GetLines().Last();
	TestTrue(TEXT("an emote's actor is its speaker, with the actor's id"), Emoted.Kind == EAcChatKind::Emote &&
		Emoted.HasSpeaker() && Emoted.Line.Mid(Emoted.SpeakerStart, Emoted.SpeakerLength) == TEXT("+Rethree") &&
		Emoted.SpeakerIid == RethreeIid && Emoted.SpeakerName == TEXT("+Rethree"));
	TestEqual(TEXT("shown bracketed, the rest of the line as the game wrote it"), Emoted.WithBracketedSpeaker().Line,
		FString(TEXT("[+Rethree] waves at the bracket check")));

	Log.AddSystem(SentTell);
	const FAcChatLogLine Told = Log.GetLines().Last();
	TestTrue(TEXT("a sent tell's recipient is its speaker, with no id"), Told.Kind == EAcChatKind::Tell &&
		Told.HasSpeaker() && Told.Line.Mid(Told.SpeakerStart, Told.SpeakerLength) == TEXT("+Retwo") &&
		Told.SpeakerIid == 0u && Told.SpeakerName == TEXT("+Retwo"));
	TestEqual(TEXT("shown bracketed, with You and the message (its own comma too) unchanged"),
		Told.WithBracketedSpeaker().Line, FString(TEXT("You tell [+Retwo], \"hi there, friend\"")));
	TestEqual(TEXT("the log keeps the game's words"), Told.Line, SentTell.Text);
	FAcUiSystemMessage Spaced = SentTell;
	Spaced.Text = TEXT("You tell Big Bo, \"hi\"");
	Log.AddSystem(Spaced);
	TestTrue(TEXT("a name with a space is whole"), Log.GetLines().Last().SpeakerName == TEXT("Big Bo"));

	for (const TCHAR* Odd : {TEXT("You tell , \"hi\""), TEXT("You tell Ann \"hi\""), TEXT("You tell  Ann, \"hi\""), TEXT("Ann tells you, \"hi\"")})
	{
		FAcUiSystemMessage Other = SentTell;
		Other.Text = Odd;
		Log.AddSystem(Other);
		TestFalse(FString::Printf(TEXT("no name in a sent tell shaped '%s'"), Odd), Log.GetLines().Last().HasSpeaker());
	}
	FAcUiSystemMessage NotTell = SentTell;
	NotTell.ChatType = 0x00;
	Log.AddSystem(NotTell);
	TestFalse(TEXT("nor in the same words on another chat type"), Log.GetLines().Last().HasSpeaker());

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the emote and sent-tell click checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	Fixture.Model->OnSystemMessage.Broadcast(Emote);
	Fixture.Model->OnSystemMessage.Broadcast(SentTell);
	Fixture.Settle(Chat);
	Fixture.Domain->SetNearbyForTesting([](uint32 Iid) { return Iid == RethreeIid; });
	const int32 EmoteIndex = FindShown(*Chat, TEXT("[+Rethree] waves at the bracket check"));
	const int32 TellIndex = FindShown(*Chat, TEXT("You tell [+Retwo], \"hi there, friend\""));
	UAcUiContextMenu* NameMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatNameMenu")));
	FVector2D OnEmote = FVector2D::ZeroVector;
	FVector2D OnTell = FVector2D::ZeroVector;
	if (!TestTrue(TEXT("both lines are shown bracketed with a press point on the name"), EmoteIndex != INDEX_NONE &&
		TellIndex != INDEX_NONE && NameMenu != nullptr && Chat->GetSpeakerPressPoint(*LineBlock(*Chat, EmoteIndex), OnEmote) &&
		Chat->GetSpeakerPressPoint(*LineBlock(*Chat, TellIndex), OnTell)))
	{
		return false;
	}
	TestEqual(TEXT("the emote's press point is on its line"), Chat->FindSpeakerAt(OnEmote), EmoteIndex);
	TestEqual(TEXT("the sent tell's press point is on its line"), Chat->FindSpeakerAt(OnTell), TellIndex);
	FGeometry TellGeometry;
	TestTrue(TEXT("the sent tell is laid out"), Chat->GetLineGeometry(TellIndex, TellGeometry));
	const FVector2D OnYou(TellGeometry.LocalToAbsolute(FVector2D(2.0, TellGeometry.AbsoluteToLocal(OnTell).Y)));
	TestEqual(TEXT("You is not a name"), Chat->FindSpeakerAt(OnYou), static_cast<int32>(INDEX_NONE));

	ClearEntry(*Chat);
	TestTrue(TEXT("a left click on the emote's actor is the window's"), Click(*Chat, OnEmote, EKeys::LeftMouseButton));
	TestEqual(TEXT("and starts a tell to the bare name"), EntryText(*Chat), FString(TEXT("/tell +Rethree, ")));
	ClearEntry(*Chat);
	TestTrue(TEXT("a left click on the recipient is the window's"), Click(*Chat, OnTell, EKeys::LeftMouseButton));
	TestEqual(TEXT("and starts a tell to them"), EntryText(*Chat), FString(TEXT("/tell +Retwo, ")));
	ClearEntry(*Chat);
	Click(*Chat, OnYou, EKeys::LeftMouseButton);
	TestEqual(TEXT("a click on You starts nothing"), EntryText(*Chat), FString());

	Click(*Chat, OnEmote, EKeys::RightMouseButton);
	const FAcUiMenuItem* Select = FindItem(*NameMenu, TEXT("Select"));
	TestTrue(TEXT("the emote actor's menu has Select on for the nearby actor id"), NameMenu->IsOpen() && Select != nullptr &&
		Select->bEnabled);
	NameMenu->Close();
	Click(*Chat, OnTell, EKeys::RightMouseButton);
	Select = FindItem(*NameMenu, TEXT("Select"));
	const FAcUiMenuItem* Tell = FindItem(*NameMenu, TEXT("Tell"));
	TestTrue(TEXT("the recipient's menu has Tell on and Select off (no id), saying why"), NameMenu->IsOpen() &&
		Tell != nullptr && Tell->bEnabled && Select != nullptr && !Select->bEnabled && !Select->DisabledReason.IsEmpty());
	NameMenu->Close();
	return true;
}

// A detached window showing speech while every tab on the Chat window shows combat only: there is no entry for
// a tell, so its name's menu has Tell off with its reason (Select still works), a left click does nothing, and
// ac_ui refuses the left click (not_clickable) but plans the right one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameNoTellTabTest,
	"Mattekar.UI.Chat.Names.NoTellTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameNoTellTabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat name checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;
	const FString Added = Domain.AddTab();
	if (!TestFalse(TEXT("a new tab (showing chat)"), Added.IsEmpty()) ||
		!TestTrue(TEXT("pops out into its own window"), Domain.DetachTab(Added, nullptr)))
	{
		return false;
	}
	bool bCombatOnly = Domain.SetTabFilter(AcChatTabs::MainTabId, EAcChatKind::CombatOutgoing, true);
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		if (FCString::Strcmp(AcChatTabs::GroupFor(Kind), AcChatTabs::ChatGroupKey) == 0 &&
			AcChatTabs::Selects(Domain.FindTab(AcChatTabs::MainTabId)->Filters, Kind))
		{
			bCombatOnly &= Domain.SetTabFilter(AcChatTabs::MainTabId, Kind, false);
		}
	}
	TestTrue(TEXT("the Chat window shows combat only"), bCombatOnly && !Domain.CanBeginTell());
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler."), AnnIid));
	Domain.SetNearbyForTesting([](uint32 Iid) { return Iid == AnnIid; });
	UAcChatWidget* Window = Domain.FindTabWindow(Added);
	if (!TestNotNull(TEXT("the tab's window"), Window))
	{
		return false;
	}
	Fixture.Settle(Window);
	const int32 AnnIndex = FindShown(*Window, TEXT("[Ann]: "));
	UTextBlock* AnnLine = LineBlock(*Window, AnnIndex);
	UAcUiContextMenu* NameMenu = Cast<UAcUiContextMenu>(Window->WidgetTree->FindWidget(TEXT("ChatNameMenu")));
	FVector2D OnAnn = FVector2D::ZeroVector;
	if (!TestTrue(TEXT("the window shows Ann's name"), AnnLine != nullptr && NameMenu != nullptr &&
		Window->GetSpeakerPressPoint(*AnnLine, OnAnn)))
	{
		return false;
	}
	TestFalse(TEXT("names do not act for a left click"), Window->AreNamesActionable());
	Click(*Window, OnAnn, EKeys::LeftMouseButton);
	TestEqual(TEXT("so a left click starts no tell"), EntryText(*Fixture.Chat()), FString());
	Click(*Window, OnAnn, EKeys::RightMouseButton);
	const FAcUiMenuItem* Tell = FindItem(*NameMenu, TEXT("Tell"));
	const FAcUiMenuItem* Select = FindItem(*NameMenu, TEXT("Select"));
	TestTrue(TEXT("the right click opens the name's menu"), NameMenu->IsOpen() && Tell != nullptr && Select != nullptr);
	TestTrue(TEXT("with Tell off, saying why"), Tell != nullptr && !Tell->bEnabled && !Tell->DisabledReason.IsEmpty());
	TestTrue(TEXT("and Select on for a nearby speaker"), Select != nullptr && Select->bEnabled);
	NameMenu->Close();

	AcUiPointer::FRequest Request;
	Request.WidgetName = TEXT("ChatLogLineLast");
	AcUiPointer::FPlan Plan;
	const TCHAR* Refusal = AcUiPointer::PlanRequest(*Window, Request, Plan);
	TestEqual(TEXT("ac_ui refuses the left click"), FString(Refusal ? Refusal : TEXT("")), FString(TEXT("not_clickable")));
	Request.Button = AcUiPointer::EButton::Right;
	TestNull(TEXT("but plans the right click"), AcUiPointer::PlanRequest(*Window, Request, Plan));
	return true;
}

// The bracketed name's extent ("[Ann]", #2319) follows the line's font at Text Scale 1.0 and 1.5 (measured in the font it is drawn in),
// a point past its end is off it at both, a name too wide for its row is not actionable, and ac_ui's click
// plan aims at the name (a line with none is not_clickable).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNameTextScaleTest,
	"Mattekar.UI.Chat.Names.TextScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNameTextScaleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat name measure checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	FAcUiSystemMessage System;
	System.Text = TEXT("Welcome to Asheron's Call!");
	Fixture.Model->OnSystemMessage.Broadcast(System);
	// Enough lines that the log scrolls: a line it culls keeps the place it was last painted at, which a
	// Text Scale change leaves over the newest lines (the hit arranges each line's place afresh).
	for (int32 Filler = 0; Filler < 30; ++Filler)
	{
		System.Text = FString::Printf(TEXT("Filler line %d."), Filler);
		Fixture.Model->OnSystemMessage.Broadcast(System);
	}
	System.Text = TEXT("Welcome to Asheron's Call!");
	Fixture.Model->OnSystemMessage.Broadcast(System);
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler."), 0));
	float Widths[2] = {0.0f, 0.0f};
	int32 Pass = 0;
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		Fixture.Settle(Chat);
		const FString Case = FString::Printf(TEXT("Text Scale %.1f"), Scale);
		const int32 AnnIndex = FindShown(*Chat, TEXT("[Ann]: "));
		UTextBlock* AnnLine = LineBlock(*Chat, AnnIndex);
		FVector2D OnAnn = FVector2D::ZeroVector;
		if (!TestTrue(Case + TEXT(": Ann's name has a press point"), AnnLine != nullptr && Chat->GetSpeakerPressPoint(*AnnLine, OnAnn)))
		{
			return false;
		}
		AcChatNameHit::FExtent Extent;
		FGeometry Geometry;
		TestTrue(Case + TEXT(": the line is laid out"), Chat->GetLineGeometry(AnnIndex, Geometry));
		const float Width = static_cast<float>(Geometry.GetLocalSize().X);
		TestTrue(Case + TEXT(": measured in the line's font"),
			AcChatNameHit::MeasureName(AnnLine->GetText().ToString(), 0, 5, AnnLine->GetFont(), Width, Extent));
		Widths[Pass++] = Extent.Right - Extent.Left;
		const double RowY = Geometry.AbsoluteToLocal(OnAnn).Y;
		TestEqual(Case + TEXT(": just inside its end is on it"),
			Chat->FindSpeakerAt(FVector2D(Geometry.LocalToAbsolute(FVector2D(Extent.Right - 1.0f, RowY)))), AnnIndex);
		TestEqual(Case + TEXT(": just past its end (the colon) is off it"),
			Chat->FindSpeakerAt(FVector2D(Geometry.LocalToAbsolute(FVector2D(Extent.Right + 1.0f, RowY)))),
			static_cast<int32>(INDEX_NONE));
		TestFalse(Case + TEXT(": a name too wide for its row wraps, so it is not actionable"),
			AcChatNameHit::MeasureName(AnnLine->GetText().ToString(), 0, 5, AnnLine->GetFont(), Extent.Right * 0.5f, Extent));

		// ac_ui click: aimed at the name's centre; a line with no name is not_clickable.
		AcUiPointer::FRequest Request;
		Request.WidgetName = TEXT("ChatLogLineLast");
		AcUiPointer::FPlan Plan;
		TestNull(Case + TEXT(": ac_ui plans a click on the newest line's name"), AcUiPointer::PlanRequest(*Chat, Request, Plan));
		TestTrue(Case + TEXT(": at its centre, the window the captor"), Plan.Points.Num() == 1 && Plan.Points[0].Equals(OnAnn, 0.5) &&
			Plan.Captor.IsValid() && Plan.Captor == Chat->GetCachedWidget());
		Request.Button = AcUiPointer::EButton::Right;
		TestNull(Case + TEXT(": and a right click, routed up to the window"), AcUiPointer::PlanRequest(*Chat, Request, Plan));
		TestTrue(Case + TEXT(": no further"), Plan.CutAt == Chat->GetCachedWidget());
		Request.WidgetName = FString::Printf(TEXT("ChatLogLine%d"), FindShown(*Chat, TEXT("Welcome")));
		const TCHAR* Refusal = AcUiPointer::PlanRequest(*Chat, Request, Plan);
		TestEqual(Case + TEXT(": a system line is not_clickable"), FString(Refusal ? Refusal : TEXT("")), FString(TEXT("not_clickable")));
	}
	TestTrue(FString::Printf(TEXT("the name is wider at Text Scale 1.5 (%.1f) than at 1.0 (%.1f)"), Widths[1], Widths[0]),
		Widths[1] > Widths[0] * 1.2f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatContextMenuTextScaleTest,
	"Mattekar.UI.Chat.ContextMenus.TextScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatContextMenuTextScaleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNameTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted Chat menu checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorScale);
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
	};
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler."), 0));
	const FString PreviewDir = FPaths::ProjectSavedDir() / TEXT("UiPreviews/ChatMenus");
	IFileManager::Get().MakeDirectory(*PreviewDir, true);
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		for (const FName MenuName : {FName(TEXT("ChatNameMenu")), FName(TEXT("ChatLogMenu"))})
		{
			UAcUiContextMenu* Menu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(MenuName));
			if (!TestNotNull(*MenuName.ToString(), Menu))
			{
				return false;
			}
			double BeforeHeight = 0.0;
			for (const float Scale : {1.0f, 1.5f})
			{
				AcUiPresentation::SetTextScaleOverride(Scale);
				Fixture.Settle(Chat);
				UTextBlock* AnnLine = LineBlock(*Chat, FindShown(*Chat, TEXT("[Ann]: ")));
				FVector2D OnAnn = FVector2D::ZeroVector;
				if (!TestTrue(TEXT("Ann has a painted press point"), AnnLine && Chat->GetSpeakerPressPoint(*AnnLine, OnAnn)))
				{
					return false;
				}
				if (MenuName == FName(TEXT("ChatNameMenu")))
				{
					Click(*Chat, OnAnn, EKeys::RightMouseButton);
				}
				else
				{
					Chat->OpenLogMenu(OnAnn);
				}
				Fixture.Paint();
				UAcUiButton* Item = Menu->GetItemButton(0);
				FSlateRect Rect{};
				if (!TestTrue(TEXT("the menu and its first label are painted"), Menu->GetOpenRect(Rect) && Item && Item->GetLabelText()))
				{
					return false;
				}
				const double Height = Item->GetLabelText()->GetCachedGeometry().GetAbsoluteSize().Y;
				if (Scale == 1.0f)
				{
					BeforeHeight = Height;
					TestTrue(TEXT("the label has positive height"), BeforeHeight > 0.0);
				}
				else
				{
					const FString Case = MenuName.ToString() + (bHighContrast ? TEXT(" high") : TEXT(" normal"));
					TestTrue(Case + TEXT(": painted label grows at 1.5"), Height >= BeforeHeight * 1.4);
					AddInfo(FString::Printf(TEXT("%s: painted text height %.1f -> %.1f"), *Case, BeforeHeight, Height));
					// Save the actual painted menu for review, using only the test viewport and temporary profile.
					const FIntPoint Size(1920, 1080);
					TArray<FColor> Pixels;
					if (!TestTrue(TEXT("capture the menu"), PaintHudLayoutTestViewport(Fixture.Viewport, Size, &Pixels)))
					{
						return false;
					}
					const FIntRect Crop(FMath::Clamp(FMath::FloorToInt(Rect.Left) - 8, 0, Size.X),
						FMath::Clamp(FMath::FloorToInt(Rect.Top) - 8, 0, Size.Y),
						FMath::Clamp(FMath::CeilToInt(Rect.Right) + 8, 0, Size.X),
						FMath::Clamp(FMath::CeilToInt(Rect.Bottom) + 8, 0, Size.Y));
					TArray<FColor> Cropped;
					for (int32 Y = Crop.Min.Y; Y < Crop.Max.Y; ++Y)
					{
						for (int32 X = Crop.Min.X; X < Crop.Max.X; ++X)
						{
							FColor Pixel = Pixels[Y * Size.X + X];
							Pixel.A = 255;
							Cropped.Add(Pixel);
						}
					}
					const FString Path = PreviewDir / (Case.Replace(TEXT(" "), TEXT("-")) + TEXT("-1.5.png"));
					TestTrue(TEXT("save the menu preview"), FImageUtils::SaveImageByExtension(*Path,
						FImageView(Cropped.GetData(), Crop.Width(), Crop.Height())));
				}
				Menu->Close();
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
