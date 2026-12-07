// chat.js -- send a chat line / admin (`@`) command as if the player typed it into
// the client's chat box, by calling the client's own OnChatCommand.
//
// This is the input side of the v30 chat channel. The bridge already drives it
// natively (bridge/src/input_apply.cpp ApplyChatCommand); this script is the same
// call chain exposed as a Frida action so the MCP server can send commands without
// UE running, exactly like cast.js/use.js drive their game functions. It mirrors
// the bridge byte-for-byte -- keep the two in sync.
//
// Call chain (ChatInterface_ProcessCommand @ 0x4F5D60 in acclient.exe):
//   ccs = ClientCommunicationSystem::GetInstance()          (cdecl singleton getter)
//   PStringBase<ushort>::ctor(&pstr, wideText)              (thiscall, builds the arg)
//   ClientCommunicationSystem::OnChatCommand(ccs,&pstr,win) (thiscall; win = window id)
//   PStringBase<ushort>::dtor(&pstr)                        (thiscall, release refbuf)
//
// The PStringBase<ushort> is a single 4-byte handle (its m_charbuffer pointer), so
// `pstr` is a 4-byte scratch slot the ctor fills and the dtor releases -- same as
// the bridge's `uint32_t pstring`.
//
// What actually leaves for the server: for an `@`-prefixed line the client packs a
// Talk game event -- CM_Communication_Event_Talk @ 0x6A53E0 writes OrderHdr (magic
// 0xF7B1, +0; UI counter, +4), opcode 0x15 (+8), then the string, and sends via
// Proto_UI_SendToWeenie. The server's GameActionTalk.Handle sees the leading '@'
// and dispatches it as a command at the session's access level. We hook
// SendToWeenie and decode that Talk order, so `verify` is wire-level proof the
// command left the client (a client-side refusal sends nothing) -- the same ground
// truth cast.js gets from the 0x48/0x4A cast orders.
//
// ---------------------------------------------------------------------------
// Addresses (acclient.exe base 0x400000; prologue-verified at run time). Every RVA
// matches the bridge's input_apply.cpp constants, which are cross-checked by
// static analysis of acclient.exe.
//
//   ClientCommunicationSystem::GetInstance   0x0016F230  void*()            __cdecl
//   ClientCommunicationSystem::OnChatCommand 0x001821A0  int(this,PString*,int) __thiscall
//   PStringBase<ushort>::ctor(wchar_t const*)0x00002730  void(this,const wchar_t*) __thiscall
//   PStringBase<ushort>::dtor                0x000011B0  void(this)            __thiscall
//   Proto_UI_SendToWeenie                    0x001473D0  bool(blob,len)        __cdecl
//
// EndScene pump / Decal-safe resolver / the never-hardcode-a-d3d9-RVA rule: see
// the long note in cast.js. This file uses the same shared _endscene.js include.
'use strict';
const m = Process.getModuleByName('acclient.exe');

// Code addresses -- prologue-checked before we call anything.
const FUNCS = {
  GetCommunication: 0x16F230,
  OnChatCommand: 0x1821A0,
  PStringCtorW: 0x2730,
  PStringDtorW: 0x11B0,
  SendToWeenie: 0x1473D0,
};

// Weenie order wire format (OrderHdr_Pack @ 0x6B4010): magic at +0, UI counter at
// +4, then the event opcode. CM_Communication_Event_Talk packs opcode 0x15 then the
// message string. Identical framing to cast.js's cast orders.
const ORDER_MAGIC = 0xF7B1;
const ORDER_HDR_LEN = 8;
const OP_TALK = 0x15;   // GameActionType.Talk; carries the (possibly '@'-command) text

