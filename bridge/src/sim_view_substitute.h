// sim_view_substitute.h -- #1439 / #1440 / ADR 0044: the view state the skipped world draw owned.
//
// ADR 0044 skips SmartBox::Draw in SIM_ONLY and WORLD_SKIP. Several updates the client would do
// every iteration were written only inside that draw. The camera itself is one of them (#1440):
//
//   * SmartBox::update_viewer (RVA 0x53D80) resolves SmartBox.viewer from the CameraManager
//     smoothing state each frame. It is called only from inside SmartBox::Draw, so with the draw
//     skipped the camera freezes for the whole SIM_ONLY/WORLD_SKIP span (385/s in RENDER, 0/s in
//     SIM_ONLY, live 2026-09-17) and re-converges over several frames -- a visible lerp -- the
//     moment RENDER resumes, e.g. on entering Original View from sim_only. It also means the
//     published camera (GatherCamera reads SmartBox.viewer) is stale for that whole span.
//
// And three more that the client's OWN particle simulation reads every iteration:
//
//   * Render::viewer_pos (static Position, RVA 0x41FF10): the camera the physics measures
//     viewer distance from. SmartBox::RenderNormalMode copies the SmartBox viewer Position
//     into it once per frame; with no draw it freezes at the last rendered camera.
//   * CPhysicsObj viewer distance (+0x24, and the per-part viewer/degrade fields beneath it).
//     The draw refreshes it per drawn object (Render -> CPhysicsObj::UpdateViewerDistance,
//     LScape -> CPhysicsObj::UpdateViewerDistanceRecursive). A particle child physobj is born
//     at FLT_MAX and, with no draw, stays there.
//   * Landcell visibility (CLandCell +0x104, dword). LScape::draw_check_blocks clears it to 0
//     every draw and landcell_check sets it to 1 for cells the client frustum sees.
//
// ParticleEmitter::UpdateParticles -> CPhysicsObj::ShouldDrawParticles reads both (distance
// against the emitter's max, then the cell's IsInView leaf, which for landcells is +0x104), and
// an emitter that fails it is marked degraded_out and never emits. That is #1439: emitters are
// still CREATED from the simulation (CPhysics::UseTime -> update_object -> ScriptManager), the
// bridge captures every create, but nothing new ever emits, while emitters that were admitted
// before the draw stopped keep their stale distance and keep running. Live-verified 2026-09-17
// (re/offsets/particles.md, "Draw-owned inputs").
//
// This module supplies all of them from the FrameSleep-tick publish walk while the draw is
// skipped: it first calls the client's own update_viewer on the live SmartBox so the camera
// advances every tick (no freeze, no resume lerp, and a live published camera), then copies the
// SmartBox viewer Position into Render::viewer_pos exactly as the draw's
// setter does (cell id + Frame; the derived D3D view state it also computes is render-only and
// left alone), calls the client's own UpdateViewerDistanceRecursive on every CObjectMaint object
// the walk just validated (the same function the draw's LScape path calls) and on each of its
// emitters' particle physobjs (which the draw reached as drawn objects in their own right), and
// marks every loaded full-resolution landcell visible. The mirror has no client frustum --
// UE culls with its own camera -- so "everything the client has loaded is in view" is the
// honest state for a headless simulation. In RENDER the draw owns both again and nothing here
// runs.
#pragma once

#include <stdint.h>

// Verify the client sites (update_viewer's prologue, the viewer setter and its call site, the
// recursive update's prologue, and the two flag-write instructions that pin the flag's offset,
// width and values). Idempotent; false leaves the tick a no-op.
bool AcBridge_InstallSimViewSubstitute();
bool AcBridge_SimViewSubstituteAvailable();

// One publish-walk substitution. Main thread, SIM_ONLY / WORLD_SKIP only, after the walk's
// camera gather validated the SmartBox anchors this iteration, with the CObjectMaint pointers
// the walk enumerated this same iteration (no client code has run since). A viewer advance or
// copy that does not land ends the tick before any distance update. Returns true only when the
// camera advance and copy both landed (the camera is coherent) -- the caller re-reads the camera
// for the published frame only on true, so a faulted advance never publishes a torn pose.
bool AcBridge_SimViewSubstituteTick(uintptr_t base, const uintptr_t* objects, uint32_t count);

struct AcSimViewSubstituteStats {
    uint32_t ticks;
    uint32_t viewer_updates;  // #1440: SmartBox::update_viewer reproduced (the draw-owned camera smoothing)
    uint32_t viewer_update_faults;
    uint32_t viewer_copies;   // Render::viewer_pos refreshed from the SmartBox viewer
    uint32_t viewer_faults;
    uint32_t objects_updated;
    uint32_t children_updated; // emitter particle physobjs (not in CObjectMaint)
    uint32_t object_faults;
    uint32_t cells_marked;
    uint32_t cell_faults;
};
void AcBridge_SimViewSubstituteStats(AcSimViewSubstituteStats* out);
