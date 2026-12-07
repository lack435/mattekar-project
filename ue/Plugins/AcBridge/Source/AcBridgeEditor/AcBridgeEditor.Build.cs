using UnrealBuildTool;

public class AcBridgeEditor : ModuleRules
{
	public AcBridgeEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Zero-warnings gate for our code. Scoped to THIS module so it never forces /WX
		// onto recompiled engine modules (a source/fork build), which would break them.
		// Hosted CI can't build against the engine fork, so this enforces the gate on
		// local/nightly/self-hosted UBT builds. Mirrors the C++/C# projects' settings.
		bWarningsAsErrors = true;
		// bWarningsAsErrors emits a translation-unit-wide /WX, so C4996 deprecations emitted
		// by the ENGINE headers we #include (e.g. Chaos/Sphere.h's own GetRadius->GetRadiusf,
		// attributed to our TU via template instantiation) would fail our build -- that's
		// engine code, not ours. On MSVC the only way to exempt one warning from /WX is to
		// disable it (/wd4996); the "Warning" level emits no flag, so /WX still promotes it
		// (see UBT CppCompileWarnings.cs DeprecationWarningLevel: Off=/wd4996, Warning=null).
		// Trade-off: this also silences deprecation warnings on our own calls (unavoidable --
		// /WX can't tell our deprecation from an engine header's, and Off maps to
		// -Wno-deprecated-declarations on Clang too); every other warning category in our
		// code is still gated. This project builds MSVC-only in practice.
		CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Off;

		PublicDependencyModuleNames.AddRange(new string[] { "Core" });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"DeveloperSettings", // UAcEditorStartupSettings
			"Engine",
			"InputCore",
			"ApplicationCore",  // FPlatformProcess launch helpers
			"ImageCore",        // FImage for the Item Studio tab
			"RenderCore",      // presented-frame readback for ac.FrameRecord
			"RHI",
			"Kismet",          // UKismetSystemLibrary::RaiseScriptError
			"Json",             // stack-toolbar status returned by editor_stack_control.py
			"LevelEditor",      // Tools menu integration
			"Slate",
			"SlateCore",
			"WebBrowser",       // ADR 0023 P0 known Custom-slot claimant proof
			"ToolMenus",
			"UnrealEd",        // GEditor / editor world access
			"ToolsetRegistry", // UToolsetDefinition + registration (Unreal MCP)
			"Niagara",         // UNiagaraSystem for the Niagara edit batch toolset (#4851)
			"NiagaraEditor",   // UNiagaraExternalEditUtilities, the edits the batch applies
			"PythonScriptPlugin", // ExecConsole reports Python completion and exceptions
			"AcBridge",        // the runtime mirror subsystem we introspect
			"AcBridgeCommandlets", // ExecConsole flushes the surface tier save hook after a py command
			"MattekarMeshRepresentation", // shipped meshrep cache directory (AcMeshRepPrecompute commandlet)
			"UMG",
			"UMGEditor",       // committed WBP_AcSettings presentation seam
			"InterchangeCore",         // UInterchangePipelineBase + node container
			"InterchangeFactoryNodes", // mesh/material/texture factory nodes (AcSharedMaterialsPipeline)
			"InterchangeEngine",       // UInterchangeAssetImportData (AcScrubImportPaths commandlet)
			"TargetPlatform",          // the Windows cook target AcPayloadTextureBake builds payload maps for
		});
	}
}
