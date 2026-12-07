#include "AcPresentationOwners.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcOverlayComposite.h"
#include "AcRetailUiHostWidget.h"
#include "AcTeleportGate.h"
#include "Blueprint/DragDropOperation.h"
#include "Components/Widget.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Children.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	struct FRetailPresentation final : ISlateMetaData
	{
		SLATE_METADATA_TYPE(FRetailPresentation, ISlateMetaData)
	};

}

void AcMarkRetailPresentation(SWidget& Widget)
{
	Widget.FindOrAddMetaData<FRetailPresentation>();
}

void FAcPresentationOwners::RecordWidget(const TSharedRef<SWidget>& Widget)
{
	ViewportWidgets.RemoveAll([](const TWeakPtr<SWidget>& Entry)
	{
		const TSharedPtr<SWidget> Attached = Entry.Pin();
		return !Attached || !Attached->GetParentWidget();
	});
	if (Widget->GetParentWidget())
	{
		ViewportWidgets.AddUnique(Widget);
	}
}

static bool IsObservedCompatibilityPaint(const SWidget& Widget, const UAcBridgeSubsystem* Bridge)
{
	const FName Type = Widget.GetType();
	if (Type == TEXT("SAcRetailSelectionIndicator"))
	{
		// This widget's only paint path uses sprites decoded from the installed DATs.
		return true;
	}
	const UAcLegacyViewDomain* OriginalView = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const UAcOverlayComposite* Decal = Bridge ? Bridge->GetDomain<UAcOverlayComposite>() : nullptr;
	const UAcTeleportGate* Portal = Bridge ? Bridge->GetDomain<UAcTeleportGate>() : nullptr;
	return (OriginalView && OriginalView->OwnsOriginalViewViewportSurface(Widget)) ||
		(Decal && Decal->OwnsDecalSurface(Widget)) || (Portal && Portal->OwnsRetailPortalSurface(Widget));
}

static void AppendVisibleMattekarWidgets(SWidget& Widget, const UAcBridgeSubsystem* Bridge, TArray<FString>& Out)
{
	if (!Widget.GetVisibility().IsVisible() || Widget.GetRenderOpacity() <= 0.0f ||
		&Widget == &SNullWidget::NullWidget.Get() ||
		IsObservedCompatibilityPaint(Widget, Bridge))
	{
		return;
	}
	const FName WidgetType = Widget.GetType();
	if (WidgetType == TEXT("STextBlock") && static_cast<const STextBlock&>(Widget).GetText().IsEmpty())
	{
		return;
	}
	if (WidgetType == TEXT("SObjectWidget"))
	{
		if (const UAcRetailUiHostWidget* Host = Cast<UAcRetailUiHostWidget>(
			static_cast<const SObjectWidget&>(Widget).GetWidgetObject()))
		{
			Host->AppendUnexpectedPaint(Out);
			return;
		}
	}

	// These standard layout widgets only paint their children. The viewport canvas and
	// HUD settle box can remain mounted while the inner HUD visibility gate is collapsed.
	// Other widgets may paint their own surface, even when all of their children are hidden.
	static const FName TransparentHosts[] = {
		TEXT("SConstraintCanvas"), TEXT("SObjectWidget"), TEXT("SAcLayoutSettleBox"),
		TEXT("SBox"), TEXT("SOverlay"), TEXT("SHorizontalBox"), TEXT("SVerticalBox"),
		TEXT("SGridPanel"), TEXT("SUniformGridPanel"), TEXT("SWrapBox"), TEXT("SScaleBox"), TEXT("SDPIScaler")
	};
	for (const FName Host : TransparentHosts)
	{
		if (WidgetType == Host)
		{
			FChildren* Children = Widget.GetChildren();
			for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
			{
				AppendVisibleMattekarWidgets(*Children->GetChildAt(Index), Bridge, Out);
			}
			return;
		}
	}
	Out.AddUnique(Widget.GetTypeAsString());
}

void FAcPresentationOwners::AppendUnexpectedDragPaint(const FUMGDragDropOp& Drag, const UWorld& World,
	TArray<FString>& Out)
{
	const UDragDropOperation* Operation = Drag.GetOperation();
	if (!Operation)
	{
		return;
	}
	const UWidget* WidgetOwner = Operation->GetTypedOuter<UWidget>();
	const UAcBridgeSubsystem* DomainOwner = Operation->GetTypedOuter<UAcBridgeSubsystem>();
	const UWorld* DragWorld = WidgetOwner ? WidgetOwner->GetWorld()
		: DomainOwner ? DomainOwner->GetWorld() : Operation->GetTypedOuter<UWorld>();
	const TSharedPtr<SWidget> Decorator = Drag.GetDefaultDecorator();
	if (DragWorld != &World || !Decorator)
	{
		return;
	}
	// UMG paints the drag decorator separately from the widget tree attached to the viewport.
	TArray<FString> DragSources;
	AppendVisibleMattekarWidgets(*Decorator, World.GetSubsystem<UAcBridgeSubsystem>(), DragSources);
	for (const FString& Source : DragSources)
	{
		Out.AddUnique(FString::Printf(TEXT("UMG drag decorator: %s"), *Source));
	}
}

TArray<FString> FAcPresentationOwners::FindVisibleMattekarWidgets(const UWorld* World) const
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	TArray<FString> Visible;
	for (const TWeakPtr<SWidget>& Entry : ViewportWidgets)
	{
		if (const TSharedPtr<SWidget> Widget = Entry.Pin(); Widget && Widget->GetParentWidget())
		{
			AppendVisibleMattekarWidgets(*Widget, Bridge, Visible);
		}
	}
	if (World && FSlateApplication::IsInitialized())
	{
		if (const TSharedPtr<FDragDropOperation> Drag = FSlateApplication::Get().GetDragDroppingContent();
			Drag && Drag->IsOfType<FUMGDragDropOp>())
		{
			AppendUnexpectedDragPaint(static_cast<const FUMGDragDropOp&>(*Drag), *World, Visible);
		}
	}
	return Visible;
}

#endif
