# The contract: how apps share one loaded model

**Draft 0.1. Most of it is not built yet. The table in the [README](../README.md) says what works today.**

**Problem.** Ten apps that use the same speech model load it ten times. With a few of them, or with a game next to them,
the graphics card gets full. **Idea.** One small service per user loads each model once. Apps send it work over a local
web address. All apps ship the same program, but only one copy is installed and runs.

**Words.** *Service*: the program that holds the models. Any program that follows this page can be the service. *Job*:
one piece of sound to turn into text. *Hard link*: a second name for the same file, it uses no extra space.

## 1. Connect

Your app ships the official program folder (about 70 MB, 23 MB as a ZIP) with its own files and changes nothing in it,
also no signature.

1. **Run `modelkettle connect` from your copy** (Windows: `modelkettle.exe connect`). It finds the service of this user,
   or starts it. Then it prints one line and ends:

   ```json
   {"contract":"0.1","version":"0.2.0","url":"http://127.0.0.1:50123","key":"…","proof_key":"…"}
   ```

   Keep these values in memory only, never in a file or a log. They are new at each start of the service. The command
   can take up to 60 seconds. An exit code other than 0 means an error, see part 6.
2. **Before each request that sends the key, check that it is still the real service.** Make a nonce: 32 random hex
   characters, new each time. Send `GET <url>/v1/service?nonce=<nonce>` **without any key**. The answer is only
   `{"proof":"…"}`: the HMAC-SHA256 of the nonce, in lower case hex. Its key is the text of `proof_key`. **Never send
   `proof_key`.** A wrong answer, or no complete one in 1 second: send nothing more and run step 1 again.
3. **Turn off two things in your web library:** sending again by itself (OpenAI libraries: `maxRetries: 0`), because
   each try needs a new step 2, and any proxy for this address. Else the sound can reach another program.

Example for step 2: with `proof_key` = `000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f` and nonce =
`00112233445566778899aabbccddeeff`, the proof is `49917e774f6e84abe2716754d2e548790a4b5db4ed356ab83b65ec923ec23fa0`.

**What `connect` does, so that no app has to:**

- It copies its own version to `.modelkettle/versions/<x.y.z>/` in the user's home folder, when that version is missing
  or damaged. (While a service runs: only a newer one that is missing.) (`MODELKETTLE_HOME` names another folder, for an
  app that wants its own service. Not in `AppData`: Windows gives Store apps a private copy of it.)
- It starts the newest version that works. A version that crashed three times without a text in between is left out for
  24 hours, and the next older one is used. When all are left out, it takes the one whose last crash is the oldest. A
  service that gives no answer for about 40 seconds is ended first.
- It refuses when that folder is not really inside the home folder, also behind a link. In other places another user can
  often write, and could put a program there.
- It starts the service outside of your app, so the service goes on when your app ends. (When Windows does not allow
  this, it ends with your app, and the next `connect` starts it again.)
- Started with "Run as administrator", as root, or with UIAccess (a Windows right to control the windows of
  administrator programs), it only finds a running service. It starts nothing and writes nothing, because every program
  of the user can change files in that folder and would get these rights. **For the same reason, such an app removes
  line breaks and control characters from a text before it types it.**

**How long the service lives.** An app never stops it. It ends when no model is loaded for 5 minutes. The next `connect`
then starts the newest version.

## 2. Safety

- The service listens on `127.0.0.1` only and shares its port with no program. Each request needs `Authorization: Bearer
  <key>` and `X-App-Id`: a random ID, new at each start of your app. Only step 2 above needs none of them.
- It refuses requests with an `Origin` header (web pages) and with another `Host` than its own. So an Electron app calls
  it from its main process, not from a window.
- It never writes sound, text or word lists to a file or a log. An answer goes only to the connection that asked. There
  is no list of past jobs.
