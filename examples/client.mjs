// How an app uses the shared service. It follows docs/contract.md. Copy this file into your app. It needs Node 22.
import { execFile } from 'node:child_process'
import { createHash, createHmac, randomBytes } from 'node:crypto'
import fs from 'node:fs'
import http from 'node:http'
import os from 'node:os'
import path from 'node:path'
import { setTimeout as sleep } from 'node:timers/promises'
import { promisify } from 'node:util'

const run = promisify(execFile)

// The proof and the request after it go over one new connection, and never over a second one. Else the service can end between
// the two, and another program that gets its port also gets the key and the sound. It never uses a proxy.
function newConnection() {
  const agent = new http.Agent({ keepAlive: true, maxSockets: 1 }), connect = agent.createConnection
  let used = false
  agent.createConnection = (options, done) => {
    if (used) return void done(Error('The connection ended.'))
    used = true
    return connect.call(agent, options)
  }
  return agent
}

// node:http and not fetch: fetch gives up after 5 minutes, and an app can turn on a proxy for it.
// `onEvent` gets each event of an answer that comes in pieces, and the last one is the `body`.
function request(url, options, body, onEvent) {
  return new Promise((resolve, reject) => {
    http.request(url, options, async (answer) => {
      try {
        if (answer.headers['content-type'] === 'text/event-stream') {
          let text = '', event
          for await (const data of answer.setEncoding('utf8')) {
            const lines = (text += data).split('\n')
            text = lines.pop()
            for (const line of lines) if (line.startsWith('data: {')) onEvent(event = JSON.parse(line.slice(6)))
          }
          return resolve({ status: event.error ? 500 : answer.statusCode, body: event })
        }
        resolve({ status: answer.statusCode, body: JSON.parse(Buffer.concat(await answer.toArray())) })
      } catch (error) {
        reject(error)
      }
    }).on('error', reject).end(body)
  })
}

const isOlder = ({ contract = '0.4' }, least) => contract.localeCompare(least, 'en', { numeric: true }) < 0

// Not os.homedir(): the app can have another USERPROFILE than the service.
const home = () => process.env.MODELKETTLE_HOME ?? path.join(os.userInfo().homedir, '.modelkettle')

// All apps connect here. If the user removed it, wait for a new request.
export const programPath = () => path.join(home(), 'modelkettle.exe')

// Only when the user asks for setup or repair. To update, run programPath() with the argument "update".
// Never download a newer copy on startup or after a connection error. `url` and `sha256` are those of the
// ZIP of one release: write them into the code of your app. Never call it with administrator rights: other programs of the user can
// change the temporary folder.
export async function install(url, sha256) {
  if (fs.existsSync(programPath())) {
    try {
      await new Client().connect()
      return
    } catch {
      // Removal can leave the program at this path, or a file of its version can be missing.
    }
  }
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'modelkettle-')), zip = path.join(folder, 'modelkettle.zip'), files = path.join(folder, 'files')
  try {
    const content = Buffer.from(await (await fetch(url)).arrayBuffer())
    if (createHash('sha256').update(content).digest('hex') !== sha256) throw Error('The download is not the right release.')
    fs.writeFileSync(zip, content)
    fs.mkdirSync(files)
    await run(path.join(process.env.SystemRoot, 'System32/tar.exe'), ['-xf', zip, '-C', files])
    // It copies its folder to its place and starts from there.
    await run(path.join(files, 'modelkettle.exe'), ['connect'], { timeout: 60_000, windowsHide: true })
  } finally {
    // A virus scanner can have a file open for a moment.
    fs.rmSync(folder, { recursive: true, force: true, maxRetries: 10 })
  }
}

