// preworld_p2_skill_transition_gate.js -- prove native skill lowering/raising.
//
// Run through ac-bridge run_frida_probe with the bridge NOT injected. The
// probe changes only the disposable character-generation draft, verifies the
// client-authored level/credit transitions, restores the level, then Cancels.
'use strict';

const module = Process.getModuleByName('acclient.exe');
const base = module.base;
const UI_FLOW_GLOBAL_RVA = 0x43E72C;
const PLAYER_SYSTEM_GLOBAL_RVA = 0x47119C;
const QUEUE_UI_MODE_RVA = 0x2A1740;
const SKILL_TRAINED_COST_RVA = 0x1C36B0;
const SET_SKILL_LEVEL_RVA = 0x1C4C00;
const MODE_CHARACTER_LIST = 0x1000000A;
const MODE_CHARACTER_GENERATION = 0x1000000B;

const queueUiMode = new NativeFunction(
  base.add(QUEUE_UI_MODE_RVA), 'void', ['uint32'], 'mscdecl');
const setSkillLevel = new NativeFunction(
  base.add(SET_SKILL_LEVEL_RVA), 'int',
  ['pointer', 'uint32', 'int'], 'thiscall');
const trainedSkillCost = new NativeFunction(
  base.add(SKILL_TRAINED_COST_RVA), 'int',
  ['pointer', 'uint32', 'uint32', 'uint32'], 'thiscall');

function readPointer(address) {
  try {
    return ptr(address).readPointer();
  } catch (error) {
    return NULL;
  }
}

function readU32(address) {
  try {
    return ptr(address).readU32() >>> 0;
  } catch (error) {
    return 0;
  }
}

function context() {
  const flow = readPointer(base.add(UI_FLOW_GLOBAL_RVA));
  const playerSystem = readPointer(base.add(PLAYER_SYSTEM_GLOBAL_RVA));
  return {
    mode: flow.isNull() ? 0 : readU32(flow.add(0x8C)),
    state: playerSystem.isNull()
      ? NULL
      : readPointer(playerSystem.add(0x2C)),
  };
}

function snapshot(state, skill) {
  const count = readU32(state.add(0x1AC));
  const levels = readPointer(state.add(0x1B0));
  if (count === 0 || count > 128 || levels.isNull() || skill >= count) {
    throw new Error('skill array is not actionable');
  }
  return {
    skill: skill,
    level: readU32(levels.add(skill * 4)),
    remainingCredits: readU32(state.add(0x1B8)),
  };
}

let phase = 0;
let frames = 0;
let completed = false;
let selectedSkill = -1;
let before = null;
let lowered = null;
let lowerResult = 0;
let restoreResult = 0;

function finish(ok, details) {
  completed = true;
  const payload = Object.assign({
    type: 'verdict',
    ok: ok,
    gate: 'native_skill_transition',
    selectedSkill: selectedSkill,
    before: before,
    lowered: lowered,
    lowerResult: lowerResult,
    restoreResult: restoreResult,
  }, details || {});
  send(payload);
  try {
    queueUiMode(MODE_CHARACTER_LIST);
  } catch (ignored) {
  }
}

function advance() {
  if (completed) return;
  frames++;
  try {
    const now = context();
    if (phase === 0) {
      if (now.mode === MODE_CHARACTER_LIST) {
        queueUiMode(MODE_CHARACTER_GENERATION);
        phase = 1;
        frames = 0;
        return;
      }
      if (now.mode === MODE_CHARACTER_GENERATION) {
        phase = 1;
        frames = 0;
      } else {
        return;
      }
    }
    if (phase === 1) {
      if (now.mode !== MODE_CHARACTER_GENERATION || now.state.isNull()) {
        if (frames > 300) throw new Error('creation state did not become ready');
        return;
      }
      const count = readU32(now.state.add(0x1AC));
      const levels = readPointer(now.state.add(0x1B0));
      const catalog = readPointer(now.state.add(0x254));
      const heritage = readU32(now.state.add(0xD4));
      const gender = readU32(now.state.add(0xD8));
      if (catalog.isNull()) throw new Error('creation catalog is absent');
      for (let skill = 0; skill < count; ++skill) {
        if (skill !== 14 &&
            readU32(levels.add(skill * 4)) === 2 &&
            trainedSkillCost(catalog, skill, heritage, gender) > 0) {
          selectedSkill = skill;
          break;
        }
      }
      if (selectedSkill < 0) {
        throw new Error('no refundable trained skill was available');
      }
      before = snapshot(now.state, selectedSkill);
      lowerResult = setSkillLevel(now.state, selectedSkill, 1);
      phase = 2;
      frames = 0;
      return;
    }
    if (phase === 2) {
      if (frames < 3) return;
      lowered = snapshot(now.state, selectedSkill);
      if (lowerResult === 0 || lowered.level !== 1 ||
          lowered.remainingCredits <= before.remainingCredits) {
        throw new Error('native lowering did not refund client credits');
      }
      restoreResult = setSkillLevel(now.state, selectedSkill, 2);
      phase = 3;
      frames = 0;
      return;
    }
    if (phase === 3) {
      if (frames < 3) return;
      const restored = snapshot(now.state, selectedSkill);
      if (restoreResult === 0 || restored.level !== before.level ||
          restored.remainingCredits !== before.remainingCredits) {
        throw new Error('native raising did not restore the original draft');
      }
      finish(true, {
        restored: restored,
        returnedToCharacterList: true,
      });
    }
  } catch (error) {
    finish(false, {
      phase: phase,
      error: String(error && error.stack ? error.stack : error),
    });
  }
}

// #include _endscene.js

try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      advance();
    },
  });
  send({
    type: 'ready',
    gate: 'native_skill_transition',
    endScene: endScene.toString(),
  });
} catch (error) {
  finish(false, {
    phase: 'resolve_endscene',
    error: String(error && error.stack ? error.stack : error),
  });
}
