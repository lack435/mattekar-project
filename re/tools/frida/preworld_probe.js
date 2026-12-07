// preworld_probe.js -- passive character-management and character-generation
// observer for the 2015 acclient.exe build.
//
// This probe never submits, deletes, restores, selects, or enters a character.
// It snapshots the client-owned pre-world state and observes native transitions.
// Run through ac-bridge run_frida_probe with script_name="preworld_probe.js".
'use strict';

const module = Process.getModuleByName('acclient.exe');
const base = module.base;

const RVA = {
  uiFlowGlobal: 0x43E72C,
  playerSystemGlobal: 0x47119C,
  queueUiMode: 0x0797C0,
  useNewMode: 0x079AA0,
  persistentCharacterSetNotice: 0x079D00,
  characterSetNotice: 0x293AA0,
  selectCharacter: 0x0ECDF0,
  enterGame: 0x0EE0D0,
  doFinish: 0x0E9E00,
  logOnCharacter: 0x160600,
  deleteCharacter: 0x1605A0,
  restoreCharacter: 0x15E480,
  sendEnterWorldRequest: 0x1475C0,
  sendEnterWorld: 0x147780,
  sendCharGenResult: 0x147630,
  charGenVerificationNotice: 0x2B0610,
  recvCharGenVerification: 0x0E9CC0,
  recvBeginEnterWorld: 0x0E8680,
  handleCharacterDelete: 0x15E310,
};

const MODE = {
  gameplay: 0x10000008,
  characterManagement: 0x1000000A,
  characterGeneration: 0x1000000B,
};

function hex(value) {
  return '0x' + (value >>> 0).toString(16);
}

function readU32(address, fallback) {
  try {
    return ptr(address).readU32();
  } catch (error) {
    return fallback === undefined ? 0 : fallback;
  }
}

function readPointer(address) {
  try {
    return ptr(address).readPointer();
  } catch (error) {
    return NULL;
  }
}

function byteArray(address, length) {
  try {
    return new Uint8Array(ptr(address).readByteArray(length));
  } catch (error) {
    return null;
  }
}

function bytesToHex(bytes) {
  if (bytes === null) return '';
  return Array.prototype.map.call(bytes, function (value) {
    return ('0' + value.toString(16)).slice(-2);
  }).join(' ');
}

function bytesToAnsi(bytes) {
  if (bytes === null) return '<unreadable>';
  let text = '';
  for (let index = 0; index < bytes.length && bytes[index] !== 0; ++index) {
    text += String.fromCharCode(bytes[index]);
  }
  return text;
}

function fixedAnsi(address, capacity) {
  const bytes = byteArray(address, capacity);
  const terminator = bytes === null ? -1 : bytes.indexOf(0);
  const used = terminator < 0 ? bytes : bytes.slice(0, terminator + 1);
  return {
    text: bytesToAnsi(bytes),
    bytes: bytesToHex(used),
    valid: terminator >= 0,
  };
}

function pString(address) {
  const buffer = readPointer(ptr(address).add(0));
  if (buffer.isNull()) {
    return { text: '<absent>', bytes: '', valid: false };
  }
  const length = readU32(buffer.add(8));
  if (length === 0 || length > 64) {
    return { text: '<invalid>', bytes: '', valid: false };
  }
  const bytes = byteArray(buffer.add(0x14), length);
  return {
    text: bytesToAnsi(bytes),
    bytes: bytesToHex(bytes),
    valid: bytes !== null && bytes[length - 1] === 0,
  };
}

function readableSpan(address, length) {
  if (length === 0) return true;
  if (address.isNull()) return false;
  const range = Process.findRangeByAddress(address);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  const end = address.add(length);
  return end.compare(range.base.add(range.size)) <= 0;
}

function snapshotIdentityArray(arrayAddress) {
  const data = readPointer(arrayAddress);
  const sizeAndDeallocate = readU32(ptr(arrayAddress).add(4));
  const count = readU32(ptr(arrayAddress).add(8));
  const safeCount = Math.min(count, 32);
  const entries = [];
  let valid = count <= 32 && readableSpan(data, safeCount * 0x10);
  let rejected = '';

  if (count > 32) {
    rejected = 'count exceeds diagnostic bound';
  } else if (!readableSpan(data, safeCount * 0x10)) {
    rejected = 'element span is not readable';
  } else {
    for (let index = 0; index < safeCount; ++index) {
      const identity = data.add(index * 0x10);
      const name = pString(identity.add(8));
      valid = valid && name.valid;
      entries.push({
        index: index,
        gid: hex(readU32(identity.add(4))),
        observedName: name.text,
        nameBytes: name.bytes,
        greyedSeconds: readU32(identity.add(0x0C)),
      });
    }
    if (!valid) rejected = 'one or more identity names are invalid';
  }

  return {
    valid: valid,
    rejected: rejected,
    count: count,
    sizeAndDeallocate: hex(sizeAndDeallocate),
    truncated: count > safeCount,
    entries: entries,
  };
}

function snapshotCharacterSet(characterSet) {
  if (characterSet.isNull()) return null;
  return {
    active: snapshotIdentityArray(characterSet.add(0x0C)),
    deleted: snapshotIdentityArray(characterSet.add(0x18)),
    status: readU32(characterSet.add(0x24)),
    allowedCharacters: readU32(characterSet.add(0x28)),
  };
}