// Gives the service the model file of your app. Call it when a job gives 409 with the param `model`, then send the job again.
// It makes a second name for the same file, in the folder of the service. `name` is the full name of part 3 of the contract.
export function shareModel(file, name) {
  const [, owner, repo, commit, base] = /^(.+)\/(.+)@(.+)\/(.+)#/.exec(name)
  const place = path.join(home(), 'hub', `models--${owner}--${repo}`, 'snapshots', commit, base)
  const next = place + '.' + randomBytes(8).toString('hex')
  fs.mkdirSync(path.dirname(place), { recursive: true })
  try {
    const real = fs.realpathSync(file)
    try {
      fs.linkSync(real, next)
    } catch {
      // Windows refuses a second name on another drive, and for a file that the user cannot change (C:\Program Files).
      fs.copyFileSync(real, next)
    }
    // The file of another app can be there, and it can be wrong. It goes only when the new one is ready.
    fs.renameSync(next, place)
  } catch (error) {
    // The file there can be right: the service checks it, and nobody can replace it while the service uses it.
    if (!fs.existsSync(place)) throw error
  } finally {
    fs.rmSync(next, { force: true })
  }
}

export class Client {
  // What `connect` printed. Keep it in memory only.
  service
  #program
  #unloaded = new Set()

  // Only the example and tests start from another copy.
  constructor(program = programPath()) {
    this.#program = program
  }

