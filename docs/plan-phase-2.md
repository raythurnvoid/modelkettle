# Plan for phase 2: the shared service

**Goal.** Two programs on one Windows computer use one loaded model by the rules of [contract.md](contract.md), and
tests 1 to 8 below pass. No downloads by the service, no ZIP, no installer, no other system. Those come in phase 3.

**For the builder.** Read `AGENTS.md`, the contract and `decisions.md` first. Start point: the program works for one app
that starts it. The code to grow is `service/engine.cpp` (order of jobs, workers), `service/main.cpp` (web address) and
`engines/crispasr/worker.cpp` (the model). One builder does the parts in the order A, G, B, C, D, E, F. Each part ends
with its tests and one commit. New system code is for Windows only. The Linux build stops working until phase 3, and the
README says so.

**First result, before any new code.** Test 3 ran with today's program ([decision
7](decisions.md#7-three-priorities-and-a-stop-inside-a-piece) has the table). Next to captions it passed: 40 of 40. Next
to saved sound in pieces of 30 s it **did not pass**: two times 37 of 40, and the pass line was 38. With pieces of 15 s
it passed: 40 of 40, once. So part G comes right after part A. If part G does not help, apps must cut background sound
into pieces of at most 15 s. That is a decision for the owner, and the text quality of short pieces must be measured
first.

## Shape after phase 2

| File | Holds |
|---|---|
| `service/main.cpp` | `connect`, `serve` or `worker`: start order and end order |
| `service/connect.*` | The command `connect`: find, copy, repair, start, choose the version |
| `service/home.*` | Home folder, file rights, locks, `service.txt`, `crashes.txt`, log of events |
| `service/crypto.*` | Random bytes, HMAC-SHA256, SHA-256 of a file (`bcrypt.lib`) |
| `service/server.*` | Web address, checks, limits, routes, JSON answers |
| `service/models.*` | Model names, search for the file, own hard link, list of checked files |
| `service/jobs.*` | Today's `engine.*`, class `Jobs`. (`engines/` is something else, so the old name confuses) |
| `engines/crispasr/worker.*` | As today, plus word list, `suspect`, memory check |
| `tests/jobs_tests.cpp` | Today's tests of the order of jobs |
| `tests/fake_worker.cpp`, `tests/service_tests.mjs` | The real front with a fake worker, tested over HTTP |
| `examples/client.mjs` | The rules for apps, about 100 lines (estimate), with `node:http`. All tests use it |

**No JSON reader.** The front only writes JSON. Its own files are lines of text, and `prepare` takes form fields.

**One mode only.** Part B removes all options and `MODELKETTLE_KEY`. `serve` uses the folder `vulkan` next to the
program as the card, when it is there. Only until part C it takes the path of the model from `MODELKETTLE_MODEL`, and
the field `model` is the name of this file, as today. An app that wants a private copy sets its own `MODELKETTLE_HOME`.

## Part A. A test program without a model

- CMake builds the files of `service/` once as an `OBJECT` library. (`wmain` in a static library does not link with
  MSVC.) `modelkettle` = library + CrispASR worker. `modelkettle-fake` = library + `fake_worker.cpp`. It is never
  installed.
- **What a job does** comes from its language, as in today's tests: `slow`, `crash`, `hang`, `suspect`.
- **How a worker starts** comes from the model file. In a test that is a small text file with words such as `load-slow`,
  `full`, `broken`, `never-reads`, `keeps-pipe`, `slow-card`. The test makes the file and its SHA-256.
- **What the front does**, only in the fake program. From the file `TEST` in its version folder, read at the start:
  `ends-at-once`, `ends-at-job`, `no-engine`, `starts-slow`. So each version has its own, and `connect` copies it. While
  it runs, from the language of a job: `front-hangs`, `front-slow` (the proof after 4 s, for 8 s), `front-ends` (the
  normal end), `front-crash`, `front-abort`. `MODELKETTLE_TEST_ELEVATED=1` says: administrator. `MODELKETTLE_TEST_HOME`
  stands for the home folder of the user. These kinds can only be tested in part B.
- **A test folder** is `modelkettle-fake.exe` with the name `modelkettle.exe`, plus `VERSION`, `TEST`, an empty folder
  `vulkan` and `files.txt`. A helper writes `files.txt` again after each change.
- **Long times** (hold, wait after a failure, slow card, model idle, service idle, new version) are one struct `Times`.
  `Jobs` gets it as it gets `again` today. Only the fake program divides them by the number in `MODELKETTLE_TEST_SPEED`.
  The time limits of a job and of a worker start always stay real.
- **Version:** the program reads it from the file `VERSION` in its own folder. So a test can make two versions by
  copying the folder.
- **Must stay the same:** today's tests until part D (only `no worker gives an error` changes from 503 to 500 in part
  B), and text and word times with the real model.

