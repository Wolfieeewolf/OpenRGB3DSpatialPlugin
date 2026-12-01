# Movie Sync

Player codec for film-timed looks. Content is **not** bundled — install from
[OpenRGB3DSpatialPresets](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets)
into the plugin data root:

```text
movie-sync/
  catalog.json
  effects/<category>/*.action.json
  streams/            cue files for streaming services (Netflix, Prime Video, ...)
  vlc/
```

Sources: VLC (sidecar `Movie.movie_sync.json` next to the video), the browser extension in
[`integrations/browser-extension/`](../../integrations/browser-extension/) for streaming
services, and Windows media controls / Linux MPRIS (matched by title and length).

Authoring notes and the VLC helper live in that presets repo under `movie-sync/`.
