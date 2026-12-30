import test from 'node:test';
import assert from 'node:assert/strict';

import { buildZigbeeDashboardState } from './zigbeeDashboard.ts';

test('buildZigbeeDashboardState maps TS0201-like attrs into values and text', () => {
  const state = buildZigbeeDashboardState([
    {
      short: 11688,
      name: 'Kitchen',
      manufacturer: '_TZ3000_xsjsdovh',
      model: 'TS0201',
      online: true,
      lastSeen: 12,
      attrs: [
        { cluster: 0, attr: 4, value: '_TZ3000_xsjsdovh', text: '_TZ3000_xsjsdovh' },
        { cluster: 0, attr: 5, value: 'TS0201', text: 'TS0201' },
        { cluster: 1, attr: 0x20, name: 'voltage', value: 3000, text: '3.00 V', number: 3 },
        { cluster: 1, attr: 0x21, name: 'battery', value: 100, text: '100 %', number: 100 },
        { cluster: 1026, attr: 0, name: 'temperature', value: 2470, text: '24.7 °C', number: 24.7 },
        { cluster: 1029, attr: 0, name: 'humidity', value: 5512, text: '55.1 %', number: 55.1 },
      ],
    },
  ]);

  const dev = state.devices['11688'];
  assert.deepEqual(dev, {
    short: 11688,
    name: 'Kitchen',
    manufacturer: '_TZ3000_xsjsdovh',
    model: 'TS0201',
    online: true,
    lastSeen: 12,
    values: { voltage: 3, battery: 100, temperature: 24.7, humidity: 55.1 },
    text: {
      voltage: '3.00 V',
      battery: '100 %',
      temperature: '24.7 °C',
      humidity: '55.1 %',
    },
  });
  assert.equal('manufacturer' in dev.values, false);
  assert.equal('model' in dev.text, false);
});

test('buildZigbeeDashboardState falls back to standard attr names when attr.name is missing', () => {
  const state = buildZigbeeDashboardState([
    {
      short: 42,
      name: '',
      manufacturer: 'Xiaomi',
      model: 'WSDCGQ11LM',
      online: false,
      lastSeen: 120,
      attrs: [
        { cluster: 1, attr: 32, value: 2900, text: '2.90 V' },
        { cluster: 1, attr: 33, value: 85, text: '85 %', number: 85 },
        { cluster: 1026, attr: 0, value: 21, text: '21.0 °C' },
      ],
    },
  ]);

  const dev = state.devices['42'];
  assert.deepEqual(dev.values, { batteryVoltage: 2900, battery: 85, temperature: 21 });
  assert.deepEqual(dev.text, { batteryVoltage: '2.90 V', battery: '85 %', temperature: '21.0 °C' });
});

test('buildZigbeeDashboardState skips identity attrs and non-numeric values', () => {
  const state = buildZigbeeDashboardState([
    {
      short: 7,
      name: 'Switch',
      manufacturer: 'Aqara',
      model: 'WXKG11LM',
      online: true,
      lastSeen: 0,
      attrs: [
        { cluster: 0, attr: 4, value: 'Aqara', text: 'Aqara' },
        { cluster: 0, attr: 5, value: 'WXKG11LM', text: 'WXKG11LM' },
        { cluster: 6, attr: 0, name: 'onOff', value: 'on', text: 'on' },
        { cluster: 8, attr: 0, name: 'level', value: 0, text: '0 %' },
      ],
    },
  ]);

  const dev = state.devices['7'];
  assert.deepEqual(dev.values, { level: 0 });
  assert.deepEqual(dev.text, { onOff: 'on', level: '0 %' });
});

test('buildZigbeeDashboardState handles a device with empty attrs', () => {
  const state = buildZigbeeDashboardState([
    {
      short: 100,
      name: 'Empty',
      manufacturer: '',
      model: '',
      online: true,
      lastSeen: 5,
      attrs: [],
    },
  ]);

  assert.deepEqual(state.devices['100'], {
    short: 100,
    name: 'Empty',
    manufacturer: '',
    model: '',
    online: true,
    lastSeen: 5,
    values: {},
    text: {},
  });
});