## Part B. Home folder, connect, web address

All of B is one commit, because the parts test each other.

**Files in the home folder.** `lock` holds the process number of the service. The service opens it for writing with
share mode `FILE_SHARE_READ` and keeps it open. Others read it with share `READ | WRITE`. Held means: a second open for
writing is refused. (With `LockFileEx` nobody can read the number. Both measured.) `connect.lock` works the same way:
one `connect` at a time. `service.txt`: contract, version, url, key, proof key, one per line. `crashes.txt`: time and
version of each crash. `versions/<x.y.z>/`, `models/`, `log.txt`.

**One clock for all.** A thread adds the time since its last look every 200 ms, at most 1 second. `Jobs`, `Times`, the
start limit of a worker, the watch, and all waits of `connect` read only this clock. `wait_ms` and `run_ms` use
`steady_clock`: they are measurements, not limits. So no timer counts while the computer sleeps.

**A good folder.** The build writes `files.txt`: name and SHA-256 of each file. A program folder is *good* when all
these files are there and right, and `modelkettle.exe` is one of them. Without `files.txt` it is not good.

**What `connect` does.** It calls `SetErrorMode` first (else a missing DLL can open a window), and it ends itself hard
after 60 seconds, wherever it is.

1. Take the real paths of the home folder, `versions/` and `models/`, after all links. One of them is not inside the
   real home folder of the user (`GetUserProfileDirectory`, never `USERPROFILE`, because the app sets that): error
   `failed`. Check a version folder in the same way before its start. No home folder yet: do step 3 first, then make the
   folder.
2. When `lock` is held, read `service.txt` and ask for the proof: two tries, at most 1 second each for the complete
   answer (`set_max_timeout`, and `set_connection_timeout`, because the first one does not limit the connection). Right:
   print the line. Then, only when the own version is newer than the running one and not in `versions/`, there are no
   administrator rights and `connect.lock` is free: take it and do step 6. An error here changes nothing. End.
3. Too many rights: error `elevated`. Nothing is started or written. This is so when `TokenElevationType` is `Full`, or
   when the integrity level is above medium (`0x2000`). The second case is a program with UIAccess, and dictation apps
   can have that. Exception: type `Default` and level high (`0x3000`). Then all programs of this user have these rights.
   While `lock` is held, first ask for the proof for up to 35 seconds, as in step 4 but without `connect.lock`.
4. Take `connect.lock`. Delete all `versions/new-<random>` and `versions/old-<random>`: only the holder of this lock
   makes them. While `lock` is held, read `service.txt` again and ask for the proof again, up to 35 seconds. Right:
   print the line, end. This covers a service that starts, ends, or is slow because the computer is busy.
5. `lock` is still held: when the program of that number runs from `versions/`, end it and wait until it is gone. When
   `service.txt` is there now, a service crashed or hung: write one line into `crashes.txt` and delete `service.txt`.
6. Only when `versions/<own version>/` is missing or not good, and the own folder is good: copy to
   `versions/new-<random>/`, flush, rename. An old folder is first renamed to `versions/old-<random>`. Try each rename
   again for 5 seconds. The first one is refused: a program runs from the folder, change nothing. The second one is
   refused: put the old folder back. At the end delete the own `new-` and `old-` folder, also after an error. An error
   here is no reason to stop.
7. Go through the versions, the newest first (three numbers, 0.10.0 is newer than 0.9.0). Leave out those with three
   crash lines, until 24 hours after the last line. (A line that cannot be read, or with a time in the future, does not
   count.) If none is left, take only the one whose last crash is the oldest. Start `modelkettle serve` and wait up to
   15 seconds for the right proof. Not right, or ended: end it, delete `service.txt`, write a crash line, take the next
   version. When it still runs and no other version is left to try, do not end it: error `failed`, and the next
   `connect` finds it in step 4. `serve` tries for 2 seconds to get the lock (a look at it by another `connect` can be
   in the way), then it ends with code 3. That is no crash: go back to step 4.
