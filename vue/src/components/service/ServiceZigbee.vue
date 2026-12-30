<script setup lang="ts">
import { computed, onMounted, onUnmounted, reactive, ref } from 'vue';

import { VButton, VCard, VDialog, VExpandableList, VHelpPopover, VIcon, VSelect, VTextField } from 'vuesp-components/components';

import { ZIGBEE_PROFILE_TOTAL_SIZE } from '@/generated/zigbeeProfile';
import { useConnection } from '@/composables/useConnection';
import { useLocale } from '@/composables/useLocale';
import { API } from '@/utils/const';
import {
  ZigbeeProfileSiteError,
  fetchZigbeeProfileFromSite,
  zigbeeProfileAutoCandidates,
  zigbeeProfileAutoKey,
  zigbeeProfileCatalogUrl,
} from '@/utils/zigbeeProfile';
import { levelToPercent, percentToLevel } from '@/utils/zigbeeLevel';

type TZigbeeMode = 'native' | 'bridge';
type TZigbeeTab = 'devices' | 'diagnostics';
type TZigbeeDiagTab = 'raw' | 'actions' | 'rawcmd';

interface IZigbeeStatus {
  state: boolean;
  mode: TZigbeeMode;
  port: number;
  ready: boolean;
  deviceState: number;
  stateName: string;
  version: string;
  permit: number;
  devices: number;
  tx: number;
  rx: number;
  errors: number;
  lastError: number;
  bridgeClient?: boolean;
  bridgeClientIp?: string;
}

interface IZigbeeEndpoint {
  endpoint: number;
  profile: number;
  deviceId: number;
  in: number[];
  out: number[];
}

interface IZigbeeAttr {
  cluster: number;
  attr: number;
  type: number;
  value: number | string;
  text: string;
  number?: number;
  name?: string;
}

interface IZigbeeDevice {
  short: number;
  ieee: string;
  name: string;
  manufacturer: string;
  model: string;
  profile: string | null;
  profileApplied: boolean;
  online: boolean;
  lastSeen: number;
  endpoints: IZigbeeEndpoint[];
  attrs: IZigbeeAttr[];
}

interface IZigbeeDevicesResponse {
  state: boolean;
  devices: IZigbeeDevice[];
}

interface IZigbeeProfileEntry {
  manufacturer: string;
  model: string;
  size: number;
  version: number;
}

interface IZigbeeProfilesResponse {
  state: boolean;
  profiles: IZigbeeProfileEntry[];
}

interface IZigbeeRawFrame {
  short: number;
  srcEndpoint: number;
  dstEndpoint: number;
  cluster: number;
  frameControl: number;
  manufacturerCode: number;
  manufacturerSpecific: boolean;
  tsn: number;
  command: number;
  payload: string;
  payloadLen: number;
  time: number;
}

interface IZigbeeRawResponse {
  state: boolean;
  frames: IZigbeeRawFrame[];
}

interface IZigbeeActionEvent {
  short: number;
  actionId: number;
  value: number;
  time: number;
  name: string;
}

interface IZigbeeActionsResponse {
  state: boolean;
  actions: IZigbeeActionEvent[];
}

interface IZigbeeApiResponse {
  state: boolean;
  error?: string;
}

interface IRawCmdForm {
  short: string;
  endpoint: string;
  cluster: string;
  command: string;
  manufacturer: string;
  payload: string;
  frame: number;
}

type TZigbeeReadSpecs = Record<number, number[]>;

const PERMIT_PRESETS = [30, 60, 180];
const RAWCMD_MAX_PAYLOAD_BYTES = 32;
const PRIMARY_ATTR_ORDER = [
  'battery',
  'batteryVoltage',
  'temperature',
  'humidity',
  'pressure',
  'illuminance',
  'occupancy',
  'onOff',
  'level',
  'zoneStatus',
  'zoneState',
  'zoneType',
  'metering',
  'power',
  'current',
  'voltage',
  'analog',
];

const READ_SPECS: TZigbeeReadSpecs = {
  0x0000: [0x0004, 0x0005],
  0x0001: [0x0020, 0x0021],
  0x0006: [0x0000],
  0x0008: [0x0000],
  0x000c: [0x0055],
  0x0400: [0x0000],
  0x0402: [0x0000],
  0x0403: [0x0000],
  0x0405: [0x0000],
  0x0406: [0x0000],
  0x0500: [0x0000, 0x0001, 0x0002],
  0x0702: [0x0000],
  0x0b04: [0x050b, 0x0508, 0x0505],
};

const SWITCH_MODEL = 'lumi.sensor_switch';
const ACTION_NAME_KEYS = ['single', 'double', 'triple', 'quadruple', 'hold', 'release', 'many'];

const ATTR_LABELS: Record<string, string> = {
  '0:4': 'manufacturer',
  '0:5': 'model',
  '0:32769': 'powerOutage',
  '1:32': 'batteryVoltage',
  '1:33': 'battery',
  '6:0': 'onOff',
  '8:0': 'level',
  '12:85': 'analog',
  '1024:0': 'illuminance',
  '1026:0': 'temperature',
  '1027:0': 'pressure',
  '1029:0': 'humidity',
  '1030:0': 'occupancy',
  '1280:0': 'zoneState',
  '1280:1': 'zoneType',
  '1280:2': 'zoneStatus',
  '1794:0': 'metering',
  '2820:1291': 'power',
  '2820:1288': 'current',
  '2820:1285': 'voltage',
};

const PROFILE_ERROR_KEYS: Record<string, string> = {
  'invalid profile': 'zigbee.profile.errors.invalidProfile',
  'profile limit': 'zigbee.profile.errors.limit',
  'storage error': 'zigbee.profile.errors.storage',
  'invalid profile size': 'zigbee.profile.errors.invalidSize',
  'profile not found': 'zigbee.profile.errors.notFound',
  busy: 'zigbee.errors.busy',
  'not ready': 'zigbee.notReady',
};

const SITE_ERROR_KEYS: Record<string, string> = {
  'missing-model': 'zigbee.profile.errors.missingModel',
  'not-found': 'zigbee.profile.errors.siteNotFound',
  'fetch-failed': 'zigbee.profile.errors.siteFetchFailed',
};

const RAW_ERROR_KEYS: Record<string, string> = {
  'invalid parameters': 'zigbee.errors.invalidParams',
  'invalid payload': 'zigbee.raw.invalidPayload',
  busy: 'zigbee.errors.busy',
  'not ready': 'zigbee.notReady',
};

const { $t } = useLocale();
useConnection();

const status = ref<IZigbeeStatus | null>(null);
let profilesLoaded = false;
const devices = ref<IZigbeeDevice[]>([]);
const profiles = ref<IZigbeeProfileEntry[]>([]);
const rawFrames = ref<IZigbeeRawFrame[]>([]);
const actions = ref<IZigbeeActionEvent[]>([]);
const pollError = ref('');
const actionError = ref('');
const busyKey = ref('');
const editingShort = ref<number | null>(null);
const editName = ref('');
const confirmRemove = ref<IZigbeeDevice | null>(null);
const confirmRemoveProfile = ref<IZigbeeProfileEntry | null>(null);
const levels = reactive<Record<number, string>>({});
const levelEditing = ref<number | null>(null);
const settingsOpen = ref(false);
const activeTab = ref<TZigbeeTab>('devices');
const diagTab = ref<TZigbeeDiagTab>('raw');
const expandedDevice = ref<number | null>(null);

const profileBusy = ref('');
const profileError = ref('');
const profileNotice = ref('');
const profilesError = ref('');
const profileFileInput = ref<HTMLInputElement | null>(null);
const autoProfileAttempted = new Set<string>();
const autoProfileSuppressed = new Set<string>();

const rawListError = ref('');
const rawListNotice = ref('');
const rawCmdError = ref('');
const rawCmdNotice = ref('');
const rawForm = reactive<IRawCmdForm>({
  short: '',
  endpoint: '1',
  cluster: '',
  command: '',
  manufacturer: '',
  payload: '',
  frame: 0,
});

let polling = false;
let autoFetching = false;
let timer: number | undefined;

