#include "AcChat.h"

#include "AcBridgeReader.h"
#include "AcChatDomain.h"
#include "AcChatRetailLayout.h"
#include "AcChatRetailSurface.h"
#include "AcCore/AcUiPanel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Components/EditableTextBox.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "MattekarPlayerSettings.h"

static USizeBox* FindChatFrame(const UWidgetTree* Tree)
{
	return Tree ? Cast<USizeBox>(Tree->FindWidget(TEXT("ChatFrame"))) : nullptr;
}

static uint32 GetRetailLogFontId(const IAcOriginalViewUiAppearance& Appearance, const FString& Face)
{
	// FONT reserves five consecutive chat size enums for each face (re/wire/ui-chat.md).
	static constexpr const TCHAR* FaceNames[] = {
		TEXT("Arial"), TEXT("CourierNew"), TEXT("PalatinoLinotype"), TEXT("Tahoma"), TEXT("TimesNewRoman")
	};
	static constexpr uint32 PalatinoFonts[] = {0x40000002u, 0x40000000u, 0x40000001u, 0x40000004u, 0x40000005u};
	static constexpr uint32 SizeCount = UE_ARRAY_COUNT(PalatinoFonts);
	static_assert(SizeCount == static_cast<uint32>(EAcChatFontSize::ExtraLarge) + 1);
	static constexpr uint32 PalatinoIndex = 2;
	static constexpr uint32 FirstFontEnum = 0x10000004u;
	const uint32 RequestedSize = static_cast<uint32>(GetDefault<UMattekarPlayerSettings>()->GetOriginalViewChatFontSize());
	const uint32 Size = RequestedSize < SizeCount ? RequestedSize : static_cast<uint32>(EAcChatFontSize::Small);
	uint32 FaceIndex = PalatinoIndex;
	for (uint32 Index = 0; Index < UE_ARRAY_COUNT(FaceNames); ++Index)
	{
		if (Face.Equals(FaceNames[Index], ESearchCase::IgnoreCase))
		{
			FaceIndex = Index;
			break;
		}
	}
	if (const uint32 FontId = Appearance.FindRetailFontId(FirstFontEnum + FaceIndex * SizeCount + Size))
	{
		return FontId;
	}
	return PalatinoFonts[Size];
}

FIntRect AcChatRetail::ToggleMaximizeBox(const FIntRect& Box, int32 ScreenHeight, const FAcRetailWindowLimits& Limits,
	TOptional<FIntRect>& RestoreBox)
{
	FIntRect Next = Box;
	if (RestoreBox)
	{
		const int32 MinimumHeight = FMath::Min(Limits.MinHeight.Get(1), ScreenHeight);
		const int32 MaximumHeight = FMath::Clamp(Limits.MaxHeight.Get(ScreenHeight), MinimumHeight, ScreenHeight);
		const int32 RestoredHeight = FMath::Clamp(RestoreBox->Height(), MinimumHeight, MaximumHeight);
		Next.Min.Y = FMath::Clamp(RestoreBox->Min.Y, 0, ScreenHeight - RestoredHeight);
		Next.Max.Y = Next.Min.Y + RestoredHeight;
		RestoreBox.Reset();
		return Next;
	}

	RestoreBox = Box;
	const int32 HalfScreen = ScreenHeight / 2;
	if (Box.Min.Y >= HalfScreen || Box.Max.Y >= ScreenHeight)
	{
		Next.Min.Y = FMath::Max(0, Box.Min.Y - HalfScreen);
	}
	Next.Max.Y = FMath::Min(Next.Min.Y + Box.Height() + HalfScreen, ScreenHeight);
	return Next;
}

void UAcChatWidget::SetOriginalViewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
{
	// Retail has one main chat; a tab's own window keeps the native look.
	if (Role != EAcChatWindowRole::Primary)
	{
		Appearance.Reset();
	}
	if (OriginalViewAppearance == Appearance)
	{
		return;
	}
	OriginalViewAppearance = MoveTemp(Appearance);
	if (RetailWindow)
	{
		HideRetailWindow();
	}
	RetailWindow = OriginalViewAppearance
		? OriginalViewAppearance->CreateRetailWindow(AcChatRetail::LayoutId, AcChatRetail::RootKey) : nullptr;
	if (RetailWindow)
	{
		ShowRetailWindow();
	}
}

