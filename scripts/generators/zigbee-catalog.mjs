#!/usr/bin/env node
// Generates the public Zigbee device catalog for vuesp.ru from
// catalog/zigbee/index.json and the full Zigbee2MQTT devices database.
//
// Output (default ../../vuesp.ru/public/zigbee-catalog):
//   catalog.json — metadata + inline VPZ2 v2 profile for every device
//
// Usage:
//   node scripts/generators/zigbee-catalog.mjs
//   node scripts/generators/zigbee-catalog.mjs --check
//   node scripts/generators/zigbee-catalog.mjs --out <dir>

import { createRequire } from 'node:module';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import {
  buildAttrDefs,
  buildGeneratedProfile,
  buildTuyaAttrDefs,
  fnv1a32,
  mergeCollisionAttrs,
  sortAttrDefs,
  truncateUtf8,
} from './zigbee-z2m.mjs';

const requireFromWeb = createRequire(new URL('../../vue/package.json', import.meta.url));
const { parseSchema, StructCodec } = requireFromWeb('vuesp-struct');

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const sourcePath = join(root, 'src/zigbee/profile_format.h');
const catalogDir = join(root, 'catalog/zigbee');
const indexPath = join(catalogDir, 'index.json');

const ZIGBEE_PROFILE_MAGIC = 'VPZ2';
const ZIGBEE_PROFILE_VERSION = 2;
const ZIGBEE_PROFILE_HEADER_SIZE = 12;
const ZIGBEE_PROFILE_MAX_NAME_BYTES = 23;

const parseArgs = (argv) => {
  const args = { check: false, out: join(root, '../../vuesp.ru/public/zigbee-catalog') };
  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === '--check') {
      args.check = true;
    } else if (arg === '--out') {
      const value = argv[i + 1];
      if (!value) throw new Error('--out требует путь к каталогу');
      args.out = resolve(process.cwd(), value);
      i += 1;
    } else if (arg.startsWith('--out=')) {
      const value = arg.slice('--out='.length);
      if (!value) throw new Error('--out требует путь к каталогу');
      args.out = resolve(process.cwd(), value);
    } else {
      throw new Error(`неизвестный аргумент: ${arg}`);
    }
  }
  return args;
};

/** CRC32 IEEE (reflected 0xEDB88320, init/xorout 0xFFFFFFFF), matches profile_codec.cpp. */
const zigbeeCrc32 = (data) => {
  let crc = 0xffffffff;
  for (let i = 0; i < data.length; i += 1) {
    crc ^= data[i];
    for (let bit = 0; bit < 8; bit += 1) {
      crc = (crc & 1) !== 0 ? ((crc >>> 1) ^ 0xedb88320) >>> 0 : crc >>> 1;
    }
  }
  return (crc ^ 0xffffffff) >>> 0;
};

const toBytes = (text) => new TextEncoder().encode(text);

const readJson = (path, label) => {
  let text;
  try {
    text = readFileSync(path, 'utf8');
  } catch (error) {
    throw new Error(`${label}: не удалось прочитать ${path}: ${error.message ?? error}`);
  }
  try {
    return JSON.parse(text);
  } catch (error) {
    throw new Error(`${label}: некорректный JSON в ${path}: ${error.message ?? error}`);
  }
};

const stripUpdated = (text) => {
  try {
    const parsed = JSON.parse(text);
    if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) return null;
    if (typeof parsed.updated !== 'string') return null;
    delete parsed.updated;
    return JSON.stringify(parsed);
  } catch {
    return null;
  }
};

const sameIgnoringUpdated = (current, expected) => {
  const currentStripped = stripUpdated(current.toString('utf8'));
  const expectedStripped = stripUpdated(expected.toString('utf8'));
  return currentStripped !== null && currentStripped === expectedStripped;
};

