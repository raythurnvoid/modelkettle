# speech-engine

A small local speech-to-text server for [Kiita Nano](https://huggingface.co/cattworks/kiita-nano-gguf) GGUF files.
Audio in, text with word times out. Nothing leaves the computer.

- One program, one loaded model, one job at a time.
- Three priorities. A higher job stops a running lower one, which runs again after it.
- The model runs in a second process. When a card is missing, full, slow or broken, the same job goes to the next
  card library in the list, and at the end to the processor.
- While only the processor works, the cards are tried again every 30 seconds. A card that failed twice is left out.
  A full card is not a failure.
- It needs up to 680 MiB of card memory, and starts on a card only when 1 GB is free. With CUDA it needs 980 MiB or
  more, so 1.5 GB must be free.
- The first start on a card can take a minute, also after a driver update: the driver builds its programs. A job that
  waits longer than 5 seconds for that runs on the processor.

## Start

```
SPEECH_ENGINE_KEY=<16 characters or more> speech-engine --model <file.gguf> --card <folder> --card <folder>
```

| Option | Meaning |
|---|---|
| `--model` | the GGUF file |
| `--card` | a folder with one GGML card library and the files it needs. Best first. The `vulkan` (Windows, Linux) or `metal` (macOS) folder is next to the program. A folder with the CUDA files of llama.cpp release b13146 works too. |
| `--processor` | the folder of the processor libraries. Default: next to the program |
| `--threads` | processor threads. Default: 4 |
| `--port` | default: a free port |

It listens on 127.0.0.1 only and prints one line of JSON for each event: `listening` with the port, `ready` with the
device, and `failed` with the reason. It ends when its standard input closes, so it never outlives the program that
started it.

## Use

`POST /v1/audio/transcriptions` takes the same form as the OpenAI API, with `Authorization: Bearer <key>`.

| Field | Value |
|---|---|
| `file` | WAV, 16 kHz, mono, PCM16. Cut long audio in pauses, at most 30 s for each piece. Longer audio is refused. |
| `model` | the name of the GGUF file. Another name is refused. |
| `language` | a code such as `en`, or `auto` (default) |
| `response_format` | `json` (default) or `verbose_json`, which adds `words` with `start` and `end` in seconds |
| `priority` | `live`: a person waits for this answer. `interactive` (default): a person watches, for example live captions. `background`: nobody waits. Only this work decodes text that repeats itself again, and only on a card, because that is slow |
| `transcript_mode` | `verbatim` (default) or `clean` |

Close the connection to stop a job. The answer header `X-Speech-Device` names what ran it: `CUDA`, `Vulkan`, `MTL` or `CPU`.
`GET /health` gives the model and the device that is ready, or null.

## Build

CMake 3.26, Ninja and a C++20 compiler. CMake downloads pinned files and checks their SHA-256.

```
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=<folder>
cmake --build build && ctest --test-dir build && cmake --install build
```

The model code is [CrispASR](https://github.com/cattworks-studio/CrispASR) with `patches/crispasr.patch`. The GGML
libraries are the files of the llama.cpp release. Start the build in a new folder after a change of the patch.
Licenses are in the `licenses` folder of the installed program.
