// A small app to see the sharing. Run it in two terminals: both use one loaded model.
// node examples/app.mjs <modelkettle.exe> <model.gguf> <sound.wav> [own]
// With `own` the app gets a service of its own, as apps do without sharing. Then the card holds a second copy.
import { execFile } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { setTimeout as sleep } from 'node:timers/promises'
import { promisify } from 'node:util'
import { Client, shareModel } from './client.mjs'

const [program, model, sound, own] = process.argv.slice(2)
if (!sound) throw Error('Usage: node examples/app.mjs <modelkettle.exe> <model.gguf> <sound.wav> [own]')
if (own) process.env.MODELKETTLE_HOME = path.join(os.tmpdir(), 'modelkettle-own-' + process.pid)
const name = 'cattworks/kiita-nano-gguf@3be067a8413ead612bc246ef5630f56d5fb7eeb8/kiita-nano-v1.7.0-r2_edge-rec_ctc-Q5_K_M.gguf' +
  '#sha256:93f372f3d15b8f0d6cfe92d31220ed8bf672ac1ac8b5fb45dc9517616dcbd491'

// The card memory of all copies, from the Windows counter that the Task Manager shows too.
const counter = `$ids = (Get-Process modelkettle).Id
$copies = (Get-Counter '\\GPU Process Memory(*)\\Dedicated Usage').CounterSamples | Where-Object { $_.CookedValue -gt 1MB -and $ids -contains ($_.InstanceName -split '_')[1] }
'{0:N0} MiB in {1} loaded model(s)' -f (($copies | Measure-Object CookedValue -Sum).Sum / 1MB), @($copies).Count`

const client = new Client(program), wav = fs.readFileSync(sound)
// A wrong path of the program shows here. transcribe() would try again and again.
await client.connect()
for (;;) {
  const begun = performance.now()
  const send = () => client.transcribe(wav, { model: name, priority: 'live' })
  const { text, service } = await send().catch((error) => {
    // The service does not have the model file yet.
    if (error.status !== 409 || error.param !== 'model') throw error
    shareModel(model, name)
    return send()
  })
  const ms = Math.round(performance.now() - begun)
  const { stdout } = await promisify(execFile)('powershell.exe', ['-NoProfile', '-Command', counter], { windowsHide: true })
  console.log(`${client.service.url}  ${ms} ms on ${service.device}  |  card: ${stdout.trim()}  |  ${text.slice(0, 60)}`)
  await sleep(1000)
}