- It ignores engine settings from the environment, because they come from the app that started it.
- **Limits.** Another program of the same user can read the keys and use the service, and a bad one can pose as the
  service. On macOS this can give it sound that it may not record itself. Another user who is signed in can make the
  service slow or block it. They can get one job only when the service crashes just between your step 2 and your job.
  (Their program can already wait on the same port.) A tool that records network traffic can also record this sound.

## 3. Name a model

`owner/repo@<commit, 40 characters>/<file>#sha256:<64 characters>`, for example
`cattworks/kiita-nano-gguf@3be067a8413ead612bc246ef5630f56d5fb7eeb8/kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf#sha256:93f372f3d15b8f0d6cfe92d31220ed8bf672ac1ac8b5fb45dc9517616dcbd491`

- Always the exact file, no short names. Only letters, digits, `.`, `_` and `-` in each part, and no file in a
  subfolder. The service checks the SHA-256 before the first load, and again when the file changed. **It never uses
  another model instead.**
- Your app gets the file first, into `models--owner--repo/snapshots/<commit>/<file>` of the normal Hugging Face folder.
  The service looks in the folder that was set at its start (`HF_HUB_CACHE` or `HF_HOME`), and always in
  `.cache/huggingface/hub` in the home folder. If your folder is another one, put a hard link or a copy there.
