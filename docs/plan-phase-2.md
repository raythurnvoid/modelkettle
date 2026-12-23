# Plan for phase 2: the shared service

**Goal.** Two programs on one Windows computer use one loaded model by the rules of [contract.md](contract.md), and tests 1
to 8 below pass. No downloads by the service, no installer, no other system. Those come in phase 3.

**For the builder.** Read `AGENTS.md`, the contract and `decisions.md` first. Start point: the program works for one app
that starts it. The code to grow is `service/engine.cpp` (order of jobs, workers), `service/main.cpp` (web address) and
`engines/crispasr/worker.cpp` (the model). Do the parts in this order. Each part ends with its tests and one commit.

## Shape after phase 2

| File | Holds |
|---|---|
| `service/main.cpp` | Start order and end order. No options: the program finds everything in its home folder |
| `service/home.*` | Home folder, file rights, lock, `service.json`, old versions, log of events |
| `service/crypto.*` | Random bytes, HMAC-SHA256, SHA-256 of a file |
| `service/server.*` | Web address, checks, limits, routes, JSON answers |
| `service/models.*` | Model names, search for the file, own hard link, list of checked files |
| `service/jobs.*` | Today's `engine.*`, class `Jobs`. (`engines/` is something else, so the old name confuses) |
| `common/clock.*` | Time that stands still while the computer sleeps |
| `engines/crispasr/worker.*` | As today, plus word list, strict check, memory check |
| `tests/jobs_tests.cpp` | Today's tests of the order of jobs |
| `tests/fake_worker.cpp`, `tests/service_tests.mjs` | The real front with a fake worker, tested over HTTP |
| `examples/client.mjs` | The rules for apps in about 60 lines. All tests use it, so it is tested too |

**One mode only.** Today's `--model` and `MODELKETTLE_KEY` go away. An app that wants a private copy sets its own
`MODELKETTLE_HOME`.

## Part A. A test program without a model

- CMake builds the files of `service/` once as a library. `modelkettle` = library + CrispASR worker. `modelkettle-fake` =
  library + `fake_worker.cpp` + a clock that runs 100 times faster. It is never installed.
- The fake worker does what the language of the job says, as in today's tests: `slow`, `crash`, `hang`. New: `load-slow`.
- **Must stay the same:** today's tests, and text and word times with the real model.

## Part B. Home folder, lock, one service

| Behaviour | Test | Turn off to prove it |
|---|---|---|
| Folder is `MODELKETTLE_HOME`, else `.modelkettle` in the user's home folder. `service.json` has rights for SYSTEM, Administrators and the user ID (SID) only, set when the file is created, inherited from nowhere | Give the folder a right for all users that files inherit. The file has exactly three entries | `P` in the rights text `D:P(...)`: four entries |
| Lock with `LockFileEx` on `lock`, kept until the end. Start: lock, delete the old `service.json`, listen, write the new one to a temporary file, rename it with `MoveFileExW`. Try again for 1 second when a reader blocks it | Start 10 at once: one stays, nine end, all ten clients get an answer from the same process | The lock: more than one stays |
| A second service waits up to 10 seconds for the lock. It ends early when `service.json` answers the proof | The old one needs 3 seconds to end. A client that starts a new one in that time gets an answer in 10 seconds | The wait: no answer |
| End: delete `service.json`, refuse new jobs with 503, end the workers, free the lock | A client never finds a file of a service that ended by itself | The delete: it does |
| It ends at once when it has more rights than the user normally has. Windows: `TokenElevationType` is `Full`. (`Default` is fine: that is a computer without the admin question.) Linux, macOS: the home folder belongs to another user | A test calls the check with each of the three values. By hand, once: "Run as administrator" | The check |
| The working folder is its own program folder | Delete the folder from which the client started it | The change of folder: Windows refuses |
| No end when the standard input closes | Client starts it with `stdio: 'ignore'` | Today's thread in `main.cpp`: it ends at once |
| `log.txt`: start, ready, failed, end, with time. No names of files or apps. A new file at each start, one old file kept, no more lines after 1 MB | Test 8 | - |

## Part C. Proof, web rules, limits

| Behaviour | Test | Turn off to prove it |
|---|---|---|
| `key` and `proof_key`: 32 random bytes each as hex text, new at each start (`BCryptGenRandom`) | Two starts, four different values | - |
| Proof as in the contract. The key of the HMAC is the **text** of `proof_key` | The example in the contract, and the known answers of RFC 4231 | One wrong byte |
| The address is part of the proof | A fake service on another port passes the question on to the real one. The client refuses | The address in the HMAC: the client accepts |
| `SO_EXCLUSIVEADDRUSE` on Windows, in `set_socket_options`. End when it fails | A second program sets `SO_REUSEADDR` and binds the same address: refused | The option: it works |
| Before the body is read, for every route: no `Origin` header, also not `null`, and `Host` is exactly `127.0.0.1:<port>`. Then the key, except for the proof | The right key with `Origin: null`; with `Host: evil.example`; the proof with a wrong `Host`. All 403 | Each check alone: 200 |
| Limits: body 2 MB, `ThreadPool(16, 64, 64)`, `set_keep_alive_parking(true)`, 48 jobs of all apps, 8 of one `X-App-Id`. Count before the body is read. More: 429 | 48 slow jobs and 100 idle connections. The proof comes in less than 1 second | The 48: the proof does not come |
| Errors have a code: `{"error":{"code":"too_many","message":"…"}}` | One request per row of the error table in the contract | - |
| `GET /v1/service` with the key: `contract`, `version`, `max_seconds`, `device`, loaded models. Without the key: only the proof | Read both answers | - |

