// Pure mapping helpers between Zigbee2MQTT definitions and the VPZ2 v2 profile.

// Unit ids from src/zigbee/profile_format.h (enum zigbeeUnit).
const ZIGBEE_UNIT_NONE = 0;
const ZIGBEE_UNIT_C = 1;
const ZIGBEE_UNIT_PERCENT = 2;
const ZIGBEE_UNIT_VOLT = 3;
const ZIGBEE_UNIT_AMP = 4;
const ZIGBEE_UNIT_WATT = 5;
const ZIGBEE_UNIT_HPA = 6;
const ZIGBEE_UNIT_LUX = 7;
const ZIGBEE_UNIT_PPM = 8;
const ZIGBEE_UNIT_BOOL = 9;

// Tuya cluster 0xEF00 stores datapoint ids in the attr field.
export const ZIGBEE_TUYA_CLUSTER = 0xef00;

// Ordered by priority: the profile holds at most 16 attrs.
// Standard attributes rendered by firmware keep scale=0/unit=0 so the built-in
// renderAttr() formatting is preserved.
export const ZIGBEE2MQTT_ATTR_MAP = [
  {
    property: 'temperature',
    clusterName: 'msTemperatureMeasurement',
    cluster: 0x0402,
    attr: 0x0000,
    type: 0x29,
    name: 'temperature',
  },
  {
    property: 'humidity',
    clusterName: 'msRelativeHumidity',
    cluster: 0x0405,
    attr: 0x0000,
    type: 0x21,
    name: 'humidity',
  },
  {
    property: 'pressure',
    clusterName: 'msPressureMeasurement',
    cluster: 0x0403,
    attr: 0x0000,
    type: 0x29,
    name: 'pressure',
  },
  {
    property: 'illuminance',
    clusterName: 'msIlluminanceMeasurement',
    cluster: 0x0400,
    attr: 0x0000,
    type: 0x21,
    name: 'illuminance',
  },
  {
    property: 'occupancy',
    clusterName: 'msOccupancySensing',
    cluster: 0x0406,
    attr: 0x0000,
    type: 0x18,
    name: 'occupancy',
  },
  {
    property: 'contact',
    clusterName: 'ssIasZone',
    cluster: 0x0500,
    attr: 0x0002,
    type: 0x19,
    name: 'contact',
  },
  {
    property: 'water_leak',
    clusterName: 'ssIasZone',
    cluster: 0x0500,
    attr: 0x0002,
    type: 0x19,
    name: 'water_leak',
  },
  {
    property: 'smoke',
    clusterName: 'ssIasZone',
    cluster: 0x0500,
    attr: 0x0002,
    type: 0x19,
    name: 'smoke',
  },
  {
    property: 'tamper',
    clusterName: 'ssIasZone',
    cluster: 0x0500,
    attr: 0x0002,
    type: 0x19,
    name: 'tamper',
  },
  {
    property: 'battery_low',
    clusterName: 'ssIasZone',
    cluster: 0x0500,
    attr: 0x0002,
    type: 0x19,
    name: 'battery_low',
  },
  {
    property: 'battery',
    clusterName: 'genPowerCfg',
    cluster: 0x0001,
    attr: 0x0021,
    type: 0x20,
    name: 'battery',
  },
  {
    property: 'voltage',
    clusterName: 'genPowerCfg',
    cluster: 0x0001,
    attr: 0x0020,
    type: 0x20,
    name: 'voltage',
    filter: (expose) => expose.unit === 'mV',
  },
  {
    property: 'voltage',
    clusterName: 'haElectricalMeasurement',
    cluster: 0x0b04,
    attr: 0x0505,
    type: 0x21,
    name: 'voltage',
    filter: (expose) => expose.unit !== 'mV',
  },
  {
    property: 'state',
    clusterName: 'genOnOff',
    cluster: 0x0006,
    attr: 0x0000,
    type: 0x10,
    name: 'state',
    filter: (expose) =>
      expose.type === 'binary' &&
      (expose.value_on === 'ON' ||
        expose.value_on === true ||
        (Array.isArray(expose.values) && expose.values.includes('ON'))),
  },
  {
    property: 'brightness',
    clusterName: 'genLevelCtrl',
    cluster: 0x0008,
    attr: 0x0000,
    type: 0x20,
    name: 'brightness',
  },
  {
    property: 'power',
    clusterName: 'haElectricalMeasurement',
    cluster: 0x0b04,
    attr: 0x050b,
    type: 0x29,
    name: 'power',
  },
  {
    property: 'power',
    clusterName: 'seMetering',
    cluster: 0x0702,
    attr: 0x0400,
    type: 0x2a,
    name: 'power',
  },
  {
    property: 'current',
    clusterName: 'haElectricalMeasurement',
    cluster: 0x0b04,
    attr: 0x0508,
    type: 0x21,
    name: 'current',
  },
  {
    property: 'energy',
    clusterName: 'seMetering',
    cluster: 0x0702,
    attr: 0x0000,
    type: 0x25,
    name: 'energy',
  },
  {
    property: 'co2',
    clusterName: 'msCO2',
    cluster: 0x040d,
    attr: 0x0000,
    type: 0x39,
    name: 'co2',
    scale: 6,
    unit: ZIGBEE_UNIT_PPM,
  },
  {
    property: 'pm25',
    clusterName: 'pm25Measurement',
    cluster: 1066,
    attr: 0x0000,
    type: 0x39,
    name: 'pm25',
  },
];