const writeOrCheck = (path, content, check) => {
  if (!check) {
    mkdirSync(dirname(path), { recursive: true });
    writeFileSync(path, content);
    return true;
  }
  let current = null;
  try {
    current = readFileSync(path);
  } catch {
    current = null;
  }
  const expected = Buffer.isBuffer(content) ? content : Buffer.from(content, 'utf8');
  if (current && current.equals(expected)) return true;
  if (current && sameIgnoringUpdated(current, expected)) return true;
  console.error(`[zigbee-catalog] устарел: ${relative(root, path)}`);
  return false;
};

const compileProfile = (codec, structSize, profile, label) => {
  if (profile === null || typeof profile !== 'object' || Array.isArray(profile)) {
    throw new Error(`${label}: профиль должен быть объектом`);
  }
  if (profile.version !== ZIGBEE_PROFILE_VERSION) {
    throw new Error(
      `${label}: неподдерживаемая версия ${String(profile.version)} (ожидается ${ZIGBEE_PROFILE_VERSION})`,
    );
  }
  const model = typeof profile.model === 'string' ? profile.model.trim() : '';
  if (!model) throw new Error(`${label}: поле model обязательно`);

  let encoded;
  try {
    encoded = codec.encodeStruct('ZigbeeProfile', profile, { exactBytes: true });
  } catch (error) {
    throw new Error(`${label}: ${error.message ?? error}`);
  }
  const structBytes = new Uint8Array(encoded);
  if (structBytes.length !== structSize) {
    throw new Error(`${label}: размер структуры ${structBytes.length}, ожидается ${structSize}`);
  }

  const bytes = new Uint8Array(ZIGBEE_PROFILE_HEADER_SIZE + structBytes.length);
  bytes.set(toBytes(ZIGBEE_PROFILE_MAGIC), 0);
  bytes[4] = ZIGBEE_PROFILE_VERSION;
  bytes[5] = 0;
  const view = new DataView(bytes.buffer);
  view.setUint16(6, structBytes.length, true);
  view.setUint32(8, zigbeeCrc32(structBytes), true);
  bytes.set(structBytes, ZIGBEE_PROFILE_HEADER_SIZE);

  return { profile, bytes: Buffer.from(bytes) };
};

const cleanText = (value) => (typeof value === 'string' ? value.trim() : '');

const fingerprintList = (fingerprint) => {
  if (!fingerprint) return [];
  return Array.isArray(fingerprint) ? fingerprint : [fingerprint];
};

const zigbeeModelList = (zigbeeModel) => {
  if (!zigbeeModel) return [];
  const items = Array.isArray(zigbeeModel) ? zigbeeModel : [zigbeeModel];
  return items.filter((item) => typeof item === 'string');
};

const modelIdList = (modelId) => {
  if (Array.isArray(modelId)) return modelId.filter((item) => typeof item === 'string');
  return typeof modelId === 'string' ? [modelId] : [];
};

const slugify = (value) => {
  const text = String(value ?? '')
    .normalize('NFKD')
    .replace(/[\u0300-\u036f]/g, '')
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-+|-+$/g, '');
  return text || 'device';
};

const compareText = (a, b) => (a < b ? -1 : a > b ? 1 : 0);

const aliasKey = (alias) => JSON.stringify([alias.vendor, alias.model, alias.description]);

const addAlias = (record, alias) => {
  if (!alias) return;
  const normalized = {
    vendor: cleanText(alias.vendor),
    model: cleanText(alias.model),
    description: cleanText(alias.description),
  };
  if (!normalized.vendor && !normalized.model) return;
  record.aliases.set(aliasKey(normalized), normalized);
};

const mergeAttrs = (record, attrs) => {
  for (const attr of attrs) {
    const key = `${attr.cluster}:${attr.attr}`;
    if (!record.attrs.has(key)) record.attrs.set(key, attr);
  }
};

