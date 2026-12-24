# Plan for phase 2: the shared service

**Goal.** Two programs on one Windows computer use one loaded model by the rules of [contract.md](contract.md), and the
eight tests below pass. No downloads by the service, no ZIP, no installer, no other system. Those come in phase 3.

**For the builder.** Read `AGENTS.md`, the contract and `decisions.md` first. The work has three slices. Each one ends
with its tests, its reviews and a report.

1. **The smallest real sharing.** `connect` finds or starts one service, and two programs send sound to one loaded
   model. Tests 1 to 3. Built. It has the steps 2 and 3 of `connect` below, without versions.
2. **The rest of the rows below.**
3. **All eight tests, the reviews and the documents.**

**Why so few rules.** The first plan had 20 rows for `connect` alone. A row stays only when it has a reason: **S** two
apps cannot share without it, **W** without it sound or a key reaches a wrong program, or an app loses a sound or a
file, **P** it happens with two normal apps on one computer. The others are in [later.md](later.md).

## Shape

| File | Holds |
|---|---|
| `service/main.cpp` | `connect`, `serve` or `worker`, and the web address |
| `service/connect.*` | The command `connect` |
| `service/system.h`, `service/system_windows.cpp` | All that is different on each system: home folder, `service.txt`, random bytes, HMAC, start of the service |
| `service/engine.*` | The order of jobs and the workers of one model, as today |
| `service/models.*` | Finds and checks the model files, one `Engine` for each |
| `engines/crispasr/worker.*` | As today, plus word list and `suspect` |
| `tests/service_tests.mjs`, `tests/fake_worker.cpp` | The real front with a fake worker, tested from outside |
| `examples/client.mjs` | The rules for apps. All tests use it |

The Linux build stops working until `system_posix.cpp` is there (phase 3). The README says so.

**No JSON reader.** The front only writes JSON. `service.txt` holds the line that `connect` prints, and `connect` looks
for two values in it.

## `service.txt` is the lock and the address

The service opens this file for writing before anything else, lets others only read it (`FILE_SHARE_READ`), and keeps it
open. Windows deletes it when the service ends, also after a crash (`FILE_FLAG_DELETE_ON_CLOSE`). So:

- A second service cannot open it, and ends with code 3.
- When the file is there, the service is there, except after a power cut. A new service deletes such a file first,
  because it can have the rights of another time.
- No program can change or delete the file while the service runs.

Each point was tested on Windows 11 before we wrote this. On other systems `flock` does the same (phase 3).

## `connect`

1. Copy the own folder to `versions/<own version>/` when that is not there: first to `versions/new-<random>/`, then
   rename.
2. Read `service.txt` and ask for the proof, at most 1 second. Right: print the line, end.
3. Start `serve` from the newest version. It ended with code 3: another service has the lock. It starts, it ends or it
   is slow, so go on with step 2.
4. It ended with another code, or gave no right proof in 15 seconds: end it and take the next older version. No version
   is left: error.
5. The same service has the lock for 35 seconds and gives no right proof: it hangs. End it, when its program is in
   `versions/`, and go on with step 2.

With administrator rights only step 2.

| Row | Why | Test | Turn off to prove it | Slice |
|---|---|---|---|---|
| One service for all | S | Start 10 `connect` at once: ten times the same key | The lock: more keys | 1 |
| The service does not hold on to the app | S | The output of `connect` closes. The folder where it was started can be deleted. The service answers after the app ended | `bInheritHandles`: the output stays open. The working folder: Windows refuses | 1 |
| A wrong program on the old port gets nothing | W | A stale `service.txt` with the port of a fake service: a new service starts, and the fake one got no key and no sound | The proof: `connect` prints the old line | 1 |
| The newest version wins | P | 0.1.0 runs, `connect` of 0.2.0 gives the same key and copies 0.2.0. The next start is 0.2.0 | The copy in step 1: 0.1.0 starts again | 2 |
| A half copy is never used | P | End `connect` in the middle of the copy. Two copies at once. Then each version folder is complete | The rename: a folder without all files | 2 |
| A broken newest version | P | It ends at once, or never answers. The same `connect` gives the older one | Step 4: error | 2 |
| A service that hangs is ended, a slow one is not | S: else one hang ends speech in all apps until the user signs out | It stops answering: works again in 50 seconds. It answers after 4 seconds, for 8 seconds: it is still the same one. A wrong number in the file: that program goes on | Step 5: never. The 35 seconds: it is ended. The check of the path: the other program ends | 2 |
| Administrator rights: only step 2 | W: else any program of the user gets these rights | A rights level above medium: nothing starts, a running service is found | The check: it starts | 2 |