- The service makes its own hard link and loads only that. (A copy, when the file is on another drive or outside the
  user's home folder.) It removes it when no app asked for the model for 30 days. It never changes the rights of the
  file: they belong to all names of the file, so also to yours.
- Draft 0.1 loads only files of Kiita Nano. Another file gives 500 `engine_failed`.
- One loaded copy per SHA-256. A job loads the model by itself.
- A model stays loaded for 15 minutes after the last job or `prepare`. When the card has no room for a second model,
  that one runs on the processor.

`POST /v1/models/prepare` with the multipart form fields `model` and `priority` says: a job comes soon. The answer comes
at once: `{"state":"loading"}`, `ready`, `missing` or `failed` (send the job anyway, it gives the reason). With `live`
it also stops background work for 30 seconds. A dictation app sends it when the key goes **down**, and again every 20
seconds while the key is held. (After 5 minutes without a `live` job it no longer stops the background work of others.)

## 4. Speech to text

`POST /v1/audio/transcriptions`, the same form as the OpenAI route.

| Field | Meaning |
|---|---|
| `file` | WAV, 16,000 Hz, one channel, 16 bit, at most 30 seconds. Cut longer sound at pauses |
| `model` | See part 3 |
| `language` | For example `en`. Left out, or `auto`: automatic |
| `response_format` | `verbose_json` gives the answer below. `json` (default) is the same without `words` |
| `timestamp_granularities[]` | `word`, together with `verbose_json`. Word times come also without it |
| `priority` | `live`, `interactive` (default) or `background` |
| `transcript_mode` | `verbatim` (default, exact words) or `clean` |
| `hotwords` | Names and rare words to prefer, with commas |

A field that is not in this table, or a setting that the model cannot do, gives error 400. **It is never ignored in
silence.** A setting changes nothing for other jobs.

```json
{"text":"Hello world.","language":"en","duration":1.4,
 "words":[{"word":"Hello","start":0.21,"end":0.52},{"word":"world.","start":0.60,"end":1.02}],
 "service":{"device":"vulkan","suspect":false,"wait_ms":3,"run_ms":84}}
```

`device` is `vulkan`, `cuda`, `metal` or `cpu`. `language` is the one you asked for, or `auto`: some models do not say
which language they heard. `suspect` true means: the text repeats itself or has no end. It can be wrong or empty, also
when someone spoke. `wait_ms` is the time until the job started, `run_ms` the time after that.

## 5. Order of jobs

| Priority | For | Example |
|---|---|---|
| `live` | A person waits for exactly this answer | Text of a dictation after key release |
| `interactive` | A person watches, a newer answer can replace it | Live captions, early drafts |
| `background` | Nobody waits | Saved text of a recording |

- A higher job **stops** a running lower one. The stopped job starts again later by itself. After two stops, only `live`
  can stop it, so it gets done.
- Same priority: apps take turns. At most 8 lower jobs of one app and 48 of all apps wait or run, and 8 `live` jobs of
  all apps. Send only one or two `background` jobs at a time, so that your own captions still find a place. Cut their
  sound into pieces of at most 15 seconds when the text stays as good: a dictation then waits less.
- **To stop your own job, close the connection.**
- **While you wait for a job, do step 2 of part 1 every 2 seconds, once for all your jobs.** Two bad answers in a row:
  the connection is lost, close it. When a `live` text is not there after 10 seconds, tell the user, also without an
  error, and go on waiting. A text that comes after that: show it, do not type it.
- A `background` job can wait for many minutes. Turn off the time limit of your web library (`fetch` in Node gives up
  after 5 minutes, so use `node:http` there). Your app needs no limit of its own: the service ends a job that hangs,
  after at most 3 minutes on the card and 3 on the processor, and then you get 500.
- Goal: in 19 of 20 cases, a running job delays a `live` job by at most 50 ms. **No promise while another program, such
  as a game or a render, fills the card.**

## 6. When something fails

The service picks the engine and the card, the same for all apps. If the card is missing, full, broken or much too slow,
**the same model** runs on the processor, and `device` says so. The service tries the card again later. The first use of
a card, or of a new driver, can take up to a minute. Until the card is ready, jobs run on the processor.

**Keep the sound until you have its text, whatever the error.** An empty text with `suspect` false means that the model
heard nobody. With `suspect` true, also when the text is not empty: show it with a mark, keep the sound and tell the
user. Do not send it again, the answer would be the same. Your app may have its own backup engine. It does not need one.

Errors look like `{"error":{"code":"…","message":"…"}}`, from the service and from `connect` (on its standard output).
With `unsupported` there is also `field`, for example `"field":"hotwords"`.

**"Leaves the sound" means:** keeps it, tells the user, and saves this with the sound, so that a restart of the app does
not send it again. The user can send it again with a click.

| Error | The app |
|---|---|
| Wrong proof, 401, 503 or no connection | Runs `connect` before each new try, one run for all its jobs. Tries **at once**, then after 2, 10 and 30 seconds, then each minute. Tells the user after 10 seconds |
| Connection lost after the sound was sent | The same, but sends one sound at a time until one has its text, and a sound that was lost once always alone. A `live` sound goes first: the app closes its own lower job for it, and this does not count as lost. **The same sound was lost two times: leaves it.** A lost caption is not sent again. Two lost captions in a row: no captions for one minute |
| `connect`: `elevated` (your app has too many rights and no service answers) or `failed`. Or the command does not start, or does not end in 60 seconds | Tells the user. Tries again each minute |
| 400 `unsupported` | Sends again without the `field` and leaves the field out from then on: an older version can run. Does this for each field. `file`, `model`, `priority` and `response_format` work in every version: for these it leaves the sound |
| 413 `too_long` or `too_large` | Cuts the sound to `max_seconds` (part 7) |
| 409 `missing` (no file, or another SHA-256) | Gets the model file. Asks the user before a download. Still `missing`: stops and tells the user |
| 429 `too_many` | Waits 2 seconds |
| 500 `engine_failed` (card and processor failed on this sound), or any other error | Tries once more, then leaves the sound |

## 7. Versions

`GET /v1/service` with the key and no nonce gives
`{"contract":"0.1","version":"0.2.0","max_seconds":30,"models":[{"model":"<full name>","device":"vulkan"}]}`. `models`
has only the loaded ones. New versions only add fields. An app ignores answer fields that it does not know. A change
that breaks apps gets a new name for the home folder, so old and new apps never meet. The same is true for the files in
that folder: an old `connect` must be able to start a new service. All timers of the service count only while the
computer is awake.

**Not in draft 0.1:** downloads by the service, text models, live streams, speech output, models with several files,
other computers, a home folder on a network drive. Apps in a strict sandbox (Mac App Store, Flatpak) may not reach the
folder.
