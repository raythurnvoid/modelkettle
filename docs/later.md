# Later: rules that we left out on purpose

Four reviews of the first plan each found holes that the last fix had made. That is a sign of too many rules. So a rule
is in draft 0.1 only when one of these is true:

- **S**: two apps cannot share a model without it.
- **W**: without it, sound or a key reaches a wrong program, or an app loses a sound or a file.
- **P**: it happens with two normal apps on one computer.

Everything else is here, one line each. A line comes back when a real case shows that it is needed.

| Left out | What happens without it |
|---|---|
| **connect** | |
| Leave out a version that crashed three times, for 24 hours | Each `connect` tries the newest version again. It costs up to 15 seconds when that one is broken |
| Notice a version that starts, but fails in each job | The apps get errors until a new version comes. We test each version before a release |
| Repair a damaged version folder (a hash of each file) | The version does not start, and the next older one is used. Without one: the user deletes `.modelkettle` |
| Refuse a home folder behind a link | A user who moves `.modelkettle` to a place where others can write takes that risk |
| Allow administrator rights when all programs of the user have them (no UAC) | `connect` gives an error on such a computer |
| Leave the job object of the app (`CREATE_BREAKAWAY_FROM_JOB`) | Some apps end their child programs with them. Then the service ends too, and the next `connect` starts it again |
| Set normal priority and all processors | An app with low priority starts a service with low priority |
| **Apps** | |
| Ask for a proof every 2 seconds while waiting for a job | An app notices a service that hangs only at its next job |
| After a lost connection, send one sound at a time to find the bad one | A good sound can be lost two times because of a bad one. The app keeps it and tells the user |
| Remove control characters before an administrator app types a text | A bad program that poses as the service can press Enter in that app |
| **Service** | |
| `X-App-Id`: turns between apps, a limit for each app, own places for `live` | An app that sends many jobs at once makes the others wait. The contract asks for one or two at a time |
| `prepare`: load a model early, and hold background work while a key is down | A short silent sound loads the model. A dictation stops background work within 100 ms in 98 of 100 cases |
| `GET /v1/service` with the key: loaded models and limits | The app learns the version from `connect`, and the card from each answer |
| Refuse web pages by `Origin` and `Host` | A web page does not know the key, so it can only ask for a proof |
| Own error codes next to the HTTP status | The status and the message say enough |
| A watch that ends the service when it hangs | `connect` ends it after 35 seconds |
| Notice a start on a nearly full card that is 3 to 9 times slower, and start again when the card has room | With our setting for Vulkan it did not happen in 31 starts. When it happens, the worker stays slow until the card has room ([decision 8](decisions.md#8-vulkan-for-every-card-cuda-as-the-exception)). The Windows counter "GPU Process Memory, Shared Usage" shows it, `QueryVideoMemoryInfo` does not |
| Turn off crash reports with memory in them | Windows can save a crash report with sound in it, when the user has turned on such reports |
| Describe `service.txt`, its lock and the exit codes in the contract | Only our program can be the service. For the apps nothing changes |
| **Models** | |
| Remove model files that no app uses, after 30 days | An app that is removed without deleting its name in `.modelkettle/hub` leaves the file on the disk (367 MB) |
| Let apps delete a file while it is loaded | The app must try again later. Then the file is always the one that was checked, also when a worker starts again |
| Remember which files were checked | The check runs at each load, next to the load |
| Keep two names of the same SHA-256 apart while the file is checked | When one app names a wrong file, a job of another app in the same half second gets 409 too |
| Make the unused reserve of the engine smaller | For each loaded model, Windows promises 631 MiB to the engine, which uses less than 0.1 MiB of them. The rest takes no RAM. But when Windows has promised nearly all its memory (RAM and page file), a program can fail to start |
| One order of jobs over two models | Each model has its own order. A dictation for one does not stop background work for the other |
| **Jobs** | |
| Try a broken card again after 1, 2, 4 … minutes | After two failures in a row the card is out until the model leaves the memory |
| A shorter time limit for `live` jobs | When a card hangs, a dictation of 10 seconds waits 7 seconds before the processor takes it |
| A stop inside the longest step of the card, or background pieces of 15 seconds | A dictation can wait 0.1 s next to a piece of 30 s, and longer on a busy computer |
| A higher Windows priority for a job that must stop | On a full processor the stop can take longer. We tried it, and the test was too short to show a gain |