  // Finds or starts the service. Call it once when your app starts: an error here means that the service did not start,
  // and the reason is in the error or in log.txt. transcribe() tries again and does not say why.
  // `least`: the contract that your app needs. Text models need 0.5.
  async connect(least = '0.4') {
    const service = JSON.parse((await run(this.#program, ['connect'], { timeout: 60_000, windowsHide: true })).stdout)
    // Before 0.4 the service changes the device by itself, and 0.4 ignores `kind` in a hold.
    if (isOlder(service, least)) throw Object.assign(Error('This app needs a newer modelkettle.'), { status: 426 })
    this.service = service
    // Reconnect only through the installed program. A retry must never install it again.
    this.#program = programPath()
  }

  // The service, after a proof that the program at this address is still the service, and the connection of this proof. It gets
  // no key and no sound before that.
  async #find(least) {
    for (let tries = 0; tries < 2; tries++) {
      if (!this.service || isOlder(this.service, least)) await this.connect(least)
      const service = this.service, agent = newConnection(), nonce = randomBytes(16).toString('hex')
      const answer = await request(`${service.url}/v1/service?nonce=${nonce}`, { agent, signal: AbortSignal.timeout(1000) }).catch(() => {})
      if (answer?.body.proof === createHmac('sha256', service.proof_key).update(nonce).digest('hex')) return { service, agent }
      agent.destroy()
      // It is gone, or another program has its address.
      if (this.service === service) this.service = undefined
    }
    throw Error('The service does not answer.')
  }

  // Keeps the model loaded until `signal` ends it, also when no job comes. When the service is gone, it starts it and holds
  // the model again. Use the same device for each job: gpu, cuda, vulkan or cpu. The callback gets the name, or null while loading.
  // After a failure it gets null, the reason as text, and a `code` when the card did not load the model.
  // While a failed CUDA hold is open, only cuda retries the load. A gpu request gets cuda_in_use.
  // On 409, shareModel() helps only for param model. For param device check code before choosing another device.
  // A text model needs kind: 'text'. `onHold` gets the ID for unload().
  async hold(model, { device = 'gpu', kind = 'speech', signal, onDevice, onHold } = {}) {
    for (let last = 0; ;) {
      // At once, but only one try in 10 seconds.
      await sleep(Math.max(0, last + 10_000 - Date.now()), undefined, { signal })
      last = Date.now()
      let service, agent, id
      try {
        ({ service, agent } = await this.#find(kind === 'text' ? '0.5' : '0.4'))
        const answer = await new Promise((resolve, reject) => {
          http.get(service.url + '/v1/hold?kind=' + kind + '&device=' + encodeURIComponent(device) + '&model=' + encodeURIComponent(model), { agent, signal, headers: { authorization: 'Bearer ' + service.key } }, resolve).on('error', reject)
        })
        let text = ''
        for await (const data of answer) {
          const lines = (text += data).split('\n')
          text = lines.pop()
          for (const line of lines) {
            const { hold, device, error, code } = JSON.parse(line)
            if (hold) onHold?.(id = hold)
            // A later service can send lines that this app does not know.
            if (onDevice && device !== undefined) process.nextTick(onDevice, device, error, code)
          }
        }
        if (answer.statusCode === 400 || answer.statusCode === 409) {
          const { message, param, code } = JSON.parse(text).error
          throw Object.assign(Error(message), { status: answer.statusCode, param, code })
        }
      } catch (error) {
        if (error.status || signal?.aborted) throw error
      } finally {
        agent?.destroy()
      }
      if (this.#unloaded.delete(id)) return
      if (this.service === service) this.service = undefined
    }
  }

  // "I am done": ends the hold with this ID. True when nobody else uses the model: then its memory is free now.
  async unload(id) {
    const { service, agent } = await this.#find('0.5')
    this.#unloaded.add(id)
    const { status, body } = await request(service.url + '/v1/hold?id=' + id, { agent, method: 'DELETE', headers: { authorization: 'Bearer ' + service.key } })
    agent.destroy()
    // The hold can have ended by itself.
    if (status !== 200) this.#unloaded.delete(id)
    return status === 200 && body.unloaded
  }

  // Gives the answer of part 4 of the contract. `wav` is a Buffer. `fields` are the form fields: model, priority, language and so on.
  // It tries again while the service is gone. An error means: keep the sound and tell the user.
  async transcribe(wav, fields, { signal } = {}) {
    const form = new FormData()
    form.set('file', new Blob([wav]), 'sound.wav')
    for (const [name, value] of Object.entries(fields)) form.set(name, value)
    const message = new Response(form)
    return this.#job('0.4', '/v1/audio/transcriptions', message.headers.get('content-type'), Buffer.from(await message.arrayBuffer()), signal)
  }

  // Gives the answer of part 9 of the contract. `fields` are the fields of the request: model, messages, priority and so on. With
  // `onText` the text comes in pieces, and the answer has only the last event. When it ends in the middle, you get an error: send it
  // again from the start.
  async chat(fields, { signal, onText } = {}) {
    if (fields.stream === true && !onText) throw new TypeError('A stream requires onText.')
    let begun = false
    const onEvent = ({ choices }) => {
      const text = choices?.[0].delta.content
      if (text) begun = true, onText(text)
    }
    return this.#job('0.5', '/v1/chat/completions', 'application/json', JSON.stringify(onText ? { ...fields, stream: true } : fields), signal, onEvent, () => begun)
  }

  async #job(least, path, type, body, signal, onEvent, begun = () => false) {
    for (let tries = 0, lost = 0; ; tries++) {
      if (tries > 1) await sleep(10_000, undefined, { signal })
      let sent = false
      try {
        const { service, agent } = await this.#find(least)
        sent = true
        const answer = await request(service.url + path,
          { agent, method: 'POST', signal, headers: { authorization: 'Bearer ' + service.key, 'content-type': type } }, body, onEvent)
        // The app ends the connection, not the service. Else Windows keeps the port busy on the side of the service.
        agent.destroy()
        if (answer.status === 200) return answer.body
        if (answer.status === 429) {
          await sleep(2000, undefined, { signal })
          tries = -1
          continue
        }
        // The model ended in this job. The same sound once more loads it again.
        if (answer.status === 500 && !begun() && !lost++) continue
        if (answer.status !== 401 && answer.status !== 503) {
          const { message, param, code } = answer.body.error
          throw Object.assign(Error(message), { status: answer.status, param, code })
        }
      } catch (error) {
        // The same sound can be the reason why the service ends. So it is not sent a third time.
        if (error.status || signal?.aborted || begun() || (sent && ++lost === 2)) throw error
      }
      this.service = undefined
    }
  }
}
