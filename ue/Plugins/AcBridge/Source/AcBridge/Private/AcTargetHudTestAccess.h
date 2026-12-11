#pragma once

// Automation-test access to the target frame (friended by UAcTargetHudWidget): a test world starts no
// bridge subsystem, so a test binds the models the subsystem would give the frame.

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMagicModel.h"
#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"

struct FAcTargetHudWidgetTestAccess
{
	/** Model, Inventory and Magic bound to the constructed Hud as NativeConstruct binds the subsystem's. */
	static void BindModels(UAcTargetHudWidget& Hud, UAcUiModel& Model, UAcUiInventoryModel& Inventory,
		UAcMagicModel& Magic)
	{
		Hud.BoundModel = &Model;
		Hud.BoundInventoryModel = &Inventory;
		Hud.BoundMagicModel = &Magic;
		Inventory.OnDetailChanged.AddUniqueDynamic(&Hud, &UAcTargetHudWidget::HandleDetailChanged);
		Magic.OnMagicChanged.AddUniqueDynamic(&Hud, &UAcTargetHudWidget::HandleMagicChanged);
		Model.OnSelectionChanged.AddUniqueDynamic(&Hud, &UAcTargetHudWidget::HandleSelectionChanged);
		Model.OnAppraisal.AddUniqueDynamic(&Hud, &UAcTargetHudWidget::HandleAppraisal);
		Hud.ApplySelection(Model.GetSelection());
	}

	/** The player clicks the frame's Examine (the test world sends nothing to a client). */
	static void ClickExamine(UAcTargetHudWidget& Hud)
	{
		Hud.HandleExamineClicked();
	}

	/** #7487, #7751: the player clicks the disclosure tab while the Details show, which folds them. */
	static void ClickCloseDetails(UAcTargetHudWidget& Hud)
	{
		Hud.HandleDetailsToggleClicked();
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
