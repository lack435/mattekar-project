// d3dservice_hook.cpp -- ADR 0008 B2b. Intercept Decal's D3DService COM API and mirror every
// live world-anchored marker into the shared-memory AcMarkers channel, so UE can re-emit them.
//
// D3DService is a COM in-proc server (CLSID CService -> ID3DService); plugins create markers via
// ID3DService creators (PointTo*/MarkObjectWith*/MarkCoordsWith*/NewD3DObj), each returning an
// ID3DObj they then configure (AnchorTo*/Orient*/SetShape/SetIcon/Set*Text/color/scale/visible).
// Both are dual interfaces whose vtables are SHARED across instances (the class vtable), so we
// CoCreate one throwaway instance to resolve the method CODE addresses and MinHook them once --
// which then intercepts EVERY caller on ANY instance (confirmed early-bound/vtable in B2a).
// We key each marker by its ID3DObj* and publish the live set (visible ones included) each change.
//
// Threading: D3DService calls + the EndScene tick + install are all on the client's render/main
// thread; teardown runs on the eject thread. A CRITICAL_SECTION guards the map (never held across
// a trampoline), and an in-flight counter lets teardown drain executing detours before ripping
// hooks. See re/offsets/d3dservice-api.md for the full API map + vtable slots.

#include <windows.h>
#include <objbase.h>
#include <cstdint>
#include <cstring>
#include "MinHook.h"
#include "d3dservice_hook.h"
#include "d3dservice_slot_policy.h"
#include "diag_log.h"

namespace {
    const GUID CLSID_CService   = { 0xF0CC07A0, 0x2C89, 0x4FA4, { 0x93,0x56,0x71,0x46,0x65,0xBC,0x2F,0x8B } };
    const GUID IID_ID3DService  = { 0x0BB41679, 0x549E, 0x4916, { 0x8B,0x70,0x6A,0x7B,0x3C,0xA1,0xA3,0x1C } };

    // ID3DObj vtable slots we hook (declaration order; see re/offsets/d3dservice-api.md).
    enum { O_RELEASE = 2, O_SETICON = 7, O_SETSHAPE = 10, O_SET2DTEXT = 13, O_SET3DTEXT = 14,
           O_SETSCALE = 15, O_PUTCOLOR = 25, O_PUTCOLOR2 = 27, O_ANCHOROBJ = 30, O_ANCHORCOORDS = 31,
           O_ORIENTCAM = 40, O_ORIENTPLAYER = 41, O_ORIENTOBJ = 42, O_ORIENTCOORDS = 43,
           O_PUTVISIBLE = 47 };
    // ID3DService creator slots.
    enum { S_NEWOBJ = 7, S_POINTOBJ = 8, S_POINTCOORDS = 9, S_MARKOBJICON = 10, S_MARKOBJSHAPE = 12,
           S_MARKOBJ2DTEXT = 14, S_MARKOBJ3DTEXT = 15, S_MARKCOICON = 16, S_MARKCOSHAPE = 18,
           S_MARKCO2DTEXT = 20, S_MARKCO3DTEXT = 21 };

    AcMarkers* g_markers = nullptr;
    bool g_installed = false;
    IUnknown* g_svc = nullptr;      // throwaway service: keeps D3DService loaded + source of vtables
    void** g_objVtbl = nullptr;     // ID3DObj class vtable (resolved at install, else lazily)
    volatile bool g_needObjHooks = false;
    bool g_objHooksInstalled = false;
    CRITICAL_SECTION g_lock; bool g_lockInit = false;
    bool g_dirty = false;          // guarded by g_lock (set in detours, read/cleared in the tick)
    volatile LONG g_inFlight = 0;  // detours executing -- teardown drains this before ripping hooks

    // RAII: bracket a detour so teardown can wait for all in-flight detours to finish before
    // MH_RemoveHook frees the trampolines (mirrors overlay_capture's g_inFlight -- prevents a
    // UAF/crash when the eject thread tears down while a plugin is mid-call on the render thread).
    struct InFlight { InFlight() { _InterlockedIncrement(&g_inFlight); } ~InFlight() { _InterlockedDecrement(&g_inFlight); } };

