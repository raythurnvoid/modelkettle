# The contract: how apps share one loaded model

**Draft 0.4. The table in the [README](../README.md) says what works today.**

**Problem.** Ten apps that use the same speech model load it ten times. Each copy takes about 630 MiB of the graphics
card (short: *card*). **Idea.** One small service per user loads each model once. Apps send it work over a local web
address. One app puts it on the computer, and all others use the same one.

**Words.** *Service*: the program that holds the models. *Job*: one piece of sound to turn into text.

## 1. Get it and connect

**The program is always at this path: `.modelkettle/modelkettle.exe` in the user's home folder.** This never changes. It is
the only copy that runs, and it belongs to no app.

**One app gets it** in its setup or when the user turns on the feature. An app that only uses an existing service
skips this and uses its own engine when the service is missing. The installing app takes the ZIP of one release (23 MB):
it downloads it from the address of this release, or brings it inside its own installer. Now that is
[0.3.1](https://github.com/raythurnvoid/modelkettle/releases/tag/v0.3.1). The app has the SHA-256 of this ZIP in its code.
Check it, unpack the ZIP into an empty temporary folder, run `modelkettle.exe connect` there, and delete the folder. `connect`
copies all that is in this folder to its place. Two calls at the same moment are safe. Then always use the fixed
path, including when a held connection ends. Running the unpacked copy again can install it again after removal.

- **The ZIP is only for the first install, or for a repair of the same version.** It never updates an existing install, also
  when it is newer: only the user's update in part 7 does that. An older ZIP does no harm, because `connect` uses the
  installed version.
- **Never do this with administrator rights,** also not from an installer that has them. Every program of the user can change
  the temporary folder, and would get these rights. Your app does it later, at its first start without them.
- An explicit setup or repair can reuse a working installation. If the program is missing or cannot start, the
  installing app can use its checked ZIP again. It cannot replace a different installed version.
- Never fetch a newer version on startup, after a failed connection or because the version is too old.
  Offer the user the update in part 7. Use your own engine or tell the user until a suitable version runs.
- When it was there before and is gone, the user removed it. Wait for the user to ask for it again.
- Without it, for example without internet, your app uses its own way or tells the user.
- **An app with administrator rights must not run the program at this path,** for the same reason. Wait for a start
  with normal rights.

Then:

1. **Run `modelkettle.exe connect`.** It finds the service of this user, or starts it. Run it once, before the first job,
   and again only when this page says so. It prints one line and ends:

   ```json
   {"contract":"0.4","version":"0.4.0","url":"http://127.0.0.1:50123","key":"…","proof_key":"…","pid":1234}
   ```

   `contract` is the number of this page. When it is lower than your app needs, do not send jobs: tell the user to update
   (part 7).

   Keep these values in memory only, never in a file or a log. They are new at each start of the service. The command
   can take up to 60 seconds. An exit code other than 0 means an error. The reason is on the error output, or in
   `log.txt` in the folder `.modelkettle` in the user's home folder. (`pid` is the number of the process. Do not end
   it.)
2. **Before each job, check that it is still the real service.** Make a nonce: 32 random hex characters, new each time.
   Send `GET <url>/v1/service?nonce=<nonce>` **without any key**. The answer is `{"proof":"…"}`: the HMAC-SHA256 of the
   nonce, in lower case hex. Its key is the text of `proof_key`. **Never send `proof_key`.** A wrong answer, or no
   complete one in 1 second: send nothing more and run step 1 again. After a right one, send the job at once, over the
   same connection. Close the connection yourself after the answer, and do not ask the service to do it
   (`Connection: close`). Else Windows keeps the port busy on the side of the service, and a later connection can fail.
3. **Turn off two things in your web library:** sending again by itself (OpenAI libraries: `maxRetries: 0`), because
   each try needs a new step 2, and any proxy for this address. Else the sound can reach another program.

Example for step 2: with `proof_key` = `000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f` and nonce =
`00112233445566778899aabbccddeeff`, the proof is `49917e774f6e84abe2716754d2e548790a4b5db4ed356ab83b65ec923ec23fa0`.

**What `connect` does, so that no app has to:**

- From another folder it copies its version to `.modelkettle/versions/<x.y.z>/` only for a first install. It can repair
  that same version. It never adds another version to an existing install. It starts
  the newest version that has done a job on this computer, or without one the newest version ready to start.
  A downloaded update must first pass the test in part 7, even after a restart. When a version does not
  start, it takes the next one. When the copy of its own version does not start and has a damaged or missing file, it
  makes a new copy. The program at the fixed path is the one that started last. (`MODELKETTLE_HOME` names another folder
  for a separate service, for example in tests. Use the full path of an empty folder that only this user can change.
  `remove` deletes `hub`, `versions` and `cuda` in it.)
