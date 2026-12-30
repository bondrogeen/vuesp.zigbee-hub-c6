# vuesp.zigbee-hub-c6 — документация

## Обзор

`vuesp.zigbee-hub-c6` — Zigbee-координатор на ESP32-C6 (ESP32-C6-DevKitC-1, 16 МБ flash). Работает на нативном Zigbee-стеке ESP-Zigbee SDK без внешнего модуля E72 и ZNP-моста.

## Возможности

- Формирование и хранение Zigbee-сети в разделах `zb_storage` / `zb_fct`.
- Permit join (`/api/zigbee/permit`), удаление устройства (`/api/zigbee/remove`), сброс сети (`/api/zigbee/reset`).
- Устройства, эндпоинты, атрибуты, LQI, периодический опрос и чтение атрибутов.
- ZCL On/Off, Level, Color, Window Covering, Door Lock, Thermostat и произвольные raw-команды.
- Профили VPZ2 (до 32): binds, reporting, attrs, commands, actions, gestures.
- Каталог Zigbee2MQTT и Tuya DP (`0xEF00`).
- ScriptRunner: `zigbeePermit`, `zigbeeCmd`, `zigbeeRead`, `zigbeeCount`, `zigbeeValue`, `zigbeeRaw`; события `zigbee_attr`, `zigbee_join`, `zigbee_leave`, `zigbee_action`.
- Веб-интерфейс `/`: устройства, диагностика (raw-кадры, actions, raw command), профили, permit join.
- Wi-Fi + Zigbee coexist, OTA, LittleFS, discovery, GPIO, dashboard, storage.

## Возможности и лимиты

### Сколько устройств

- **До 32 Zigbee-устройств** в таблице хаба (`ZIGBEE_MAX_DEVICES = 32`) — это общий лимит для всех подключённых устройств, включая роутеры и спящие end-device.
- До **10 прямых дочерних узлов** у координатора (`max_children = 10`); остальные устройства могут подключаться через Zigbee-роутеры.
- На одно устройство хранится до **8 эндпоинтов**, до **12 входных** и **6 выходных кластеров** на эндпоинт, до **32 атрибутов**.
- До **32 профилей VPZ2** (`ZIGBEE_PROFILE_MAX_PROFILES = 32`) в `/zigbee_profiles/`.
- В одном профиле: до 4 привязок (binds), 8 reporting-правил, 16 атрибутов, 8 команд, 12 actions и 4 жестов.
- Диагностика: последние 32 raw-кадра и последние 8 action-событий.
- Сеть формируется на каналах **11–26** (автовыбор), PAN ID и сетевые ключи создаются координатором; сеть хранится в `zb_storage`.

### Какие устройства можно подключить

Хаб работает как стандартный **Zigbee 3.0 / ZCL-координатор** и принимает устройства, которые умеют входить в обычную Zigbee-сеть через permit join и работают по ZCL/HA profile `0x0104`:

- **Освещение и реле**: On/Off-выключатели, реле, розетки, лампы и светильники; диммируемые светильники (Level 0–254); цветовые лампы (цветовая температура в mireds).
- **Шторы и жалюзи**: Window Covering — открыть/закрыть/стоп и позиция 0–100 %.
- **Замки**: Door Lock — закрыть/открыть.
- **Термостаты**: Thermostat — чтение и установка heating setpoint (°C).
- **Датчики**: температура, влажность, давление, освещённость, занятость, IAS Zone (контакт/протечка/дым/движение и др.), батарея/питание, Metering и Electrical Measurement (напряжение/ток/мощность), Analog Input.
- **Кнопки и пульты**: устройства, отправляющие ZCL reports/команды; поддерживаются single/double/triple/quadruple/hold/release/many и press/release-жесты через профили и события `zigbee_action`, а также произвольные manufacturer-specific команды.
- **Tuya Zigbee**: устройства, работающие по стандартному ZCL и Tuya-кластеру `0xEF00` (data points), при наличии профиля с описанием DP.
- **Manufacturer-specific устройства**: подключаются через профиль VPZ2 (actions, commands, raw ZCL) или через `POST /api/zigbee/rawcmd`; без профиля доступны базовые Basic/On/Off/Level/Power и чтение/отправка raw-кадров.

Профили можно:
- автоматически подобрать/загрузить с `vuesp.ru` из карточки устройства в UI;
- загрузить файлом VPZ2 вручную;
- использовать встроенный каталог (`catalog/zigbee`): Xiaomi WXKG01LM и Tuya TS0207; генератор `zigbee-catalog.mjs` умеет собирать каталог из базы Zigbee2MQTT.

### Чего в текущей версии нет

- Нет Bridge-режима ZNP (TCP-мост к внешнему E72) — только нативный координатор ESP32-C6; вариант запланирован ниже.
- Нет Zigbee OTA-сервера для обновления прошивок подключаемых устройств.
- Нет Green Power / Touchlink.
- Проприетарные устройства, которые требуют шлюз производителя или не входят в стандартную Zigbee-сеть (например, часть устройств с закрытым протоколом), штатно не поддерживаются — только через raw ZCL/профиль, если устройство всё же умеет присоединяться к стандартному координатору.
- Лимит 32 устройства — это лимит таблицы хаба; больше устройств можно подключить только после увеличения `ZIGBEE_MAX_DEVICES` и пересборки прошивки.

