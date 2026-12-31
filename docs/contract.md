# The contract: how apps share one loaded model

**Contract 0.5. The table in the [README](../README.md) says what works today.**

**Problem.** Ten apps that use the same speech model load it ten times. Each copy takes about 630 MiB of the graphics
card (short: *card*). **Idea.** One small service per user loads each model once. Apps send it work over a local web
address. One app puts it on the computer, and all others use the same one.

**Words.** *Service*: the program that holds the models. *Job*: one piece of sound to turn into text, or one question to a
text model (an LLM, part 9).

## 1. Get it and connect

**The program is always at this path: `.modelkettle/modelkettle.exe` in the user's home folder.** This never changes. It is
the only copy that runs, and it belongs to no app.

**One app gets it** in its setup or when the user turns on the feature. An app that only uses an existing service
skips this and uses its own engine when the service is missing. The installing app downloads the ZIP of one release
or brings it inside its own installer. For [0.5.0](https://github.com/raythurnvoid/modelkettle/releases/tag/v0.5.0)
it is about 35 MB. The app has the SHA-256 of this ZIP in its code.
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
   {"contract":"0.5","version":"0.5.0","url":"http://127.0.0.1:50123","key":"…","proof_key":"…","pid":1234}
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
  `remove` deletes `hub`, `versions` and `cuda` in it. Only versions before 0.4 used `cuda`.)
- When an older service runs, your app gets that one at first. `version` says which one it is. A version the user
  already installed can take over when it has passed its tests with a loaded model (part 7).
- When a service does not answer for 35 seconds, it ends that one and starts a new one.
- The service belongs to no app. It goes on when your app ends, and it has the settings of the user, not those of your
  app. A model leaves the memory 30 seconds after its last job, or after the last app that held it (part 3). The service
  ends when it has no model, but not in its first 15 minutes. No app can end it earlier.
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
- One card copy per SHA-256, shared by apps that agree on the card library (part 6). A processor copy is separate.
  The first job loads the model. To load it early, send a short silent sound, for example
  when the dictation key goes down.
- While a model is loaded, nobody can change its file, or delete the name that the service uses. If your app has another
  name of the same file, it can still delete that one, or rename a new file over it. For an update never write into the
  old file.
- For speech, 0.5 loads only files of Kiita Nano. Do not name another model there: it does not load, and each job gets 409.
  Part 9 has the text models.

### Keep a model loaded

For an app that must answer fast also after hours without a job, such as a dictation app, and for each app that sends more than
one job. Without it the model leaves after 30 seconds without a job, and the next job loads it again.

Send `GET <url>/v1/hold?device=gpu&model=<name>` with the key, after step 2 of part 1 and over the same connection. Encode the name
for a web address (`#` is `%23`). `device` is the same as in a job (part 4). A text model also needs `kind=text` (part 9). **The answer does not end. The model stays loaded as long as the connection is open.**
When your app ends or crashes, the system closes the connection. After the last one the normal 30 seconds begin. So a short
break, for example a restart of your app, costs no new load.

- **The first line comes at once and tells the true state.** The model is loaded: `{"hold":"5f0c…","device":"cuda"}`. It loads now, or waits for room on
  the card or for the end of an old program: `{"hold":"5f0c…","device":null}`. Each time the service loads a model, it checks the SHA-256 of the file before
  this line. That took 0.4 to 0.8 s for Kiita Nano and about 4 s for a file of 3 GB (one laptop, files read before, 31 December 2026). `hold` is the ID of this connection. You need it only for "I am done" below.
- The model loads at once, without a job. The answer has one line of JSON for each change of what the next job runs on:
  `{"device":"vulkan"}`, `{"device":"cuda"}`, `{"device":"cpu"}` or `{"device":null}` while the model loads. **Leave out a line or a field that you do not know:** later
  versions can send other ones.
- Give the load time. It takes some seconds. The very first start of a card can take some minutes, because its driver
  prepares programs then. We measured 33 s with Vulkan and 165 s with CUDA on one card.
