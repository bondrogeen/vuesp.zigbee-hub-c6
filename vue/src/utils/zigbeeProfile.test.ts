import test from 'node:test';
import assert from 'node:assert/strict';
import { StructCodec } from 'vuesp-struct';

import {
  ZIGBEE_PROFILE_SCHEMA,
  ZIGBEE_PROFILE_HEADER_SIZE,
  ZIGBEE_PROFILE_STRUCT_SIZE,
  ZIGBEE_PROFILE_TOTAL_SIZE,
} from '../generated/zigbeeProfile.ts';
import {
  ZIGBEE_PROFILE_API_URL,
  ZIGBEE_PROFILE_FORMAT_VERSION,
  ZIGBEE_PROFILE_MAGIC,
  ZigbeeProfileSiteError,
  compileZigbeeProfile,
  fetchZigbeeProfileFromSite,
  zigbeeCrc32,
  zigbeeProfileApiUrl,
  zigbeeProfileAutoCandidates,
  zigbeeProfileAutoKey,
  zigbeeProfileCatalogUrl,
} from './zigbeeProfile.ts';

const textBytes = (text: string): Uint8Array => new TextEncoder().encode(text);

test('zigbeeCrc32 matches the firmware IEEE vector', () => {
  assert.equal(zigbeeCrc32(textBytes('123456789')), 0xcbf43926);
});

test('compileZigbeeProfile builds a VPZ2 container with CRC32', () => {
  const { bytes, profile } = compileZigbeeProfile({
    version: 2,
    manufacturer: 'TestVendor',
    model: 'TS0207',
    binds: [{ endpoint: 1, cluster: 0x0006 }],
    reports: [],
    attrs: [
      {
        endpoint: 1,
        cluster: 0x0402,
        attr: 0x0000,
        type: 0x29,
        flags: 0,
        name: 'temperature',
        scale: -2,
        unit: 1,
      },
    ],
    commands: [],
    actions: [
      {
        endpoint: 0,
        cluster: 0x0006,
        command: 0x01,
        flags: 2,
        manufacturerCode: 0,
        payloadLen: 1,
        payload: 'aa',
        actionId: 5,
        name: 'single',
      },
    ],
    gestures: [],
  });

  assert.equal(profile.model, 'TS0207');
  assert.equal(bytes.length, ZIGBEE_PROFILE_TOTAL_SIZE);
  assert.equal(new TextDecoder().decode(bytes.subarray(0, 4)), ZIGBEE_PROFILE_MAGIC);
  assert.equal(bytes[4], ZIGBEE_PROFILE_FORMAT_VERSION);
  assert.equal(bytes[5], 0);

  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  assert.equal(view.getUint16(6, true), ZIGBEE_PROFILE_STRUCT_SIZE);
  const structBytes = bytes.subarray(ZIGBEE_PROFILE_HEADER_SIZE);
  assert.equal(structBytes.length, ZIGBEE_PROFILE_STRUCT_SIZE);
  assert.equal(view.getUint32(8, true), zigbeeCrc32(structBytes));

  const codec = new StructCodec().init({
    enums: ZIGBEE_PROFILE_SCHEMA.enums,
    structs: ZIGBEE_PROFILE_SCHEMA.structs,
    partialArrays: true,
    countFields: {
      binds: 'bindCount',
      reports: 'reportCount',
      attrs: 'attrCount',
      commands: 'commandCount',
      actions: 'actionCount',
      gestures: 'gestureCount',
    },
    strict: true,
    strictRanges: true,
    bytesAs: 'hex',
  });
  const decoded = codec.decodeStruct('ZigbeeProfile', structBytes);
  assert.equal(decoded.bindCount, 1);
  assert.equal(decoded.attrCount, 1);
  assert.equal(decoded.actionCount, 1);
  assert.equal(decoded.gestureCount, 0);
  const attrs = decoded.attrs as Array<Record<string, unknown>>;
  assert.equal(attrs[0].name, 'temperature');
  assert.equal(attrs[0].scale, -2);
  const actions = decoded.actions as Array<Record<string, unknown>>;
  assert.equal(actions[0].name, 'single');
  assert.equal(actions[0].payloadLen, 1);
});