## Веб-интерфейс

- `/` — Zigbee-координатор: статус, permit join, устройства, атрибуты, уровень, действия, профили, диагностика.
- `/dashboard/` — дашборд по данным Zigbee и портам GPIO.
- `/device/settings/` — Wi-Fi, сеть, языки.
- `/device/storage/` — файлы LittleFS.
- `/device/gpio/` — порты ESP32-C6.
- `/script/` — ScriptRunner.

## API

- `GET /api/zigbee` — статус координатора.
- `GET /api/zigbee/devices`, `GET /api/zigbee/device?short=...` — устройства и атрибуты.
- `POST /api/zigbee/permit?duration=...` — permit join (0 выключает).
- `POST /api/zigbee/cmd?short=...&endpoint=...&cmd=...` — команды (on/off/toggle/level/color/...).
- `POST /api/zigbee/read?short=...&endpoint=...&cluster=...&attr=...` — чтение атрибута.
- `POST /api/zigbee/rawcmd` — raw ZCL-команда.
- `GET /api/zigbee/raw`, `POST /api/zigbee/raw/clear` — диагностика кадров.
- `GET /api/zigbee/actions` — действия кнопок.
- `GET/POST /api/zigbee/profile`, `GET /api/zigbee/profiles`, `POST /api/zigbee/profile/remove` — профили VPZ2.
- `POST /api/zigbee/remove`, `POST /api/zigbee/name`, `POST /api/zigbee/reset`.

## Файлы

- `/zigbee.txt` — таблица устройств и атрибутов.
- `/zigbee_profiles/` — загруженные профили VPZ2.
- `/scripts/` — default-скрипты (`boot`, `zigbee_log`, `zigbee_data`, `zigbee_cmd`, `gpio_demo`, `gpio_events`).
- `/data/www/` — веб-интерфейс.

## Bridge-режим (план, пока не реализован)

Согласованный на будущее вариант — **TCP-мост к внешнему Zigbee-координатору E72** (как в `vuesp.kc868-ag-pro`). Пока не реализуем; фиксируем протокол и архитектуру.

### Протокол

- **E72 ↔ ESP32-C6:** TI **Z-Stack ZNP (MT, Monitor and Test)** по UART:
  - UART **115200 8N1**;
  - кадр: `SOF (0xFE) | LEN | CMD0 | CMD1 | PAYLOAD | FCS (XOR)`;
  - типы кадров: `SREQ`, `AREQ`, `SRSP`;
  - подсистемы: `SYS`, `AF`, `ZDO`, `APP_CNF`;
  - координатор — E72-2G4M20S1E с прошивкой Z-Stack ZNP.
- **C6 ↔ клиент:** прозрачный **raw TCP-поток с теми же ZNP-кадрами**, порт по умолчанию **6638**. C6 пересылает байты `TCP ↔ UART` без разбора.
- Клиенты: Zigbee2MQTT с Z-Stack adapter (`tcp://<ip>:6638`), `zigpy-znp`/ZHA через TCP-мост, `ser2net`-совместимые клиенты.
- Это **не EZSP** и не Spinel/ZBOSS — для E72 используется ZNP/MT.

### Архитектура на ESP32-C6 (когда будем делать)

- Режим `native` / `bridge` и TCP-порт (`6638`) хранятся в `ConfigStore` (`ZigbeeModeConfig` из `zigbee_bridge_config.h`), переключение — через настройки и перезагрузку.
- В `bridge`-режиме ESP Zigbee SDK не запускается (`esp_zb_*` не инициализируется, radio свободен); поднимаются UART1 (`Serial1` на C6, не `Serial2`) и TCP-сервер.
- Один активный TCP-клиент, неблокирующая пересылка `UART → TCP` и `TCP → UART` с буфером (как `zigbee_bridge.cpp` в ag pro).
- `/api/zigbee/*`, кроме статуса/конфига, отвечают `409 bridge mode`; веб-интерфейс показывает режим, порт, статус клиента и IP.
- Пины UART1 на C6: в ag pro GPIO32/33 недоступны; использовать свободные пины (например TX GPIO10 / RX GPIO11), лучше вынести в `vuesp.config.yaml`/настройки.
- Переиспользовать из ag pro: `zigbee_bridge.cpp`, `zigbee_znp.*`, `znp_frame.*`; уже есть `zigbee_bridge_config.h` и каркас API `mode`/`port`.

### Ограничения варианта

- Один TCP-клиент одновременно; TLS/авторизации на TCP-уровне нет (только локальная сеть).
- Нужен физический E72 с Z-Stack ZNP; нативный Zigbee C6 при этом не используется.
- Wi‑Fi обязателен для TCP-доступа.

## Ограничения

- Bridge-режим ZNP (TCP-мост к внешнему E72) в MVP не реализован.
- Устройственные Zigbee-эндпоинты C6 (свет/ADC) не используются: проект работает только как координатор.