- **After a failure the line has `error`:** `{"device":null,"error":"The card has only 300 MiB of free memory.","code":"card_full"}`.
  `error` is a text for people. `code` says why the card did not load the model (part 6). Without `code` the processor
  did not load it, or the model was loaded and its program ended. The connection stays open. The service waits for
  a new job or hold. To retry a failed CUDA load while a hold is open, ask for `cuda` (part 6).
- **When the connection ends, the service is gone, or a newer version has taken its place (part 7).** Run `connect` and
  hold the model again: at once, then every 10 seconds.
- 400, 401 and 409 mean the same as for a job (part 6). 429: more than 32 connections hold a model.
- Turn off the time limit of your web library for this one. (`fetch` in Node ends it after 5 minutes.)
- **"I am done, unload it":** send `DELETE <url>/v1/hold?id=<hold>` with the key, after step 2 of part 1 and over the same new connection.
  This ends only your own hold, and its connection closes. When no other app holds or uses the model, it leaves the memory now, and
  the answer is `{"unloaded":true}`. It comes after the memory is free. Else the model stays for the others: `{"unloaded":false}`. 404: this
  hold has ended already. The ID works once. No app can end the hold of another app with a name of the model.
- Without `DELETE`, close the connection. The model leaves 30 seconds later when nobody else uses it. While a newer version waits for its test, it can stay
  longer (part 7).

## 4. Speech to text

`POST /v1/audio/transcriptions`, the same form as the OpenAI route. **Open one new connection for each job: the proof
first (step 2 of part 1), then the job.** One that you keep for the next job can break just when you send. Some libraries
choose the connection by themselves, such as `fetch` in Node. They work too, with the small risk in part 2.

| Field | Meaning |
|---|---|
| `file` | WAV, 16,000 Hz, one channel, 16 bit, at most 30 seconds, sent as a file with a file name. Cut longer sound at pauses |
| `model` | See part 3 |
| `device` | `gpu` (default), `vulkan`, `cuda` or `cpu`. Use the same value for the hold (part 6) |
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

`gpu` accepts either card library. It joins the worker for this model, even while it loads. With no worker it
starts Vulkan. `vulkan` and `cuda` each require that exact library. Each uses the first supported card with room.
A graphics unit inside the processor is left out.

While a model loads, has jobs or has a hold, asking for the other library gives 409 with `param` `device` on
either route. The code is `cuda_in_use` or `vulkan_in_use`. Wait or ask for the library in the code.
If a failed CUDA hold is still open, `gpu` also gets `cuda_in_use`. Only `cuda` retries that load.
After the last hold and job end, `gpu` starts Vulkan if CUDA failed.
Close your hold before changing libraries, even after a load error. Allow time for the service to see the close.
Once idle, the old worker ends before the new one starts. A first request can take time again.

When the card does not load the model, all jobs that wait for it get 409 with `param` `device` and one of these:

| `code` | Meaning |
|---|---|
| `cuda_files` | The optional CUDA files are missing or wrong. Check the files or request `vulkan` |
| `no_card` | The service found no card it can use with that library |
| `card_full` | There is a card, but it has less than 1,024 MiB free for Vulkan or 1,536 MiB for CUDA. For a text model see part 9. Also a model that ran before can get it, when another program took the room in the meantime |
| `card_failed` | There is a card, but the model did not load on it: an error of the driver, a crash, or no end after 10 minutes |

```json
{"error":{"message":"The card has only 300 MiB of free memory.","param":"device","code":"card_full"}}
```

- Your program reads `code`. The message is for people and can change. With `cpu` there is no `code`.
- Before it says `card_full`, the service ends loaded models that nobody holds or uses, and tries once more. A model that an
  app holds always stays.
- A new job or hold can retry the load. A conflict with another library returns the code above without loading.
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
| **Too many jobs wait.** 429: 48 jobs run or wait. Speech and text jobs count separately | Sends it again after 2 seconds |
| **The job does not fit.** 400: `param` names a field that this version does not know (an older one can run, see part 1), or a wrong value. 409 with `param` `model`: the model file is missing or is another file. 413: the sound is too long | Corrects it: leaves the field out, gets the file or replaces the wrong one (part 3), cuts the sound. Never sends the same again |
| **The device is unavailable.** 409 with `param` `device` | Reads the code and decides whether to wait or choose another device |
| **The model ended in this job, or gave no answer in time.** 500 | Sends the same sound once more. This loads the model again. After a second 500 with this sound: stops |
| **Anything else** | Stops |

