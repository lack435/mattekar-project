#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UAcHousingModel;
class UAcSocialModel;

/** Where the Map's Recall list takes the character (#10120), each by the command a player types for it. */
enum class EAcMapRecall : uint8
{
	Lifestone,
	Marketplace,
	Property,
	AllegianceResidence,
	AllegianceHometown,
};

namespace AcMapRecall
{
	/**
	 * The recalls that can apply to the character, as far as the client knows: the server still has the last word. A null or
	 * not yet known model adds none of its own.
	 */
	TArray<EAcMapRecall> Find(const UAcHousingModel* Housing, const UAcSocialModel* Social);
	FString MakeCommand(EAcMapRecall Recall);
	FText GetLabel(EAcMapRecall Recall);
}
