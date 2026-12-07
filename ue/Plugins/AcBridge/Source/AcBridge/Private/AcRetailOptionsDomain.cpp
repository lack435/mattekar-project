#include "AcRetailOptionsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcOptionsRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailOptionsCharacter.h"
#include "AcRetailOptionsChat.h"
#include "AcRetailOptionsConfig.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"

void UAcRetailOptionsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Character = MakeShared<FAcRetailOptionsCharacter>();
	Chat = MakeShared<FAcRetailOptionsChat>();
	Config = MakeShared<FAcRetailOptionsConfig>();
}

void UAcRetailOptionsDomain::Deinitialize()
{
	Release();
	Character.Reset();
	Chat.Reset();
	Config.Reset();
	Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailOptionsDomain::OnBridgeLost()
{
	// The bridge may disconnect after domain deinitialization. Drop the old identity before any tab callback.
	if (Character)
	{
		Character->ClearSession();
	}
	if (Chat)
	{
		Chat->ClearSession();
	}
	if (Config)
	{
		Config->ClearSession();
	}
	SetOpen(false);
	Release();
	PlayerId = 0;
	BridgeEpoch = 0;
	ActiveTab = AcOptionsRetail::GameplayTab;
}

void UAcRetailOptionsDomain::Release()
{
	CloseKeyboard();
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && Surface)
	{
		Host->ReleasePanelPage(*Surface);
	}
	if (Surface)
	{
		Surface->Bind(nullptr);
	}
	if (Character)
	{
		Character->ReleaseRows();
	}
	if (Chat)
	{
		Chat->ReleaseRows();
	}
	if (Config)
	{
		Config->ReleaseRows();
	}
	Window.Reset();
	WindowAppearance.Reset();
}

void UAcRetailOptionsDomain::SetOpen(bool bInOpen)
{
	if (bOpen && !bInOpen)
	{
		LeaveTab(ActiveTab);
	}
	bOpen = bInOpen;
}

void UAcRetailOptionsDomain::LeaveTab(int32 Tab)
{
	if (Character && Tab == AcOptionsRetail::CharacterTab)
	{
		Character->Leave();
	}
	else if (Chat && Tab == AcOptionsRetail::ChatTab)
	{
		Chat->Leave();
	}
	else if (Config && Tab == AcOptionsRetail::ConfigTab)
	{
		Config->Leave();
	}
}

void UAcRetailOptionsDomain::Toggle()
{
	if (KeyboardSurface)
	{
		CloseKeyboard();
		return;
	}
	SetOpen(!bOpen);
}

bool UAcRetailOptionsDomain::ShowTab(int32 Index)
{
	if (Index < 0 || Index >= UE_ARRAY_COUNT(AcOptionsRetail::Tabs))
	{
		return false;
	}
	if (bOpen && Index != ActiveTab)
	{
		LeaveTab(ActiveTab);
	}
	ActiveTab = Index;
	SetOpen(true);
	return true;
}

FDelegateHandle UAcRetailOptionsDomain::RegisterPreferencePreview(const TCHAR* Name,
	TFunction<void(const FString&)> Preview, TFunction<void()> Clear)
{
	return Config ? Config->RegisterPreferencePreview(Name, MoveTemp(Preview), MoveTemp(Clear)) : FDelegateHandle{};
}

void UAcRetailOptionsDomain::UnregisterPreferencePreview(const TCHAR* Name, FDelegateHandle Handle)
{
	if (Config && Handle.IsValid())
	{
		Config->UnregisterPreferencePreview(Name, Handle);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
FAcRetailOptionsConfig& UAcRetailOptionsDomain::GetConfigForTest()
{
	if (!Config)
	{
		Config = MakeShared<FAcRetailOptionsConfig>();
	}
	return *Config;
}
#endif

void UAcRetailOptionsDomain::TickDomain(const FAcFrameContextV2& Context, float DeltaTime)
{
	if (PlayerId && (!Context.bInWorld || Context.PlayerGuid != PlayerId || Context.BridgeEpoch != BridgeEpoch))
	{
		OnBridgeLost();
	}
	PlayerId = Context.PlayerGuid;
	BridgeEpoch = Context.BridgeEpoch;
	if (Subsystem && Context.bInWorld)
	{
		Character->Tick(*Subsystem);
		if (bOpen)
		{
			// The Chat and Config pages read their session only while the window shows them.
			Chat->Tick(*Subsystem);
			Config->Tick(*Subsystem);
		}
	}
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Host && Host->IsHosting() && Legacy && Context.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		// Leaving the host closes the window, as leaving Original View closes retail's pages.
		SetOpen(false);
		Release();
		return;
	}
	if (KeyboardSurface)
	{
		KeyboardSurface->Present();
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
		BuildWindow(Appearance);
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
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(AcOptionsRetail::Tabs); ++Index)
	{
		const AcOptionsRetail::FTab& Tab = AcOptionsRetail::Tabs[Index];
		Window->SetState(Tab.Button, Index == ActiveTab ? AcOptionsRetail::OpenTab : AcOptionsRetail::ClosedTab);
		Window->SetVisible(Tab.Page, Index == ActiveTab);
	}
	if (ActiveTab == AcOptionsRetail::CharacterTab)
	{
		Character->Sync(*Window);
	}
	else if (ActiveTab == AcOptionsRetail::ChatTab)
	{
		Chat->Sync(*Window);
	}
	else if (ActiveTab == AcOptionsRetail::ConfigTab)
	{
		Config->Sync(*Window);
	}
	PageSurface->Present();
	HostSurface(*Host, *PageSurface);
}

void UAcRetailOptionsDomain::HostSurface(UAcRetailUiDomain& Host, UAcRetailWindowSurface& PageSurface)
{
	const TWeakObjectPtr<UAcRetailOptionsDomain> Weak(this);
	const TWeakObjectPtr<UAcRetailUiDomain> WeakHost(&Host);
	const TWeakObjectPtr<UAcRetailWindowSurface> WeakPage(&PageSurface);
	FAcRetailPanelPageActions Actions;
	Actions.Close = [Weak, WeakHost, WeakPage]()
	{
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(false);
		}
		UAcRetailUiDomain* PanelHost = WeakHost.Get();
		UAcRetailWindowSurface* Page = WeakPage.Get();
		if (PanelHost && Page)
		{
			// F11 can reopen the window before its next tick.
			PanelHost->ReleasePanelPage(*Page);
		}
	};
	Actions.Reopen = [Weak]()
	{
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(true);
		}
	};
	Host.HostPanelPage(PageSurface, Window, MoveTemp(Actions));
}

