namespace DatPipe.Dat;

/// <summary>The client's sound types (retail SoundType: Sound_Invalid = 0 .. Sound_SkillDownVoid = 204),
/// named as the client names them without the Sound_ prefix.</summary>
internal static class SoundTypes
{
    private static readonly string[] Names =
    {
        "Invalid", "Speak1", "Random", "Attack1", "Attack2", "Attack3",
        "SpecialAttack1", "SpecialAttack2", "SpecialAttack3", "Damage1", "Damage2", "Damage3",
        "Wound1", "Wound2", "Wound3", "Death1", "Death2", "Death3",
        "Grunt1", "Grunt2", "Grunt3", "Oh1", "Oh2", "Oh3",
        "Heave1", "Heave2", "Heave3", "Knockdown1", "Knockdown2", "Knockdown3",
        "Swoosh1", "Swoosh2", "Swoosh3", "Thump1", "Smash1", "Scratch1",
        "Spear", "Sling", "Dagger", "ArrowWhiz1", "ArrowWhiz2", "CrossbowPull",
        "CrossbowRelease", "BowPull", "BowRelease", "ThrownWeaponRelease1", "ArrowLand", "Collision",
        "HitFlesh1", "HitLeather1", "HitChain1", "HitPlate1", "HitMissile1", "HitMissile2",
        "HitMissile3", "Footstep1", "Footstep2", "Walk1", "Dance1", "Dance2",
        "Dance3", "Hidden1", "Hidden2", "Hidden3", "Eat1", "Drink1",
        "Open", "Close", "OpenSlam", "CloseSlam", "Ambient1", "Ambient2",
        "Ambient3", "Ambient4", "Ambient5", "Ambient6", "Ambient7", "Ambient8",
        "Waterfall", "LogOut", "LogIn", "LifestoneOn", "AttribUp", "AttribDown",
        "SkillUp", "SkillDown", "HealthUp", "HealthDown", "ShieldUp", "ShieldDown",
        "EnchantUp", "EnchantDown", "VisionUp", "VisionDown", "Fizzle", "Launch",
        "Explode", "TransUp", "TransDown", "BreatheFlaem", "BreatheAcid", "BreatheFrost",
        "BreatheLightning", "Create", "Destroy", "Lockpicking", "UI_EnterPortal", "UI_ExitPortal",
        "UI_GeneralQuery", "UI_GeneralError", "UI_TransientMessage", "UI_IconPickUp", "UI_IconSuccessfulDrop", "UI_IconInvalid_Drop",
        "UI_ButtonPress", "UI_GrabSlider", "UI_ReleaseSlider", "UI_NewTargetSelected", "UI_Roar", "UI_Bell",
        "UI_Chant1", "UI_Chant2", "UI_DarkWhispers1", "UI_DarkWhispers2", "UI_DarkLaugh", "UI_DarkWind",
        "UI_DarkSpeech", "UI_Drums", "UI_GhostSpeak", "UI_Breathing", "UI_Howl", "UI_LostSouls",
        "UI_Squeal", "UI_Thunder1", "UI_Thunder2", "UI_Thunder3", "UI_Thunder4", "UI_Thunder5",
        "UI_Thunder6", "RaiseTrait", "WieldObject", "UnwieldObject", "ReceiveItem", "PickUpItem",
        "DropItem", "ResistSpell", "PicklockFail", "LockSuccess", "OpenFailDueToLock", "TriggerActivated",
        "SpellExpire", "ItemManaDepleted", "TriggerActivated1", "TriggerActivated2", "TriggerActivated3", "TriggerActivated4",
        "TriggerActivated5", "TriggerActivated6", "TriggerActivated7", "TriggerActivated8", "TriggerActivated9", "TriggerActivated10",
        "TriggerActivated11", "TriggerActivated12", "TriggerActivated13", "TriggerActivated14", "TriggerActivated15", "TriggerActivated16",
        "TriggerActivated17", "TriggerActivated18", "TriggerActivated19", "TriggerActivated20", "TriggerActivated21", "TriggerActivated22",
        "TriggerActivated23", "TriggerActivated24", "TriggerActivated25", "TriggerActivated26", "TriggerActivated27", "TriggerActivated28",
        "TriggerActivated29", "TriggerActivated30", "TriggerActivated31", "TriggerActivated32", "TriggerActivated33", "TriggerActivated34",
        "TriggerActivated35", "TriggerActivated36", "TriggerActivated37", "TriggerActivated38", "TriggerActivated39", "TriggerActivated40",
        "TriggerActivated41", "TriggerActivated42", "TriggerActivated43", "TriggerActivated44", "TriggerActivated45", "TriggerActivated46",
        "TriggerActivated47", "TriggerActivated48", "TriggerActivated49", "TriggerActivated50", "HealthDownVoid", "RegenDownVoid",
        "SkillDownVoid",
    };

    /// <summary>The client's name for a sound type, or null when it has none.</summary>
    public static string? Name(uint soundType) => soundType < Names.Length ? Names[soundType] : null;
}