## Part D. Models

- **Name:** `owner/repo@<40 hex>/<file>#sha256:<64 hex>`. Allow only letters, digits, `.`, `_` and `-` in each part, and no
  part that is only dots. A file in a subfolder is refused in this draft.
- **Search:** `HF_HUB_CACHE`, else `HF_HOME/hub`, else `.cache/huggingface/hub` in the home folder. There:
  `models--owner--repo/snapshots/<commit>/<file>`. That name can be a symbolic link: find the real file first.
- **Own name for the file:** hard link `models/<sha256>` in the home folder, or a copy when the drive is another one. Open it with
  `GENERIC_READ` and share `READ | DELETE`, and keep it open while the service lives: nobody can write to it, and the other
  app can still delete its own name.
- **Check:** SHA-256 through this open file before the first load. Save size, change time and file number in `models/<sha256>.json`. When all
  three are the same at the next start, do not read the file again.
- **Never** set rights or the read-only flag: they belong to the file, so also to the other app.
- Remove own names that no job used for 30 days.

| Test | Turn off to prove it |
|---|---|
| One changed byte in the file: 409, no load | The hash check: it loads |
| Same name, other SHA-256: 409, never the other file | - |
| `../` and a full path in each part of the name: 400 | The letter check: it leaves the folder |
| After the check, open the first name for writing: refused by Windows | The open file: it works |
| Delete the first name while the model is loaded, on the card and on the processor: works, and jobs go on | - |
| The first name is a symbolic link | The search for the real file: the link points to nothing |

## Part E. Order of jobs

One loop runs one job at a time, as today. New: the state of one model (`card_`, `processor_`, `index_`, failures) moves into a struct, and
the loop has a list of them. So a dictation for model A also stops saved work for model B, and A works while B loads.

| Behaviour | Test (with the fake worker) | Turn off to prove it |
|---|---|---|
| Two apps ask for the same SHA-256: one worker | Count the workers | - |
| Same priority: the app whose last job started the longest ago is next | App 1 sends 8 jobs, then app 2 sends one. It is second | The turns: it is ninth |
| After two stops a job is stopped only by `live` | Captions every 50 ms and one background job of 1 second. It gets done in 5 seconds | The rule: never done |
| `prepare` loads the model. With `live` no background job runs for 30 seconds | Background work stops in 50 ms and starts again after 30 seconds | The hold: it goes on |
| A closed connection stops the job, waiting or running | The worker gets `stop`. The next job starts in 50 ms | The check: 2 seconds |
| A model ends 15 minutes after its last job or `prepare`. When a new one has no room, the one that waited the longest goes | Fast clock | - |
| All limits of time use the clock without sleep (`QueryUnbiasedInterruptTime`), checked every 200 ms | The test clock jumps an hour in the real time while a job runs: the card gets no failure | The old clock: "did not answer in time" |
| Ten good jobs in a row take one failure back. A card with two failures is tried again after an hour | Crash, 10 good jobs, crash: the card still works | The first rule: only the processor is left |

## Part F. Worker

- **Word list** (`hotwords`): build `cohere_v2_spotter_create` for the list, keep the last one for the same list, attach it with
  `cohere_v2_set_spotter`, remove it after the job. No limit for the number of words except the 2 MB body. Measure the time to
  build a list of 100, 1,000 and 10,000 words first. If a long list is slow, say so before you build a way around it.
- **Strict check** (`strict_check`): `cohere_v2_set_verified_preset` per job. `suspect` in the answer.
- Both go to the worker in one JSON line after the job line, never in the command line (other programs can read that).
- **Settings from outside:** the front removes every variable that starts with `CRISPASR_`, `GGML_`, `OMP_`, `KMP_` or `CUDA_` before
  the first worker starts, then sets its own. A list of what to keep would be stricter, but it can break a driver that we
  cannot test.
