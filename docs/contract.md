# The contract: how apps share one loaded model

**Draft 0.1. Most of it is not built yet. The table in the [README](../README.md) says what works today.**

**Problem.** Ten apps that use the same speech model load it ten times. With a few of them, or with a game next to them,
the graphics card gets full. **Idea.** One small service per user loads each model once. Apps send it work over a local
web address. All apps ship the same program, but only one copy is installed and runs.

**Words.** *Service*: the program that holds the models. Any program that follows this page can be the service. *Job*:
one piece of sound to turn into text. *Hard link*: a second name for the same file, it uses no extra space.

## 1. Find it, start it

Everything is in one folder: `.modelkettle` in the user's home folder, on every system, or the folder in
`MODELKETTLE_HOME`. That one must also be inside the user's home folder: in other places another user can often write,
and could put a program there. (Not `AppData`: Windows gives Store apps a private copy of it.)

1. Read `service.json`. Only the user may read it. Both keys are new at each start. Broken JSON: read again.
   `{"contract":"0.1","version":"0.2.0","url":"http://127.0.0.1:PORT","key":"…","proof_key":"…"}`
2. **Check that it is the real service, before each request that sends the key.** Make a nonce: 32 random hex
   characters, new each time. Send `GET /v1/service?nonce=<nonce>` **without any key**. The answer is only
   `{"proof":"…"}`: the HMAC-SHA256, in lower case hex, of nonce + line break (`\n`) + `url`. Its key is the text of
   `proof_key`. Use the `url` from the file, never one from an answer. **Never send `proof_key`.** A wrong answer, or
   none in 1 second: send nothing more and start again at step 1.
3. No service after two tries: start `modelkettle` (Windows: `modelkettle.exe`) from the newest folder
   `versions/<x.y.z>/`, with no arguments. Then repeat steps 1 and 2 every 200 ms for up to 15 seconds. Only one service
   runs per folder: a second one ends by itself with code 0.
4. No program there, or your app ships a newer version that you tested: unpack your official ZIP to
   `versions/new-<random>/`. Check each file against the list `files.json` in it (name, size, SHA-256). Write all to the
   disk (flush), then rename the folder to `versions/<x.y.z>/`. If that one is there already, check its files. Replace
   it only when one is wrong or missing. Another build than the official one needs another `MODELKETTLE_HOME`.

**Turn off two things in your web library:** sending again by itself (OpenAI libraries: `maxRetries: 0`), because each
try needs a new step 2, and any proxy for this address. Else the sound can reach another program.

Example for step 2: with `proof_key` = `000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f`, nonce =
`00112233445566778899aabbccddeeff` and `url` = `http://127.0.0.1:50123`, the proof is
`6e00d8cfe1205e910996088254167ddff106b1ee525be0a561ec8bed16ac2ad0`.

**How to start it.** Detached, with no connected input or output, outside your job object (Windows) or service (Linux).
If it ends with your app anyway, nothing is lost: the next app starts it again.

**An app that runs as administrator or root never starts it and never writes in this folder.** Every program of the user
can change files there, and would get these rights. Such an app uses a running service, or lets Windows Explorer start
the program, or tells the user.

**How long it lives.** An app never stops the service. It ends when no model is loaded for 5 minutes. When a newer
version folder appears, it ends after 10 minutes without speech work, and the next start uses the new version. Only the
service deletes old version folders. It keeps the two newest and the one it runs from.

**A bad version.** *Lost* means: the service ended during your job, or a started program ended with an error or gave no
right proof in 15 seconds. After three losses of one version in 10 minutes, write the empty file `versions/<x.y.z>.bad`.
For 24 hours all apps and the service act as if this version is not there. If all are bad, take the newest.

## 2. Safety

- The service listens on `127.0.0.1` only and shares its port with no program. Each request needs `Authorization: Bearer
  <key>`, except step 2 above.
- It refuses requests with an `Origin` header (web pages) and with another `Host` than its own. So an Electron app calls
  it from its main process, not from a window.
- It never writes sound, text or word lists to a file or a log. An answer goes only to the connection that asked. There
  is no list of past jobs.
- It ignores engine settings from the environment, because they come from the app that started it.
- It ends at once when it has more rights than the user normally has ("Run as administrator", `sudo`).
- **Limits.** Another program of the same user can read the keys and use the service, and a bad one can pose as the
  service. On macOS this can give it sound that it may not record itself. Another user who is signed in can make the
  service slow or block it. They can get one job only when the service ends just between your step 2 and your job, and
  their program takes the port in that moment. A tool that records network traffic can also record this sound.

## 3. Name a model

`owner/repo@<commit, 40 characters>/<file>#sha256:<64 characters>`, for example
`cattworks/kiita-nano-gguf@3be067a8413ead612bc246ef5630f56d5fb7eeb8/kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf#sha256:93f372f3d15b8f0d6cfe92d31220ed8bf672ac1ac8b5fb45dc9517616dcbd491`

- Always the exact file, no short names. The service checks the SHA-256 before the first load, and again when the file
  changed. **It never uses another model instead.**
- Your app gets the file first, into `models--owner--repo/snapshots/<commit>/<file>` of the normal Hugging Face folder.
  The service looks in the folder that was set at its start (`HF_HUB_CACHE` or `HF_HOME`), and always in
  `.cache/huggingface/hub` in the home folder. If your folder is another one, put a hard link or a copy there.
