# Decisions

Each part says what we chose, what else was possible, the proof, what it costs, and what would change our mind. All
links were read on 23 December 2026. "Measured" means on one laptop: Windows 11, Intel i9-14900HX, NVIDIA RTX 4060
Laptop (8 GB), driver 621.24. Other computers can be different. "Estimate" means nobody measured it.

**Words.** *Card*: graphics card. *CUDA* and *Vulkan*: two ways to use it, CUDA only for NVIDIA. *Piece*: up to 30
seconds of sound, one job. *Front* and *worker*: see part 3. *Strict check*: the engine compares its text with the
sound. *Render*: a program that draws 3D pictures and fills the card.

**First: is it worth it?** Not for the memory of two apps alone. We expect 433 to 603 MiB less card memory while both
use the model, and nothing in the rest of the day. That is the measured size of one app's own copy. The saving itself is
not measured yet. Both copies fit on this card while nothing else fills it (about 6,100 of 8,188 MiB). A reviewer said:
"I would not build it for two apps." We build it because it shall be an open project for many apps. It pays off with the
third app, or with a bigger model.

| # | Choice |
|---|---|
| 1 | [Build our own small service, for speech only](#1-build-our-own-small-service-for-speech-only) |
| 2 | [C++, one program](#2-c-one-program) |
| 3 | [One front process and one worker](#3-one-front-process-and-one-worker) |
| 4 | [A local web address with the OpenAI route](#4-a-local-web-address-with-the-openai-route) |
| 5 | [Find it with a file, trust it with a proof](#5-find-it-with-a-file-trust-it-with-a-proof) |
| 6 | [A model is a file with a SHA-256](#6-a-model-is-a-file-with-a-sha-256) |
| 7 | [Three priorities, and a stop inside a piece](#7-three-priorities-and-a-stop-inside-a-piece) |
| 8 | [Vulkan for every card, CUDA as the exception](#8-vulkan-for-every-card-cuda-as-the-exception) |
| 9 | [The processor as the backup, inside the service](#9-the-processor-as-the-backup-inside-the-service) |
| 10 | [The apps bring the program](#10-the-apps-bring-the-program) |
| 11 | [Apache-2.0](#11-apache-20) |

## 1. Build our own small service, for speech only

**Chosen:** a small own front around the CrispASR library, which does the speech work. Speech only, and we do not call
it a standard.

**Why not use or extend another project?** We need eight things together: the model Kiita Nano on Windows, word times, a
word list per request, an order of jobs with a stop inside a piece, the same piece on the processor when the card fails,
start without setup, the exact file, and a license that every app can ship.

| Project | Has | Misses |
|---|---|---|
| [CrispASR](https://github.com/CrispStrobe/CrispASR) (MIT) | **The nearest.** Our exact model file, word times, [word lists per request](https://github.com/CrispStrobe/CrispASR/pull/689), a web address | Order of jobs, stop (["runs to the end"](https://github.com/CrispStrobe/CrispASR/issues/615)), a service that ends itself and that apps can find, backup for the same piece, strict check |
| [`llama service`](https://github.com/ggml-org/llama.cpp/blob/24cb049969/tools/server/README.md#service-mode-run-as-daemon) (MIT) | One service per user, start without setup. The same idea for text | Kiita (another file format), [word times](https://github.com/ggml-org/llama.cpp/issues/35660) (asked for on 23 December), order of jobs ([closed, not merged](https://github.com/ggml-org/llama.cpp/pull/32219)) |
| [audio.cpp](https://github.com/0xShug0/audio.cpp) (Apache-2.0) | The base model, word times, word lists and [a stop](https://github.com/0xShug0/audio.cpp/pull/1838) (both newer than its last release) | Kiita, order of jobs ([first in, first out](https://github.com/0xShug0/audio.cpp/blob/058088b8f0b43967eb1a3aece4ad3287caa1384b/app/server/README.md?plain=1#L1097)), service life. After a stop it loads the model onto the card again |
| [VoiceStudio](https://github.com/debpalash/VoiceStudio) (AGPL-3.0) | A speech service for other apps, 134,645 stars | Order of jobs. Some companies avoid the license (our guess) |
| [Lemonade](https://github.com/lemonade-sdk/lemonade) (Apache-2.0) | Good installers, many engines | Kiita, word times, [CUDA for speech](https://github.com/lemonade-sdk/lemonade/issues/3422), order of jobs |
| [LocalAI](https://github.com/mudler/LocalAI) (MIT) | Many engines | Its speech engine is [not built for Windows](https://github.com/mudler/LocalAI/blob/135f865ddf/.github/backend-index.json) |
| [inferd](https://github.com/3rg0n/inferd) (MIT) | The same idea: one warm copy | Speech |

We also read speech.cpp, transcribe.cpp and siren. siren has an order of jobs, but no license and no Windows.

**We tried CrispASR** (version 0.8.61, processor, one public clip of 9 seconds). It gave the same text as our engine,
with word times. Two of 21 words were wrong, and a word list corrected one of them. So it can do the speech part, and
that is why it is our engine. It misses the part that several apps need. To add that to CrispASR takes about 1,050 to
1,650 new lines, and its owner decides. Our own front takes about 1,000 to 1,500 more lines (both estimates). The work
is about the same, but we decide.

**A third way, not decided:** offer only our stop to CrispASR (100 to 200 lines, estimate) and keep our own front. Then
our patch gets small. We have not asked the owner of CrispASR anything.

Today we build an older copy of CrispASR with extra parts for Kiita. The strict check needs them, and maybe the word
list: phase 2 compares two ways. Without them we could follow the main version.

**Costs:** 1,000 to 1,500 more lines here, and 300 to 500 in the first two apps (estimates). Then years of care: new
versions of the engine, new cards, security. Each change needs the eight tests of the plan and a check in each app.

**What would change it:** CrispASR gets an order of jobs, a stop and a background mode: then we use it and end this
project. Or audio.cpp or llama.cpp gets all that and Kiita. Or no second app uses the service three months after phase
2: then one copy per app is simpler. We look again before the first public release.

**Not checked:** CrispASR on a graphics card. We ran none of the other programs, so their speed and quality are not
known.

## 2. C++, one program

**Chosen:** C++20. The front and the worker are one program. Our own code is 910 lines (without comments and empty
lines). It uses 12,800 lines of CrispASR and a web library of 26,000 lines,
[cpp-httplib](https://github.com/yhirose/cpp-httplib) (MIT), which Lemonade and CrispASR use too.

**Else:** Go or Rust for the front. That is possible and safer against memory bugs, because the front talks to the
worker only over a pipe. We keep C++ because this front exists and is tested, and one language and one build are less
work.

**Costs:** memory bugs are possible in the part that reads requests. So the front stays small, takes only one sound
format, and refuses everything else. cpp-httplib had [23 published security
notes](https://github.com/yhirose/cpp-httplib/security/advisories); none names our version 0.71.0. (0.72.0 is newer. Its
security fixes are for TLS, which we do not use.) Somebody has to watch that list. A test with random broken requests is
still missing.

**What would change it:** a memory bug that a stranger can reach in the front.

## 3. One front process and one worker

**Chosen:** the front never loads a card library. The worker holds the model and is a child of the front.

**Else:** one process for all. Simpler, and a little faster to start. But a crash in a card driver then ends the web
address, and all waiting jobs are lost.

**Proof (measured):** when the worker is killed in the middle of a 27 s piece, the same job comes back from the next
worker with status 200. The front stays. The test `a job goes on after a crash` checks it without a model.

**Costs:** sound goes through a pipe once more, about 1 MB for 30 seconds. The cost in time is not measured alone.

**What would change it:** a year of use without one lost worker.

## 4. A local web address with the OpenAI route

**Chosen:** `POST http://127.0.0.1:PORT/v1/audio/transcriptions` with a key.

**Else:** a named pipe on Windows and a Unix socket elsewhere. No web page and no proxy reaches them, so many checks are
not needed, and [Node can do both](https://nodejs.org/api/net.html). But each language does it in its own way, and an
OpenAI library needs extra code for the connection. With a web address, an app can keep its OpenAI library: it changes
the address and the key, and turns off "send again" and the proxy. (With one of them on, a wrong program can get the
sound. We tested it.)

**Costs:** web pages can try to reach a local address. A random port does not help ([what happened to
Ollama](https://gitlab-com.gitlab.io/gl-security/security-tech-notes/red-team-tech-notes/ollama-driveby/)). So every
request needs the key, and the service refuses an `Origin` header and a foreign `Host`. The library also shares its port
with other programs by default; we turn that off. *(The checks for `Origin`, `Host` and the port are not built yet.)*

**Limit:** each waiting job holds one of the 64 threads of the web library. So at most 48 jobs wait, 8 for each app. Six
busy apps can fill that, and the next app must ask again. A `live` job always gets a place.

**What would change it:** a common local address for AI models that many apps support.

## 5. Find it with a file, trust it with a proof

**Chosen:** `~/.modelkettle/service.json` holds the address and two keys. Before a job, the app asks the service to sign
a random number together with its address (HMAC-SHA256). Only then it sends sound.

**Else:**

| Way | Problem |
|---|---|
| A fixed port | Another program can take it. Two users on one computer need two |
| Only the file, no proof | The service ends, another program gets its old port, and the app sends it the user's voice |
| Ask the system who owns the port | Different on each system, and needs native code in many apps |

**Costs:** about 15 lines in each app, and one short request before each job. (Estimate: about a millisecond. To
measure.)

**Two keys, not one.** A review found a hole in the first draft: with one key for both, a program of another user on our
old port could get the key from one job and then sign every proof. The second key is never sent.

**What it does not do:** a bad program of the same user can read the file. That program can read the user's other files
too. And there is a short moment between the proof and the job. When the service ends just then, and a program of
another user takes its port, that program gets this one job and the old key.

**What would change it:** a simple way in every language to see which user answers.

**Windows detail:** rights go to the user ID (SID), never to a user name. On a computer with the same name as its user,
Windows gives the right to the computer, and the user is locked out. This happened to us in another program.

## 6. A model is a file with a SHA-256

**Chosen:** `owner/repo@<commit>/<file>#sha256:<hash>`. The service never uses another model.

**Else:** short names such as `kiita` or `latest`, as Ollama and LM Studio do. Easier to type. But then two apps mean
different files with the same name, or one app changes the text quality of the other with an update.

**Costs:** long names, and two apps with different versions of a model load two copies. A new model version saves memory
only when both apps move to it. The hash of 367 MB takes 0.2 to 1.7 s with the file in memory (from published speeds,
not measured), so the service does it only when the file is new or changed.

**What would change it:** nothing for the name. Many files per model need one more rule.

## 7. Three priorities, and a stop inside a piece

**Chosen:** `live`, `interactive`, `background`. A higher job stops a running lower one before the next step on the
card.

**Else:** first in, first out, like most servers. Then a dictation waits for a whole piece of saved sound: 0.2 to 0.4 s
on the card with other programs running (worst 0.6 s), 2.3 to 2.5 s on the processor (measured for 27 s pieces). Two
priorities are not enough: live captions must stop saved work, and a dictation must stop captions.

Or no stop, and saved sound in pieces of 10 s. A dictation then waits about 0.14 s on the card (0.25 s in 1 of 10
cases), but up to 1 s on the processor. That needs no change in the engine.

**Proof, from another program** with the same model, on CUDA, 22 December: half of 22 stops took 8 ms or less. The worst
took 558 ms, while a render used the card. This program is not measured yet: that is test 3 of the plan.

**Known limit:** a stop waits for the running step of the card. In that other program, with clips of 11 to 19 s, the
longest step took 0.04 s on a calm card (worst 0.14 s) and 0.13 to 0.14 s on a busy one (worst 0.3 s). Pieces of 30 s
are not measured. So the goal of 50 ms is not safe on a busy card. GGML has a call-back that can stop inside a step.
Phase 2 tests it and keeps it only if it helps.

**Costs:** a stopped job starts from zero. In a test of one minute with live captions, 15 saved pieces were stopped 117
times. Phase 2 adds a rule: after two stops only `live` can stop a job.

**What would change it:** if the stop test fails also on a free card, sharing hurts a dictation app, and it should keep
its own copy.

## 8. Vulkan for every card, CUDA as the exception

**Chosen:** one card library for all: Vulkan. It comes with the program. CUDA is used on an NVIDIA card only when an app
on this computer has its files already and offers them.

**Else:** CUDA first on every NVIDIA card. It is made by NVIDIA and is the better tested way there. But it needs 1.39 GB
of files on the disk (a download of 769 MB), NVIDIA's own license terms, and it does nothing for AMD and Intel cards. So
Vulkan is needed in any case, and CUDA would be the second one.

**Proof (measured).** The card had room, and other programs ran too. First three rows: the middle of 45 pieces, 22
December. Rows four to six: 20 fresh starts each, 23 December, the same clip of 30 seconds six times per start:

| | CUDA | Vulkan |
|---|---|---|
| 4 s of sound | 78 ms | 76 ms |
| 10 s of sound | 140 ms | 138 ms |
| 27 s of sound | 332 ms | 303 ms |
| 30 s of sound, 20 fresh starts | 345 ms | 316 ms |
| Slowest of these 20 starts | 497 ms | 468 ms |
| Card memory of the program after a start | 837 to 843 MiB | 502 to 527 MiB |
| Live captions of two speakers, other programs on the card: 9 of 10 under | **1.1 s** | 4.0 to 4.3 s |

So both are about the same when the card has room. On a busy card CUDA was better in our one test.

**The problem of Vulkan on Windows: slow starts.** When the card is nearly full while the model loads, Windows can put
the model into the memory of the PC. The card library does not notice. The program then works, but 3 to 7 times slower,
and it **stays** slow until it starts again, also when the card is free again.

| Free card memory at the start | Vulkan as it is | Vulkan, switch "no visible card memory" |
|---|---|---|
| 3 GB or more | 0 of 20 slow | not tested |
| 1.05 to 1.65 GB | **5 of 9 slow** (0.9 to 2.0 s for 30 s of sound) | 0 of 6 slow |

- In each slow start 400 MiB of the program were in the memory of the PC, in each good start about 50 MiB. The
  difference is the size of the model file (350 MiB).
- We do not know why some starts with the same free memory are slow and others not.
- A model that started well stayed fast when another program filled the card later (one test).
- A bigger text model in another program had the same problem with Vulkan. With CUDA it ran at half speed on the same
  full card.
- CUDA was never slow here. But our program does not start CUDA with less than 1,536 MiB, so a nearly full card is not
  tested.

**What we do about it** *(not built yet)*:

1. Set `GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM=1`. The model then goes to card memory that the processor cannot see. It
   costs nothing that we could measure. The test is small, so it is no proof, and point 2 stays.
2. Check after each start. The worker asks Windows how much of its card memory is in the memory of the PC
   ([`QueryVideoMemoryInfo`](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiadapter3-queryvideomemoryinfo),
   part "non-local"). More than half of the model size means a slow start.
3. A slow worker goes on, because it is still faster than the processor. When 1,536 MiB are free and no job waits, the
   service starts a new one, at most every 5 minutes.

**Costs:** CUDA files are used only on computers that have them. On a busy NVIDIA card without them, captions can come
later.

**Not checked:** other cards, other drivers, Linux. On Linux the driver may refuse the memory, and then the processor
does the work.

**What would change it:** slow starts that the switch and the check do not catch: then CUDA first on NVIDIA, as an extra
download. Or a card where Vulkan gives wrong text or half the speed: that card gets its own line in a table.

## 9. The processor as the backup, inside the service

**Chosen:** when the card is full, missing, broken or too slow, the same model runs the same job on the processor. The
service goes back to the card by itself.

**Else:** the app gets an error and has its own backup. Then each app ships a second engine, which is what we want to
end. Or the service waits for the card: a game can hold it for hours.

**Proof (measured):**

| | Card (Vulkan) | Processor, 4 threads |
|---|---|---|
| Ready after | 1.3 to 2.4 s, after an update 2 to 8 s, very first start 20 to 25 s | 0.4 to 0.7 s |
| 4 s of sound | 76 ms | 566 to 579 ms |
| 10 s of sound | 138 ms | 857 to 1,000 ms |
| 27 s of sound | 303 ms | 2,298 to 2,531 ms |

The card times come from 45 pieces each, the processor times from 2.

- The processor also helps while a card starts. After a driver update the driver builds its programs again. We saw up to
  25 s, and allow a minute.
- In a test recording with public clips and a stricter limit (4,000 MiB had to be free), the program started on the
  processor and moved to the card 94 seconds later. All 15 sentences were complete.
- Today a card is left out after two failures, until the program ends. Phase 2 changes that.
- A card needs 1,024 MiB of free memory for a start with Vulkan, and 1,536 MiB with CUDA. The program itself takes 500
  to 681 MiB, or up to 980 MiB and more with CUDA. We ask the NVIDIA driver for the free memory, because on Windows the
  card libraries tell what the program may use, not what is free (7,106 against 3,613 MiB).

**Graphics units inside a processor** are left out today. The one in this laptop gives the same text. On a busy computer
it is 1.8 to 2.9 times faster than the processor, on a free one it is slower for short sound. We must first test that it
does not slow down the screen.

**Costs:** the words come 6 to 8 times later on the processor. `device` in the answer says so.

**What would change it:** a computer where the processor needs longer than the sound is long. Then live captions must
wait for the card.

## 10. The apps bring the program

**Chosen:** each app ships the same ZIP and unpacks it into `versions/<x.y.z>/`. The first app starts it. The service
belongs to no app. The newest version wins.

**Else:**

| Way | Problem |
|---|---|
| Own installer for the service | The user must install a second program for a feature they did not ask for |
| The first app owns it | It ends when the user removes that app |
| The service updates itself | Needs a server, a signature and a secure download from day one |

**Costs:** about 23 MB in each installer. A security fix reaches the user only when one of the apps brings a new
version. And one app can bring a version that breaks another app. So the service keeps the two newest versions, and all
apps go back to the older one for a day when the newest fails three times.

**Not solved:** Windows Smart App Control [can block unsigned programs that Microsoft does not
know](https://support.microsoft.com/en-us/topic/what-is-smart-app-control-285ea03d-fa88-4d56-882e-6698afdb7003), and the
user cannot allow a single one. A public release needs a signature, or the README must say this.

**What would change it:** the service gets its own secure download (phase 3).

## 11. Apache-2.0

**Chosen:** [Apache-2.0](../LICENSE) for the program and the contract.

**Else:** MIT is shorter and also free for closed apps. Apache-2.0 adds a clear permission for patents, which companies
like. With GPL or AGPL a closed app could probably still ship it as a separate program, with its source. But we expect
that some companies avoid these licenses, and then the sharing fails.

**Parts of others:** GGML, CrispASR and cpp-httplib are MIT. The Kiita parts in CrispASR say Apache-2.0 in one file and
MIT in another. We ship both texts. The model itself is Apache-2.0 and is not part of this program. NVIDIA's CUDA files
have their own terms and never come with this repo. We are not lawyers.

**What would change it:** a part that we need with another license.