- When an older service runs, your app gets that one at first. `version` says which one it is. A version the user
  already installed can take over after a minute without a job, or after a day (part 7).
- When a service does not answer for 35 seconds, it ends that one and starts a new one.
- The service belongs to no app. It goes on when your app ends, and it has the settings of the user, not those of your
  app. A model leaves the memory 15 minutes after its last job, or after the last app that held it (part 3). The service
  ends with the last model. No app can end it earlier.
- With administrator rights it only finds a running service and starts nothing, for the same reason.

## 2. Safety

- The service listens on `127.0.0.1` only and shares its port with no program. Each job needs `Authorization: Bearer
  <key>`. Only step 2 above works without it.
- It never writes sound, text or word lists to a file or a log. An answer goes only to the connection that asked.
- **Limits.** Another program of the same user can read the keys and use the service. Another user who is signed in can
  make the service slow, and with hundreds of open connections `connect` can take it for one that hangs. That user
  cannot get the sound of a job that comes over the connection of its proof. Over a second connection that can happen:
  the service ends between the two, and a program of that user takes the port in that moment.

## 3. Name a model

`owner/repo@<commit, 40 characters>/<file>#sha256:<64 characters>`, for example
`cattworks/kiita-nano-gguf@3be067a8413ead612bc246ef5630f56d5fb7eeb8/kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf#sha256:93f372f3d15b8f0d6cfe92d31220ed8bf672ac1ac8b5fb45dc9517616dcbd491`

- Always the exact file, no short names. The service checks the SHA-256 each time it loads the file. **It never uses
  another model instead.**
- Your app gets the file first, into the user's normal Hugging Face folder (`HF_HUB_CACHE`, `HF_HOME/hub` or
  `.cache/huggingface/hub`), as `models--owner--repo/snapshots/<commit>/<file>`. The two settings are those of the user,
  not of your app.
- **When a job gives 409 with `param` `model` and your app has the right file, put a hard link to it into `.modelkettle/hub`,** with the same
  folders below `hub`, and send the job again. The service looks there first, so a wrong file there hides the right one
  in the Hugging Face folder. (A hard link is a second name for the same file and uses no extra space. It must name the
  file itself, not a link.) When Windows refuses the link, for example on another drive or for a file in `C:\Program
  Files`, copy the file.
- Give it a new name there first, then rename it over the old one, so that other apps always find a file. When Windows
  refuses the rename, the service is still using the old file: delete the new name and send the job. When that gives 409
  too, do it all once more.
- When your app deletes or replaces its model file, delete the old name in `.modelkettle/hub` too, else the old file
  stays on the disk. When Windows refuses, the service still uses it: try again later. An app that still needs it gets
  409 and puts its own file there.
- One loaded copy per SHA-256 and `device` (part 4). So apps share a copy only when both are the same. The first job loads the model. To load it early, send a short silent sound, for example
  when the dictation key goes down.
- While a model is loaded, nobody can change its file, or delete the name that the service uses. If your app has another
  name of the same file, it can still delete that one, or rename a new file over it. For an update never write into the
  old file.
- Draft 0.4 loads only files of Kiita Nano. Do not name another model: it does not load, and each job gets 409.

### Keep a model loaded

For an app that must answer fast also after hours without a job, such as a dictation app. Other apps do not need it.

Send `GET <url>/v1/hold?device=gpu&model=<name>` with the key, after step 2 of part 1 and over the same connection. Encode the name
for a web address (`#` is `%23`). `device` is the same as in a job (part 4). **The answer does not end. The model stays loaded as long as the connection is open.**
When your app ends or crashes, the system closes the connection. After the last one the normal 15 minutes begin.

- The model loads at once, without a job. The answer has one line of JSON for each change of what the next job runs on:
  `{"device":"vulkan"}`, or `{"device":null}` while the model loads. **Leave out a line or a field that you do not know:** later
  versions can send other ones.
- Give the load time. It takes some seconds. The very first start of a card can take some minutes, because its driver
  prepares programs then. We measured 33 s with Vulkan on one card.
- **After a failure the line has `error`:** `{"device":null,"error":"The card has only 300 MiB of free memory.","code":"card_full"}`.
  `error` is a text for people. `code` says why the card did not load the model (part 6). Without `code` the processor
  did not load it, or the model was loaded and its program ended. The connection stays open, but the service does not try again by itself. The next job loads the
  model again. To load it without a job, close this connection and open a new one.