8. Start means: `bInheritHandles` false and `CREATE_NO_WINDOW` (else the app waits for the output until the service
   ends), normal priority, the version folder as working folder, outside the job object of the app when that is allowed
   (`CREATE_BREAKAWAY_FROM_JOB`, else without). The front never changes its working folder: only this makes Windows
   refuse the rename of step 6.

**When is a version broken?** The service removes the crash lines of its version when it gives a text. It ends by itself
without deleting `service.txt`, so as a crash, in one case: a processor worker ended before it wrote the line `engine`.
(It writes that when the processor library is loaded, before it opens the model.) Anything else gives 500 only for its
own jobs. **Known gap:** a new version whose engine starts, but fails in each job, does not go back by itself. A rule
for this could throw out a good version because of two bad sounds, so we test each version before a release.

| Behaviour of `connect` | Test | Turn off to prove it |
|---|---|---|
| Only one service | Start 10 `connect` at once: ten times the same key. The fake program writes a line at each start, before it takes the lock: one line | `connect.lock`: more lines. `lock` alone: see the third row |
| A newer version arrives while an old service runs | Service 0.1.0 runs. `connect` of 0.2.0 gives the same key, and `versions/0.2.0/` is there. The service ends, the next `connect` of 0.1.0 starts 0.2.0 | The copy in step 2: 0.1.0 starts again |
| No false crash while a service starts or ends | `front-ends` while one connection has sent only one letter (this holds the end for 2 s), and `connect` at once: the same version, no crash line. The same when an app ends its `connect` while a `starts-slow` service starts | Step 4: a crash line (both seen in a small copy of `connect`) |
| A look at `lock` does not stop a start | The test holds `lock` for 300 ms while `serve` starts: the same version runs, no crash line | The 2 seconds: code 3 |
| A crash counts once | 4 clients with a slow job each, end the service. When all four `connect` are done and before the first text: one line in `crashes.txt`. Then all four get their text, and the line is gone | Count in each `connect`: 4 lines |
| A damaged folder is repaired | No service runs. Delete `modelkettle.exe` in `versions/<x>/`, then one other file. After the next `connect` all files are right | Step 6: `failed`, or a file is missing |
| A damaged copy of an app hurts nobody | One wrong byte in the own folder. `versions/<x>/` is missing, and an older good version is there: that one starts, and `versions/<x>/` does not appear | "The own folder is good": the damaged copy is there |
| Nothing stays after a failed copy | A program runs from the folder, and one file in it is changed. Ten `connect`: no `new-` and no `old-` folder | The clean-up: ten folders of 70 MB |
| A folder in use is not broken by a repair | No service runs. A copy of `ping.exe` runs from `versions/<x>/` with it as working folder (then Windows refuses the rename, measured). Change a file, run `connect`. No file is lost | The rename first: files are gone |
| A broken new version | The newest ends at once. The same `connect` returns the older one | The loop in step 7: error |
| A version that breaks at each job | It gives the right proof and ends at each job. The client gives the first sound up after two losses. The second sound gets its text from the older version | `crashes.txt`: never |
| A version whose engine does not start | `no-engine`, two sounds as above: the second one gets its text from the older version | That end: 500 for each job |
| The output of `connect` closes | It closes while the service lives | The two flags of step 8: it stays open (measured) |
| A service that hangs | The fake front stops answering. `connect` works in 50 seconds | Step 5: never |
| A slow service is not ended | `front-slow`: the proof comes after 4 seconds, for 8 seconds. It is still the same service after that | The 35 seconds: it is ended |
| Never ends a wrong program | The number of another program in a free `lock`. Again while the test holds `lock` | The check of the path: that program ends |
| Folder behind a link | A junction to a folder outside, with a program in it: for the home folder, for `versions/`, for `models/` and for `versions/9.0.0` | Each of the four checks: the program or the file is used |
| Administrator | The fake program takes the value from the test: nothing starts, a running service is found. By hand, once: "Run as administrator", and a program with UIAccess | Step 3: it starts |
| It does not hold the folder of the app | The test starts `connect` with a folder as working folder, then deletes it | The working folder: Windows refuses |
| Priority and processors are normal | Start `connect` from a program with idle priority and one processor | The front sets both back: it keeps them |

