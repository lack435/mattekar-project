// audio_p0_stall.js -- one-shot, self-releasing EndScene stall for ADR 0025.
//
// Load only for the live FAULT-on-stall test. The first EndScene call after the
// probe attaches is delayed for four seconds, comfortably beyond the bridge's
// 1000 ms audio-watchdog threshold, and then always resumes. The caller must post
// a fresh REPLAY request while `stall_begin` is active and verify the bridge's
// published fault/readiness state through the normal audio MCP tools. Frida delivers
// send() messages to the host while this callback is sleeping; Run 19 verified that
// `stall_begin` reaches the MCP orchestrator before the four-second hold releases.
'use strict';
// #include _endscene.js

const STALL_MS = 4000;
let stalled = false;
let endScene;
try {
  endScene = resolveEndScene();
} catch (e) {
  throw new Error('EndScene resolve failed: ' + String(e));
}

// This bounded runner uses its own Frida session so it can mutate shared memory while
// the MCP server's ordinary request path is serialized. Refuse to layer over a resident
// Frida action script: with only the bridge MinHook installed, EndScene's first jmp lands
// in acbridge.dll. A resident attach/replace redirects it into Frida instead. The check
// happens before this script installs any hook, so refusal leaves the client untouched.
const firstInstruction = Instruction.parse(endScene);
const firstOperand = firstInstruction.operands[0];
if (firstInstruction.mnemonic !== 'jmp' || firstOperand.type !== 'imm') {
  throw new Error('EndScene is not owned directly by the bridge: ' + firstInstruction);
}
const ownerTarget = ptr(firstOperand.value);
const ownerModule = Process.findModuleByAddress(ownerTarget);
if (ownerModule === null || ownerModule.name.toLowerCase() !== 'acbridge.dll') {
  throw new Error('EndScene already has a non-bridge owner at ' + ownerTarget +
                  ' (' + (ownerModule ? ownerModule.name : 'anonymous') + ')');
}
send({ type: 'end_scene_owner', target: ownerTarget.toString(), module: ownerModule.name });

Interceptor.attach(endScene, {
  onEnter() {
    if (stalled) return;
    stalled = true;
    const threadId = Process.getCurrentThreadId() >>> 0;
    const started = Date.now();
    send({ type: 'stall_begin', tid: threadId, stall_ms: STALL_MS,
           end_scene: endScene.toString(), end_scene_rva: endSceneRva(endScene) });
    try {
      Thread.sleep(STALL_MS / 1000.0);
    } finally {
      send({ type: 'stall_end', tid: threadId, elapsed_ms: Date.now() - started });
    }
  },
});

send({ type: 'audio_p0_stall_ready', stall_ms: STALL_MS,
       end_scene: endScene.toString(), end_scene_rva: endSceneRva(endScene) });