const attrPriority = new Map(
  ZIGBEE2MQTT_ATTR_MAP.map((item, index) => [`${item.cluster}:${item.attr}`, index]),
);

export const flattenExposes = (exposes) => {
  const result = [];
  const visit = (item) => {
    if (!item || typeof item !== 'object') return;
    if (Array.isArray(item)) {
      for (const child of item) visit(child);
      return;
    }
    if (typeof item.property === 'string' || typeof item.name === 'string') result.push(item);
    if (item.features) visit(item.features);
  };
  visit(exposes);
  return result;
};

export const sortAttrDefs = (attrs) =>
  [...attrs].sort((a, b) => {
    const rankA = attrPriority.get(`${a.cluster}:${a.attr}`) ?? Number.MAX_SAFE_INTEGER;
    const rankB = attrPriority.get(`${b.cluster}:${b.attr}`) ?? Number.MAX_SAFE_INTEGER;
    if (rankA !== rankB) return rankA - rankB;
    if (a.cluster !== b.cluster) return a.cluster - b.cluster;
    return a.attr - b.attr;
  });

export const buildAttrDefs = (exposes, clusters) => {
  const clusterSet = clusters instanceof Set ? clusters : new Set(clusters ?? []);
  const byProperty = new Map();
  for (const expose of flattenExposes(exposes)) {
    const property = typeof expose.property === 'string' ? expose.property : expose.name;
    if (typeof property !== 'string' || !property) continue;
    if (!byProperty.has(property)) byProperty.set(property, []);
    byProperty.get(property).push(expose);
  }

  const attrs = [];
  const usedProperties = new Set();
  const usedAttrs = new Set();

  for (const def of ZIGBEE2MQTT_ATTR_MAP) {
    if (usedProperties.has(def.property)) continue;
    if (!clusterSet.has(def.clusterName)) continue;
    const candidates = byProperty.get(def.property);
    if (!candidates?.length) continue;
    if (def.filter && !candidates.some(def.filter)) continue;

    usedProperties.add(def.property);
    const attrKey = `${def.cluster}:${def.attr}`;
    if (usedAttrs.has(attrKey)) continue;
    usedAttrs.add(attrKey);

    attrs.push({
      endpoint: 0,
      cluster: def.cluster,
      attr: def.attr,
      type: def.type,
      flags: 0,
      name: def.name,
      scale: def.scale ?? 0,
      unit: def.unit ?? 0,
    });
    if (attrs.length >= 16) break;
  }

  return attrs;
};

export const truncateUtf8 = (value, maxBytes = 23) => {
  const text = String(value ?? '');
  if (Buffer.byteLength(text, 'utf8') <= maxBytes) return text;
  let result = '';
  let length = 0;
  for (const char of text) {
    const size = Buffer.byteLength(char, 'utf8');
    if (length + size > maxBytes) break;
    result += char;
    length += size;
  }
  return result;
};

export const fnv1a32 = (value) => {
  const bytes = Buffer.from(String(value ?? ''), 'utf8');
  let hash = 0x811c9dc5;
  for (const byte of bytes) {
    hash ^= byte;
    hash = Math.imul(hash, 0x01000193);
  }
  return (hash >>> 0).toString(16).padStart(8, '0');
};

const TUYA_ATTR_NAME_MAX_BYTES = 19;