const errorText = (error: unknown): string => (error instanceof Error ? error.message : String(error));

const formatMappedError = (error: unknown, keys: Record<string, string>): string => {
  const raw = errorText(error);
  const key = keys[raw];
  return key ? $t(key) : raw;
};

const formatSiteError = (error: unknown): string => {
  if (error instanceof ZigbeeProfileSiteError) {
    const key = SITE_ERROR_KEYS[error.code];
    if (key) return $t(key);
  }
  return formatMappedError(error, PROFILE_ERROR_KEYS);
};

const request = async <T>(url: string, init?: RequestInit): Promise<T> => {
  const response = await fetch(url, { cache: 'no-store', ...init });
  const payload = (await response.json().catch(() => null)) as (T & { error?: string; state?: boolean }) | null;
  if (!response.ok || !payload || payload.state === false) {
    throw new Error(payload?.error || `HTTP ${response.status}`);
  }
  return payload;
};

const post = (path: string, params: Record<string, number | string>): Promise<IZigbeeApiResponse> => {
  const query = new URLSearchParams();
  for (const [key, value] of Object.entries(params)) query.set(key, String(value));
  return request<IZigbeeApiResponse>(`${API}${path}?${query.toString()}`, { method: 'POST' });
};

const loadProfiles = async (): Promise<void> => {
  try {
    const next = await request<IZigbeeProfilesResponse>(`${API}/zigbee/profiles`);
    profiles.value = next.profiles ?? [];
    profilesError.value = '';
  } catch (error) {
    profilesError.value = $t('zigbee.profile.loadFailed', { error: errorText(error) });
  }
};

const load = async (): Promise<void> => {
  if (polling) return;
  polling = true;
  try {
    const nextStatus = await request<IZigbeeStatus>(`${API}/zigbee`);
    status.value = nextStatus;
    if (nextStatus.mode === 'bridge') {
      devices.value = [];
      rawFrames.value = [];
      actions.value = [];
      pollError.value = '';
      return;
    }
    const [nextDevices, nextRaw, nextActions] = await Promise.all([
      request<IZigbeeDevicesResponse>(`${API}/zigbee/devices`),
      request<IZigbeeRawResponse>(`${API}/zigbee/raw`),
      request<IZigbeeActionsResponse>(`${API}/zigbee/actions`),
    ]);
    devices.value = nextDevices.devices ?? [];
    rawFrames.value = nextRaw.frames ?? [];
    actions.value = nextActions.actions ?? [];
    pollError.value = '';
    for (const dev of devices.value) {
      if (levelEditing.value === dev.short) continue;
      const levelAttr = dev.attrs.find(attr => attr.cluster === 0x0008 && attr.attr === 0);
      if (levelAttr && Number.isFinite(Number(levelAttr.value))) {
        levels[dev.short] = String(levelToPercent(Number(levelAttr.value)));
      } else if (levels[dev.short] === undefined) {
        levels[dev.short] = '50';
      }
    }
    if (!profilesLoaded) {
      profilesLoaded = true;
      await loadProfiles();
    }
    if (nextStatus.ready) void maybeAutoFetchProfiles();
  } catch (error) {
    pollError.value = errorText(error);
  } finally {
    polling = false;
  }
};

const stateLabel = computed(() => {
  const name = status.value?.stateName ?? 'init';
  const keys: Record<string, string> = {
    init: 'zigbee.stateNames.init',
    starting: 'zigbee.stateNames.starting',
    ready: 'zigbee.stateNames.ready',
    error: 'zigbee.stateNames.error',
    bridge: 'zigbee.stateNames.bridge',
  };
  return $t(keys[name] ?? 'zigbee.stateNames.init');
});

const headerStateLabel = computed(() => (status.value ? stateLabel.value : $t('zigbee.loading')));

const statusModeLabel = computed(() => $t('zigbee.mode.native'));

const stateDotClass = computed(() => {
  const name = status.value?.stateName;
  if (!name) return 'bg-gray-main';
  if (name === 'ready') return 'bg-green-main';
  if (name === 'error') return 'bg-red-main';
  if (name === 'bridge') return 'bg-cyan-main';
  return 'bg-amber-main';
});

const latestRawFrames = computed(() => [...rawFrames.value].reverse());
const latestActions = computed(() => [...actions.value].reverse());

const isPermitActive = computed(() => (status.value?.permit ?? 0) > 0);
const permitDuration = ref(30);

const permitItems = computed<{ name: string; value: number }[]>(() =>
  PERMIT_PRESETS.map(preset => ({
    name: $t('zigbee.seconds', { seconds: preset }),
    value: preset,
  })),
);

const permitDurationLabel = computed(
  () => permitItems.value.find(item => item.value === permitDuration.value)?.name ?? '',
);

const onPermitDurationChange = (item: { name: string; value: number }): void => {
  permitDuration.value = item.value;
};

const toggleSettings = (): void => {
  settingsOpen.value = !settingsOpen.value;
};

const onDeviceExpand = (value: unknown): void => {
  expandedDevice.value = typeof value === 'number' ? value : null;
};

const isIdentityAttr = (attr: IZigbeeAttr): boolean =>
  attr.cluster === 0x0000 && (attr.attr === 0x0004 || attr.attr === 0x0005);

const attrPriority = (attr: IZigbeeAttr): number => {
  const key = ATTR_LABELS[`${attr.cluster}:${attr.attr}`];
  if (!key) return PRIMARY_ATTR_ORDER.length;
  const index = PRIMARY_ATTR_ORDER.indexOf(key);
  return index === -1 ? PRIMARY_ATTR_ORDER.length : index;
};

const visibleAttrs = (dev: IZigbeeDevice): IZigbeeAttr[] =>
  dev.attrs
    .filter(attr => !isIdentityAttr(attr))
    .slice()
    .sort((left, right) => attrPriority(left) - attrPriority(right));

const actionNameLabel = (action: IZigbeeActionEvent): string => {
  if (action.name && ACTION_NAME_KEYS.includes(action.name)) return $t(`zigbee.actions.names.${action.name}`);
  return action.name || `#${action.actionId}`;
};

const lastActionFor = (short: number): IZigbeeActionEvent | null => {
  let latest: IZigbeeActionEvent | null = null;
  for (const action of actions.value) {
    if (action.short !== short) continue;
    if (!latest || action.time >= latest.time) latest = action;
  }
  return latest;
};

const lastActionLabel = (short: number): string | null => {
  const action = lastActionFor(short);
  return action ? actionNameLabel(action) : null;
};

const hex = (value: number, width: number): string => value.toString(16).toUpperCase().padStart(width, '0');

const formatHexPayload = (value: string): string => (value.match(/.{1,2}/g) ?? []).join(' ').toUpperCase();

const deviceTitle = (dev: IZigbeeDevice): string => dev.name || dev.model || dev.manufacturer || dev.ieee || String(dev.short);

const attrLabel = (attr: IZigbeeAttr): string => {
  if (attr.name) return attr.name;
  const key = ATTR_LABELS[`${attr.cluster}:${attr.attr}`];
  if (key) return $t(`zigbee.attrs.${key}`);
  return `0x${hex(attr.cluster, 4)}:0x${hex(attr.attr, 4)}`;
};

const attrText = (attr: IZigbeeAttr): string => {
  if (attr.cluster === 0x0008 && attr.attr === 0) {
    const raw = Number(attr.value);
    if (Number.isFinite(raw)) return `${levelToPercent(raw)}%`;
  }
  return attr.text;
};

const catalogUrlFor = (dev: IZigbeeDevice): string => zigbeeProfileCatalogUrl(dev.manufacturer, dev.model);

const profileName = (manufacturer: string, model: string): string => {
  const vendor = manufacturer.trim();
  const name = model.trim();
  if (vendor && name) return `${vendor}/${name}`;
  return name || vendor || '—';
};

const profileTitle = (entry: IZigbeeProfileEntry): string => profileName(entry.manufacturer, entry.model);

