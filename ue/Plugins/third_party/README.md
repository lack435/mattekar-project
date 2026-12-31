# Third-party rendering plugins (ADR 0042, issue #1147)

Vendor upscaling, frame-generation and latency plugins for the UE 5.8 engine fork. Three
licensors, two routes into a checkout. `tools/third_party_plugins.py` is the
one tool for all of it; `setup.bat` runs it as a bootstrap step; `setup.bat --check` reports
what is installed. Everything here is Win64-only, like the client.

| Folder | In git? | Licence | How it gets here |
|---|---|---|---|
| `AMD/FSR/` | yes (source, trimmed) | MIT | vendored from AMD's `UE-FSR-4_1_1.zip` (`vendor-fsr`) |
| `AMD/FSR/Source/fidelityfx-sdk/Kits/FidelityFX/signedbin/` | no (gitignored DLLs) | AMD binary redistribution, notice installed beside them | fetched file by file from AMD's FidelityFX SDK repository at a release tag (`fetch-fsr`), each pinned in `tools/vendored-binaries.json` |
| `AMD/5.8-LitReactiveShadingModel.patch` | yes | MIT | AMD's optional engine-fork patch (a `LitReactive` shading model for the FSR 3 fallback path); NOT applied -- kept for reference |
| `Intel/XeSS/` | yes (source, trimmed) | MIT | vendored from Intel's `XeSS_UE5.8_Plugin_v3.2.2.zip` (`vendor-xess`) |
| `Intel/XeSS/Source/XeSSSDK/inc/`, `Source/XeSSSDK/lib/`, `Binaries/ThirdParty/`, and `Shaders/Private/FlattenVelocity.usf` | no (gitignored) | Intel Simplified Software License (the shader: Epic's copyright) | fetched from Intel's GitHub release of that same package (`fetch-xess`); the package and each file pinned in `tools/vendored-binaries.json` |
| `NVIDIA/` | **never** (gitignored) | NVIDIA RTX SDK EULA | each developer installs their own download (`install-nvidia`, `setup.bat --nvidia-zip`) |

## Why NVIDIA is developer-supplied

This is the project's reading of the licence that ships inside NVIDIA's package
(`Documentation/NVIDIA RTX SDK EULA.pdf` and `Plugins/DLSS/Source/ThirdParty/NGX/LICENSE.txt`
in the zip; NVIDIA's developer terms at https://developer.nvidia.com/rtx/dlss/get-started).
It is not legal advice; confirm it against the EULA text before a public release.

- **What it allows:** distributing the SDK's redistributable components "in object code
  format" as incorporated into an application, subject to the licence's distribution
  requirements. That is the basis on which DLSS titles ship `nvngx_dlss.dll` and the `sl.*`
  runtime, and on which the packaged Mattekar bundle carries them when built on a machine
  that has the plugins.
- **What it forbids:** disclosing or distributing the SDK in source form, licensing it for
  derivative works, or making it redistributable at no charge. A public repository carrying
  the plugin source, headers and import libraries -- or a bucket we control serving NVIDIA's
  zip -- would be doing that. So nothing from the package is committed here or rehosted.
- **What it obliges at release time** (checklist for whoever cuts a public bundle with DLSS;
  re-read against the package's EULA on 2026-09-27, #1806):
  - Ship only the runtime files the plugins stage (`Binaries/ThirdParty` DLLs), never the
    headers, `.lib`s or source.
  - Keep the pinned plugin version's EULA on file.
  - Do not represent NVIDIA as endorsing the product.
  - **Notices and terms:** the bundle build copies NVIDIA's licence (`NGX/LICENSE.txt`) into
    `licenses/nvidia-rtx-sdk/` and lists it in `THIRD-PARTY-NOTICES.md`
    (`licenses/components.json`), and refuses a bundle with NVIDIA DLLs but no licence. Players
    agree to `TERMS.md`, which carries the "at least as protective" terms (EULA 1.2(v)).
  - **Attribution (6.1(b)):** the NVIDIA marks ("NVIDIA RTX") go on the splash screen, in the
    about box if there is one, and in the credits of a game. Mattekar has no about box. A bundle
    that ships NVIDIA's runtime gets the splash that reads "Uses NVIDIA RTX"
    (`assets/brand/mattekar_splash_rtx.bmp`, made by `tools/make_brand_assets.py` and swapped
    in by `tools/make_product_bundle.py`); the committed splash, for builds without the
    plugins, is plain. The System Menu's
    Credits page lists NVIDIA DLSS, Frame Generation and Reflex with the marks' notice whenever
    the DLSS plugin is in the build (#1809).
  - **Approval (6.2(c)):** each use of the marks goes to NVIDIA as a sample at least one week
    ahead, for written approval. The owner decides whether to send the splash and the Credits
    page before the first public release.
  - **Press releases (6.1(c)):** they reference the NVIDIA RTX SDK and NVIDIA.
  - **Notification:** the supplement's advance notice to NVIDIA (section 4) applies only to a
    commercial release. Mattekar is non-commercial.

A developer who wants DLSS, Reflex or DLSS Frame Generation in their build downloads the
package from NVIDIA under their own EULA acceptance and hands the zip to setup. The
`.uproject` references the NVIDIA plugins as `Optional`, so a clone without them builds and
runs; the player then gets FSR, then the engine's TSR.

The zip's SHA-256 is pinned in `tools/vendored-binaries.json` (`provisioned` list, id
`nvidia-dlss-streamline-plugins`) so every developer builds the same plugin version. The
installer copies only the plugins the client uses -- `DLSS`, `StreamlineNGXCommon`,
`StreamlineCore`, `StreamlineReflex`, `StreamlineDLSSG` -- and drops the prebuilt
`Binaries/Win64` and `Intermediate` folders (UBT rebuilds them for the fork; the
redistributable `Binaries/ThirdParty` DLLs are kept).

Getting it, in the words `setup.bat --check` prints when the package is missing:

```
py tools/third_party_plugins.py status
```

## Why FSR is trimmed the way it is

AMD's plugin source is MIT and 5 MB once the rebuildable output and the SDK documentation
images (76 MB of PNGs nothing builds against) are dropped. The signed FidelityFX DLLs are
83 MB and change on every version bump, so they are not in git history. AMD commits the same
six files to its FidelityFX SDK repository (`Kits/FidelityFX/signedbin`, per release tag), so
`fetch-fsr` downloads each from the tag whose files are byte-identical to the plugin package's
(v2.3.0 for UE-FSR 4.1.1), verifies it against its pin, and installs AMD's binary-redistribution
notice (the tracked `Source/fidelityfx-sdk/LICENSE-FidelityFX-SDK.md`) beside them, as their
terms require. Nothing is rehosted. `README-upstream.md` and `LICENSE.txt` next to the plugin are AMD's own.

## Intel XeSS: what is tracked and what is fetched

Intel ships XeSS (super resolution), XeSS Frame Generation and XeLL (latency reduction) as
one Unreal plugin, published per engine version as a release asset of
[GameTechDev/XeSSUnrealPlugin](https://github.com/GameTechDev/XeSSUnrealPlugin/releases)
(`XeSS_UE5.8_Plugin_v3.2.2.zip`, 251 MB). The package mixes two licences:

- **The plugin itself is MIT** (`Licenses/LICENSE.txt`): the descriptor, every module under
  `Source/` except the SDK's `inc/` and `lib/`, and `Shaders/Private/ExtractUI.usf`. The
  package's other shader, `Shaders/Private/FlattenVelocity.usf`, carries Epic's copyright
  (engine code, not Intel's), so it is fetched with the SDK below and never published here.
  `vendor-xess` tracks the MIT files,
  with the icon, Intel's licence texts (`Licenses/`) and the readme. It drops the prebuilt
  `Binaries/Win64` and `Intermediate` (UBT rebuilds them), `Documents/` (PDF and Markdown
  guides), and `Content/`: a string table and its localization that no plugin code reads.
  Without `Content/Localization` the engine only logs that the descriptor's `XeSS`
  localization target has no data, and staging skips it.
- **The SDK is Intel's** (`Licenses/xess-sdk-license.txt`, the Intel Simplified Software
  License; third-party notices in `Licenses/xess-sdk-third-party-programs.txt`): the
  headers (`Source/XeSSSDK/inc`), import libraries (`Source/XeSSSDK/lib`) and runtime DLLs
  (`Binaries/ThirdParty/Win64`: `libxess.dll`, `libxess_dx11.dll`, `libxess_fg.dll`,
  `libxell.dll`). `fetch-xess` downloads the pinned package from Intel's release (cached in
  the shared `dist/third_party/` beside the NVIDIA zip, so linked worktrees do not download
  it again), verifies the package and then every SDK file against its own pin, and
  installs them into those gitignored folders. Nothing is rehosted.

This is the project's reading of the SDK licence, not legal advice:

- **What it allows:** using and redistributing the SDK, which it provides in binary form,
  **unmodified**, provided its copyright notice and terms are reproduced with the
  distribution. A player release carries the four DLLs (the plugin's `XeSSSDK.Build.cs`
  stages them), and the bundle build copies Intel's licence and third-party notices into
  `licenses/intel-xess-sdk/` and lists them in `THIRD-PARTY-NOTICES.md`
  (`licenses/components.json`), next to the plugin's MIT licence (`licenses/intel-xess-plugin/`).
- **What it forbids:** reverse engineering or disassembling the SDK, or
  modifying or altering it or its operation, including at run time; and using Intel's name
  to endorse or promote Mattekar. Nothing here may claim or imply Intel endorsement.
- **Why the SDK is not committed:** each SDK header carries Intel's own banner -- use,
  copy, publish or distribute only as the licence under which it was provided allows, and
  otherwise not without Intel's prior written permission. The licence speaks of software
  "provided in binary form only", so it is not a clear grant to publish the headers in a
  public repository. Fetching them from Intel's own release keeps the repository to the
  MIT plugin source.

## Version bumps

1. AMD: download the new `UE-FSR-x_y_z.zip`; `vendor-fsr --fsr-zip`, then
   `pin amd-fsr-plugin-source <zip>`, then `pin-fsr <sdk-tag> --fsr-zip <zip>` with the
   FidelityFX SDK tag whose `signedbin` matches the package (it refuses a mismatch). Set both
   entries' `version`. `vendor-fsr` rewrites the tree, so re-apply the Mattekar patch below
   (search the new source for `GetCustomPresent()` casts) unless AMD has fixed it upstream --
   check [FidelityFX-SDK#200](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/issues/200)
   and the new version's release notes.
2. Intel: download the new release's UE 5.8 package; `vendor-xess <zip>`, then
   `pin-xess <tag> <zip>` (both manifest entries and every SDK file; without the zip it
   downloads the release asset itself). Re-check the descriptor's `MarketplaceURL` against
   the `.uproject` reference, and the package's `Licenses/` for changed terms.
3. NVIDIA: download the new package; `pin nvidia-dlss-streamline-plugins <zip>` and edit
   `version`/`asset`. Every developer then re-runs `setup.bat --nvidia-zip` with their own copy.
4. Commit the manifest with the change; CI validates its shape, the installer verifies bytes.

The vendored files are AMD's content as shipped, with a few deliberate changes. Text files are
written with LF line endings, which the repo's `text=auto eol=lf` attribute would impose on
commit anyway. One source patch is marked `MATTEKAR PATCH` in
`FFXFrameInterpolationCustomPresent.{h,cpp}` and `FFXFrameInterpolation.cpp` (issues #1721,
#1724): upstream C-style casts whatever custom present the viewport holds to its own
`FFXFrameInterpolationCustomPresent`. With DLSS Frame Generation on, that is Streamline's small
`FStreamlineDLSSGCustomPresent`, and FSR's per-frame Slate hook wrote its status fields past the
end of it from the render and RHI threads, corrupting the heap (crashes and hangs anywhere,
long after the write). The patch keeps a registry of the presents FSR created and resolves the
viewport's present through it, so FSR ignores a present it does not own. The same defect is
reported upstream against FSR 4.1.1 as
[FidelityFX-SDK#200](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/issues/200)
(open, no AMD response as of 2026-09-26). A second patch in `FFXFrameInterpolation.{h,cpp}`
(issues #6507, #10107) is about attaching the presenter. Upstream asserts on 5.8 when the window
has no RHI viewport (an offscreen window); a first fix for that added the draw handler only for
such windows, so normal windows never got a presenter and frame generation silently did nothing.
Now the handler is always added, attaches the presenter on the first draw with interpolation on,
and the plugin logs one warning and sets `r.FidelityFX.FI.NotRunning` when interpolation is on
but 300 drawn frames of the game world in a row were not interpolated. A third patch, in
`FFXFrameInterpolationCustomPresent.{h,cpp}` (#10107): without AMD's swapchain override, the calls
that switch interpolation off lacked the flag the switch-on call sets
(`FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY`), so `ffxConfigure` failed and a check
stopped the game on the first frame that was not interpolated. A fourth patch, in
`FFXFrameInterpolation.{h,cpp}` (#10491): frames drawn while the game window is minimized do not count
as not interpolated, and the first generated frame after a window changes size, which still has the old
size, is copied only where both overlap (upstream asserts that the sizes are equal). Apart from those,
a byte-for-byte copy is always one `vendor-fsr` away from the pinned package.

Both vendors ship their features ENABLED by default. `ue/Config/DefaultEngine.ini` pins the
runtime switches off as the START-UP state (`[SystemSettings]` and the plugins' settings
sections); `AcUpscalerPolicy` (ADR 0042 stages 2-3) then turns the upscaler, Reflex and frame
generation on per player setting, writing above those pins. Two start-up-only decisions stay in
the ini: the FSR D3D12 swapchain override is off (interpolation runs through the RHI present
path; the override waits for stage-4 measurements), and NVIDIA's over-the-air model updates are
off for both DLSS and Streamline. The FSR modules still load, and its D3D12 backend still loads
AMD's DLLs and wraps the DXGI factory at start-up, because AMD exposes no switch for that. Its
frame-interpolation module also hooks Slate and the viewport every frame regardless of the
cvars; the patch above is what keeps that hook off another vendor's custom present. With the
DLSS-FG feature loaded, Streamline installs its own swapchain proxy on GPUs that support it.

### Shipping viewport names (issue #1680)

UE 5.8 disables RHI resource-info initialization in Shipping, leaving viewport texture
names as `None`. Streamline still validates those names while tracking game views for
frame generation, producing an error every frame even though the texture is valid.
`UMattekarGameViewportClient::Draw` queues a render-thread name repair after the engine
selects the current viewport target and before it renders the scene. It names only an
unnamed game-viewport target (`BackbufferReference` for a presentable target, `BufferedRT`
for a separate render target), preserving existing names and resolving the current texture
again each frame so resize and backbuffer rotation work. This is project-owned compatibility
code; NVIDIA's source and error reporting remain unchanged. The metadata regression test
explicitly clears the texture name so the Shipping case is also exercised in the editor.