const sanitizeTuyaProperty = (value) =>
  String(value ?? '')
    .trim()
    .toLowerCase()
    .replace(/[^a-z0-9_]+/g, '_')
    .replace(/^_+|_+$/g, '');

const tuyaTypeFromExpose = (expose) => {
  switch (expose?.type) {
    case 'binary':
      return 0x10;
    case 'enum':
      return 0x30;
    case 'text':
      return 0x42;
    case 'numeric':
    default:
      return 0x2b;
  }
};

const tuyaUnitFromExpose = (unit) => {
  if (typeof unit !== 'string') return ZIGBEE_UNIT_NONE;
  switch (unit.trim()) {
    case '°C':
    case '℃':
    case 'C':
      return ZIGBEE_UNIT_C;
    case '%':
      return ZIGBEE_UNIT_PERCENT;
    case 'V':
    case 'mV':
    case 'Volt':
      return ZIGBEE_UNIT_VOLT;
    case 'A':
    case 'mA':
      return ZIGBEE_UNIT_AMP;
    case 'W':
      return ZIGBEE_UNIT_WATT;
    case 'hPa':
      return ZIGBEE_UNIT_HPA;
    case 'lx':
    case 'lux':
      return ZIGBEE_UNIT_LUX;
    case 'ppm':
      return ZIGBEE_UNIT_PPM;
    default:
      return ZIGBEE_UNIT_NONE;
  }
};

const tuyaPropertyDisplay = (property, expose, type) => {
  if (type === 0x10) return { scale: 0, unit: ZIGBEE_UNIT_BOOL };
  switch (property) {
    case 'temperature':
      // Tuya numeric temperature datapoints are reported in tenths of a degree.
      return { scale: -1, unit: ZIGBEE_UNIT_C };
    case 'humidity':
    case 'battery':
      return { scale: 0, unit: ZIGBEE_UNIT_PERCENT };
    case 'pressure':
    case 'hectopascal':
      return { scale: 0, unit: ZIGBEE_UNIT_HPA };
    case 'illuminance':
      return { scale: 0, unit: ZIGBEE_UNIT_LUX };
    case 'co2':
      return { scale: 0, unit: ZIGBEE_UNIT_PPM };
    case 'voltage':
    case 'power':
    case 'current':
    case 'energy':
      return { scale: 0, unit: tuyaUnitFromExpose(expose?.unit) };
    default:
      return { scale: 0, unit: ZIGBEE_UNIT_NONE };
  }
};

const TUYA_PROPERTY_PRIORITY = [
  'temperature',
  'humidity',
  'battery',
  'pressure',
  'illuminance',
  'co2',
  'contact',
  'water_leak',
  'smoke',
  'occupancy',
  'state',
  'switch',
  'voltage',
  'power',
  'current',
  'energy',
];

const tuyaPriority = new Map(
  TUYA_PROPERTY_PRIORITY.map((property, index) => [property, index]),
);

const reserveTuyaAttrName = (property, usedNames) => {
  const base = truncateUtf8(property, TUYA_ATTR_NAME_MAX_BYTES);
  if (!base) return '';
  if (!usedNames.has(base)) {
    usedNames.add(base);
    return base;
  }
  for (let suffixIndex = 2; suffixIndex < 100; suffixIndex += 1) {
    const suffix = `_${suffixIndex}`;
    const name =
      truncateUtf8(base, TUYA_ATTR_NAME_MAX_BYTES - suffix.length) + suffix;
    if (!usedNames.has(name)) {
      usedNames.add(name);
      return name;
    }
  }
  const suffix = `_${fnv1a32(property).slice(0, 6)}`;
  const name =
    truncateUtf8(base, TUYA_ATTR_NAME_MAX_BYTES - suffix.length) + suffix;
  usedNames.add(name);
  return name;
};

