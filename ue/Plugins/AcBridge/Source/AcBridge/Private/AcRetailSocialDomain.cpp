#include "AcRetailSocialDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcServerFeatures.h"
#include "AcSocialDomain.h"
#include "AcSocialRetailLayout.h"
#include "AcUiModel.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"

void UAcRetailSocialDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailSocialDomain::Deinitialize()
{
	Release();
	QuestionSurface = nullptr;
	Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailSocialDomain::OnBridgeLost()
{
	bOpen = false;
	ClearQuestion();
	Release();
	PlayerId = 0;
	BridgeEpoch = 0;
	SelectedPlayerTarget = 0;
	SelectedVassal = 0;
	SelectedFellow = 0;
	SelectedFriend = 0;
	SelectedSquelch.Reset();
	SquelchGeneration = -1;
	FellowshipName.Reset();
	FriendName.Reset();
	SquelchName.Reset();
	ActiveTab = 0;
}

void UAcRetailSocialDomain::Release()
{
	FinishNameEdit(false);
	CancelQuestion();
	if (UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr)
	{
		if (Surface)
		{
			Host->ReleasePanelPage(*Surface);
		}
	}
	if (Surface)
	{
		Surface->Bind(nullptr);
	}
	Window.Reset();
	WindowAppearance.Reset();
	bFriendNameEdited = false;
	Rows.Reset();
}

void UAcRetailSocialDomain::SetOpen(bool bInOpen)
{
	bOpen = bInOpen;
	if (!bOpen)
	{
		FinishNameEdit(false);
		bFriendNameEdited = false;
		CancelQuestion();
	}
}

bool UAcRetailSocialDomain::IsTabOffered(int32 Index) const
{
	return Index < 2 || AcServerFeatures::IsSupported(Subsystem,
		Index == 2 ? AcCore::EServerFeature::Friends : AcCore::EServerFeature::Squelch);
}

bool UAcRetailSocialDomain::ShowTab(int32 Index)
{
	if (Index < 0 || Index >= UE_ARRAY_COUNT(AcSocialRetail::Tabs))
	{
		return false;
	}
	if (!IsTabOffered(Index))
	{
		Index = 0;
	}
	if (ActiveTab != Index)
	{
		FinishNameEdit(true);
		bFriendNameEdited = false;
		CancelQuestion();
		ActiveTab = Index;
		Rows.Reset();
		SquelchRows.Reset();
	}
	SetOpen(true);
	return true;
}

void UAcRetailSocialDomain::SelectFellow(uint32 ObjectId)
{
	const UAcSocialModel* Model = Subsystem ? Subsystem->GetSocialModel() : nullptr;
	if (!Model || !Model->GetFellowshipMembers().ContainsByPredicate(
		[ObjectId](const FAcFellowshipMemberValue& Member) { return Member.ObjectId == ObjectId; }))
	{
		return;
	}
	SelectedFellow = ObjectId;
	if (UAcUiModel* UiModel = Subsystem->GetUiModel())
	{
		UiModel->Select(ObjectId);
	}
}

void UAcRetailSocialDomain::TickDomain(const FAcFrameContextV2& Context, float DeltaTime)
{
	if (PlayerId && (!Context.bInWorld || Context.PlayerGuid != PlayerId || Context.BridgeEpoch != BridgeEpoch))
	{
		OnBridgeLost();
	}
	PlayerId = Context.PlayerGuid;
	BridgeEpoch = Context.BridgeEpoch;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const UAcSocialDomain* Social = Subsystem ? Subsystem->GetSocialDomain() : nullptr;
	const UAcSocialModel* Model = Social ? Social->GetModel() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Host && Host->IsHosting() && Legacy && Context.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance || !Model)
	{
		Release();
		return;
	}
	if (!bOpen)
	{
		if (Surface)
		{
			Host->ReleasePanelPage(*Surface);
		}
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		if (Window)
		{
			Release();
		}
		BuildSocialWindow(Appearance);
		if (!Window)
		{
			return;
		}
	}
	UAcRetailWindowSurface* PageSurface = EnsureSurface();
	if (!PageSurface)
	{
		return;
	}
	PageSurface->Bind(Window);
	const uint32 Selected = Social->GetWorldSelectionIid();
	const UAcUiModel* Ui = Social->GetUiModel();
	SelectedPlayerTarget = Ui && Ui->IsOtherPlayer(Selected) ? Selected : 0u;
	if (!IsTabOffered(ActiveTab))
	{
		ShowTab(0);
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(AcSocialRetail::Tabs); ++Index)
	{
		const AcSocialRetail::FTab& Tab = AcSocialRetail::Tabs[Index];
		Window->SetVisible(Tab.Button, IsTabOffered(Index));
		Window->SetState(Tab.Button, Index == ActiveTab ? AcSocialRetail::OpenTab : AcSocialRetail::ClosedTab);
		Window->SetVisible(Tab.Page, Index == ActiveTab);
	}
	switch (ActiveTab)
	{
	case 0:
		SyncAllegiance(*Social, *Model, *Appearance);
		break;
	case 1:
		SyncFellowship(*Social, *Model, *Appearance);
		break;
	case 2:
		SyncFriends(*Social, *Model);
		break;
	case 3:
		SyncSquelch(*Model);
		break;
	}
	SyncQuestion(*Appearance);
	PageSurface->Present();
	HostSurface(*Host, *PageSurface);
}

