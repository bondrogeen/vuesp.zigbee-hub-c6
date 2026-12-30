export const ZIGBEE_LEVEL_MAX = 254;
export const ZIGBEE_PERCENT_MAX = 100;

const clampRounded = (value: number, max: number): number => {
  if (!Number.isFinite(value)) return 0;
  return Math.min(max, Math.max(0, Math.round(value)));
};

export const clampLevelPercent = (percent: number): number => clampRounded(percent, ZIGBEE_PERCENT_MAX);

export const levelToPercent = (level: number): number => {
  const clamped = clampRounded(level, ZIGBEE_LEVEL_MAX);
  return Math.round((clamped * ZIGBEE_PERCENT_MAX) / ZIGBEE_LEVEL_MAX);
};

export const percentToLevel = (percent: number): number => {
  const clamped = clampLevelPercent(percent);
  return Math.round((clamped * ZIGBEE_LEVEL_MAX) / ZIGBEE_PERCENT_MAX);
};
