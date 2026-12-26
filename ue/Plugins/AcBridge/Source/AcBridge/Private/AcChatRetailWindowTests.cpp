#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcChatRetailLayout.h"
#include "AcChatRetailSurface.h"
#include "AcChatTestFixture.h"
#include "AcCore/AcUiLayoutState.h"
#include "AcFrameContext.h"
#include "AcHudPanel.h"
#include "AcNativeUiEvent.h"
#include "AcOriginalViewRetailArt.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcUiModelTestAccess.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/EditableTextBox.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/SizeBox.h"
#include "InputCoreTypes.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Styling/WidgetStyle.h"

struct FAcChatRetailTestAccess
{
	static UAcChatRetailSurface* Surface(const UAcChatWidget& Chat) { return Chat.RetailSurface; }
	static UEditableTextBox* Entry(const UAcChatWidget& Chat) { return Chat.ChatEntry; }
	static void AppendLine(UAcChatWidget& Chat, const FAcChatLogLine& Line) { Chat.AppendRetailLine(Line); }
	static void RefreshFont(UAcChatDomain& Domain, UAcChatWidget& Chat, const TCHAR* Face)
	{
		Domain.RetailLogFontFace = Face;
		Chat.RefreshRetailLogFont();
	}
	static void ApplyHistory(UAcChatDomain& Domain, const AcRetailChatSnapshot& Snapshot) { Domain.ApplyRetailHistory(Snapshot); }
	static const FAcChatLog& Log(const UAcChatDomain& Domain) { return Domain.ChatLog; }
	static void AddSpeech(UAcChatDomain& Domain, FString Line, uint32 Sequence, int32 TextType = 2)
	{
		Domain.ChatLog.Add(EAcChatKind::Speech, MoveTemp(Line), TextType);
		Domain.AnnounceNewestLine(Sequence);
	}
	static void ReplayHistory(UAcChatWidget& Chat, IAcOriginalViewRetailWindow& Window, int32 FloatingIndex)
	{
		Chat.RebuildRetailLog(Window, FloatingIndex);
	}
	static void BindModel(UAcChatWidget& Chat, UAcUiModel& Model) { Chat.BoundModel = &Model; }
	static void ChooseTalkFocus(UAcChatWidget& Chat, int32 Row) { Chat.ChooseRetailTalkFocus(Row); }
	static bool IsTalkFocusEnabled(const UAcChatWidget& Chat, int32 Row, const UAcSocialModel* Social = nullptr)
	{
		return Chat.IsTalkFocusEnabled(Row, Social);
	}
	/** As chosen while the room was open. */
	static void KeepTalkFocus(UAcChatWidget& Chat, int32 Row) { Chat.TalkFocusChoice = Row; }
	static bool ChooseTalkFocus(UAcChatWidget& Chat, int32 Row, UAcSocialModel& Social)
	{
		return Chat.ChooseTalkFocus(Row, &Social);
	}
	static FString MakeSubmission(const UAcChatWidget& Chat, const FString& Draft, uint32* Recipient = nullptr)
	{
		uint32 Ignored = 0;
		return Chat.MakeChatSubmission(Draft, Recipient ? *Recipient : Ignored);
	}
	static bool Submit(UAcChatWidget& Chat, UEditableTextBox& Entry, const FString& Draft)
	{
		return Chat.SubmitChatEntry(Entry, FText::FromString(Draft));
	}
	static void SetFloating(UAcChatWidget& Chat, UAcChatRetailSurface& Surface)
	{
		Chat.RetailFloatingSurfaces.SetNum(AcChatRetail::FloatingCount);
		Chat.RetailFloatingSurfaces[0] = &Surface;
		Chat.RetailFloatingScroll.SetNum(AcChatRetail::FloatingCount);
		Chat.RetailFloatingHistories.Reset();
		for (int32 Index = 0; Index < AcChatRetail::FloatingCount; ++Index)
		{
			Chat.RetailFloatingHistories.Emplace(100);
		}
	}
	static void HostFloatingWindows(UAcChatWidget& Chat, UAcRetailUiDomain& Host)
	{
		Chat.RetailHostedOn = &Host;
		Chat.SyncRetailFloatingWindows();
	}
	static UAcChatRetailSurface* FloatingSurface(const UAcChatWidget& Chat, int32 Index)
	{
		return Chat.RetailFloatingSurfaces[Index];
	}
	static bool Shows(const UAcChatDomain& Domain, const FAcChatLogLine& Line, int32 Index)
	{
		return Domain.IsRetailLineVisible(Line, Index);
	}
	static int32 CountTab(const UAcChatDomain& Domain, const FString& Tab)
	{
		const TArray<FString> Filters{TEXT("chat")};
		return Domain.SelectChatLines(Tab, Filters).Num();
	}
	static bool HasHistory(const UAcChatDomain& Domain, int32 Index)
	{
		return Domain.FindRetailHistory(Index) != nullptr;
	}
	static void SetUpFloatingHistories(UAcChatWidget& Chat)
	{
		FAcChatHistory& Speech = Chat.RetailFloatingHistories.Emplace_GetRef();
		Speech.Record(TEXT("first speech"));
		Speech.Record(TEXT("latest speech"));
		Chat.RetailFloatingHistories.Emplace_GetRef().Record(TEXT("allegiance"));
	}
};

struct FAcChatRetailSurfaceTestAccess
{
	static void MirrorEntry(UAcChatRetailSurface& Surface) { Surface.MirrorEntry(0.0); }
	static float GetOpacity(const UAcChatRetailSurface& Surface) { return Surface.WindowImage->GetRenderOpacity(); }
	static void UpdateOpacity(UAcChatRetailSurface& Surface, bool bActive) { Surface.UpdateOpacity(bActive); }
	static UEditableTextBox* FloatingEntry(UAcChatRetailSurface& Surface)
	{
		return Cast<UEditableTextBox>(Surface.AdoptedEntry);
	}
	static void ClickLog(UAcChatRetailSurface& Surface, const FVector2D& Pixel = FVector2D(0.0, 1.0))
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(100.0, 40.0), FSlateLayoutTransform());
		const float Scale = UWidgetLayoutLibrary::GetViewportScale(&Surface);
		const FVector2D Point = (Pixel + FVector2D(0.5, 0.5)) / Scale;
		Surface.NativeOnMouseButtonDown(Geometry, AcChatDragTests::FDragFixture::Event(Point, true));
		Surface.NativeOnMouseButtonUp(Geometry, AcChatDragTests::FDragFixture::Event(Point, false));
	}
};

namespace AcChatRetailWindowTests
{
	// A 4-high font with 2 x 2 letters and digits, plus separate line-feed and space advances.
	static AcCore::FUiFont MakeFont(uint32 Id = 0x40000002u, uint8 CellHeight = 4, uint8 AddedAdvance = 0)
	{
		TArray<uint8> Record;
		const auto Put = [&](uint32 Value, int32 Bytes)
		{
			for (int32 Index = 0; Index < Bytes; ++Index)
			{
				Record.Add(static_cast<uint8>(Value >> (8 * Index)));
			}
		};
		Put(Id, 4);
		Put(CellHeight, 4);
		Put(2, 4);
		const FString Units(TEXT("A\n 0123456789:"));
		Put(Units.Len(), 4);
		for (const TCHAR Unit : Units)
		{
			const bool bIsSpace = Unit == TEXT(' ');
			const bool bIsLineFeed = Unit == TEXT('\n');
			Put(Unit, 2);
			Put(0, 2);
			Put(0, 2);
			Put(bIsLineFeed ? CellHeight : bIsSpace ? 0 : 2, 1);
			Put(bIsLineFeed || bIsSpace ? 0 : 2, 1);
			Put(0, 1);
			Put(bIsSpace ? 2 : bIsLineFeed ? 0 : AddedAdvance, 1);
			Put(0, 1);
		}
		Put(0, 4);
		Put(0, 4);
		Put(0, 4);
		Put(0x06000010u, 4);
		Put(0, 4);
		AcCore::FUiFont Font;
		AcCore::DecodeUiFont(Record.GetData(), Record.Num(), Font);
		return Font;
	}

	static AcCore::FUiLayoutElement MakeElement(uint32 Key, uint32 Type, int32 X, int32 Y, int32 Width, int32 Height)
	{
		AcCore::FUiLayoutElement Element;
		Element.Key = Key;
		Element.Id = Key;
		Element.Type = Type;
		Element.X = X;
		Element.Y = Y;
		Element.Width = Width;
		Element.Height = Height;
		return Element;
	}

	struct FFixture
	{
		AcCore::FUiFont Font = MakeFont();
		AcCore::FUiFont CourierFont = MakeFont(0x4000001Au, 4, 2);
		AcCore::FUiSurface Atlas;

		FFixture()
		{
			Atlas.Kind = AcCore::EUiSurfaceKind::Alpha;
			Atlas.Width = 2;
			Atlas.Height = 2;
			Atlas.Alpha.assign(4, 0xFF);
		}

