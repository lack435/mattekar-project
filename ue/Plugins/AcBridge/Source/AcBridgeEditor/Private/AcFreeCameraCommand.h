#pragma once

/**
 * F8 during Play in the editor toggles our own free camera (ac.Cine.Free, #10484) instead of ejecting the player.
 * Unreal's Possess or Eject Player moves to Shift+F8 through the project's key file (ue/Config/DefaultEditorSettings.ini),
 * so a binding changed in Editor Preferences still wins. Packaged games have no editor commands; there F8 stays Attributes.
 */
namespace AcFreeCameraCommand
{
	void Register();
	void Unregister();
}
