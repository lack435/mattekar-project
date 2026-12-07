#include "AcUiThemeSettings.h"

#include "AcUiTheme.h"

#if WITH_EDITOR
void UAcUiThemeSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	AcUiTheme::Reload();
}
#endif
