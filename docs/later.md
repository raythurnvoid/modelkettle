# Later: rules that we left out on purpose

Four reviews of the first plan each found holes that the last fix had made. That is a sign of too many rules. So a rule
is in the contract only when one of these is true:

- **S**: two apps cannot share a model without it.
- **W**: without it, sound or a key reaches a wrong program, or an app loses a sound or a file.
- **P**: it happens with two normal apps on one computer.

Everything else is here, one line each. A line comes back when a real case shows that it is needed.

**Came back in 0.2**, because a dictation app and a meeting recorder start to use the service: load a model early and keep
it (now `/v1/hold`), normal priority for the service, a second way for word lists, and a new copy in place of a damaged one.

| Left out | What happens without it |
|---|---|
| **connect** | |
| Leave out a version that crashed three times, for 24 hours | A version that worked and then does not start any more is tried by each `connect`. It costs up to 15 seconds |
| Notice a version that worked and then fails in each job, for example after a new driver | The apps get errors until a new version comes |
| In a change, take the lock from the old service at once | The old one keeps it until its last job is done. When the new one crashes in this time, the apps wait for the end of these jobs |
| Refuse many open connections of one program | A program with 600 of them can make `connect` end a good service. The next one starts at once |
| Look for a damaged file in a version that still starts | `connect` makes a new copy only when its version does not start. When a file for the card is damaged, each job on the card gets `no_card` |
| Look at a damaged newer version while an older service runs | The newer app uses the older service. The new copy comes when that service has ended: at the earliest after 15 minutes, or after days when an app holds a model |
| Refuse a home folder behind a link | A user who moves `.modelkettle` to a place where others can write takes that risk |
| Allow administrator rights when all programs of the user have them (no UAC) | `connect` gives an error on such a computer |
| Leave the job object of the app (`CREATE_BREAKAWAY_FROM_JOB`) | Some apps end their child programs with them. Then the service ends too, and the next `connect` starts it again |
| Use all processors | An app that Windows allows only some processors starts a service with the same limit |
| Keep an app with its own copy from connecting while the user removes modelkettle | When such an app connects again and again, `remove` can say after 15 seconds that some files are still in use. The user closes the app and tries again |
| **Updates** | |
| Notice that somebody hides a new release, or offers an old one (a date in the signed file) | A person who controls the network can keep a user on the old version. Who has the account with the releases can offer an old one that we signed, above the version of the user |
| A second message when a new version takes over | The update result says the new version is installed. It can still be waiting for a safe switch |
| Look for a paid internet connection | A release takes 23 MB of it |
| The proxy of a company network | If the download fails, the user must request the update again |
| Delete a copy that ended in the middle, for example when the power goes off | Up to 70 MB stay until modelkettle is removed |
| An own limit for the size of a download | `curl.exe` has one. Before its version 8.4 it works only when the server tells the size, and then the limit of ten minutes ends it |
| **Apps** | |
| Ask for a proof every 2 seconds while waiting for a job | An app notices a service that hangs only at its next job |
| After a lost connection, send one sound at a time to find the bad one | A good sound can be lost two times because of a bad one. The app keeps it and tells the user |
| Remove control characters before an administrator app types a text | A bad program that poses as the service can press Enter in that app |
| **Service** | |
| `X-App-Id`: turns between apps, a limit for each app | An app that sends many jobs at once makes the others wait. The contract asks for one or two at a time |
| Own places for `live` | When 48 jobs run or wait, a dictation gets 429 too and asks again after 2 seconds. That needs an app that does not follow the contract |
| Stop background work while a dictation key is down | A dictation stops background work within 100 ms in 98 of 100 cases |
| `GET /v1/service` with the key: loaded models and limits | The app learns the version from `connect`, and the card from each answer or from the connection that holds the model |
| Refuse web pages by `Origin` and `Host` | A web page does not know the key, so it can only ask for a proof |
| Take sound as 32-bit numbers too | An app with such sound has to round it to 16 bit. That changed a word or a comma in 18 of 530 pieces of very quiet sound, and in 1 of 383 normal ones. It was as often better as worse: in the quiet ones 178 wrong words with 16 bit and 179 without, of 11,241 |
| Ask a worker without a job to free its model and to end by itself | The service ends it from outside. Windows and the driver clean up: 0 of about 120 such ends had an error of the driver |
| An optional download for CUDA | A Windows app can request CUDA with the exact files. How to supply them is open ([decision 8](decisions.md#8-vulkan-for-every-card)) |
| A watch that ends the service when it hangs | `connect` ends it after 35 seconds |
| Notice a start on a nearly full card that is 3 to 9 times slower, and start again when the card has room | With our setting for Vulkan it did not happen in 31 starts. When it happens, the worker stays slow until the card has room ([decision 8](decisions.md#8-vulkan-for-every-card)). The Windows counter "GPU Process Memory, Shared Usage" shows it, `QueryVideoMemoryInfo` does not |
| Turn off crash reports with memory in them | Windows can save a crash report with sound in it, when the user has turned on such reports |
| Describe `service.txt`, its lock and the exit codes in the contract | Only our program can be the service. For the apps nothing changes |
| **Models** | |
| Remove model files that no app uses, after 30 days | An app that is removed without deleting its name in `.modelkettle/hub` leaves the file on the disk (367 MB) |
| Let apps delete a file while it is loaded | The app must try again later. Then the file is always the one that was checked, also when a worker starts again |
| Remember which files were checked | The check runs at each load, next to the load |
| Keep two names of the same SHA-256 apart while the file is checked | When one app names a wrong file, a job of another app in the same half second gets 409 too |
| Make the unused reserve of the engine smaller | For each loaded model, Windows promises 631 MiB to the engine, which uses less than 0.1 MiB of them. The rest takes no RAM. But when Windows has promised nearly all its memory (RAM and page file), a program can fail to start |
| One order of jobs over two models | Each model has its own order. A dictation for one does not stop background work for the other |
| **Text models** | |
| Tool calls, pictures and sound in a text job, other routes such as embeddings | The app gets 400 or 404 |
| Choose the context or the guessing of words for each app | All apps share one context size. Guessing makes a text that repeats its input about twice as fast, and free writing 14 to 20% slower |
| Keep the prompts of an app that holds the model | Many long prompts of other apps push them out. The next job then reads its prompt again: 0.2 to 0.3 s for 1,000 tokens (RTX 2060) |
| Go on with a stopped stream | The app sends the job again |
| An order between speech and text on one card | Both work at the same time and slow each other a little |
| Take the room of a held text model for a speech model | Speech gets `card_full` when another program filled the card after the speech model left ([contract, part 9](contract.md#9-text-models-llms)) |
| **Jobs** | |
| Leave out the word times for `json` | The service finds the word times for each job. Nobody measured yet what that costs |
| A shorter time limit for `live` jobs | When a card hangs, a dictation of 10 seconds waits 7 seconds before the app gets the error |
| A shorter time limit when an app closes its job | When a draft hangs in the card, the next job waits up to 5 seconds, and then until the model is loaded again |
| A stop inside the longest step of the card, or background pieces of 15 seconds | A dictation can wait 0.1 s next to a piece of 30 s, and longer on a busy computer. When a draft of 25 s was only 50 ms old, the last job came 59 ms later, and 21 ms later with the own program of a dictation app (middle of 40, RTX 2060) |
| A higher Windows priority for a job that must stop | On a full processor the stop can take longer. We tried it, and the test was too short to show a gain |