**"Stops" means:** keeps the sound, tells the user, and does not send it again by itself. The user can.

An empty text means that the model heard nobody. With `suspect` true, keep the sound. For `repeats`, send it once more
with `repair`. When the text is still suspect, show it with a mark.

Errors look as in the OpenAI API: `{"error":{"message":"…","param":"hotwords"}}`. `param` and `code` can be missing.

### Optional CUDA files on Windows

Only `cuda` needs these files to start. They are from the Windows x64 CUDA 12.4 archives of llama.cpp b13146.
The ZIP of modelkettle has none of them. There is no automatic download. Where permitted, an app may copy its
checked files into the folder below after installation. Use plain copies. Do not link another program's files
or use the old shared folder. Prepare the copies outside the folder and never replace files already there.

The folder `.modelkettle/versions/cuda-b13146` must hold just these four regular files. The worker checks
their sizes and SHA-256 before loading them. It keeps them open while it runs. The folder goes with `remove`.

| File | Bytes | SHA-256 |
|---|---:|---|
| ggml-cuda.dll | 815307776 | `a12499bcf66134e4d6a71a0ab66ff59160d2033c929d77b59d762d837d83bf99` |
| cublas64_12.dll | 100033536 | `e40202fe4223c1cd2d2dce7beec59e1ed61c7801bd827309183be9b50e358f4c` |
| cublasLt64_12.dll | 473551360 | `2a896460bef60ed57ef32b0875812f355a6984e671d638bb632f5e8c1d7a831f` |
| cudart64_12.dll | 553984 | `d28e42265da7462162a54da6b7a99ea4fa2caf8139d862bb500db875d0b32dfc` |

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
It starts the new version next to itself when a model is loaded and nobody works: after a minute without a job of any app. When the 30 seconds
of a model are over (part 3), 30 seconds without a job of any app are enough. Such a model stays until the test is done, or until another model needs its room. The new one must pass a silent test job with each
loaded speech model, and a job of one word with each loaded text model (part 9). Then it gets the address. The old one does the
jobs that it has, closes all connections that hold a model, and ends. Your app needs no code for this: it runs `connect`
as always when the service is gone, and finds the loaded model. The 30 seconds of each model begin again when the new version gets the
address, so there is time to hold it again.

- While the new one loads, for some seconds, a job can take up to about a second longer. So the change waits for a quiet
  moment. A job during the requested download counts too. This wait lasts at most a day from
  installation, even if the service restarts. After that the change begins as soon as a model is loaded.
- When the new version does not start, hangs, or cannot do the test job, the old one goes on. The new one is tried again
  a week later: the reason can be gone.
- When Windows cannot put the new program at the fixed path, the old service keeps its address. It tries the switch
  again a day later. A restart can try sooner. If the new service takes the path and then fails to answer, the old
  service takes the path back. If Windows blocks that too, the old service still answers and logs the error.
  With no service running, a blocked path can make `connect` fail. Try again after the file is free.
- **No version takes over without a test.** When no model is loaded, the new version waits for the next one, however long that takes. This is also so
  after a day, after a restart, and when `DELETE` unloads the last model: it leaves at once, and the next one that loads does the test.
- The new version is tested only with the models that are loaded. With only a text model, that model must load and write a word. Its speech is not
  tested then.
- **When speech does not work after that, the older version comes back at the next restart.** "Does not work" means that a speech model
  that we have tested (the one in part 3) gives `card_failed`, or its program ended. A full card, a missing card or file, and any other model file
  do not count. So a wrong or damaged file of one app takes nothing away from the others. A text model never counts. Until the restart
  each speech job gives an error (part 6), and text jobs go on. The newer version is tried again a week later. One good
  speech job, or one in the test, ends this rule for good, so a bad sound later changes nothing. When a bad sound is the very first
  one, the next good sound takes the decision back. Without an older version, this one still starts.
