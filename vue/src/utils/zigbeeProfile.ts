import { StructCodec } from 'vuesp-struct';

import {
  ZIGBEE_PROFILE_HEADER_SIZE,
  ZIGBEE_PROFILE_SCHEMA,
  ZIGBEE_PROFILE_STRUCT_SIZE,
  ZIGBEE_PROFILE_TOTAL_SIZE,
} from '../generated/zigbeeProfile.ts';

export const ZIGBEE_PROFILE_FORMAT_VERSION = 2;
export const ZIGBEE_PROFILE_MAGIC = 'VPZ2';
export const ZIGBEE_PROFILE_CATALOG_URL = 'https://vuesp.ru/zigbee/device';
export const ZIGBEE_PROFILE_API_URL = 'https://vuesp.ru/api/zigbee-profile';
export const ZIGBEE_PROFILE_SITE_TIMEOUT_MS = 10000;

export type TZigbeeProfileSiteErrorCode = 'fetch-failed' | 'missing-model' | 'not-found';

export interface ICompiledZigbeeProfile {
  bytes: Uint8Array;
  profile: Record<string, unknown>;
}

interface IZigbeeSiteProfileEntry {
  slug?: string;
  manufacturer?: string;
  model?: string;
  vendor?: string;
  name?: string;
  description?: string;
  profile?: Record<string, unknown> | null;
}

interface IZigbeeSiteProfilesResponse {
  state?: boolean;
  profiles?: IZigbeeSiteProfileEntry[];
  error?: string;
}

export class ZigbeeProfileSiteError extends Error {
  readonly code: TZigbeeProfileSiteErrorCode;

  constructor(code: TZigbeeProfileSiteErrorCode, message: string) {
    super(message);
    this.name = 'ZigbeeProfileSiteError';
    this.code = code;
  }
}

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

/** CRC32 IEEE (reflected 0xEDB88320, init/xorout 0xFFFFFFFF), matches profile_codec.cpp. */
export const zigbeeCrc32 = (data: Uint8Array): number => {
  let crc = 0xffffffff;
  for (let i = 0; i < data.length; i += 1) {
    crc ^= data[i];
    for (let bit = 0; bit < 8; bit += 1) {
      crc = (crc & 1) !== 0 ? ((crc >>> 1) ^ 0xedb88320) >>> 0 : crc >>> 1;
    }
  }
  return (crc ^ 0xffffffff) >>> 0;
};

const errorText = (error: unknown): string => (error instanceof Error ? error.message : String(error));

const parseProfileObject = (input: string | Record<string, unknown>): Record<string, unknown> => {
  let parsed: unknown;
  if (typeof input === 'string') {
    const text = input.trim();
    if (!text) throw new Error('Profile JSON is empty');
    try {
      parsed = JSON.parse(text);
    } catch (error) {
      throw new Error(`Invalid JSON: ${errorText(error)}`);
    }
  } else {
    parsed = input;
  }

  if (parsed === null || typeof parsed !== 'object' || Array.isArray(parsed)) {
    throw new Error('Profile JSON must be an object');
  }

  const profile: Record<string, unknown> = { ...(parsed as Record<string, unknown>) };
  const version = profile.version === undefined || profile.version === null ? ZIGBEE_PROFILE_FORMAT_VERSION : Number(profile.version);
  if (!Number.isInteger(version) || version !== ZIGBEE_PROFILE_FORMAT_VERSION) {
    throw new Error(`Unsupported profile version ${String(profile.version)} (expected ${ZIGBEE_PROFILE_FORMAT_VERSION})`);
  }
  profile.version = version;

  const model = typeof profile.model === 'string' ? profile.model.trim() : '';
  if (!model) throw new Error('Profile model is required');

  return profile;
};

export const compileZigbeeProfile = (input: string | Record<string, unknown>): ICompiledZigbeeProfile => {
  const profile = parseProfileObject(input);
  const encoded = codec.encodeStruct('ZigbeeProfile', profile);
  const structBytes = new Uint8Array(encoded);
  if (structBytes.length !== ZIGBEE_PROFILE_STRUCT_SIZE || ZIGBEE_PROFILE_TOTAL_SIZE !== ZIGBEE_PROFILE_HEADER_SIZE + structBytes.length) {
    throw new Error(`Profile layout mismatch (${structBytes.length} bytes, expected ${ZIGBEE_PROFILE_STRUCT_SIZE})`);
  }

  const bytes = new Uint8Array(ZIGBEE_PROFILE_TOTAL_SIZE);
  bytes.set(new TextEncoder().encode(ZIGBEE_PROFILE_MAGIC), 0);
  bytes[4] = ZIGBEE_PROFILE_FORMAT_VERSION;
  bytes[5] = 0;
  const view = new DataView(bytes.buffer);
  view.setUint16(6, structBytes.length, true);
  view.setUint32(8, zigbeeCrc32(structBytes), true);
  bytes.set(structBytes, ZIGBEE_PROFILE_HEADER_SIZE);

  return { bytes, profile };
};