const parseExposes = (prepared) => {
  let exposes = prepared.exposes;
  if (typeof exposes === 'function') {
    try {
      exposes = exposes({ isDummyDevice: true }, {});
    } catch {
      exposes = [];
    }
  }
  if (Array.isArray(exposes)) return exposes;
  if (exposes && typeof exposes === 'object') return [exposes];
  return [];
};

const loadZigbee2Mqtt = () => {
  const pkgPath = requireFromWeb.resolve('zigbee-herdsman-converters/package.json');
  const pkg = readJson(pkgPath, 'zigbee-herdsman-converters');
  const packageRoot = dirname(pkgPath);
  const mainModule = requireFromWeb('zigbee-herdsman-converters');
  const devicesModule = requireFromWeb(join(packageRoot, 'dist/devices/index.js'));
  const definitions = devicesModule.default;
  if (!Array.isArray(definitions)) {
    throw new Error('zigbee-herdsman-converters: dist/devices/index.js не экспортирует массив devices');
  }
  return {
    packageName: pkg.name ?? 'zigbee-herdsman-converters',
    packageVersion: pkg.version ?? 'unknown',
    prepareDefinition: mainModule.prepareDefinition,
    definitions,
  };
};

const buildZigbee2MqttRecords = (z2m) => {
  const records = new Map();

  for (const rawDefinition of z2m.definitions) {
    let definition = rawDefinition;
    try {
      definition = z2m.prepareDefinition(rawDefinition);
    } catch {
      definition = rawDefinition;
    }

    const exposes = parseExposes(definition);
    const clusters = new Set();
    for (const converter of [...(definition.fromZigbee ?? []), ...(rawDefinition.fromZigbee ?? [])]) {
      if (typeof converter?.cluster === 'string') clusters.add(converter.cluster);
    }
    const attrs = buildAttrDefs(exposes, clusters);
    const tuyaAttrs = buildTuyaAttrDefs(
      definition?.meta?.tuyaDatapoints ? definition : rawDefinition,
      exposes,
      attrs,
      Math.max(0, 16 - attrs.length),
    );
    const allAttrs = [...attrs, ...tuyaAttrs];

    const defVendor = cleanText(definition.vendor ?? rawDefinition.vendor);
    const defSku = cleanText(definition.model ?? rawDefinition.model);
    const defDescription = cleanText(definition.description ?? rawDefinition.description);
    const defAlias = { vendor: defVendor, model: defSku, description: defDescription };

    const keysForDefinition = [];
    const topFingerprintKeys = [];
    const topZigbeeModelKeys = [];

    const addRecordKey = (manufacturer, model, meta, priority, keyList) => {
      const man = typeof manufacturer === 'string' ? manufacturer : '';
      const mod = typeof model === 'string' ? model : '';
      const rawKey = JSON.stringify([man, mod]);
      let record = records.get(rawKey);
      if (!record) {
        record = {
          rawManufacturer: man,
          rawModel: mod,
          vendor: meta.vendor,
          sku: meta.model,
          description: meta.description,
          aliases: new Map(),
          attrs: new Map(),
          curated: false,
        };
        records.set(rawKey, record);
      } else if (priority) {
        if (meta.vendor) record.vendor = meta.vendor;
        if (meta.model) record.sku = meta.model;
        if (meta.description) record.description = meta.description;
      } else if (!record.vendor && !record.sku) {
        record.vendor = meta.vendor;
        record.sku = meta.model;
        record.description = meta.description;
      }

      mergeAttrs(record, allAttrs);
      addAlias(record, defAlias);
      if (!keyList.includes(rawKey)) keyList.push(rawKey);
      if (!keysForDefinition.includes(rawKey)) keysForDefinition.push(rawKey);
      return rawKey;
    };

    // Top-level fingerprints: on-wire manufacturerName/modelID.
    for (const fp of fingerprintList(definition.fingerprint)) {
      const manufacturer = typeof fp?.manufacturerName === 'string' ? fp.manufacturerName : '';
      for (const model of modelIdList(fp?.modelID)) {
        const key = addRecordKey(
          manufacturer,
          model,
          { vendor: defVendor, model: defSku, description: defDescription },
          false,
          topFingerprintKeys,
        );
        if (!topFingerprintKeys.includes(key)) topFingerprintKeys.push(key);
      }
      if (!fp?.modelID || !modelIdList(fp?.modelID).length) {
        const key = addRecordKey(
          manufacturer,
          '',
          { vendor: defVendor, model: defSku, description: defDescription },
          false,
          topFingerprintKeys,
        );
        if (!topFingerprintKeys.includes(key)) topFingerprintKeys.push(key);
      }
    }

    // Top-level zigbeeModel fallback matches any manufacturer.
    for (const model of zigbeeModelList(definition.zigbeeModel)) {
      const key = addRecordKey(
        '',
        model,
        { vendor: defVendor, model: defSku, description: defDescription },
        false,
        topZigbeeModelKeys,
      );
      if (!topZigbeeModelKeys.includes(key)) topZigbeeModelKeys.push(key);
    }

    const whiteLabelAliases = [];
    for (const whiteLabel of definition.whiteLabel ?? []) {
      if (!whiteLabel || typeof whiteLabel !== 'object') continue;
      const meta = {
        vendor: cleanText(whiteLabel.vendor) || defVendor,
        model: cleanText(whiteLabel.model) || defSku,
        description: cleanText(whiteLabel.description) || defDescription,
      };
      if (whiteLabel.fingerprint) {
        for (const fp of fingerprintList(whiteLabel.fingerprint)) {
          const manufacturer = typeof fp?.manufacturerName === 'string' ? fp.manufacturerName : '';
          const models = modelIdList(fp?.modelID);
          if (models.length) {
            for (const model of models) {
              addRecordKey(manufacturer, model, meta, true, keysForDefinition);
            }
          } else {
            addRecordKey(manufacturer, '', meta, true, keysForDefinition);
          }
        }
      } else {
        whiteLabelAliases.push({
          vendor: meta.vendor,
          model: meta.model,
          description: cleanText(whiteLabel.description),
        });
      }
    }

    // Attach aliases without their own fingerprint to one primary record only.
    const primaryKey = topZigbeeModelKeys[0] ?? topFingerprintKeys[0] ?? keysForDefinition[0];
    const primaryRecord = primaryKey ? records.get(primaryKey) : null;
    if (primaryRecord) {
      for (const alias of whiteLabelAliases) addAlias(primaryRecord, alias);
      addAlias(primaryRecord, defAlias);
    }
  }

  return [...records.values()];
};