- One exception: a model does not load here, or its program ended, and more room on the card would not help. Then the new version can be
  the repair, and takes over without a test. Until its first good job, the older version starts first after a restart.
- When the card has no room for two copies of a speech model or the new version lacks the CUDA files for a loaded CUDA model,
  the old one goes on too. The new one does its test job on the processor. It tries again a day later. A restart can use it
  sooner.

The user removes "modelkettle" in the Windows list of installed apps. The service ends after the jobs that it has, or after
5 seconds, and the folder `.modelkettle` is deleted. The model files in the Hugging Face folder stay. Your app does not
remove it when it is removed itself: other apps can use it. It only deletes its own names in `.modelkettle/hub` (part 3).

The service keeps the current version and the best previous one for a restart. A download still waiting for its tests
cannot replace that backup. The service also deletes the folder `cuda` of versions before 0.4. The files in the folders
of the apps stay.

## 8. Versions

New versions only add fields. An app ignores answer fields that it does not know. A change that breaks apps gets a new
folder name in place of `.modelkettle`, so old and new apps never meet.

**New in 0.5:** text models (part 9), `kind`, the `hold` ID and `DELETE /v1/hold`. A model without a job and without a hold leaves after 30
seconds, before it was 15 minutes. For speech nothing else changes, and an app that knows only 0.4 goes on without a change. An app
that needs text models checks `contract` (part 1): a 0.4 service ignores `kind` in a hold.

**New in 0.4:** the app chooses the `device`, and the service never changes it. Before, the processor did a job when the
card could not. New are the `code` of an error and `error` in a held connection. `card_starts` is gone. This breaks what 0.3
promised, but no app used 0.3 yet, so the folder keeps its name. CUDA is optional and requires separate files.
An app that needs 0.4 checks `contract` (part 1). A 0.3 service refuses a job with `device`, but not a held
connection with it.

**New in 0.3:** one program for all apps at a fixed path, and a newer version that takes over while apps hold a model. An app
that knows only 0.2 goes on without a change.

**New in 0.2:** holding a model, `hotwords_mode`, `repair`, `suspect_reason`, lists of up to 256,000 bytes, and the CUDA
files of an app. An app that knows only 0.1 goes on without a change.

**Not in 0.5:** downloads by the service, live streams of sound, speech output, pictures, tool calls, models with several files,
other computers. Apps in a strict sandbox (Mac App Store, Flatpak) may not reach the folder. [later.md](later.md) lists
the rules that we left out on purpose.

## 9. Text models (LLMs)

**The model** is one GGUF file with a chat template, for example Gemma. Its name has the form of part 3, and your app gets the file. A model in
several files (`-00001-of-00003`) does not work. The engine is `llama-server` of llama.cpp b13146. The [README](../README.md) names the
models that we tried. Another one can work, or give `card_failed`.

**All apps share one loaded copy,** also when they send different prompts and settings. No app gets the text of another one.

**Hold it** as in part 3, with `kind=text`: `GET <url>/v1/hold?kind=text&device=cuda&model=<name>`.

**Send a job:** `POST /v1/chat/completions`, the JSON of the OpenAI route. One new connection for each job, with the proof first, as in part 4.

```json
{"model":"owner/repo@…/file.gguf#sha256:…","device":"cuda","priority":"live",
 "messages":[{"role":"system","content":"You fix typing errors."},{"role":"user","content":"helo world"}],
 "temperature":0,"max_tokens":100,"reasoning_effort":"none"}
```

| Field | Meaning |
|---|---|
| `model`, `device`, `priority` | As in part 4 |
| `messages` | `role` is `system`, `user` or `assistant`. `content` is a text |
| `max_tokens` | The longest answer. Left out: until the context is full |
| `temperature`, `top_p`, `top_k`, `min_p`, `seed`, `stop` | As in llama.cpp. `temperature` is 0 to 2, and `stop` is a text or up to 4 of them. Left out: the default of llama.cpp or of the model file |
| `response_format` | `{"type":"text"}`, `{"type":"json_object"}` or `{"type":"json_schema","json_schema":{"schema":{…}}}`, also with `name` and `strict` |
| `reasoning_effort` | Only `none`: a model that can think answers at once. Left out: the model decides, and its thoughts come as `reasoning_content` |
| `stream` | `true`: the answer comes in pieces, as in the OpenAI route |