- **When the connection ends, the service is gone, or a newer version has taken its place (part 7).** Run `connect` and
  hold the model again: at once, then every 10 seconds.
- 400, 401 and 409 mean the same as for a job (part 6). 429: more than 32 connections hold a model.
- Turn off the time limit of your web library for this one. (`fetch` in Node ends it after 5 minutes.)
- To free the memory, close the connection.

### Share your CUDA files

**Only for an app that already has these four files on the computer,** from the release `b13146` of llama.cpp (Windows,
CUDA 12.4). All other apps do nothing: each card works without them. With them the service uses CUDA on an NVIDIA card,
which can be faster ([decision 8](decisions.md#8-vulkan-for-every-card-cuda-as-the-exception)). The service never
downloads them, because they take 1.39 GB.

| File in `.modelkettle/cuda/b13146/` | Bytes | SHA-256 |
|---|---|---|
| `ggml-cuda.dll` | 815,307,776 | `a12499bcf66134e4d6a71a0ab66ff59160d2033c929d77b59d762d837d83bf99` |
| `cublas64_12.dll` | 100,033,536 | `e40202fe4223c1cd2d2dce7beec59e1ed61c7801bd827309183be9b50e358f4c` |
| `cublasLt64_12.dll` | 473,551,360 | `2a896460bef60ed57ef32b0875812f355a6984e671d638bb632f5e8c1d7a831f` |
| `cudart64_12.dll` | 553,984 | `d28e42265da7462162a54da6b7a99ea4fa2caf8139d862bb500db875d0b32dfc` |

- When your app starts, before `connect`: for each name that is missing there, check the SHA-256 of your own file, then
  make a hard link to it under this name. When the name is there by now, another app was faster. When all four names are
  there, do nothing.
- First try the link under another name, and delete it again. When Windows refuses it, for example because the folder is
  on another drive, stop: do not copy the files. Without this try, your app reads 1.39 GB at each start for nothing.
- When one of your files is missing or wrong, share none and go on with `connect`.
- **Never write into one of these files.** For an update, put a new file in the place of the old one. Delete only the
  names in the folder of your own app, never those in `.modelkettle`. You can do both while the service uses the files.
- The service looks for the files each time it loads the model. It uses them only when all four are there. It removes a
  file with a wrong size, and one with a wrong SHA-256 after CUDA did not start.
- The files fit only this build of the service. A later version can name other ones.
- **Each app decides for itself if it shares its files, also an app for other people.** Three of the files belong to
  NVIDIA. Part 1.1.2 of its [terms](https://docs.nvidia.com/cuda/eula/index.html) (version 13.5) says: "The distributable
  portions of the SDK shall only be accessed by your application." Read word for word, this speaks against two programs
  that use one set of files. We are not lawyers, and nobody asked NVIDIA yet ([decision
  8](decisions.md#8-vulkan-for-every-card-cuda-as-the-exception)). When no app shares the files, the service uses Vulkan.

## 4. Speech to text

`POST /v1/audio/transcriptions`, the same form as the OpenAI route. **Open one new connection for each job: the proof
first (step 2 of part 1), then the job.** One that you keep for the next job can break just when you send. Some libraries
choose the connection by themselves, such as `fetch` in Node. They work too, with the small risk in part 2.

| Field | Meaning |
|---|---|
| `file` | WAV, 16,000 Hz, one channel, 16 bit, at most 30 seconds, sent as a file with a file name. Cut longer sound at pauses |
| `model` | See part 3 |
| `device` | `gpu` (default) or `cpu`. The model runs there and nowhere else (part 6) |
| `language` | `ar de el en es fr it ja ko nl pl pt vi` or `zh`. Left out, or `auto`: automatic |
| `response_format` | `verbose_json` gives the answer below. `json` (default) is the same without `words` |
| `timestamp_granularities[]` | `word`, only with `verbose_json`. You can leave it out: `verbose_json` always has word times |
| `priority` | `live`, `interactive` (default) or `background` |
| `transcript_mode` | `verbatim` (default, exact words) or `clean` |
| `hotwords` | Names and rare words to prefer, with commas or new lines, at most 256,000 bytes. Do not use `^`, the model reads it as a weight |
| `hotwords_mode` | `boost` (default): each word of the list gets a small plus. `checked`: the model writes the text a second time with the words that it seems to hear, and a word stays only when it fits the sound. This finds a little more names and takes longer. After 1 second the first text stays. Here only a new line ends a word, so a name can have a comma |
| `repair` | `true`: when the text repeats itself, the model writes it again in slower ways. That can take longer than the sound. `false` is the default, but a `background` job on the card always does it |

A field that is not in this table or comes two times, or a value that the model cannot do, gives error 400. **It is
never ignored in silence.** An empty value counts as left out, but not for `timestamp_granularities[]`. A setting
changes nothing for other jobs.

```json
{"text":"Hello world.","language":"en","duration":1.4,
 "words":[{"word":"Hello","start":0.21,"end":0.52},{"word":"world.","start":0.60,"end":1.02}],
 "service":{"device":"vulkan","suspect":false,"run_ms":84}}
```

`duration`, `start` and `end` are in seconds. `device` is `vulkan`, `cuda`, `metal` or `cpu`. `language` is the one you
asked for, or `auto`. `suspect` true means that the text can be wrong or empty, also when someone spoke. Then
`suspect_reason` says why: `repeats` (the text repeats itself) or `no_end` (the model did not stop by itself, so the end
can be missing). `run_ms` is how long the job ran, without the time it waited. When it was
stopped, only the last run counts.

## 5. Order of jobs

| Priority | For | Example |
|---|---|---|
| `live` | A person waits for exactly this answer | Text of a dictation after key release |
| `interactive` | A person watches, a newer answer can replace it | Live captions, early drafts |
| `background` | Nobody waits | Saved text of a recording |

- A higher job **stops** a running lower one. The stopped job starts again later by itself. After two stops, only `live`
  can stop it, so it gets done.
- With the same priority, the oldest job is next. So send only one or two `background` jobs at a time. Then the other
  apps get their turn.
- To stop your own job, close the connection. Do that with an early draft when the final job starts. Else the draft runs
  again after it.
- A `background` job can wait for many minutes. Give your web library a time limit of 24 hours. (`0` can mean "at once",
  as in the OpenAI library. `fetch` in Node gives up after 5 minutes, so use `node:http` there.)
- No time is promised: a game or a render on the same computer can make a dictation late, with an own copy of the model
  too.

## 6. When something fails

**The app chooses where the model runs, with `device`.** The service loads it there and nowhere else. It never changes the
device, and it never does a failed job again. The app gets the error and decides.

`gpu` is the first graphics card with room. A graphics unit inside the processor is left out. An NVIDIA card uses CUDA when
the four files are there at the moment of the load (part 3), else Vulkan. All other cards use Vulkan.

When the card does not load the model, all jobs that wait for it get 409 with `param` `device` and one of these:

| `code` | Meaning |
|---|---|
| `no_card` | The service found no graphics card that it can use |
| `card_full` | There is a card, but it has less than 1,024 MiB of free memory (1,536 MiB with CUDA) |
| `card_failed` | There is a card, but the model did not load on it: an error of the driver, a crash, or no end after 10 minutes |

```json
{"error":{"message":"The card has only 300 MiB of free memory.","param":"device","code":"card_full"}}
```

- Your program reads `code`. The message is for people and can change. With `cpu` there is no `code`.
- Each new job, and each app that begins to hold the model, tries the load once more.
- **To use the processor, send the job again with `cpu`.** That is a second copy of the model, in about 520 MiB of normal
  memory. Its text comes about 2 to 8 times later. It can have other words, because the processor calculates a little
  differently.
- The free memory comes from the driver of NVIDIA. For other cards Windows does not tell it. So a full one can load
  slowly, or give `card_failed`.

**Keep the sound until you have its text, whatever the error.** Tell the user when a `live` text is not there after 10
seconds, and go on waiting.

| What happens | What the app does |
|---|---|
| **The service is gone.** `connect` gives an error, the proof is wrong or missing, the connection is refused or lost, or status 401 or 503 | Runs `connect`, does step 2 and sends the sound again: at once, then every 10 seconds, until the text is there. When the job itself had a refused or lost connection two times with the same sound: stops |
| **Too many jobs wait.** 429 | Sends it again after 2 seconds |
| **The job does not fit.** 400: `param` names a field that this version does not know (an older one can run, see part 1), or a wrong value. 409 with `param` `model`: the model file is missing or is another file. 413: the sound is too long | Corrects it: leaves the field out, gets the file or replaces the wrong one (part 3), cuts the sound. Never sends the same again |
| **The device does not load the model.** 409 with `param` `device` | Decides: tells the user, sends it again later, or sends it with `cpu` |
| **The model ended in this job, or gave no answer in time.** 500 | Sends the same sound once more. This loads the model again. After a second 500 with this sound: stops |
| **Anything else** | Stops |

**"Stops" means:** keeps the sound, tells the user, and does not send it again by itself. The user can.

An empty text means that the model heard nobody. With `suspect` true, keep the sound. For `repeats`, send it once more
with `repair`. When the text is still suspect, show it with a mark.

Errors look as in the OpenAI API: `{"error":{"message":"…","param":"hotwords"}}`. `param` and `code` can be missing.

## 7. A newer version, and how to remove it

**Only update when the user asks.** An agent runs the installed `.modelkettle/modelkettle.exe update` as the user.
It prints the result without a prompt. In Windows, choose **Start > Update modelkettle** or double-click the installed
program and confirm. Declining makes no request. Both use the same command. No service needs to be running.

The command checks the latest release once. It checks the signature, version, ZIP size and SHA-256 before it installs
a newer version. Exit 0 means no newer release or a version installed for a safe switch. The message names the version.
Exit 2 means failure. The previous version stays. A failed test of a new version also leaves the old one running.
A second request checks the release again. It reuses a waiting version or installs a newer one. The service tests
the newest one first. If it fails, an earlier requested version can still take over after its own tests.
If the latest version worked before but lost its program file, a requested update can download it again.
The fallback keeps working until the repaired version passes the same tests. Without an older service to
run the tests, the command asks the user to run setup again, even if a newer release is available.

Normal use never checks the internet for releases. Old settings and check times have no effect. `updates` and
`updates off` report that automatic updates are off. They change nothing. `updates on` returns an error.

For release checks, `modelkettle.exe release-info` prints one JSON object. Its fields are `version` (the built
version), `feed` (the release address) and `key` (the public P-256 coordinates in hex, empty in a build without a key).
This command does not start the service, contact the internet or need a model.

**The old service keeps taking jobs during a change.** If the service was off, the old version starts first.
After a minute without a job it starts the new version next to itself. The new one must pass a silent test
job with each loaded model. Then it gets the address. The old one does the
jobs that it has, closes all connections that hold a model, and ends. Your app needs no code for this: it runs `connect`
as always when the service is gone, and finds the loaded model.

- While the new one loads, for some seconds, a job can take up to about a second longer. So the change waits for that
  minute. A job during the requested download counts too. The wait for a quiet minute lasts at most a day from
  installation, even if the service restarts.
- When the new version does not start, hangs, or cannot do the test job, the old one goes on. The new one is tried again
  a week later: the reason can be gone.
- When no model is loaded, there is nothing to test, and the new version takes over. Until its first good job, the older
  version starts first after a restart.
- When the card has no room for two copies, or the new version needs CUDA files that no app has shared yet, the old one goes
  on too. Without room, the new one does its test job on the processor. It tries again a day later. A restart can use it
  sooner.

The user removes "modelkettle" in the Windows list of installed apps. The service ends after the jobs that it has, or after
5 seconds, and the folder `.modelkettle` is deleted. The model files in the Hugging Face folder stay. Your app does not
remove it when it is removed itself: other apps can use it. It only deletes its own names in `.modelkettle/hub` (part 3).

The service keeps the current version and the best previous one for a restart. A download still waiting for its
tests cannot replace that backup. The service also deletes CUDA files of other builds when
no app has them any more.

## 8. Versions

New versions only add fields. An app ignores answer fields that it does not know. A change that breaks apps gets a new
folder name in place of `.modelkettle`, so old and new apps never meet.

**New in 0.4:** the app chooses the `device`, and the service never changes it. Before, the processor did a job when the card
could not. New are the `code` of an error and `error` in a held connection. `card_starts` is gone. This breaks what 0.3
promised, but no app used 0.3 yet, so the folder keeps its name. An app that needs 0.4 checks `contract` (part 1). A 0.3
service refuses a job with `device`, but not a held connection with it.

**New in 0.3:** one program for all apps at a fixed path, and a newer version that takes over while apps hold a model. An app
that knows only 0.2 goes on without a change.

**New in 0.2:** holding a model, `hotwords_mode`, `repair`, `suspect_reason`, lists of up to 256,000 bytes, and the CUDA
files of an app. An app that knows only 0.1 goes on without a change.

**Not in draft 0.4:** downloads by the service, text models, live streams, speech output, models with several files,
other computers. Apps in a strict sandbox (Mac App Store, Flatpak) may not reach the folder. [later.md](later.md) lists
the rules that we left out on purpose.