    AcD3DServiceSlotTable<AC_BRIDGE_MAX_MARKERS> g_slotTable;

    int FindSlot(void* key) { return g_slotTable.Find(key); }
    int CreateFresh(void* key) { return g_slotTable.CreateFresh(key); }
    void RemoveSlot(void* key) { g_slotTable.Remove(key); }

    // Copy a BSTR (OLECHAR*, NUL-terminated) into a UTF-8 fixed buffer.
    void CopyBstr(char* dst, int dstsz, void* bstr) {
        dst[0] = 0;
        if (!bstr) return;
        int n = WideCharToMultiByte(CP_UTF8, 0, (const wchar_t*)bstr, -1, dst, dstsz, nullptr, nullptr);
        if (n <= 0) dst[0] = 0; else dst[dstsz - 1] = 0;
    }

    void PublishLocked() {
        if (!g_markers) return;
        AcBridge_MarkersBegin(g_markers);
        uint32_t n = 0;
        for (unsigned i = 0; i < AC_BRIDGE_MAX_MARKERS && n < AC_BRIDGE_MAX_MARKERS; i++)
            if (g_slotTable.entries[i].used)
                g_markers->markers[n++] = g_slotTable.entries[i].marker;
        g_markers->count = n;
        AcBridge_MarkersEnd(g_markers);
    }

    // ---- trampolines (typed per signature; stdcall == COM on x86) ----
    typedef HRESULT(STDMETHODCALLTYPE* NewObjFn)(void*, void**);
    typedef HRESULT(STDMETHODCALLTYPE* PointObjFn)(void*, int, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* PointCoFn)(void*, float, float, float, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* MarkObjIconFn)(void*, int, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* MarkObjShapeFn)(void*, int, int, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* MarkObjTextFn)(void*, int, void*, void*, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* MarkCoIconFn)(void*, float, float, float, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* MarkCoShapeFn)(void*, float, float, float, int, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* MarkCoTextFn)(void*, float, float, float, void*, void*, int, void**);
    typedef HRESULT(STDMETHODCALLTYPE* SetIntFn)(void*, int);
    typedef HRESULT(STDMETHODCALLTYPE* SetFloatFn)(void*, float);
    typedef HRESULT(STDMETHODCALLTYPE* SetTextFn)(void*, void*, void*, int);
    typedef HRESULT(STDMETHODCALLTYPE* AnchorObjFn)(void*, int, float, float, float, float);
    typedef HRESULT(STDMETHODCALLTYPE* AnchorCoFn)(void*, float, float, float);
    typedef HRESULT(STDMETHODCALLTYPE* OrientCamFn)(void*, int);
    typedef HRESULT(STDMETHODCALLTYPE* OrientObjFn)(void*, int, float, int);
    typedef HRESULT(STDMETHODCALLTYPE* OrientCoFn)(void*, float, float, float, int);
    typedef ULONG(STDMETHODCALLTYPE* ReleaseFn)(void*);

    NewObjFn      o_NewObj = nullptr;
    PointObjFn    o_PointObj = nullptr;
    PointCoFn     o_PointCo = nullptr;
    MarkObjIconFn o_MarkObjIcon = nullptr;
    MarkObjShapeFn o_MarkObjShape = nullptr;
    MarkObjTextFn o_MarkObj2DText = nullptr, o_MarkObj3DText = nullptr;
    MarkCoIconFn  o_MarkCoIcon = nullptr;
    MarkCoShapeFn o_MarkCoShape = nullptr;
    MarkCoTextFn  o_MarkCo2DText = nullptr, o_MarkCo3DText = nullptr;
    SetIntFn      o_SetIcon = nullptr, o_SetShape = nullptr, o_PutColor = nullptr, o_PutColor2 = nullptr, o_PutVisible = nullptr;
    SetFloatFn    o_SetScale = nullptr;
    SetTextFn     o_Set2DText = nullptr, o_Set3DText = nullptr;
    AnchorObjFn   o_AnchorObj = nullptr;
    AnchorCoFn    o_AnchorCo = nullptr;
    OrientCamFn   o_OrientCam = nullptr, o_OrientPlayer = nullptr;
    OrientObjFn   o_OrientObj = nullptr;
    OrientCoFn    o_OrientCo = nullptr;
    ReleaseFn     o_Release = nullptr;

