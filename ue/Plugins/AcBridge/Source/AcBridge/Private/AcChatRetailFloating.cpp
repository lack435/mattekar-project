#include "AcChat.h"

#include "AcChatDomain.h"
#include "AcChatRetailLayout.h"
#include "AcChatRetailSurface.h"
#include "AcCore/AcUiLayoutState.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"

static constexpr uint32 ChatStringTable = 0x23000001u;
static constexpr int32 FloatingHistoryLimit = 100;
static constexpr uint32 FloatingTitles[] = {0x0997AF25u, 0x0997AAB5u, 0x0997AA45u, 0x0997AA55u};
// Retail's default Speech, Allegiance, Fellowship and Channels filters (re/wire/ui-chat.md).
static constexpr uint64 FloatingFilters[] = {0x101Cu, 0x40C00u, 0x80000u, 0x78000000u};
static_assert(UE_ARRAY_COUNT(AcRetailUiWindow::FloatingChat) == AcChatRetail::FloatingCount);
static_assert(UE_ARRAY_COUNT(FloatingTitles) == AcChatRetail::FloatingCount);
static_assert(UE_ARRAY_COUNT(FloatingFilters) == AcChatRetail::FloatingCount);

bool AcChatRetail::SelectsFloatingText(int32 Index, int32 TextType)
{
	return Index >= 0 && Index < FloatingCount && TextType >= 0 && TextType < 64 &&
		(FloatingFilters[Index] & (uint64{1} << TextType)) != 0;
}

bool AcChatRetail::SelectsWindowText(int32 FloatingIndex, const FAcChatLogLine& Line)
{
	if (FloatingIndex < INDEX_NONE || FloatingIndex >= FloatingCount)
	{
		return false;
	}
	if (Line.RetailWindowRoutes)
	{
		return (*Line.RetailWindowRoutes & (1u << (FloatingIndex + 1))) != 0;
	}
	return FloatingIndex == INDEX_NONE || SelectsFloatingText(FloatingIndex, Line.RetailTextType);
}

bool AcChatRetail::SelectsFilteredText(int32 FloatingIndex, int32 TextType, TOptional<uint64> Mask)
{
	if (Mask)
	{
		return TextType >= 0 && TextType < 64 && (*Mask & (uint64{1} << TextType)) != 0u;
	}
	return FloatingIndex == INDEX_NONE || SelectsFloatingText(FloatingIndex, TextType);
}

void UAcChatWidget::SyncRetailFloatingWindows()
{
	if (!RetailHostedOn || !RetailWindow)
	{
		return;
	}
	if (RetailFloatingSurfaces.IsEmpty())
	{
		RetailFloatingSurfaces.Init(nullptr, AcChatRetail::FloatingCount);
	}
	if (RetailFloatingSeenLoads.IsEmpty())
	{
		RetailFloatingSeenLoads.Init(0u, AcChatRetail::FloatingCount);
		RetailFloatingScroll.SetNum(AcChatRetail::FloatingCount);
		for (int32 Index = 0; Index < AcChatRetail::FloatingCount; ++Index)
		{
			RetailFloatingHistories.Emplace(FloatingHistoryLimit);
		}
	}
	for (int32 Index = 0; Index < AcChatRetail::FloatingCount; ++Index)
	{
		bool bSavedShown = false;
		if (RetailHostedOn->ConsumeSavedVisibility(AcRetailUiWindow::FloatingChat[Index],
			RetailFloatingSeenLoads[Index], bSavedShown))
		{
			SetRetailFloatingWindowVisible(Index, bSavedShown);
		}
		else if ((RetailFloatingOpen & (1u << Index)) != 0 && !RetailFloatingSurfaces[Index])
		{
			SetRetailFloatingWindowVisible(Index, true);
		}
	}
	SyncRetailChatOpacities();
	SyncRetailChatTitles();
}