Any other field, a wrong value or a request over 1 MiB gives 400. **It is never ignored in silence.**

```json
{"id":"job-7","object":"chat.completion","created":1798650000,"model":"owner/repo@…",
 "choices":[{"index":0,"message":{"role":"assistant","content":"Hello world."},"finish_reason":"stop"}],
 "usage":{"prompt_tokens":31,"completion_tokens":4,"total_tokens":35},
 "service":{"device":"cuda","run_ms":120}}
```

- **`finish_reason` `length` means that the answer is cut:** `max_tokens` was too small, or the context was full. Do not use such an answer as a whole one.
- **The context is 8,192 tokens, the same for all apps:** the messages and the answer of a job together. When the messages alone do not fit, you get 400
  with `param` `messages` and `code` `context_full`. The service never cuts them.
- **The guessing of words is always on, for all apps.** The model checks each guess, so the text stays the same. A text that repeats much of its input,
  such as a cleaned dictation, comes about twice as fast. Free writing is 14 to 20% slower (Gemma 4 E2B, RTX 2060). A job can't turn it off.
- **With `stream`** the status comes with the first text. So an error before it has its normal status. An error after it is one last event
  `data: {"error":{…}}`, without `data: [DONE]`. The event with `finish_reason` also has `usage` and `service`.
- The model is chosen by the exact file. The same request can still give slightly different words, also with `temperature` 0.

**Order of jobs.** Part 5 counts here too, for each model. A stopped job starts again later by itself. But when a `stream` has already sent
text, it ends with `code` `stopped`, and your app sends the job again. A higher job can wait up to about 0.3 s for a job that it stops.
Speech and text models work at the same time and never stop each other. Only their loads on the card go one after the other, so a speech model can wait
some seconds while a text model loads. An app that needs both holds its speech model first.

**Read a long prompt early.** The engine can reuse the start of a recent prompt, even part of the last message. It may read some of it again.
If an earlier word changes, expect it to read from that change or an earlier point. An app can send long rules with `max_tokens` 1 when the
dictation key goes down. **Use the same priority for this job and for the real one.** Then the real one waits for the early read to finish.
A higher priority would stop it. A hold keeps the model in memory. Other apps can still push out saved prompts. That costs only time.

**The card.** A text model loads when it fits on the card itself. Else you get `card_full`. Gemma 4 E2B (Q4_K_M) needs 1,783 MiB of free memory before the load. The
service keeps no room for a speech model and never chooses which model is worth its memory: that is for the apps. Text models use the same optional
CUDA files as speech (part 6). With `cpu` nothing is on the card.

**Text on Vulkan is unproven.** We lost two connections during the first start on an RTX 2060. We do not know why.
Later starts with the driver's cache do not test that case.

- **A held model never leaves for another one.** So when a text model or another program has filled the card, a speech job or hold gets `card_full` until there
  is room again. An app that must always have its speech model holds it.
- On a card that is not from NVIDIA, the number comes from Vulkan and can be wrong. When Vulkan has no number, all memory of the card counts as free. So on a
  full card a text model can load slowly or give `card_failed`.

**When something fails,** part 6 counts here too, with `messages` in place of the sound. A job whose model ended gets 500 and is never done again by the service.
A hold gets a new line with `{"device":null}` when the service loads the model again. It does this sometimes by itself, after 300 jobs and
5 minutes without one.

**During an update** (part 7) the old service first ends its text models, after the job that runs, because a card often has no room for two copies. The new
version loads each one and must write one word. New text jobs wait some seconds. Then they get 503: run `connect` and send them again. When the update
fails or takes over a minute, the old service loads the model again and does them. When the card has no room for a text model in this moment, its test is left out.
When nothing else was tested, the new version tries again a day later.
