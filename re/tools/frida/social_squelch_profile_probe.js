'use strict';

const base = Process.getModuleByName('acclient.exe').base;
const communication = base.add(0x470be4).readPointer();
const isEmpty = new NativeFunction(
  base.add(0x2b1af0), 'int', ['pointer'], 'thiscall');

function readPString(address) {
  const buffer = address.readPointer();
  if (buffer.isNull()) return '';
  return buffer.add(0x14).readUtf8String() || '';
}

try {
  if (communication.isNull()) {
    throw new Error('communication system is null');
  }
  const table = communication.add(0x34);
  const buckets = table.add(8).readPointer();
  const tableSize = table.add(12).readU32();
  const elementCount = table.add(16).readU32();
  if (tableSize === 0 || tableSize > 4096 || buckets.isNull()) {
    throw new Error('invalid squelch table layout');
  }
  if (elementCount > 100) {
    throw new Error('invalid squelch element count ' + elementCount);
  }

  const visited = new Set();
  const entries = [];
  let traversed = 0;
  for (let bucket = 0; bucket < tableSize; ++bucket) {
    let node = buckets.add(bucket * Process.pointerSize).readPointer();
    while (!node.isNull()) {
      const key = node.toString();
      if (visited.has(key)) throw new Error('squelch bucket cycle');
      visited.add(key);
      ++traversed;
      if (traversed > elementCount) {
        throw new Error('squelch traversal exceeded element count');
      }
      const info = node.add(4);
      if (isEmpty(info) === 0) {
        const name = readPString(info.add(20));
        if (!name || entries.length >= 100) {
          throw new Error('invalid squelch entry');
        }
        entries.push({
          name: name,
          scope: info.add(16).readS32() !== 0 ? 'account' : 'character'
        });
      }
      node = node.add(28).readPointer();
    }
  }
  if (traversed !== elementCount) {
    throw new Error('squelch traversal did not match element count');
  }
  send({
    communication: communication.toString(),
    tableSize: tableSize,
    elementCount: elementCount,
    entries: entries
  });
} catch (error) {
  send({error: String(error), stack: error.stack || ''});
}