const applyCuratedProfiles = (recordsList, curatedProfiles) => {
  const consumed = new Set();
  for (const curated of curatedProfiles) {
    const man = truncateUtf8(curated.profile.manufacturer ?? '', ZIGBEE_PROFILE_MAX_NAME_BYTES);
    const mod = truncateUtf8(curated.profile.model ?? '', ZIGBEE_PROFILE_MAX_NAME_BYTES);
    const exact = recordsList.find(
      (record) =>
        !consumed.has(record) &&
        !record.curated &&
        truncateUtf8(record.rawManufacturer, ZIGBEE_PROFILE_MAX_NAME_BYTES) === man &&
        truncateUtf8(record.rawModel, ZIGBEE_PROFILE_MAX_NAME_BYTES) === mod,
    );
    if (exact) {
      exact.curated = true;
      exact.curatedProfile = curated.profile;
      exact.curatedName = curated.entry.name ?? '';
      exact.curatedDescription = curated.entry.description ?? '';
      consumed.add(exact);
      continue;
    }

    const modelOnly = recordsList.find(
      (record) =>
        !consumed.has(record) &&
        !record.curated &&
        truncateUtf8(record.rawModel, ZIGBEE_PROFILE_MAX_NAME_BYTES) === mod &&
        truncateUtf8(record.rawManufacturer, ZIGBEE_PROFILE_MAX_NAME_BYTES) === '',
    );
    if (modelOnly) {
      modelOnly.rawManufacturer = man;
      modelOnly.rawModel = mod;
      modelOnly.curated = true;
      modelOnly.curatedProfile = curated.profile;
      modelOnly.curatedName = curated.entry.name ?? '';
      modelOnly.curatedDescription = curated.entry.description ?? '';
      consumed.add(modelOnly);
      continue;
    }

    const sameModel = recordsList.find(
      (record) =>
        truncateUtf8(record.rawModel, ZIGBEE_PROFILE_MAX_NAME_BYTES) === mod && record.vendor,
    );
    const record = {
      rawManufacturer: man,
      rawModel: mod,
      vendor: sameModel?.vendor ?? '',
      sku: sameModel?.sku ?? mod,
      description: curated.entry.description ?? '',
      aliases: new Map(),
      attrs: new Map(),
      curated: true,
      curatedProfile: curated.profile,
      curatedName: curated.entry.name ?? '',
      curatedDescription: curated.entry.description ?? '',
    };
    consumed.add(record);
    recordsList.push(record);
  }
};

