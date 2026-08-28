# App Template — "Hello World"

A minimal app for the domotics **base firmware**. Copy this folder, rename it, and
build on top of it. The app prints `Hello, World!` once a second, registers a tile
in the dashboard, and answers a `ping` command.

> **This README is the quick-start.** For the full reference — every callable
> symbol, all app-facing APIs (bus / USB / Zigbee / HTTP / cJSON), the hard
> limits, and the gotchas — see **[APP-DEV-GUIDE.md](APP-DEV-GUIDE.md)**.

---

## 1. What an app is

An app is **not** a standalone firmware. It is a position-independent shared
object (`.so`) that the base firmware loads at runtime with `dlopen()` /
`esp_elf_open()`. The whole `.so` is mapped as one contiguous segment, and every
firmware function the app calls (FreeRTOS, libc, peripheral drivers, the manifest
API) is **resolved at load time from the base firmware's exported symbol table**
— `main/elf_customer_symbols.c` in the base firmware.

Consequence: **you can only call firmware functions that are in that table.** If a
symbol isn't exported, the app fails to load (`E ELF: Can't find symbol <name>`).

The firmware calls two entry points your app must export:

```c
void plugin_start(const char *config_json);  // app started (config_json may be NULL)
void plugin_stop(void);                       // app stopped — clean up everything
```

---

## 2. Project layout

```
APP-Template/
├── CMakeLists.txt            # project_so() build + app-store deploy
├── sdkconfig.defaults        # target + .so build config (keep aligned with base fw)
├── main/
│   ├── CMakeLists.txt        # SRCS + REQUIRES app_api
│   ├── idf_component.yml     # build tooling deps only (cmake_utilities, elf_loader)
│   └── main.c                # plugin_start / plugin_stop + manifest
├── components/app_api/       # manifest API headers (the app↔firmware contract)
├── appstore/
│   ├── manifest.json         # store metadata (id, name, icon, default_config)
│   └── ui.html               # dashboard UI for this app
└── managed_components/       # auto-fetched: cmake_utilities, elf_loader
```

`components/app_api/include/app_manifest.h` defines the manifest struct. Its binary
layout **must match the base firmware exactly** — don't edit it.

---

## 3. Build

Prerequisites: **ESP-IDF 5.5.x** and the **same target as the base firmware
(ESP32-S3)**. Build from this folder:

```bash
idf.py set-target esp32s3      # first time only
idf.py build                   # produces build/app-template.so
```

`idf.py build` runs the `so` target (it is `ALL`). Output: `build/app-template.so`.
On success the `POST_BUILD` step deploys the bundle to the app store (see §6).

> Rename the app: change `project(...)` and `APPSTORE_ID` in `CMakeLists.txt`,
> `APP_ID`/`APP_NAME` in `main/main.c`, and `id`/`name` in `appstore/manifest.json`.
> Keep the `id` **≤ 15 characters** (NVS namespace limit) and identical across all three.

---

## 4. The manifest

`plugin_start()` fills an `app_manifest_t` and calls `app_manifest_register()` so the
app shows up in the dashboard. Key fields (see `app_manifest.h` for all):

| Field | Purpose |
|---|---|
| `id`, `name`, `version` | identity (`id` ≤ 15 chars) |
| `icon_svg` | inline SVG tile icon |
| `html_content` / `has_ui` | in-`.so` UI (or ship `appstore/ui.html`) |
| `needs_config`, `default_config` | persist a JSON config in NVS (§5) |
| `on_start` / `on_stop` / `on_config_changed` | lifecycle callbacks (optional) |
| `on_command` | handle routed commands (§7) |

Always pair `app_manifest_register()` in `plugin_start` with
`app_manifest_unregister(APP_ID)` in `plugin_stop`, and stop any task you started.

---

## 5. Configuration (optional)

To give the app persisted settings:

1. Set `needs_config = true` and `default_config` to a JSON string in the manifest,
   and mirror it in `appstore/manifest.json` (`needs_config` + `default_config`).
2. The firmware stores the config in NVS and passes the current JSON to
   `plugin_start(config_json)`. Parse it there.
3. The dashboard reads/writes it via `GET/POST /api/apps/config?id=<id>`. **Saving a
   config triggers `plugin_unload` + `plugin_load`**, so just (re)read `config_json`
   in `plugin_start` — you rarely need `on_config_changed`.

---

## 6. Deploy & install

**Deploy** (push the bundle to the store): the build's `POST_BUILD` runs
`tools/deploy_appstore.ps1`, copying to `<APPSTORE_ROOT>/<id>/`:

```
<id>/<id>.so      <id>/manifest.json      <id>/ui.html
```

Adjust `APPSTORE_ROOT` in `CMakeLists.txt` (default `S:/apps`), or copy those three
files manually. If the store mount is offline the deploy is skipped (build still ok).

**Install onto a node** — from the dashboard **Apps Manager**, or via API:

```bash
# install (node downloads the bundle from the store)
curl -X POST http://node-manager.local/api/apps/install \
     -H "Content-Type: application/json" -d '{"appId":"hello-world"}'