void UAcChatWidget::SyncRetailChatTitles()
{
	const AcCore::FPlayerDescriptionGameplayOptions* Options =
		RetailHostedOn ? RetailHostedOn->FindNativeGameplayOptions() : nullptr;
	RetailFloatingTitles.SetNum(AcChatRetail::FloatingCount);
	for (int32 Index = 0; Index < RetailFloatingSurfaces.Num(); ++Index)
	{
		if (UAcChatRetailSurface* Surface = RetailFloatingSurfaces[Index])
		{
			const AcCore::FUiWindowOptions Saved = Options ? AcCore::FindUiWindowOptions(*Options, Index + 2) :
				AcCore::FUiWindowOptions{};
			const FString Title = Saved.ChatTitle ? FString(UTF16_TO_TCHAR(Saved.ChatTitle->c_str())) :
				Surface->Window->ResolveTableText(ChatStringTable, FloatingTitles[Index]);
			if (RetailFloatingTitles[Index] != Title)
			{
				RetailFloatingTitles[Index] = Title;
				Surface->Window->SetText(AcChatRetail::FloatingTitle, Title);
			}
		}
	}
}

void UAcChatWidget::SyncRetailChatOpacities()
{
	if (!RetailHostedOn)
	{
		return;
	}
	float Rest = 0.0f;
	float Active = 0.0f;
	if (RetailSurface)
	{
		RetailHostedOn->FindChatOpacity(AcRetailUiWindow::MainChat, Rest, Active);
		RetailSurface->SetOpacities(Rest, Active);
	}
	for (int32 Index = 0; Index < RetailFloatingSurfaces.Num(); ++Index)
	{
		if (UAcChatRetailSurface* Surface = RetailFloatingSurfaces[Index])
		{
			RetailHostedOn->FindChatOpacity(AcRetailUiWindow::FloatingChat[Index], Rest, Active);
			Surface->SetOpacities(Rest, Active);
		}
	}
}

void UAcChatWidget::HideRetailFloatingWindows()
{
	for (int32 Index = 0; Index < RetailFloatingSurfaces.Num(); ++Index)
	{
		UAcChatRetailSurface* Surface = RetailFloatingSurfaces[Index];
		if (!Surface)
		{
			continue;
		}
		RetailFloatingScroll[Index] = Surface->Window->GetUnpinnedLogScroll(AcChatRetail::Log);
		RetailFloatingHistories[Index].EndRecall();
		if (RetailHostedOn && RetailHostedOn->IsHosted(*Surface))
		{
			if (Surface->AdoptedEntry && Surface->AdoptedEntry->HasKeyboardFocus())
			{
				RestoreChatEntryFocusToGameplay();
			}
			RetailHostedOn->ReleaseWindow(*Surface);
		}
	}
	RetailFloatingSurfaces.Reset();
	RetailFloatingTitles.Reset();
}

void UAcChatWidget::ToggleRetailFloatingWindow(int32 Index)
{
	if (RetailFloatingSurfaces.IsValidIndex(Index))
	{
		ShowRetailFloatingWindowByPlayer(Index, (RetailFloatingOpen & (1u << Index)) == 0);
	}
}

void UAcChatWidget::ShowRetailFloatingWindowByPlayer(int32 Index, bool bVisible)
{
	SetRetailFloatingWindowVisible(Index, bVisible);
	if (RetailHostedOn && RetailFloatingSurfaces.IsValidIndex(Index))
	{
		// The retail client's own window follows (a saved layout's seed at login is not the player's and goes nowhere).
		RetailHostedOn->ForwardWindowVisibility(AcRetailUiWindow::FloatingChat[Index],
			(RetailFloatingOpen & (1u << Index)) != 0);
	}
}

