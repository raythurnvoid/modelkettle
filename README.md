# modelkettle

**One loaded AI model for all apps on a computer.** Version 0.5.0 supports speech to text and text models (LLMs) on Windows.
Try it with your apps before you rely on it.

> **The problem.** A dictation app loads a speech model into the graphics card. A meeting recorder loads the same model again. Each copy takes about 630 MiB. Ten such apps would take about 6,300 MiB of a card with 8 GB. A game or another model cannot use that memory.

**The idea.** One small service per user loads the model once. All apps send their sound or their question to it over a local web address.

```
   without                                   with modelkettle

   dictation app   ── model ─┐               dictation app   ─┐
   meeting recorder ─ model ─┼─ card         meeting recorder ┼─ modelkettle ── model ── card
   your app        ── model ─┘               your app        ─┘      (one per user)
```

Your sound and text never leave the computer. The apps do not know each other. All apps use the same program, and only one
service runs. The [contract](docs/contract.md) is open: any app in any language can use the service.

## What it saves

Card memory after 45 seconds of the same work, measured on one laptop (NVIDIA RTX 4060, 8 GB, Windows 11):

| Apps that use the model | Each app with its own copy | With modelkettle |
|---|---|---|
| 1 | 630 to 662 MiB | the same |
| 2 | 1,189 to 1,292 MiB | **630 to 667 MiB** |
| 10 | about 6,300 MiB (ten times one, not measured) | **630 MiB** |

Measured on 24 December 2026. One app: 4 runs. Two apps: 7 runs with own copies, 5 with modelkettle (one more ran on the
processor and does not count). Ten apps: 3 runs. Ten later runs were in these ranges or below them: 575 MiB with two
apps, 518 MiB with ten.

In the first runs the second app saved 522 to 662 MiB. More apps took no extra memory. "Its own copy" is this same
program, started once for each app. When you read these numbers, know this:

- **Apps share only the same model file.** Ten apps with ten models load ten models. Two versions of one model count as
  two. Nothing tells apps yet which version to take.
- **With one app it saves nothing.** With two apps it saves memory only while both have the model loaded.
- **It can cost memory.** The service keeps a model for 30 seconds after its last job, or as long as an app holds it. An app can also
  say "I am done", and the model leaves at once when no other app uses it.
