import test from 'node:test';
import assert from 'node:assert/strict';

interface IZigbeeAttrDef {
  endpoint: number;
  cluster: number;
  attr: number;
  type: number;
  flags: number;
  name: string;
  scale: number;
  unit: number;
}

interface ICollisionRecord {
  rawManufacturer: string;
  rawModel: string;
  curated?: boolean;
  attrs: Map<string, IZigbeeAttrDef> | IZigbeeAttrDef[];
}

interface ITestCollisionRecord {
  rawManufacturer: string;
  rawModel: string;
  curated?: boolean;
  attrs: Map<string, IZigbeeAttrDef>;
}

interface IGeneratedProfile {
  version: number;
  manufacturer: string;
  model: string;
  attrs: IZigbeeAttrDef[];
}

interface ITuyaDefinition {
  meta?: {
    tuyaDatapoints?: unknown[];
  };
}

interface IZigbeeZ2mModule {
  buildAttrDefs(
    exposes: unknown,
    clusters: Set<string> | string[],
  ): IZigbeeAttrDef[];
  buildTuyaAttrDefs(
    definition: ITuyaDefinition | null | undefined,
    exposes: unknown,
    existingAttrs?: IZigbeeAttrDef[],
    maxAttrs?: number,
  ): IZigbeeAttrDef[];
  truncateUtf8(value: string, maxBytes?: number): string;
  mergeCollisionAttrs<T extends ICollisionRecord>(records: T[], maxBytes?: number): T[];
  buildGeneratedProfile(input: {
    manufacturer: string;
    model: string;
    attrs: IZigbeeAttrDef[];
  }): IGeneratedProfile;
}

const loadZigbeeZ2m = async (): Promise<IZigbeeZ2mModule> => {
  const url = new URL('../../../scripts/generators/zigbee-z2m.mjs', import.meta.url).href;
  return (await import(url)) as IZigbeeZ2mModule;
};

test('buildAttrDefs maps standard Zigbee2MQTT properties with cluster gating', async () => {
  const { buildAttrDefs } = await loadZigbeeZ2m();
  const exposes = [
    { property: 'temperature' },
    { property: 'humidity' },
    { property: 'pressure' },
    { property: 'illuminance' },
    { property: 'occupancy' },
    { property: 'contact' },
    { property: 'tamper' },
    { property: 'battery' },
    { property: 'voltage', unit: 'mV' },
    { property: 'state', type: 'binary', value_on: 'ON' },
    { property: 'brightness' },
    { property: 'power' },
    { property: 'current' },
    { property: 'energy' },
    { property: 'co2' },
  ];

  const disabled = buildAttrDefs(exposes, new Set());
  assert.equal(disabled.length, 0);

  const attrs = buildAttrDefs(
    exposes,
    new Set([
      'msTemperatureMeasurement',
      'msRelativeHumidity',
      'msPressureMeasurement',
      'msIlluminanceMeasurement',
      'msOccupancySensing',
      'ssIasZone',
      'genPowerCfg',
      'genOnOff',
      'genLevelCtrl',
      'haElectricalMeasurement',
      'seMetering',
      'msCO2',
    ]),
  );
  const byName = new Map(attrs.map((attr) => [attr.name, attr]));
  assert.equal(byName.get('temperature')?.cluster, 0x0402);
  assert.equal(byName.get('temperature')?.type, 0x29);
  assert.equal(byName.get('temperature')?.scale, 0);
  assert.equal(byName.get('temperature')?.unit, 0);
  assert.equal(byName.get('humidity')?.cluster, 0x0405);
  assert.equal(byName.get('pressure')?.cluster, 0x0403);
  assert.equal(byName.get('illuminance')?.cluster, 0x0400);
  assert.equal(byName.get('occupancy')?.type, 0x18);
  assert.equal(attrs.filter((attr) => attr.cluster === 0x0500).length, 1);
  assert.equal(byName.get('contact')?.attr, 0x0002);
  assert.equal(byName.get('contact')?.type, 0x19);
  assert.equal(byName.get('battery')?.attr, 0x0021);
  assert.equal(byName.get('voltage')?.attr, 0x0020);
  assert.equal(byName.get('state')?.type, 0x10);
  assert.equal(byName.get('brightness')?.cluster, 0x0008);
  assert.equal(byName.get('power')?.attr, 0x050b);
  assert.equal(byName.get('current')?.attr, 0x0508);
  assert.equal(byName.get('energy')?.attr, 0x0000);
  assert.equal(byName.get('energy')?.type, 0x25);
  assert.equal(byName.get('co2')?.cluster, 0x040d);
  assert.equal(byName.get('co2')?.type, 0x39);
  assert.equal(byName.get('co2')?.scale, 6);
  assert.equal(byName.get('co2')?.unit, 8);
});

