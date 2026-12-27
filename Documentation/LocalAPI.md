# Local API (for integrations)

How companion apps talk to the OpenRGB 3D Spatial plugin on the same computer. The plugin's
own listener (Movie Sync) is on **127.0.0.1 only**. Game mods and the VLC scripts go through
OpenRGB's SDK server, which OpenRGB runs and configures.

| Channel | Address | Used by | Plugin side |
|---|---|---|---|
| Movie Sync Script API (HTTP + JSON) | `127.0.0.1:27180` | Movie Sync browser extension | `engines/movie-sync/MovieSyncListener.cpp` |
| Movie Sync Script API (OpenRGB SDK, plugin packet 10) | OpenRGB's SDK server, default `127.0.0.1:6742` | VLC scripts (presets repo, `movie-sync/vlc/openrgb_sdk.lua`) | `OnSDKCommand` → `MovieSync::ScriptListener::HandleSdkRequest` |
| Game telemetry and Room Ambilight (OpenRGB SDK, plugin packets 1–3) | OpenRGB's SDK server, default `127.0.0.1:6742` | Minecraft Fabric mod | `OnSDKCommand` → `engines/game/Game/GameTelemetryBridge.cpp` |
| Game-wrapper GW01 push/poll (OpenRGB SDK, packets 11–13) | OpenRGB's SDK server, default `127.0.0.1:6742` | Chroma / amBX shims, `ambx_play` | `OnSDKCommand` → `GameWrapperSdk` → `GameLightingBridge` |

The plugin's protocol version in OpenRGB's plugin list (`PLUGINMANAGER_GET_PLUGIN_LIST`) is **0**: these
messages may still change.

Change a message here and in its sender in the same commit (they live in this repository for
that reason: `integrations/browser-extension`, `integrations/minecraft`).

---

## 1. Movie Sync Script API — `http://127.0.0.1:27180`

Runs while a **Movie Sync** effect is in the stack with **Enable Script API** on (port saved as
`movie_sync_port`, default 27180). One request per connection; answers are JSON.

Several Movie Sync effects can run at once. Those on the same port share it, and every request
reaches all of them: each plays the cues and follows the stream. SDK packets (VLC) reach every
running Movie Sync effect, whatever its port.

### Who may call it

Web pages must not be able to drive the lights, so a request is refused when:

- it carries an `Origin` header that is not a browser extension (`chrome-extension://`,
  `moz-extension://`, `extension://`, `safari-web-extension://`): **403**. Local tools send no
  `Origin`;
- it is a `POST` without `Content-Type: application/json`: **415** (a web page cannot send
  that cross-origin without a CORS preflight, which this API never answers);
- its `Host` is not `127.0.0.1`, `localhost` or `[::1]` (DNS rebinding): **403**.

Limits: headers 8 KB, body 64 KB.

### `GET /v1/health`

```json
{ "ok": true, "service": "openrgb3d.movie_sync" }
```

### `GET /v1/catalog`

