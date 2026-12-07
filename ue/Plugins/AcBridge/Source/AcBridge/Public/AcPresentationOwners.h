#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class SWidget;
class UWorld;

#if WITH_DEV_AUTOMATION_TESTS
class FAcOriginalViewViewportOwnershipTest;
class FUMGDragDropOp;

/** Track viewport attachments so the purity test can inspect what is visible. */
class FAcPresentationOwners final
{
public:
	void RecordWidget(const TSharedRef<SWidget>& Widget);
	TArray<FString> FindVisibleMattekarWidgets(const UWorld* World) const;

private:
	friend class FAcOriginalViewViewportOwnershipTest;
	static void AppendUnexpectedDragPaint(const FUMGDragDropOp& Drag, const UWorld& World, TArray<FString>& Out);

	TArray<TWeakPtr<SWidget>> ViewportWidgets;
};

/** Apply the historical tag for the regression that proves it grants no exemption. */
void AcMarkRetailPresentation(SWidget& Widget);

#endif