# start / stop / uninstall (same endpoint, swap "action")
curl -X POST http://node-manager.local/api/apps/action \
     -H "Content-Type: application/json" \
     -d '{"action":"start","appId":"hello-world"}'
```

`action` accepts `start` | `stop` | `uninstall` | `autostart` (+`"enabled":true`) |
`command` (+`"command":"…"`, optional `"payload"`).

---

## 7. Commands

Implement `on_command(cmd, payload, resp, resp_max)` and reply with JSON in `resp`.
Reach it via `POST /api/apps/action` with `{"action":"command","appId":"…","command":"…"}`.
The template handles `ping` → `{"reply":"pong"}`; `appstore/ui.html` calls it from a button.

---

## 8. Loader constraints (read before adding drivers)

The ESP32-S3 uses the loader in **section mode** (forced by
`ELF_LOADER_BUS_ADDRESS_MIRROR`). It maps **only** these sections, by exact name:
`.text` `.data` `.rodata` `.data.rel.ro` `.bss`. From that, four hard rules:

1. **No `IRAM_ATTR` code in the `.so`.** IRAM code lands in `.iram1.*`, which isn't
   mapped → a PLT stub there relocates to null → `StoreProhibited` crash. If you pull
   in driver code that uses IRAM callbacks, disable it in `sdkconfig.defaults`
   (e.g. `# CONFIG_RMT_ENCODER_FUNC_IN_IRAM is not set`).
2. **Every firmware symbol you call must be exported** in the base firmware's
   `main/elf_customer_symbols.c`. Missing → `Can't find symbol`. Add it there and
   reflash the base firmware.
3. **`.text` runs from internal RAM** — the base firmware sets this up
   (`# CONFIG_ELF_LOADER_LOAD_PSRAM is not set`) and provides an exec-capable heap
   (`# CONFIG_ESP_SYSTEM_MEMPROT_FEATURE is not set`). Nothing to do in the app.
4. **Compile external libs as PIC.** To use a library, add its `.c` **sources** to
   `ELF_LIBS` in `CMakeLists.txt` so `project_so` builds them `-fPIC`. Do **not**
   link the prebuilt `.a` (non-PIC → "dangerous relocation"). The driver functions
   the library calls stay external and resolve from the symbol table.

---

## 9. What the firmware exposes

Resolved at load from the base firmware's symbol table:

- **FreeRTOS** — tasks, queues, semaphores, timers.
- **libc** — `printf`/`malloc`/`memcpy`/string/`fopen`/`opendir`/… , libgcc soft
  float/double + 64-bit int helpers, `__assert_func`.
- **Manifest API** — `app_manifest_register` / `_unregister`, command routing.
- **HTTP server** — register your own URI handlers on the running `httpd`.
- **Networking** — BSD sockets + lwip, `htonl`/`ntohl`, DNS.
- **Peripheral drivers** — GPIO (+ dedicated GPIO), LEDC, RMT (tx+rx), SPI master,
  I2S (std/pdm), MCPWM, I2C (master), PCNT, GPTimer, UART, ADC. (DAC only on chips
  that have it — not the S3.)
- **heap_caps** — DMA-capable / internal-RAM allocation.

If you call something that isn't there, add it to the base firmware's
`main/elf_customer_symbols.c` and reflash.

---

## 10. Debugging

- **Watch the serial log** — `plugin_start`/`plugin_stop` and the demo task all
  print there.
- **Find missing symbols before flashing** — list the `.so`'s unresolved imports
  and compare to the export table:
  ```bash
  xtensa-esp32s3-elf-nm -D -u build/app-template.so
  ```
  Anything listed that the firmware doesn't export must be added to
  `elf_customer_symbols.c` (then reflash the base firmware).
- `Can't find symbol X` → X isn't exported (rule 2).
- `StoreProhibited` during load → IRAM code in the `.so` (rule 1).
