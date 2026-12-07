'use strict';

// One-shot live proof for the retail character-advancement receivers.
// The caller supplies a target and an exact cost read immediately beforehand
// from the character snapshot. Production bridge code must re-query both.
//
// #include _endscene.js

const module = Process.getModuleByName('acclient.exe');
const ORDER_MAGIC = 0xF7B1;
const ORDER_HEADER_LENGTH = 8;
const RVA_SEND_TO_WEENIE = 0x1473D0;
const RECEIVERS = {
  attribute: { rva: 0x2A8E90, opcode: 0x45 },
  vital: { rva: 0x2A8FA0, opcode: 0x44 },
  skill: { rva: 0x2A90B0, opcode: 0x46 },
  train: { rva: 0x2A91C0, opcode: 0x47 }
};

let pending = null;
let dispatching = false;
let dispatched = false;
let pumpError = 'EndScene not resolved';
let endSceneAddress = null;
const observations = [];

function record(value) {
  observations.push(value);
  send(value);
}

for (const kind of Object.keys(RECEIVERS)) {
  const receiver = RECEIVERS[kind];
  Interceptor.attach(module.base.add(receiver.rva), {
    onEnter(args) {
      this.record = {
        type: 'receiver_enter',
        kind: kind,
        target: args[0].toUInt32(),
        cost: args[1].toUInt32()
      };
      record(this.record);
    },
    onLeave(retval) {
      record({
        type: 'receiver_leave',
        kind: kind,
        target: this.record.target,
        cost: this.record.cost,
        returned: retval.toInt32() !== 0
      });
    }
  });
}

Interceptor.attach(module.base.add(RVA_SEND_TO_WEENIE), {
  onEnter(args) {
    const blob = args[0];
    const length = args[1].toUInt32();
    if (blob.isNull() || length < ORDER_HEADER_LENGTH + 4 || length > 4096) {
      return;
    }
    if ((blob.readU32() >>> 0) !== ORDER_MAGIC) {
      return;
    }
    const opcode = blob.add(ORDER_HEADER_LENGTH).readU32() >>> 0;
    const matchedKind = Object.keys(RECEIVERS).find(
      (kind) => RECEIVERS[kind].opcode === opcode);
    if (matchedKind === undefined) {
      return;
    }
    const value = {
      type: 'advancement_order',
      kind: matchedKind,
      opcode: opcode,
      length: length
    };
    if (length >= 16) {
      value.target = blob.add(12).readU32() >>> 0;
    }
    if (length >= 20) {
      value.cost = blob.add(16).readU32() >>> 0;
    }
    record(value);
  }
});

try {
  endSceneAddress = resolveEndScene();
  Interceptor.attach(endSceneAddress, {
    onEnter() {
      if (pending === null || dispatching || dispatched) {
        return;
      }
      const request = pending;
      pending = null;
      dispatching = true;
      dispatched = true;
      record({
        type: 'dispatch_start',
        kind: request.kind,
        target: request.target,
        cost: request.cost
      });
      try {
        const receiver = RECEIVERS[request.kind];
        const invoke = new NativeFunction(
          module.base.add(receiver.rva), 'int', ['uint', 'uint'], 'mscdecl');
        const returned = invoke(request.target, request.cost) !== 0;
        record({
          type: 'dispatch_return',
          kind: request.kind,
          target: request.target,
          cost: request.cost,
          returned: returned
        });
      } catch (error) {
        record({
          type: 'dispatch_error',
          kind: request.kind,
          target: request.target,
          cost: request.cost,
          message: String(error)
        });
      } finally {
        dispatching = false;
      }
    }
  });
  pumpError = null;
  record({
    type: 'pump',
    ok: true,
    endScene: endSceneAddress.toString(),
    rva: endSceneRva(endSceneAddress)
  });
} catch (error) {
  pumpError = String(error && error.message ? error.message : error);
  record({ type: 'pump', ok: false, error: pumpError });
}

rpc.exports = {
  status() {
    return {
      pumpOk: pumpError === null,
      pumpError: pumpError,
      endScene: endSceneAddress ? endSceneAddress.toString() : null,
      endSceneRva: endSceneAddress ? endSceneRva(endSceneAddress) : null,
      queued: pending !== null,
      dispatching: dispatching,
      dispatched: dispatched,
      observations: observations.slice()
    };
  },
  queue(kind, target, cost) {
    if (pumpError !== null) {
      throw new Error('no main-thread pump: ' + pumpError);
    }
    if (!(kind in RECEIVERS)) {
      throw new Error('unknown advancement kind: ' + kind);
    }
    if (pending !== null || dispatching || dispatched) {
      throw new Error('this probe permits exactly one dispatch');
    }
    const parsedTarget = Number(target);
    const parsedCost = Number(cost);
    if (!Number.isInteger(parsedTarget) || parsedTarget <= 0 ||
        parsedTarget > 0xFFFFFFFF ||
        !Number.isInteger(parsedCost) || parsedCost <= 0 ||
        parsedCost > 0xFFFFFFFF) {
      throw new Error('target and cost must be positive uint32 values');
    }
    pending = {
      kind: kind,
      target: parsedTarget >>> 0,
      cost: parsedCost >>> 0
    };
    return true;
  }
};
