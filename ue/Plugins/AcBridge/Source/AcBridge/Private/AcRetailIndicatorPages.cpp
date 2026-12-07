#include "AcRetailIndicatorsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcIndicatorsRetailLayout.h"
#include "AcLinkStatusDomain.h"
#include "AcLinkStatusModel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"

// gmLinkStatusUI and gmVitaeUI: layouts, string rows and substitution keys from the player's client.
static constexpr uint32 LinkLayout = 0x2100001D;
static constexpr uint32 LinkRoot = 0x10000167;
static constexpr uint32 LinkText = 0x10000169;
static constexpr uint32 VitaeLayout = 0x21000020;
static constexpr uint32 VitaeRoot = 0x100001C1;
static constexpr uint32 VitaeText = 0x100001C3;
static constexpr uint32 ClosePanel = 0x100000FC;

void UAcRetailIndicatorsDomain::TogglePage(EPage Page)
{
	if (ActivePage == Page)
	{
		ClosePage(Page);
	}
	else
	{
		ActivePage = Page;
		NextLinkPageRefresh = 0.0;
	}
}

void UAcRetailIndicatorsDomain::ClosePage(EPage Page)
{
	if (ActivePage == Page)
	{
		ActivePage.Reset();
	}
	UAcRetailWindowSurface* PageSurface = Page == EPage::Link ? LinkPageSurface.Get() : VitaePageSurface.Get();
	if (UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr; Host && PageSurface)
	{
		Host->ReleasePanelPage(*PageSurface);
	}
}

void UAcRetailIndicatorsDomain::ReleasePages()
{
	ActivePage.Reset();
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	for (UAcRetailWindowSurface* PageSurface : {LinkPageSurface.Get(), VitaePageSurface.Get()})
	{
		if (PageSurface)
		{
			if (Host)
			{
				Host->ReleaseWindow(*PageSurface);
			}
			PageSurface->Bind(nullptr);
		}
	}
	LinkPageWindow.Reset();
	VitaePageWindow.Reset();
}

FString UAcRetailIndicatorsDomain::BuildPageText(EPage Page, const IAcOriginalViewUiAppearance& Appearance) const
{
	const auto Format = [&Appearance](uint32 Row, const TMap<uint32, FString>& Variables = {})
	{
		return Appearance.FormatRetailText(AcIndicatorsRetail::ClientStringTable, Row, Variables);
	};
	if (Page == EPage::Link)
	{
		const UAcLinkStatusDomain* Link = Subsystem ? Subsystem->GetDomain<UAcLinkStatusDomain>() : nullptr;
		const UAcLinkStatusModel* Model = Link ? Link->GetModel() : nullptr;
		const FString Loss = Model && Model->IsValid() && Model->HasPacketLoss()
			? FString::Printf(TEXT("%.2f"), Model->GetPacketLossPercent()) : TEXT("????");
		const FString Latency = Model && Model->IsValid() && Model->HasLatency()
			? FString::FromInt(Model->GetLatencyMs()) : TEXT("????");
		return Format(224604031u) + Format(59747315u) + Format(88608900u) +
			Format(212712083u, {{181953395u, Loss}}) + Format(224691703u, {{347687u, Latency}});
	}
	const UAcCharacterDomain* Character = Subsystem ? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr;
	const UAcCharacterModel* Model = Character ? Character->GetModel() : nullptr;
	const FAcCharacterVitae Vitae = Model && Model->IsValid() ? Model->GetVitae() : FAcCharacterVitae();
	if (!Vitae.bPresent)
	{
		return Format(21159404u);
	}
	const TMap<uint32, FString> Penalty = {{78019172u, FString::FromInt(Vitae.PercentLost)}};
	return Format(73234021u, Penalty) + Format(94782579u, Penalty) +
		Format(231574581u, {{174673717u, FString::Printf(TEXT("%lld"), Vitae.XpToNextPercent)}});
}

void UAcRetailIndicatorsDomain::SyncPage(UAcRetailUiDomain& Host, const IAcOriginalViewUiAppearance& Appearance, double Now)
{
	if (!ActivePage || !Subsystem || !Subsystem->GetWorld())
	{
		return;
	}
	const EPage Page = *ActivePage;
	TSharedPtr<IAcOriginalViewRetailWindow>& PageWindow = Page == EPage::Link ? LinkPageWindow : VitaePageWindow;
	TObjectPtr<UAcRetailWindowSurface>& PageSurface = Page == EPage::Link ? LinkPageSurface : VitaePageSurface;
	const uint32 Root = Page == EPage::Link ? LinkRoot : VitaeRoot;
	if (!PageWindow)
	{
		PageWindow = Appearance.CreateRetailWindow(Page == EPage::Link ? LinkLayout : VitaeLayout, Root);
		if (!PageWindow)
		{
			return;
		}
		PageWindow->SetVisible(Root, true);
	}
	const TWeakObjectPtr<UAcRetailIndicatorsDomain> Weak(this);
	if (!PageSurface)
	{
		PageSurface = CreateWidget<UAcRetailWindowSurface>(Subsystem->GetWorld(), UAcRetailWindowSurface::StaticClass());
		if (!PageSurface)
		{
			return;
		}
		PageSurface->OnButtonClicked = [Weak, Page](uint32 ElementId)
		{
			if (UAcRetailIndicatorsDomain* Domain = Weak.Get(); Domain && ElementId == ClosePanel)
			{
				Domain->ClosePage(Page);
			}
		};
	}
	PageSurface->Bind(PageWindow);
	if (Page == EPage::Vitae || Now >= NextLinkPageRefresh)
	{
		PageWindow->SetWrappedText(Page == EPage::Link ? LinkText : VitaeText, BuildPageText(Page, Appearance));
		NextLinkPageRefresh = Now + 5.0;
	}
	PageSurface->Present();
	FAcRetailPanelPageActions Actions;
	Actions.bRemembersPage = true;
	Actions.Close = [Weak, Page]()
	{
		if (UAcRetailIndicatorsDomain* Domain = Weak.Get())
		{
			Domain->ClosePage(Page);
		}
	};
	Actions.Reopen = [Weak, Page]()
	{
		if (UAcRetailIndicatorsDomain* Domain = Weak.Get())
		{
			Domain->ActivePage = Page;
			Domain->NextLinkPageRefresh = 0.0;
		}
	};
	Host.HostPanelPage(*PageSurface, PageWindow, MoveTemp(Actions));
}
