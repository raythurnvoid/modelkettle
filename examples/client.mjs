// How an app uses the shared service. It follows docs/contract.md. Copy this file into your app. It needs Node 22.
import { execFile } from 'node:child_process'
import { createHmac, randomBytes } from 'node:crypto'
import http from 'node:http'
import { setTimeout as sleep } from 'node:timers/promises'
import { promisify } from 'node:util'

const run = promisify(execFile)
// Seconds before each new try. After these, each minute.
const pauses = [0, 2, 10, 30]

// node:http and not fetch: fetch gives up after 5 minutes, and an app can turn on a proxy for it.
// `agent: false` makes a new connection each time, and never uses a proxy.
function request(url, options, body) {
  return new Promise((resolve, reject) => {
    http.request(url, { agent: false, ...options }, async (answer) => {
      try {
        resolve({ status: answer.statusCode, body: JSON.parse(Buffer.concat(await answer.toArray())) })
      } catch (error) {
        reject(error)
      }
    }).on('error', reject).end(body)
  })
}

export class Client {
  // What `connect` printed. Keep it in memory only.
  service
  #program
  #connecting

  // `program` is modelkettle.exe in the folder of your app.
  constructor(program) {
    this.#program = program
  }

  // Finds or starts the service. All jobs of the app wait for the same run.
  connect() {
    return this.#connecting ??= run(this.#program, ['connect'], { timeout: 60_000, windowsHide: true })
      .then(({ stdout }) => { this.service = JSON.parse(stdout) })
      .finally(() => { this.#connecting = undefined })
  }

  // True when the program at this address is still the service. It gets no key and no sound before that.
  async #isReal({ url, proof_key }) {
    const nonce = randomBytes(16).toString('hex')
    const { body } = await request(`${url}/v1/service?nonce=${nonce}`, { signal: AbortSignal.timeout(1000) })
    return body.proof === createHmac('sha256', proof_key).update(nonce).digest('hex')
  }

  // Gives the answer of part 4 of the contract. `wav` is a Buffer. `fields` are the form fields: model, priority, language and so on.
  // It tries again while the service is gone. An error means: keep the sound and tell the user.
  async transcribe(wav, fields, { signal } = {}) {
    const form = new FormData()
    form.set('file', new Blob([wav]), 'sound.wav')
    for (const [name, value] of Object.entries(fields)) form.set(name, value)
    const message = new Response(form)
    const type = message.headers.get('content-type'), body = Buffer.from(await message.arrayBuffer())
    for (let tries = 0, lost = 0; ; tries++) {
      if (tries) await sleep(1000 * (pauses[tries - 1] ?? 60), undefined, { signal })
      let sent = false
      try {
        if (!this.service) await this.connect()
        const service = this.service
        if (!await this.#isReal(service)) throw Error('Another program has the address of the service.')
        sent = true
        const answer = await request(service.url + '/v1/audio/transcriptions',
          { method: 'POST', signal, headers: { authorization: 'Bearer ' + service.key, 'content-type': type } }, body)
        if (answer.status === 200) return answer.body
        if (answer.status === 429) {
          await sleep(2000, undefined, { signal })
          tries = -1
          continue
        }
        if (answer.status !== 401 && answer.status !== 503) throw Object.assign(Error(answer.body.error.message), { status: answer.status })
      } catch (error) {
        // The same sound can be the reason why the service ends. So it is not sent a third time.
        if (error.status || signal?.aborted || (sent && ++lost === 2)) throw error
      }
      this.service = undefined
    }
  }
}