		FAcRetailWindowSource Source(uint32 RootKey = AcChatRetail::RootKey) const
		{
			namespace Retail = AcChatRetail;
			FAcRetailWindowSource Out;
			Out.Root = MakeElement(RootKey, 3, 0, 0, 100, 40);
			// A log two lines tall over the input line.
			Out.Root.Children.push_back(MakeElement(Retail::Log, 0x0Cu, 0, 0, 80, 8));
			Out.Root.Children.push_back(MakeElement(Retail::Entry, 0x0Cu, 0, 28, 60, 10));
			if (RootKey == Retail::RootKey)
			{
				Out.Root.Children.push_back(MakeElement(Retail::FirstFloatingButton, 1, 82, 28, 12, 10));
			}
			Out.LayoutWidth = 100;
			Out.LayoutHeight = 40;
			return Out;
		}

		AcCore::FUiPanelResources Resources() const
		{
			AcCore::FUiPanelResources Out;
			Out.FindFont = [this](uint32_t Id) -> const AcCore::FUiFont*
			{
				if (Id == CourierFont.GetMetrics().Id)
				{
					return &CourierFont;
				}
				return Id == Font.GetMetrics().Id ? &Font : nullptr;
			};
			Out.FindAtlases = [this](const AcCore::FUiFont&) { return AcCore::FUiFontAtlases{&Atlas, nullptr}; };
			return Out;
		}
	};

