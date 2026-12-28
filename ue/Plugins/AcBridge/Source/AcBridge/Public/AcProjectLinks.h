#pragma once

#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcProjectLinks.generated.h"

class UAcUiButton;
class UOverlay;
class UTextBlock;
class UWidget;
class UWidgetTree;
struct FAcUiPayload;

namespace AcWebLink
{
	/** Opens Url in the player's browser and leaves the game up; anything but a plain web address is ignored. */
	void Open(const FString& Url);

#if WITH_DEV_AUTOMATION_TESTS
	/** While set, takes what would have been opened. */
	void SetOpenerForTests(TFunction<void(const FString&)> Opener);
#endif
}

/**
 * Mattekar's own website and Discord (#9991), quiet in the lower right corner over the build stamp, in one place on the
 * server list and on character select. The only owner of the two addresses.
 */
UCLASS()
class UAcProjectLinks final : public UObject
{
	GENERATED_BODY()

public:
	/** Prefix starts its widgets' names: the screens' own controls are found by name. */
	void Build(UWidgetTree& Tree, UOverlay& Layer, const FString& Prefix);
	/** Puts them on the view's margin Edge, in layout units, and over Stamp, the build stamp in the same corner. */
	void Place(float Edge, const UWidget& Stamp);
	/** How far up from the view's foot the panel at the right must end to stay clear of them there. */
	float FindClearance(float Edge, const UWidget& Stamp) const;

	UWidget& GetRow() const { return *Row; }
	UAcUiButton& GetWebsite() const { return *Website; }
	UAcUiButton& GetDiscord() const { return *Discord; }

private:
	void HandleClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient) TObjectPtr<UWidget> Row = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Website = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Discord = nullptr;
};