test('compileZigbeeProfile encodes v2 gestures and named-only actions', () => {
  const { bytes } = compileZigbeeProfile({
    version: 2,
    manufacturer: '',
    model: 'lumi.sensor_switch',
    binds: [],
    reports: [],
    attrs: [],
    commands: [],
    actions: [
      {
        endpoint: 0,
        cluster: 0x0006,
        command: 0x00,
        flags: 4,
        manufacturerCode: 0,
        payloadLen: 0,
        payload: '',
        actionId: 7,
        name: 'many',
      },
    ],
    gestures: [
      {
        endpoint: 0,
        cluster: 0x0006,
        attr: 0x0000,
        type: 0x10,
        flags: 0,
        manufacturerCode: 0,
        kind: 0,
        pressValue: 0,
        releaseValue: 1,
        holdMs: 1000,
        singleActionId: 1,
        doubleActionId: 0,
        tripleActionId: 0,
        quadrupleActionId: 0,
        manyActionId: 7,
        holdActionId: 5,
        releaseActionId: 6,
      },
      {
        endpoint: 1,
        cluster: 0x0006,
        attr: 0x8000,
        type: 0x20,
        flags: 1,
        manufacturerCode: 0x115f,
        kind: 1,
        pressValue: 0,
        releaseValue: 0,
        holdMs: 0,
        singleActionId: 1,
        doubleActionId: 2,
        tripleActionId: 3,
        quadrupleActionId: 4,
        manyActionId: 7,
        holdActionId: 0,
        releaseActionId: 0,
      },
    ],
  });

  assert.equal(bytes.length, ZIGBEE_PROFILE_TOTAL_SIZE);
  assert.equal(new TextDecoder().decode(bytes.subarray(0, 4)), ZIGBEE_PROFILE_MAGIC);

  const codec = new StructCodec().init({
    enums: ZIGBEE_PROFILE_SCHEMA.enums,
    structs: ZIGBEE_PROFILE_SCHEMA.structs,
    partialArrays: true,
    countFields: {
      binds: 'bindCount',
      reports: 'reportCount',
      attrs: 'attrCount',
      commands: 'commandCount',
      actions: 'actionCount',
      gestures: 'gestureCount',
    },
    strict: true,
    strictRanges: true,
    bytesAs: 'hex',
  });
  const decoded = codec.decodeStruct('ZigbeeProfile', bytes.subarray(ZIGBEE_PROFILE_HEADER_SIZE));
  assert.equal(decoded.gestureCount, 2);
  const actions = decoded.actions as Array<Record<string, unknown>>;
  assert.equal(actions[0].flags, 4);
  assert.equal(actions[0].name, 'many');
  const gestures = decoded.gestures as Array<Record<string, unknown>>;
  assert.equal(gestures[0].kind, 0);
  assert.equal(gestures[0].holdMs, 1000);
  assert.equal(gestures[0].singleActionId, 1);
  assert.equal(gestures[0].releaseActionId, 6);
  assert.equal(gestures[1].kind, 1);
  assert.equal(gestures[1].flags, 1);
  assert.equal(gestures[1].manufacturerCode, 0x115f);
  assert.equal(gestures[1].doubleActionId, 2);
  assert.equal(gestures[1].manyActionId, 7);
});

test('compileZigbeeProfile rejects malformed input and schema violations', () => {
  assert.throws(() => compileZigbeeProfile('{bad json'), /Invalid JSON/);
  assert.throws(() => compileZigbeeProfile([] as unknown as Record<string, unknown>), Error);
  assert.throws(() => compileZigbeeProfile({ version: 2, model: '' }), /model is required/);
  assert.throws(() => compileZigbeeProfile({ version: 1, model: 'M' }), /Unsupported profile version/);
  assert.throws(() => compileZigbeeProfile({ version: 3, model: 'M' }), /Unsupported profile version/);
  assert.throws(() => compileZigbeeProfile({ version: 2, model: 'M', extra: 1 }), Error);
  assert.throws(
    () =>
      compileZigbeeProfile({
        version: 2,
        model: 'M',
        binds: Array.from({ length: 5 }, () => ({ endpoint: 1, cluster: 6 })),
      }),
    Error,
  );
  assert.throws(
    () =>
      compileZigbeeProfile({
        version: 2,
        model: 'M',
        gestures: Array.from({ length: 5 }, () => ({
          endpoint: 0,
          cluster: 6,
          attr: 0,
          type: 0,
          flags: 0,
          manufacturerCode: 0,
          kind: 0,
          pressValue: 0,
          releaseValue: 1,
          holdMs: 0,
          singleActionId: 0,
          doubleActionId: 0,
          tripleActionId: 0,
          quadrupleActionId: 0,
          manyActionId: 0,
          holdActionId: 0,
          releaseActionId: 0,
        })),
      }),
    Error,
  );
});

test('zigbeeProfileAutoCandidates skips applied, empty-model, attempted and suppressed devices', () => {
  const devices = [
    { short: 1, manufacturer: 'Vendor', model: 'M1', profileApplied: false },
    { short: 2, manufacturer: 'Vendor', model: 'M2', profileApplied: true },
    { short: 3, manufacturer: 'Vendor', model: '  ', profileApplied: false },
    { short: 4, manufacturer: 'Vendor', model: 'M4', profileApplied: false },
    { short: 5, manufacturer: 'Vendor', model: 'M5', profileApplied: false },
  ];
  const attempted = new Set([zigbeeProfileAutoKey(devices[3])]);
  const suppressed = new Set([zigbeeProfileAutoKey(devices[4])]);
  assert.deepEqual(
    zigbeeProfileAutoCandidates(devices, attempted, suppressed).map(device => device.short),
    [1],
  );
});