    // Note the ID3DObj vtable the first time a creator hands us a marker, so the tick can install
    // the setter hooks OUTSIDE any D3DService detour (MinHook isn't re-entrant-safe). No-op once
    // install-time resolution (via a throwaway NewD3DObj) already captured the class vtable.
    void NoteObj(void* obj) {
        if (!g_objHooksInstalled && !g_needObjHooks && obj) {
            g_objVtbl = *reinterpret_cast<void***>(obj);
            g_needObjHooks = true;
        }
    }
    // The created ID3DObj* from a creator's [out,retval] on success (else null).
    void* Created(HRESULT hr, void** pp) { return (SUCCEEDED(hr) && pp && *pp) ? *pp : nullptr; }

    // Convenience methods construct/configure an ID3DObj inside their trampoline. Record the
    // exact object returned by a nested H_NewObj so the outer detour can preserve those setter
    // updates without mistaking an unrelated existing slot for a fresh nested create. Calls are
    // client-render-thread owned; the bounded stack also makes accidental nesting deterministic.
    void* g_nestedNewObj[8];
    int g_convenienceDepth = 0;
    struct ConvenienceCall {
        int slot = -1;
        bool finished = false;
        ConvenienceCall() {
            if (g_convenienceDepth < static_cast<int>(sizeof(g_nestedNewObj) /
                    sizeof(g_nestedNewObj[0]))) {
                slot = g_convenienceDepth++;
                g_nestedNewObj[slot] = nullptr;
            }
        }
        void* Finish() {
            if (finished) return nullptr;
            finished = true;
            if (slot < 0) return nullptr;
            void* nested = g_nestedNewObj[slot];
            if (g_convenienceDepth == slot + 1) g_convenienceDepth = slot;
            if (nested && slot > 0 && !g_nestedNewObj[slot - 1])
                g_nestedNewObj[slot - 1] = nested;
            return nested;
        }
        ~ConvenienceCall() { Finish(); }
    };
    void NoteNestedNewObj(void* object) {
        if (g_convenienceDepth > 0 && g_convenienceDepth <=
                static_cast<int>(sizeof(g_nestedNewObj) / sizeof(g_nestedNewObj[0]))) {
            g_nestedNewObj[g_convenienceDepth - 1] = object;
        }
    }

