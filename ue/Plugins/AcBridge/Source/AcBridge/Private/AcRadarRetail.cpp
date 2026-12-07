#include "AcRadar.h"

#include "AcOriginalViewUiAppearance.h"
#include "AcRadarRetailLayout.h"
#include "AcRadarRetailSurface.h"
#include "AcRetailUiDomain.h"
#include "AcUiModel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"

static USizeBox* FindRadarPanel(const UWidgetTree* Tree)
{
	return Tree ? Cast<USizeBox>(Tree->FindWidget(TEXT("RadarPanel"))) : nullptr;
}

FString AcRadarRetail::FormatCoordinates(float EastWest, float NorthSouth)
{
	const auto Letter = [](float Value, const TCHAR* Positive, const TCHAR* Negative)
	{
		return Value > 0.0f ? Positive : Value < 0.0f ? Negative : TEXT("");
	};
	return FString::Printf(TEXT("%.1f%s,%.1f%s"), FMath::Abs(NorthSouth), Letter(NorthSouth, TEXT("N"), TEXT("S")),
		FMath::Abs(EastWest), Letter(EastWest, TEXT("E"), TEXT("W")));
}

void UAcRadarWidget::SetOriginalViewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
{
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
		? OriginalViewAppearance->CreateRetailWindow(AcRadarRetail::LayoutId, AcRadarRetail::RootKey) : nullptr;
	if (RetailWindow)
	{
		ShowRetailWindow();
	}
}

void UAcRadarWidget::ShowRetailWindow()
{
	USizeBox* Panel = FindRadarPanel(WidgetTree);
	if (!Panel)
	{
		RetailWindow.Reset();
		return;
	}
	if (!RetailSurface)
	{
		RetailSurface = WidgetTree->ConstructWidget<UAcRadarRetailSurface>(UAcRadarRetailSurface::StaticClass(),
			TEXT("RadarRetailWindow"));
	}
	RetailSurface->Bind(*this, RetailWindow,
		OriginalViewAppearance->CreateRetailWindow(AcRadarRetail::TooltipLayoutId, AcRadarRetail::TooltipRootKey));
	if (RetailUiHost && RetailUiHost->IsHosting())
	{
		// Retail's radar on Original View's retail UI host, at its own box (#5387); retail's lock and move handle are
		// retail's own there, not Mattekar's HUD lock and drag.
		RetailHostedOn = RetailUiHost;
		RetailSurface->SetVisibility(ESlateVisibility::Visible);
		UpdateRetailRadar();
		RetailHostedOn->HostWindow(AcRetailUiWindow::Radar, *RetailSurface, RetailWindow);
		return;
	}
	NativePanelContent = Panel->GetContent();
	NativePanelWidth = Panel->GetWidthOverride();
	Panel->SetContent(RetailSurface);
	UpdateRetailRadar();
	// Retail's move handle drags the radar while the HUD is unlocked, as its drag bar does with the UI lock off.
	NativeDragHandle = HudDragHandle;
	SetHudDragHandle(RetailSurface->GetMoveHandle());
}

void UAcRadarWidget::HideRetailWindow()
{
	if (RetailHostedOn && RetailSurface)
	{
		RetailHostedOn->ReleaseWindow(*RetailSurface);
		RetailSurface->SyncHostedLockButton(false);
		RetailSurface->SetVisibility(ESlateVisibility::Visible);
		RetailHostedOn = nullptr;
		RetailSurface->Bind(*this, nullptr);
		RetailWindow.Reset();
		RetailContactIids.Reset();
		// The panel kept its own content and drag handle; the native readout pushes afresh.
		LastCoordinatesVisibility.Reset();
		LastCoordinatesText.Reset();
		return;
	}
	if (USizeBox* Panel = FindRadarPanel(WidgetTree); Panel && NativePanelContent)
	{
		Panel->SetContent(NativePanelContent);
		Panel->SetWidthOverride(NativePanelWidth);
	}
	SetHudDragHandle(NativeDragHandle);
	NativeDragHandle = nullptr;
	if (RetailSurface)
	{
		RetailSurface->Bind(*this, nullptr);
	}
	RetailWindow.Reset();
	NativePanelContent = nullptr;
	RetailContactIids.Reset();
	// The native readout pushes afresh.
	LastCoordinatesVisibility.Reset();
	LastCoordinatesText.Reset();
}