test('buildAttrDefs ignores non on/off state and picks electrical voltage', async () => {
  const { buildAttrDefs } = await loadZigbeeZ2m();
  const attrs = buildAttrDefs(
    [
      { property: 'state', type: 'enum', values: ['OPEN', 'CLOSE'] },
      { property: 'voltage', unit: 'V' },
    ],
    new Set(['genOnOff', 'haElectricalMeasurement']),
  );
  assert.equal(attrs.some((attr) => attr.name === 'state'), false);
  assert.equal(attrs.length, 1);
  assert.equal(attrs[0]?.name, 'voltage');
  assert.equal(attrs[0]?.cluster, 0x0b04);
  assert.equal(attrs[0]?.attr, 0x0505);
});

test('buildTuyaAttrDefs maps Tuya datapoints with types, scale/unit and dedup', async () => {
  const { buildAttrDefs, buildTuyaAttrDefs } = await loadZigbeeZ2m();
  const definition: ITuyaDefinition = {
    meta: {
      tuyaDatapoints: [
        [1, 'temperature', {}],
        [2, 'humidity', {}],
        [4, 'battery', {}],
        [9, 'temperature_unit', {}],
        [10, 'contact', {}],
        [11, 'schedule_monday', {}],
        [12, 'voltage', {}],
        [2, 'ignored_duplicate_dp', {}],
        [5, null, {}],
        [5, 'preset', {}],
      ],
    },
  };
  const exposes = [
    { property: 'temperature', type: 'numeric', unit: '°C' },
    { property: 'humidity', type: 'numeric', unit: '%' },
    { property: 'battery', type: 'numeric', unit: '%' },
    { property: 'temperature_unit', type: 'enum', values: ['celsius', 'fahrenheit'] },
    { property: 'contact', type: 'binary', value_on: 'ON' },
    { property: 'schedule_monday', type: 'text' },
    { property: 'voltage', type: 'numeric', unit: 'V' },
    { property: 'preset', type: 'enum', values: ['manual', 'auto'] },
  ];

  const standard = buildAttrDefs(exposes, new Set(['tuya', 'manuSpecificTuya']));
  assert.equal(standard.some((attr) => attr.cluster === 0xef00), false);

  const attrs = buildTuyaAttrDefs(definition, exposes);
  const byName = new Map(attrs.map((attr) => [attr.name, attr]));

  assert.equal(attrs.length, 8);
  for (const attr of attrs) {
    assert.equal(attr.endpoint, 0);
    assert.equal(attr.cluster, 0xef00);
    assert.equal(attr.flags, 0);
  }

  assert.equal(byName.get('temperature')?.attr, 1);
  assert.equal(byName.get('temperature')?.type, 0x2b);
  assert.equal(byName.get('temperature')?.scale, -1);
  assert.equal(byName.get('temperature')?.unit, 1);

  assert.equal(byName.get('humidity')?.attr, 2);
  assert.equal(byName.get('humidity')?.scale, 0);
  assert.equal(byName.get('humidity')?.unit, 2);
  assert.equal(attrs.some((attr) => attr.name === 'ignored_duplicate_dp'), false);

  assert.equal(byName.get('battery')?.attr, 4);
  assert.equal(byName.get('battery')?.unit, 2);

  assert.equal(byName.get('temperature_unit')?.attr, 9);
  assert.equal(byName.get('temperature_unit')?.type, 0x30);
  assert.equal(byName.get('temperature_unit')?.unit, 0);

  assert.equal(byName.get('contact')?.type, 0x10);
  assert.equal(byName.get('contact')?.unit, 9);

  assert.equal(byName.get('schedule_monday')?.type, 0x42);
  assert.equal(byName.get('schedule_monday')?.unit, 0);

  assert.equal(byName.get('voltage')?.attr, 12);
  assert.equal(byName.get('voltage')?.unit, 3);
  assert.equal(byName.get('voltage')?.scale, 0);

  assert.equal(byName.get('preset')?.attr, 5);
  assert.equal(byName.get('preset')?.type, 0x30);
});

