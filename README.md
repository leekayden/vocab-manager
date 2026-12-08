# vocabulary database

## Vocab Manager (C++ / Win32, znotes edition)

The desktop client now manages the vocabulary stored in your **znotes** account
through its REST API. There is no local database and no license key anymore —
instead you generate an **API key** in znotes:

1. Open znotes → **Settings → Account → API Keys**
2. Create a key with **Read vocabulary** (and optionally **Manage vocabulary**)
   access and copy it — it is shown only once.
3. Launch `VocabManager.exe`; on first run enter your znotes server URL and the
   API key (saved to `%APPDATA%\VocabManager\config.ini`).

The client uses these endpoints (all under `/api/mobile/`, authenticated with
`Authorization: Bearer <api key>`):

| Endpoint | Scope |
|---|---|
| `GET/POST /api/mobile/vocabulary`, `PATCH/DELETE /api/mobile/vocabulary/{id}` | `vocab:read` / `vocab:write` |
| `GET/POST /api/mobile/languages`, `PATCH/DELETE /api/mobile/languages/{id}` | `vocab:read` / `vocab:write` |
| `GET /api/mobile/dictionary?word=…` | `vocab:read` |

Word definitions are fetched through the znotes server so the app keeps working
on networks that block the upstream dictionary API.

## build

Requires Visual Studio with the "Desktop development with C++" workload.

```pwsh
.\build.bat
```

Output: `VocabManager.exe`.

The legacy Python/tkinter version is kept in `main.py` (and friends) for
reference; it talked directly to a MySQL database and is no longer the
supported client.
