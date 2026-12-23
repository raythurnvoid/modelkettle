# The contract: how apps share one loaded model

**Draft 0.1. Nothing here is built yet, except the part "Speech to text" without its last three fields.**

**Problem.** Ten apps that use the same speech model load it ten times. The graphics card is full after a few.
**Idea.** One small service per user loads each model once. Apps send it work over a local web address. No app needs
its own engine.

**Words.** *Service*: the program that holds the models. Any program that follows this page can be the service.
*Job*: one request. *Hard link*: a second name for the same file, it uses no extra space.

## 1. Find it, start it

Everything is in one folder: `MODELKETTLE_HOME` if set, else `.modelkettle` in the user's home folder, on every
system. (Not `AppData`: Windows gives Store apps a private copy of it.) Only the user may write in this folder.

1. Read `service.json`. Only the user may read it:
   `{"contract":"0.1","url":"http://127.0.0.1:PORT","key":"…","proof_key":"…"}`. Both keys are new at each start.
2. **Check that it is the real service, before every job.** Send `GET /v1/service?nonce=<32 random hex characters>`
   **without any key**. The answer is only `{"proof":"…"}`: the HMAC-SHA256, in lower case hex, of nonce + line break +
   `url`. Its key is the text of `proof_key`. Use the `url` from the file, never one from an answer. **Never send
   `proof_key`.** A wrong answer, or none in 1 second: send nothing more and start again at step 1.
3. No service after two tries: start the program in the newest folder under `versions/` that has a main version you
   know. Then repeat steps 1 and 2 for up to 15 seconds.
4. No program, or your app brings a newer version that you tested: unpack it to a new folder with a random name, check
   the SHA-256 of each file, rename it to `versions/<x.y.z>/`. Never change a version folder. Put only official builds
   there. Another build needs another `MODELKETTLE_HOME`.

Example for step 2: with `proof_key` = `000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f`, nonce =
`00112233445566778899aabbccddeeff` and `url` = `http://127.0.0.1:50123`, the proof is
`6e00d8cfe1205e910996088254167ddff106b1ee525be0a561ec8bed16ac2ad0`.

**How to start it.** Detached, with no connected input or output, never as administrator or root, and outside your job
object (Windows) or service (Linux). If it ends with your app anyway, nothing is lost: the next app starts it again.

**How long it lives.** An app never stops the service. It ends when no model is loaded for 5 minutes. When a newer
version folder appears, it ends after 10 minutes without speech work, and the next start uses the new version. Only the
service deletes old version folders. It keeps the two newest and the one it runs from.

**A bad version.** When the service is lost three times in 10 minutes, start the next older version for that day.

## 2. Safety

- The service listens on `127.0.0.1` only and shares its port with no program. Each request needs
  `Authorization: Bearer <key>`, except step 2 above.
- It refuses requests with an `Origin` header (web pages) and with another `Host` than its own. So an Electron app
  calls it from its main process, not from a window.
- It never writes sound, text or word lists to a file or a log. An answer goes only to the connection that asked. There
  is no list of past jobs.
- It ignores engine settings from the environment, because they come from the app that started it.
- It ends at once when it has more rights than the user normally has ("Run as administrator", `sudo`).
- **Limits:** another program of the same user can read the keys and use the service. A bad program of the same user
  can pose as the service. On macOS this can give it sound that it may not record itself.

## 3. Name a model

`owner/repo@<commit, 40 characters>/<file>#sha256:<64 characters>`

- Always the exact file, no short names. The service checks the SHA-256 before the first load, and again when the file
  changed. **It never uses another model instead.**
- Your app puts the file in the normal Hugging Face folder first: `models--owner--repo/snapshots/<commit>/<file>` in
  `HF_HUB_CACHE`, else in `HF_HOME/hub`, else in `.cache/huggingface/hub` in the home folder. The service adds its own
  hard link (on another drive: its own copy) and loads only that. It removes it when no app asked for the model for 30
  days. It never changes the rights of the file: they belong to all names of the file, so also to yours.
- One loaded copy per SHA-256. A job loads the model by itself.
- A model stays loaded for 15 minutes after the last job or `prepare`. When the card is full, the model that was unused
  the longest goes first, never a working one.

`POST /v1/models/prepare` with `{"model":"…","priority":"live"}` says: a job comes soon. The answer comes at once:
`{"state":"loading"}`, `ready`, `missing` or `failed`. With `live` it also stops background work for 30 seconds. A
dictation app sends it when the key goes **down**, and again every 20 seconds while the key is held. To keep a model
ready all day, send it without `priority` every 10 minutes.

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
| `hotwords` | Names and rare words to prefer, with commas. *Not built yet* |
| `strict_check` | `true`: the engine checks the text against the sound. *Not built yet* |

A setting that the model cannot do gives error 400. **It is never ignored in silence.** It changes nothing for other
jobs.

```json
{"text":"Hello world.","language":"en","duration":1.4,
 "words":[{"word":"Hello","start":0.21,"end":0.52},{"word":"world.","start":0.60,"end":1.02}],
 "service":{"device":"vulkan","engine":"…","wait_ms":3,"run_ms":84,"suspect":false}}
```

`device` is `vulkan`, `cuda`, `metal` or `cpu`. `language` is the one you asked for, or `auto`: some models do not say
which language they heard. `suspect` is true when the strict check failed. The text can then be wrong or **empty**, also
when someone spoke. (The part `service` is *not built yet*. Today the header `X-Speech-Device` names the device.)

## 5. Order of jobs

| Priority | For | Example |
|---|---|---|
| `live` | A person waits for exactly this answer | Text of a dictation after key release |
| `interactive` | A person watches, a newer answer can replace it | Live captions, early drafts |
| `background` | Nobody waits | Saved text of a recording |

- A higher job **stops** a running lower one. The stopped job starts again later by itself. After two stops, only `live`
  can stop it, so it gets done.
- Same priority: apps take turns. At most 8 jobs of one app and 48 of all apps wait.
- **To stop your own job, close the connection.**
- Goal: in 19 of 20 cases, a running job delays a `live` job by at most 50 ms. **No promise while another program, such
  as a game or a render, fills the card.**

## 6. When something fails

The service picks the engine and the card, the same for all apps. If the card is missing, full, broken or much too slow,
**the same model** runs on the processor, and `device` says so. The service tries the card again later. The first use of
a card, or of a new driver, can take up to a minute. Until the card is ready, jobs run on the processor.

Errors look like `{"error":{"code":"…","message":"…"}}`.

| Error | The app |
|---|---|
| 400 `unsupported`, 413 `too_long` | Fixes the request |
| 401 | Reads `service.json` again |
| 409 `missing` | Gets the model file. Asks the user before a download |
| 429 `too_many` | Waits for its own jobs, or 2 seconds |
| 500 `engine_failed` (card and processor failed on this sound) | Tries once more, then stops and tells the user |
| No service, or connection lost | Keeps the user's data. Does part 1 and sends again **at once**, then after 2, 10 and 30 seconds, then each minute |

An app must never lose the user's work because the service is away. It may have its own backup engine. It does not need
one.

## 7. Versions

`GET /v1/service` with the key gives `contract`, `version`, `max_seconds`, `device` and the loaded models. New versions
only add fields. Ignore fields you do not know. All timers count only while the computer is awake.

**Not in draft 0.1:** downloads by the service, text models, live streams, speech output, models with several files,
other computers, a home folder on a network drive. Apps in a strict sandbox (Mac App Store, Flatpak) may not reach the
folder.
