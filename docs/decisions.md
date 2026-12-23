# Decisions

Each part says what we chose, what else was possible, the proof, what it costs, and what would change our mind.
All links were read on 23 December 2026. "Measured" means on one laptop: Windows 11, Intel i9-14900HX, NVIDIA RTX 4060
Laptop (8 GB), driver 621.24. Other computers can be different. "Estimate" means nobody measured it.

**First: is it worth it?** For two apps that use the same speech model at the same time it saves 433 to 603 MiB of card
memory (measured). In the rest of the day it saves nothing. For two apps alone that is a small win for one more program
to keep alive. It pays off when a third app comes, or when the model gets bigger.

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

**Chosen:** a small own front around the CrispASR library, which does the speech work. Speech only, and we do not call it a
standard.

**Why not use or extend another project?** We need eight things together: the model Kiita Nano on Windows, word times, a
word list per request, an order of jobs with a stop inside a piece, the same piece on the processor when the card
fails, start without setup, the exact file, and a license that every app can ship.

| Project | Has | Misses |
|---|---|---|
| [CrispASR](https://github.com/CrispStrobe/CrispASR) (MIT) | **The nearest.** Our exact model file, word times, [word lists per request](https://github.com/CrispStrobe/CrispASR/pull/689), a web address | Order of jobs, stop (["runs to the end"](https://github.com/CrispStrobe/CrispASR/issues/615)), one service that finds and ends itself, backup for the same piece, strict check |
| [`llama service`](https://github.com/ggml-org/llama.cpp/blob/24cb049969/tools/server/README.md#service-mode-run-as-daemon) (MIT) | One service per user, start without setup. The same idea for text | Kiita (another file format), [word times](https://github.com/ggml-org/llama.cpp/issues/35660) (asked for on 23 December), order of jobs ([closed, not merged](https://github.com/ggml-org/llama.cpp/pull/32219)) |
| [audio.cpp](https://github.com/0xShug0/audio.cpp) (Apache-2.0) | The base model, word times, word lists, [a stop](https://github.com/0xShug0/audio.cpp/pull/1838) since 23 December | Kiita, order of jobs ([first in, first out](https://github.com/0xShug0/audio.cpp/blob/058088b8f0b43967eb1a3aece4ad3287caa1384b/app/server/README.md?plain=1#L1097)), service life. A stop frees the model |
| [VoiceStudio](https://github.com/debpalash/VoiceStudio) (AGPL-3.0) | A speech service for other apps, 134,645 stars | The license stops closed apps from shipping it. No order of jobs |
| [Lemonade](https://github.com/lemonade-sdk/lemonade) (Apache-2.0) | Good installers, many engines | Kiita, word times, [CUDA for speech](https://github.com/lemonade-sdk/lemonade/issues/3422), order of jobs |
| [LocalAI](https://github.com/mudler/LocalAI) (MIT) | Many engines | Its speech engine is [not built for Windows](https://github.com/mudler/LocalAI/blob/135f865ddf/.github/backend-index.json) |
| [inferd](https://github.com/3rg0n/inferd) (MIT) | The same idea: one warm copy | Speech |

**We tried CrispASR** (version 0.8.61, processor, one public clip of 8 seconds). It gave the right text with word times, and a
word list corrected one wrong word. So it can do the speech part, and that is why it is our engine. It misses the part
that several apps need. To add that to CrispASR takes about 1,050 to 1,650 new lines, and its owner decides. Our own front
takes about 1,000 to 1,500 more lines (both estimates). The work is about the same, but we decide.

Today we build an older copy of CrispASR with extra parts for Kiita. As far as we know only the strict check needs them.
Without it we could follow the main version, with our small patch on top.

**Costs:** we care for one more program for years: new GGML versions, new cards, security.

**What would change it:** CrispASR gets an order of jobs, a stop and a background mode: then we use it and end this
project. Or audio.cpp or llama.cpp gets all that and Kiita. Or no second app really uses the service: then one copy per
app is simpler. We look again before the first public release.

**Not checked:** CrispASR on a graphics card. We ran none of the other programs, so their speed and quality are not known.

## 2. C++, one program

**Chosen:** C++20. The front, the worker and the engine are one program of 910 lines (without comments and empty lines).

**Else:** Go or Rust for the front. They are safer against memory bugs. But the engine is C++, so there would be two
languages, two builds and one more program to sign. Lemonade and CrispASR use the same small web library,
[cpp-httplib](https://github.com/yhirose/cpp-httplib) (one file, MIT).

**Costs:** memory bugs are possible in the part that reads requests. So the front stays small, takes only one sound
format, and refuses everything else. cpp-httplib had
[23 published security notes](https://github.com/yhirose/cpp-httplib/security/advisories); none names our version
0.71.0. Somebody has to watch that list.

**What would change it:** a memory bug that a stranger can reach in the front, or a second engine that is not C++.

## 3. One front process and one worker

**Chosen:** the front never loads a card library. The worker holds the model and is a child of the front.

**Else:** one process for all. Simpler, and 0.5 s faster to start. But a crash in a card driver then ends the web address,
and all waiting jobs are lost.

**Proof (measured):** when the worker is killed in the middle of a 27 s piece, the same job comes back from the next
worker with status 200. The front stays. The test `a job goes on after a crash` checks it without a model.

**Costs:** sound goes through a pipe once more, about 1 MB for 30 seconds. We measured no difference in time.

**What would change it:** nothing we know.

## 4. A local web address with the OpenAI route

**Chosen:** `POST http://127.0.0.1:PORT/v1/audio/transcriptions` with a key.

**Else:** a named pipe or a Unix socket. No port and no web page can reach them. But there is no common way for all
systems: [Node has no Unix sockets on Windows](https://nodejs.org/api/net.html). And no client library speaks it. With
the OpenAI route, an app can keep its OpenAI library: it changes the address and the key, and turns off "send again" and the
proxy. (With both on, a wrong program can get the sound. We tested it.)

**Costs:** web pages can try to reach a local address. A random port does not help
([what happened to Ollama](https://gitlab-com.gitlab.io/gl-security/security-tech-notes/red-team-tech-notes/ollama-driveby/)).
So every request needs the key, and the service refuses an `Origin` header and a foreign `Host`. The library also shares its
port with other programs by default; we turn that off. *(The checks for `Origin`, `Host` and the port are not built yet.)*

**What would change it:** a common local address for AI models that many apps support.

## 5. Find it with a file, trust it with a proof

**Chosen:** `~/.modelkettle/service.json` holds the address and two keys. Before a job, the app asks the service to sign a
random number together with its address (HMAC-SHA256). Only then it sends sound.

**Else:**

| Way | Problem |
|---|---|
| A fixed port | Another program can take it. Two users on one computer need two |
| Only the file, no proof | The service ends, another program gets its old port, and the app sends it the user's voice |
| Ask the system who owns the port | Works only on Windows, and needs native code in every app |

**Costs:** about 15 lines in each app, and one short request before each job. (Estimate: about a millisecond. To measure.)

**Two keys, not one.** A review found a hole in the first draft: with one key for both, a program of another user on our
old port could get the key from one job and then sign every proof. The second key is never sent.

**What it does not do:** a bad program of the same user can read the file. That program can read the user's other files
too.

**Windows detail:** rights go to the user ID (SID), never to a user name. On a computer with the same name as its user,
Windows gives the right to the computer, and the user is locked out. This happened to us in another program.

## 6. A model is a file with a SHA-256

**Chosen:** `owner/repo@<commit>/<file>#sha256:<hash>`. The service never uses another model.

**Else:** short names such as `kiita` or `latest`, as Ollama and LM Studio do. Easier to type. But then two apps mean
different files with the same name, or one app changes the text quality of the other with an update.

**Costs:** long names, and two apps with different versions of a model load two copies. A new model version saves memory
only when both apps move to it. Reading 367 MB for the hash takes 0.2 to 1.7 s (from published speeds, not measured),
so the service does it only when the file is new or changed.

**What would change it:** nothing for the name. Many files per model need one more rule.

## 7. Three priorities, and a stop inside a piece

**Chosen:** `live`, `interactive`, `background`. A higher job stops a running lower one before the next step on the card.

**Else:** first in, first out, like most servers. Then a dictation waits for a whole 30 s piece of saved sound: 0.3 to 0.4 s
on a free card, 2.3 to 2.5 s on the processor, and more on a busy card (measured for 27 s pieces). Two priorities are not
enough: live captions must stop saved work, and a dictation must stop captions.

**Proof (measured on 22 December):** a stop takes 8 ms in the middle of 22 cases. The worst one took 558 ms, while a render
used the card.

**Known limit:** a stop waits for the running job of the card. The longest one takes 0.13 to 0.14 s, up to 0.3 s on a busy
card. So "never more than 150 ms" is not true today. GGML has a call-back that can stop inside. Phase 2 tests it and keeps
it only if it helps.

**Costs:** a stopped job starts from zero, so the card does some work twice.

**What would change it:** if the stop test fails also on a free card, sharing hurts a dictation app, and it should keep its
own copy.

## 8. Vulkan for every card, CUDA as the exception

*This part waits for the last test runs.*

## 9. The processor as the backup, inside the service

**Chosen:** when the card is full, missing, broken or too slow, the same model runs the same job on the processor. The
service goes back to the card by itself.

**Else:** the app gets an error and has its own backup. Then each app ships a second engine, which is what we want to end.
Or the service waits for the card: a game can hold it for hours.

**Proof (measured):**

| | Card (Vulkan) | Processor, 4 threads |
|---|---|---|
| Ready after | 1.4 to 2.4 s, very first start 19 to 25 s | 0.6 to 0.7 s |
| 4 s of sound | 76 ms | 566 to 579 ms |
| 10 s of sound | 138 ms | 857 to 1,000 ms |
| 27 s of sound | 303 ms | 2,298 to 2,531 ms |

- The processor also helps while a card starts. After a driver update the first start can take up to a minute, because the
  driver builds its programs.
- In a real recording the service moved to the processor and came back to the card 88 seconds later. All 15 sentences were
  complete.
- A card needs 1,024 MiB of free memory for a start with Vulkan, and 1,536 MiB with CUDA. The program itself takes 500 to
  681 MiB, or up to 980 MiB and more with CUDA. We ask the NVIDIA driver for the free memory, because on Windows the card
  libraries tell what the program may use, not what is free (7,106 against 3,613 MiB).

**Graphics units inside a processor** are left out today. The one in this laptop gives the same text. On a busy computer it
is 1.8 to 2.9 times faster than the processor, on a free one it is slower for short sound. We must first test that it does
not slow down the screen.

**Costs:** the words come 6 to 8 times later on the processor. `device` in the answer says so.

**What would change it:** a computer where the processor needs longer than the sound is long. Then live captions must wait
for the card.

## 10. The apps bring the program

**Chosen:** each app ships the same ZIP and unpacks it into `versions/<x.y.z>/`. The first app starts it. The service belongs
to no app. The newest version wins.

**Else:**

| Way | Problem |
|---|---|
| Own installer for the service | The user must install a second program for a feature they did not ask for |
| The first app owns it | It ends when the user removes that app |
| The service updates itself | Needs a server, a signature and a secure download from day one |

**Costs:** about 40 MB in each installer. And one app can bring a version that breaks another app. So the service keeps the
two newest versions, and an app goes back to the older one when the newest fails three times.

**Not solved:** Windows Smart App Control [blocks unsigned programs without an exception](https://support.microsoft.com/en-us/topic/what-is-smart-app-control-285ea03d-fa88-4d56-882e-6698afdb7003).
A public release needs a signature, or the README must say this.

**What would change it:** a system package that most users have already.

## 11. Apache-2.0

**Chosen:** [Apache-2.0](../LICENSE) for the program and the contract.

**Else:** MIT is shorter and also free for closed apps. Apache-2.0 adds a clear permission for patents, which companies like.
GPL or AGPL would stop closed apps from shipping the program, and then the sharing fails.

**Parts of others:** GGML, CrispASR and cpp-httplib are MIT. The Kiita parts in CrispASR say Apache-2.0 in one file and MIT in
another. We ship both texts. The model itself is Apache-2.0 and is not part of this program. NVIDIA's CUDA files have their
own terms and never come with this repo. We are not lawyers.

**What would change it:** a part that we need with another license.
