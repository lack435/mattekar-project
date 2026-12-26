#pragma once

#include "CoreTypes.h"

namespace AcCore
{
	struct FCharacterCreation;
	struct FCharacterGenerationTables;
}

/**
 * Colours that go together, for the characters the creator rolls (#9476): retail draws hair, shirt, trousers and shoes
 * each from all it has. The styles stay as rolled, and a colour its DAT does not offer leaves what was rolled there.
 */
namespace AcPreWorldMatchedLook
{
	void Match(const AcCore::FCharacterGenerationTables& Tables, AcCore::FCharacterCreation& InOutChoice);

	/** A bald head gives way to one of the gender's with hair, where it has any: nobody starts bald, only chooses it. */
	void GiveHair(const AcCore::FCharacterGenerationTables& Tables, AcCore::FCharacterCreation& InOutChoice);

	/** Both look the same: face, hair, skin and clothes. */
	bool IsSame(const AcCore::FCharacterCreation& A, const AcCore::FCharacterCreation& B);
}