| Behaviour of the service | Test | Turn off to prove it |
|---|---|---|
| `service.txt` has rights for SYSTEM, Administrators and the user ID (SID) only, and no program with low rights of the same user can read it: `D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;<SID>)S:(ML;;NRNWNX;;;ME)`, set when the file is created. A new home folder gets the same text with `OICI` in each part, also after `S:`. Else a program with low rights can hold `lock` | Give the folder a read right for all users that files inherit. The file has exactly three entries. A program with low integrity cannot read it, and cannot open `lock` | The rights text: five entries. The part after `S:`: it can read (both measured) |
| Nobody can change `service.txt` while the service runs: after the rename the service opens it for reading with share `READ` and keeps it open | Delete it, rename it, write to it, put another file in its place: all refused. Reading works | The open file: all four work (measured) |
| Start: lock, listen, write a temporary file with `CREATE_NEW`, rename it to `service.txt`. When a reader keeps the old one open, try again every 200 ms: rename, else write into it | Hold the file with .NET `File.OpenRead` for 3 seconds. The service is found after that | The new tries: never found |
| End: close and delete `service.txt`, close `Jobs` (new jobs get 503 at once), `server.stop()`, end the workers, free the lock | End while 5 jobs wait and one comes: all get an answer in 2 seconds, the program is gone, no crash line | Today's order: it hangs |
| A watch thread ends the program hard when the loop of the jobs is 30 seconds over its limit, or the end takes more than 30 seconds. The limit of a job starts before it is written to the worker | A worker of the kind `keeps-pipe`: it starts a child that holds its output, then it hangs. The program ends 30 seconds after the limit, with one crash line, and the next `connect` works | The watch: it hangs forever |
| No crash report with sound in it. Front and worker call `SetErrorMode`, `_set_abort_behavior(0, _CALL_REPORTFAULT)` and `WerSetFlags(WER_FAULT_REPORTING_FLAG_NOHEAP)`. The worker also gives `ggml_set_abort_callback` a function that ends the program | Crash once by a wrong address and once by `abort()`: no new file in `%LOCALAPPDATA%\CrashDumps` | The calls: a new file. No file then: this computer cannot show it, say so |
| `log.txt`: start, ready, failed, end, with time. No names of files or apps. One old file kept, at most 1 MB | Test 8 | - |
| It deletes only names of its own form: `new-`, `old-` or `service-` and 32 hex letters. The service deletes `models/new-<random>` and `service-<random>` when it has taken `lock` | A `models/new-<32 hex>` is gone, `models/new-york.txt` and `photos/` are still there | A rule `new-*`: `new-york.txt` is gone |

