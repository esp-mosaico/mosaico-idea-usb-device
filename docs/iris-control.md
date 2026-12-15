# Iris control profiles

PORT owns the board's OTG USB port for DISPLAY, AUDIO, CAMERA, INPUT, NETWORK and STORAGE.
Its development control link is selected at build time:

| Build command | Declared SDK profile | Iris control |
|---|---|---|
| `tools/build.sh` | `uart` | UART0 console, 115200 baud |
| `PORT_IRIS_CONTROL=tcp tools/build.sh` | `tcp` | Wi-Fi TCP, port 19772, with its independent data link |

An optional build directory can follow the script, for example
`PORT_IRIS_CONTROL=tcp tools/build.sh build-tcp`. The script synchronizes the
selected transport, baud rate, pins and version in a retained `sdkconfig` and
passes the same selection to CMake. A later plain `tools/build.sh` selects UART
again, even if that directory last built TCP. The camera and other owned
application settings continue to be synchronized as before.

CMake exposes `PORT_IRIS_CONTROL` with values `tcp` and `uart`; it selects the
matching `ESP_IRIS_BUILD_PROFILE` before configuration and appends
`sdkconfig.iris.tcp.defaults` or `sdkconfig.iris.uart.defaults`. Use the build
script when switching an existing directory so retained Kconfig settings agree
with the profile. Both runtime configurations disable Iris USB and USB Serial/JTAG.
PORT's existing TinyUSB component serves its product USB functions.

The pinned ESP-IDF expands component requirements in a separate CMake script
without forwarding this profile cache entry. That early process still selects
the SDK's `full` dependency set. Consequently `espressif__esp_tinyusb` appears
in the build graph, as it did in the prior TCP build. The checked UART image's
linker map contains the wrapper archive in its library list but extracts no
objects from it. Only `esp_iris_transport_uart.c` is compiled as the Iris
transport; no Iris USB initialization is linked. The declared profile and
runtime transport are therefore distinct from dependency-graph pruning, which
is not provided by this project option with the pinned SDK/IDF combination.

The UART profile uses the primary board console on **UART0, TX GPIO59, RX
GPIO58, 115200 baud, 8N1**. `CONFIG_ESP_IRIS_UART_TX_GPIO=-1` and
`CONFIG_ESP_IRIS_UART_RX_GPIO=-1` preserve the already configured console pins.
Iris is the sole UART input reader (`CONFIG_ESP_IRIS_CONSOLE_EXTERNAL_INPUT=n`).
The profile disables Iris TCP, USB, USB Serial/JTAG and the independent data
link. Native logs and printable Iris requests share the UART; use one Gateway
or serial reader at a time.

The UART option changes the Iris development link. PORT's Wi-Fi selection and
NETWORK function remain available, and saved Wi-Fi credentials are retained.
Vibe Mode/Recovery is a separate image with its own transport configuration.
The existing `tools/install.sh` workflow expects TCP verification; it is not a
UART installer and refuses a build directory configured for UART.

UART is the default because the TCP profile does not enable
`CONFIG_ESP_IRIS_TCP_PAIRING`: any client on the LAN can send RPCs, including
the remote pointer that taps PORT's UI and, through INPUT/DISPLAY, sends mouse
and key events to the attached computer. Build TCP only for a trusted
development network.

After a build, check `build/CMakeCache.txt` for the selected
`PORT_IRIS_CONTROL`/`ESP_IRIS_BUILD_PROFILE`, and `build/sdkconfig` for exactly
one enabled Iris control transport. For UART, verify UART0, 115200, inherited
pins, external input off and no TCP/data link. In
`build/project_description.json`, check the Iris transport source list against
the selected runtime transport. An `espressif__esp_tinyusb` graph entry alone
does not establish an active second USB stack; verify that the linker map has
no extracted objects from `libespressif__esp_tinyusb.a`.

Hardware verification should confirm UART identity, logs, RPC and a native
480×480 screenshot while the product USB link remains active. These checks
require deploying the explicitly selected build; compilation alone does not
establish the hardware result.