	class FRetailAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem& Item, EAcOriginalViewItemArtUse Use) const override
		{
			return GetDefault()->ResolveItemArt(Item, Use);
		}

		FSlateFontInfo ResolveFont(FName Element, const FSlateFontInfo& StockFont) const override
		{
			return GetDefault()->ResolveFont(Element, StockFont);
		}

		uint32 FindRetailFontId(uint32 FontEnum) const override
		{
			if (FontEnum >= 0x10000009u && FontEnum <= 0x1000000Du)
			{
				return Data->CourierFont.GetMetrics().Id;
			}
			return Data->Font.GetMetrics().Id;
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindow(uint32 LayoutId, uint32 RootKey) const override
		{
			if (LayoutId == AcChatRetail::FloatingLayoutId && RootKey == AcChatRetail::FloatingRootKey)
			{
				return MakeShared<FAcRetailWindow>(Data->Source(RootKey), Data->Resources(), Data);
			}
			if (LayoutId != AcChatRetail::LayoutId || RootKey != AcChatRetail::RootKey)
			{
				return nullptr;
			}
			LastWindow = MakeShared<FAcRetailWindow>(Data->Source(), Data->Resources(), Data);
			return LastWindow;
		}

		TSharedRef<FFixture> Data = MakeShared<FFixture>();
		mutable TSharedPtr<FAcRetailWindow> LastWindow;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailChatLogFontTest, "Mattekar.UI.Chat.RetailLogFont",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailChatLogFontTest::RunTest(const FString& Parameters)
{
	using namespace AcChatRetailWindowTests;
	const FFixture Fixture;
	constexpr uint32 LargeFontId = 0x40000005u;
	const AcCore::FUiFont LargeFont = MakeFont(LargeFontId, 6, 2);
	AcCore::FUiPanelResources Resources = Fixture.Resources();
	Resources.FindFont = [&](uint32 Id)
	{
		return Id == LargeFontId ? &LargeFont : &Fixture.Font;
	};
	AcCore::FUiPanel Panel;
	const AcCore::FUiLayoutElement Log = MakeElement(1, 0x0Cu, 0, 0, 20, 16);
	Panel.Build(Log, 20, 16, 20, 16);
	bool bPinned = false;
	Panel.AppendLogLine(1, {{u"AAAA AAAA", 0xFFFFFFFFu, true}}, Resources, bPinned);
	TestEqual(TEXT("The existing text fits one row"), Panel.GetTextScrollHeight(1).value_or(-1), 4);
	Panel.SelectLogAt(1, 0, 1, false);
	Panel.SelectLogAt(1, 8, 1, true);
	TestTrue(TEXT("The first word is selected"), Panel.GetLogSelectionText(1) == u"AAAA");
	TestTrue(TEXT("The log accepts a different font"), Panel.SetLogFont(1, LargeFontId, Resources));
	TestEqual(TEXT("The same text wraps to two larger rows"), Panel.GetTextScrollHeight(1).value_or(-1), 12);
	TestTrue(TEXT("The first word stays selected across reflow"), Panel.GetLogSelectionText(1) == u"AAAA");
	Panel.AppendLogLine(1, {{u"AAAA"}}, Resources, bPinned);
	TestTrue(TEXT("New text still follows the end"), bPinned && Panel.IsLogFollowingEnd(1));
	TestEqual(TEXT("New text uses the new row height"), Panel.GetTextScrollHeight(1).value_or(-1), 18);
	Panel.SetLogFont(1, Fixture.Font.GetMetrics().Id, Resources);
	TestEqual(TEXT("Shrinking clamps the offset to the smaller content"), Panel.GetItemListScroll(1), 0);
	Panel.SetLogFont(1, LargeFontId, Resources);
	TestEqual(TEXT("Growing keeps the old pixel offset"), Panel.GetItemListScroll(1), 0);
	TestFalse(TEXT("Text now extends below the retained view"), Panel.IsLogFollowingEnd(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailTextTerminalLineTest, "Mattekar.UI.OriginalView.Text.TerminalLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailTextTerminalLineTest::RunTest(const FString& Parameters)
{
	using namespace AcChatRetailWindowTests;
	const FFixture Fixture;
	const AcCore::FUiPanelResources Resources = Fixture.Resources();
	AcCore::FUiLayoutElement Log = MakeElement(1, 0x0C, 0, 0, 10, 12);
	AcCore::FUiLayoutProperty Justification;
	Justification.Name = 0x14;
	Justification.Type = AcCore::EUiPropertyType::Integer;
	Justification.Word = 1;
	Log.BaseState.Properties.push_back(Justification);

	AcCore::FUiPanel Panel;
	Panel.Build(Log, 10, 12, 10, 12);
	bool bPinned = false;
	Panel.AppendLogLine(1, {{u"A\nA\n", 0xFFFFFFFFu, false}}, Resources, bPinned);
	AcCore::FUiCanvas Canvas;
	Canvas.Width = 10;
	Canvas.Height = 12;
	Canvas.Pixels.resize(120);
	Panel.Draw(Canvas, 0, 0, Resources);
	TestEqual(TEXT("The interior break does not count toward justification"), Canvas.Pixels[4], 0xFFFFFFFFu);
	TestEqual(TEXT("The terminal line feed does count toward justification"), Canvas.Pixels[42], 0xFFFFFFFFu);
	TestEqual(TEXT("The terminal line feed draws no glyph"), Canvas.Pixels[44], 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailViewportForegroundTest, "Mattekar.UI.OriginalView.Text.ViewportForeground",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailViewportForegroundTest::RunTest(const FString&)
{
	using namespace AcChatRetailWindowTests;
	const FFixture Fixture;
	const AcCore::FUiPanelResources Resources = Fixture.Resources();
	AcCore::FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 20, 20);
	AcCore::FUiLayoutElement Group = MakeElement(2, 3, 0, 0, 20, 10);
	Group.Children.push_back(MakeElement(3, 0x0Cu, 0, 0, 10, 8));
	Root.Children.push_back(MoveTemp(Group));
	Root.Children.push_back(MakeElement(4, 0x0Cu, 0, 10, 10, 8));
	AcCore::FUiPanel Panel;
	Panel.Build(Root, 20, 20, 20, 20);
	bool bPinned = false;
	Panel.AppendLogLine(3, {{u"A", 0xFFFFFFFFu, false}}, Resources, bPinned);
	Panel.AppendLogLine(4, {{u"A", 0xFFFFFF00u, false}}, Resources, bPinned);

	const uint32 Roots[] = {2};
	AcCore::FUiCanvas Back{20, 20, std::vector<uint32>(400)};
	AcCore::FUiCanvas Front{20, 20, std::vector<uint32>(400)};
	Panel.Draw(Back, 0, 0, Resources, {Roots, UE_ARRAY_COUNT(Roots), false});
	Panel.Draw(Front, 0, 0, Resources, {Roots, UE_ARRAY_COUNT(Roots), true});
	TestEqual(TEXT("The figure's overlay does not leave a copy of the label on the window"), Back.Pixels[0], 0u);
	TestEqual(TEXT("The label from inside the selected region is drawn over the figure"), Front.Pixels[0], 0xFFFFFFFFu);
	TestEqual(TEXT("Text outside the selected region remains in the window"), Back.Pixels[200], 0xFFFFFF00u);
	TestEqual(TEXT("The foreground is transparent outside the selected text"), Front.Pixels[200], 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailWindowTest,
	"Mattekar.UI.Chat.OriginalView.RetailWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatRetailWindowTests;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Domain->GetPrimaryWindow();
	UEditableTextBox* Entry = Chat ? FAcChatRetailTestAccess::Entry(*Chat) : nullptr;
	if (!TestNotNull(TEXT("The Chat window and its entry exist"), Entry))
	{
		return false;
	}
	UWidget* const EntryHome = Entry->GetParent();

	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	Chat->SetOriginalViewAppearance(Appearance);
	UAcChatRetailSurface* Surface = FAcChatRetailTestAccess::Surface(*Chat);
	const TSharedPtr<FAcRetailWindow> Retail = Appearance->LastWindow;
	if (!TestTrue(TEXT("Retail's main chat replaces the native window"), Surface && Retail.IsValid()
		&& Cast<UWidget>(Surface)->GetParent() != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("The native entry stays for the keyboard, unseen, in retail's window"),
		Entry->GetParent() != EntryHome && Entry->GetRenderOpacity() == 0.0f);
	Surface->ForceLayoutPrepass();
	TestTrue(TEXT("The parked entry does not increase the hosted chat's size"),
		Surface->GetDesiredSize().Equals(Surface->GetPresentedSize(), 0.01));
	TestEqual(TEXT("Retail chat starts at its rest opacity"), FAcChatRetailSurfaceTestAccess::GetOpacity(*Surface), 0.5f);
	FAcChatRetailSurfaceTestAccess::UpdateOpacity(*Surface, true);
	TestEqual(TEXT("An active tick adds five percent of the opacity range"),
		FAcChatRetailSurfaceTestAccess::GetOpacity(*Surface), 0.525f);
	for (int32 Tick = 0; Tick < 24; ++Tick)
	{
		FAcChatRetailSurfaceTestAccess::UpdateOpacity(*Surface, true);
	}
	TestEqual(TEXT("The fade stops at full opacity"), FAcChatRetailSurfaceTestAccess::GetOpacity(*Surface), 1.0f);
	for (int32 Tick = 0; Tick < 24; ++Tick)
	{
		FAcChatRetailSurfaceTestAccess::UpdateOpacity(*Surface, false);
	}
	TestEqual(TEXT("The idle fade stops at half opacity"), FAcChatRetailSurfaceTestAccess::GetOpacity(*Surface), 0.5f);
	// The retail client's own values, a resting one above the active one kept at or below it, as its setters keep it.
	Surface->SetOpacities(0.9f, 0.7f);
	FAcChatRetailSurfaceTestAccess::UpdateOpacity(*Surface, false);
	TestEqual(TEXT("Equal values leave no fade: the window takes its resting value"),
		FAcChatRetailSurfaceTestAccess::GetOpacity(*Surface), 0.7f);
	Surface->SetOpacities(0.2f, 0.7f);
	for (int32 Tick = 0; Tick < 24; ++Tick)
	{
		FAcChatRetailSurfaceTestAccess::UpdateOpacity(*Surface, false);
	}
	TestEqual(TEXT("The idle fade stops at the window's own resting value"),
		FAcChatRetailSurfaceTestAccess::GetOpacity(*Surface), 0.2f);
	Surface->SetOpacities(0.5f, 1.0f);
	for (int32 Tick = 0; Tick < 24; ++Tick)
	{
		FAcChatRetailSurfaceTestAccess::UpdateOpacity(*Surface, false);
	}
	FAcRetailWindowLimits Limits;
	Limits.MinHeight = 100;
	Limits.MaxHeight = 2000;
	TOptional<FIntRect> Restore;
	const FIntRect Bottom(0, 668, 410, 768);
	TestTrue(TEXT("Maximize grows the bottom-anchored chat upward by half a screen"),
		AcChatRetail::ToggleMaximizeBox(Bottom, 768, Limits, Restore) == FIntRect(0, 284, 410, 768));
	TestTrue(TEXT("Restore keeps the current left and width and restores top and height"),
		AcChatRetail::ToggleMaximizeBox(FIntRect(10, 250, 460, 734), 768, Limits, Restore)
			== FIntRect(10, 668, 460, 768));
	TestTrue(TEXT("Maximize grows a window in the upper half downward"),
		AcChatRetail::ToggleMaximizeBox(FIntRect(20, 40, 430, 140), 768, Limits, Restore)
			== FIntRect(20, 40, 430, 524));
	Restore = FIntRect(20, 560, 430, 710);
	TestTrue(TEXT("Restore fits the whole saved height in a shorter viewport"),
		AcChatRetail::ToggleMaximizeBox(FIntRect(20, 176, 430, 500), 500, Limits, Restore)
			== FIntRect(20, 350, 430, 500));

	// A system line prints in its type's colour from retail's table.
	FAcChatLogLine Line;
	Line.Kind = EAcChatKind::System;
	Line.ChatType = 5;
	Line.RetailTextType = 5;
	Line.Line = TEXT("AA");
	FAcChatRetailTestAccess::AppendLine(*Chat, Line);
	Retail->GetBrush();
	const auto Pixel = [&Retail](int32 X, int32 Y) { return Retail->GetCanvas().Pixels[static_cast<size_t>(Y) * 100 + X]; };
	TestEqual(TEXT("A system line is magenta"), Pixel(0, 0), 0xFFFF7FFFu);
	FAcChatRetailTestAccess::RefreshFont(*Fixture.Domain, *Chat, TEXT("couriernew"));
	Retail->GetBrush();
	TestEqual(TEXT("The selected face widens the retained glyph spacing"), Pixel(2, 0), 0u);
	TestEqual(TEXT("The wider face draws the second glyph farther along"), Pixel(4, 0), 0xFFFF7FFFu);
	FAcChatRetailTestAccess::RefreshFont(*Fixture.Domain, *Chat, TEXT("InvalidFace"));
	Retail->GetBrush();
	TestEqual(TEXT("An unknown face restores the stock default glyph spacing"), Pixel(2, 0), 0xFFFF7FFFu);
	// A line retail never prints (Mattekar's own notice) stays out.
	FAcChatLogLine Notice = Line;
	Notice.RetailTextType = AcChatRetail::NoTextType;
	Notice.Line = TEXT("AAAA");
	FAcChatRetailTestAccess::AppendLine(*Chat, Notice);
	Retail->GetBrush();
	TestEqual(TEXT("A Mattekar notice is not in retail's log"), Pixel(0, 4), 0u);

	FAcChatLog TimedLog;
	TimedLog.Add(EAcChatKind::System, TEXT("AA"), 5);
	TimedLog.Add(EAcChatKind::System, TEXT("AA"), 5);
	const FDateTime LocalTime(2026, 1, 1, 5, 6, 7);
	TimedLog.SetNewestRetailTimestamp(LocalTime);
	TimedLog.Add(EAcChatKind::Screen, TEXT("AA"), 26);
	TimedLog.SetNewestRetailTimestamp(LocalTime);
	const TArray<FAcChatLogLine>& Lines = TimedLog.GetLines();
	TestTrue(TEXT("An earlier line keeps its original lack of timestamp"), Lines[0].RetailTimestamp.IsEmpty());
	TestEqual(TEXT("The timestamp uses local hours and pads only minutes and seconds"),
		Lines[1].RetailTimestamp, FString(TEXT("5:06:07 ")));
	TestTrue(TEXT("A centre-screen line receives no timestamp"), Lines[2].RetailTimestamp.IsEmpty());
	FAcChatRetailTestAccess::AppendLine(*Chat, Lines[1]);
	Retail->GetBrush();
	TestEqual(TEXT("The new timestamp draws in retail colour 12"), Pixel(0, 4), 0xFFD2D2C7u);
	TestEqual(TEXT("The message after a timestamp keeps its colour"), Pixel(16, 4), 0xFFFF7FFFu);

	// What the native entry holds, retail's input line shows.
	Entry->SetText(FText::FromString(TEXT("A")));
	FAcChatRetailSurfaceTestAccess::MirrorEntry(*Surface);
	Retail->GetBrush();
	TestTrue(TEXT("The input line shows the typed text"), Pixel(0, 28) != 0u);
	{
		FAcUiSlateTestHost KeyboardHost(Surface->TakeWidget());
		Entry->SetText(FText::FromString(TEXT("AAAA")));
		Entry->SetKeyboardFocus();
		TestTrue(TEXT("The parked entry takes keyboard focus"), Entry->HasKeyboardFocus());
		KeyboardHost.PressKey(EKeys::End);
		KeyboardHost.PressKey(EKeys::Left);
		KeyboardHost.PressKey(EKeys::Left);
		FAcChatRetailSurfaceTestAccess::MirrorEntry(*Surface);
		Retail->GetBrush();
		TestTrue(TEXT("The caret follows the Slate cursor between glyphs"), Pixel(4, 31) != 0u);
		TestEqual(TEXT("A caret in the middle leaves the end clear"), Pixel(8, 31), 0u);
	}

	Chat->SetOriginalViewAppearance(nullptr);
	TestTrue(TEXT("The native entry returns to its place"), Entry->GetParent() == EntryHome && Entry->GetRenderOpacity() == 1.0f);
	TestNull(TEXT("The retail window goes"), Cast<UWidget>(Surface)->GetParent());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailFloatingRepeatTest,
	"Mattekar.UI.Chat.OriginalView.FloatingToggleRepeat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailFloatingRepeatTest::RunTest(const FString&)
{
	using namespace AcChatRetailWindowTests;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("The main Chat window exists"), Chat))
	{
		return false;
	}
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	Chat->SetOriginalViewAppearance(Appearance);
	ON_SCOPE_EXIT { Chat->SetOriginalViewAppearance(nullptr); };
	UAcChatRetailSurface* Surface = FAcChatRetailTestAccess::Surface(*Chat);
	if (!TestTrue(TEXT("The numbered control is available on the main retail surface"),
		Surface && Appearance->LastWindow))
	{
		return false;
	}
	FIntRect ButtonBox(0, 0, 0, 0);
	if (!TestTrue(TEXT("The button has a hit box"),
		Appearance->LastWindow->FindElementRect(AcChatRetail::FirstFloatingButton, ButtonBox)))
	{
		return false;
	}
	UAcRetailUiDomain* Host = NewObject<UAcRetailUiDomain>(Fixture.Viewport.World);
	FAcChatRetailTestAccess::HostFloatingWindows(*Chat, *Host);
	const TSharedRef<SWidget> Slate = Surface->TakeWidget();
	const FGeometry Geometry = FGeometry::MakeRoot(Surface->GetPresentedSize(), FSlateLayoutTransform());
	const FVector2D Point = (FVector2D(ButtonBox.Min) + FVector2D(0.5, 0.5))
		/ UWidgetLayoutLibrary::GetViewportScale(Surface);
	const FPointerEvent Down = AcChatDragTests::FDragFixture::Event(Point, true);
	const FPointerEvent Up = AcChatDragTests::FDragFixture::Event(Point, false);

	Slate->OnMouseButtonDown(Geometry, Down);
	Slate->OnMouseButtonUp(Geometry, Up);
	const UAcChatRetailSurface* Floating = FAcChatRetailTestAccess::FloatingSurface(*Chat, 0);
	if (!TestTrue(TEXT("The first click opens the floating window"), Floating && Host->IsHosted(*Floating)))
	{
		return false;
	}
	TestTrue(TEXT("The stationary second press takes capture"),
		Slate->OnMouseButtonDoubleClick(Geometry, Down).GetMouseCaptor() == Slate);
	TestTrue(TEXT("The window stays open until the second release"), Host->IsHosted(*Floating));
	Slate->OnMouseButtonUp(Geometry, Up);
	TestFalse(TEXT("The second release closes the same floating window"), Host->IsHosted(*Floating));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailLinkedTellTest,
	"Mattekar.UI.Chat.OriginalView.LinkedTell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailLinkedTellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("The primary chat exists"), Chat))
	{
		return false;
	}
	using namespace AcChatRetailWindowTests;
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	UEditableTextBox* Entry = FAcChatRetailTestAccess::Entry(*Chat);
	if (!TestNotNull(TEXT("Main has an entry"), Entry))
	{
		return false;
	}
	const FString Combat = Fixture.Domain->AddTab();
	if (!TestFalse(TEXT("A second tab was added"), Combat.IsEmpty()))
	{
		return false;
	}
	Fixture.Domain->SetTabFilter(Combat, EAcChatKind::CombatOutgoing, true);
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		if (FCString::Strcmp(AcChatTabs::GroupFor(Kind), AcChatTabs::ChatGroupKey) == 0)
		{
			Fixture.Domain->SetTabFilter(Combat, Kind, false);
		}
	}
	Fixture.Domain->SelectTab(Combat);
	TestFalse(TEXT("The Remastered combat tab hides the main entry"), Entry->IsVisible());
	Chat->SetOriginalViewAppearance(Appearance);
	UAcChatRetailSurface* Main = FAcChatRetailTestAccess::Surface(*Chat);
	if (!TestNotNull(TEXT("Retail main chat exists"), Main))
	{
		return false;
	}
	TestTrue(TEXT("Retail's main entry is available after adopting a collapsed entry"), Entry->IsVisible());
	Fixture.Domain->SelectTab(Combat);
	TestTrue(TEXT("A chrome refresh keeps retail's entry available"), Entry->IsVisible());

	const TSharedRef<FFixture>& Data = Appearance->Data;
	const TSharedRef<FAcRetailWindow> SpeechWindow = MakeShared<FAcRetailWindow>(Data->Source(), Data->Resources(), Data);
	UAcChatRetailSurface* Speech = CreateWidget<UAcChatRetailSurface>(Chat, UAcChatRetailSurface::StaticClass());
	Speech->Bind(*Chat, SpeechWindow, 0);
	Speech->MakeFloatingEntry();
	Speech->TakeWidget();
	Speech->Present();
	bool bPinned = false;
	SpeechWindow->AppendLogLine(AcChatRetail::Log, {{TEXT("AA"), 0xFFFFFFFFu, true}}, bPinned);
	FAcUiSlateTestHost KeyboardHost(Main->TakeWidget());

	FAcChatRetailSurfaceTestAccess::ClickLog(*Speech);
	TestTrue(TEXT("The linked name focuses the retail main entry"), Entry->IsVisible() && Entry->HasKeyboardFocus());
	TestEqual(TEXT("A Speech link drafts the retail command in main"), Entry->GetText().ToString(), FString(TEXT("@tell AA, ")));
	TestEqual(TEXT("Retail entry actions preserve the Remastered selection"), Fixture.Domain->GetSelectedTabId(), Combat);
	Chat->SetOriginalViewAppearance(nullptr);
	TestFalse(TEXT("Returning to the selected Remastered combat tab hides its entry"), Entry->IsVisible());
	TestEqual(TEXT("Returning leaves the Remastered tab selected"), Fixture.Domain->GetSelectedTabId(), Combat);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailPluginLinksTest,
	"Mattekar.UI.Chat.OriginalView.PluginLinks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailPluginLinksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatRetailWindowTests;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("The chat widget exists"), Chat))
	{
		return false;
	}
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	Chat->SetOriginalViewAppearance(Appearance);
	UAcChatRetailSurface* Main = FAcChatRetailTestAccess::Surface(*Chat);
	if (!TestNotNull(TEXT("The main log is hosted"), Main) || !Appearance->LastWindow)
	{
		return false;
	}
	const TSharedRef<FFixture>& Data = Appearance->Data;
	const TSharedRef<FAcRetailWindow> SpeechWindow = MakeShared<FAcRetailWindow>(Data->Source(), Data->Resources(), Data);
	UAcChatRetailSurface* Speech = CreateWidget<UAcChatRetailSurface>(Chat, UAcChatRetailSurface::StaticClass());
	Speech->Bind(*Chat, SpeechWindow, 0);
	Speech->TakeWidget();
	Speech->Present();

	FAcChatLog Log;
	FAcUiSystemMessage Notice;
	Notice.Text = TEXT("<Tell:IIDString:0:first>A<\\Tell><Tell:IIDString:110011:12.34N, 56.78E>A<\\Tell>");
	Notice.ChatType = 17;
	if (!TestTrue(TEXT("The notice enters the chat log"), Log.AddSystem(Notice)))
	{
		return false;
	}
	AcChatRetail::AppendLine(*Appearance->LastWindow, Log.GetLines().Last());
	AcChatRetail::AppendLine(*SpeechWindow, Log.GetLines().Last());
	Main->Present();
	Speech->Present();
	TArray<FAcChatLink> Clicked;
	Fixture.Domain->SetLinkClickForTests([&Clicked](const FAcChatLink& Link)
	{
		Clicked.Add(Link);
		return true;
	});
	FAcChatRetailSurfaceTestAccess::ClickLog(*Main, FVector2D(1.0, 1.0));
	FAcChatRetailSurfaceTestAccess::ClickLog(*Speech, FVector2D(3.0, 1.0));
	Fixture.Domain->SetLinkClickForTests({});
	if (TestEqual(TEXT("Both log surfaces deliver one click"), Clicked.Num(), 2))
	{
		TestEqual(TEXT("The main tag keeps ID zero"), Clicked[0].Id, 0u);
		TestEqual(TEXT("The main tag keeps its payload"), Clicked[0].Text, FString(TEXT("first")));
		TestEqual(TEXT("The floating tag keeps its own ID"), Clicked[1].Id, 110011u);
		TestEqual(TEXT("The floating tag keeps its own payload"), Clicked[1].Text, FString(TEXT("12.34N, 56.78E")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailFloatingHistoryTest,
	"Mattekar.UI.Chat.OriginalView.FloatingHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailFloatingHistoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("The Chat widget exists"), Chat))
	{
		return false;
	}
	FAcChatRetailTestAccess::SetUpFloatingHistories(*Chat);
	const auto MakeSurface = [Chat](int32 Index)
	{
		UAcChatRetailSurface* Surface = CreateWidget<UAcChatRetailSurface>(Chat,
			UAcChatRetailSurface::StaticClass());
		Surface->Bind(*Chat, nullptr, Index);
		Surface->MakeFloatingEntry();
		return Surface;
	};
	UAcChatRetailSurface* Speech = MakeSurface(0);
	UAcChatRetailSurface* Allegiance = MakeSurface(1);
	UOverlay* Root = NewObject<UOverlay>();
	Root->AddChildToOverlay(Speech);
	Root->AddChildToOverlay(Allegiance);
	FAcUiSlateTestHost KeyboardHost(Root->TakeWidget());
	UEditableTextBox* SpeechEntry = FAcChatRetailSurfaceTestAccess::FloatingEntry(*Speech);
	UEditableTextBox* AllegianceEntry = FAcChatRetailSurfaceTestAccess::FloatingEntry(*Allegiance);
	if (!TestNotNull(TEXT("Speech has an entry"), SpeechEntry)
		|| !TestNotNull(TEXT("Allegiance has an entry"), AllegianceEntry))
	{
		return false;
	}
	SpeechEntry->SetText(FText::FromString(TEXT("unsent draft")));
	SpeechEntry->SetKeyboardFocus();
	TestTrue(TEXT("Speech takes the keyboard"), SpeechEntry->HasKeyboardFocus());
	KeyboardHost.PressKey(EKeys::Up);
	TestEqual(TEXT("Up recalls the most recent Speech line"), SpeechEntry->GetText().ToString(), FString(TEXT("latest speech")));
	KeyboardHost.PressKey(EKeys::Up);
	TestEqual(TEXT("Up recalls the older Speech line"), SpeechEntry->GetText().ToString(), FString(TEXT("first speech")));
	KeyboardHost.PressKey(EKeys::Down);
	TestEqual(TEXT("Down returns to the latest Speech line"), SpeechEntry->GetText().ToString(), FString(TEXT("latest speech")));
	KeyboardHost.PressKey(EKeys::Down);
	TestTrue(TEXT("Down past the newest line clears the draft"), SpeechEntry->GetText().IsEmpty());

	AllegianceEntry->SetKeyboardFocus();
	TestTrue(TEXT("Allegiance takes the keyboard"), AllegianceEntry->HasKeyboardFocus());
	KeyboardHost.PressKey(EKeys::Up);
	TestEqual(TEXT("Allegiance recalls its own line"), AllegianceEntry->GetText().ToString(), FString(TEXT("allegiance")));
	TestTrue(TEXT("Recalling Allegiance leaves Speech alone"), SpeechEntry->GetText().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailTimestampOptionTest,
	"Mattekar.UI.Chat.OriginalView.TimestampOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailTimestampOptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 PlayerIid = 0x50000016u;
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcPlayerOptionSnapshot& Snapshot = Shared->player_option_extension.snapshot;
	Snapshot.schema = AC_PLAYER_OPTION_SCHEMA;
	Snapshot.byte_size = sizeof(AcPlayerOptionSnapshot);
	Snapshot.flags = AC_PLAYER_OPTION_SNAPSHOT_VALID | AC_PLAYER_OPTION_SNAPSHOT_COMPLETE;
	Snapshot.bridge_epoch = 7u;
	Snapshot.player_epoch = 3u;
	Snapshot.player_iid = PlayerIid;
	Snapshot.generation_lo = 1u;
	Snapshot.supported_lo = AC_PLAYER_OPTION_SUPPORTED_LO;
	Snapshot.supported_hi = AC_PLAYER_OPTION_SUPPORTED_HI;
	Snapshot.seq = 2u;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	TestFalse(TEXT("The initial snapshot leaves timestamps off"), AcChatRetail::IsTimestampEnabled(Reader, PlayerIid));

	Snapshot.values_hi = 1u << (AC_PLAYER_OPTION_DISPLAY_TIMESTAMPS - 32u);
	++Snapshot.generation_lo;
	Snapshot.seq += 2u;
	TestTrue(TEXT("Chat sees the new value before the Settings model ticks"), AcChatRetail::IsTimestampEnabled(Reader, PlayerIid));
	TestFalse(TEXT("A different character's option is ignored"), AcChatRetail::IsTimestampEnabled(Reader, PlayerIid + 1u));

	Snapshot.values_hi = 0u;
	++Snapshot.generation_lo;
	Snapshot.seq += 2u;
	TestFalse(TEXT("The next line sees timestamps turned off"), AcChatRetail::IsTimestampEnabled(Reader, PlayerIid));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailLoginHistoryTest,
	"Mattekar.UI.Chat.OriginalView.LoginHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailLoginHistoryTest::RunTest(const FString& Parameters)
{
	struct FRecordedLog final : IAcOriginalViewRetailWindow
	{
		TArray<TArray<FAcOriginalViewTextRun>> Lines;
		FSlateBrush Brush;
		void SetMeterValue(uint32, float) override {}
		void SetText(uint32, const FString&) override {}
		void SetState(uint32, uint32) override {}
		void SetVisible(uint32, bool) override {}
		const FSlateBrush& GetBrush() override { return Brush; }
		void ClearLog(uint32) override { Lines.Reset(); }
		bool AppendLogLine(uint32, const TArray<FAcOriginalViewTextRun>& Runs, bool& bOutPinned) override
		{
			Lines.Add(Runs);
			bOutPinned = true;
			return true;
		}
	};

	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcRetailChatSnapshot& Snapshot = Shared->retail_chat_history.snapshot;
	Snapshot.seq = 2u;
	Snapshot.request_seq = 8u;
	Snapshot.player_iid = 0x50000016u;
	Snapshot.player_epoch = 3u;
	Snapshot.next_event_seq = 0u;
	Snapshot.window_mask = 3u; // Main retained text, Speech valid and empty.
	Snapshot.windows[0].count = 2u;
	Snapshot.windows[0].glyphs[0] = {u'A', AC_RETAIL_CHAT_REPLY_LINK, 0xFF114477u};
	Snapshot.windows[0].glyphs[1] = {u'\n', 0u, 0xFFFFFFFFu};
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	TestFalse(TEXT("A response to an older request is ignored"), !!Reader.ReadRetailChatHistory(9u, Snapshot.player_iid, 3u));
	TestFalse(TEXT("The same character from an earlier login is ignored"), !!Reader.ReadRetailChatHistory(8u, Snapshot.player_iid, 4u));
	Snapshot.seq = 3u;
	TestFalse(TEXT("An in-flight snapshot is ignored"), !!Reader.ReadRetailChatHistory(8u, Snapshot.player_iid, 3u));
	Snapshot.seq = 4u;
	const TUniquePtr<AcRetailChatSnapshot> Copy = Reader.ReadRetailChatHistory(8u, Snapshot.player_iid, 3u);
	if (!TestTrue(TEXT("A coherent response is accepted"), !!Copy))
	{
		return false;
	}

	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Domain->GetPrimaryWindow();
	if (!TestNotNull(TEXT("The chat window exists"), Chat))
	{
		return false;
	}
	FAcChatRetailTestAccess::AddSpeech(*Fixture.Domain, TEXT("A"), MAX_uint32);
	FAcChatRetailTestAccess::AddSpeech(*Fixture.Domain, TEXT("A"), 0u);
	FAcChatRetailTestAccess::ApplyHistory(*Fixture.Domain, *Copy);
	FRecordedLog Main;
	FAcChatRetailTestAccess::ReplayHistory(*Chat, Main, INDEX_NONE);
	if (TestEqual(TEXT("Main replays the retained copy and exactly one later line"), Main.Lines.Num(), 2)
		&& TestEqual(TEXT("The retained line keeps distinct runs"), Main.Lines[0].Num(), 2))
	{
		TestTrue(TEXT("The retained name keeps its link and colour"), Main.Lines[0][0].bTag
			&& Main.Lines[0][0].Color == 0xFF114477u && Main.Lines[0][0].Text == TEXT("A"));
		TestEqual(TEXT("The retained break stays in the text"), Main.Lines[0][1].Text, FString(TEXT("\n")));
	}
	FRecordedLog Speech;
	FAcChatRetailTestAccess::ReplayHistory(*Chat, Speech, 0);
	TestEqual(TEXT("An empty stock Speech log still suppresses older events"), Speech.Lines.Num(), 1);
	FAcChatRetailTestAccess::AddSpeech(*Fixture.Domain, TEXT("A1"), MAX_uint32, 27);
	FAcChatRetailTestAccess::AddSpeech(*Fixture.Domain, TEXT("A2"), 0u, 27);
	FRecordedLog Channels;
	FAcChatRetailTestAccess::ReplayHistory(*Chat, Channels, 3);
	if (TestEqual(TEXT("A missing Channels snapshot still suppresses older events"), Channels.Lines.Num(), 1))
	{
		TestEqual(TEXT("Channels shows the live line"), Channels.Lines[0][0].Text, FString(TEXT("A2")));
	}

	const TSharedRef<AcChatRetailWindowTests::FFixture> Art = MakeShared<AcChatRetailWindowTests::FFixture>();
	FAcRetailWindow Window(Art->Source(), Art->Resources(), Art);
	const uint32 Log = AcChatRetail::Log;
	bool bPinned = false;
	Window.AppendLogLine(Log, {{TEXT("A1 A1")}}, bPinned);
	Window.SelectLogAt(Log, FIntPoint(4, 1), false);
	Window.SelectLogAt(Log, FIntPoint(0, 1), true);
	TestEqual(TEXT("The first copy is selected backwards"), Window.GetLogSelectionText(Log), FString(TEXT("A1")));
	Window.RebuildLogPreservingSelection(Log, [&]
	{
		Window.ClearLog(Log);
		Window.AppendLogLine(Log, {{TEXT("A2\nA1 A1")}}, bPinned);
	});
	TestEqual(TEXT("The old selection survives an inserted history row"), Window.GetLogSelectionText(Log), FString(TEXT("A1")));
	Window.SelectLogAt(Log, FIntPoint(0, 5), true);
	TestEqual(TEXT("The original occurrence and selection direction survive"), Window.GetLogSelectionText(Log), FString(TEXT("A1")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailWindowFiltersTest,
	"Mattekar.UI.Chat.OriginalView.WindowFilters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailWindowFiltersTest::RunTest(const FString& Parameters)
{
	const uint64 HighBit = uint64{1} << 60u;
	AcCore::FPlayerDescriptionGameplayOptions Options;
	AcCore::FPlayerDescriptionGameplayProperty& Array = Options.Properties.Entries.emplace_back();
	Array.Name = 0x1000008Cu;
	std::vector<AcCore::FPlayerDescriptionGameplayProperty> Windows(3);
	for (const uint32 WindowId : {2u, 3u})
	{
		AcCore::FPlayerDescriptionGameplayProperties Fields;
		AcCore::FPlayerDescriptionGameplayProperty& Filter = Fields.Entries.emplace_back();
		Filter.Name = 0x1000007Fu;
		Filter.Value = static_cast<uint64_t>(WindowId == 2u ? 0u : HighBit);
		Windows[WindowId - 1u].Value = MoveTemp(Fields);
	}
	Array.Value = MoveTemp(Windows);
	TestTrue(TEXT("Native accepts an explicitly empty filter"), AcCore::FindUiWindowOptions(Options, 2u).ChatTextFilter == 0u);
	TestTrue(TEXT("Native keeps the upper word of the filter"), AcCore::FindUiWindowOptions(Options, 3u).ChatTextFilter == HighBit);
	TestFalse(TEXT("A missing window keeps its defaults"), AcCore::FindUiWindowOptions(Options, 4u).ChatTextFilter.has_value());
	TestFalse(TEXT("An explicit empty Speech mask hides speech"), AcChatRetail::SelectsFilteredText(0, 2, uint64{0}));
	TestTrue(TEXT("An absent Speech mask keeps its default"), AcChatRetail::SelectsFilteredText(0, 2, {}));
	TestTrue(TEXT("A high text type is admitted by the upper word"), AcChatRetail::SelectsFilteredText(1, 60, HighBit));
	TestFalse(TEXT("An out-of-range type cannot shift the mask"), AcChatRetail::SelectsFilteredText(1, 64, HighBit));

	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	Shared->retail_ui.layout.seq = 2u;
	Shared->retail_chat_filters.player_iid = 0x50000016u;
	Shared->retail_chat_filters.player_epoch = 3u;
	Shared->retail_chat_filters.window_mask = 0x06u;
	Shared->retail_chat_filters.masks[2] = HighBit;
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	AcRetailChatFilters Read{};
	TestTrue(TEXT("The active retail filter snapshot is read coherently"),
		Reader.ReadRetailChatFilters(0x50000016u, 3u, Read) && Read.window_mask == 0x06u &&
		Read.masks[1] == 0u && Read.masks[2] == HighBit);
	TestFalse(TEXT("Old login filters are ignored"), Reader.ReadRetailChatFilters(0x50000016u, 4u, Read));
	Shared->retail_ui.layout.seq = 3u;
	TestFalse(TEXT("An in-flight layout cannot publish filters"), Reader.ReadRetailChatFilters(0x50000016u, 3u, Read));

	FAcChatLogLine Line;
	Line.RetailTextType = 2;
	Line.RetailWindowRoutes = uint8{1};
	TestTrue(TEXT("Replay preserves the line's original Main route"), AcChatRetail::SelectsWindowText(INDEX_NONE, Line));
	TestFalse(TEXT("Replay does not reapply a default route rejected at arrival"), AcChatRetail::SelectsWindowText(0, Line));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatDecalWindowTest,
	"Mattekar.UI.Chat.OriginalView.DecalWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatDecalWindowTest::RunTest(const FString& Parameters)
{
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	UAcUiModel* Model = NewObject<UAcUiModel>();
	Domain->BindUiModel(Model);
	ON_SCOPE_EXIT { Domain->BindUiModel(nullptr); };

	const TCHAR* const LineText = TEXT("A plugin's tell");
	const auto Dispatch = [Model, LineText](uint32 Target)
	{
		FAcNativeGameplayText Text;
		Text.ChatType = 3;
		Text.Text = LineText;
		Text.DecalChatTarget = Target;
		FAcNativeUiEvent NativeEvent{MoveTemp(Text)};
		TArray<FAcUiEvent> Events;
		FAcBridgeReaderTestAccess::ProjectNativeUiEvents(MakeArrayView(&NativeEvent, 1), Events);
		FAcUiModelTestAccess::DispatchUiEvents(*Model, Events);
	};
	Dispatch(3);

	const FAcChatLog& Log = FAcChatRetailTestAccess::Log(*Domain);
	if (!TestEqual(TEXT("The chat domain logs the plugin line"), Log.GetLines().Num(), 1))
	{
		return false;
	}
	const FAcChatLogLine& Line = Log.GetLines().Last();
	TestTrue(TEXT("Only the Window 2 route bit is set"), Line.RetailWindowRoutes == uint8{1u << 2});
	TestTrue(TEXT("Original View Window 2 accepts the line"), AcChatRetail::SelectsWindowText(1, Line));
	TestFalse(TEXT("Original View Main excludes the line"), AcChatRetail::SelectsWindowText(INDEX_NONE, Line));
	TestFalse(TEXT("Original View Window 1 excludes the line even though its default filter accepts tells"),
		AcChatRetail::SelectsWindowText(0, Line));
	TestEqual(TEXT("A Remastered tab that includes tells still displays the line"),
		Log.Select({AcChatTabs::ChatGroupKey}), TArray<FString>{LineText});

	for (const uint32 MainTarget : {1u, 8u})
	{
		Dispatch(MainTarget);
		const FAcChatLogLine& MainLine = Log.GetLines().Last();
		TestTrue(TEXT("The Main target sets only the Main route bit"), MainLine.RetailWindowRoutes == uint8{1u});
		TestTrue(TEXT("Original View Main accepts the line"), AcChatRetail::SelectsWindowText(INDEX_NONE, MainLine));
		TestFalse(TEXT("Original View Window 1 excludes a line directed to Main"),
			AcChatRetail::SelectsWindowText(0, MainLine));
	}

	Dispatch(2);
	TestTrue(TEXT("Target 2 routes only to floating Window 1"), Log.GetLines().Last().RetailWindowRoutes == uint8{1u << 1});

	Dispatch(5);
	TestTrue(TEXT("Target 5 routes only to floating Window 4"), Log.GetLines().Last().RetailWindowRoutes == uint8{1u << 4});

	Dispatch(0);
	TestFalse(TEXT("A broadcast leaves the route to the filters"), Log.GetLines().Last().RetailWindowRoutes.IsSet());
	TestTrue(TEXT("The default Main filter accepts tells"), AcChatRetail::SelectsWindowText(INDEX_NONE, Log.GetLines().Last()));
	TestTrue(TEXT("The default Window 1 filter accepts tells"), AcChatRetail::SelectsWindowText(0, Log.GetLines().Last()));

	Dispatch(257);
	TestTrue(TEXT("An unknown nonzero target has an empty window mask"), Log.GetLines().Last().RetailWindowRoutes == uint8{0});
	TestFalse(TEXT("Original View Main excludes an unknown target"), AcChatRetail::SelectsWindowText(INDEX_NONE, Log.GetLines().Last()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailTalkLimitTest,
	"Mattekar.UI.Chat.OriginalView.TalkLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailTalkLimitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	UEditableTextBox* Entry = Chat ? FAcChatRetailTestAccess::Entry(*Chat) : nullptr;
	if (!TestNotNull(TEXT("The chat entry exists"), Entry))
	{
		return false;
	}
	Chat->SetOriginalViewAppearance(MakeShared<AcChatRetailWindowTests::FRetailAppearance>());
	FAcChatRetailTestAccess::BindModel(*Chat, *Fixture.Model);
	const auto Edit = [Entry](const FString& Value)
	{
		const FText Text = FText::FromString(Value);
		Entry->SetText(Text);
		Entry->OnTextChanged.Broadcast(Text);
	};
	FAcUiSelection Target;
	Target.bValid = true;
	Target.bHasTarget = true;
	Target.SelectedIid = 0x50000042u;
	Target.Name = TEXT("A");
	FAcUiModelTestAccess::SetSelection(*Fixture.Model, Target);
	FAcChatRetailTestAccess::ChooseTalkFocus(*Chat, 2); // Tell to Selected
	const FString Draft = FString::ChrN(2047 - 9, TEXT('d')); // Exactly fits "/tell A, ".
	Edit(Draft);
	TestTrue(TEXT("The selected tell fits with the original target"),
		FAcChatRetailTestAccess::MakeSubmission(*Chat, Entry->GetText().ToString()) == TEXT("/tell A, ") + Draft);

	FAcUiModelTestAccess::SetSelection(*Fixture.Model, FAcUiSelection{});
	TestTrue(TEXT("Without a target, a selected tell cannot send"),
		FAcChatRetailTestAccess::MakeSubmission(*Chat, Entry->GetText().ToString()).IsEmpty());
	Edit(FString::ChrN(2048, TEXT('x')));
	TestTrue(TEXT("A target disappearing leaves the draft cap in effect"), Entry->GetText().ToString() == Draft);

	Target.SelectedIid = 0x50000043u;
	Target.Name = TEXT("Longer");
	FAcUiModelTestAccess::SetSelection(*Fixture.Model, Target);
	TestTrue(TEXT("The longer target makes the existing draft too large to send"),
		FAcChatRetailTestAccess::MakeSubmission(*Chat, Entry->GetText().ToString()).IsEmpty());
	Edit(Draft.LeftChop(1));
	TestTrue(TEXT("The draft can be shortened one character at a time"),
		Entry->GetText().ToString() == Draft.LeftChop(1));
	Edit(Draft.LeftChop(5));
	TestTrue(TEXT("The shortened draft fits the new target"),
		FAcChatRetailTestAccess::MakeSubmission(*Chat, Entry->GetText().ToString()) == TEXT("/tell Longer, ") + Draft.LeftChop(5));

	// #8433: a selected NPC is a tell target too (the native session sends it by IID).
	Target.SelectedIid = 0x7A9B4012u;
	Target.Name = TEXT("Arwic");
	FAcUiModelTestAccess::SetSelection(*Fixture.Model, Target);
	TestTrue(TEXT("Tell to Selected is enabled for a selected NPC"), FAcChatRetailTestAccess::IsTalkFocusEnabled(*Chat, 2));
	TestEqual(TEXT("A selected NPC takes the selected tell"),
		FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("level one")), FString(TEXT("/tell Arwic, level one")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTalkFocusTest, "Mattekar.UI.Chat.TalkFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTalkFocusTest::RunTest(const FString&)
{
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat is open"), Chat))
	{
		return false;
	}
	FAcChatRetailTestAccess::BindModel(*Chat, *Fixture.Model);
	UAcUiButton* Focus = Cast<UAcUiButton>(Chat->WidgetTree->FindWidget(TEXT("ChatTalkFocus")));
	UAcUiButton* Selected = FindObject<UAcUiButton>(Chat->WidgetTree, TEXT("ChatTalkSelected"));
	UAcUiButton* Trade = FindObject<UAcUiButton>(Chat->WidgetTree, TEXT("ChatTalkTrade"));
	UAcUiButton* Fellows = FindObject<UAcUiButton>(Chat->WidgetTree, TEXT("ChatTalkFellows"));
	if (!TestNotNull(TEXT("The talk focus button"), Focus) || !TestNotNull(TEXT("The Selected row"), Selected) ||
		!TestNotNull(TEXT("The Trade row"), Trade) || !TestNotNull(TEXT("The Fellows row"), Fellows))
	{
		return false;
	}

	TestEqual(TEXT("Chat starts in local speech"), Focus->GetLabel().ToString(), FString(TEXT("All")));
	TArray<FString> Stepped;
	do
	{
		Chat->StepTalkFocus();
		Stepped.Add(Focus->GetLabel().ToString());
	}
	while (Stepped.Last() != TEXT("All") && Stepped.Num() < 20);
	TestTrue(TEXT("A gamepad's step goes through the channels that can be spoken in, and round"),
		Stepped.Num() > 1 && Stepped.Last() == TEXT("All") && Stepped.Contains(TEXT("Trade")) && !Stepped.Contains(TEXT("Fellows")));
	Focus->OnClicked.Broadcast();
	TestNotNull(TEXT("The button opens the kit menu"), UAcUiContextMenu::GetOpenMenu());
	TestFalse(TEXT("Selected is disabled with no target"), Selected->GetIsEnabled());
	TestFalse(TEXT("Fellows is disabled without a fellowship"), Fellows->GetIsEnabled());
	TestTrue(TEXT("Trade is available"), Trade->GetIsEnabled());
	Trade->OnClicked.Broadcast();
	TestNull(TEXT("Choosing an available row closes the menu"), UAcUiContextMenu::GetOpenMenu());
	TestEqual(TEXT("The button shows the chosen route"), Focus->GetLabel().ToString(), FString(TEXT("Trade")));
	TestEqual(TEXT("Plain text uses that route"), FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("Test line")),
		FString(TEXT("/trade Test line")));
	TestEqual(TEXT("An explicit command keeps its route"), FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("/say Test line")),
		FString(TEXT("/say Test line")));

	FAcUiSelection Target;
	Target.bValid = true;
	Target.bHasTarget = true;
	Target.SelectedIid = 0x7A9B4012u;
	Target.Name = TEXT("Professor of Life Magic");
	FAcUiModelTestAccess::SetSelection(*Fixture.Model, Target);
	Focus->OnClicked.Broadcast();
	TestTrue(TEXT("An NPC enables Tell to Selected"), Selected->GetIsEnabled());
	Selected->OnClicked.Broadcast();
	TestEqual(TEXT("The selected target is named on the button"), Focus->GetLabel().ToString(),
		FString(TEXT("Tell: Professor of Life Magic")));
	uint32 Recipient = 0;
	TestEqual(TEXT("The tell goes through chat dispatch"), FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("level one"), &Recipient),
		FString(TEXT("/tell Professor of Life Magic, level one")));
	TestEqual(TEXT("The tell captures its recipient IID"), Recipient, static_cast<uint32>(Target.SelectedIid));

	FAcUiModelTestAccess::SetSelection(*Fixture.Model, FAcUiSelection{});
	TestTrue(TEXT("Losing a selected tell target never sends the draft to All"),
		FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("private message"), &Recipient).IsEmpty());
	TestEqual(TEXT("Losing the target clears the recipient"), Recipient, 0u);

	UAcSocialDomain* SocialDomain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialModel& Social = *SocialDomain->GetModel();
	const UAcUiButton* Society = FindObject<UAcUiButton>(Chat->WidgetTree, TEXT("ChatTalkSociety"));
	IConsoleVariable* Force = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Native.ForceClassicGdl"));
	if (!TestNotNull(TEXT("The Society row"), Society) || !TestNotNull(TEXT("The forced profile"), Force))
	{
		return false;
	}
	FAcChatRetailTestAccess::KeepTalkFocus(*Chat, Society->GetPayload().Aux);
	TestEqual(TEXT("Society is a route"), FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("Test line")),
		FString(TEXT("/society Test line")));
	const bool bWasForced = Force->GetBool();
	Force->Set(true, ECVF_SetByConsole);
	TestEqual(TEXT("On a server without it, the same choice is ordinary speech"),
		FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("Test line")), FString(TEXT("Test line")));
	Force->Set(bWasForced, ECVF_SetByConsole);
	struct FAllegianceRoute
	{
		const TCHAR* Widget;
		const TCHAR* Command;
	};
	const FAllegianceRoute AllegianceRoutes[] = {
		{TEXT("ChatTalkMonarch"), TEXT("/monarch Test line")},
		{TEXT("ChatTalkPatron"), TEXT("/patron Test line")},
		{TEXT("ChatTalkVassals"), TEXT("/vassals Test line")},
		{TEXT("ChatTalkAllegiance"), TEXT("/a Test line")},
	};
	for (const FAllegianceRoute& Route : AllegianceRoutes)
	{
		const UAcUiButton* Button = FindObject<UAcUiButton>(Chat->WidgetTree, Route.Widget);
		if (!TestNotNull(Route.Widget, Button))
		{
			return false;
		}
		TestFalse(Route.Widget, FAcChatRetailTestAccess::IsTalkFocusEnabled(*Chat, Button->GetPayload().Aux, &Social));
	}
	FAcAllegianceMemberValue Monarch;
	Monarch.ObjectId = 0x50000027u;
	FAcAllegianceMemberValue Patron;
	Patron.ObjectId = 0x50000028u;
	FAcAllegianceMemberValue Vassal;
	Vassal.ObjectId = 0x50000029u;
	FAcUiModelTestAccess::SetSocialAllegiance(Social, 0x50000030u, TEXT("Test allegiance"), Monarch, Patron, {Vassal});
	for (const FAllegianceRoute& Route : AllegianceRoutes)
	{
		const UAcUiButton* Button = FindObject<UAcUiButton>(Chat->WidgetTree, Route.Widget);
		TestTrue(Route.Widget, FAcChatRetailTestAccess::ChooseTalkFocus(*Chat, Button->GetPayload().Aux, Social));
		TestEqual(Route.Widget, FAcChatRetailTestAccess::MakeSubmission(*Chat, TEXT("Test line")), FString(Route.Command));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRetailPointerBlockerTest,
	"Mattekar.UI.Chat.OriginalView.RetailPointerBlocker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRetailPointerBlockerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UOverlay* Frame = NewObject<UOverlay>();
	USizeBox* Blocker = NewObject<USizeBox>();
	Blocker->SetWidthOverride(100.0f);
	Blocker->SetHeightOverride(40.0f);
	Frame->AddChildToOverlay(Blocker);
	const FVector2D ViewportSize(120.0, 60.0);
	FAcUiSlateTestHost SlateHost(Frame->TakeWidget(), ViewportSize);
	// Slate populates the geometry during paint. Keep that step available under -nullrhi.
	FSlateWindowElementList DrawElements(SlateHost.Window);
	SlateHost.Window->PaintWindow(0.0, 0.0f, DrawElements, FWidgetStyle(), true);
	const FGeometry& Geometry = Blocker->GetCachedGeometry();
	const FVector2D Point = Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5f);
	UAcHudPanel::RegisterRetailPointerBlocker(Blocker);
	ON_SCOPE_EXIT { UAcHudPanel::UnregisterRetailPointerBlocker(Blocker); };
	const auto BlocksPointer = [&]
	{
		TArray<UWidget*> Blockers;
		UAcHudPanel::FindPointerBlockersAt(Point, Blockers);
		return Blockers.Contains(Blocker);
	};
	TestTrue(TEXT("The shown frame blocks at its painted position"), BlocksPointer());
	Frame->SetVisibility(ESlateVisibility::Collapsed);
	TestFalse(TEXT("The collapsed frame stops blocking before its next paint"), BlocksPointer());
	Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	TestTrue(TEXT("The shown frame resumes blocking"), BlocksPointer());
	Frame->RemoveChild(Blocker);
	TestFalse(TEXT("The detached surface stops blocking before its next paint"), BlocksPointer());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLocalCommandsTest,
	"Mattekar.UI.Chat.LocalCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLocalCommandsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcChatRetailTestAccess;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	UEditableTextBox* MainEntry = Chat ? Access::Entry(*Chat) : nullptr;
	if (!TestNotNull(TEXT("The chat entry exists"), MainEntry))
	{
		return false;
	}
	const TSharedRef<AcChatRetailWindowTests::FRetailAppearance> Appearance =
		MakeShared<AcChatRetailWindowTests::FRetailAppearance>();
	Chat->SetOriginalViewAppearance(Appearance);
	const TSharedRef<FAcRetailWindow> Window = MakeShared<FAcRetailWindow>(
		Appearance->Data->Source(), Appearance->Data->Resources(), Appearance->Data);
	UAcChatRetailSurface* Floating = CreateWidget<UAcChatRetailSurface>(Chat, UAcChatRetailSurface::StaticClass());
	Floating->Bind(*Chat, Window, 0);
	Floating->MakeFloatingEntry();
	Access::SetFloating(*Chat, *Floating);
	UEditableTextBox* FloatingEntry = FAcChatRetailSurfaceTestAccess::FloatingEntry(*Floating);
	Access::AddSpeech(*Fixture.Domain, TEXT("A"), 1u);
	const FAcChatLogLine Before = Fixture.Domain->GetChatLog().GetLines().Last();
	const int32 SharedCount = Fixture.Domain->GetChatLog().GetLines().Num();
	TestTrue(TEXT("A normal speech line reaches both windows"),
		Access::Shows(*Fixture.Domain, Before, INDEX_NONE) && Access::Shows(*Fixture.Domain, Before, 0));
	FloatingEntry->SetText(FText::FromString(TEXT("/ClEaR ignored")));
	TestTrue(TEXT("Clear is handled locally with no model send"),
		Access::Submit(*Chat, *FloatingEntry, FloatingEntry->GetText().ToString()));
	TestTrue(TEXT("The submitted entry clears"), FloatingEntry->GetText().IsEmpty());
	TestTrue(TEXT("Only the originating retail log clears"),
		Access::Shows(*Fixture.Domain, Before, INDEX_NONE) && !Access::Shows(*Fixture.Domain, Before, 0));
	TestEqual(TEXT("Shared lines are retained"), Fixture.Domain->GetChatLog().GetLines().Num(), SharedCount);
	const TUniquePtr<AcRetailChatSnapshot> Late = MakeUnique<AcRetailChatSnapshot>();
	Late->window_mask = 2;
	Late->windows[1].count = 1;
	Late->windows[1].glyphs[0] = {u'A', 0, 0xFFFFFFFFu};
	Access::ApplyHistory(*Fixture.Domain, *Late);
	TestFalse(TEXT("A late retained snapshot cannot undo clear"), Access::HasHistory(*Fixture.Domain, 0));
	Access::AddSpeech(*Fixture.Domain, TEXT("A1"), 2u);
	TestTrue(TEXT("New speech still arrives after clear"),
		Access::Shows(*Fixture.Domain, Fixture.Domain->GetChatLog().GetLines().Last(), 0));
	const int32 BeforePopupError = Access::CountTab(*Fixture.Domain, AcChatTabs::MainTabId);
	TestTrue(TEXT("Empty popup title is handled locally"), Access::Submit(*Chat, *FloatingEntry, TEXT("/title")));
	const FAcChatLogLine EmptyTitle = Fixture.Domain->GetChatLog().GetLines().Last();
	TestEqual(TEXT("Empty popup title matches stock"), EmptyTitle.Line,
		FString(TEXT("You must provide a new title for the window.")));
	TestTrue(TEXT("Popup errors go only to that retail window"),
		Access::Shows(*Fixture.Domain, EmptyTitle, 0) && !Access::Shows(*Fixture.Domain, EmptyTitle, INDEX_NONE));
	TestEqual(TEXT("A retail popup error stays out of Remastered tabs"),
		Access::CountTab(*Fixture.Domain, AcChatTabs::MainTabId), BeforePopupError);
	Access::Submit(*Chat, *FloatingEntry, TEXT("@TITLE ") + FString::ChrN(99, TEXT('A')));
	TestEqual(TEXT("The 99-unit title has stock's error"), Fixture.Domain->GetChatLog().GetLines().Last().Line,
		FString(TEXT("Window title length cannot exceed 100 characters.")));
	Access::Submit(*Chat, *MainEntry, TEXT("/title"));
	TestEqual(TEXT("Main source is checked before the argument"), Fixture.Domain->GetChatLog().GetLines().Last().Line,
		FString(TEXT("This command must be issued from a popup chat window.")));
	Access::Submit(*Chat, *MainEntry, TEXT("/CLEAR ALL extra"));
	TestFalse(TEXT("All also clears a hidden retail window"),
		Access::Shows(*Fixture.Domain, Fixture.Domain->GetChatLog().GetLines().Last(), 0));
	Chat->SetOriginalViewAppearance(nullptr);
	const FString OtherTab = Fixture.Domain->AddTab();
	Fixture.Domain->AddToolingLine(EAcChatKind::System, 0, TEXT("new line"));
	TestEqual(TEXT("Both Remastered tabs see new text"), Access::CountTab(*Fixture.Domain, OtherTab), 1);
	Fixture.Domain->SelectTab(AcChatTabs::MainTabId);
	Access::Submit(*Chat, *MainEntry, TEXT("/clear"));
	TestEqual(TEXT("The active tab empties"), Access::CountTab(*Fixture.Domain, AcChatTabs::MainTabId), 0);
	TestEqual(TEXT("The other tab retains its line"), Access::CountTab(*Fixture.Domain, OtherTab), 1);
	Fixture.Domain->SelectTab(OtherTab);
	Fixture.Domain->SelectTab(AcChatTabs::MainTabId);
	TestEqual(TEXT("Rebuilding a tab cannot restore old text"), Access::CountTab(*Fixture.Domain, AcChatTabs::MainTabId), 0);
	Access::Submit(*Chat, *MainEntry, TEXT("@CLEAR aLl extra"));
	TestEqual(TEXT("All clears other tabs"), Access::CountTab(*Fixture.Domain, OtherTab), 0);
	const FString NewTab = Fixture.Domain->AddTab();
	TestEqual(TEXT("A newly created tab also respects clear all"), Access::CountTab(*Fixture.Domain, NewTab), 0);
	Access::Submit(*Chat, *MainEntry, TEXT("/title New tab"));
	TestEqual(TEXT("Remastered retains its tab rename menu"), Fixture.Domain->GetChatLog().GetLines().Last().Line,
		FString(TEXT("This command must be issued from a popup chat window.")));
	TestEqual(TEXT("The originating Remastered tab receives its local error"),
		Access::CountTab(*Fixture.Domain, NewTab), 1);
	TestEqual(TEXT("A sibling tab does not receive the local error"), Access::CountTab(*Fixture.Domain, OtherTab), 0);
	TestEqual(TEXT("A sibling tab has no unread local error"), Fixture.Domain->GetUnreadCount(OtherTab), 0);
	TestFalse(TEXT("A Remastered error stays out of retail windows"),
		Access::Shows(*Fixture.Domain, Fixture.Domain->GetChatLog().GetLines().Last(), INDEX_NONE));

	FAcFrameContextV2 Frame;
	Frame.BridgeEpoch = 1;
	Frame.PlayerGuid = 0x123;
	Frame.bInWorld = true;
	Fixture.Domain->TickDomain(Frame, 0.0f);
	Access::Submit(*Chat, *MainEntry, TEXT("/clear all"));
	Access::ApplyHistory(*Fixture.Domain, *Late);
	TestFalse(TEXT("The current session still respects its retained-history cutoff"),
		Access::HasHistory(*Fixture.Domain, 0));
	Frame.PlayerGuid = 0x456;
	Fixture.Domain->TickDomain(Frame, 0.0f);
	Access::ApplyHistory(*Fixture.Domain, *Late);
	TestTrue(TEXT("A character switch on the same bridge accepts its own retained history"),
		Access::HasHistory(*Fixture.Domain, 0));
	TestTrue(TEXT("A character switch also drops Remastered clear cutoffs"),
		Access::CountTab(*Fixture.Domain, OtherTab) > 0);
	return true;
}

#endif