| Web rules | Test | Turn off to prove it |
|---|---|---|
| `key` and `proof_key`: 32 random bytes each as hex text, new at each start (`BCryptGenRandom`) | Two starts, four different values | - |
| Proof as in the contract. The key of the HMAC is the **text** of `proof_key` | The example in the contract, and the known answers of RFC 4231 | One wrong byte |
| `SO_EXCLUSIVEADDRUSE` in `set_socket_options`. That function returns nothing, so keep the result in a variable. End when it fails | A second program sets `SO_REUSEADDR` and binds the same address: refused | The option: it works |
| Before the body is read, for every route: no `Origin` header, also not `null`, and `Host` is exactly `127.0.0.1:<port>`. Then the key and `X-App-Id`, except for the proof. No `X-App-Id`: 400 | The right key with `Origin: null`; with `Host: evil.example`; the proof with a wrong `Host`. All 403 | Each check alone: 200 |
| Limits: body 2 MB, `ThreadPool(16, 128, 128)`, `set_keep_alive_parking(true)`, `set_read_timeout(2)` | 160 slow jobs of 20 app IDs, 40 idle connections and 60 that send one letter. The proof comes in less than 1 second | 64 threads: 5.9 s (measured). Without parking. Without the 48 |
| `Jobs::run` counts under its lock, after the body is read: 8 lower jobs of one `X-App-Id` (the running one included), 48 of all apps, 8 `live` jobs of all apps. More: 429. The lists of jobs are the count, so nothing has to be given back | The ninth job of one app: 429, and another app gets its text. A `live` job gets a place while 48 wait | Each number alone |
| The client sends a job once per proof, with no proxy | The service ends during a job, and a fake one takes the port. It gets no key and no sound. Again with `HTTP_PROXY` and `NODE_USE_ENV_PROXY=1` in Node 24.5 or newer. The client uses its own `http.Agent` | The rule: it gets both. The global agent: the proxy gets both (measured) |
| A field that is not in the contract, or a value that the model cannot do: 400 `unsupported` with `field` | `temperature=0.5`, `language=xx` | The check: 200, and the app never knows |
| Answers as in the contract. Both formats have `text`, `language`, `duration` and `service`, only `verbose_json` has `words`. `device`: `Vulkan` is `vulkan`, `CUDA` is `cuda`, `MTL` is `metal`, `CPU` is `cpu`. `wait_ms`: from the full request to the last start of the job. `/health` and `X-Speech-Device` go | Read both. A `live` job behind a slow one has `wait_ms` over 0 | - |
| Errors have a code. The contract names those that an app must know. Others: 400 `bad_request` (also no `X-App-Id` or a bad WAV), 401 `wrong_key`, 403 `refused`, 404 `not_found`, 413 `too_large` (body over 2 MB), 503 `ending`. httplib answers 400, 404 and 413 without a body: use `set_error_handler`, only when the body is still empty (it also runs for our own errors). A model that does not start: 500 `engine_failed`. (Today 503, and the app would try forever) | One request per row. `missing` comes in part C | - |
| `GET /v1/service` with the key and no nonce: the answer of part 7 of the contract. With a nonce: only the proof | Before and after the first job | - |
| Broken requests | 1,000 with a fixed start number: cut forms, wrong WAV sizes, random bytes. The proof still comes, and a good job works | - |

## Part C. Models

- **Name:** `owner/repo@<40 hex>/<file>#sha256:<64 hex>`. Allow only letters, digits, `.`, `_` and `-` in each part, and
  no part that is only dots. A file in a subfolder is refused in this draft.
- **Search in all three places:** `HF_HUB_CACHE`, `HF_HOME/hub`, and `.cache/huggingface/hub` in the user's home folder.
  There: `models--owner--repo/snapshots/<commit>/<file>`. That name can be a symbolic link: find the real file first.
- **Own name for the file:** a hard link in `models/`. A copy when the file is outside the user's home folder (another
  user could change it later), or when Windows refuses the link. First with a random name, then the check, then rename
  it to `models/<sha256>`. Open it with `GENERIC_READ` and share `READ | DELETE`, and keep it open while the service
  lives: nobody can write to it, and the other app can still delete its own name.
- **Check:** SHA-256 through this open file before the first load. Link, copy and check run with `std::async`, so other
  jobs go on. Until then `prepare` says `loading`. (Part C builds `prepare` without `priority`, part D adds the hold.) A
  wrong file: its waiting jobs get 409.
- **Do not check again** when size, change time and file number are the same as in `models/<sha256>.txt`. The service
  deletes that file right after it has read it, and writes it only when it ends in the normal way. After a crash or a
  power cut it checks again.
- When the check fails, delete the own name and take the next of the three places.
- **Never** set rights or the read-only flag: they belong to the file, so also to the other app.
- **Two models.** Part C also moves the state of one model (`card_`, `processor_`, `index_`, failures) into a struct,
  and the loop gets a list of them. The turns, the hold and the times stay in part D.
- `prepare` says `failed` when the last start of this model gave 500.
- Phase 2 removes no model file. The 30 days of the contract come in phase 3.

