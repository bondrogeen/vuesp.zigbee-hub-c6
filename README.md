# vuesp.zigbee-hub-c6

Zigbee-координатор на ESP32-C6 (ESP32-C6-DevKitC-1) на базе [Vuesp](https://github.com/bondrogeen/vuesp).

Устройство создаёт нативную Zigbee-сеть (без внешнего E72/ZNP), управляет устройствами через веб-интерфейс и HTTP API, поддерживает профили устройств VPZ2, каталог Zigbee2MQTT, Tuya DP, raw-команды и Zigbee-сценарии ScriptRunner.

## Возможности

- Нативный Zigbee-координатор на ESP32-C6 (ESP-Zigbee SDK, без RCP/ZNP).
- Permit join, список устройств, эндпоинты, атрибуты, LQI, удаление и сброс сети.
- ZCL-команды On/Off, Level, Color, Window Covering, Door Lock, Thermostat, raw-команды и чтение атрибутов.
- Профили устройств VPZ2: привязки, reporting, команды, действия и жесты кнопок.
- Каталог Zigbee2MQTT и Tuya data points.
- Веб-интерфейс на `/`: устройства, диагностика (raw/actions/rawcmd), профили, настройки permit join.
- ScriptRunner API: `zigbeePermit`, `zigbeeCmd`, `zigbeeRead`, `zigbeeCount`, `zigbeeValue`, `zigbeeRaw`.
- События ScriptRunner: `zigbee_attr`, `zigbee_join`, `zigbee_leave`, `zigbee_action`.
- Wi-Fi + Zigbee coexist, OTA, LittleFS, discovery, GPIO, dashboard.

## Возможности и совместимость

- До **32 Zigbee-устройств** (лимит таблицы хаба), до 10 прямых дочерних узлов координатора; остальные — через роутеры.
- Стандартные Zigbee 3.0 / ZCL-устройства: свет, реле, розетки, диммеры, шторы, замки, термостаты, датчики температуры/влажности/давления/освещённости/занятости, IAS Zone, Metering/Electrical, кнопки и пульты, Tuya DP `0xEF00`.
- Профили VPZ2: до 32 профилей, до 16 атрибутов, 8 reporting-правил, 8 команд, 12 actions и 4 жестов в профиле.
- Подробные лимиты, список кластеров и ограничения — в [DOCS.md](./DOCS.md#возможности-и-лимиты).

## Сборка

```bash
cd vue
npm install
npm run build-web
cd ..
~/.platformio/penv/bin/pio run -e esp32-c6
~/.platformio/penv/bin/pio run -e esp32-c6 -t buildfs
```

Прошивка:

```bash
~/.platformio/penv/bin/pio run -e esp32-c6 -t upload
```

## Версии

- 7.3.0 — перенос Zigbee-функционала с KC868-AG Pro на нативный координатор ESP32-C6.
- 0.1.0 — scaffold проекта.

## Документация

- [Detailed documentation](./DOCS.md)
- [Vuesp documentation](https://docs.vuesp.ru)