const profileEntryFor = (dev: IZigbeeDevice): IZigbeeProfileEntry | null => {
  const applied = (dev.profile ?? '').trim();
  if (applied) {
    const byName = profiles.value.find(entry => profileName(entry.manufacturer, entry.model) === applied);
    if (byName) return byName;
  }
  const model = dev.model.trim();
  if (!model) return null;
  const manufacturer = dev.manufacturer.trim();
  return profiles.value.find(entry => {
    if (entry.model.trim() !== model) return false;
    const entryManufacturer = entry.manufacturer.trim();
    return entryManufacturer === '' || entryManufacturer === manufacturer;
  }) ?? null;
};

const endpointForCluster = (dev: IZigbeeDevice, cluster: number): number | null => {
  for (const endpoint of dev.endpoints) {
    if (endpoint.in.includes(cluster)) return endpoint.endpoint;
  }
  for (const endpoint of dev.endpoints) {
    if (endpoint.out.includes(cluster)) return endpoint.endpoint;
  }
  return null;
};

const onOffEndpoint = (dev: IZigbeeDevice): number | null => endpointForCluster(dev, 0x0006);

const levelEndpoint = (dev: IZigbeeDevice): number | null => endpointForCluster(dev, 0x0008);

const permit = async (seconds: number): Promise<void> => {
  if (!Number.isInteger(seconds) || seconds < 0 || seconds > 254) return;
  busyKey.value = 'permit';
  actionError.value = '';
  try {
    await post('/zigbee/permit', { duration: seconds });
    await load();
  } catch (error) {
    actionError.value = errorText(error);
  } finally {
    busyKey.value = '';
  }
};

const togglePermit = (): void => {
  void permit(isPermitActive.value ? 0 : permitDuration.value);
};

const sendOnOff = async (dev: IZigbeeDevice, command: number): Promise<void> => {
  const endpoint = onOffEndpoint(dev);
  if (endpoint === null) return;
  const cmd = command === 1 ? 'on' : command === 0 ? 'off' : 'toggle';
  busyKey.value = `${dev.short}:onoff`;
  actionError.value = '';
  try {
    await post('/zigbee/cmd', { short: dev.short, endpoint, cmd });
    await load();
  } catch (error) {
    actionError.value = errorText(error);
  } finally {
    busyKey.value = '';
  }
};

const sendLevel = async (dev: IZigbeeDevice): Promise<void> => {
  const endpoint = levelEndpoint(dev);
  if (endpoint === null) return;
  const percent = Number.parseInt(levels[dev.short], 10);
  if (!Number.isInteger(percent) || percent < 0 || percent > 100) return;
  const level = percentToLevel(percent);
  busyKey.value = `${dev.short}:level`;
  actionError.value = '';
  try {
    await post('/zigbee/cmd', { short: dev.short, endpoint, cmd: 'level', value: level });
    levels[dev.short] = String(percent);
    await load();
    levels[dev.short] = String(percent);
  } catch (error) {
    actionError.value = errorText(error);
  } finally {
    busyKey.value = '';
  }
};

const readDevice = async (dev: IZigbeeDevice): Promise<void> => {
  busyKey.value = `${dev.short}:read`;
  actionError.value = '';
  try {
    for (const endpoint of dev.endpoints) {
      for (const cluster of endpoint.in) {
        const attrs = READ_SPECS[cluster];
        if (!attrs) continue;
        for (const attr of attrs) {
          await post('/zigbee/read', { short: dev.short, endpoint: endpoint.endpoint, cluster, attr });
        }
      }
    }
    await load();
  } catch (error) {
    actionError.value = errorText(error);
  } finally {
    busyKey.value = '';
  }
};

const startEdit = (dev: IZigbeeDevice): void => {
  editingShort.value = dev.short;
  editName.value = dev.name;
};

const cancelEdit = (): void => {
  editingShort.value = null;
  editName.value = '';
};

const saveName = async (dev: IZigbeeDevice): Promise<void> => {
  busyKey.value = `${dev.short}:name`;
  actionError.value = '';
  try {
    await post('/zigbee/name', { short: dev.short, name: editName.value });
    cancelEdit();
    await load();
  } catch (error) {
    actionError.value = errorText(error);
  } finally {
    busyKey.value = '';
  }
};

const removeDevice = async (dev: IZigbeeDevice): Promise<void> => {
  busyKey.value = `${dev.short}:remove`;
  actionError.value = '';
  try {
    await post('/zigbee/remove', { short: dev.short });
    await load();
  } catch (error) {
    actionError.value = errorText(error);
  } finally {
    busyKey.value = '';
  }
};

const askRemove = (dev: IZigbeeDevice): void => {
  confirmRemove.value = dev;
};

const confirmRemoveDevice = async (): Promise<void> => {
  const target = confirmRemove.value;
  confirmRemove.value = null;
  if (target) await removeDevice(target);
};

const toArrayBuffer = (bytes: Uint8Array): ArrayBuffer => {
  const copy = new Uint8Array(bytes.length);
  copy.set(bytes);
  return copy.buffer;
};

const submitProfileBytes = async (bytes: Uint8Array, name: string): Promise<void> => {
  await request<IZigbeeApiResponse>(`${API}/zigbee/profile`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/octet-stream' },
    body: toArrayBuffer(bytes),
  });
  await loadProfiles();
  await load();
  profileNotice.value = $t('zigbee.profile.uploaded', { name, bytes: bytes.length });
};

const openProfileFileInput = (): void => {
  profileFileInput.value?.click();
};

const onProfileFileChange = async (event: Event): Promise<void> => {
  const input = event.target as HTMLInputElement;
  const file = input.files?.[0] ?? null;
  input.value = '';
  if (!file || profileBusy.value !== '') return;
  profileBusy.value = 'file';
  profileError.value = '';
  profileNotice.value = '';
  try {
    if (!file.name.toLowerCase().endsWith('.vpb')) {
      throw new Error($t('zigbee.profile.errors.unsupportedFile'));
    }
    const bytes = new Uint8Array(await file.arrayBuffer());
    if (bytes.length !== ZIGBEE_PROFILE_TOTAL_SIZE) {
      throw new Error($t('zigbee.profile.errors.invalidSize'));
    }
    await submitProfileBytes(bytes, file.name);
  } catch (error) {
    profileNotice.value = '';
    profileError.value = formatMappedError(error, PROFILE_ERROR_KEYS);
  } finally {
    profileBusy.value = '';
  }
};

const submittedProfileName = (profile: Record<string, unknown>, dev: IZigbeeDevice): string => {
  const manufacturer = typeof profile.manufacturer === 'string' ? profile.manufacturer : dev.manufacturer;
  const model = typeof profile.model === 'string' ? profile.model : dev.model;
  return profileName(manufacturer, model);
};

const fetchProfileFromSite = async (dev: IZigbeeDevice): Promise<void> => {
  if (profileBusy.value !== '') return;
  const model = dev.model.trim();
  profileError.value = '';
  profileNotice.value = '';
  if (!model) {
    profileError.value = $t('zigbee.profile.errors.missingModel');
    return;
  }
  autoProfileSuppressed.delete(zigbeeProfileAutoKey(dev));
  profileBusy.value = `site:${dev.short}`;
  try {
    const compiled = await fetchZigbeeProfileFromSite(dev.manufacturer, model);
    await submitProfileBytes(compiled.bytes, submittedProfileName(compiled.profile, dev));
  } catch (error) {
    profileNotice.value = '';
    profileError.value = formatSiteError(error);
  } finally {
    profileBusy.value = '';
  }
};

const maybeAutoFetchProfiles = async (): Promise<void> => {
  if (autoFetching || profileBusy.value !== '') return;
  if (typeof navigator !== 'undefined' && navigator.onLine === false) return;
  const candidates = zigbeeProfileAutoCandidates(
    devices.value,
    autoProfileAttempted,
    autoProfileSuppressed,
  );
  if (candidates.length === 0) return;
  autoFetching = true;
  try {
    for (const candidate of candidates) {
      if (profileBusy.value !== '' || (typeof navigator !== 'undefined' && navigator.onLine === false)) break;
      const key = zigbeeProfileAutoKey(candidate);
      if (autoProfileAttempted.has(key) || autoProfileSuppressed.has(key)) continue;
      const dev = devices.value.find(item => zigbeeProfileAutoKey(item) === key);
      if (!dev || dev.profileApplied || !dev.model.trim()) {
        autoProfileAttempted.add(key);
        continue;
      }
      autoProfileAttempted.add(key);
      profileBusy.value = `auto:${dev.short}`;
      try {
        const compiled = await fetchZigbeeProfileFromSite(dev.manufacturer, dev.model.trim());
        await submitProfileBytes(compiled.bytes, submittedProfileName(compiled.profile, dev));
      } catch {
        // Auto fetch is best-effort: leave the "profile required" badge and manual actions available.
      } finally {
        if (profileBusy.value === `auto:${dev.short}`) profileBusy.value = '';
      }
    }
  } finally {
    autoFetching = false;
  }
};