test('zigbeeProfileCatalogUrl encodes names and works with model only', () => {
  assert.equal(
    zigbeeProfileCatalogUrl('Test Vendor', 'TS 0207'),
    'https://vuesp.ru/zigbee/device?manufacturer=Test%20Vendor&model=TS%200207',
  );
  assert.equal(zigbeeProfileCatalogUrl('', 'TS0207'), 'https://vuesp.ru/zigbee/device?model=TS0207');
  assert.equal(zigbeeProfileCatalogUrl('TestVendor', ''), '');
  assert.equal(zigbeeProfileCatalogUrl('  ', '  '), '');
});

const SITE_PROFILE = {
  version: 2,
  manufacturer: 'TestVendor',
  model: 'TS0207',
  binds: [{ endpoint: 1, cluster: 0x0006 }],
  reports: [],
  attrs: [],
  commands: [],
  actions: [],
  gestures: [],
};

const withMockFetch = async (mock: typeof fetch, run: () => Promise<void>): Promise<void> => {
  const original = globalThis.fetch;
  globalThis.fetch = mock;
  try {
    await run();
  } finally {
    globalThis.fetch = original;
  }
};

const assertSiteError = async (run: () => Promise<unknown>, code: string): Promise<void> => {
  await assert.rejects(run, (error: unknown) => {
    assert.ok(error instanceof ZigbeeProfileSiteError);
    assert.equal(error.code, code);
    return true;
  });
};

test('zigbeeProfileApiUrl builds the site API URL', () => {
  assert.equal(ZIGBEE_PROFILE_API_URL, 'https://vuesp.ru/api/zigbee-profile');
  assert.equal(
    zigbeeProfileApiUrl('Test Vendor', 'TS 0207'),
    'https://vuesp.ru/api/zigbee-profile?manufacturer=Test%20Vendor&model=TS%200207',
  );
  assert.equal(
    zigbeeProfileApiUrl('', 'TS0207'),
    'https://vuesp.ru/api/zigbee-profile?model=TS0207',
  );
  assert.equal(zigbeeProfileApiUrl('TestVendor', ''), '');
});

test('fetchZigbeeProfileFromSite picks the first profile with data and compiles it', async () => {
  let requested = '';
  let signal: AbortSignal | null | undefined;

  await withMockFetch(
    (async (input, init) => {
      requested = String(input);
      signal = init?.signal;
      return new Response(
        JSON.stringify({
          state: true,
          profiles: [{ slug: 'empty', profile: null }, { slug: 'ready', profile: SITE_PROFILE }],
        }),
        { status: 200, headers: { 'Content-Type': 'application/json' } },
      );
    }) as typeof fetch,
    async () => {
      const compiled = await fetchZigbeeProfileFromSite('Test Vendor', 'TS 0207');
      assert.equal(
        requested,
        'https://vuesp.ru/api/zigbee-profile?manufacturer=Test%20Vendor&model=TS%200207',
      );
      assert.ok(signal);
      assert.equal(compiled.profile.model, 'TS0207');
      assert.equal(compiled.bytes.length, ZIGBEE_PROFILE_TOTAL_SIZE);
      assert.equal(new TextDecoder().decode(compiled.bytes.subarray(0, 4)), ZIGBEE_PROFILE_MAGIC);
    },
  );
});

test('fetchZigbeeProfileFromSite reports missing profile, missing model and fetch failures', async () => {
  await assertSiteError(() => fetchZigbeeProfileFromSite('TestVendor', ''), 'missing-model');

  await withMockFetch(
    (async () =>
      new Response(JSON.stringify({ state: true, profiles: [] }), {
        status: 200,
        headers: { 'Content-Type': 'application/json' },
      })) as typeof fetch,
    async () => {
      await assertSiteError(() => fetchZigbeeProfileFromSite('TestVendor', 'TS0207'), 'not-found');
    },
  );

  await withMockFetch(
    (async () =>
      new Response(JSON.stringify({ state: false, error: 'failed' }), {
        status: 200,
        headers: { 'Content-Type': 'application/json' },
      })) as typeof fetch,
    async () => {
      await assertSiteError(() => fetchZigbeeProfileFromSite('TestVendor', 'TS0207'), 'fetch-failed');
    },
  );

  await withMockFetch(
    (async () => new Response('error', { status: 500 })) as typeof fetch,
    async () => {
      await assertSiteError(() => fetchZigbeeProfileFromSite('TestVendor', 'TS0207'), 'fetch-failed');
    },
  );

  await withMockFetch(
    (async () => {
      throw new Error('timeout');
    }) as typeof fetch,
    async () => {
      await assertSiteError(() => fetchZigbeeProfileFromSite('TestVendor', 'TS0207'), 'fetch-failed');
    },
  );
});