- The service makes its own hard link and loads only that. (A copy, when the file is on another drive or outside the
  user's home folder.) It removes it when no app asked for the model for 30 days. It never changes the rights of the
  file: they belong to all names of the file, so also to yours.
- One loaded copy per SHA-256. A job loads the model by itself.
- A model stays loaded for 15 minutes after the last job or `prepare`. When the card is full, the model that was unused
  the longest goes first, never a working one.

`POST /v1/models/prepare` with `{"model":"…","priority":"live"}` says: a job comes soon. The answer comes at once:
`{"state":"loading"}`, `ready`, `missing` or `failed`. With `live` it also stops background work for 30 seconds. A
dictation app sends it when the key goes **down**, and again every 20 seconds while the key is held. (After 5 minutes
without a `live` job it no longer stops the background work of others.) To keep a model ready all day, send it without
`priority` every 10 minutes.

## 4. Speech to text

`POST /v1/audio/transcriptions`, the same form as the OpenAI route. Also send the header `X-App-Id`: a random ID, new at
each start of your app.

| Field | Meaning |
|---|---|
| `file` | WAV, 16,000 Hz, one channel, 16 bit, at most 30 seconds. Cut longer sound at pauses |
| `model` | See part 3 |
| `language` | For example `en`. Left out, or `auto`: automatic |
| `response_format` | `json` (default) or `verbose_json`, which adds the word times |
| `timestamp_granularities[]` | `word`, together with `verbose_json`. Word times come also without it |
| `priority` | `live`, `interactive` (default) or `background` |
| `transcript_mode` | `verbatim` (default, exact words) or `clean` |
| `hotwords` | Names and rare words to prefer, with commas |
| `strict_check` | `true`: the engine checks the text against the sound |

A field that is not in this table, or a setting that the model cannot do, gives error 400. **It is never ignored in
silence.** A setting changes nothing for other jobs.

```json
{"text":"Hello world.","language":"en","duration":1.4,
 "words":[{"word":"Hello","start":0.21,"end":0.52},{"word":"world.","start":0.60,"end":1.02}],
 "service":{"device":"vulkan","engine":"…","wait_ms":3,"run_ms":84}}
```

`device` is `vulkan`, `cuda`, `metal` or `cpu`. `language` is the one you asked for, or `auto`: some models do not say
which language they heard. With `strict_check` there is also `"suspect":true` or `false` in `service`. True means: the
text can be wrong or **empty**, also when someone spoke.

## 5. Order of jobs

| Priority | For | Example |
|---|---|---|
| `live` | A person waits for exactly this answer | Text of a dictation after key release |
| `interactive` | A person watches, a newer answer can replace it | Live captions, early drafts |
| `background` | Nobody waits | Saved text of a recording |

- A higher job **stops** a running lower one. The stopped job starts again later by itself. After two stops, only `live`
  can stop it, so it gets done.
- Same priority: apps take turns. At most 8 jobs of one app and 48 of all apps wait. A `live` job is never refused
  because lower jobs wait.
- **To stop your own job, close the connection.**
- A `background` job can wait for many minutes. Turn off the time limit of your web library (`fetch` in Node gives up
  after 5 minutes). While you wait, do step 2 of part 1 every 10 seconds. Two bad answers in a row: the connection is
  lost.
- Goal: in 19 of 20 cases, a running job delays a `live` job by at most 50 ms. **No promise while another program, such
  as a game or a render, fills the card.**

## 6. When something fails

The service picks the engine and the card, the same for all apps. If the card is missing, full, broken or much too slow,
**the same model** runs on the processor, and `device` says so. The service tries the card again later. The first use of
a card, or of a new driver, can take up to a minute. Until the card is ready, jobs run on the processor.

**Keep the sound until you have its text, whatever the error.** An empty text with `suspect` is not a text. Your app may
have its own backup engine. It does not need one.

Errors look like `{"error":{"code":"…","message":"…"}}`.

| Error | The app |
|---|---|
| 400 `unsupported`, 413 `too_long` | Fixes the request |
| 401 | Does part 1 again, once. A second 401 counts as no service |
| 409 `missing` (no file, or another SHA-256) | Gets the model file. Asks the user before a download. Still `missing`: stops and tells the user |
| 429 `too_many` | Waits for its own jobs, or 2 seconds |
| 500 `engine_failed` (card and processor failed on this sound), or any other error | Tries once more, then stops and tells the user |
| 503, no service, or connection lost | Does part 1 and sends again **at once**, then after 2, 10 and 30 seconds, then each minute. Tells the user after 10 seconds. **After four losses with the same sound: stops** |

## 7. Versions

`GET /v1/service` with the key gives `contract`, `version`, `max_seconds`, `device` and the loaded models. New versions
only add fields. An app ignores answer fields that it does not know. A change that breaks apps gets a new name for the
home folder, so old and new apps never meet. All timers count only while the computer is awake.

**Not in draft 0.1:** downloads by the service, text models, live streams, speech output, models with several files,
other computers, a home folder on a network drive. Apps in a strict sandbox (Mac App Store, Flatpak) may not reach the
folder.
