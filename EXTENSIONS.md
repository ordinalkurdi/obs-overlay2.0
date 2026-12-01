# OBS Overlay extensions

An extension is a separate DLL. Drop it in

    %APPDATA%\obs-studio\plugin_config\obs-overlay\extensions\

(the folder is created automatically the first time OBS starts with this build) and restart OBS. A new row appears under
**Widgets** at the bottom of the overlay. Remove the DLL (or rename it to `.dll.disabled`) and the row is gone.

## Streamer.bot extension (`streamerbot.dll`)

Page contents, all in the overlay's own look: connection row, "Open Streamer.bot", refresh, connection settings,
searchable list of your Streamer.bot actions (click = run).

In Streamer.bot: **Servers/Clients > WebSocket Server > Start** (default 127.0.0.1:8080). If you set a password there,
enter it in the extension's *Connection settings*.

Needs `Qt6Network.dll` next to OBS (check `obs-studio\bin\64bit`). It is not linked by OBS Overlay itself.

## Writing another extension

See `src/ext/ext_api.h` (plain C, ~60 lines) and `extensions/streamerbot/streamerbot.cpp` as a complete example.