## Service

| Row | Why | Test | Turn off to prove it | Slice |
|---|---|---|---|---|
| Only the user can read `service.txt`, and no program with low rights: `D:P(A;;FA;;;OW)S:(ML;;NRNWNX;;;ME)` | W | A home folder that all users can read, and an old file with those rights. The file has one entry, and a program with low rights cannot read it | The text: more entries | 1 |
| The port is not shared (`SO_EXCLUSIVEADDRUSE`) | W | A second program sets `SO_REUSEADDR` and binds the same address: refused | The line: the web library shares the port, and it works | 1 |
| The key for each job, the proof without it | W | No key, wrong key: 401. The example of the contract | One wrong letter | 1 |
| It ends 15 minutes after the last job | S: else the memory is never free | A short time for the test. A job that runs longer than this time gets its text | The time: it goes on. The job: it is lost | 1 |
| 128 threads, 48 jobs, then 429 | P: with 8 threads, eight waiting jobs block the proof, and all apps think the service is gone | 60 jobs of six programs: 48 wait, 12 get 429, the proof comes in 1 second | 8 threads: no proof | 2 |
| An unknown field or value: 400 with `param` | P: two apps bring two versions | `temperature=0.5`, `language=xx` | The check: 200, and the app never knows | 2 |
| The service starts with the environment of the user, not of the app (`CreateEnvironmentBlock`) | P: an app can have settings for its own engine | `GGML_VK_DISABLE_F16=1` and another `HF_HOME` in the app: the worker does not see them. It also ignores `GGML_BACKEND_PATH` from the settings of the user, which can name a wrong library | Pass the environment on: it sees them | 2 |
| `log.txt`: start, ready, failed, end. A new file at each start. No names of apps, no sound, no text | P: else nobody can find a problem | Test 8 | - | 1 |
| Libraries come only from the folder of the program and from Windows (`prepare_process` in the worker) | W | A wrong `vulkan-1.dll` in the working folder and in `PATH` is not loaded | The lines: it is loaded | 3 |
| 1,000 broken requests: the proof still comes, and a good job works | W | A fixed start number | - | 3 |

## Models (slice 2)

- **Name:** as in the contract. Only letters, digits, `.`, `_` and `-` in each part.
- **Search:** `hub` in the home folder of the service, `HF_HUB_CACHE`, `HF_HOME/hub`, then `.cache/huggingface/hub` in
  the home folder of the user.
- **Check:** open the file, let others only read it, and keep it open while the model is loaded. The SHA-256 runs next to
  the load, and no job runs before it is right. (The first plan let apps delete the file. But a worker that starts again
  reads the file again, so it must still be the one that was checked.)
- **Each model leaves the memory 15 minutes after its own last job.** Else an old version of a model stays as long as
  any app uses the service.
- **Two models:** one `Engine` for each SHA-256. They do not know each other. The second one runs on the processor when
  the card has no room.

| Row | Why | Test | Turn off to prove it |
|---|---|---|---|
| Two apps, the same SHA-256: one worker | S | Count the workers | - |
| A wrong file is never used | W | One changed byte: 409. Again after a new start | The check: it loads |
| Nobody can change or delete a file in use | W | Write, delete, rename the folder: refused. After its time without a job: works | The open file: it can be changed |
| `../` or a full path in the name | W | 400 | The letter check: it leaves the folder |
| A second model file | P: two apps update at different times | Both get text | - |
| Same name, other SHA-256 | W | 409, never the other file | - |

## Order of jobs (slice 2)

| Row | Why | Test | Turn off to prove it |
|---|---|---|---|
| After two stops a job is stopped only by `live` | P: in one minute with captions, 15 saved pieces were stopped 117 times | Captions every 50 ms and one background job of 1 second. It gets done in 5 seconds | The rule: never done |
| A good job on the card sets its failures back to zero | P: a service can live all day, and today two failures in a day turn the card off | Crash, good job, crash, good job: the card still works. Two crashes in a row: it is out | The reset: it is out after the second crash |

## Worker (slice 2)