| Test | Turn off to prove it |
|---|---|
| One changed byte in the file: 409, no load. Again after a restart of the service | The hash check: it loads |
| End in the normal way, start, do a job, end it hard, change one byte, put size and times back: 409 | The delete after reading: it loads |
| Half a file with the name `models/<sha256>`, and a good one in the Hugging Face folder: the job works | The next place: 409 forever |
| A model file with the word `broken` and the right SHA-256: 500 `engine_failed`. A job for another model gets its text, and there is no crash line | The line `engine` of part B: the service ends |
| The service was started with another `HF_HOME` than the app has: the job works (the test file is in the folder of `MODELKETTLE_TEST_HOME`) | The search in all places: 409 |
| A file outside the home folder: the service has a copy (one name, not two) | The rule: a link |
| Same name, other SHA-256: 409, never the other file | - |
| `../` and a full path in each part of the name: 400 | The letter check: it leaves the folder |
| After the check, open the first name for writing: refused by Windows | The open file: it works |
| Delete the first name while the model is loaded, on the card and on the processor: works, and jobs go on | Share `READ` only: Windows refuses |
| The first name is a symbolic link (needs the developer mode of Windows, else say "not tested") | The search for the real file: the link points to nothing |
| A job for model A while a 2 GB file for model B is checked: at most 100 ms more than alone | The check in the loop: it waits |

## Part D. Order of jobs

One loop runs one job at a time, as today. When the card has no room for a second model, that one runs on the processor,
as today's code does.

| Behaviour | Test (with the fake worker) | Turn off to prove it |
|---|---|---|
| Two apps ask for the same SHA-256: one worker | Count the workers | - |
| Models do not block each other | A dictation for A stops background work for B. A works while B loads | One state for all: A waits |
| Same priority: the app whose last job started the longest ago is next | App 1 sends 8 jobs, then app 2 sends one. It is second | The turns: it is ninth |
| After two stops a job is stopped only by `live` | Captions every 50 ms and one background job of 1 second. It gets done in 5 seconds | The rule: never done |
| `prepare` loads the model. With `live` no background job runs for 30 seconds. This hold counts as a `live` job, so it stops every background job | Background work stops in 50 ms and starts again after the hold. An app that repeats it for 5 minutes without a `live` job stops nothing more | The hold: it goes on. The 5 minutes alone: it never starts |
| A closed connection stops the job, waiting or running | The worker gets `stop`. The next job starts in 50 ms | The check: 2 seconds |
| A model ends 15 minutes after its last job or `prepare` | Fast `Times` | - |
| Sleep does not count: the clock of part B | Freeze the front, its worker and the client for 90 seconds while a job runs (`NtSuspendProcess`), then let them go: no failure. By hand, once: real sleep | `steady_clock`: "did not answer in time", the card has a failure |
| After a failure the card is tried again after 30 seconds, then after 1, 2, 4 … up to 60 minutes. Ten good jobs in a row start this at 30 seconds again. (Today a card is out for good after two failures.) A full card is no failure: always 30 seconds. A job that also fails on the processor is no failure of the card | Two crashes, then a good worker: the card works again. One bad sound: the card stays | Today's rule: only the processor is left |
| Time limit of a `live` job on a card: 2 s + 0.1 s for each second of sound. (Today 5 s + 0.2 s for all, and that stays for a job with a word list) | A worker that hangs, 10 s of sound: the answer of the processor comes in 4 s | Today's limit: 8 s |

## Part E. Worker

- **Word list** (`hotwords`). There are two ways: `cohere_v2_set_hotwords` (simple, also in the main version of
  CrispASR), and `cohere_v2_spotter_create` with `cohere_v2_set_spotter` (only in the Kiita copy). Measure both first,
  with 10, 100, 1,000 and 10,000 words: how many names get right, how many other words get wrong, and the time. The
  second way uses the values of the maker (`examples/cli/crispasr_backend_cohere_v2.cpp:107-139`, with
  `verified_precision` true) and the preset `strict`. **Rule, written down before the run:** the simple way wins when it
  gets at least as many names right and at most one more word wrong. No limit for the number of words except the 2 MB
  body. If a long list is slow, say so before you build a way around it.
- The list goes to the worker after the job line, before the sound. The job line has its size in bytes. Never in the
  command line: other programs can read that. The pipe in `child.cpp` grows from 1 to 4 MiB, because sound and list
  together can be bigger than 1 MiB and the write then waits for the worker. **Set the list at the start of every job,
  also an empty one**, because a stop leaves the job early.
