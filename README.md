# modelkettle

**One loaded AI model for all apps on a computer.** Draft 0.1. Speech to text, on Windows. Not ready for real use.

> **The problem.** A dictation app loads a speech model into the graphics card. A meeting recorder loads the same model again. Each copy takes about 600 MiB. With ten such apps, or with a game next to two of them, the card is full.

**The idea.** One small service per user loads the model once. All apps send their sound to it over a local web address.

```
   without                                   with modelkettle

   dictation app   ── model ─┐               dictation app   ─┐
   meeting recorder ─ model ─┼─ card         meeting recorder ┼─ modelkettle ── model ── card
   your app        ── model ─┘               your app        ─┘      (one per user)
```

Nothing leaves the computer. The apps do not know each other. Every app brings the same program, but only one copy runs.
The [contract](docs/contract.md) is open: any app in any language can use the service, and any program that follows the
contract can be the service.

## What it saves

Card memory after 45 seconds of the same work, measured on one laptop (NVIDIA RTX 4060, 8 GB, Windows 11):

| Apps that use the model | Each app with its own copy | With modelkettle |
|---|---|---|
| 1 | 630 to 662 MiB | the same |
| 2 | 1,189 to 1,292 MiB | **630 to 667 MiB** |
| 10 | about 6,300 MiB (ten times one, not measured) | **630 MiB** |

So the second app saves 522 to 662 MiB, and each more app takes nothing. "Its own copy" is this same program, started
once for each app. **With one app it saves nothing.** With two apps it saves memory only while both use the model.

## What works today, and what does not

| Part | State |
|---|---|
| `modelkettle connect` finds the one service of the user, or starts it. Two apps use one loaded model | **works** (Windows) |
| Speech to text with word times, on the card or on the processor | **works** (Windows) |
| Three priorities. A dictation stops a running job of lower priority, and that job runs again later | **works** |
| The same job goes to the processor when the card is full, missing or broken, and later back to the card | **works**. After two failures the card stays off until the service ends |
| Two apps that bring two versions, a service that hangs, apps with administrator rights | **not built yet** ([plan](docs/plan-phase-2.md)) |
| Model named by commit and SHA-256, word lists, a sign for suspect text | **not built yet** |
| Linux and macOS, installers, download packs | **not built yet**. The code for each system is in one file, and only the one for Windows exists |

## See it

Build it (below) and get the [model file](https://huggingface.co/cattworks/kiita-nano-gguf)
`kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf` (367 MB). Take any WAV file with 16 kHz, one channel, 16 bit and at most
30 seconds. Then run this in two terminals:

```
node examples/app.mjs build/install/modelkettle.exe <model.gguf> <sound.wav>
```

Each line ends with the text of your sound. Lines of a real run:

```
terminal 1 | http://127.0.0.1:54206  190 ms on vulkan  |  card: 636 MiB in 1 loaded model(s)  |  …
terminal 2 | http://127.0.0.1:54206  271 ms on vulkan  |  card: 630 MiB in 1 loaded model(s)  |  …
```

Both apps have the same address, and there is one model. Close one terminal: the other goes on. To see the difference,
add the word `own` at the end of the command in a third terminal. This app brings its own copy, as apps do today:

```
terminal 3 | http://127.0.0.1:54314  125 ms on vulkan  |  card: 1,132 MiB in 2 loaded model(s)  |  …
```

A new copy starts with 502 MiB and grows to about 630 MiB with its work.

## Use it from an app

Copy [examples/client.mjs](examples/client.mjs) into a Node app, or write the same in your language. The
[contract](docs/contract.md) has all rules.

```js
const client = new Client('<your app>/modelkettle/modelkettle.exe')
const { text, words } = await client.transcribe(await readFile('speech.wav'), {
  model: 'kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf', // later: the full name from the contract
  response_format: 'verbose_json',
  priority: 'live'
})
```

*Until models have full names, the first app sets the file for all: `MODELKETTLE_MODEL=<full path>` in its environment.*

What the client does for you:

1. It runs `modelkettle connect`. That prints the address and two keys.
2. Before each job it asks the service for a proof. So the sound never goes to another program that took the address.
3. When the service is gone, it connects again and sends the sound again.

A client for the OpenAI speech route can work too, if it sends such a WAV file and does step 2 before each job.

## How it works

- **Two processes.** The *front* has the web address and the order of the jobs. It touches no graphics card. The
  *worker* holds the loaded model. When the card or its driver breaks, only the worker ends, and the same job runs again
  on the processor.
- **Three priorities.** `live`: a person waits for this text. `interactive`: a person watches, for example live
  captions. `background`: nobody waits. A higher job stops a lower one, which runs again later.
- **One card library for all cards, and a table for the exceptions.** Vulkan is made for NVIDIA, AMD and Intel cards. A
  card that works better with another library gets a line in the table. It is empty today, because we tested only one
  card, and there CUDA was not faster in the two biggest tests.
- **The service belongs to no app.** It goes on when the app that started it ends. It ends 15 minutes after the last
  job.

Why it is built like this, with numbers and the other ways we looked at: [decisions](docs/decisions.md). What we left
out on purpose: [later](docs/later.md).

## Limits

- **On a busy computer a dictation can come late.** We sent 2,725 dictations next to the work of another app, most of
  them while 3D renders ran. 98.5% started within 0.1 s, 17 came more than a quarter of a second late, and the worst one
  8 seconds. When each app has its own copy, about as many come late ([decision
  7](docs/decisions.md#7-three-priorities-and-a-stop-inside-a-piece)).
- On Windows a worker that starts on a nearly full card can be slow. [Decision
  8](docs/decisions.md#8-vulkan-for-every-card-cuda-as-the-exception) has the numbers and what we do about it.
- Any program of the same user can read the key and use the service. Other users cannot read it.
- One model today: Kiita Nano, 14 languages, pieces of at most 30 seconds.

## What is tested

| Tested | On |
|---|---|
| Card memory with one, two and ten apps | One laptop: Windows 11, NVIDIA RTX 4060 Laptop, driver 621.24 |
| Two apps start in the same moment, then the first one is closed: the other one got all its texts in 20 of 20 rounds | The same laptop |
| A dictation while another app works: about as fast as with an own copy per app, but not always fast, see [Limits](#limits) | The same laptop, with 3D renders running |
| Text and word times, speed, full card, crash of the worker | The same laptop |

**Not tested:** AMD and Intel cards, other NVIDIA cards, Linux, macOS.

## Build

Windows: Visual Studio 2022 build tools with C++ and CMake. Node 22 runs the script. It downloads about 115 MB of fixed
versions and checks their SHA-256.

```
node scripts/build.mjs
```

The program is then in `build/install`. [AGENTS.md](AGENTS.md) has the working rules of this repo.

## License

[Apache-2.0](LICENSE). A build holds parts of other projects, see [NOTICE](NOTICE). The model is not part of it and has
its own license.
