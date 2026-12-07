#include "AcMapP5ProbeWindow.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"

TSharedRef<SWidget> UAcMapP5ProbeWindow::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		WidgetTree->RootWidget = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("IntentionallyIncompleteMapRoot"));
	}
	return UAcMapWindow::RebuildWidget();
}
