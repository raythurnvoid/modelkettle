// A small app to see the sharing. Run it in two terminals: both use one loaded model.
// node examples/app.mjs <modelkettle.exe> <model.gguf> <sound.wav> [own]
// With `own` the app gets a service of its own, as apps do without sharing. Then the card holds a second copy.
import { execFile } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { setTimeout as sleep } from 'node:timers/promises'
import { promisify } from 'node:util'
import { Client } from './client.mjs'

const [program, model, sound, own] = process.argv.slice(2)
if (!sound) throw Error('Usage: node examples/app.mjs <modelkettle.exe> <model.gguf> <sound.wav> [own]')
if (own) process.env.MODELKETTLE_HOME = path.join(os.tmpdir(), 'modelkettle-own-' + process.pid)
process.env.MODELKETTLE_MODEL = path.resolve(model)

// The card memory of all copies, from the Windows counter that the Task Manager shows too.
const counter = `$ids = (Get-Process modelkettle).Id
$copies = (Get-Counter '\\GPU Process Memory(*)\\Dedicated Usage').CounterSamples | Where-Object { $_.CookedValue -gt 1MB -and $ids -contains ($_.InstanceName -split '_')[1] }
'{0:N0} MiB in {1} loaded model(s)' -f (($copies | Measure-Object CookedValue -Sum).Sum / 1MB), @($copies).Count`

const client = new Client(program), wav = fs.readFileSync(sound)
// A wrong path of the program shows here, and a wrong path of the model when no service runs yet.
// transcribe() would try again and again.
await client.connect()
for (;;) {
  const begun = performance.now()
  const { text, service } = await client.transcribe(wav, { model: path.basename(model), priority: 'live' })
  const ms = Math.round(performance.now() - begun)
  const { stdout } = await promisify(execFile)('powershell.exe', ['-NoProfile', '-Command', counter], { windowsHide: true })
  console.log(`${client.service.url}  ${ms} ms on ${service.device}  |  card: ${stdout.trim()}  |  ${text.slice(0, 60)}`)
  await sleep(1000)
}