void UAcChatWidget::ShowRetailWindow()
{
	USizeBox* Frame = FindChatFrame(WidgetTree);
	if (!Frame || !ChatEntry || !OwnerDomain)
	{
		RetailWindow.Reset();
		return;
	}
	if (!RetailSurface)
	{
		RetailSurface = WidgetTree->ConstructWidget<UAcChatRetailSurface>(UAcChatRetailSurface::StaticClass(),
			TEXT("ChatRetailWindow"));
	}
	CloseMenus();
	RetailSurface->Bind(*this, RetailWindow);
	EntryHome = ChatEntry->GetParent();
	EntryHomeIndex = EntryHome ? EntryHome->GetChildIndex(ChatEntry) : INDEX_NONE;
	const bool bHosted = RetailUiHost && RetailUiHost->IsHosting();
	if (!bHosted)
	{
		NativeFrameSize = FVector2D(Frame->GetWidthOverride(), Frame->GetHeightOverride());
		NativeFrameContent = Frame->GetContent();
		Frame->SetContent(RetailSurface);
	}
	RetailSurface->AdoptEntry(*ChatEntry);
	UpdateChrome();

	// The log as it stands, oldest first, at its newest line.
	RetailLogFontId = GetRetailLogFontId(*OriginalViewAppearance, OwnerDomain->RetailLogFontFace);
	RetailWindow->SetLogFont(AcChatRetail::Log, RetailLogFontId);
	RebuildRetailLog(*RetailWindow, INDEX_NONE);
	RetailWindow->SetState(AcChatRetail::NewTextIndicator, AcChatRetail::NewTextHidden);
	RetailWindow->SetState(AcChatRetail::MaximizeButton, AcChatRetail::Restored);
	RetailSurface->Present();
	if (bHosted)
	{
		// Retail's main chat on Original View's retail UI host, at its own box (#5387).
		RetailHostedOn = RetailUiHost;
		RetailHostedOn->HostWindow(AcRetailUiWindow::MainChat, *RetailSurface, RetailWindow);
		return;
	}
	const FVector2D Size = RetailSurface->GetPresentedSize();
	if (Size.X > 0.0 && Size.Y > 0.0)
	{
		Frame->SetWidthOverride(static_cast<float>(Size.X));
		Frame->SetHeightOverride(static_cast<float>(Size.Y));
	}
}

void UAcChatWidget::RefreshRetailLogFont()
{
	if (!RetailWindow)
	{
		return;
	}
	const uint32 FontId = GetRetailLogFontId(*OriginalViewAppearance, OwnerDomain->RetailLogFontFace);
	if (FontId == RetailLogFontId)
	{
		return;
	}
	RetailLogFontId = FontId;
	RetailWindow->SetLogFont(AcChatRetail::Log, FontId);
	for (UAcChatRetailSurface* Surface : RetailFloatingSurfaces)
	{
		if (Surface)
		{
			Surface->Window->SetLogFont(AcChatRetail::Log, FontId);
		}
	}
}

void UAcChatWidget::HideRetailWindow()
{
	HideRetailFloatingWindows();
	CloseRetailTalkFocus();
	RetailTalkPopup.Reset();
	RetailTalkChoice = INDEX_NONE;
	if (RetailHostedOn && RetailSurface)
	{
		RetailHostedOn->ReleaseWindow(*RetailSurface);
	}
	RetailHostedOn = nullptr;
	USizeBox* Frame = FindChatFrame(WidgetTree);
	if (Frame && NativeFrameContent)
	{
		Frame->SetContent(NativeFrameContent);
		if (NativeFrameSize.X > 0.0 && NativeFrameSize.Y > 0.0)
		{
			Frame->SetWidthOverride(static_cast<float>(NativeFrameSize.X));
			Frame->SetHeightOverride(static_cast<float>(NativeFrameSize.Y));
		}
	}
	if (ChatEntry)
	{
		ChatEntry->SetRenderOpacity(1.0f);
		// Back in its place under the log, as the native tree builds it.
		if (UVerticalBox* Home = Cast<UVerticalBox>(EntryHome))
		{
			if (UVerticalBoxSlot* EntrySlot = Cast<UVerticalBoxSlot>(Home->InsertChildAt(
				FMath::Max(EntryHomeIndex, 0), ChatEntry)))
			{
				EntrySlot->SetHorizontalAlignment(HAlign_Fill);
				EntrySlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
			}
		}
	}
	if (RetailSurface)
	{
		RetailSurface->Bind(*this, nullptr);
	}
	RetailWindow.Reset();
	NativeFrameContent = nullptr;
	EntryHome = nullptr;
	EntryHomeIndex = INDEX_NONE;
	UpdateChrome();
}

void UAcChatWidget::ToggleRetailMaximize()
{
	if (RetailHostedOn)
	{
		RetailHostedOn->ToggleMainChatSizeBox();
	}
}

void UAcChatWidget::AppendRetailLine(const FAcChatLogLine& Line)
{
	if (RetailWindow && OwnerDomain->IsRetailLineVisible(Line, INDEX_NONE))
	{
		AcChatRetail::AppendLine(*RetailWindow, Line);
	}
	AppendRetailFloatingLine(Line);
}

