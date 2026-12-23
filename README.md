# modelkettle

**One loaded AI model for all apps on a computer.** Draft 0.1. Speech to text only. Not ready for real use.

**For you if** two apps on your computer use the same speech model at the same time. With one app it saves nothing. The
sharing is not built yet.

> **The problem.** A dictation app loads a speech model into the graphics card. A meeting recorder loads the same model
> again. Each copy takes 430 to 980 MiB. With a game or other models next to it, the card gets full.

**The idea.** One small service per user loads the model once. All apps send their sound to it over a local web address.

```
   without                                   with modelkettle

   dictation app   ── model ─┐               dictation app   ─┐
   meeting recorder ─ model ─┼─ card         meeting recorder ┼─ modelkettle ── model ── card
   your app        ── model ─┘               your app        ─┘      (one per user)
```

Nothing leaves the computer. The apps do not know each other. Every app brings the same program, but only one copy is
installed and runs.

## What works today, and what does not

| Part | State |
|---|---|
| Speech to text with word times, on the card or on the processor | **works** (Windows) |
| Three priorities. A dictation stops a running job of lower priority, and that job runs again later | **works** |
| The same job goes to the processor when the card is full, missing or broken, and later back to the card | **works**. After two failures the card stays off until the program starts again |
| `connect`: one command finds or starts the one service for all apps | **not built yet** ([contract](docs/contract.md), [plan](docs/plan-phase-2.md)) |
| Model named by commit and SHA-256, word lists, a sign for suspect text, error codes | **not built yet** |
| Download packs, installers, macOS, Linux | **not built yet** |

So today it is one program that one app starts. Sharing between apps comes next.

## Use it from an app

**Today:** build it (below), get the [model file](https://huggingface.co/cattworks/kiita-nano-gguf)
`kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf` (367 MB), and start the program with a secret of your choice.

```powershell
$env:MODELKETTLE_KEY = '<16 characters or more>'
.\modelkettle.exe --model <file.gguf> --card <folder of the program>\vulkan
```

It prints `{"event":"listening","port":50123}`.

It takes WAV files with 16 kHz, one channel, 16 bit and at most 30 seconds. A client for the OpenAI speech route should
work, if it sends such a file. We tested only this, in Node:

```js
const form = new FormData()
form.set('file', new Blob([await readFile('speech.wav')]), 'speech.wav')
form.set('model', 'kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf') // later: the full name from the contract
form.set('response_format', 'verbose_json')
form.set('priority', 'live')
const answer = await fetch('http://127.0.0.1:50123/v1/audio/transcriptions', {
  method: 'POST', body: form, headers: { Authorization: 'Bearer ' + key }
})
const { text, words } = await answer.json()
```

**Later** (*not built yet*) no app starts or finds anything by hand. One command does it, and a short check makes sure
that the app talks to the real service:

```js
const { stdout } = await promisify(execFile)('<your app>/modelkettle/modelkettle.exe', ['connect'])
const { url, key, proof_key } = JSON.parse(stdout)
const nonce = randomBytes(16).toString('hex') // a random number, used once
const { proof } = await (await fetch(`${url}/v1/service?nonce=${nonce}`, { signal: AbortSignal.timeout(1000) })).json()
const real = proof === createHmac('sha256', proof_key).update(nonce).digest('hex')
// not real, or no answer: send nothing, run connect again
```

The [contract](docs/contract.md) has the full rules on two pages.

## How it works

- **Two processes.** The *front* has the web address and the order of the jobs. It touches no graphics card. The
  *worker* holds the loaded model. When the card or its driver breaks, only the worker ends, and the same job runs again
  on the processor.
- **Three priorities.** `live`: a person waits for this text. `interactive`: a person watches, for example live
  captions. `background`: nobody waits. A higher job stops a lower one, which runs again later.
- **One card library for all cards.** Vulkan is made for NVIDIA, AMD and Intel cards. We tested one NVIDIA card. CUDA is
  the exception, not the rule.
- **The way back.** While the card has no room, the processor does the work, and the card is tried again every 30
  seconds.

Why it is built like this, with numbers and the other ways we looked at: [decisions](docs/decisions.md).

## Limits

- **Only worth it when two apps use the same model at the same time.** For two of our own apps we expect 433 to 603 MiB
  less card memory while both use it. In the rest of the day it saves nothing, or takes a little more. This is not
  measured yet, and it starts only when both apps use the service.
- **A full card has no promise.** While a game or a render fills the card, a dictation can come half a second later, in
  rare cases more than a second.
- On Windows a worker that starts on a nearly full card can run 3 to 9 times slower. [Decision
  8](docs/decisions.md#8-vulkan-for-every-card-cuda-as-the-exception) has the numbers and the plan.
- Any program of the same user can read the key and use the service. Other users cannot read it.
- One model today: Kiita Nano, 14 languages, pieces of at most 30 seconds.

## What is tested

| Tested | On |
|---|---|
| Text and word times, speed, memory, full card, crash of the worker | One laptop: Windows 11, NVIDIA RTX 4060 (8 GB), driver 621.24 |
| The same text on a graphics unit inside an Intel processor | The same laptop. The program does not use such units yet |
| The engine code compiled, and the tests without a model passed. That was before the code moved to this repo | Linux (WSL), without a card |

**Not tested:** AMD and Intel cards, other NVIDIA cards, any card on Linux, and everything on macOS.

## Build

Windows: Visual Studio 2022 build tools with C++ and CMake. Linux and macOS: CMake 3.26, Ninja and a C++20 compiler.
Node 22 runs the script. It downloads about 115 MB of fixed versions and checks their SHA-256.

```
node scripts/build.mjs
```

The program is then in `build/install`. [AGENTS.md](AGENTS.md) has the working rules of this repo.

## License

[Apache-2.0](LICENSE). A build holds parts of other projects, see [NOTICE](NOTICE). The model is not part of it and has
its own license.