const buildSlugMap = (recordsList) => {
  const sorted = [...recordsList].sort((a, b) => {
    const keyA = `${a.rawManufacturer}\u0000${a.rawModel}`;
    const keyB = `${b.rawManufacturer}\u0000${b.rawModel}`;
    return compareText(keyA, keyB);
  });
  const used = new Set();
  const slugs = new Map();
  for (const record of sorted) {
    const baseSource = [record.rawManufacturer, record.rawModel].filter(Boolean).join(' ');
    const base = slugify(baseSource || `${record.vendor} ${record.sku}`).slice(0, 64);
    let slug = base;
    let salt = 0;
    const seed = `${record.rawManufacturer}\u0000${record.rawModel}`;
    while (used.has(slug)) {
      const hash = fnv1a32(`${seed}#${salt}`).slice(0, 6);
      slug = `${base.slice(0, Math.max(1, 64 - hash.length - 1))}-${hash}`;
      salt += 1;
    }
    used.add(slug);
    slugs.set(record, slug);
  }
  return slugs;
};

const run = () => {
  const { check, out } = parseArgs(process.argv.slice(2));
  const source = readFileSync(sourcePath, 'utf8');
  const schema = parseSchema(source, { file: 'src/zigbee/profile_format.h' });
  const structSize = schema.structs.ZigbeeProfile.size;

  const codec = new StructCodec().init({
    enums: schema.enums,
    structs: schema.structs,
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

  const index = readJson(indexPath, 'index.json');
  if (!index || !Array.isArray(index.profiles)) {
    throw new Error('index.json: ожидается объект с массивом profiles');
  }

  const curatedProfiles = [];
  for (const entry of index.profiles) {
    const file = typeof entry?.file === 'string' ? entry.file.trim() : '';
    if (!file || !file.endsWith('.json')) {
      throw new Error(`index.json: некорректное поле file: ${JSON.stringify(entry?.file)}`);
    }
    const profilePayload = readJson(join(catalogDir, file), file);
    const { profile } = compileProfile(codec, structSize, profilePayload, file);
    curatedProfiles.push({ entry, profile });
  }

  const z2m = loadZigbee2Mqtt();
  const recordsList = buildZigbee2MqttRecords(z2m);
  applyCuratedProfiles(recordsList, curatedProfiles);
  mergeCollisionAttrs(recordsList, ZIGBEE_PROFILE_MAX_NAME_BYTES);

  const slugs = buildSlugMap(recordsList);
  const catalogProfiles = [];
  let profileCount = 0;
  let noModelCount = 0;

  for (const record of recordsList) {
    const manufacturer = truncateUtf8(record.rawManufacturer, ZIGBEE_PROFILE_MAX_NAME_BYTES);
    const model = truncateUtf8(record.rawModel, ZIGBEE_PROFILE_MAX_NAME_BYTES);
    const attrs = sortAttrDefs([...record.attrs.values()]);

    let profile = null;
    if (record.curated && record.curatedProfile) {
      profile = record.curatedProfile;
    } else if (model) {
      profile = buildGeneratedProfile({
        manufacturer: record.rawManufacturer,
        model: record.rawModel,
        attrs,
      });
    }

    if (profile) {
      let encoded;
      try {
        encoded = codec.encodeStruct('ZigbeeProfile', profile, { exactBytes: true });
      } catch (error) {
        throw new Error(
          `профиль ${manufacturer || '<empty>'}/${model}: ${error.message ?? error}`,
        );
      }
      if (new Uint8Array(encoded).length !== structSize) {
        throw new Error(`профиль ${manufacturer || '<empty>'}/${model}: неверный размер структуры`);
      }
      profileCount += 1;
    } else {
      noModelCount += 1;
    }

    const vendor = record.curated && record.curatedProfile ? cleanText(record.vendor) : cleanText(record.vendor);
    const sku = cleanText(record.sku);
    const displayName =
      cleanText(record.curatedName) ||
      [vendor, sku].filter(Boolean).join(' ') ||
      model ||
      manufacturer ||
      'Unknown';
    const description =
      cleanText(record.curatedDescription) || cleanText(record.description) || '';

    const mainAliasKey = JSON.stringify([vendor, sku]);
    const aliases = [...record.aliases.values()]
      .filter((alias) => JSON.stringify([alias.vendor, alias.model]) !== mainAliasKey)
      .map((alias) => {
        const item = { vendor: alias.vendor, model: alias.model };
        if (alias.description) item.description = alias.description;
        return item;
      })
      .sort((a, b) => compareText(a.vendor, b.vendor) || compareText(a.model, b.model));

    const properties = [...new Set((profile?.attrs ?? attrs).map((attr) => attr.name))];

    const serialized = {
      slug: slugs.get(record),
      manufacturer,
      model,
      vendor,
      name: displayName,
      description,
      profile,
    };
    if (properties.length) serialized.properties = properties;
    if (aliases.length) serialized.aliases = aliases;
    if (record.curated) serialized.curated = true;
    if (!model) serialized.note = 'no-model';
    catalogProfiles.push(serialized);
  }

  catalogProfiles.sort(
    (a, b) =>
      compareText(a.name.toLowerCase(), b.name.toLowerCase()) ||
      compareText(a.manufacturer.toLowerCase(), b.manufacturer.toLowerCase()) ||
      compareText(a.model.toLowerCase(), b.model.toLowerCase()) ||
      compareText(a.slug, b.slug),
  );

  const catalog = {
    version: ZIGBEE_PROFILE_VERSION,
    updated: new Date().toISOString().slice(0, 10),
    source: `${z2m.packageName}@${z2m.packageVersion}`,
    profiles: catalogProfiles,
  };
  const catalogPath = join(out, 'catalog.json');
  const content = JSON.stringify(catalog) + '\n';

  const ok = writeOrCheck(catalogPath, content, check);
  if (check && !ok) {
    process.exitCode = 1;
    return;
  }
  if (check) {
    console.log(
      `[zigbee-catalog] всё актуально (${catalogProfiles.length} записей, ${profileCount} профилей)`,
    );
    return;
  }
  console.log(
    `[zigbee-catalog] обновлено: ${relative(root, catalogPath)} (${catalogProfiles.length} записей, ${profileCount} профилей, без model: ${noModelCount}, ${Buffer.byteLength(content)} байт)`,
  );
};

try {
  run();
} catch (error) {
  console.error(`[zigbee-catalog] ${error.message ?? error}`);
  process.exitCode = 1;
}