void UAcChatWidget::SetRetailFloatingWindowVisible(int32 Index, bool bVisible)
{
	if (!RetailHostedOn || !RetailWindow || !RetailFloatingSurfaces.IsValidIndex(Index))
	{
		return;
	}
	TObjectPtr<UAcChatRetailSurface>& Surface = RetailFloatingSurfaces[Index];
	const bool bCreate = bVisible && !Surface;
	if (bCreate)
	{
		const TSharedPtr<IAcOriginalViewRetailWindow> Window = OriginalViewAppearance->CreateRetailWindow(
			AcChatRetail::FloatingLayoutId, AcChatRetail::FloatingRootKey);
		if (!Window)
		{
			return;
		}
		Window->SetText(AcChatRetail::FloatingTitle, Window->ResolveTableText(ChatStringTable, FloatingTitles[Index]));
		Window->SetLogFont(AcChatRetail::Log, RetailLogFontId);
		RebuildRetailLog(*Window, Index);
		Window->SetState(AcChatRetail::NewTextIndicator, AcChatRetail::NewTextHidden);
		Surface = WidgetTree->ConstructWidget<UAcChatRetailSurface>(UAcChatRetailSurface::StaticClass());
		Surface->Bind(*this, Window, Index);
		Surface->MakeFloatingEntry();
	}
	const uint8 Bit = static_cast<uint8>(1u << Index);
	if (bVisible)
	{
		RetailFloatingOpen |= Bit;
		if (!RetailHostedOn->IsHosted(*Surface))
		{
			RetailHostedOn->HostWindow(AcRetailUiWindow::FloatingChat[Index], *Surface, Surface->Window);
			if (bCreate && RetailFloatingScroll[Index])
			{
				Surface->Window->ScrollLogToOffset(AcChatRetail::Log, *RetailFloatingScroll[Index]);
			}
			Surface->Present();
		}
	}
	else
	{
		RetailFloatingOpen &= ~Bit;
		if (Surface && RetailHostedOn->IsHosted(*Surface))
		{
			if (Surface->AdoptedEntry && Surface->AdoptedEntry->HasKeyboardFocus())
			{
				RestoreChatEntryFocusToGameplay();
			}
			RetailHostedOn->ReleaseWindow(*Surface);
		}
	}
	RetailWindow->SetState(AcChatRetail::FirstFloatingButton + static_cast<uint32>(Index),
		bVisible ? AcChatRetail::FloatingButtonShown : AcChatRetail::FloatingButtonHidden);
}

void UAcChatWidget::AppendRetailFloatingLine(const FAcChatLogLine& Line)
{
	for (int32 Index = 0; Index < RetailFloatingSurfaces.Num(); ++Index)
	{
		if (UAcChatRetailSurface* Surface = RetailFloatingSurfaces[Index]; Surface &&
			OwnerDomain->IsRetailLineVisible(Line, Index))
		{
			AcChatRetail::AppendLine(*Surface->Window, Line);
		}
	}
}

void UAcChatWidget::RefreshRetailHistory(bool bPreserveSelection)
{
	const auto Refresh = [this, bPreserveSelection](UAcChatRetailSurface& Surface, int32 FloatingIndex)
	{
		IAcOriginalViewRetailWindow& Window = *Surface.Window;
		const TOptional<int32> Scroll = Window.GetUnpinnedLogScroll(AcChatRetail::Log);
		if (bPreserveSelection)
		{
			Window.RebuildLogPreservingSelection(AcChatRetail::Log,
				[this, &Window, FloatingIndex] { RebuildRetailLog(Window, FloatingIndex); });
		}
		else
		{
			RebuildRetailLog(Window, FloatingIndex);
		}
		if (Scroll)
		{
			Window.ScrollLogToOffset(AcChatRetail::Log, *Scroll);
		}
		Surface.Present();
	};
	if (RetailWindow && RetailSurface)
	{
		Refresh(*RetailSurface, INDEX_NONE);
	}
	for (int32 Index = 0; Index < RetailFloatingSurfaces.Num(); ++Index)
	{
		if (UAcChatRetailSurface* Surface = RetailFloatingSurfaces[Index])
		{
			Refresh(*Surface, Index);
		}
	}
}