- **`suspect`.** The patch sets `hooks::suspect` in one place in `cohere_v2.cpp`: the loop `for (auto& st : done)` (line
  4289), where only the text that is kept is left. True when `excessive_repetition(st.ids)`, or when `st.ids` is as long
  as `greedy()` allows: no end. (Not inside `greedy()`: that runs again for a repair, and a good repair would keep the
  mark.) The worker clears it before each job and sends it with `done`. (`cohere_v2_set_verified_preset` is something
  else: how strictly the word list changes a text.)
- **Settings from outside:** the front removes every variable that starts with `CRISPASR_`, `GGML_`, `OMP_`, `KMP_`,
  `CUDA_` or `VK_` before the first worker starts, then sets its own. (Not `VK_DRIVER_FILES` and `VK_ICD_FILENAMES`:
  some Linux systems need them. On Windows, small and capital letters are the same.) A list of what to keep would be
  stricter, but it can break a driver that we cannot test.
- **Slow start on a full card** ([decision 8](decisions.md#8-vulkan-for-every-card-cuda-as-the-exception)):
  1. The front sets `GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM=1`.
  2. The worker reads the Windows counter `\GPU Process Memory(pid_<own number>_*)\Shared Usage` with PDH (`pdh.lib`:
     `PdhAddEnglishCounterW`, `PdhCollectQueryData`, `PdhGetFormattedCounterArrayW` with `PDH_FMT_LARGE`, then the sum).
     It does this before the line `ready` and after each job. More than half of the size of the model file: the line
     `ready` or `done` says `"slow":true`. The first reading takes up to 0.5 s, so do it during the load. The others
     take less than 1 ms (measured). **Do not use `QueryVideoMemoryInfo`**: it said 54 MiB in a slow start where the
     counter said 404. No counter on this computer: not slow, and one line in the log.
  3. The service goes on with a slow worker, and writes a line `slow` into the log. Windows can move the model back to
     the card by itself (seen two times), and the next job then says that it is no longer slow. Still slow after 5
     minutes, 2,000 MiB of the card free and no job waits: the front ends the worker and starts a new one, as after a
     failure today. The processor works meanwhile. This is no failure of the card.

| Test | Turn off to prove it |
|---|---|
| Job with a list, then the same job without one: the second text is the same as in a new worker. Again with a stop in the middle of the first job | The empty list: the word stays |
| A public clip with a rare name, 5 times with and without the list, on the card and on the processor | The list |
| Start with one name of each group in the environment, for example `CRISPASR_COHERE_V2_CHUNK_SECONDS=5`, `GGML_VK_DISABLE_F16=1` and `vk_instance_layers=none`: the worker does not see them, same text, same speed | The removal |
| Search the command line, the log and the home folder for a word of the list: nothing. First the test writes the word into `log.txt` itself, and the search must find it | - |
| A worker `never-reads`, 30 s of sound and a list of 200 KB: the job comes back from the processor | A pipe of 1 MiB: the write waits forever (measured) |
| **The check finds a slow start.** Real card, other programs leave 1,050 to 1,550 MiB, a build without the switch: start until 3 starts are slow. Slow means here: the Windows counter "GPU Process Memory, Shared Usage" is more than half of the size of the model file. (Not the time: a render alone can make a good start slow.) Each says `"slow":true` in the line `ready`, and no good start says it. The test reads the counter from outside, at the same moment | The check: no `slow`, the test fails |
| **A slow start does not stay.** The fake worker `slow-card` says `"slow":true` once: a new worker after the wait, no job lost. Once with the real card: free it, and after 6 minutes 30 s of sound take less than 0.6 s, with or without a new start | The new start: it stays slow |
| **The switch works.** Same card, real build: 12 starts, none slow | The switch: 15 of 38 were slow (measured) |
| All clips of the comparison: same text and word times as before the change, on the card and on the processor | - |

## Part F. Life of the service

| Behaviour | Test (fast `Times`) | Turn off to prove it |
|---|---|---|
| No model for 5 minutes: end. (This is also how a new version gets its turn. No other rule for it) | Ends, and `service.txt` is gone. Not in the 5 seconds after a right proof, because a job can follow | The 5 seconds: the job is lost |

Phase 2 deletes no old version (70 MB each). The rule for phase 3: only the service deletes them, only after it has
given ten texts, and it keeps its own and the two newest that are not left out. It renames a folder to `old-<random>`
before it deletes it. `connect` then does not copy a version when two newer good ones are there.

## Part G. A test: can a stop work inside the longest card job?

**Known limit.** A stop waits for the running card job. The longest one is the encoder (`cohere_v2.cpp:816`). With
pieces of 30 s, 3 of 40 dictations waited too long: 51, 87 and 105 ms on a calm card.

- **Idea:** `ggml_backend_sched_set_eval_callback`. It cuts a graph into parts and asks between them
  (`ggml-backend.cpp:2395-2430`). Two traps: after a stop the function still says "success", so check `hooks::stop` and
  throw the result away. And only the current part of the graph ends, a next split would still run.
- **First write down the rule, then measure:** keep it only when the longest stop is at most half of what it was, a job
  without a stop gets at most 2% slower, and text and word times stay the same.
- **Measure:** 30 s of sound, 100 stops at random moments, free card and card with a render, cuts at every 1/4, 1/8 and
  1/16 of the graph. Save each stop, not only the middle one.
- If it does not pass: do not build it, write the numbers into decision 7 and go on with part B.

## The eight tests of the whole, with the real model

Write each pass line down before the run. Each run saves its raw values. Only one heavy job at a time on the computer.

| # | Test | Pass | How to measure |
|---|---|---|---|
| 1 | Two clients use one loaded copy | Card memory at most 100 MiB more than with one client | Windows counter "GPU Process Memory" of all our processes, after 60 s of the same work, once from one client and once from two. (In the first test the memory grew from 503 to 631 MiB with the work, so a number from the start is too small.) Also: two private copies |
| 2 | Two clients start it at the same moment. The first closes. The newest version is broken | One service, it lives on, the older version works. From a program inside a job object that does not let it leave: the service may end with that client, and the next client gets its text in 15 seconds | 20 rounds |
| 3 | A dictation during background work and during captions of two speakers | **190 of 200** wait at most 50 ms, on a free card. With a render: write down, no promise. (38 of 40 is nearly a coin flip: a program that is right in 92.5% passes 4 times in 10) | `wait_ms` and the clock of the client. 200 each, clips of 4 and 10 s. Background pieces of 30 s, and again of 15 s |
| 4 | End the worker in the middle of a piece | Status 200 from the processor, same text as the processor alone | 10 moments in the piece |
| 5 | Fill the card before the load. Then free it. Then fill it after the load | Before: the processor answers in 5 s, and the card is back in 60 s. After: jobs go on, at any speed. No slow card stays in use | Other copies of the model fill the card |
| 6 | Wrong file, wrong key, web page, foreign program on the old port | Refused, and the foreign program got no sound and no key | The foreign program saves all it gets |
| 7 | Text and word times | The same as from the program before phase 2, also after a stop, and after a job with a word list | All public clips, card and processor |
| 8 | Search for the spoken words | Nothing. First the test writes one of the words into `log.txt`, and the search must find it | All files that the service wrote, also after a crash of the worker and of the front |

**Stop rule.** Test 3 fails on a free card, or one of the others fails: no app uses the service. Say so at once.

**Reviews.** After part F: each reviewer gets one question (does it do what the contract says; can another program or
user hurt it; is it too complicated), and works on a fixed commit.

## Rules that phase 4 needs: NVIDIA cards

Two apps share a copy only when both use the **service**. The service picks the card library, never the app, and it is
the same for all apps on this computer.

1. The service comes with Vulkan and the processor. That is the normal case, also on NVIDIA.
2. A dictation app that runs its own copy with CUDA today keeps it until tests 3 and 5 pass with the service on its
   computer. Until then **nothing is saved**, and both copies are on the card.
3. Then it gives up its own copy for this model. It can go on using its CUDA files for other models.
4. When a test shows a card that needs CUDA, that card gets a line in the table of the service, and the CUDA files
   become an extra download for this card (phase 3). All apps then get CUDA from the service. The copy needs about 330
   MiB more than with Vulkan.

## Open points

- NVIDIA has its own terms for the CUDA files. This matters only with point 4 above.
- A signature for the Windows program. Without one, Smart App Control can block it.
- How a store app or a sandboxed app reaches the folder. Not in draft 0.1.
- Nobody has asked the owner of CrispASR if they want our stop ([decision
  1](decisions.md#1-build-our-own-small-service-for-speech-only)).