void UAcRetailSocialDomain::HostSurface(UAcRetailUiDomain& Host, UAcRetailWindowSurface& PageSurface)
{
	const TWeakObjectPtr<UAcRetailSocialDomain> Weak(this);
	const TWeakObjectPtr<UAcRetailUiDomain> WeakHost(&Host);
	const TWeakObjectPtr<UAcRetailWindowSurface> WeakPage(&PageSurface);
	FAcRetailPanelPageActions Actions;
	Actions.Close = [Weak, WeakHost, WeakPage]()
	{
		if (UAcRetailSocialDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(false);
		}
		UAcRetailUiDomain* PanelHost = WeakHost.Get();
		UAcRetailWindowSurface* Page = WeakPage.Get();
		if (PanelHost && Page)
		{
			// A shortcut can reopen Social before its next tick.
			PanelHost->ReleasePanelPage(*Page);
		}
	};
	Actions.Reopen = [Weak]()
	{
		if (UAcRetailSocialDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(true);
		}
	};
	Host.HostPanelPage(PageSurface, Window, MoveTemp(Actions));
}

void UAcRetailSocialDomain::BuildSocialWindow(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance)
{
	Window = Appearance->CreateRetailWindow(AcSocialRetail::Layout, AcSocialRetail::Root);
	WindowAppearance = Appearance;
	if (!Window)
	{
		return;
	}
	Window->SetVisible(AcSocialRetail::Root, true);
	for (const AcSocialRetail::FTab& Tab : AcSocialRetail::Tabs)
	{
		Window->RegisterTabButton(Tab.Button);
	}
	Window->SetWrappedText(AcSocialRetail::Fellowship::Introduction,
		Window->ResolveTableText(0x23000001u, AcSocialRetail::Fellowship::IntroductionText));
	for (const AcSocialRetail::FOption& Option : AcSocialRetail::Options)
	{
		if (Option.Label)
		{
			Window->SetText(Option.Button, Appearance->FormatRetailText(AcSocialRetail::PlayerOptionStrings, Option.Label, {}));
			const FString Help = FString(ANSI_TO_TCHAR(Option.Label)) + TEXT("_Help");
			Window->SetElementTooltip(Option.Button, Appearance->FormatRetailText(
				AcSocialRetail::PlayerOptionStrings, TCHAR_TO_ANSI(*Help), {}));
		}
	}
}

UAcRetailWindowSurface* UAcRetailSocialDomain::EnsureSurface()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (Surface || !World)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
	if (!Surface)
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcRetailSocialDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailSocialDomain* Domain = Weak.Get())
		{
			Domain->HandleButton(ElementId);
		}
	};
	Surface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
	{
		if (UAcRetailSocialDomain* Domain = Weak.Get())
		{
			Domain->HandleRow(ListId, Index);
		}
	};
	Surface->OnEditPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailSocialDomain* Domain = Weak.Get();
		return Domain && Domain->TryEditName(Pixel);
	};
	Surface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailSocialDomain* Domain = Weak.Get();
		return Domain && Domain->EditNameCharacter(Character);
	};
	Surface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		UAcRetailSocialDomain* Domain = Weak.Get();
		return Domain && Domain->EditNameKey(Event);
	};
	Surface->OnEditFocusLost = [Weak]()
	{
		if (UAcRetailSocialDomain* Domain = Weak.Get())
		{
			Domain->FinishNameEdit(true);
		}
	};
	return Surface;
}

void UAcRetailSocialDomain::HandleRow(uint32 ListId, int32 Index)
{
	if (ActiveTab == 3 && ListId == AcSocialRetail::Squelch::List)
	{
		if (SquelchRows.IsValidIndex(Index))
		{
			SelectedSquelch = SquelchRows[Index];
		}
		return;
	}
	if (!Rows.IsValidIndex(Index))
	{
		return;
	}
	const int64 ObjectId = Rows[Index];
	if (ActiveTab == 0 && ListId == AcSocialRetail::Allegiance::VassalList)
	{
		SelectedVassal = ObjectId;
	}
	else if (ActiveTab == 1 && ListId == AcSocialRetail::Fellowship::List)
	{
		SelectFellow(static_cast<uint32>(ObjectId));
	}
	else if (ActiveTab == 2 && ListId == AcSocialRetail::Friends::List)
	{
		SelectedFriend = ObjectId;
	}
}