void UAcChatWidget::RebuildRetailLog(IAcOriginalViewRetailWindow& Window, int32 FloatingIndex)
{
	Window.ClearLog(AcChatRetail::Log);
	if (const TArray<FAcOriginalViewTextRun>* Runs = OwnerDomain->FindRetailHistory(FloatingIndex);
		Runs && !Runs->IsEmpty())
	{
		bool bPinned = false;
		Window.AppendLogLine(AcChatRetail::Log, *Runs, bPinned);
	}
	for (const FAcChatLogLine& Line : OwnerDomain->GetChatLog().GetLines())
	{
		if (OwnerDomain->IsRetailLineVisible(Line, FloatingIndex))
		{
			AcChatRetail::AppendLine(Window, Line);
		}
	}
	Window.ScrollLogToEnd(AcChatRetail::Log);
}

bool AcChatRetail::IsTimestampEnabled(const FAcBridgeReader& Reader, int64 PlayerIid)
{
	constexpr uint64 TimestampBit = uint64{1} << AC_PLAYER_OPTION_DISPLAY_TIMESTAMPS;
	uint32 SnapshotSequence = 0u;
	FAcPlayerOptionState Options;
	return PlayerIid > 0 && Reader.ReadPlayerOptions(SnapshotSequence, Options)
		&& Options.bValid && Options.bComplete && Options.PlayerIid == PlayerIid
		&& (Options.SupportedBits & Options.ValueBits & TimestampBit) != 0;
}

void AcChatRetail::AppendLine(IAcOriginalViewRetailWindow& Window, const FAcChatLogLine& Line)
{
	if (Line.RetailTextType == NoTextType || Line.RetailTextType == ScreenTextType)
	{
		return;
	}
	// The client's sentence for speech and tells, else the line in the game's own words; a name retail links is a
	// tag. The producer strips line feeds at either end (ClientSystem::AddTextToScroll).
	const bool bOwnSentence = !Line.RetailText.IsEmpty();
	const FString& Text = bOwnSentence ? Line.RetailText : Line.Line;
	int32 NameStart = bOwnSentence ? Line.RetailNameStart : Line.SpeakerStart;
	int32 NameLength = bOwnSentence ? Line.RetailNameLength : (Line.SpeakerIid != 0 ? Line.SpeakerLength : 0);
	int32 First = 0;
	int32 Last = Text.Len();
	while (First < Last && Text[First] == TEXT('\n'))
	{
		++First;
	}
	while (Last > First && Text[Last - 1] == TEXT('\n'))
	{
		--Last;
	}
	NameStart = FMath::Clamp(NameStart - First, 0, Last - First);
	NameLength = FMath::Clamp(NameLength, 0, Last - First - NameStart);
	const FString Shown = Text.Mid(First, Last - First);
	const uint32 Color = AcCore::GetChatTextColor(static_cast<uint32>(Line.RetailTextType));
	TArray<FAcOriginalViewTextRun> Runs;
	if (!Line.RetailTimestamp.IsEmpty())
	{
		Runs.Add({Line.RetailTimestamp, AcCore::GetChatTextColor(12u), false});
	}
	if (NameLength > 0)
	{
		if (NameStart > 0)
		{
			Runs.Add({Shown.Left(NameStart), Color, false});
		}
		Runs.Add({Shown.Mid(NameStart, NameLength), Color, true});
		if (NameStart + NameLength < Shown.Len())
		{
			Runs.Add({Shown.Mid(NameStart + NameLength), Color, false});
		}
	}
	else if (!bOwnSentence && !Line.Links.IsEmpty())
	{
		int32 Cursor = 0;
		for (const FAcChatLink& Link : Line.Links)
		{
			const int32 Start = FMath::Clamp(Link.Start - First, Cursor, Shown.Len());
			const int32 End = FMath::Clamp(Link.Start + Link.Length - First, Start, Shown.Len());
			if (Start == End)
			{
				continue;
			}
			if (Start > Cursor)
			{
				Runs.Add({Shown.Mid(Cursor, Start - Cursor), Color, false});
			}
			Runs.Add({Shown.Mid(Start, End - Start), Color, false, {Link.Text, TOptional<uint32>(Link.Id)}});
			Cursor = End;
		}
		if (Cursor < Shown.Len())
		{
			Runs.Add({Shown.Mid(Cursor), Color, false});
		}
	}
	else
	{
		Runs.Add({Shown, Color, false});
	}
	// A line that arrives while the log is scrolled up shows the indicator instead of moving the view.
	bool bPinned = false;
	if (Window.AppendLogLine(Log, Runs, bPinned) && !bPinned)
	{
		Window.SetState(NewTextIndicator, NewTextShown);
	}
}

void UAcChatWidget::SubmitRetailEntry()
{
	if (ChatEntry)
	{
		HandleTextCommitted(ChatEntry->GetText(), ETextCommit::OnEnter);
	}
}
