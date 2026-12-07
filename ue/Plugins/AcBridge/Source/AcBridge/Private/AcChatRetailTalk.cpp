#include "AcChat.h"

#include "AcBridgeSubsystem.h"
#include "AcChatRetailLayout.h"
#include "AcChatRetailSurface.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcSocialModel.h"
#include "AcUiModel.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/World.h"
#include "Styling/SlateBrush.h"

namespace
{
	enum class ETalkFocus : uint8
	{
		Squelch, Monarch, Selected, Patron, All, Vassals, Fellows, Allegiance, General, Trade, Lfg, Roleplay, Society, Olthoi
	};

	struct FTalkFocusRow
	{
		ETalkFocus Focus;
		uint32 Text;
		uint32 Caption;
		const TCHAR* Verb;
	};
}

// The menu's order and separate caption strings come from gmMainChatUI (re/wire/ui-chat.md).
static constexpr FTalkFocusRow GAcRetailTalkRows[] = {
	{ETalkFocus::Squelch,    0x0FACDE34u, 0u,          nullptr},
	{ETalkFocus::Monarch,    0x0B796878u, 0x0AC83FD8u, TEXT("monarch")},
	{ETalkFocus::Selected,   0x0996BD9Eu, 0x06E0DA84u, TEXT("tell")},
	{ETalkFocus::Patron,     0x0AFB675Eu, 0x00C6742Eu, TEXT("patron")},
	{ETalkFocus::All,        0x0DE0DF1Cu, 0x0AAECB75u, nullptr},
	{ETalkFocus::Vassals,    0x05B77893u, 0x06662133u, TEXT("vassals")},
	{ETalkFocus::Fellows,    0x05A0D633u, 0x066FA1D3u, TEXT("fellowship")},
	{ETalkFocus::Allegiance, 0x05D29665u, 0x00ACA975u, TEXT("a")},
	{ETalkFocus::General,    0x049928ACu, 0x07687F4Cu, TEXT("general")},
	{ETalkFocus::Trade,      0x00A2BA45u, 0x07016B15u, TEXT("trade")},
	{ETalkFocus::Lfg,        0x0DE0E997u, 0x0CB74A47u, TEXT("lfg")},
	{ETalkFocus::Roleplay,   0x07F278A9u, 0x0CE722B9u, TEXT("roleplay")},
	{ETalkFocus::Society,    0x01641C19u, 0x04B54BB9u, TEXT("society")},
	{ETalkFocus::Olthoi,     0x0ED07159u, 0x050D6629u, TEXT("olthoi")},
};
static constexpr int32 GAcRetailTalkRowCount = UE_ARRAY_COUNT(GAcRetailTalkRows);
static constexpr uint32 GAcRetailTalkTable = 0x23000001u;
static constexpr uint32 GAcRetailTalkLabel = 0x10000015u;
static constexpr uint32 GAcRetailTalkLayout = 0x21000006u;
static constexpr uint32 GAcRetailTalkPopupKey = 0x1000001Cu;
static constexpr uint32 GAcRetailTalkList = 0x1000001Du;
static constexpr uint32 GAcRetailTalkEntryKey = 0x1000001Eu;
static constexpr uint32 GAcRetailTalkDisabled = 0x0Du;
static constexpr uint32 GAcRetailTalkChecked = 0x10000001u;
static constexpr int32 GAcRetailTalkListHeight = ((GAcRetailTalkRowCount + 1) / 2) * 17 + 2;

static UAcSocialModel* FindAcRetailChatSocialModel(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetSocialModel() : nullptr;
}

static FString FindAcRetailSpeakableName(const UAcUiModel* Model, const UAcSocialModel* Social)
{
	if (Model)
	{
		const FAcUiSelection& Selection = Model->GetSelection();
		if (Selection.bValid && Selection.bHasTarget &&
			(!Social || Selection.SelectedIid != Social->GetPlayerObjectId()) &&
			Selection.SelectedIid >= 0x50000001 && Selection.SelectedIid <= 0x6FFFFFFF)
		{
			return Selection.Name;
		}
	}
	return {};
}

static EAcNativeChatRoom FindRetailTalkRoom(ETalkFocus Focus)
{
	switch (Focus)
	{
	case ETalkFocus::Allegiance: return EAcNativeChatRoom::Allegiance;
	case ETalkFocus::General: return EAcNativeChatRoom::General;
	case ETalkFocus::Trade: return EAcNativeChatRoom::Trade;
	case ETalkFocus::Lfg: return EAcNativeChatRoom::LookingForGroup;
	case ETalkFocus::Roleplay: return EAcNativeChatRoom::Roleplay;
	case ETalkFocus::Society: return EAcNativeChatRoom::Society;
	case ETalkFocus::Olthoi: return EAcNativeChatRoom::Olthoi;
	default: return EAcNativeChatRoom::None;
	}
}

