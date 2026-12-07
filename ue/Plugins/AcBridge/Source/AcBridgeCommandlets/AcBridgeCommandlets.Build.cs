using System.IO;
using UnrealBuildTool;

public class AcBridgeCommandlets : ModuleRules
{
	public AcBridgeCommandlets(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bWarningsAsErrors = true;
		CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Off;

		PublicDependencyModuleNames.AddRange(new string[] { "Core" });
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			"PhysicsCore", // issue #2804: the authored-mesh collision rule reads UBodySetupCore
			"RHI",
			"UnrealEd",
			"MaterialEditor",
			"AssetRegistry",
			"DataValidation", // issue #2770: the world-material weather rule on save
			"PythonScriptPlugin", // issue #4591: the save hook runs authored_surface_tiers.py
			"Slate",              // issue #4591: the save hook's failure notification
			"SlateCore",
			"Niagara",
			"NiagaraShader",
			"AudioMixer", // ADR 0025 PR-H: deterministic master-submix capture
			"NonRealtimeAudioRenderer", // -DeterministicAudio fixed-step mixer
			"AudioExtensions", // USoundWave procedural proxy-data implementation
			"SSL", // OpenSSL SHA-256 binds formal capture inputs to the frozen WAV corpus
			"Json",      // ADR 0025 P3: parse sound_assets.json for the DID registry
			"AcBridge",  // ADR 0025 P3: UAcSoundRegistry (runtime data-asset the generator authors)
			"MattekarRendition", // ADR 0028 P0 native catalog proof commandlet
			"MattekarSettingsBootstrap", // ADR 0028 P1D settings-pair provenance proofs
			"GeometryCore", // #4143: the glTF importer's sRGB-to-linear vertex colour step
			"MeshDescription",
			"StaticMeshDescription",
			"ProceduralMeshComponent",
		});
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");

		// The generator specializes the pinned engine fork's stateless Niagara
		// modules. Runtime code consumes only the saved UNiagaraSystem assets.
		PrivateIncludePaths.Add(Path.Combine(
			EngineDirectory, "Plugins", "FX", "Niagara", "Source", "Niagara", "Internal"));
		PrivateIncludePaths.Add(Path.Combine(
			EngineDirectory, "Plugins", "FX", "Niagara", "Source", "NiagaraShader", "Internal"));
	}
}