void UAcRetailOptionsDomain::BuildWindow(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance)
{
	Window = Appearance->CreateRetailWindow(AcOptionsRetail::Layout, AcOptionsRetail::Root);
	WindowAppearance = Appearance;
	if (Window)
	{
		Window->SetVisible(AcOptionsRetail::Root, true);
		for (const AcOptionsRetail::FTab& Tab : AcOptionsRetail::Tabs)
		{
			Window->RegisterTabButton(Tab.Button);
		}
	}
}

UAcRetailWindowSurface* UAcRetailOptionsDomain::EnsureSurface()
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
	const TWeakObjectPtr<UAcRetailOptionsDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->HandleButton(ElementId);
		}
	};
	// Stock keeps a press on the Options page (re/wire/ui-input.md, The entered element).
	Surface->OnPressed = [](const FIntPoint&) { return true; };
	Surface->OnHold = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailOptionsDomain* Domain = Weak.Get();
		return Domain && Domain->BeginOptionPress(Pixel);
	};
	Surface->OnHeldMove = [Weak](const FIntPoint& Pixel)
	{
		if (const UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			uint32 ListId = 0;
			if (FAcRetailOptionRows* Rows = Domain->FindActiveOptionRows(ListId))
			{
				Rows->MoveSlider(Pixel);
			}
		}
	};
	Surface->OnHeldEnded = [Weak](bool bCancelled)
	{
		if (const UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			uint32 ListId = 0;
			if (FAcRetailOptionRows* Rows = Domain->FindActiveOptionRows(ListId))
			{
				Rows->EndSlider(bCancelled);
			}
		}
	};
	Surface->OnSlotClicked = [Weak](uint32 ListId, int32)
	{
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->ClickOptionRow(ListId);
		}
	};
	return Surface;
}

FAcRetailOptionRows* UAcRetailOptionsDomain::FindActiveOptionRows(uint32& OutListId) const
{
	if (Character && ActiveTab == AcOptionsRetail::CharacterTab)
	{
		OutListId = AcOptionsCharacter::List;
		return &Character->GetRows();
	}
	if (Chat && ActiveTab == AcOptionsRetail::ChatTab)
	{
		OutListId = AcOptionsChat::List;
		return &Chat->GetRows();
	}
	if (Config && ActiveTab == AcOptionsRetail::ConfigTab)
	{
		OutListId = AcOptionsConfig::List;
		return &Config->GetRows();
	}
	return nullptr;
}

bool UAcRetailOptionsDomain::BeginOptionPress(const FIntPoint& Pixel)
{
	uint32 ListId = 0;
	FAcRetailOptionRows* Rows = FindActiveOptionRows(ListId);
	if (!Rows || !Window)
	{
		return false;
	}
	OptionPressPixel = Pixel;
	uint32 HitListId = 0;
	int32 HitIndex = INDEX_NONE;
	if (!Window->FindItemSlotAt(Pixel, HitListId, HitIndex) || HitListId != ListId)
	{
		Rows->CloseMenu();
		return false;
	}
	if (Rows->BeginSlider(*Window, ListId, Pixel))
	{
		Rows->CloseMenu();
		return true;
	}
	return false;
}

void UAcRetailOptionsDomain::ClickOptionRow(uint32 ListId)
{
	uint32 ActiveListId = 0;
	FAcRetailOptionRows* Rows = FindActiveOptionRows(ActiveListId);
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = WindowAppearance.Pin();
	if (Rows && Window && Surface && Appearance && ListId == ActiveListId)
	{
		Rows->Click(*Window, ListId, OptionPressPixel, *Surface, *Appearance);
	}
}

void UAcRetailOptionsDomain::HandleButton(uint32 ElementId)
{
	if (ElementId == AcOptionsRetail::Close)
	{
		SetOpen(false);
		return;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(AcOptionsRetail::Tabs); ++Index)
	{
		if (ElementId == AcOptionsRetail::Tabs[Index].Button)
		{
			ShowTab(Index);
			return;
		}
	}
	if (ActiveTab == AcOptionsRetail::GameplayTab)
	{
		RunCommand(FindGameplayCommand(ElementId));
	}
	else if (ActiveTab == AcOptionsRetail::CharacterTab)
	{
		Character->HandleButton(ElementId);
	}
	else if (ActiveTab == AcOptionsRetail::ChatTab)
	{
		Chat->HandleButton(ElementId);
	}
	else if (ActiveTab == AcOptionsRetail::ConfigTab)
	{
		Config->HandleButton(ElementId);
	}
}
