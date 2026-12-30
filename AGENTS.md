# Working rules

For people and coding agents who change this repo. Use simple English and short sentences.

## What this is

One small background service per user. It holds one loaded copy of an AI model, and several apps use it over a local web
address. Read first: `README.md`, `docs/contract.md` (what apps can count on), `docs/decisions.md` (why it is built like
this), `docs/plan-phase-2.md` (how the first version was planned), `docs/later.md` (rules that we left out on purpose:
read it before you add one).

## Folders

| Folder | What is in it |
|---|---|
| `service/` | `connect`, and the front: web address, model files, order of jobs. It runs no model and touches no card. `system_windows.cpp` holds what the front needs from Windows. `common/child.cpp` and the workers have Windows code of their own. |
| `engines/<name>/` | One folder per engine: the worker that holds the model, its patch, its licenses. |
| `common/` | Small code that the front and the workers share. |
| `cmake/` | `downloads.cmake`: every download with version and SHA-256. `ggml.cmake`: the card and processor libraries. |
| `tests/` | Tests that run without a model and without a card. `modelkettle-fake.exe` is the real front with a fake speech worker. `tests/fake_llama.cpp` stands in for `llama-server.exe`. The time limits are much shorter there. |
| `examples/` | `client.mjs`: the rules for apps in code. The tests use it too. |
| `scripts/` | `build.mjs`: configure, build, test, install. `release.mjs`: makes and tests a release, publishes nothing. `update.mjs`: the signed file. |
| `docs/` | Contract, decisions, plans. |

A new engine gets its own folder in `engines/`. An engine for speech speaks the protocol in `engines/crispasr/worker.h`, one for text
the one in `engines/llama/worker.h`. A new card or
system gets its download in `cmake/downloads.cmake` and its folder rule in `cmake/ggml.cmake`.

## Build and test

`node scripts/build.mjs` does all steps. `--build <folder>` builds in another folder, `--downloads <folder>` reuses
files.

- Set `MODELKETTLE_HOME` to a new folder when you try your build. `connect` starts the copy in `versions/<x.y.z>/`, so
  without a new folder or a new version number you run the old program.
- Start in a new build folder after a change of `crispasr.patch`. CMake does not patch again.
- The tests in `tests/` need no model. A change of the engine, the patch or the GGML version also needs a run with the
  real model: the same text and the same word times as before, on the card and on the processor.
- Prove each protection: turn it off, see the named check fail, turn it on again.
- Measure on a real computer before you write a number down. Write the date, the card, the driver and how many runs.

## Rules for the code

- C++20, no new library without a decision in `docs/decisions.md`. Simple code, short comments.
- The front never loads a card library. A broken driver must not end it.
- Never write sound, text, word lists or keys to a file or a log. Not in tests either. `llama-server` can do that with the wrong setting, so it gets only
  named environment variables, and its output goes nowhere.
- Never use another model than the one an app asked for. Never ignore a setting in silence: refuse it.
- File rights on Windows go to the user ID (SID), never to a user name. On a computer with the same name as its user,
  Windows gives the right to the computer.
- `GGML_VK_DISABLE_COOPMAT2=1` is set in the front, because a worker can not set it for its own card library.
- A worker is a child of the front and never outlives it.
- A change of what apps see is a change of `docs/contract.md` in the same commit.
- An old `connect` must be able to start a new service, and an old service must be able to start a new one next to
  itself (`serve <process> <handle> <model> <device> …`, with `text:<device>` for a text model, always after the speech models). So a change of the files
  in `.modelkettle` or of the command line needs a new folder name.
- The private key for releases is never in this repo, on GitHub or in a log.

## Rules for the repo

- This repo is public. No names of people, private apps, paths of a real computer, recordings, spoken text or
  keys in files, tests, commits or screenshots. Test sound comes from public data sets, and only its address is here.
- No model files and no card libraries in Git.
- Keep the license texts of all parts. `NOTICE` lists them. Check the license before you copy code.
- Every download has a fixed version and a SHA-256.
- Stage files by name. One topic per commit.
- Do not publish, tag or push without the owner's yes.
