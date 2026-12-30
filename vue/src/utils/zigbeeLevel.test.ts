import test from 'node:test';
import assert from 'node:assert/strict';

import {
  ZIGBEE_LEVEL_MAX,
  ZIGBEE_PERCENT_MAX,
  clampLevelPercent,
  levelToPercent,
  percentToLevel,
} from './zigbeeLevel.ts';

test('zigbee level constants match ZCL range and percent range', () => {
  assert.equal(ZIGBEE_LEVEL_MAX, 254);
  assert.equal(ZIGBEE_PERCENT_MAX, 100);
});

test('percentToLevel converts percent to ZCL level', () => {
  assert.equal(percentToLevel(0), 0);
  assert.equal(percentToLevel(100), 254);
  assert.equal(percentToLevel(50), 127);
  assert.equal(percentToLevel(15), 38);
  assert.equal(percentToLevel(1), 3);
});

test('levelToPercent converts ZCL level to percent', () => {
  assert.equal(levelToPercent(0), 0);
  assert.equal(levelToPercent(254), 100);
  assert.equal(levelToPercent(127), 50);
  assert.equal(levelToPercent(38), 15);
  assert.equal(levelToPercent(3), 1);
});

test('level conversions round, clamp and handle non-finite input', () => {
  assert.equal(levelToPercent(-10), 0);
  assert.equal(levelToPercent(999), 100);
  assert.equal(levelToPercent(127.6), 50);
  assert.equal(levelToPercent(Number.NaN), 0);
  assert.equal(levelToPercent(Number.POSITIVE_INFINITY), 0);

  assert.equal(percentToLevel(-5), 0);
  assert.equal(percentToLevel(150), 254);
  assert.equal(percentToLevel(50.6), 130);
  assert.equal(percentToLevel(Number.NaN), 0);
  assert.equal(percentToLevel(Number.NEGATIVE_INFINITY), 0);

  assert.equal(clampLevelPercent(-5), 0);
  assert.equal(clampLevelPercent(42.4), 42);
  assert.equal(clampLevelPercent(150), 100);
  assert.equal(clampLevelPercent(Number.NaN), 0);
});

test('percent round-trips through ZCL level for every percent value', () => {
  for (let percent = 0; percent <= ZIGBEE_PERCENT_MAX; percent += 1) {
    assert.equal(levelToPercent(percentToLevel(percent)), percent, `percent ${percent}`);
  }
});