test('buildTuyaAttrDefs deduplicates existing attrs, keeps names unique and limits to 16', async () => {
  const { buildTuyaAttrDefs } = await loadZigbeeZ2m();
  const existing: IZigbeeAttrDef[] = [
    {
      endpoint: 0,
      cluster: 0x0402,
      attr: 0,
      type: 0x29,
      flags: 0,
      name: 'temperature',
      scale: 0,
      unit: 0,
    },
    {
      endpoint: 0,
      cluster: 0xef00,
      attr: 1,
      type: 0x2b,
      flags: 0,
      name: 'tuya_dp1',
      scale: 0,
      unit: 0,
    },
  ];
  const definition: ITuyaDefinition = {
    meta: {
      tuyaDatapoints: [
        [1, 'temperature', {}],
        [2, 'temperature', {}],
      ],
    },
  };
  const attrs = buildTuyaAttrDefs(definition, [], existing, 16);
  assert.equal(attrs.length, 1);
  assert.equal(attrs[0]?.attr, 2);
  assert.equal(attrs[0]?.name, 'temperature_2');
  assert.equal(attrs[0]?.scale, -1);

  const datapoints: unknown[] = [[30, '  Some Very Long Property Name For Test  ', {}]];
  for (let dp = 0; dp < 19; dp += 1) {
    datapoints.push([dp, `unknown_property_${dp}`, {}]);
  }
  datapoints.push([19, 'temperature', {}]);
  const manyDefinition: ITuyaDefinition = { meta: { tuyaDatapoints: datapoints } };
  const limited = buildTuyaAttrDefs(manyDefinition, [], [], 16);
  assert.equal(limited.length, 16);
  assert.ok(limited.some((attr) => attr.name === 'temperature' && attr.attr === 19));
  const names = new Set(limited.map((attr) => attr.name));
  assert.equal(names.size, limited.length);
  for (const attr of limited) {
    assert.ok(Buffer.byteLength(attr.name, 'utf8') <= 19);
    assert.match(attr.name, /^[a-z0-9_]+$/);
  }
  assert.equal(
    limited.some((attr) => attr.name.startsWith('some_very_long')),
    true,
  );
  assert.ok(
    limited.every(
      (attr) => attr.name === 'temperature' || attr.type === 0x2b,
    ),
  );
});

test('truncateUtf8 keeps 23-byte names and does not cut UTF-8 characters', async () => {
  const { truncateUtf8 } = await loadZigbeeZ2m();

  assert.equal(Buffer.byteLength(truncateUtf8('a'.repeat(30), 23), 'utf8'), 23);
  const truncatedCyrillic = truncateUtf8('Температура датчик', 23);
  assert.ok(Buffer.byteLength(truncatedCyrillic, 'utf8') <= 23);
  assert.equal(truncatedCyrillic.includes('\uFFFD'), false);
  assert.ok(Buffer.byteLength(truncateUtf8('Температура датчик', 10), 'utf8') <= 10);
});

test('collision group merges attrs and keeps plain 23-byte profile names', async () => {
  const { truncateUtf8, mergeCollisionAttrs, buildGeneratedProfile } =
    await loadZigbeeZ2m();
  const longA = 'EFEKTA_Air_Quality_Station';
  const longB = 'EFEKTA_Air_Quality_Station_2';
  const temperature: IZigbeeAttrDef = {
    endpoint: 0,
    cluster: 0x0402,
    attr: 0,
    type: 0x29,
    flags: 0,
    name: 'temperature',
    scale: 0,
    unit: 0,
  };
  const humidity: IZigbeeAttrDef = {
    endpoint: 0,
    cluster: 0x0405,
    attr: 0,
    type: 0x21,
    flags: 0,
    name: 'humidity',
    scale: 0,
    unit: 0,
  };
  const records: ITestCollisionRecord[] = [
    {
      rawManufacturer: '',
      rawModel: longA,
      attrs: new Map([[`${temperature.cluster}:${temperature.attr}`, temperature]]),
    },
    {
      rawManufacturer: '',
      rawModel: longB,
      attrs: new Map([[`${humidity.cluster}:${humidity.attr}`, humidity]]),
    },
    {
      rawManufacturer: 'Other',
      rawModel: longA,
      attrs: new Map(),
    },
  ];

  mergeCollisionAttrs(records, 23);

  for (const record of records.slice(0, 2)) {
    const profile = buildGeneratedProfile({
      manufacturer: record.rawManufacturer,
      model: record.rawModel,
      attrs: [...record.attrs.values()],
    });
    assert.equal(profile.model, truncateUtf8(record.rawModel, 23));
    assert.equal(profile.model.includes('~'), false);
    assert.deepEqual(
      profile.attrs.map((attr) => attr.name),
      ['temperature', 'humidity'],
    );
  }
  assert.equal(records[0]?.attrs.size, 2);
  assert.equal(records[2]?.attrs.size, 0);
});