const askRemoveProfile = (entry: IZigbeeProfileEntry): void => {
  confirmRemoveProfile.value = entry;
};

const askRemoveProfileForDevice = (dev: IZigbeeDevice): void => {
  const entry = profileEntryFor(dev);
  if (entry) askRemoveProfile(entry);
};

const profileEntryMatches = (left: IZigbeeProfileEntry, right: IZigbeeProfileEntry): boolean =>
  left.manufacturer === right.manufacturer && left.model === right.model;

const removeProfile = async (entry: IZigbeeProfileEntry): Promise<void> => {
  if (profileBusy.value !== '') return;
  for (const dev of devices.value) {
    const current = profileEntryFor(dev);
    if (current && profileEntryMatches(current, entry)) {
      autoProfileSuppressed.add(zigbeeProfileAutoKey(dev));
    }
  }
  profileBusy.value = `remove:${entry.model}`;
  profileError.value = '';
  profileNotice.value = '';
  try {
    await post('/zigbee/profile/remove', { manufacturer: entry.manufacturer, model: entry.model });
    profileNotice.value = $t('zigbee.profile.removed');
    await loadProfiles();
    await load();
  } catch (error) {
    profileError.value = formatMappedError(error, PROFILE_ERROR_KEYS);
  } finally {
    profileBusy.value = '';
  }
};

const confirmRemoveProfileAction = async (): Promise<void> => {
  const target = confirmRemoveProfile.value;
  confirmRemoveProfile.value = null;
  if (target) await removeProfile(target);
};

const parseUintInput = (value: string, max: number): number | null => {
  const text = value.trim();
  if (!text) return null;
  const prefixed = text.startsWith('0x') || text.startsWith('0X');
  const digits = prefixed ? text.slice(2) : text;
  if (!digits) return null;
  if (prefixed ? !/^[0-9a-fA-F]+$/.test(digits) : !/^[0-9]+$/.test(digits)) return null;
  const parsed = Number.parseInt(digits, prefixed ? 16 : 10);
  if (!Number.isFinite(parsed) || parsed < 0 || parsed > max) return null;
  return parsed;
};

const normalizeHexPayload = (value: string): string | null => {
  const compact = value.replace(/\s+/g, '');
  if (!compact) return '';
  if (!/^[0-9a-fA-F]+$/.test(compact) || compact.length % 2 !== 0) return null;
  if (compact.length / 2 > RAWCMD_MAX_PAYLOAD_BYTES) return null;
  return compact;
};

const clearRaw = async (): Promise<void> => {
  if (busyKey.value !== '') return;
  busyKey.value = 'raw:clear';
  rawListError.value = '';
  rawListNotice.value = '';
  try {
    await request<IZigbeeApiResponse>(`${API}/zigbee/raw/clear`, { method: 'POST' });
    rawFrames.value = [];
    rawListNotice.value = $t('zigbee.raw.cleared');
  } catch (error) {
    rawListError.value = formatMappedError(error, RAW_ERROR_KEYS);
  } finally {
    busyKey.value = '';
  }
};

const sendRawCommand = async (): Promise<void> => {
  if (busyKey.value !== '') return;
  rawCmdError.value = '';
  rawCmdNotice.value = '';
  const short = parseUintInput(rawForm.short, 0xffff);
  const endpoint = rawForm.endpoint.trim() === '' ? 1 : parseUintInput(rawForm.endpoint, 255);
  const cluster = parseUintInput(rawForm.cluster, 0xffff);
  const command = parseUintInput(rawForm.command, 255);
  const manufacturer = rawForm.manufacturer.trim() === '' ? 0 : parseUintInput(rawForm.manufacturer, 0xffff);
  const payload = normalizeHexPayload(rawForm.payload);
  if (
    short === null ||
    endpoint === null ||
    endpoint === 0 ||
    cluster === null ||
    command === null ||
    manufacturer === null ||
    payload === null
  ) {
    rawCmdError.value = payload === null ? $t('zigbee.raw.invalidPayload') : $t('zigbee.errors.invalidParams');
    return;
  }
  busyKey.value = 'raw:send';
  try {
    await post('/zigbee/rawcmd', {
      short,
      endpoint,
      cluster,
      command,
      manufacturer,
      frame: rawForm.frame,
      payload,
    });
    rawCmdNotice.value = $t('zigbee.raw.sent');
    await load();
  } catch (error) {
    rawCmdError.value = formatMappedError(error, RAW_ERROR_KEYS);
  } finally {
    busyKey.value = '';
  }
};

onMounted(() => {
  void load();
  timer = window.setInterval(() => {
    void load();
  }, 1500);
});

onUnmounted(() => {
  if (timer !== undefined) window.clearInterval(timer);
});
</script>

