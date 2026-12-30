import type { IZigbeeDashboardDevice, IZigbeeDashboardState } from '@/types';

export interface IZigbeeDashboardAttrRaw {
  cluster: number;
  attr: number;
  name?: string;
  value: number | string;
  text: string;
  number?: number;
}

export interface IZigbeeDashboardDeviceRaw {
  short: number;
  name: string;
  manufacturer: string;
  model: string;
  online: boolean;
  lastSeen: number;
  attrs?: readonly IZigbeeDashboardAttrRaw[];
}

export interface IZigbeeDashboardResponseRaw {
  state?: boolean;
  devices?: readonly IZigbeeDashboardDeviceRaw[];
}

export const ZIGBEE_DASHBOARD_ATTR_FALLBACK: Record<string, string> = {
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
  '2820:1285': 'voltage',
  '2820:1288': 'current',
  '2820:1291': 'power',
};

const isIdentityAttr = (attr: IZigbeeDashboardAttrRaw): boolean =>
  attr.cluster === 0x0000 && (attr.attr === 0x0004 || attr.attr === 0x0005);

const attrName = (attr: IZigbeeDashboardAttrRaw): string | null => {
  if (isIdentityAttr(attr)) return null;
  const name = attr.name?.trim();
  if (name) return name;
  return ZIGBEE_DASHBOARD_ATTR_FALLBACK[`${attr.cluster}:${attr.attr}`] ?? null;
};

const attrNumber = (attr: IZigbeeDashboardAttrRaw): number | null => {
  const candidates = [attr.number, attr.value, typeof attr.text === 'string' ? parseFloat(attr.text) : NaN];
  for (const value of candidates) {
    if (typeof value === 'number' && Number.isFinite(value)) return value;
  }
  return null;
};

export const buildZigbeeDashboardState = (devices: readonly IZigbeeDashboardDeviceRaw[]): IZigbeeDashboardState => {
  const result: Record<string, IZigbeeDashboardDevice> = {};

  for (const dev of devices) {
    const values: Record<string, number> = {};
    const text: Record<string, string> = {};

    for (const attr of dev.attrs ?? []) {
      const name = attrName(attr);
      if (!name) continue;

      const number = attrNumber(attr);
      if (number !== null) values[name] = number;
      if (typeof attr.text === 'string') text[name] = attr.text;
    }

    result[String(dev.short)] = {
      short: dev.short,
      name: dev.name,
      manufacturer: dev.manufacturer,
      model: dev.model,
      online: dev.online,
      lastSeen: dev.lastSeen,
      values,
      text,
    };
  }

  return { devices: result };
};
