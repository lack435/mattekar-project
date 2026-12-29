#pragma once

/**
 * The switch for the character select and create screens built around the character (#9476): ac.CharacterScreens.
 * On by default everywhere, the editor included; 0 gives the old screens.
 */
namespace AcCharacterScreens
{
	/** Whether the new screens are on now. The look records they draw from are kept either way (UAcCharacterLookDomain). */
	bool IsEnabled();
}