<template>
  <div class="pb-10">
    <VCard variant="glass" padding="none">
      <header class="flex flex-wrap items-center gap-3 border-b border-gray-light-10/70 px-4 py-3 dark:border-white/10">
        <div class="flex min-w-0 items-center gap-2">
          <span class="size-2.5 rounded-full" :class="stateDotClass" />
          <span class="text-sm font-medium">{{ headerStateLabel }}</span>
        </div>
        <span class="hidden h-4 w-px bg-gray-light-10/70 dark:bg-white/10 sm:block" />
        <div class="flex min-w-0 flex-wrap items-center gap-x-2 gap-y-1 font-mono text-xs text-gray-dark-25 dark:text-gray-main">
          <span v-if="status?.version">v{{ status.version }}</span>
          <span v-if="status">{{ statusModeLabel }}</span>
        </div>
        <div class="ml-auto flex flex-wrap items-center gap-2">
          <template v-if="status">
            <span
              class="flex items-center gap-1.5 text-xs"
              :class="isPermitActive ? 'text-amber-main' : 'text-gray-dark-25 dark:text-gray-main'"
            >
              <span class="size-2 rounded-full" :class="isPermitActive ? 'bg-amber-main' : 'bg-gray-main'" />
              {{ isPermitActive ? $t('zigbee.permitRemaining', { seconds: status.permit }) : $t('zigbee.permitStatusOff') }}
            </span>
            <VButton
              type="button"
              size="sm"
              variant="soft"
              :color="isPermitActive ? 'amber' : 'cyan'"
              :disabled="!status.ready || busyKey === 'permit'"
              :loading="busyKey === 'permit'"
              :title="isPermitActive ? $t('zigbee.permitStop') : $t('zigbee.permitApply')"
              :aria-label="isPermitActive ? $t('zigbee.permitStop') : $t('zigbee.permitApply')"
              @click="togglePermit"
            >
              {{ isPermitActive ? $t('zigbee.permitStop') : $t('zigbee.permitApply') }}
            </VButton>
          </template>
          <VButton
            type="icon"
            size="sm"
            variant="ghost"
            color="gray"
            :title="$t('zigbee.settings')"
            :aria-label="$t('zigbee.settings')"
            :aria-expanded="settingsOpen"
            aria-controls="zigbee-settings"
            @click="toggleSettings"
          >
            <VIcon name="settings" :size="17" />
          </VButton>
        </div>
      </header>

      <div v-if="settingsOpen" id="zigbee-settings" class="border-b border-gray-light-10/70 dark:border-white/10">
        <div class="grid grid-cols-1 gap-4 px-4 py-3 sm:grid-cols-2">
          <section class="min-w-0 space-y-3">
            <h2 class="flex items-center gap-2 text-sm font-semibold text-gray-dark-30 dark:text-white">
              <span>{{ $t('zigbee.permit') }}</span>
              <VHelpPopover>{{ $t('zigbee.permitHint') }}</VHelpPopover>
            </h2>
            <div class="w-full sm:w-48">
              <VSelect
                size="sm"
                hide-message
                :model-value="permitDurationLabel"
                :items="permitItems"
                :label="$t('zigbee.permitCustom')"
                @change="onPermitDurationChange"
              />
            </div>
          </section>
        </div>
      </div>

      <div
        v-if="pollError || actionError || status?.lastError"
        class="space-y-1 border-b border-gray-light-10/70 px-4 py-2 dark:border-white/10"
      >
        <p v-if="pollError" class="text-xs text-red-main" role="alert">{{ pollError }}</p>
        <p v-if="actionError" class="text-xs text-red-main" role="alert">{{ actionError }}</p>
        <p v-if="status?.lastError" class="text-xs text-red-main">{{ $t('zigbee.errorCode', { code: status.lastError }) }}</p>
      </div>

        <nav
          class="flex flex-wrap items-center gap-2 border-b border-gray-light-10/70 bg-gray-dark-40/5 px-4 py-2 dark:border-white/10 dark:bg-black/20"
          :aria-label="$t('zigbee.tabsLabel')"
        >
          <div class="flex max-w-full flex-wrap items-center gap-1 rounded-md p-1 ring-1 ring-inset ring-gray-light-10/70 dark:ring-white/10">
            <VButton
              type="button"
              size="sm"
              :variant="activeTab === 'devices' ? 'soft' : 'ghost'"
              :color="activeTab === 'devices' ? 'blue' : 'gray'"
              @click="activeTab = 'devices'"
            >
              {{ $t('zigbee.tabs.devices') }}
            </VButton>
            <VButton
              type="button"
              size="sm"
              :variant="activeTab === 'diagnostics' ? 'soft' : 'ghost'"
              :color="activeTab === 'diagnostics' ? 'blue' : 'gray'"
              @click="activeTab = 'diagnostics'"
            >
              {{ $t('zigbee.tabs.diagnostics') }}
            </VButton>
          </div>
        </nav>

        <section v-if="activeTab === 'devices'" class="p-4" :aria-label="$t('zigbee.tabs.devices')">
          <h2 class="sr-only">{{ $t('zigbee.tabs.devices') }}</h2>
          <input
            ref="profileFileInput"
            type="file"
            accept=".vpb"
            class="hidden"
            @change="onProfileFileChange"
          />
          <div v-if="profilesError || profileError || profileNotice" class="mb-3 space-y-1">
            <p v-if="profilesError" class="text-xs text-red-main" role="alert">{{ profilesError }}</p>
            <p v-if="profileError" class="text-xs text-red-main" role="alert">{{ profileError }}</p>
            <p v-if="profileNotice" class="text-xs text-green-main" role="status">{{ profileNotice }}</p>
          </div>
          <p v-if="!status && !pollError" class="py-8 text-center text-sm text-gray-dark-25 dark:text-gray-main">
            {{ $t('zigbee.loading') }}
          </p>
          <VCard v-else-if="status && !status.ready" variant="outline" tone="warning" padding="none">
            <div class="space-y-2 p-4">
              <h3 class="text-base font-semibold">{{ $t('zigbee.notReady') }}</h3>
              <p class="text-sm text-gray-dark-25 dark:text-gray-main">{{ $t('zigbee.notReadyHint') }}</p>
            </div>
          </VCard>
          <div
            v-else-if="status && devices.length === 0"
            class="flex flex-col items-center justify-center gap-4 px-4 py-6 text-center"
          >
            <span class="grid size-12 place-items-center rounded-full bg-gray-dark-40/5 text-gray-main dark:bg-white/5">
              <VIcon name="layout-grid" :size="24" />
            </span>
            <div class="max-w-md space-y-1">
              <h3 class="text-base font-semibold">{{ $t('zigbee.noDevices') }}</h3>
              <p class="text-sm text-gray-dark-25 dark:text-gray-main">{{ $t('zigbee.noDevicesHint') }}</p>
            </div>
            <VButton
              type="button"
              size="sm"
              variant="soft"
              :color="isPermitActive ? 'amber' : 'cyan'"
              :disabled="!status.ready || busyKey === 'permit'"
              :loading="busyKey === 'permit'"
              :title="isPermitActive ? $t('zigbee.permitStop') : $t('zigbee.permitApply')"
              :aria-label="isPermitActive ? $t('zigbee.permitStop') : $t('zigbee.permitApply')"
              @click="togglePermit"
            >
              {{ isPermitActive ? $t('zigbee.permitStop') : $t('zigbee.permitApply') }}
            </VButton>
          </div>
          <VExpandableList
            v-else-if="status"
            :model-value="expandedDevice"
            :items="devices"
            @update:model-value="onDeviceExpand"
            :item-key="(dev) => dev.short"
            item-class="border-b border-gray-light-10/60 last:border-b-0 dark:border-white/5"
            details-class="border-t border-gray-light-10/60 bg-gray-light-30/40 px-4 py-3 dark:border-white/5 dark:bg-white/5"
          >
            <template #row="{ item: dev, expanded, toggle, panelId }">
              <div class="relative" :class="{ 'bg-cyan-main/5': expanded }">
                <span
                  class="absolute inset-y-2 left-0 w-1 rounded-r-full"
                  :class="dev.online ? 'bg-green-main' : 'bg-gray-main'"
                />
                <div
                  class="flex cursor-pointer items-center gap-3 px-4 py-3 hover:bg-gray-light-30/60 dark:hover:bg-white/5"
                  @click="toggle"
                >
                  <div class="min-w-0 flex-1 space-y-1">
                    <div class="flex min-w-0 flex-wrap items-center gap-x-2 gap-y-1">
                      <span class="min-w-0 max-w-full truncate text-sm font-medium text-gray-dark-30 dark:text-white">
                        {{ deviceTitle(dev) }}
                        <span class="font-mono text-xs font-normal text-gray-dark-25 dark:text-gray-main">
                          · {{ dev.short }}
                        </span>
                      </span>
                      <span
                        class="flex shrink-0 items-center gap-1.5 text-xs"
                        :class="dev.online ? 'text-green-main' : 'text-gray-dark-25 dark:text-gray-main'"
                      >
                        <span class="size-2 rounded-full" :class="dev.online ? 'bg-green-main' : 'bg-gray-main'" />
                        {{ dev.online ? $t('zigbee.online') : $t('zigbee.offline') }}
                      </span>
                      <span
                        v-if="dev.model === SWITCH_MODEL"
                        class="shrink-0 text-xs text-gray-dark-25 dark:text-gray-main"
                      >
                        {{ $t('zigbee.actions.last') }}: {{ lastActionLabel(dev.short) || $t('zigbee.actions.noAction') }}
                      </span>
                    </div>
                    <div
                      class="flex min-w-0 flex-wrap items-center gap-x-2 gap-y-0.5 text-xs text-gray-dark-25 dark:text-gray-main"
                    >
                      <span v-if="dev.model" class="min-w-0 max-w-full truncate font-mono">{{ dev.model }}</span>
                      <span v-if="dev.manufacturer" class="min-w-0 max-w-full truncate font-mono">
                        {{ dev.manufacturer }}
                      </span>
                      <span>
                        {{ $t('zigbee.lastSeen') }}: {{ $t('zigbee.secondsAgo', { seconds: dev.lastSeen }) }}
                      </span>
                      <span
                        v-if="dev.profileApplied"
                        class="inline-flex min-w-0 shrink-0 items-center gap-1 text-green-main"
                        :title="dev.profile || $t('zigbee.profile.applied')"
                      >
                        <VIcon name="check" :size="12" class="shrink-0" />
                        <span class="max-w-full truncate">{{ dev.profile || $t('zigbee.profile.applied') }}</span>
                      </span>
                      <span
                        v-else
                        class="inline-flex shrink-0 items-center gap-1 rounded-md bg-amber-main/10 px-2 py-1 font-medium text-amber-main"
                        :title="$t('zigbee.profile.missingHint')"
                      >
                        <VIcon name="noti" :size="12" class="shrink-0" />
                        {{ $t('zigbee.profile.missing') }}
                      </span>
                    </div>
                  </div>
                  <div class="flex shrink-0 items-center gap-1">
                    <VButton
                      type="icon"
                      size="sm"
                      color="gray"
                      variant="ghost"
                      :aria-expanded="expanded"
                      :aria-controls="panelId"
                      :aria-label="expanded ? $t('zigbee.collapse') : $t('zigbee.details')"
                      :title="expanded ? $t('zigbee.collapse') : $t('zigbee.details')"
                      @click.stop="toggle"
                    >
                      <VIcon
                        name="chevron-down"
                        class="size-5 transition-transform"
                        :class="{ 'rotate-180': expanded }"
                      />
                    </VButton>
                  </div>
                </div>
              </div>
            </template>

            <template #details="{ item: dev }">
              <div class="space-y-3">
                <div class="flex flex-wrap items-start justify-between gap-2">
                  <div class="flex min-w-0 flex-wrap items-center gap-x-2 gap-y-1 text-xs">
                    <template v-if="dev.profileApplied">
                      <span class="flex min-w-0 items-center gap-2 text-green-main">
                        <span class="size-2 shrink-0 rounded-full bg-green-main" />
                        <span class="break-words">{{ dev.profile || '—' }}</span>
                      </span>
                      <span
                        v-if="profileEntryFor(dev)"
                        class="break-words text-gray-dark-25 dark:text-gray-main"
                      >
                        v{{ profileEntryFor(dev)?.version }} · {{ profileEntryFor(dev)?.size }}
                        {{ $t('zigbee.profile.bytes') }}
                      </span>
                      <VButton
                        v-if="profileEntryFor(dev)"
                        type="icon"
                        size="sm"
                        variant="ghost"
                        color="red"
                        :disabled="profileBusy !== ''"
                        :title="$t('zigbee.profile.remove')"
                        :aria-label="$t('zigbee.profile.remove')"
                        @click="askRemoveProfileForDevice(dev)"
                      >
                        <VIcon name="trash" :size="16" />
                      </VButton>
                    </template>
                    <template v-else>
                      <span class="flex items-center gap-1.5 text-amber-main" :title="$t('zigbee.profile.missingHint')">
                        <VIcon name="noti" :size="14" class="shrink-0" />
                        {{ $t('zigbee.profile.missing') }}
                      </span>
                      <VButton
                        type="button"
                        size="xs"
                        variant="soft"
                        color="cyan"
                        :disabled="profileBusy !== '' || !dev.model.trim()"
                        :loading="profileBusy === `site:${dev.short}`"
                        :title="dev.model.trim() ? $t('zigbee.profile.fetch') : $t('zigbee.profile.errors.missingModel')"
                        :aria-label="$t('zigbee.profile.fetch')"
                        @click="fetchProfileFromSite(dev)"
                      >
                        <VIcon name="download" :size="12" />
                        {{ $t('zigbee.profile.fetch') }}
                      </VButton>
                      <VButton
                        v-if="catalogUrlFor(dev)"
                        :href="catalogUrlFor(dev)"
                        target="_blank"
                        rel="noopener"
                        size="xs"
                        variant="soft"
                        color="cyan"
                        :title="$t('zigbee.profile.find')"
                        :aria-label="$t('zigbee.profile.find')"
                      >
                        <VIcon name="external" :size="12" />
                        {{ $t('zigbee.profile.find') }}
                      </VButton>
                      <VButton
                        type="button"
                        size="xs"
                        variant="soft"
                        color="cyan"
                        :disabled="profileBusy !== ''"
                        :loading="profileBusy === 'file'"
                        :title="$t('zigbee.profile.add')"
                        :aria-label="$t('zigbee.profile.add')"
                        @click="openProfileFileInput"
                      >
                        <VIcon name="upload" :size="12" />
                        {{ $t('zigbee.profile.add') }}
                      </VButton>
                    </template>
                  </div>
                  <div class="flex shrink-0 items-center gap-1">
                    <VButton
                      type="icon"
                      size="sm"
                      variant="ghost"
                      color="gray"
                      :disabled="busyKey !== ''"
                      :title="$t('zigbee.rename')"
                      :aria-label="$t('zigbee.rename')"
                      @click="startEdit(dev)"
                    >
                      <VIcon name="edit" :size="16" />
                    </VButton>
                    <VButton
                      type="icon"
                      size="sm"
                      variant="ghost"
                      color="gray"
                      :disabled="busyKey !== ''"
                      :loading="busyKey === `${dev.short}:read`"
                      :title="$t('zigbee.read')"
                      :aria-label="$t('zigbee.read')"
                      @click="readDevice(dev)"
                    >
                      <VIcon name="refresh" :size="16" />
                    </VButton>
                    <VButton
                      type="icon"
                      size="sm"
                      variant="ghost"
                      color="red"
                      :disabled="busyKey !== ''"
                      :title="$t('zigbee.remove')"
                      :aria-label="$t('zigbee.remove')"
                      @click="askRemove(dev)"
                    >
                      <VIcon name="trash" :size="16" />
                    </VButton>
                  </div>
                </div>

                <dl
                  class="grid grid-cols-1 gap-x-4 gap-y-1 text-xs text-gray-dark-25 dark:text-gray-main sm:grid-cols-2"
                >
                  <div class="flex min-w-0 flex-wrap items-center gap-x-2">
                    <dt class="shrink-0">{{ $t('zigbee.short') }}:</dt>
                    <dd class="font-mono text-gray-dark-30 dark:text-white">{{ dev.short }}</dd>
                  </div>
                  <div class="flex min-w-0 flex-wrap items-center gap-x-2">
                    <dt class="shrink-0">{{ $t('zigbee.ieee') }}:</dt>
                    <dd class="break-all font-mono text-gray-dark-30 dark:text-white">{{ dev.ieee }}</dd>
                  </div>
                  <div v-if="dev.manufacturer" class="flex min-w-0 flex-wrap items-center gap-x-2">
                    <dt class="shrink-0">{{ $t('zigbee.manufacturer') }}:</dt>
                    <dd class="break-words">{{ dev.manufacturer }}</dd>
                  </div>
                  <div v-if="dev.model" class="flex min-w-0 flex-wrap items-center gap-x-2">
                    <dt class="shrink-0">{{ $t('zigbee.model') }}:</dt>
                    <dd class="break-words">{{ dev.model }}</dd>
                  </div>
                </dl>

                <div v-if="editingShort === dev.short" class="flex flex-col gap-2 sm:flex-row sm:items-end">
                  <div class="min-w-0 flex-1">
                    <VTextField
                      v-model="editName"
                      size="sm"
                      hide-message
                      :label="$t('zigbee.renamePlaceholder')"
                      @enter="saveName(dev)"
                    />
                  </div>
                  <div class="flex shrink-0 items-center gap-1">
                    <VButton
                      type="icon"
                      size="sm"
                      variant="soft"
                      color="green"
                      :disabled="busyKey !== ''"
                      :title="$t('zigbee.save')"
                      :aria-label="$t('zigbee.save')"
                      @click="saveName(dev)"
                    >
                      <VIcon name="check" :size="16" />
                    </VButton>
                    <VButton
                      type="icon"
                      size="sm"
                      variant="soft"
                      color="gray"
                      :title="$t('zigbee.cancel')"
                      :aria-label="$t('zigbee.cancel')"
                      @click="cancelEdit"
                    >
                      <VIcon name="close" :size="16" />
                    </VButton>
                  </div>
                </div>

                <div
                  v-if="onOffEndpoint(dev) !== null || levelEndpoint(dev) !== null"
                  class="flex flex-wrap items-end gap-2"
                >
                  <template v-if="onOffEndpoint(dev) !== null">
                    <VButton
                      type="button"
                      size="sm"
                      variant="soft"
                      color="cyan"
                      :disabled="busyKey !== ''"
                      @click="sendOnOff(dev, 1)"
                    >
                      {{ $t('zigbee.on') }}
                    </VButton>
                    <VButton
                      type="button"
                      size="sm"
                      variant="soft"
                      color="gray"
                      :disabled="busyKey !== ''"
                      @click="sendOnOff(dev, 0)"
                    >
                      {{ $t('zigbee.off') }}
                    </VButton>
                    <VButton
                      type="button"
                      size="sm"
                      variant="soft"
                      color="blue"
                      :disabled="busyKey !== ''"
                      @click="sendOnOff(dev, 2)"
                    >
                      {{ $t('zigbee.toggle') }}
                    </VButton>
                  </template>
                  <template v-if="levelEndpoint(dev) !== null">
                    <div
                      class="w-28 shrink-0"
                      @focusin="levelEditing = dev.short"
                      @focusout="levelEditing = null"
                    >
                      <VTextField
                        v-model="levels[dev.short]"
                        type="number"
                        size="sm"
                        hide-message
                        v-bind="{ min: 0, max: 100 }"
                        :label="$t('zigbee.level')"
                        :disabled="busyKey !== ''"
                      />
                    </div>
                    <VButton
                      type="button"
                      size="sm"
                      variant="soft"
                      color="blue"
                      :disabled="busyKey !== ''"
                      @click="sendLevel(dev)"
                    >
                      {{ $t('zigbee.setLevel') }}
                    </VButton>
                  </template>
                </div>

                <div v-if="dev.model === SWITCH_MODEL" class="grid grid-cols-2 gap-2 sm:grid-cols-3">
                  <VCard variant="outline" padding="none">
                    <div class="space-y-1 p-2">
                      <div class="break-words text-xs text-gray-dark-25 dark:text-gray-main">
                        {{ $t('zigbee.actions.last') }}
                      </div>
                      <div class="break-words text-sm font-medium">
                        {{ lastActionLabel(dev.short) || $t('zigbee.actions.noAction') }}
                      </div>
                    </div>
                  </VCard>
                </div>
                <p
                  v-if="visibleAttrs(dev).length === 0 && dev.model !== SWITCH_MODEL"
                  class="text-xs text-gray-dark-25 dark:text-gray-main"
                >
                  {{ $t('zigbee.noAttributes') }}
                </p>

                <div v-if="dev.endpoints.length || visibleAttrs(dev).length" class="space-y-3">
                  <div v-if="dev.endpoints.length" class="space-y-2">
                    <h4 class="text-xs font-medium text-gray-dark-25 dark:text-gray-main">
                      {{ $t('zigbee.endpoints') }}
                    </h4>
                    <div class="flex flex-wrap gap-2">
                      <span
                        v-for="endpoint in dev.endpoints"
                        :key="endpoint.endpoint"
                        class="break-all rounded-lg bg-gray-dark-40/5 px-2 py-1 font-mono text-xs dark:bg-white/5"
                      >
                        {{ $t('zigbee.endpoint', { endpoint: endpoint.endpoint }) }}:
                        {{ endpoint.in.map(cluster => `0x${hex(cluster, 4)}`).join(' ') }}
                      </span>
                    </div>
                  </div>
                  <div v-if="visibleAttrs(dev).length" class="space-y-2">
                    <h4 class="text-xs font-medium text-gray-dark-25 dark:text-gray-main">
                      {{ $t('zigbee.attributes') }}
                    </h4>
                    <div class="grid grid-cols-2 gap-2 sm:grid-cols-3">
                      <VCard
                        v-for="attr in visibleAttrs(dev)"
                        :key="`${attr.cluster}:${attr.attr}`"
                        variant="outline"
                        padding="none"
                      >
                        <div class="space-y-1 p-2">
                          <div class="break-words text-xs text-gray-dark-25 dark:text-gray-main">
                            {{ attrLabel(attr) }}
                          </div>
                          <div class="break-words text-sm font-medium">{{ attrText(attr) }}</div>
                        </div>
                      </VCard>
                    </div>
                  </div>
                </div>
              </div>
            </template>
          </VExpandableList>
        </section>

        <section v-if="activeTab === 'diagnostics'" class="space-y-4 p-4" :aria-label="$t('zigbee.tabs.diagnostics')">
          <h2 class="sr-only">{{ $t('zigbee.tabs.diagnostics') }}</h2>
          <p v-if="!status && !pollError" class="py-8 text-center text-sm text-gray-dark-25 dark:text-gray-main">
            {{ $t('zigbee.loading') }}
          </p>
          <VCard v-else-if="status && !status.ready" variant="outline" tone="warning" padding="none">
            <div class="space-y-2 p-4">
              <h3 class="text-base font-semibold">{{ $t('zigbee.notReady') }}</h3>
              <p class="text-sm text-gray-dark-25 dark:text-gray-main">{{ $t('zigbee.notReadyHint') }}</p>
            </div>
          </VCard>
          <template v-else-if="status">
            <nav class="flex flex-wrap items-center gap-2" :aria-label="$t('zigbee.tabs.diagnostics')">
              <div class="flex max-w-full flex-wrap items-center gap-1 rounded-md p-1 ring-1 ring-inset ring-gray-light-10/70 dark:ring-white/10">
                <VButton
                  type="button"
                  size="sm"
                  :variant="diagTab === 'raw' ? 'soft' : 'ghost'"
                  :color="diagTab === 'raw' ? 'blue' : 'gray'"
                  @click="diagTab = 'raw'"
                >
                  {{ $t('zigbee.diag.raw') }}
                </VButton>
                <VButton
                  type="button"
                  size="sm"
                  :variant="diagTab === 'actions' ? 'soft' : 'ghost'"
                  :color="diagTab === 'actions' ? 'blue' : 'gray'"
                  @click="diagTab = 'actions'"
                >
                  {{ $t('zigbee.diag.actions') }}
                </VButton>
                <VButton
                  type="button"
                  size="sm"
                  :variant="diagTab === 'rawcmd' ? 'soft' : 'ghost'"
                  :color="diagTab === 'rawcmd' ? 'blue' : 'gray'"
                  @click="diagTab = 'rawcmd'"
                >
                  {{ $t('zigbee.diag.rawCommand') }}
                </VButton>
              </div>
            </nav>

            <div v-if="diagTab === 'raw'" class="space-y-4">
              <div class="flex flex-wrap items-center justify-between gap-2">
                <h3 class="text-base font-semibold text-gray-dark-30 dark:text-white">
                  {{ $t('zigbee.raw.title') }}
                  <span class="text-sm font-normal text-gray-dark-25 dark:text-gray-main">
                    {{ latestRawFrames.length }}
                  </span>
                </h3>
                <VButton
                  type="button"
                  size="sm"
                  variant="soft"
                  color="gray"
                  :disabled="busyKey !== ''"
                  :loading="busyKey === 'raw:clear'"
                  @click="clearRaw"
                >
                  <VIcon name="eraser" :size="14" />
                  {{ $t('zigbee.raw.clear') }}
                </VButton>
              </div>
              <p v-if="rawListError" class="text-xs text-red-main" role="alert">{{ rawListError }}</p>
              <p v-if="rawListNotice" class="text-xs text-green-main" role="status">{{ rawListNotice }}</p>
              <div
                v-if="latestRawFrames.length === 0"
                class="flex flex-col items-center justify-center gap-3 px-4 py-8 text-center"
              >
                <span class="grid size-10 place-items-center rounded-full bg-gray-dark-40/5 text-gray-main dark:bg-white/5">
                  <VIcon name="code" :size="20" />
                </span>
                <div class="max-w-md space-y-1">
                  <p class="text-sm font-medium">{{ $t('zigbee.raw.empty') }}</p>
                  <p class="text-xs text-gray-dark-25 dark:text-gray-main">{{ $t('zigbee.raw.emptyHint') }}</p>
                </div>
              </div>
              <div v-else class="space-y-2">
                <VCard
                  v-for="(frame, index) in latestRawFrames"
                  :key="`${frame.time}:${frame.tsn}:${index}`"
                  variant="outline"
                  padding="none"
                >
                  <div class="flex flex-col gap-1 p-2">
                    <div class="flex flex-wrap items-center gap-x-3 gap-y-1 text-xs text-gray-dark-25 dark:text-gray-main">
                      <span>
                        {{ $t('zigbee.short') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">{{ frame.short }}</span>
                      </span>
                      <span>
                        {{ $t('zigbee.raw.endpoint') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">
                          {{ frame.srcEndpoint }} → {{ frame.dstEndpoint }}
                        </span>
                      </span>
                      <span>
                        {{ $t('zigbee.cluster') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">0x{{ hex(frame.cluster, 4) }}</span>
                      </span>
                      <span>
                        {{ $t('zigbee.raw.command') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">0x{{ hex(frame.command, 2) }}</span>
                      </span>
                      <span v-if="frame.manufacturerSpecific || frame.manufacturerCode">
                        {{ $t('zigbee.raw.manufacturerCode') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">
                          0x{{ hex(frame.manufacturerCode, 4) }}
                        </span>
                      </span>
                      <span>
                        {{ $t('zigbee.timeMs') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">{{ frame.time }}</span>
                      </span>
                    </div>
                    <div class="break-all font-mono text-xs text-gray-dark-30 dark:text-white">
                      {{ formatHexPayload(frame.payload) || '—' }}
                    </div>
                  </div>
                </VCard>
              </div>
            </div>

            <div v-else-if="diagTab === 'actions'" class="space-y-4">
              <h3 class="text-base font-semibold text-gray-dark-30 dark:text-white">
                {{ $t('zigbee.actions.title') }}
                <span class="text-sm font-normal text-gray-dark-25 dark:text-gray-main">
                  {{ latestActions.length }}
                </span>
              </h3>
              <div
                v-if="latestActions.length === 0"
                class="flex flex-col items-center justify-center gap-3 px-4 py-8 text-center"
              >
                <span class="grid size-10 place-items-center rounded-full bg-gray-dark-40/5 text-gray-main dark:bg-white/5">
                  <VIcon name="bolt" :size="20" />
                </span>
                <div class="max-w-md space-y-1">
                  <p class="text-sm font-medium">{{ $t('zigbee.actions.empty') }}</p>
                  <p class="text-xs text-gray-dark-25 dark:text-gray-main">{{ $t('zigbee.actions.emptyHint') }}</p>
                </div>
              </div>
              <div v-else class="space-y-2">
                <VCard
                  v-for="(action, index) in latestActions"
                  :key="`${action.time}:${action.actionId}:${index}`"
                  variant="outline"
                  padding="none"
                >
                  <div class="space-y-1 p-2">
                    <div class="break-words text-sm font-medium">{{ actionNameLabel(action) }}</div>
                    <div class="flex flex-wrap items-center gap-x-3 gap-y-1 text-xs text-gray-dark-25 dark:text-gray-main">
                      <span>
                        {{ $t('zigbee.short') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">{{ action.short }}</span>
                      </span>
                      <span>
                        {{ $t('zigbee.actions.actionId') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">{{ action.actionId }}</span>
                      </span>
                      <span>
                        {{ $t('zigbee.actions.value') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">{{ action.value }}</span>
                      </span>
                      <span>
                        {{ $t('zigbee.timeMs') }}:
                        <span class="font-mono text-gray-dark-30 dark:text-white">{{ action.time }}</span>
                      </span>
                    </div>
                  </div>
                </VCard>
              </div>
            </div>

            <div v-else class="space-y-4">
              <div class="space-y-1">
                <h3 class="text-base font-semibold text-gray-dark-30 dark:text-white">
                  {{ $t('zigbee.raw.commandTitle') }}
                </h3>
                <p class="text-xs text-gray-dark-25 dark:text-gray-main">{{ $t('zigbee.raw.commandHint') }}</p>
              </div>
              <div class="grid grid-cols-1 gap-4 sm:grid-cols-2 lg:grid-cols-3">
                <VTextField
                  v-model="rawForm.short"
                  size="sm"
                  hide-message
                  :label="$t('zigbee.short')"
                  placeholder="0x1234"
                />
                <VTextField
                  v-model="rawForm.endpoint"
                  size="sm"
                  hide-message
                  :label="$t('zigbee.raw.endpoint')"
                  placeholder="1"
                />
                <VTextField
                  v-model="rawForm.cluster"
                  size="sm"
                  hide-message
                  :label="$t('zigbee.cluster')"
                  placeholder="0x0006"
                />
                <VTextField
                  v-model="rawForm.command"
                  size="sm"
                  hide-message
                  :label="$t('zigbee.raw.command')"
                  placeholder="0x01"
                />
                <VTextField
                  v-model="rawForm.manufacturer"
                  size="sm"
                  hide-message
                  :label="$t('zigbee.raw.manufacturerCode')"
                  placeholder="0x0000"
                />
                <div class="flex flex-col gap-2">
                  <span class="text-xs text-gray-dark-25 dark:text-gray-main">{{ $t('zigbee.raw.frame') }}</span>
                  <div class="flex w-fit max-w-full flex-wrap items-center gap-1 rounded-md p-1 ring-1 ring-inset ring-gray-light-10/70 dark:ring-white/10">
                    <VButton
                      type="button"
                      size="sm"
                      :variant="rawForm.frame === 0 ? 'soft' : 'ghost'"
                      :color="rawForm.frame === 0 ? 'cyan' : 'gray'"
                      @click="rawForm.frame = 0"
                    >
                      {{ $t('zigbee.raw.frameGeneral') }}
                    </VButton>
                    <VButton
                      type="button"
                      size="sm"
                      :variant="rawForm.frame === 1 ? 'soft' : 'ghost'"
                      :color="rawForm.frame === 1 ? 'cyan' : 'gray'"
                      @click="rawForm.frame = 1"
                    >
                      {{ $t('zigbee.raw.frameCluster') }}
                    </VButton>
                  </div>
                </div>
              </div>
              <VTextField
                v-model="rawForm.payload"
                size="sm"
                hide-message
                :label="$t('zigbee.raw.payload')"
                placeholder="AA BB"
              />
              <div class="flex flex-wrap items-center gap-2">
                <VButton
                  type="button"
                  size="sm"
                  variant="soft"
                  color="cyan"
                  :disabled="busyKey !== ''"
                  :loading="busyKey === 'raw:send'"
                  @click="sendRawCommand"
                >
                  <VIcon name="upload" :size="14" />
                  {{ $t('zigbee.raw.send') }}
                </VButton>
                <span v-if="rawCmdError" class="text-xs text-red-main" role="alert">{{ rawCmdError }}</span>
                <span v-if="rawCmdNotice" class="text-xs text-green-main" role="status">{{ rawCmdNotice }}</span>
              </div>
            </div>
          </template>
        </section>
    </VCard>

    <VDialog v-if="confirmRemove" :title="$t('zigbee.remove')" size="sm" @close="confirmRemove = null">
      <p class="text-sm">{{ $t('zigbee.removeConfirm', { name: deviceTitle(confirmRemove) }) }}</p>
      <div class="mt-4 flex justify-end gap-2">
        <VButton type="button" size="sm" variant="soft" color="gray" @click="confirmRemove = null">
          {{ $t('zigbee.cancel') }}
        </VButton>
        <VButton type="button" size="sm" variant="soft" color="red" @click="confirmRemoveDevice">
          {{ $t('zigbee.remove') }}
        </VButton>
      </div>
    </VDialog>

    <VDialog
      v-if="confirmRemoveProfile"
      :title="$t('zigbee.profile.remove')"
      size="sm"
      @close="confirmRemoveProfile = null"
    >
      <p class="text-sm">{{ $t('zigbee.profile.removeConfirm', { name: profileTitle(confirmRemoveProfile) }) }}</p>
      <div class="mt-4 flex justify-end gap-2">
        <VButton type="button" size="sm" variant="soft" color="gray" @click="confirmRemoveProfile = null">
          {{ $t('zigbee.cancel') }}
        </VButton>
        <VButton type="button" size="sm" variant="soft" color="red" @click="confirmRemoveProfileAction">
          {{ $t('zigbee.profile.remove') }}
        </VButton>
      </div>
    </VDialog>
  </div>
</template>