export interface IZigbeeAutoProfileDevice {
  short: number;
  manufacturer: string;
  model: string;
  profileApplied: boolean;
}

export const zigbeeProfileAutoKey = (
  device: Pick<IZigbeeAutoProfileDevice, 'short' | 'manufacturer' | 'model'>,
): string => `${device.short}|${device.manufacturer}|${device.model}`;

export const zigbeeProfileAutoCandidates = <T extends IZigbeeAutoProfileDevice>(
  devices: readonly T[],
  attempted: ReadonlySet<string>,
  suppressed: ReadonlySet<string>,
): T[] =>
  devices.filter(device => {
    if (device.profileApplied || !device.model.trim()) return false;
    const key = zigbeeProfileAutoKey(device);
    return !attempted.has(key) && !suppressed.has(key);
  });

export const zigbeeProfileCatalogUrl = (manufacturer: string, model: string): string => {
  const manufacturerText = manufacturer.trim();
  const modelText = model.trim();
  if (!modelText) return '';
  const query = manufacturerText
    ? `manufacturer=${encodeURIComponent(manufacturerText)}&model=${encodeURIComponent(modelText)}`
    : `model=${encodeURIComponent(modelText)}`;
  return `${ZIGBEE_PROFILE_CATALOG_URL}?${query}`;
};

export const zigbeeProfileApiUrl = (manufacturer: string, model: string): string => {
  const manufacturerText = manufacturer.trim();
  const modelText = model.trim();
  if (!modelText) return '';
  const query = manufacturerText
    ? `manufacturer=${encodeURIComponent(manufacturerText)}&model=${encodeURIComponent(modelText)}`
    : `model=${encodeURIComponent(modelText)}`;
  return `${ZIGBEE_PROFILE_API_URL}?${query}`;
};

export const fetchZigbeeProfileFromSite = async (
  manufacturer: string,
  model: string,
): Promise<ICompiledZigbeeProfile> => {
  const url = zigbeeProfileApiUrl(manufacturer, model);
  if (!url) throw new ZigbeeProfileSiteError('missing-model', 'Profile model is required');

  let response: Response;
  try {
    response = await fetch(url, {
      headers: { Accept: 'application/json' },
      signal: AbortSignal.timeout(ZIGBEE_PROFILE_SITE_TIMEOUT_MS),
    });
  } catch (error) {
    throw new ZigbeeProfileSiteError('fetch-failed', `Profile request failed: ${errorText(error)}`);
  }
  if (!response.ok) {
    throw new ZigbeeProfileSiteError('fetch-failed', `Profile request failed: HTTP ${response.status}`);
  }

  let payload: unknown;
  try {
    payload = await response.json();
  } catch (error) {
    throw new ZigbeeProfileSiteError('fetch-failed', `Invalid profile response: ${errorText(error)}`);
  }
  if (payload === null || typeof payload !== 'object' || Array.isArray(payload)) {
    throw new ZigbeeProfileSiteError('fetch-failed', 'Invalid profile response');
  }

  const data = payload as IZigbeeSiteProfilesResponse;
  if (data.state !== true) {
    const detail = typeof data.error === 'string' && data.error.trim() ? data.error.trim() : 'site rejected profile request';
    throw new ZigbeeProfileSiteError('fetch-failed', detail);
  }

  const profiles = Array.isArray(data.profiles) ? data.profiles : [];
  const entry = profiles.find(
    item =>
      item !== null &&
      typeof item === 'object' &&
      !Array.isArray(item) &&
      item.profile !== null &&
      typeof item.profile === 'object' &&
      !Array.isArray(item.profile),
  );
  if (!entry || !entry.profile) {
    throw new ZigbeeProfileSiteError('not-found', 'Profile not found on site');
  }

  try {
    return compileZigbeeProfile(entry.profile);
  } catch (error) {
    throw new ZigbeeProfileSiteError('fetch-failed', `Invalid profile from site: ${errorText(error)}`);
  }
};