const fGetComm      = new NativeFunction(m.base.add(FUNCS.GetCommunication), 'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(m.base.add(FUNCS.OnChatCommand), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(m.base.add(FUNCS.PStringCtorW), 'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(m.base.add(FUNCS.PStringDtorW), 'void', ['pointer'], 'thiscall');

// main-thread call queue, drained inside EndScene (game functions must run there).
// Same structure as cast.js -- see its long comment on why draining must happen
// from replaceFast, not attach.
const g_pending = [];
function onMainThread(fn) {
  return new Promise((resolve, reject) => {
    if (g_pumpError !== null) {
      reject(new Error('no main-thread pump: ' + g_pumpError));
      return;
    }
    g_pending.push(() => {
      try { resolve(fn()); } catch (e) { reject(new Error(e && e.stack ? e.stack : String(e))); }
    });
  });
}

// NEVER hardcode a d3d9.dll RVA here -- resolve it at run time. See cast.js.
// #include _endscene.js

function drainPending() {
  while (g_pending.length) {
    const job = g_pending.shift();
    try { job(); } catch (e) { send({ type: 'js_err', err: String(e) }); }
  }
}

let fOrigEndScene = null;
const endSceneCb = new NativeCallback(function (device) {
  drainPending();
  return fOrigEndScene ? fOrigEndScene(device) : 0;
}, 'int', ['pointer'], 'stdcall');

let g_pumpError = 'EndScene not resolved';
let g_endScene = null;
try {
  const addr = resolveEndScene();
  g_endScene = addr;
  const origEndScene = Interceptor.replaceFast(addr, endSceneCb);
  fOrigEndScene = new NativeFunction(origEndScene, 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString(), rva: endSceneRva(addr) });
} catch (e) {
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}

// Ground truth: decode the Talk order the client packs for a chat line. Movement,
// casts, and many other actions also ride SendToWeenie, so matching on the 0x15
// opcode is what makes "the command left for the server" a real observation.
Interceptor.attach(m.base.add(FUNCS.SendToWeenie), {
  onEnter(args) {
    const blob = args[0];
    const len = args[1].toUInt32();
    if (blob.isNull() || len < ORDER_HDR_LEN + 4 || len > 65536) return;
    if ((blob.readU32() >>> 0) !== ORDER_MAGIC) return;
    const opcode = blob.add(ORDER_HDR_LEN).readU32() >>> 0;
    if (opcode !== OP_TALK) {
      send({ type: 'weenie_order', len, opcode });
      return;
    }
    // The string is packed right after the opcode as a length-prefixed char string
    // (server side: ReadString16L). Echo it back as best-effort proof this was OUR
    // command -- wrapped in try because a torn/odd packing must not fault the hook.
    let text = null;
    try {
      const p = blob.add(ORDER_HDR_LEN + 4);
      const slen = p.readU16();
      if (slen > 0 && slen <= len) text = p.add(2).readUtf8String(slen);
    } catch (e) { /* best-effort only */ }
    send({ type: 'talk_sent', len, opcode, text });
  },
});

rpc.exports = {
  pumpState() {
    return { ok: g_pumpError === null, error: g_pumpError,
             endScene: g_endScene ? g_endScene.toString() : null,
             rva: g_endScene ? endSceneRva(g_endScene) : null };
  },
  prologues() {
    const out = {};
    for (const [name, rva] of Object.entries(FUNCS)) {
      const bytes = m.base.add(rva).readByteArray(8);
      out[name] = Array.from(new Uint8Array(bytes))
        .map((b) => b.toString(16).padStart(2, '0')).join(' ');
    }
    return out;
  },
  // Is the communication system live yet? OnChatCommand no-ops (and could fault)
  // before the singleton exists -- i.e. before the character is in-world.
  commReady() {
    return onMainThread(() => !fGetComm().isNull());
  },
  // Send `text` as a chat line. An '@'-prefixed line is dispatched by the server as
  // an admin/cheat command; anything else is ordinary local speech. Returns the
  // client's OnChatCommand result and whether the comm system was present.
  sendCommand(text) {
    return onMainThread(() => {
      const ccs = fGetComm();
      if (ccs.isNull()) throw new Error('communication system is null (not in-world?)');
      const wide = Memory.allocUtf16String(text);
      const pstr = Memory.alloc(Process.pointerSize);
      pstr.writePointer(NULL);        // PStringBase<ushort>::m_charbuffer starts null
      fPStringCtorW(pstr, wide);      // builds the refcounted wide buffer
      let ret = 0;
      try {
        ret = fOnChatCommand(ccs, pstr, 0) | 0;
      } finally {
        fPStringDtorW(pstr);          // release our ref regardless of the call result
      }
      return { ret, commReady: true };
    });
  },
};