- **Normal memory (RAM) is not in the table, because our numbers were too uneven.** For two apps the service
  took 193 to 266 MiB, and two own copies took 391 to 441 MiB. For one app it took about 230 MiB ([decision
  3](docs/decisions.md#3-one-front-process-and-one-worker)).
- **Sharing costs speed when apps work without a pause:** two apps got about a third fewer jobs done, see
  [Limits](#limits).
- **For two apps there is a simpler way:** each one frees its own model after some minutes without work. That saves
  nothing while both apps work, and the first text after a break comes 1.3 to 3 s later ([decision
  1](docs/decisions.md#1-build-our-own-small-service-for-speech-only)).
- The program takes about 100 MB on the disk, once for all apps. The version before it stays too, so later it is about 200 MB.

## What works today, and what does not

A *job* is one piece of sound to turn into text, or one question to a text model.

| Part | State |
|---|---|
| `modelkettle connect` finds the one service of the user, or starts it. Two apps use one loaded model | **works** (Windows) |
| Speech to text with word times, on the card or on the processor | **works** (Windows) |
| Text models (LLMs) as one GGUF file, with the OpenAI route for chat, whole or in pieces. Apps share one copy and each sends its own prompt and settings. An app never gets the text of another one | **new in 0.5** (Windows) |
| Three priorities. A dictation stops a running job of lower priority, and that job runs again later | **works** |
| The app chooses the graphics card or the processor (CPU) for each model. The service never changes it. When the card is missing, full or broken, the app gets a fixed reason and decides | **works** |
| An app keeps a model loaded as long as it is open, also for hours without a job. When the app ends or crashes, the model leaves 30 seconds later. The app can also free it at once | **works** |
| Each model is one exact file, named by commit and SHA-256. Two apps with two files: two loaded models | **works** |
| One program for all apps at a fixed path. One app gets it, and the user removes it in the Windows list of installed apps | **works** (Windows) |
| A newer version takes over while apps hold a model. It loads first and does a test job with each loaded model, so no dictation waits for it. A version that fails this test is not used | **works** (Windows) |
| A damaged copy or a service that hangs is replaced | **works** (Windows) |
| **Update modelkettle** in Windows or `modelkettle.exe update` checks once and installs only a newer signed release | **works** (Windows). Tested with the command from 0.3.1 to 0.4.0 with a loaded model |
| An app with administrator rights only uses a running service and starts none | built, **not tested** with such an app |
| Error 400 for each field or value that the service cannot use, 429 when 48 speech jobs or 48 text jobs run or wait | **works** |
| A word list for each job (names and rare words), in a fast way or in a checked way that finds a little more | **works** |
| A mark for a text that repeats itself or has no end (`suspect`), and a second try for it (`repair`) | **works** |
| A ready program to download: [release 0.5.0](https://github.com/raythurnvoid/modelkettle/releases/tag/v0.5.0) | **works** (Windows) |
| Linux and macOS | **not built yet** |

## See it

Get the ZIP of the [latest release](https://github.com/raythurnvoid/modelkettle/releases/latest) and unpack it into a new
folder. Or build the program (below), then it is in `build/install`. For the example you also need this repo, Node 22 or
newer and the [model
file](https://huggingface.co/cattworks/kiita-nano-gguf/resolve/3be067a8413ead612bc246ef5630f56d5fb7eeb8/kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf)
(367 MB). Take any WAV file with 16 kHz, one channel, 16 bit and at most 30 seconds. Then run this in two terminals:

```
node examples/app.mjs <folder>/modelkettle.exe <model.gguf> <sound.wav>
```

The example runs `modelkettle.exe connect`. That installs the program: it copies it to `.modelkettle` in your home folder
and starts it. A double-click in the unpacked folder does not install it. It only looks for an update, and that fails there.

Each line ends with the start of the text of your sound. The first line takes about 3 seconds, because the model loads.
The very first time on a computer the card can need some minutes. Some later lines of a real run:

```
terminal 2 | http://127.0.0.1:51768  425 ms on vulkan  |  card: 635 MiB in 1 loaded model(s)  |  …
terminal 1 | http://127.0.0.1:51768  537 ms on vulkan  |  card: 635 MiB in 1 loaded model(s)  |  …
```

Both apps have the same address, and there is one model. Close one terminal: the other goes on. To see the difference,
add the word `own` at the end of the command in a third terminal. This app brings its own copy, as apps do today:

```
terminal 3 | http://127.0.0.1:51947  367 ms on vulkan  |  card: 1,138 MiB in 2 loaded model(s)  |  …
```

A new copy starts with 502 MiB and grows to about 630 MiB with its work.

To remove everything: remove "modelkettle" in the Windows list of installed apps. That ends the service and deletes the
folder `.modelkettle` in your home folder. The example also leaves folders `modelkettle-own-…` in the temp folder.

## Use it from an app

Copy [examples/client.mjs](examples/client.mjs) into a Node app, or write the same in your language. The
[contract](docs/contract.md) has all rules. The program is at `.modelkettle/modelkettle.exe` in the user's home folder, the same
one for all apps. One app gets it once: it downloads the ZIP of a release or brings it in its installer. Other apps use it
when it is there.

```js
import { readFile } from 'node:fs/promises'
import { Client, install, shareModel } from './client.mjs'

// Only the installing app calls this, when the user asks for setup or repair.
async function installOnRequest() {
  await install('https://github.com/raythurnvoid/modelkettle/releases/download/v0.5.0/modelkettle-0.5.0.zip',
    'b65261a7ce30603cf58d843be5a7a3d10d2943e4d8080f398632347402b4fd27')
}

// On normal startup, connect only. After removal, wait for the user to request setup again.
const client = new Client()
await client.connect() // once, when your app starts: an error here means that the service did not start
const device = 'gpu' // or 'vulkan', 'cuda' with the optional files, or 'cpu'
const model = 'cattworks/kiita-nano-gguf@3be067a8413ead612bc246ef5630f56d5fb7eeb8/kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf' +
  '#sha256:93f372f3d15b8f0d6cfe92d31220ed8bf672ac1ac8b5fb45dc9517616dcbd491'
const { text, words } = await client.transcribe(await readFile('speech.wav'), {
  model, device,
  response_format: 'verbose_json',
  priority: 'live'
})
```

The service looks for this file in the Hugging Face folder of the user. When it is not there, `transcribe` gives an
error with `status` 409 and `param` `model`. If your app has the file in another place, call `shareModel(file, name)` then, with the same
name as in `model`, and send the sound again. It makes a second name for the same file, which needs no extra space. Only
where Windows does not allow that, it makes a copy. When the service does not start, the reason is in the error or in
`log.txt`, in the folder `.modelkettle` in your home folder.

An app that must answer fast after hours without a job, such as a dictation app, also holds the model. It stays loaded
until the app ends or stops it:

```js
client.hold(model, { device, onDevice: (name, error, code) => console.log(name ?? code ?? error ?? 'the model loads') }).catch(showError)
```

For text on CUDA, put [four plain copies](docs/contract.md#optional-cuda-files-on-windows) in
`.modelkettle/versions/cuda-b13146`. The ZIP does not include them. Links do not work.
Text on Vulkan is unproven. Chat accepts text only, without tool calls, pictures or sound.
Use your own exact model file. `chat` takes the fields of the [contract](docs/contract.md#9-text-models-llms):

```js
let holdId
client.hold(textModel, { kind: 'text', device: 'cuda', onHold: (id) => { holdId = id } }).catch(showError)
const answer = await client.chat({ model: textModel, device: 'cuda', priority: 'live', max_tokens: 200,
  messages: [{ role: 'user', content: 'Write a short greeting.' }] })
console.log(answer.choices[0].message.content)
await client.unload(holdId) // "I am done": frees the memory now when no other app uses the model
```

What the client does for you:

1. It runs `modelkettle connect`. That prints the address and two keys.
2. Before each job it checks that the program at this address is still the service, and it sends the job over the same
   connection. Without this, another program could get the sound.
3. When the service is gone, it connects again and sends the sound again. When the model ends in a job, it sends the sound
   once more. After two such failures with the same sound it gives an error.
4. On 409 with `param` `device`, read the [code](docs/contract.md#6-when-something-fails). Your app can wait or
   choose another device. Use the same choice for holds and jobs. Close a failed hold before changing it.

What your app still does: it keeps the sound until it has the text. It tells the user when `transcribe` gives an error,
and when a `live` text is not there after 10 seconds.

A library for the OpenAI speech API can work too. It must send a WAV file with 16 kHz, one channel, 16 bit and at most
30 seconds, and follow [part 1 of the contract](docs/contract.md#1-get-it-and-connect): a proof before each job, no proxy, and no
sending again by itself (`maxRetries: 0`). **Without `maxRetries: 0` it can send the key and the sound to another
program.** For `background` jobs also read [part 5](docs/contract.md#5-order-of-jobs) about the time limit.

## How it works

- **Two processes.** The *front* answers at the web address and decides which job runs next. It touches no graphics
  card. The *worker* holds the loaded model. When the card or its driver breaks, only the worker ends. The app gets an
  error and can [ask for a new load](docs/contract.md#6-when-something-fails).
- **Three priorities.** `live`: a person waits for this text. `interactive`: a person watches, for example live
  captions. `background`: nobody waits.
- **Two engines.** Speech runs on [CrispASR](https://github.com/CrispStrobe/CrispASR), and text on the `llama-server` of llama.cpp. The apps see only the service.
- **One card worker per model.** Vulkan comes with the program. An app can ask for CUDA on NVIDIA with
  [four optional files](docs/contract.md#optional-cuda-files-on-windows). A generic GPU request joins either worker.
  With no worker it starts Vulkan, unless a failed CUDA hold is still open. Then the request gets `cuda_in_use`.
- **The service belongs to no app.** It goes on when the app that started it ends. It ends when no model is
  loaded and it ran for at least 15 minutes.

Why it is built like this, with numbers and the other ways we looked at: [decisions](docs/decisions.md). What we left
out on purpose: [later](docs/later.md).

## Limits

- **One loaded model does one job at a time.** Two apps that worked without a pause got 263 to 287 jobs done in 45
  seconds with the shared model, and 437 to 445 with own copies (3 runs each). One app alone got 217 to 289. Ten apps
  together got 280 (one run).
- **On a busy computer a dictation can come late.** Next to the work of another app and 3D renders, 20 of 525 dictations
  came more than 0.25 s later than normal with the shared model, and 18 of 475 with own copies. In a later test it was
  none of 400, both ways. While a render kept the card full and busy, it was 22 of 200 with the shared model (worst 5.6
  s) and 25 of 200 with own copies (worst 4.0 s). In another test the worst one of 2,725 started 8 s late ([decision
  7](docs/decisions.md#7-three-priorities-and-a-stop-inside-a-piece)).
- When no app holds a model, it leaves the memory 30 seconds after its last job. The next text then
  comes later: after 2.5 s in our test, worst 3.9 s. (20 starts shortly after each other. After a long break it can take
  longer, we did not measure it.)
- A word list helps, but it is no promise. With 1,000 words in the list, 63 of 71 names were right in our test, and 59
  without a list.
- Any program of the same user can read the key and use the service. Other users cannot read it.
- One speech model today: Kiita Nano, 14 languages, pieces of at most 30 seconds.
- Chat accepts text only. It has no tool calls, pictures or sound. Use the separate speech route to transcribe sound.
  We tried [chat](docs/contract.md#9-text-models-llms) with Gemma 4 E2B IT and Qwen2.5 0.5B Instruct (both Q4_K_M).
  Text on Vulkan is unproven. We lost two connections during the first start on an RTX 2060 and do not know why.
  In an earlier test build with the driver cache warm, speech took 80 ms longer while Gemma read a long prompt (285 ms against 205 ms alone,
  medians of 16 jobs each with 11 seconds of sound, 31 December 2026, RTX 2060, driver 621.47).

## What is tested

On 31 December 2026, both text models gave plain text and JSON on an RTX 2060 (Windows 11, CUDA, driver 621.47).
We tried two requests with Qwen. We used Gemma for the sharing tests. We have no reliable speed result for the final build.

The speech tests below ran on one laptop (Windows 11, NVIDIA RTX 4060 Laptop, driver 621.24) with 3D renders running most of the time, on 24
December 2026:

| Test | Result |
|---|---|
| Card memory with one, two and ten apps | See [What it saves](#what-it-saves) |
| Two apps start at the same moment, then the first one is closed | One loaded model, and the other app got all its texts, in 25 of 25 rounds |
| A dictation while another app works | See [Limits](#limits) |
| The card gets full after the model is loaded | 20 of 20 jobs right, in the middle 136 ms, before 130 ms. The programs that filled the card did no other work |
| Two apps with two different model files at the same time | 20 of 20 texts right, two loaded models. The second file was the same model with one changed letter in its description |
| Eight hours of sound for one service, 1,088 pieces one after the other in 6 minutes | All texts right, and the card memory stayed at 630 MiB. **Our limit for the memory that Windows has promised (not RAM) failed:** 67 MiB more at the end, 50 were allowed. In a second run with a look every 5 seconds, the worker did not grow after the first 35 pieces |
| Wrong model file, wrong key, a web page, another program on the old port | All refused. The other program got no key and no sound |
| Text and word times of 34 pieces of public sound (379 s), compared with our older program without sharing | The same on the card, and the same on the processor. Also after a stopped job and after a job with a word list |
| Search for spoken words, words of a list and keys in all files of the service | None, only the keys in `service.txt` |

**Tested only with a small made-up model:** a service that hangs.
**Not tested:** AMD and Intel cards, Linux, macOS.

## Build

Windows: Git, and the Visual Studio 2022 Build Tools with the workload *Desktop development with C++*. Node 22 or newer
runs the script. It downloads about 115 MB of fixed versions and checks their SHA-256. Then it builds and runs the
tests, which takes one and a half to three minutes. When a test fails, it installs nothing.

```
node scripts/build.mjs
```

The program is then in `build/install`. A build in another folder needs no second download: `--build <folder>
--downloads build/downloads`. [AGENTS.md](AGENTS.md) has the working rules of this repo.

### Make a Windows release

Only the publisher needs a signing tool. Users and apps need no account or key to update.
The program and the release script must agree on the public key. The signer also needs proof that the recovery copy works.

On the publisher's computer, start with a clean commit and current tags from the official repository. Run
`node scripts/release.mjs --out <new folder outside the repo>`. It builds and tests the program, checks the ZIP,
tries installing and removing it in a separate folder, and calls the local signer. It verifies
the signature before writing the final ZIP and `update.txt`. It never uploads them.

To test the ZIP before it is signed, add `--unsigned`. The command then stops before the signer and prints the second
command. That one signs the tested ZIP without a new build: `--zip <file> --sha256 <hash> --commit <commit>`. It runs all
checks again. It refuses another ZIP, other files in the folder `install` next to it, and another commit.

Before publishing, check the text and word times with the real model. Get the owner's approval for those exact
files and commit. Check the remote tag is free and the files still match. Check the tag and both downloads
from the draft before publishing. See the [signer interface](docs/decisions.md#14-updates-need-our-signature).

## Updates and the internet

Ask your agent to **update modelkettle**. Or open **Start**, search for **Update modelkettle** and choose **Yes**.
If the shortcut is missing, double-click `.modelkettle/modelkettle.exe` in your home folder. **No** closes the window
without a network request. When you downloaded the ZIP with a browser, Windows can ask once at the first update ("Windows
protected your PC"): choose **Run anyway**.

An agent runs `& "$HOME\.modelkettle\modelkettle.exe" update` once in PowerShell, without administrator rights.
There is no prompt. Both ways check the same signed release. The result says if there is no newer version,
if one is installed and can take over when safe, or if the update failed. Jobs finish on the old version.
An installed version must pass its local checks to take over.

**Upgrading from 0.3.1?** Keep a model loaded in a 0.3 app and give the service a minute without speech jobs.
See the [upgrade steps](https://github.com/raythurnvoid/modelkettle/releases/tag/v0.4.0).

The service never checks in the background. The old `updates off` command still works as a no-op. `updates on`
is no longer supported. Only a requested update contacts the release server. It sees your internet address
and that you use curl. See [decision 14](docs/decisions.md#14-updates-need-our-signature).
Windows Smart App Control can block the program,
because it has no certificate that Microsoft knows ([decision
10](docs/decisions.md#10-one-program-for-all-apps-and-a-safe-switch-after-an-update)).

## License

[Apache-2.0](LICENSE). A build holds parts of other projects, see [NOTICE](NOTICE). The model is not part of it and has
its own license.
