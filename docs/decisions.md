# Decisions

Each part says what we chose, what else was possible, the proof, what it costs, and what would change our mind. All
links were read on 23 December 2026. "Measured" means on one laptop: Windows 11, Intel i9-14900HX, NVIDIA RTX 4060
Laptop (8 GB), driver 621.24. Other computers can be different. "Estimate" means nobody measured it.

**Words.** *Card*: graphics card. *Vulkan* and *CUDA*: two ways to use it, CUDA only for NVIDIA. *Piece*: up to 30
seconds of sound, one job. *Front* and *worker*: see part 3. *Render*: a program that draws 3D pictures and fills the
card.

**First: is it worth it?** Not for the memory of two apps alone. Two apps on one service took 630 to 667 MiB of card
memory. Two copies of this program took 1,189 to 1,292 MiB for the same work. So sharing saved 522 to 662 MiB (measured,
test 1). It saves that only while both apps use the model, and nothing in the rest of the day. The apps of today have
other copies than this program, so phase 4 measures again what they save. For two apps alone we would not build it. We
build it as an open project for many apps: ten apps on one service took 630 MiB, no more than one app.

| # | Choice |
|---|---|
| 1 | [Build our own small service, for speech only](#1-build-our-own-small-service-for-speech-only) |
| 2 | [C++, one program](#2-c-one-program) |
| 3 | [One front process and one worker](#3-one-front-process-and-one-worker) |
| 4 | [A local web address with the OpenAI route](#4-a-local-web-address-with-the-openai-route) |
| 5 | [One command finds it, a proof makes it safe](#5-one-command-finds-it-a-proof-makes-it-safe) |
| 6 | [A model is a file with a SHA-256](#6-a-model-is-a-file-with-a-sha-256) |
| 7 | [Three priorities, and a stop inside a piece](#7-three-priorities-and-a-stop-inside-a-piece) |
| 8 | [Vulkan for every card](#8-vulkan-for-every-card) |
| 9 | [The app chooses the device](#9-the-app-chooses-the-device) |
| 10 | [One program for all apps and a safe switch after an update](#10-one-program-for-all-apps-and-a-safe-switch-after-an-update) |
| 11 | [Apache-2.0](#11-apache-20) |
| 12 | [Word lists: the simple way](#12-word-lists-the-simple-way) |
| 13 | [An open connection keeps a model loaded](#13-an-open-connection-keeps-a-model-loaded) |
| 14 | [Updates need our signature](#14-updates-need-our-signature) |
| 15 | [Text models with the released llama-server](#15-text-models-with-the-released-llama-server) |

## 1. Build our own small service, for speech only

**Chosen:** a small own front around the CrispASR library, which does the speech work. We do not call it a standard. **Speech only until 0.4.** Since 0.5 it
also has text models, because apps load the same small LLM twice too ([decision 15](#15-text-models-with-the-released-llama-server)). The rest of this part is the state of 0.1.

**Why not use or extend another project?** We need eight things together: the model Kiita Nano on Windows, word times, a
word list per request, an order of jobs with a stop inside a piece, the same piece on the processor when the card fails,
start without setup, the exact file, and a license that every app can ship.

| Project | Has | Misses |
|---|---|---|
| [CrispASR](https://github.com/CrispStrobe/CrispASR) (MIT) | **The nearest.** Our exact model file, word times, [word lists per request](https://github.com/CrispStrobe/CrispASR/pull/689), a web address | Order of jobs, stop (["runs to the end"](https://github.com/CrispStrobe/CrispASR/issues/615)), a service that ends itself and that apps can find, backup for the same piece, a sign for suspect text |
| [`llama service`](https://github.com/ggml-org/llama.cpp/blob/24cb049969/tools/server/README.md#service-mode-run-as-daemon) (MIT) | One service per user, start without setup. The same idea for text | Kiita (another file format), [word times](https://github.com/ggml-org/llama.cpp/issues/35660) (asked for on 23 December), order of jobs ([closed, not merged](https://github.com/ggml-org/llama.cpp/pull/32219)) |
| [audio.cpp](https://github.com/0xShug0/audio.cpp) (Apache-2.0) | The base model, word times, word lists and [a stop](https://github.com/0xShug0/audio.cpp/pull/1838) (both newer than its last release) | Kiita, order of jobs ([first in, first out](https://github.com/0xShug0/audio.cpp/blob/058088b8f0b43967eb1a3aece4ad3287caa1384b/app/server/README.md?plain=1#L1097)), service life. After a stop it loads the model onto the card again |
| [VoiceStudio](https://github.com/debpalash/VoiceStudio) (AGPL-3.0) | A speech service for other apps, with many users | Kiita, order of jobs. Some companies avoid the license (our guess) |
| [Lemonade](https://github.com/lemonade-sdk/lemonade) (Apache-2.0) | Good installers, many engines | Kiita, word times, [CUDA for speech](https://github.com/lemonade-sdk/lemonade/issues/3422), order of jobs |
| [LocalAI](https://github.com/mudler/LocalAI) (MIT) | Many engines | Its speech engine is [not built for Windows](https://github.com/mudler/LocalAI/blob/135f865ddf/.github/backend-index.json) |
| [inferd](https://github.com/3rg0n/inferd) (MIT) | The same idea: one warm copy | Speech |

We also read speech.cpp, transcribe.cpp and siren. siren has an order of jobs, but no license and no Windows.

**We tried CrispASR** (version 0.8.61, processor, one public clip of 9 seconds). It gave the same text as our engine,
with word times. Two of 21 words were wrong, and a word list corrected one of them. So it can do the speech part, and
that is why it is our engine. It misses the part that several apps need. To add that to CrispASR takes about 1,050 to
1,650 new lines (estimate), and its owner decides. Our own program had the order of jobs, the stop and the backup
already, in about 900 lines.

**A third way, not decided:** offer only our stop to CrispASR (100 to 200 lines, estimate) and keep our own front. Then
our patch gets small. We have not asked the owner of CrispASR anything.

Today we build an older copy of CrispASR with extra parts for Kiita. Our word list does not need them ([decision
12](#12-word-lists-the-simple-way)). So later we may be able to follow the main version.

**Our patch also corrects word times next to a long pause.** The model gives each word a score for every 80 ms. In a long
pause, silent or with noise, the scores can be 10 times as far apart as in speech and mean nothing. So a word could get a
time up to 21 s wrong. The original model code has the same error. With our patch, such a part of the pause gets a word
only when the words do not fit without it. The text stays the same, except with `hotwords_mode=checked` ([decision
12](#12-word-lists-the-simple-way)): that way uses the word times to check a name.

The limit is a standard deviation of 60, measured with Kiita Nano only. Inside normal words we saw at most 41 (28 December
2026: about 33,000 parts of 80 ms, 14 languages, also clipped and noisy speech), in pauses up to 709. Only words with very
quiet parts (-70 dBFS or less) went over it. The model does not write most of them, and the others got no worse times than
before.

**Or no service at all:** each app unloads its own copy after some minutes without work. That frees the card for the
rest of the day, as the service does too. It saves nothing while both apps work, and the first dictation after a break
waits 1.3 to 3 s for the model, or uses the processor. **For two apps this is the cheapest way.**

**Costs:** the lines above, and 200 to 300 lines in the first two apps (estimate). Then years of care: new versions of
the engine, new cards, security. Each change needs the eight tests of the plan and a check in each app.

**What would change it:** CrispASR gets an order of jobs, a stop and a background mode: then we use it and end this
project. Or audio.cpp or llama.cpp gets all that and Kiita. Or no second app uses the service three months after phase
4: then one copy per app is simpler. We look again before the first public release.

**Not checked:** CrispASR on a graphics card. We ran none of the other programs, so their speed and quality are not
known.

## 2. C++, one program

**Chosen:** C++20. The front and the worker are one program. Our own code is about 1,300 lines (without comments and
empty lines). It uses 12,800 lines of CrispASR and a web library of 26,000 lines,
[cpp-httplib](https://github.com/yhirose/cpp-httplib) (MIT), which Lemonade and CrispASR use too.

**Else:** Go or Rust for the front. That is possible and safer against memory bugs, because the front talks to the
worker only over a pipe. We keep C++ because this front exists and is tested, and one language and one build are less
work.

**Costs:** memory bugs are possible in the part that reads requests. So the front stays small, takes only one sound
format, and refuses everything else. cpp-httplib had [23 published security
notes](https://github.com/yhirose/cpp-httplib/security/advisories); none names our version 0.71.0. (0.72.0 is newer. Its
security fixes are for TLS, which we do not use.) Somebody has to watch that list. A test sends 1,000 broken requests.

**What would change it:** a memory bug that a stranger can reach in the front.

## 3. One front process and one worker

**Chosen:** the front never loads a card library. The worker holds the model and is a child of the front.

**Else:** one process for all. Simpler, and a little faster to start. But a crash in a card driver then ends the web
address, and all waiting jobs are lost.

**Proof (measured):** when the worker is killed in the middle of a 27 s piece, the same job comes back from the next
worker with status 200. The front stays. The test `a job goes on after a crash` checks it without a model.

**Costs:** sound goes through a pipe once more, about 1 MB for 30 seconds. The cost in time is not measured alone.

**Normal memory (measured 24 December 2026, model on the card):** Windows has promised 1,400 to 1,700 MiB of private
memory to the worker. Only 150 to 260 MiB of it are in RAM. One look after 111 jobs:

| Part | Promised | In RAM |
|---|---|---|
| The card driver, about as big as the card memory | 653 MiB | 24 MiB |
| One block of the engine, nearly unused | 631 MiB | less than 0.1 MiB |
| All other parts | about 340 MiB | about 230 MiB |

By its size, this block is the list for up to 32,768 work steps (our reading, not checked in the source of the engine).
There is no second copy of the model in RAM. The highest value of the worker was 524 MiB of RAM, here with the part that
other programs share. That was probably while the model loaded. On the processor it keeps about 520 MiB in RAM. The
front takes 2 to 7 MiB.

When Windows needs RAM, it can take back nearly all of an idle worker. We forced this once, on a computer with free RAM:
1 MiB was left, and the next job, 8 seconds later, took 312 ms in place of about 190 ms. When RAM is really short, it
can take longer. We did not measure that.

After 45 seconds of the same work, 3 runs each. Counted are the front and the worker of each service, not the apps. RAM
that other programs share is left out: 73 to 86 MiB for one service, 146 to 159 MiB for two own copies.

| | One app | Two apps, shared model | Two apps, own copies |
|---|---|---|---|
| In RAM | 227 to 230 MiB | 193 to 266 MiB | 391 to 441 MiB |
| Promised | 1,596 to 1,598 MiB | 1,505 to 1,631 MiB | 3,122 to 3,178 MiB |

So sharing saved RAM in every run, but how much is not sure. Our rule for the table in the README was: the values of one
case are at most 10% or 30 MiB apart. In RAM they were 73 MiB apart with the shared model and 50 MiB with own copies. So
RAM is not in that table.

**What would change it:** a year of use without one lost worker.

## 4. A local web address with the OpenAI route

**Chosen:** `POST http://127.0.0.1:PORT/v1/audio/transcriptions` with a key.

**Else:** a named pipe on Windows and a Unix socket elsewhere. No web page and no proxy reaches them, so many checks are
not needed, and [Node can do both](https://nodejs.org/api/net.html). But each language does it in its own way, and an
OpenAI library needs extra code for the connection. With a web address, an app can keep its OpenAI library: it changes
the address and the key, asks for the proof before each job, and turns off "send again" and the proxy. (With one of them
on, a wrong program can get the sound. We tested it.)

**Costs:** web pages can try to reach a local address. A random port does not help ([what happened to
Ollama](https://gitlab-com.gitlab.io/gl-security/security-tech-notes/red-team-tech-notes/ollama-driveby/)). So every job
needs the key, and a web page does not know it. The library also shares its port with other programs by default; we turn
that off.

**Limit:** each waiting job holds one of the 128 threads of the web library. So at most 48 jobs wait, and the next one
must ask again. (With 48 waiting jobs and 64 threads, 60 slow connections held up the proof for 5.9 s. With 128 threads
it took 2 ms. Measured with a small copy of the front.)

**What would change it:** a common local address for AI models that many apps support.

## 5. One command finds it, a proof makes it safe

**Chosen:** the app runs `modelkettle connect` from its own copy of the program. The command finds the service or starts
it, and prints the address and two keys. Before each job, the app asks the service to sign a random number
(HMAC-SHA256). Only then it sends sound.

**Else, for finding it:** each app reads a file with the address, and starts, unpacks and repairs the service by itself.
Our first two drafts did that. Two reviewers wrote a client from the text. The second one had 415 lines, and 190 of them
were for this. Both found cases that made a good client fail: a damaged folder that nobody repairs, one crash that
counts four times, a service that hangs. With one command this code exists once, and we can test it.

**Else, for trusting it:**

| Way | Problem |
|---|---|
| A fixed port | Another program can take it. Two users on one computer need two |
| No proof | The service ends, another program gets its old port, and the app sends it the user's voice |
| Ask the system who owns the port | Different on each system, and needs native code in many apps |

**One file for the lock and the address.** The service holds `service.txt` open while it lives. So there can be only one
service, other programs can read the file but not change it, and Windows deletes it when the service ends, also after a
crash. On other systems `flock` can do the same. **Costs:** each app starts a program once, and again when the service
is gone. And about 15 lines for the proof, with one short request before each job. An app that may not start programs
cannot use the service. When no service runs, the first text comes 2.5 s after the start (the middle of 20 rounds with
two apps, worst 3.9 s).

**Two keys, not one.** A review found a hole in the first draft: with one key for both, a program of another user on our
old port could get the key from one job and then sign every proof. The second key is never sent.

**What it does not do:** a bad program of the same user can read the keys. That program can read the user's other files
too. And an app that opens a second connection for the job has a short moment between the proof and the job. When the
service ends just then, and a program of another user takes its port, that program gets this one job and the old key. So
the contract asks for one connection for both.

**What would change it:** a simple way in every language to see which user answers.
## 6. A model is a file with a SHA-256

**Chosen:** `owner/repo@<commit>/<file>#sha256:<hash>`. The service never uses another model. It looks first in its own
folder, where an app can put a hard link to its file, and then in the Hugging Face folder of the user, because other
programs put their models there too. It checks the hash at each load, and no job runs before the hash is right. While a
model is loaded, nobody can change its file: a worker that starts again must get the same one.

**Else:** short names such as `kiita` or `latest`, as Ollama and LM Studio do. Easier to type. But then two apps mean
different files with the same name, or one app changes the text quality of the other with an update.

**Costs:** long names, and two apps with different versions of a model load two copies. A new model version saves memory
only when both apps move to it. The hash of 367 MB took 0.43 to 0.48 s in a script with the same Windows function (4
runs, the file was in the memory of the computer). It runs next to the load of the model, which takes longer.

**What would change it:** nothing for the name. Many files per model need one more rule.

## 7. Three priorities, and a stop inside a piece

**Chosen:** `live`, `interactive`, `background`. A higher job stops a running lower one before the next step on the
card.

**Else:** first in, first out, like most servers. Then a dictation waits for the rest of a piece of saved sound. A whole
piece of 27 s takes 0.2 to 0.4 s on the card with other programs running (worst 0.6 s), and 1.3 to 4.2 s on the
processor. Two priorities are not enough: captions must stop saved work, and a dictation must stop captions.

Or no stop, and saved sound in pieces of 10 s. A dictation then waits at most about 0.14 s on the card (0.25 s in 1 of
10 cases) and 0.6 to 2.4 s on the processor, in the middle about half of that (estimate). That needs no change in the
engine.

**First tests, one test program that sends both kinds of work** (23 December, Vulkan, the time until a dictation of 4 or
10 s started):

| Other work | At most 100 ms | At most 50 ms | Middle | Worst |
|---|---|---|---|---|
| Saved sound, pieces of 30 s, two short runs | 39 of 40, 40 of 40 | 37 of 40, 37 of 40 | 7 and 11 ms | 105 ms |
| Saved sound, pieces of 30 s, long run | **200 of 200** | 190 of 200 | 6 ms | 87 ms |
| Saved sound, pieces of 15 s, short and long run | 40 of 40, 200 of 200 | 40 of 40, 200 of 200 | 6 ms | 47 ms |
| Captions of two speakers, pieces of 1 to 12 s, two short runs | 40 of 40, 40 of 40 | 40 of 40, 40 of 40 | 0 ms | 39 ms |

**With two test programs, each one its own process as an app is** (24 December; for most of them another program used
the card too): 2,685 of 2,725 dictations started within 100 ms (98.5%). 17 came later than 250 ms, and 3 of them later
than 1 second. The worst one took 8 seconds: the card stood still, probably because a render loaded its scene. The
service gave it up after 5 seconds, and the processor did the job. These numbers and the next table are from the program
before the rule "after two stops only `live`" (see Costs).

**Is that because of the sharing?** We asked the same with own copies: each program has its own service and its own
model, as apps do today. The same sounds and the same load, in turns. The number is the time from the call to the
**text**, minus the normal time of this sound. The normal time is the middle of the rows "Nothing": 105 ms for 4 s, 190
ms for 10 s.

| The other app does | With | Dictations | Late by more than 100 ms | Late by more than 250 ms | Middle | 95 of 100 under | Worst |
|---|---|---|---|---|---|---|---|
| Saved sound, pieces of 30 s | own copies | 250 | 61 | **16** (6.4%) | 30 ms | 356 ms | 1025 ms |
| Saved sound, pieces of 30 s | one shared model | 300 | 41 | **19** (6.3%) | 11 ms | 349 ms | 856 ms |
| Captions of two speakers | own copies | 225 | 21 | **2** (0.9%) | 2 ms | 151 ms | 360 ms |
| Captions of two speakers | one shared model | 225 | 22 | **1** (0.4%) | 0 ms | 141 ms | 296 ms |
| Nothing | own copies | 125 | 9 | **0** (0.0%) | -7 ms | 114 ms | 195 ms |
| Nothing | one shared model | 125 | 7 | **0** (0.0%) | 6 ms | 100 ms | 179 ms |

Both ways have late dictations, and about as many: 18 of 475 with own copies, 20 of 525 with the shared model. So we saw
no sign that sharing is the reason. In each way one block of 25 ran on the processor, because the card was nearly full
when the service started. Most of the late ones are from there. On the card alone, next to saved sound, 1 of 225 were
late by more than 250 ms with own copies, and 2 of 275 with the shared model. A render ran during all of it, so we do
not know the same for a calm computer.

**The goal: next to the same work, a dictation with the shared model is not clearly later than with an own copy.**
*Clearly* means at least 3 more of 200 that are late by more than 250 ms and also two times as many, or 50 ms more in
the middle or in "95 of 100". The program reaches it.

**We changed this goal two times after a measurement, and you should know it.**

1. The first goal was: 19 of 20 dictations start within 50 ms. Next to pieces of 30 s it was 264 of 280 (94%). Nobody
   notices a tenth of a second at the start of a dictation. For 50 ms we would have to ask every app for shorter pieces.
2. The second goal was: 19 of 20 within 100 ms, and none later than 250 ms, on a card with room. The two test programs
   reached the first half and **failed the second half**. Apps with own copies have late dictations too. So this goal
   measured the computer and not the service.

**The same again with the program of today** (24 December, renders most of the time, 200 dictations for each line). The
normal time is again the middle without other work (100 dictations for each way, none late by more than 250 ms): 115 ms
for 4 s and 214 ms for 10 s.

| The other app does | With | Late by more than 100 ms | Late by more than 250 ms | Middle | 95 of 100 under | Worst |
|---|---|---|---|---|---|---|
| Saved sound, pieces of 30 s | own copies | 0 | **0** | 1 ms | 33 ms | 70 ms |
| Saved sound, pieces of 30 s | one shared model | 3 | **0** | -13 ms | 46 ms | 133 ms |
| Captions of two speakers | own copies | 1 | **0** | -13 ms | 39 ms | 108 ms |
| Captions of two speakers | one shared model | 0 | **0** | -12 ms | 26 ms | 63 ms |

It reaches the goal. Own copies had no late ones this time either, so we do not say that the program got faster. After
the first 100 next to saved sound, "95 of 100" was 56 ms higher with the shared model, more than the 50 ms of the goal.
The goal asks for 200, so we ran 100 more for each line and counted all of them.

**On a full and busy card** (24 December, a render took the card to about 100% and nearly all of its memory, 200
dictations for each line next to saved sound). The normal time in this state was 167 ms for 4 s and 331 ms for 10 s.

| With | Late by more than 100 ms | Late by more than 250 ms | Middle | 95 of 100 under | Worst |
|---|---|---|---|---|---|
| own copies | 34 | **25** (12.5%) | -4 ms | 549 ms | 3964 ms |
| one shared model | 53 | **22** (11%) | -4 ms | 372 ms | 5643 ms |

Here a dictation is often late, both ways. Most likely the render is the reason: without another app that sends work, 30
of 150 were late by more than 250 ms with own copies and 12 of 150 with the shared model. After the first 100 the shared
model was clearly later (10 against 4). Here too we ran 100 more for each line and counted all of them.

**From another program** with the same model, on CUDA, 22 December: half of 22 stops took 8 ms or less. The worst took
558 ms, while a render used the card.

**Known limit:** a stop waits for the running step of the card. In that other program, with clips of 11 to 19 s, the
longest step took 0.04 s on a calm card (worst 0.14 s) and 0.13 to 0.14 s on a busy one (worst 0.3 s). Shorter pieces of
saved sound make this step shorter.

**Costs:** a stopped job starts from zero. In a test of one minute with captions, 15 saved pieces were stopped 117
times. So after two stops only `live` can stop a job.

**What would change it:** a computer where the shared model is clearly later than an own copy. A dictation app should
keep its own copy there.

## 8. Vulkan for every card

**Chosen:** Vulkan comes with the program and runs on NVIDIA, AMD and Intel cards. A Windows app can ask for CUDA
with [separate files](contract.md#optional-cuda-files-on-windows). The service checks their hashes once per worker
before it loads the library. It does not get them from another app. This keeps the default download small.

**Until 0.3 an NVIDIA card used CUDA** when an app on this computer shared its CUDA files with the service. This is gone:

- The same card worked in two ways on two computers. In the names test of [decision 12](#12-word-lists-the-simple-way) 322
  of 326 texts were the same with both. The others differed only in capital letters or a comma.
- The service had to find, check and remove 1.39 GB of files, and each app had to share them.
- The files fit only one version of GGML. With a new one, each app has to bring new files.
- The first start takes longer when the driver builds its programs: 165 s with CUDA, 33 s with Vulkan (one start each, RTX
  2060).

**Else:**

- CUDA when an app shares the files, as before. It is faster on some cards (first table).
- CUDA on every NVIDIA card. It needs 1.39 GB of files on the disk (a download of 769 MB). It does nothing for AMD and Intel
  cards, so we need Vulkan in any case.

**Proof (measured).** A second laptop: Windows 11, AMD Ryzen 9 4900H, NVIDIA RTX 2060 (6 GB), driver 555.97, 25 December
2026. 48 public clips, 215 jobs for each program, in turns. The computer was quiet (processor under 31% in all samples,
the card at 0% before the run), and all three were loaded at the same time.

| Middle time of a whole job (95 of 100 under) | CUDA | Vulkan | The dictation app's own program with CUDA |
|---|---|---|---|
| 3 s of sound | 64 ms (117) | 82 ms (98) | 60 ms (83) |
| 12 s of sound | 136 ms (162) | 211 ms (265) | 132 ms (155) |
| 25 s of sound | 248 ms (299) | 368 ms (444) | 246 ms (284) |
| Card memory of the program after the test, its own + shared | 637 + 78 MiB | 497 + 49 MiB | 635 + 78 MiB |

All three wrote the same text in 48 of 48 clips. The setting `CRISPASR_COHERE_V2_DIRECT_CONV` makes the difference. In an
earlier run on a busy computer CUDA without it was as slow as Vulkan (292 against 290 ms for 12 s of sound, with it 192)
and took 218 MiB more. So we now turn it on for all cards.

**The numbers of the first laptop** (RTX 4060) are without this setting on CUDA, so they do not tell how fast CUDA is there
now. The card had room, and other programs ran too. First three rows: the middle of 45 pieces, 22 December. Next three: 20
fresh starts each, 23 December, the same clip of 30 seconds six times per start. Last row: two speakers for a minute, in a
test program with the same engine:

| | CUDA | Vulkan |
|---|---|---|
| 4 s of sound (9 of 10 under) | 78 ms (107) | 76 ms (151) |
| 10 s of sound (9 of 10 under) | 140 ms (188) | 138 ms (252) |
| 27 s of sound | 332 ms | 303 ms |
| 30 s of sound, 20 fresh starts | 338 ms | 304 ms |
| Slowest of these 20 starts | 497 ms | 468 ms |
| Card memory of the program after a start | 835 to 843 MiB | 503 to 527 MiB |
| Captions, 9 of 10 words under | 1.1 s (card 33% busy) | 1.1 s (card 94% busy) |

So both are about the same in the middle, and the slow answers are slower on Vulkan. The first caption run on Vulkan was
worse (4.0 to 4.3 s): one piece took 4.6 s, most likely because the driver built its programs. The engine does that at
its start. Background jobs were as fast as others in a short run (24 pieces).

**Two older and smaller tests say something else** (24 and 12 pieces): CUDA was about twice as fast there. A render or
the priority of the test program can be the reason. In the second one a new Vulkan worker was slow too and then got fast
by itself. We do not know more.

**The problem of Vulkan on Windows: slow starts.** When the card is nearly full while the model loads, Windows can put
the model into the memory of the computer. The card library does not notice. The program then works, but 3 to 9 times
slower. It stays slow while the card is nearly full (23 seconds in the longest test, with 1,090 MiB free). When the card
had room again, Windows moved the model back by itself, and it was fast again. We saw this two times.

| Free card memory just before the start | Vulkan as it is | Vulkan with the switch (below) |
|---|---|---|
| 3,000 MiB or more | 0 of 27 slow | 0 of 5 slow |
| 1,650 to 3,000 MiB | 0 of 2 slow | not tested |
| 1,050 to 1,650 MiB | **15 of 38 slow** (0.9 to 2.4 s for 30 s of sound) | **0 of 31 slow** |

*Slow* means at least three times the normal time. We do not know why some starts with the same free memory are slow and
others not. CUDA was never slow in 24 starts, but all of them had more than 2,200 MiB free. **What we do about it:** we
set `GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM=1`. The model then goes to card memory that the processor cannot see. It costs
nothing that we could measure: 252 against 271 ms on a free card, 5 starts each. The slowest start with it took 771 ms,
with a render on the card. The text stayed the same: 34 clips, 789 words, no difference. The finished service had 12
good starts of 12 on the nearly full card (24 December). In 3 more tries the card had too little room, and the processor
did the first job (in two of them all four jobs).

**What we do not do:** look for slow starts and start again. With the switch there was no slow start left, so only a
made-up one could test it. If one comes, the jobs still get done: 0.9 to 2.4 s for 30 s of sound. **Or** a higher limit
for a start on the card (2,000 MiB in place of 1,024). No start with that much was slow. But then the card
refuses the model more often.

**Costs:** on some cards a dictation is slower than with CUDA. On the RTX 2060 the middle was 211 ms and not 136 ms for 12 s
of sound.

**Not checked:** other cards, other drivers, Linux. On Linux the driver may refuse the memory.

**Still open:** how to supply the optional files and how much the file checks add to the first start.

## 9. The app chooses the device

**Chosen:** a job or hold says `gpu`, `vulkan`, `cuda` or `cpu`. The service loads the model there and nowhere else. When that fails, the app gets an
error with a fixed reason and decides. The service changes no device and tries nothing again.

**Until 0.3 the service did this by itself.** When the card was full, missing, broken or too slow, the same model did the job on
the processor, and the card started again after pauses. Why this is gone:

- The service has one task: apps share one loaded model. Where a model runs is a choice of the app, and so of its user.
- A model for the processor is often another one, with other text. An app can use its own there.
- It needed rules for pauses, failures and late cards that nobody could see from outside.

**Else:** the service changes the device and tells it in the answer, as before. An app that does not want this had no way
to say so.

**What an app must know.** Many apps want the processor only when there is no card. The
[device errors](contract.md#6-when-something-fails) distinguish a missing, full or failed card, missing or wrong CUDA
files and another library in use.

**One card copy.** A generic request shares the card library already in use or starts Vulkan. An app that needs a
specific library must name it. A conflicting request gets the name in use. The app can accept it or wait for the other
jobs and holds to end. This keeps an app from losing its loaded worker when another app starts.

**Card and processor are two copies,** and the two do not wait for each other. It costs about 520 MiB of RAM next to the card
memory.

**Proof (measured):**

| | Card (Vulkan) | Processor, 4 threads |
|---|---|---|
| Ready after | 1.3 to 3 s, on a nearly full card up to 13 s, after a change of the program 2 to 8 s, very first start 20 to 33 s | 0.4 to 0.7 s |
| 4 s of sound | 76 ms | 566 to 579 ms |
| 10 s of sound | 138 ms | 857 to 1,000 ms |
| 27 s of sound | 303 ms | 2,298 to 2,531 ms |

The card times come from 45 pieces each, the processor times from 2. In another test (4 pieces each) the processor took
0.2 to 1.2 s, 0.6 to 2.4 s and 1.3 to 4.2 s. The high numbers are from a full computer.

- At the very first start the driver of the card builds its programs. After a driver update it does this again (not tested),
  so we allow 10 minutes.
- A job of 10 s has 7 seconds for its first text. Only when a repair begins, it gets the long time (100 s). The first
  draft gave that long time to each job that allowed a repair. Then a card that hangs cost a dictation 62 s, not 6.6 s.
- After a reset of the driver, the next call of the card library gives an error and the worker ends. The job gets 500, and
  the next one loads the model again.
- A program that ends in the middle of a job on the card can make the driver fail. On the second laptop (RTX 2060, driver
  555.97) the driver wrote an error 11 ms after we had ended a service in a job. On 25 December 2026 this was 1 of 10
  such ends, and 0 of about 120 ends without a job. So the service ends a worker only after its job, also when it changes
  its version or when the user removes it. Both also wait for a model to finish loading. Removal gives the service
  5 seconds in total, then ends it even during a job or a load. A worker that does not answer in time can also be
  stopped in the middle of a job.
- A sleep of the computer is no failure of the card: the time limits of a job count at most 1 second between two looks
  at the clock.
- A card needs 1,024 MiB of free memory for a start. On the first laptop the program took 500 to 681 MiB. We ask the
  NVIDIA driver for the free memory, because on Windows the card libraries tell what the program may use, not what is
  free (7,106 against 3,613 MiB).

**Graphics units inside a processor** are left out today. The one in this laptop gives the same text. On a busy computer
it is 1.8 to 2.9 times faster than the processor, on a free one it is slower for short sound. We must first test that it
does not slow down the screen.

**Costs:** each app has to handle the device errors. After a failure a text comes later: the app sends the sound
again, and the model loads first.

**What would change it:** apps that all write the same lines for this.

## 10. One program for all apps and a safe switch after an update

**Chosen:** modelkettle has its own releases. One app gets the ZIP of one release and runs `connect` from it. This puts
the program into `.modelkettle` in the user's home folder at a fixed path. Other apps can use it there and run their
own engine when it is missing. The installing app downloads the ZIP or has it in its own installer. Then it works without
internet, and the app needs no code for a download. Only the program at the fixed path runs, and it belongs to no app.

**Until 0.2 each app brought a copy** of 70 MB. A security fix then reached the user only with a new version of one of the
apps, and an app that held a model kept the old service for days. A ZIP inside an installer does not bring this back: it is
only for the first install and for a repair of the same version, and the user updates the program itself.

**After a requested update.** The old service starts the new one next to itself and goes on. The new one loads the same
models and does a silent job. Then it writes its address over the old one. We looked at four ways:

| Way | Problem |
|---|---|
| The old one ends when no app holds a model and no job runs (0.2) | A dictation app holds the model all day, so this never happens |
| The service tells each app that a new version waits, and the app lets go between two dictations | New code in each app, and an app that does not do it keeps the old version |
| End the old one in a quiet minute, then start the new one | The service cannot see that a person speaks. A dictation of 20 s without drafts has no job until its end, and then the text waits 2.5 to 3.9 s for the model |
| **Load the new one first** | Two copies of the model are on the card for some seconds. Without room for two, the change waits |

**Both have the lock during the change.** The new one gets the open file `service.txt` from the old one. So there is no
moment without a lock, in which a `connect` could start a third service. When the old one ends before the new one has
done its silent job, the new one ends too, and the next `connect` starts a service. When the new one crashes, the old
one writes its address again.

**Which version starts.** A version gets the mark `works` after its first good job. During a change it must first pass a
silent job with every loaded model. A downloaded version has a `pending` mark until then. A normal `connect` skips it,
even when the old service has never done a job. That keeps the first dictation out of an untested update. When the card
has no room for a second copy or the new version lacks the CUDA files, the silent job runs on the processor,
and the change waits. It is no sound of an app, so
this does not break the rule in part 9 about the device. A failed change leaves a `failed` mark. Older programs could leave
both marks when one model worked and another failed. So `connect` prefers the newest working version, then untried ones,
then those with `failed`, even if they also have `works`. The service tries a failed change again after a week. The
computer might have slept during the change. One failure should never stop a security fix forever.

**A good text job does not prove speech (0.5).** With only a text model loaded, the test of a change says nothing about speech. The first
good speech job leaves a second mark, `speech`. When a speech model that we have tested does not load or its program ends in a version without this mark, the version gets the
mark `failed`, if an older one can start. So the older one starts at the next restart and does not change back for a
week. 0.4 follows the same marks. Without an older version there is no `failed` mark: a requested update would refuse to repair it. We did not choose a switch back at once: the
service would need a second way to change, and a single bad sound would end the text models of all apps.

**Only tested model files count.** An app can name a wrong or damaged file with its own SHA-256, and the engine then fails like a broken version. The service has checked
the SHA-256 anyway, so a short list of our tested files in the engine tells the two apart. It reads no file format. With another
speech model a broken version stays, which is the safe side. A new speech model in the README needs its line there.

**No version takes over without a test (0.5).** Since models leave after 30 seconds (part 13), a moment without a model comes before the quiet minute that
the change waited for. The old rule "nothing is loaded, so there is nothing to test" would then have let most new versions in without a test. We chose the simple rule:
the change needs a loaded model, and it begins after 30 seconds without a job of any app when the time of a model is over. This model then stays for the test. While another app works without such a pause, it
stays longer, but it leaves when another model needs its room. The other ways:

| Way | Problem |
|---|---|
| Load a model only for the test, when none is loaded | The service must remember names of models, and loads one at a moment when no app asked for it |
| Keep a model for more than a minute while a new version waits | A second time limit. `DELETE` must free the memory at once, so the case without a model stays |
| Take over without a test after a day | A bad version comes just later |

An update can not wait forever for an app that works: its next model does the test. One exception stays: when a model does not work here, the new version can be the
repair and takes over without a test. It keeps the `pending` mark until its first good job, so a bad one does not start first again.

**What stays on the disk.** Cleanup waits a day after the first good job of the current version. It keeps this
version and the newest older one that worked, 70 MB each. If no older version has done a job, it keeps the first
installation. It may have only held a model. Pending or failed versions and folders without the program cannot
take that place.

**Costs:** about 25 lines in the installing app to get the program once ([client.mjs](../examples/client.mjs)). While the new
version loads, a job takes longer: 23 to 41 ms in the middle, in the worst case 1.1 s (RTX 2060, 25 December 2026). So
the change normally begins after 30 seconds without a job when the time of a model is over, else after a minute. A job can arrive during the download. The service checks
again which models are loaded and when the last job ended. After a day with the new version in place it tries the
change even without a quiet minute.

**Not solved:** Windows Smart App Control [can block unsigned programs that Microsoft does not
know](https://support.microsoft.com/en-us/topic/what-is-smart-app-control-285ea03d-fa88-4d56-882e-6698afdb7003), and the
user cannot allow a single one. A public release needs a signature, or the README must say this. And nothing notices a
version that writes worse text, so each version needs the test with the real model before its release.

**What would change it:** many cards that have no room for two copies.

## 11. Apache-2.0

**Chosen:** [Apache-2.0](../LICENSE) for the program and the contract.

**Else:** MIT is shorter and also free for closed apps. Apache-2.0 adds a clear permission for patents, which companies
like. With GPL or AGPL a closed app could probably still ship it as a separate program, with its source. But we expect
that some companies avoid these licenses, and then the sharing fails.

**Parts of others:** GGML, CrispASR and cpp-httplib are MIT. The Kiita parts in CrispASR say Apache-2.0 in one file and
MIT in another. We ship both texts. The model itself is Apache-2.0 and is not part of this program. We are not
lawyers.

**What would change it:** a part that we need with another license.

## 12. Word lists: the simple way

**Chosen:** the app sends names and rare words with a job (`hotwords`). Each step of the text gets a small plus for
these words. The main version of CrispASR has this too.

**Else:** the *spotter* of the Kiita copy of CrispASR. It first looks for the words in the sound, and gives the model
the ones that it seems to hear. Or the checked spotter: it writes the text two times and keeps a name only when the rest
stays the same. We used the settings of CrispASR's own program.

**Proof (measured, 24 December).** 87 public clips (FLEURS, English and Italian, 912 s), with 71 names. The list of a
clip has its own names and other names from the same data, up to the number below. A render used the card too.

| List | Way | Names right, of 71 | Other words wrong | One clip (middle) |
|---|---|---|---|---|
| None | | 59 | 77 | 171 ms |
| 10 words | **simple** | 64 | 71 | 175 ms |
| | spotter | 65 | 70 | 151 ms |
| 100 words | **simple** | 63 | 72 | 154 ms |
| | spotter | 65 | 71 | 188 ms |
| 1,000 words | **simple** | 63 | 73 | 165 ms |
| | spotter | 64 | 73 | 219 ms |
| | checked spotter | 65 | 71 | 392 ms |
| 2,000 words | **simple** | 62 | 75 | 197 ms |
| | spotter | 61 | 78 | 270 ms |
| 5,000 words | **simple** | 62 | 74 | 195 ms |

**The rule was not clear enough, and you should know it.** We wrote it before the first run: the simple way wins when it
finds at least as many names and has at most one more other word wrong. It did not say for which length of the list. Up
to 1,000 words the spotter finds one or two names more, so there it wins. With 2,000 words it finds one less. We took
the simple way for three reasons:

- It never lost a name that was right without a list. The spotter lost one with 2,000 words. So an app cannot make its
  text worse in this way when its list grows.
- The spotter costs up to 73 ms for each clip. With the simple way we saw no clear difference. Only the list itself
  takes time: 10 ms for 1,000 words, 46 ms for 5,000.
- We need less code, and it is in the main version.

**Costs:** one or two of 71 names. And a list also makes mistakes: a word of the list can take the place of a word that
sounds like it. So an app sends the names that can come, not a dictionary.

**What would change it:** a test with real names of users where the spotter finds clearly more.

**Added in 0.2:** the checked spotter as a second way (`hotwords_mode=checked`). A dictation app already works with it.
It uses the word times, so our correction of them next to a long pause ([decision
1](#1-build-our-own-small-service-for-speech-only)) can change a text here. In the names test it changed none (28 December
2026, Vulkan, 87 clips of read text, the engine before and after the correction). The simple way stays the default.

**The names test again, on the second laptop** (25 December, RTX 2060, the final program of this version,
one run with CUDA and one with Vulkan). Both gave the same counts:

| List | Way | Names right, of 71 | Other words wrong |
|---|---|---|---|
| None | | 59 | 77 |
| 1,000 words | simple | 63 | 73 |
| | checked spotter | 65 | 71 |

## 13. An open connection keeps a model loaded

**Chosen:** an app that must answer fast after hours without a job opens `GET /v1/hold` and leaves the connection open.
The model loads at once and stays. When the connection ends, the normal 30 seconds begin.

**The case:** a person dictates at 9:00 and again at 11:00. Without this, the model left the memory after 9:00, and the text
at 11:00 comes 2.5 s later (worst of 20: 3.9 s).

**Why 30 seconds, and not 15 minutes as before 0.5?** An app that wants the model says so with its connection. So a model that nobody holds should free the card.
Two real cases need some time: after a lost service the apps wait up to 10 seconds before they hold again, and an app closes and opens its connection when the user changes a
setting. A load costs 3 to 6 s, so a much shorter time saves nothing. The number is `GRACE_SECONDS` in `service/models.h`, for speech and text.

**"I am done" (0.5):** `DELETE /v1/hold` ends one connection with its ID and frees the model at once, when nobody else uses it. An app cannot end the hold of another app.

**Else:**

| Way | Problem |
|---|---|
| A long time for all | The card memory stays used for hours after the last app is closed |
| The app sends a silent sound every 10 minutes | It works without new code, but it wakes the card for nothing. After a crash of the worker nobody sees that the model is gone until the next silent sound |
| `hold` and `release` as two calls | After a crash of the app nobody calls `release`. The service then needs a time limit, and the app a clock to renew it |

**Why a connection:** Windows closes it when the app ends, also after a crash. So there is no clock and no list of apps.
The same connection tells the app what the next job runs on.

**Costs:** one waiting thread of the service for each app that holds. At most 32 connections can hold. While an app
holds, the card memory (about 630 MiB) is used all day, as it is with the app's own copy.

**What would change it:** many apps that hold different models, so that the card is full of models that nobody uses.

## 14. Updates need our signature

**Chosen:** each release has a small file `update.txt` with the version, the SHA-256 and the size of the ZIP, and a signature
over them (ECDSA P-256). The program has the public key in it. The service takes a release only when the signature is good
and the version is above its own. Windows checks the signature and downloads the files (`curl.exe`, `tar.exe`), so the
program needs no new library.

**The user chooses when.** An agent runs the installed program with `update`. The Windows Start shortcut
**Update modelkettle** opens the same program without arguments. Only **Yes** starts the same one-time update.
The user can also double-click the program. No tray or background check is needed. Old settings do nothing.
An app can install once and repair its version. A normal connection never brings in another version.
If the latest program file is missing, setup can still find a working fallback. A requested update can then
restore the missing version from the signed ZIP if it worked here before. The replacement must pass its tests again.
Only an older service can run the tests. With no fallback, use the app's checked setup ZIP instead.

The command runs separately from the service. It holds a lock in that home during the download. The files appear
as a version only after the checks and extraction succeed. Removal can stop the download. Only the local handover
in decision 10 can continue later. A failed download needs a new request.

**The case:** somebody gets into the account that has the releases. With HTTPS and a hash alone they can run a program on
the computer of each user who updates. With the signature they also need the private key, and that one is never in the
account.

| Way | Problem |
|---|---|
| HTTPS and a hash next to the ZIP | Who can change the ZIP can change the hash |
| A certificate that Windows knows (Authenticode) | Costs money each year. It would also help against Smart App Control ([decision 10](#10-one-program-for-all-apps-and-a-safe-switch-after-an-update)) |
| No updates by the program itself, only by the apps | A security fix waits until the user opens an app that knows the new version |

**What it does not do.** Who controls the network or the account cannot install anything of their own, but can hide a
new version. Who has the account can also offer an older release of ours, when it is above the version of the user. A
program of the same user can put any file into `.modelkettle`, but it can also change the user's other programs. Who has
the private key and the account can run a program on each computer.

**Without a public key** even a requested update fails before the first network request.
The public key alone cannot enable signing. The signer also checks the recovery record.

**Making a release.** Pin the verified public coordinates in [the program](../service/release.cpp) and
[the package check](../scripts/package.mjs). Both must agree. The publisher runs one command. It checks the
official Git origin for fetch and push, local tags and a clean commit. It compares all files from the ZIP with
the tested install tree and reads `release-info` from that copy. Neither the source text nor the folder name
proves what is in the program. A ZIP that was tested before can be signed later with `--zip`. Its SHA-256 and its
commit must be the tested ones, so nobody signs a new build by mistake.

Only the publisher sets up a private tool at `%LOCALAPPDATA%/ModelKettleSigner/sign.ps1`. Use a trusted PowerShell 7
on PATH. It runs without a profile or prompts. Standard input is one UTF-8 JSON object with the following fields.

| Fields | Meaning |
|---|---|
| `repository`, `feed`, `version`, `tag`, `asset` | Owner and repo, exact release address, version, tag and ZIP name |
| `compiledVersion`, `compiledKey` | Version and public key from the packaged program |
| `zipPath`, `approvedLength`, `approvedHash` | Full ZIP path, byte count and lowercase SHA-256 captured before the install check |
| `testedFiles` | Map of relative file names with forward slashes to lowercase SHA-256 |

The signer checks the target, ZIP and file list again. It requires the verified recovery record and the matching
Windows user key. It returns only the signed line on standard output and exits with zero. Any error must stop the
release. The line holds version, digest, decimal byte count and a P-256 signature, separated by single spaces,
then one LF. Sign the first three fields with SHA-256. Encode the 64 signature bytes (P1363) as lowercase hex.
The script checks the exact line and signature, commit and bytes again. Private material never enters the build.

**What would change it:** a certificate that we need anyway for Smart App Control.

## 15. Text models with the released llama-server

**Chosen:** the worker for text models is `llama-server.exe` from the llama.cpp release that we already use (b13146), unchanged. Our front keeps the
address, the holds and the order of jobs. A small part of our program (`engines/llama/worker.cpp`) starts it and passes the jobs on.

| Way | Problem |
|---|---|
| **The released program** | One more process and one more local step. We could not measure a cost of it: 402 and 399 ms, 444 and 450 ms (14 pairs each, RTX 2060) |
| Its code inside our worker | About 32,000 lines to build, test and patch with each new version |
| Its own mode for several models | No holds and no priorities |

**A socket file instead of a port.** llama-server lets other programs share its port. After a crash another program could then get the text of an app. So it listens on
a file with a random name in our folder. It also needs a key, which is new at each start and only in its environment, never on a command line.

**Only named environment variables.** Settings of the user for llama.cpp could write prompts to a file. So it gets only the ones that it needs.

**Two places for prompts, one job at a time.** A higher job begins in the second place while a stopped one still ends. For Gemma 4 E2B this and the context
of 8,192 tokens cost 90 MiB of card memory (1,720 instead of 1,630 MiB, RTX 2060).

**No room is kept for speech.** Which model is worth its memory is for the apps, not for a service that only shares models. So a full card can refuse a speech model,
and the app gets `card_full`. A text model loads alone: two loads at the same time would both count the same free memory. Its need is known before
the load, so nothing is checked after it.

**A JSON library: nlohmann/json.** The front must read the request and refuse unknown fields. It is one header with the MIT license, and it is already in the
llama.cpp source that we download.

**Costs:** the ZIP grows from 23.5 to about 35 MB for all apps, also for those that need only speech. A separate download would need its own update and its own
tests.

**What would change it:** a stop inside llama-server that takes much longer than 0.3 s, or an app that needs another engine.