function currentSnapshot(reason) {
  const flow = readPointer(base.add(RVA.uiFlowGlobal));
  if (flow.isNull()) {
    send({ type: 'snapshot', reason: reason, flow: null });
    return;
  }

  const mode = readU32(flow.add(0x8C));
  const ui = readPointer(flow.add(0x94));
  const persistent = readPointer(flow.add(0x98));
  const result = {
    type: 'snapshot',
    reason: reason,
    mode: hex(mode),
    nextMode: hex(readU32(flow.add(0x90))),
    ui: ui.toString(),
    persistent: persistent.toString(),
  };

  if (!persistent.isNull()) {
    result.roster = snapshotCharacterSet(persistent.add(4));
    result.persistentSelectedGid = hex(readU32(persistent.add(0x4C)));
  }

  if (mode === MODE.characterManagement && !ui.isNull()) {
    result.uiSelectedGid = hex(readU32(ui.add(0xB8)));
  }

  if (mode === MODE.characterGeneration && !ui.isNull()) {
    const playerSystem = readPointer(base.add(RVA.playerSystemGlobal));
    const state = playerSystem.isNull()
      ? NULL
      : readPointer(playerSystem.add(0x2C));
    result.charGen = {
      playerSystem: playerSystem.toString(),
      state: state.toString(),
    };
    if (!state.isNull()) {
      const name = fixedAnsi(state.add(0x1D0), 33);
      result.charGen.name = name.text;
      result.charGen.nameBytes = name.bytes;
      result.charGen.nameValid = name.valid;
      result.charGen.remainingAttributes = readU32(state.add(0x1A0));
      result.charGen.remainingSkillCredits = readU32(state.add(0x1B4));
      result.charGen.verification = readU32(state.add(0x220));
      result.charGen.createAsAdmin = readU32(state.add(0x224));
    }
  }

  send(result);
}

function hookThiscall(label, rva, collect) {
  Interceptor.attach(base.add(rva), {
    onEnter(args) {
      const event = { type: 'call', name: label };
      collect.call(this, event, args);
      send(event);
    },
  });
}

hookThiscall('UIFlow::QueueUIMode', RVA.queueUiMode, function (event, args) {
  event.mode = hex(args[0].toUInt32());
});

Interceptor.attach(base.add(RVA.useNewMode), {
  onLeave() {
    setTimeout(function () { currentSnapshot('UIFlow::UseNewMode'); }, 0);
  },
});

hookThiscall(
  'UIPersistantData::RecvNotice_CharacterSet',
  RVA.persistentCharacterSetNotice,
  function (event, args) {
    event.roster = snapshotCharacterSet(args[0]);
  });

Interceptor.attach(base.add(RVA.characterSetNotice), {
  onEnter(args) {
    send({
      type: 'call',
      name: 'ECM_Character::SendNotice_CharacterSet',
      roster: snapshotCharacterSet(args[0]),
    });
  },
});

hookThiscall('gmCharacterManagementUI::EnterGame', RVA.enterGame, function () {});
hookThiscall(
  'gmCharacterManagementUI::SelectCharacter',
  RVA.selectCharacter,
  function (event, args) {
    event.gid = hex(args[0].toUInt32());
  });
hookThiscall('gmCharGenMainUI::DoFinish', RVA.doFinish, function (event, args) {
  event.creditCheck = args[0].toInt32() !== 0;
});
hookThiscall('CPlayerSystem::LogOnCharacter', RVA.logOnCharacter, function (event, args) {
  event.gid = hex(args[0].toUInt32());
});
hookThiscall('CPlayerSystem::DeleteCharacter', RVA.deleteCharacter, function (event, args) {
  event.gid = hex(args[0].toUInt32());
});
hookThiscall('CPlayerSystem::RestoreCharacter', RVA.restoreCharacter, function (event, args) {
  event.argument = hex(args[0].toUInt32());
});

Interceptor.attach(base.add(RVA.sendEnterWorldRequest), {
  onEnter() {
    send({ type: 'call', name: 'Proto_UI::SendEnterWorldRequest' });
  },
});

Interceptor.attach(base.add(RVA.sendEnterWorld), {
  onEnter(args) {
    send({
      type: 'call',
      name: 'Proto_UI::SendEnterWorld',
      gid: hex(args[0].toUInt32()),
    });
  },
});

Interceptor.attach(base.add(RVA.sendCharGenResult), {
  onEnter() {
    send({ type: 'call', name: 'Proto_UI::SendCharGenResult' });
  },
});

Interceptor.attach(base.add(RVA.charGenVerificationNotice), {
  onEnter(args) {
    send({
      type: 'call',
      name: 'CM_CharGen::SendNotice_CharGenVerificationResponse',
      response: args[0].toInt32(),
    });
  },
});

hookThiscall(
  'gmCharGenMainUI::RecvNotice_CharGenVerificationResponse',
  RVA.recvCharGenVerification,
  function (event, args) {
    event.response = args[0].toInt32();
  });

hookThiscall(
  'gmCharacterManagementUI::RecvNotice_BeginEnterWorld',
  RVA.recvBeginEnterWorld,
  function () {});

hookThiscall(
  'CPlayerSystem::Handle_CharacterDelete',
  RVA.handleCharacterDelete,
  function () {});

send({
  type: 'ready',
  base: base.toString(),
  pointerSize: Process.pointerSize,
  passive: true,
});
currentSnapshot('attach');