    // ---- creator detours: run the original, then record the created marker (reset on ABA) ----
    HRESULT STDMETHODCALLTYPE H_NewObj(void* self, void** pp) {
        InFlight _g; HRESULT hr = o_NewObj(self, pp);
        if (void* o = Created(hr, pp)) { NoteObj(o);
            EnterCriticalSection(&g_lock); CreateFresh(o); NoteNestedNewObj(o);
            g_dirty = true; LeaveCriticalSection(&g_lock); }
        return hr;
    }
    // Pointer-at-object/coords arrow (D3DService convenience): orient toward the target, visible.
    HRESULT STDMETHODCALLTYPE H_PointObj(void* self, int guid, int color, void** pp) {
        InFlight _g; ConvenienceCall convenience;
        HRESULT hr = o_PointObj(self, guid, color, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { NoteObj(o);
            EnterCriticalSection(&g_lock); int i = g_slotTable.MergeConvenience(o, nested);
            if (i >= 0) { AcMarker& m = g_slotTable.entries[i].marker; m.visual_kind = AC_MK_VIS_POINTER;
                m.orient_kind = AC_MK_ORIENT_OBJECT; m.orient_guid = (uint32_t)guid;
                m.color = (uint32_t)color; m.flags |= AC_MK_VISIBLE; }
            g_dirty = true; LeaveCriticalSection(&g_lock); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_PointCo(void* self, float lat, float lng, float alt, int color, void** pp) {
        InFlight _g; ConvenienceCall convenience;
        HRESULT hr = o_PointCo(self, lat, lng, alt, color, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { NoteObj(o);
            EnterCriticalSection(&g_lock); int i = g_slotTable.MergeConvenience(o, nested);
            if (i >= 0) { AcMarker& m = g_slotTable.entries[i].marker; m.visual_kind = AC_MK_VIS_POINTER;
                m.orient_kind = AC_MK_ORIENT_COORDS; m.orient_coords.x = lat; m.orient_coords.y = lng; m.orient_coords.z = alt;
                m.color = (uint32_t)color; m.flags |= AC_MK_VISIBLE; }
            g_dirty = true; LeaveCriticalSection(&g_lock); }
        return hr;
    }
    // Anchor-to-object / -coords creators, drawn as icon/shape/text, visible. (guard+NoteObj live
    // in the caller; these just record under the lock.)
    void RecObjVisual(void* o, void* nested, int guid, uint32_t vis, uint32_t shapeOrIcon, int color, const char* txt, bool text3d) {
        EnterCriticalSection(&g_lock); int i = g_slotTable.MergeConvenience(o, nested);
        if (i >= 0) { AcMarker& m = g_slotTable.entries[i].marker; m.anchor_kind = AC_MK_ANCHOR_OBJECT; m.anchor_guid = (uint32_t)guid;
            m.visual_kind = vis; m.shape = shapeOrIcon; m.color = (uint32_t)color; m.flags |= AC_MK_VISIBLE;
            if (text3d) m.flags |= AC_MK_TEXT_3D; if (txt) lstrcpynA(m.text, txt, AC_MARKER_TEXT_MAX); }
        g_dirty = true; LeaveCriticalSection(&g_lock);
    }
    void RecCoVisual(void* o, void* nested, float lat, float lng, float alt, uint32_t vis, uint32_t shapeOrIcon, int color, const char* txt, bool text3d) {
        EnterCriticalSection(&g_lock); int i = g_slotTable.MergeConvenience(o, nested);
        if (i >= 0) { AcMarker& m = g_slotTable.entries[i].marker; m.anchor_kind = AC_MK_ANCHOR_COORDS;
            m.anchor_coords.x = lat; m.anchor_coords.y = lng; m.anchor_coords.z = alt;
            m.visual_kind = vis; m.shape = shapeOrIcon; m.color = (uint32_t)color; m.flags |= AC_MK_VISIBLE;
            if (text3d) m.flags |= AC_MK_TEXT_3D; if (txt) lstrcpynA(m.text, txt, AC_MARKER_TEXT_MAX); }
        g_dirty = true; LeaveCriticalSection(&g_lock);
    }
    HRESULT STDMETHODCALLTYPE H_MarkObjIcon(void* self, int guid, int icon, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkObjIcon(self, guid, icon, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { NoteObj(o); RecObjVisual(o, nested, guid, AC_MK_VIS_ICON, (uint32_t)icon, 0xFFFFFFFF, nullptr, false); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_MarkObjShape(void* self, int guid, int shape, int color, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkObjShape(self, guid, shape, color, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { NoteObj(o); RecObjVisual(o, nested, guid, AC_MK_VIS_SHAPE, (uint32_t)shape, color, nullptr, false); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_MarkObj2DText(void* self, int guid, void* text, void* font, int options, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkObj2DText(self, guid, text, font, options, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { char b[AC_MARKER_TEXT_MAX]; CopyBstr(b, sizeof(b), text); NoteObj(o); RecObjVisual(o, nested, guid, AC_MK_VIS_TEXT, 0, 0xFFFFFFFF, b, false); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_MarkObj3DText(void* self, int guid, void* text, void* font, int options, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkObj3DText(self, guid, text, font, options, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { char b[AC_MARKER_TEXT_MAX]; CopyBstr(b, sizeof(b), text); NoteObj(o); RecObjVisual(o, nested, guid, AC_MK_VIS_TEXT, 0, 0xFFFFFFFF, b, true); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_MarkCoIcon(void* self, float lat, float lng, float alt, int icon, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkCoIcon(self, lat, lng, alt, icon, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { NoteObj(o); RecCoVisual(o, nested, lat, lng, alt, AC_MK_VIS_ICON, (uint32_t)icon, 0xFFFFFFFF, nullptr, false); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_MarkCoShape(void* self, float lat, float lng, float alt, int shape, int color, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkCoShape(self, lat, lng, alt, shape, color, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { NoteObj(o); RecCoVisual(o, nested, lat, lng, alt, AC_MK_VIS_SHAPE, (uint32_t)shape, color, nullptr, false); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_MarkCo2DText(void* self, float lat, float lng, float alt, void* text, void* font, int options, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkCo2DText(self, lat, lng, alt, text, font, options, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { char b[AC_MARKER_TEXT_MAX]; CopyBstr(b, sizeof(b), text); NoteObj(o); RecCoVisual(o, nested, lat, lng, alt, AC_MK_VIS_TEXT, 0, 0xFFFFFFFF, b, false); }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_MarkCo3DText(void* self, float lat, float lng, float alt, void* text, void* font, int options, void** pp) {
        InFlight _g; ConvenienceCall convenience; HRESULT hr = o_MarkCo3DText(self, lat, lng, alt, text, font, options, pp);
        void* nested = convenience.Finish();
        if (void* o = Created(hr, pp)) { char b[AC_MARKER_TEXT_MAX]; CopyBstr(b, sizeof(b), text); NoteObj(o); RecCoVisual(o, nested, lat, lng, alt, AC_MK_VIS_TEXT, 0, 0xFFFFFFFF, b, true); }
        return hr;
    }

    // ---- ID3DObj setter detours: update the marker keyed by `self`. g_dirty is set inside the
    // lock so a mutation can't be lost against the tick's publish. Each detour is InFlight-guarded.
    #define UPD(self, body) do { EnterCriticalSection(&g_lock); int _i = FindSlot(self); if (_i >= 0) { AcMarker& m = g_slotTable.entries[_i].marker; (void)m; body; } g_dirty = true; LeaveCriticalSection(&g_lock); } while (0)
    HRESULT STDMETHODCALLTYPE H_SetIcon(void* self, int icon)   { InFlight _g; HRESULT hr = o_SetIcon(self, icon);  UPD(self, { m.visual_kind = AC_MK_VIS_ICON; m.shape = (uint32_t)icon; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_SetShape(void* self, int shape) { InFlight _g; HRESULT hr = o_SetShape(self, shape); UPD(self, { m.visual_kind = AC_MK_VIS_SHAPE; m.shape = (uint32_t)shape; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_SetScale(void* self, float s)   { InFlight _g; HRESULT hr = o_SetScale(self, s);    UPD(self, { m.scale = s; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_PutColor(void* self, int c)     { InFlight _g; HRESULT hr = o_PutColor(self, c);    UPD(self, { m.color = (uint32_t)c; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_PutColor2(void* self, int c)    { InFlight _g; HRESULT hr = o_PutColor2(self, c);   UPD(self, { m.color2 = (uint32_t)c; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_PutVisible(void* self, int v)   { InFlight _g; HRESULT hr = o_PutVisible(self, v);  UPD(self, { if (v) m.flags |= AC_MK_VISIBLE; else m.flags &= ~(uint32_t)AC_MK_VISIBLE; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_Set2DText(void* self, void* t, void* f, int o) { InFlight _g; HRESULT hr = o_Set2DText(self, t, f, o); char b[AC_MARKER_TEXT_MAX]; CopyBstr(b, sizeof(b), t); UPD(self, { m.visual_kind = AC_MK_VIS_TEXT; m.flags &= ~(uint32_t)AC_MK_TEXT_3D; lstrcpynA(m.text, b, AC_MARKER_TEXT_MAX); }); return hr; }
    HRESULT STDMETHODCALLTYPE H_Set3DText(void* self, void* t, void* f, int o) { InFlight _g; HRESULT hr = o_Set3DText(self, t, f, o); char b[AC_MARKER_TEXT_MAX]; CopyBstr(b, sizeof(b), t); UPD(self, { m.visual_kind = AC_MK_VIS_TEXT; m.flags |= AC_MK_TEXT_3D; lstrcpynA(m.text, b, AC_MARKER_TEXT_MAX); }); return hr; }
    HRESULT STDMETHODCALLTYPE H_AnchorObj(void* self, int guid, float fh, float dx, float dy, float dz) {
        InFlight _g; HRESULT hr = o_AnchorObj(self, guid, fh, dx, dy, dz);
        UPD(self, { m.anchor_kind = AC_MK_ANCHOR_OBJECT; m.anchor_guid = (uint32_t)guid; m.anchor_frac = fh; m.anchor_offset.x = dx; m.anchor_offset.y = dy; m.anchor_offset.z = dz; });
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_AnchorCo(void* self, float lat, float lng, float alt) {
        InFlight _g; HRESULT hr = o_AnchorCo(self, lat, lng, alt);
        UPD(self, { m.anchor_kind = AC_MK_ANCHOR_COORDS; m.anchor_coords.x = lat; m.anchor_coords.y = lng; m.anchor_coords.z = alt; });
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_OrientCam(void* self, int tilt)    { InFlight _g; HRESULT hr = o_OrientCam(self, tilt);    UPD(self, { m.orient_kind = AC_MK_ORIENT_CAMERA; if (tilt) m.flags |= AC_MK_TILT; else m.flags &= ~(uint32_t)AC_MK_TILT; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_OrientPlayer(void* self, int tilt) { InFlight _g; HRESULT hr = o_OrientPlayer(self, tilt); UPD(self, { m.orient_kind = AC_MK_ORIENT_PLAYER; if (tilt) m.flags |= AC_MK_TILT; else m.flags &= ~(uint32_t)AC_MK_TILT; }); return hr; }
    HRESULT STDMETHODCALLTYPE H_OrientObj(void* self, int guid, float fh, int tilt) {
        InFlight _g; HRESULT hr = o_OrientObj(self, guid, fh, tilt);
        UPD(self, { m.orient_kind = AC_MK_ORIENT_OBJECT; m.orient_guid = (uint32_t)guid; m.orient_frac = fh; if (tilt) m.flags |= AC_MK_TILT; else m.flags &= ~(uint32_t)AC_MK_TILT; });
        return hr;
    }
    HRESULT STDMETHODCALLTYPE H_OrientCo(void* self, float lat, float lng, float alt, int tilt) {
        InFlight _g; HRESULT hr = o_OrientCo(self, lat, lng, alt, tilt);
        UPD(self, { m.orient_kind = AC_MK_ORIENT_COORDS; m.orient_coords.x = lat; m.orient_coords.y = lng; m.orient_coords.z = alt; if (tilt) m.flags |= AC_MK_TILT; else m.flags &= ~(uint32_t)AC_MK_TILT; });
        return hr;
    }
    ULONG STDMETHODCALLTYPE H_Release(void* self) {
        InFlight _g; ULONG rc = o_Release(self);      // `self` freed if rc==0 -- used only as a key below
        if (rc == 0) { EnterCriticalSection(&g_lock); RemoveSlot(self); g_dirty = true; LeaveCriticalSection(&g_lock); }
        return rc;
    }

    void* g_hooked[32]; int g_hookedN = 0; // our targets, so teardown removes only OURS
    template <typename T> bool Hook(void* target, void* detour, T* orig) {
        if (!target || MH_CreateHook(target, detour, reinterpret_cast<void**>(orig)) != MH_OK) return false;
        if (MH_EnableHook(target) != MH_OK) return false;
        if (g_hookedN < (int)(sizeof(g_hooked) / sizeof(g_hooked[0]))) g_hooked[g_hookedN++] = target;
        return true;
    }

    // Install the ID3DObj setter/Release hooks on the shared class vtable. Called at install (from
    // an install-time throwaway ID3DObj) or, if that failed, from the tick once a real marker
    // supplies the vtable -- always OUTSIDE a D3DService detour (MinHook create/enable isn't
    // re-entrant-safe). Logs any hook that fails to install (would silently drop that update path).
    void InstallObjHooks(void** vt) {
        bool ok = true;
        ok &= Hook(vt[O_RELEASE], (void*)&H_Release, &o_Release);
        ok &= Hook(vt[O_SETICON], (void*)&H_SetIcon, &o_SetIcon);
        ok &= Hook(vt[O_SETSHAPE], (void*)&H_SetShape, &o_SetShape);
        ok &= Hook(vt[O_SET2DTEXT], (void*)&H_Set2DText, &o_Set2DText);
        ok &= Hook(vt[O_SET3DTEXT], (void*)&H_Set3DText, &o_Set3DText);
        ok &= Hook(vt[O_SETSCALE], (void*)&H_SetScale, &o_SetScale);
        ok &= Hook(vt[O_PUTCOLOR], (void*)&H_PutColor, &o_PutColor);
        ok &= Hook(vt[O_PUTCOLOR2], (void*)&H_PutColor2, &o_PutColor2);
        ok &= Hook(vt[O_ANCHOROBJ], (void*)&H_AnchorObj, &o_AnchorObj);
        ok &= Hook(vt[O_ANCHORCOORDS], (void*)&H_AnchorCo, &o_AnchorCo);
        ok &= Hook(vt[O_ORIENTCAM], (void*)&H_OrientCam, &o_OrientCam);
        ok &= Hook(vt[O_ORIENTPLAYER], (void*)&H_OrientPlayer, &o_OrientPlayer);
        ok &= Hook(vt[O_ORIENTOBJ], (void*)&H_OrientObj, &o_OrientObj);
        ok &= Hook(vt[O_ORIENTCOORDS], (void*)&H_OrientCo, &o_OrientCo);
        ok &= Hook(vt[O_PUTVISIBLE], (void*)&H_PutVisible, &o_PutVisible);
        g_objHooksInstalled = true; g_needObjHooks = false;
        AcBridge_DiagLog(ok ? "D3DService ID3DObj setter hooks installed"
                         : "D3DService ID3DObj setter hooks: SOME FAILED (marker updates may be partial)");
    }
}

void AcBridge_InstallD3DServiceHook(AcMarkers* markers) {
    if (g_installed) return;
    if (!g_lockInit) { InitializeCriticalSection(&g_lock); g_lockInit = true; }
    g_markers = markers;

    // CoCreate the service (loads D3DService.dll if a plugin hasn't yet) to read the class vtable.
    // If unavailable (no D3DService registered), the feature stays inert.
    IUnknown* svc = nullptr;
    if (FAILED(CoCreateInstance(CLSID_CService, nullptr, CLSCTX_INPROC_SERVER, IID_ID3DService, (void**)&svc)) || !svc) {
        AcBridge_DiagLog("D3DService not available; marker mirroring inert");
        return;
    }
    g_svc = svc;
    void** vt = *reinterpret_cast<void***>(svc);

    // Resolve the ID3DObj class vtable NOW via a throwaway NewD3DObj, so Release + setters are
    // hooked from the first real marker (no window where a create+Release before the tick leaks a
    // slot). If NewD3DObj on this unwired instance fails, fall back to lazy resolution in the tick.
    void* obj = nullptr;
    if (SUCCEEDED(((NewObjFn)vt[S_NEWOBJ])(svc, &obj)) && obj) {
        void** ovt = *reinterpret_cast<void***>(obj);
        ((ReleaseFn)ovt[O_RELEASE])(obj); // release BEFORE hooking (so our H_Release doesn't run on it)
        InstallObjHooks(ovt);
    }

    // Hook the creators (shared class vtable code -> catches all callers on all instances).
    bool creatorsOk = true;
    creatorsOk &= Hook(vt[S_NEWOBJ], (void*)&H_NewObj, &o_NewObj);
    creatorsOk &= Hook(vt[S_POINTOBJ], (void*)&H_PointObj, &o_PointObj);
    creatorsOk &= Hook(vt[S_POINTCOORDS], (void*)&H_PointCo, &o_PointCo);
    creatorsOk &= Hook(vt[S_MARKOBJICON], (void*)&H_MarkObjIcon, &o_MarkObjIcon);
    creatorsOk &= Hook(vt[S_MARKOBJSHAPE], (void*)&H_MarkObjShape, &o_MarkObjShape);
    creatorsOk &= Hook(vt[S_MARKOBJ2DTEXT], (void*)&H_MarkObj2DText, &o_MarkObj2DText);
    creatorsOk &= Hook(vt[S_MARKOBJ3DTEXT], (void*)&H_MarkObj3DText, &o_MarkObj3DText);
    creatorsOk &= Hook(vt[S_MARKCOICON], (void*)&H_MarkCoIcon, &o_MarkCoIcon);
    creatorsOk &= Hook(vt[S_MARKCOSHAPE], (void*)&H_MarkCoShape, &o_MarkCoShape);
    creatorsOk &= Hook(vt[S_MARKCO2DTEXT], (void*)&H_MarkCo2DText, &o_MarkCo2DText);
    creatorsOk &= Hook(vt[S_MARKCO3DTEXT], (void*)&H_MarkCo3DText, &o_MarkCo3DText);

    g_installed = true;
    AcBridge_DiagLog(creatorsOk ? "D3DService creator hooks installed"
                     : "D3DService creator hooks: SOME FAILED");
}

void AcBridge_D3DServiceTick() {
    if (!g_installed) return;
    // Fallback: if the ID3DObj vtable couldn't be resolved at install, install its hooks the first
    // time a real marker supplies it -- OUTSIDE any D3DService detour (MinHook re-entrancy).
    if (g_needObjHooks && !g_objHooksInstalled && g_objVtbl) InstallObjHooks(g_objVtbl);
    // Publish the live set on change (dirty check + publish under the lock, so a detour's mutation
    // can't interleave with the snapshot).
    EnterCriticalSection(&g_lock);
    if (g_dirty) { g_dirty = false; PublishLocked(); }
    LeaveCriticalSection(&g_lock);
}

bool AcBridge_RemoveD3DServiceHook() {
    if (!g_installed && g_hookedN == 0) return true;
    g_installed = false;
    // Retire the semantic set before hook removal. If teardown later fails and the same DLL load
    // re-installs, no dead ID3DObj key can be republished from the prior installation.
    EnterCriticalSection(&g_lock);
    g_slotTable.Clear();
    g_dirty = true;
    PublishLocked();
    g_dirty = false;
    g_markers = nullptr; // stop shmem publishes before a detour can reacquire this lock
    LeaveCriticalSection(&g_lock);
    // Disable our hooks so NO new detour is entered, then DRAIN in-flight detours before removing
    // (MH_RemoveHook frees trampolines a mid-flight detour may still call) -- like overlay_capture.
    for (int i = 0; i < g_hookedN; i++) {
        const MH_STATUS status = MH_DisableHook(g_hooked[i]);
        if (status != MH_OK && status != MH_ERROR_DISABLED &&
                status != MH_ERROR_NOT_CREATED) return false;
    }
    for (int i = 0; i < 1000 && g_inFlight != 0; ++i) Sleep(5); // up to ~5s
    if (g_inFlight != 0) return false;
    bool removed = true;
    for (int i = 0; i < g_hookedN; i++) {
        const MH_STATUS status = MH_RemoveHook(g_hooked[i]);
        if (status != MH_OK && status != MH_ERROR_NOT_CREATED) removed = false;
    }
    if (!removed) return false;
    g_hookedN = 0;
    if (g_svc) { g_svc->Release(); g_svc = nullptr; }
    EnterCriticalSection(&g_lock);
    g_slotTable.Clear();
    LeaveCriticalSection(&g_lock);
    g_convenienceDepth = 0;
    memset(g_nestedNewObj, 0, sizeof(g_nestedNewObj));
    g_objHooksInstalled = false; g_needObjHooks = false; g_objVtbl = nullptr;
    return true;
}