export const buildTuyaAttrDefs = (
  definition,
  exposes,
  existingAttrs = [],
  maxAttrs = 16,
) => {
  const limit = Math.max(0, Math.floor(Number(maxAttrs) || 0));
  if (limit === 0) return [];
  const datapoints = definition?.meta?.tuyaDatapoints;
  if (!Array.isArray(datapoints)) return [];

  const exposeByProperty = new Map();
  for (const expose of flattenExposes(exposes)) {
    const property = typeof expose.property === 'string' ? expose.property : expose.name;
    if (typeof property === 'string' && property && !exposeByProperty.has(property)) {
      exposeByProperty.set(property, expose);
    }
  }

  const existing = Array.isArray(existingAttrs) ? existingAttrs : [];
  const usedAttrs = new Set();
  const usedNames = new Set();
  for (const attr of existing) {
    if (!attr || typeof attr !== 'object') continue;
    if (Number.isFinite(attr.cluster) && Number.isFinite(attr.attr)) {
      usedAttrs.add(`${attr.cluster}:${attr.attr}`);
    }
    if (typeof attr.name === 'string' && attr.name) usedNames.add(attr.name);
  }

  const seenDp = new Set();
  const candidates = [];
  for (const entry of datapoints) {
    if (!Array.isArray(entry)) continue;
    const [dp, property] = entry;
    if (!Number.isInteger(dp) || dp < 0 || dp > 255) continue;
    if (typeof property !== 'string' || !property.trim()) continue;
    if (seenDp.has(dp)) continue;
    seenDp.add(dp);
    const attrKey = `${ZIGBEE_TUYA_CLUSTER}:${dp}`;
    if (usedAttrs.has(attrKey)) continue;
    const normalized = sanitizeTuyaProperty(property);
    if (!normalized) continue;
    const expose = exposeByProperty.get(property.trim());
    const type = tuyaTypeFromExpose(expose);
    const { scale, unit } = tuyaPropertyDisplay(normalized, expose, type);
    candidates.push({
      index: candidates.length,
      dp,
      property: normalized,
      type,
      scale,
      unit,
    });
  }

  candidates.sort((a, b) => {
    const rankA = tuyaPriority.get(a.property) ?? Number.MAX_SAFE_INTEGER;
    const rankB = tuyaPriority.get(b.property) ?? Number.MAX_SAFE_INTEGER;
    if (rankA !== rankB) return rankA - rankB;
    return a.index - b.index;
  });

  const attrs = [];
  for (const item of candidates) {
    if (attrs.length >= limit) break;
    const attrKey = `${ZIGBEE_TUYA_CLUSTER}:${item.dp}`;
    if (usedAttrs.has(attrKey)) continue;
    const name = reserveTuyaAttrName(item.property, usedNames);
    if (!name) continue;
    usedAttrs.add(attrKey);
    attrs.push({
      endpoint: 0,
      cluster: ZIGBEE_TUYA_CLUSTER,
      attr: item.dp,
      type: item.type,
      flags: 0,
      name,
      scale: item.scale,
      unit: item.unit,
    });
  }
  return attrs;
};

export const buildGeneratedProfile = ({ manufacturer, model, attrs }) => ({
  version: 2,
  manufacturer: truncateUtf8(manufacturer, 23),
  model: truncateUtf8(model, 23),
  binds: [],
  reports: [],
  attrs: sortAttrDefs(attrs ?? []).slice(0, 16),
  commands: [],
  actions: [],
  gestures: [],
});

/**
 * Records that truncate to the same (manufacturer, model) key target the same
 * on-wire identity in firmware. Merge their attrs so any profile in the group
 * matches the real device. Curated records are left untouched and win.
 */
export const mergeCollisionAttrs = (records, maxBytes = 23) => {
  const groups = new Map();
  for (const record of records) {
    if (!record || record.curated) continue;
    const model = truncateUtf8(record.rawModel ?? '', maxBytes);
    if (!model) continue;
    const manufacturer = truncateUtf8(record.rawManufacturer ?? '', maxBytes);
    const key = JSON.stringify([manufacturer, model]);
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push(record);
  }

  for (const group of groups.values()) {
    if (group.length < 2) continue;
    const merged = new Map();
    for (const record of group) {
      const attrs =
        record.attrs instanceof Map
          ? record.attrs.values()
          : Array.isArray(record.attrs)
            ? record.attrs
            : [];
      for (const attr of attrs) {
        if (!attr || typeof attr !== 'object') continue;
        const key = `${attr.cluster}:${attr.attr}`;
        if (!merged.has(key)) merged.set(key, attr);
      }
    }
    const attrs = sortAttrDefs([...merged.values()]).slice(0, 16);
    for (const record of group) {
      if (record.attrs instanceof Map) {
        record.attrs = new Map(attrs.map((attr) => [`${attr.cluster}:${attr.attr}`, attr]));
      } else {
        record.attrs = attrs;
      }
    }
  }

  return records;
};