bool UAcChatWidget::IsRetailTalkFocusEnabled(int32 Index) const
{
	if (Index < 0 || Index >= GAcRetailTalkRowCount)
	{
		return false;
	}
	const ETalkFocus Focus = GAcRetailTalkRows[Index].Focus;
	const EAcNativeChatRoom Room = FindRetailTalkRoom(Focus);
	const UWorld* World = GetWorld();
	if (const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr)
	{
		if (const UAcLobbyDomain* Lobby = Bridge->GetDomain<UAcLobbyDomain>(); Lobby && Room != EAcNativeChatRoom::None)
		{
			if (const TOptional<bool> Eligible = Lobby->GetNativeRoomChatEligibility(Room))
			{
				return *Eligible;
			}
		}
	}
	const UAcSocialModel* Social = FindAcRetailChatSocialModel(World);
	switch (Focus)
	{
	case ETalkFocus::Squelch:
		return Social && Social->CanSquelchName(FindAcRetailSpeakableName(BoundModel, Social));
	case ETalkFocus::Selected:
		return !FindAcRetailSpeakableName(BoundModel, Social).IsEmpty();
	case ETalkFocus::Monarch:
		return Social && Social->GetMonarchObjectId() != 0;
	case ETalkFocus::Patron:
		return Social && Social->GetPatronObjectId() != 0;
	case ETalkFocus::Vassals:
		return Social && Social->GetTotalFollowers() > 0;
	case ETalkFocus::Fellows:
		return Social && Social->IsInFellowship();
	case ETalkFocus::Allegiance:
		return Social && Social->IsInAllegiance();
	case ETalkFocus::All:
	case ETalkFocus::General:
	case ETalkFocus::Trade:
	case ETalkFocus::Lfg:
		return true;
	case ETalkFocus::Roleplay:
	case ETalkFocus::Society:
	case ETalkFocus::Olthoi:
		// These routes require room membership, beyond the social state the menu can currently read.
		return false;
	}
	return false;
}

void UAcChatWidget::ToggleRetailTalkFocus()
{
	if (!RetailHostedOn || !RetailWindow || !OriginalViewAppearance)
	{
		return;
	}
	if (RetailTalkPopupSurface && RetailHostedOn->IsHosted(*RetailTalkPopupSurface))
	{
		CloseRetailTalkFocus();
		return;
	}
	FIntRect HostBox(0, 0, 0, 0);
	FIntRect MenuBox(0, 0, 0, 0);
	if (!RetailWindow->FindElementRect(AcChatRetail::TalkFocusMenu, MenuBox) ||
		!RetailHostedOn->FindWindowBox(AcRetailUiWindow::MainChat, HostBox))
	{
		return;
	}
	if (!RetailTalkPopup)
	{
		RetailTalkPopup = OriginalViewAppearance->CreateRetailWindow(GAcRetailTalkLayout, GAcRetailTalkPopupKey);
	}
	if (!RetailTalkPopup)
	{
		return;
	}
	if (!RetailTalkPopupSurface)
	{
		RetailTalkPopupSurface = WidgetTree->ConstructWidget<UAcRetailWindowSurface>(
			UAcRetailWindowSurface::StaticClass(), TEXT("RetailTalkFocusPopup"));
		RetailTalkPopupSurface->TakeWidget();
		const TWeakObjectPtr<UAcChatWidget> WeakChat(this);
		RetailTalkPopupSurface->OnSlotPressed = [WeakChat](uint32 ListId, int32 Index)
		{
			if (UAcChatWidget* Chat = WeakChat.Get(); Chat && ListId == GAcRetailTalkList)
			{
				Chat->ChooseRetailTalkFocus(Index);
			}
		};
	}

	TArray<FAcRetailListRow> Entries;
	Entries.Reserve(GAcRetailTalkRowCount);
	for (int32 Index = 0; Index < GAcRetailTalkRowCount; ++Index)
	{
		const FTalkFocusRow& Row = GAcRetailTalkRows[Index];
		FString Label = RetailTalkPopup->ResolveTableText(GAcRetailTalkTable, Row.Text);
		if (Row.Focus == ETalkFocus::Squelch)
		{
			Label += FindAcRetailSpeakableName(BoundModel, FindAcRetailChatSocialModel(GetWorld()));
		}
		FAcRetailListRow& Entry = Entries.AddDefaulted_GetRef();
		Entry.TemplateKey = GAcRetailTalkEntryKey;
		FAcRetailListField& Field = Entry.Fields.AddDefaulted_GetRef();
		Field.ElementId = GAcRetailTalkEntryKey;
		Field.Text = MoveTemp(Label);
		Entry.State = 1u;
		if (!IsRetailTalkFocusEnabled(Index))
		{
			Entry.State = GAcRetailTalkDisabled;
		}
		else if (Index == RetailTalkChoice)
		{
			Entry.State = GAcRetailTalkChecked;
		}
	}
	const FVector2D ExistingSize = RetailTalkPopup->GetBrush().ImageSize;
	const FIntPoint Origin = HostBox.Min + MenuBox.Min - FIntPoint(0, FMath::RoundToInt32(ExistingSize.Y));
	const FIntPoint Size(FMath::RoundToInt32(ExistingSize.X), GAcRetailTalkListHeight);
	RetailTalkPopup->SetLayoutList(GAcRetailTalkList, GAcRetailTalkLayout, Entries, INDEX_NONE);
	RetailTalkPopup->ResizeRoot(Size);
	RetailTalkPopupSurface->Bind(RetailTalkPopup);
	RetailHostedOn->HostDialog(*RetailTalkPopupSurface, Size, Origin);
	RetailTalkPopupSurface->Present();
	RetailWindow->SetHighlighted(AcChatRetail::TalkFocusMenu, true);
}