- **Slow card check:** see [decision 8](decisions.md#8-vulkan-for-every-card-cuda-as-the-exception).

| Test | Turn off to prove it |
|---|---|
| Job with a list, then the same job without one: the second text is the same as in a new worker | The removal: the word stays |
| A public clip with a rare name, 5 times with and without the list, on the card and on the processor | The list |
| Start with `CRISPASR_COHERE_V2_CHUNK_SECONDS=5` and `GGML_VK_DISABLE_F16=1` in the environment: same text and same speed | The removal |
| Search the command line, the log and the home folder for a word of the list: nothing | - |
| All clips of the comparison: same text and word times as before the change, on the card and on the processor | - |

## Part G. A test: can a stop work inside the longest card job?

**Known limit.** A stop waits for the running card job, 0.13 to 0.3 s. The longest one is the encoder (`cohere_v2.cpp:816`).

- **Idea:** `ggml_backend_sched_set_eval_callback`. It cuts a graph into parts and asks between them (`ggml-backend.cpp:2395-2430`).
  Two traps: after a stop the function still says "success", so check `hooks::stop` and throw the result away. And only the
  current part of the graph ends, a next split would still run.
- **First write down the rule, then measure:** keep it only when the longest stop on a free card gets at least half as long, and a
  job without a stop gets at most 2% slower.
- **Measure:** 30 s of sound (not measured yet), 100 stops at random moments, free card and card with a render, cuts at every 1/4,
  1/8 and 1/16 of the graph. Save each stop, not only the middle one.
- If it does not pass: do not build it, and write the numbers into decision 7.

## Part H. Life and versions

| Behaviour | Test (fast clock) | Turn off to prove it |
|---|---|---|
| No model for 5 minutes: end | Ends, and `service.json` is gone | - |
| A newer version folder: end after 10 minutes without speech work. The next client starts the new one | Two folders, two version numbers | The check: the old one stays |
| Only the service deletes old version folders. It keeps the two newest and its own | Five folders become three | - |
| Client: after 3 losses in 10 minutes it starts the next older version for that day | The newest version answers the proof and ends at each job. The older one does the job | The rule in the client: no text, forever |
| The client unpacks to a random folder name, checks each SHA-256, then renames | Two clients unpack at once. One stops in the middle | The random name: a broken folder |

## The eight tests of the whole, with the real model

Write each pass line down before the run. Each run saves its raw values. Only one heavy job at a time on the computer.

| # | Test | Pass | How to measure |
|---|---|---|---|
| 1 | Two clients use one loaded copy | Card memory at most 100 MiB more than with one client | Windows counter "GPU Process Memory" of all our processes, after 60 s of work. Also: the same for two private copies |
| 2 | Two clients start it at the same moment. The first closes. The newest version is broken | One service, it lives on, the older version works | 20 rounds. Also from a program inside a job object that ends its children, once with and once without the right to leave it |
| 3 | A dictation during background work and during captions of two speakers | 38 of 40 wait at most 50 ms, on a free card. With a render: write down, no promise | `wait_ms` and the clock of the client. 40 each, clips of 4 and 10 s. Background pieces of 30 s |
| 4 | End the worker in the middle of a piece | Status 200 from the processor, same text as the processor alone | 10 moments in the piece |
| 5 | Fill the card before the load, and after it. Then free it | The processor takes over in 5 s, the card is back in 60 s, and no slow card stays in use | Other copies of the model fill the card |
| 6 | Wrong file, wrong key, web page, foreign program on the old port | Refused, and the foreign program got no sound and no key | The foreign program saves all it gets |
| 7 | Text and word times | The same as from the program before phase 2, also after a stop, and with word list and strict check on Vulkan | All public clips, card and processor |
| 8 | Search for the spoken words | Nothing | All files that the service wrote, also after a crash of the worker and of the front |

**Stop rule.** Test 3 fails on a free card, or one of 4 to 8 fails: no app uses the service. Say so at once.

## Who can do what at the same time

A is first. Then three lanes with no shared files: **B + C + H** (`home`, `crypto`, `server`, client), **D** (`models`), **E**
(`jobs`). F and G follow in `engines/`. One person joins the parts in `main.cpp` and runs the eight tests. Then the review rounds: each
reviewer gets one question (does it do what the contract says; can another program or user hurt it; is it too
complicated), and works on a fixed commit.

## Rules that phase 4 needs: NVIDIA cards

Two apps share a copy only when both use the **service**. The service picks the card library, never the app, and it is the same
for all apps.

1. The service comes with Vulkan and the processor. That is the normal case, also on NVIDIA.
2. An app that already has the CUDA files (1.39 GB) can offer them: a folder `packs/cuda-<version>/` with hard links to its own
   files. The service uses it only when the SHA-256 of every file is in its own list. So nobody downloads or stores them twice.
3. With such a folder and 1,536 MiB of free card memory the service takes CUDA first, else Vulkan, else the processor.
4. Before a dictation app gives up its own CUDA copy, tests 3 and 5 run in both ways on its computer. Until then it keeps
   its own copy, and **nothing is saved**.

## Open points

- The CUDA files have NVIDIA's own terms. Links to files that an app already has are not a new copy, but nobody asked a lawyer.
- A signature for the Windows program. Without one, Smart App Control can block it.
- How a store app or a sandboxed app reaches the folder. Not in draft 0.1.