The looks a cue can name (from `movie-sync/` in the plugin's settings folder). With several
Movie Sync effects running, every effect's looks are listed, each `id` once:

```json
{ "effects": [ { "id": "explosion", "name": "Explosion", "category": "fire",
                 "source": "movie_sync", "photosensitive": false } ] }
```

### `POST /v1/effect` — one cue edge (VLC)

```json
{ "effect_id": "explosion", "edge": "pulse", "active": true }
```

| Field | | |
|---|---|---|
| `effect_id` | required | a catalog `id` |
| `edge` | `"pulse"` (default) | fire once |
| | `"level"` | hold while `active` is true, release when a later call sends `active: false` |
| `active` | default `true` | |

Answer `{ "ok": true, "effect_id": "..." }` (always, once parsed: problems show in the Movie
Sync panel); `400` when `effect_id` is missing or the body is not JSON.

### `POST /v1/stream` — what a streaming player is doing (browser extension)

Sent about 4 times a second while playing, once a second while paused, and at once on any
change. The plugin follows the newest report; reports older than 5 s count as gone.

```json
{
  "source": "extension",
  "service": "netflix",
  "id": "82760641",
  "title": "Chainsmoker Cat",
  "episode": "E10 Episode 10",
  "position_ms": 52300,
  "duration_ms": 1494117,
  "paused": false,
  "rate": 1,
  "ad": false,
  "artwork_url": "https://...",
  "meta": {
    "show": "Chainsmoker Cat",
    "season": 1, "episode": 10, "episode_title": "Episode 10",
    "synopsis": "...", "rating": "MA 15+", "advisories": "Strong sex scenes, and nudity",
    "genres": ["Comedy"], "photosensitive": false,
    "artwork": ["https://.../story.webp", "https://.../box.webp"],
    "markers": [
      { "kind": "intro",   "start_ms": 52052,   "end_ms": 139973 },
      { "kind": "credits", "start_ms": 1329494, "end_ms": -1 }
    ]
  }
}
```

| Field | Meaning |
|---|---|
| `source` | `"extension"` |
| `service` | `netflix`, `prime`, `crunchyroll`, `disney`, `stan`, `binge`, `youtube`, `paramount`, `max` (HBO Max), `appletv` (else the site's host) |
| `id` | the service's title / episode ID (Netflix episode ID, Prime `amzn1.dv.gti...`, Crunchyroll `GE...ENUS`, ...); `""` if unknown |
| `title`, `episode` | names as the site shows them (used to match a cue file when there is no ID) |
| `position_ms`, `duration_ms` | playback position and length (clamped to 0..48 h) |
| `paused`, `rate`, `ad` | pause, speed (clamped 0.05..16), an ad playing (cues hold) |
| `artwork_url` | an https picture of the title (the page's), optional |
| `stopped` | `true`: nothing plays any more (the extension switched away) |
| `meta` | optional details from the service (all fields optional): |
| `meta.show`, `season`, `episode`, `episode_title` | shown on the Now Playing card |
| `meta.synopsis`, `rating`, `advisories`, `genres` | card and activity log; text is capped (synopsis 700, advisories 300, 8 genres) |
| `meta.photosensitive` | the service marks the title photosensitive (optional auto safety) |
| `meta.artwork` | up to 6 https pictures, best first (tried in order) |
| `meta.markers` | up to 12 marked parts: `kind` = `intro`, `recap`, `credits`, `preview`; `start_ms`; `end_ms` (`-1` = to the end); in stream time |

Answer `{ "ok": true }`. Bad or missing fields are ignored, not refused.

Cue files for streams and how they are matched: [browser extension README](../integrations/browser-extension/README.md#cue-files-for-streams).

---

## 2. Game link — OpenRGB SDK plugin packets

The mod is an OpenRGB SDK client (OpenRGB's `NetworkProtocol.h`): it connects to OpenRGB's SDK
server (started in OpenRGB's **SDK Server** tab, or with `--server`), sends
`REQUEST_PROTOCOL_VERSION` and `SET_CLIENT_NAME`, finds this plugin by name
(`OpenRGB 3D Spatial LED Control`) in `PLUGINMANAGER_GET_PLUGIN_LIST`, then sends
`PLUGINMANAGER_PLUGIN_SPECIFIC` packets with the plugin's index as the packet device id. OpenRGB
passes them to the plugin's `OnSDKCommand`. OpenRGB sends a reply (packet id
`PLUGINMANAGER_PLUGIN_SPECIFIC`, data: the uint32 plugin packet id, then the reply) only when
the plugin returns one. Plugin packet ids (`kSdk*` in
`engines/game/Game/RoomSampleFrameProtocol.h`, and `MovieSync::kSdkRequest`):

| Id | Data | Reply |
|---|---|---|
| 1 | one telemetry JSON object (below) | none |
| 2 | one Room Ambilight frame: `FrameHeader` + sparse LED texels | none |
| 3 | uint32: the config id the mod has (0 = none) | uint32 status: 0 off (draw no pictures), 1 unchanged, 2 followed by the config (`ConfigHeader` + LED texel indices) |
| 10 | Movie Sync request: `METHOD /path`, a newline, then the JSON body (if any) | always: uint32 HTTP-style status, then the JSON answer |
| 11 | GW poll: optional `uint32 known_revision` (`GameWrapperSdkProtocol`) | `GwGetFrameReplyHeader` (+ raw GW01 datagrams when status = frame) |
| 12 | GW push: concatenated raw GW01 datagrams (DeviceGrid / AmbxAux) | `GwPushFrameReply` (`status`, `frames_accepted`) |
| 13 | GW end: `GwEndSessionRequest` (the source name; empty = every source); its frames are dropped | `GwEndSessionReply` |

While no game effect is in the stack the plugin drops packets 1 and 2 and answers 3 with "off".

Packets **11–13** are the game-wrapper path (Chroma / amBX shims, `ambx_play`). Emitters push **12** into `GameLightingBridge::IngestFrame`; a game that closes sends **13**. USB Philips amBX / MadCatz Cyborg stay thin hardware drivers — Spatial remaps onto them; they are not a second software bus.

Packet 10 carries the same requests and answers as the HTTP Script API (§1), without the
web-page checks (only local SDK clients reach it). It is answered while a Movie Sync effect
runs with Script API on; otherwise **503** with an `error` saying so (**504** if Movie Sync
does not answer within a second). A plugin older than this answers nothing: the VLC module
sends `REQUEST_PROTOCOL_VERSION` right after it, and if that answer comes first it reports
the plugin as too old.

Telemetry JSON. Every message has:

```json
{ "version": 1, "type": "player_pose", "timestamp_ms": 1795789115857, "source": "minecraft-fabric" }
```

Messages with another `version`, or missing one of those fields, are ignored.

| `type` | Extra fields |
|---|---|
| `player_pose` | `x`, `y`, `z` (position), `fx`, `fy`, `fz` (forward), `ux`, `uy`, `uz` (up), optional `blocks_per_m` |
| `health_state` | `health`, `health_max`, `hp_per_heart`, optional `hearts`, `hearts_max`; `hunger`, `hunger_max`; `air`, `air_max`; `item_durability_valid`, `item_durability`, `item_durability_max` |
| `damage_event` | `amount`, `dir_x`, `dir_y`, `dir_z` (from the player's eyes to what hit them, in game axes; all 0 when nothing did, such as a fall) |

Room Ambilight config (plugin → mod, the 128-byte `ConfigHeader`; layout in
`engines/game/Game/RoomSampleFrameProtocol.h`): besides the room box, origin and scale it
carries `heading_offset_deg` (Facing) and, in the reserved bytes, the LED texel count
(reserved[0..3]), option bits (reserved[8..11], `kOptSixView` = 2), picture size
(reserved[24..27]) and read-back size (reserved[28..31]); reserved[4..7] and [12..23] are
unused. Each LED frame's header carries live stats in reserved[0..11]: game fps, pictures per
second, ms per picture ×100, picture size (uint16 each) and read-back KB/s (uint32).

Units, coordinate spaces and the Room Ambilight frame layout:
[SpatialMeasurement.md](SpatialMeasurement.md).

---

## 3. System media (no API)

Without the browser extension, Movie Sync also reads what the system says is playing:
Windows media controls (SMTC) and Linux MPRIS (D-Bus). Nothing to send; see
`engines/movie-sync/MovieSyncSystemMedia.cpp`.