- **Word list** (`hotwords`). There are two ways: `cohere_v2_set_hotwords` (simple, also in the main version of
  CrispASR), and `cohere_v2_spotter_create` with `cohere_v2_set_spotter` (only in the Kiita copy). Measure both first,
  with 10, 100, 1,000 and 10,000 words: how many names get right, how many other words get wrong, and the time. **Rule,
  written down before the run:** the simple way wins when it gets at least as many names right and at most one more word
  wrong. If a long list is slow, say so before you build a way around it.
- The list goes to the worker after the job line, before the sound, never in the command line. The pipe in `child.cpp`
  grows from 1 to 4 MiB, so that both fit. **Set the list at the start of every job, also an empty one.**
- **`suspect`.** The patch sets `hooks::suspect` in one place in `cohere_v2.cpp`: the loop `for (auto& st : done)` (line
  4289), where only the text that is kept is left. True when `excessive_repetition(st.ids)`, or when `st.ids` is as long
  as `greedy()` allows. The worker clears it before each job and sends it with `done`.
- **Slow start on a full card** ([decision 8](decisions.md#8-vulkan-for-every-card-cuda-as-the-exception)):
  1. The front sets `GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM=1` (built in slice 1, because test 1 measures the memory with
     it).
  2. The worker reads the Windows counter `\GPU Process Memory(pid_<own number>_*)\Shared Usage` with PDH before the
     line `ready` and after each job. More than half of the size of the model file: the line says `"slow":true`. Not
     `QueryVideoMemoryInfo`: it does not see it.
  3. Still slow after 5 minutes, 2,000 MiB of the card free and no job waits: the front starts a new worker. This is no
     failure of the card.

| Row | Why | Test | Turn off to prove it |
|---|---|---|---|
| A word list changes only its own job | W: else the names of one app get into the text of the other | A job with a list, then the same job without: the text of a new worker. Again with a stop in the first job | The empty list: the word stays |
| A public clip with a rare name, 5 times with and without the list, on the card and the processor | P | The name is right with the list | - |
| The check finds a slow start, and it does not stay | P: 15 of 38 starts on a nearly full card were slow | The real card with 1,050 to 1,550 MiB free, a build without the switch. Then a fake worker that says `"slow":true` once | The check. The new start |
| The switch works | P | The same card, 12 starts, none slow | The switch: 15 of 38 were slow |
| Text and word times stay the same | W | All clips of the comparison, card and processor | - |

## The eight tests, with the real model

Write each pass line down before the run. Each run saves its raw values. Only one heavy job at a time on the computer.

| # | Test | Pass | Slice |
|---|---|---|---|
| 1 | Card memory with one client, two clients, and two private copies, after the same work | Two clients take at most 100 MiB more than one, and at least 300 MiB less than two private copies | 1 |
| 2 | Two clients start at the same moment, and the first one closes | One service, one loaded model. The second one gets all its texts. 20 rounds | 1 |
| 3 | A dictation during background pieces of 30 s, and during captions of two speakers | Next to the same work, not clearly later than with own copies ([decision 7](decisions.md#7-three-priorities-and-a-stop-inside-a-piece) has the numbers for "clearly"). 200 dictations for each way and load, in turns | 1 |
| 4 | End the worker in the middle of a piece | Status 200 from the processor, the same text as the processor alone. 10 moments | 3 |
| 5 | Fill the card before the load. Then free it. Then fill it after the load | Before: the processor answers in 5 s, and the card is back in 60 s. After: jobs go on, at any speed. No slow card stays in use | 3 |
| 6 | Wrong file, wrong key, web page, foreign program on the old port | Refused, and the foreign program got no sound and no key | 3 |
| 7 | Text and word times | The same as from the program before phase 2, also after a stop and after a job with a word list | 3 |
| 8 | Search for the spoken words in all files of the service | Nothing. First the test writes one of the words into `log.txt`, and the search must find it | 3 |

**Stop rule.** Test 1 saves less than 300 MiB, or another test fails: no app uses the service. Say so at once.

**Reviews.** After each slice, on a fixed commit. Each reviewer gets one question, and one of them only this: what can
be removed? A finding counts only with a failing test or a run that shows it. At most three rounds for each slice.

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
- Old versions stay on the disk (70 MB each) until phase 3 has a rule for them.
- Nobody has asked the owner of CrispASR if they want our stop ([decision
  1](decisions.md#1-build-our-own-small-service-for-speech-only)).