void UAcChatWidget::CloseRetailTalkFocus()
{
	if (RetailHostedOn && RetailTalkPopupSurface && RetailHostedOn->IsHosted(*RetailTalkPopupSurface))
	{
		RetailHostedOn->ReleaseWindow(*RetailTalkPopupSurface);
		RetailTalkPopupSurface->Bind(nullptr);
		if (RetailWindow)
		{
			RetailWindow->SetHighlighted(AcChatRetail::TalkFocusMenu, false);
		}
	}
}

void UAcChatWidget::DismissRetailTalkFocusOutside(const FVector2D& ScreenPosition)
{
	if (!RetailHostedOn || !RetailTalkPopupSurface || !RetailHostedOn->IsHosted(*RetailTalkPopupSurface) ||
		RetailTalkPopupSurface->GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return;
	}
	FIntRect MenuBox(0, 0, 0, 0);
	if (RetailWindow && RetailSurface && RetailWindow->FindElementRect(AcChatRetail::TalkFocusMenu, MenuBox))
	{
		const FIntPoint Pixel = RetailSurface->ToWindowPixel(RetailSurface->GetCachedGeometry(), ScreenPosition);
		if (MenuBox.Contains(Pixel))
		{
			return;
		}
	}
	CloseRetailTalkFocus();
}

void UAcChatWidget::ChooseRetailTalkFocus(int32 Index)
{
	if (!RetailWindow || !IsRetailTalkFocusEnabled(Index))
	{
		return;
	}
	const FTalkFocusRow& Row = GAcRetailTalkRows[Index];
	if (Row.Focus == ETalkFocus::Squelch)
	{
		if (UAcSocialModel* Social = FindAcRetailChatSocialModel(GetWorld()))
		{
			Social->SquelchCharacter(FindAcRetailSpeakableName(BoundModel, Social));
		}
	}
	else
	{
		RetailTalkChoice = Index;
		RetailWindow->SetTableText(GAcRetailTalkLabel, GAcRetailTalkTable, Row.Caption);
	}
	CloseRetailTalkFocus();
}

FString UAcChatWidget::MakeRetailTalkCommand(const FString& Text) const
{
	if (!RetailWindow || RetailTalkChoice == INDEX_NONE)
	{
		return Text;
	}
	const FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.IsEmpty() || Trimmed[0] == TEXT('/') || Trimmed[0] == TEXT('@') ||
		Trimmed[0] == TEXT(':') || Trimmed[0] == TEXT(';'))
	{
		return Text;
	}
	const FTalkFocusRow& Row = GAcRetailTalkRows[RetailTalkChoice];
	if (Row.Focus == ETalkFocus::Selected)
	{
		const FString Target = FindAcRetailSpeakableName(BoundModel, FindAcRetailChatSocialModel(GetWorld()));
		return Target.IsEmpty() ? FString{} : FString::Printf(TEXT("/tell %s, %s"), *Target, *Trimmed);
	}
	return Row.Verb ? FString::Printf(TEXT("/%s %s"), Row.Verb, *Trimmed) : Text;
}