void UAcRadarWidget::UpdateRetailRadar()
{
	UAcUiModel* Model = GetUiModel();
	if (!RetailWindow || !RetailSurface || !Model)
	{
		return;
	}
	const FAcUiRadarState& Radar = Model->GetRadar();
	FAcOriginalViewRadarView View;
	View.RangeMeters = Radar.Range;
	View.HeadingDegrees = Radar.HeadingDegrees;
	View.bBlankBlips = Radar.bBlankBlips;
	RetailContactIids.Reset(Radar.Contacts.Num());
	for (const FAcUiRadarContact& Contact : Radar.Contacts)
	{
		View.Contacts.Add({FVector3f(Contact.Relative), static_cast<uint32>(FMath::Max(Contact.Shape, 0)), Contact.Color,
			Contact.bSelected});
		RetailContactIids.Add(Contact.ObjectIid);
	}
	RetailWindow->SetRadarView(AcRadarRetail::Radar, View);
	// The UI lock: Mattekar's HUD lock (locked, the move handle hidden; unlocked, shown). On the retail UI host it is
	// retail's own lock, the player option the server keeps (re/wire/ui-layout-state.md).
	const bool bUnlocked = RetailHostedOn ? !RetailHostedOn->IsUiLocked() : IsHudLayoutUnlocked();
	RetailWindow->SetState(AcRadarRetail::LockButton, bUnlocked ? AcRadarRetail::UnlockedState : AcRadarRetail::LockedState);
	RetailWindow->SetVisible(AcRadarRetail::MoveHandle, bUnlocked);
	// The coordinates line shows outdoors with the player's coordinates option on, else it goes.
	const bool bCoordinates = Radar.bCoordinatesEnabled && Radar.bCoordinatesValid;
	RetailWindow->SetVisible(AcRadarRetail::Coordinates, bCoordinates);
	if (bCoordinates)
	{
		RetailWindow->SetText(AcRadarRetail::Coordinates,
			AcRadarRetail::FormatCoordinates(Radar.CoordinateEastWest, Radar.CoordinateNorthSouth));
	}
	RetailSurface->Present(Radar);
	if (RetailHostedOn)
	{
		return;
	}
	if (USizeBox* Panel = FindRadarPanel(WidgetTree))
	{
		const FVector2D Size = RetailSurface->GetPresentedSize();
		if (Size.X > 0.0 && !FMath::IsNearlyEqual(Panel->GetWidthOverride(), static_cast<float>(Size.X)))
		{
			Panel->SetWidthOverride(static_cast<float>(Size.X));
		}
	}
}

void UAcRadarWidget::SelectRetailContact(int32 ContactIndex)
{
	UAcUiModel* Model = GetUiModel();
	if (Model && RetailContactIids.IsValidIndex(ContactIndex) && RetailContactIids[ContactIndex] != 0)
	{
		Model->Select(RetailContactIids[ContactIndex]);
	}
}

void UAcRadarWidget::TickHostedRetailRadar(bool bValid)
{
	if (!RetailHostedOn || !RetailSurface)
	{
		return;
	}
	// The radar's validity gate, on the host: an invalid radar presents nothing and takes no input.
	RetailSurface->SetVisibility(bValid ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (bValid)
	{
		UpdateRetailRadar();
	}
	else
	{
		// The blockers count by the button's own visibility, not its collapsed parent's: the lock button stops blocking
		// here, and the next valid present registers it again (the window's controls see the surface collapse).
		RetailSurface->SyncHostedLockButton(false);
		RetailSurface->ClearContactHover();
	}
}
