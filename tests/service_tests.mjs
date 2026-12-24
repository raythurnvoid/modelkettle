// The real front with a fake worker, tested from outside. node tests/service_tests.mjs <modelkettle-fake.exe> [part of a test name]
// Each test runs in its own process with its own home folder. A failed test must not print a key.
import assert from 'node:assert/strict'
import { execFile, execFileSync, spawnSync } from 'node:child_process'
import { createHmac } from 'node:crypto'
import fs from 'node:fs'
import http from 'node:http'
import os from 'node:os'
import path from 'node:path'
import { setTimeout as sleep } from 'node:timers/promises'
import { promisify } from 'node:util'
import { Client } from '../examples/client.mjs'

const program = path.resolve(process.argv[2]), only = process.argv[3], folder = fs.mkdtempSync(path.join(os.tmpdir(), 'modelkettle test-'))
const home = path.join(folder, 'home'), file = path.join(home, 'service.txt'), log = path.join(home, 'log.txt')
process.env.MODELKETTLE_HOME = home
process.env.MODELKETTLE_MODEL = path.join(folder, 'model.gguf')
// The fake worker does not read it, but the service wants to see a file.
fs.writeFileSync(process.env.MODELKETTLE_MODEL, '')
const connect = async (options) => (await promisify(execFile)(program, ['connect'], { timeout: 20_000, ...options })).stdout
const events = (event) => fs.readFileSync(log, 'utf8').split('\n').filter(Boolean).map(JSON.parse).filter((line) => line.event === event)
const until = async (what, done) => {
  for (const end = Date.now() + 15_000; !done(); await sleep(50)) assert(Date.now() < end, what)
}
const service_ends = async () => {
  const { pid } = events('start')[0]
  await until('the service ends', () => { try { return !process.kill(pid, 0) } catch { return true } })
  return pid
}
// Ends the service as a crash does.
const crash = () => {
  process.kill(events('start')[0].pid)
  return service_ends()
}

// The fake worker looks only at the language.
const silence = (seconds) => {
  const size = seconds * 32_000, wav = Buffer.alloc(44 + size)
  wav.write('RIFF', 0), wav.writeUInt32LE(36 + size, 4), wav.write('WAVEfmt ', 8), wav.writeUInt32LE(16, 16), wav.writeUInt16LE(1, 20), wav.writeUInt16LE(1, 22)
  wav.writeUInt32LE(16_000, 24), wav.writeUInt32LE(32_000, 28), wav.writeUInt16LE(2, 32), wav.writeUInt16LE(16, 34), wav.write('data', 36), wav.writeUInt32LE(size, 40)
  return wav
}
const wav = silence(0.1)
const fields = { model: 'model.gguf', language: 'en' }
const hmac = (key, text) => createHmac('sha256', key).update(text).digest('hex')

// A file of a service that is gone, as after a power cut.
const write_old_address = (port) => {
  fs.mkdirSync(home)
  fs.writeFileSync(file, `{"contract":"0.1","version":"0.1.0","url":"http://127.0.0.1:${port}","key":"${'a'.repeat(64)}","proof_key":"${'b'.repeat(64)}"}\n`)
}

// A program that takes the port of the service and saves all that it gets.
const listen_as_fake = async (answer = (_, response) => response.end('{"proof":"' + '0'.repeat(64) + '"}')) => {
  const got = []
  const server = http.createServer((request, response) => {
    let body = ''
    request.on('data', (data) => { body += data })
    request.on('end', () => {
      got.push(request.method + ' ' + request.url + ' ' + JSON.stringify(request.headers) + body)
      answer(request, response)
    })
  })
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve))
  const got_only_proofs = (key) => assert(got.length && got.every((request) => request.startsWith('GET /v1/service?nonce=') && !request.includes(key)), 'it got more than questions for a proof')
  return { got_only_proofs, port: server.address().port, end: () => { server.close(), server.closeAllConnections() } }
}

const tests = {
  async 'ten programs that start at once get the same service'() {
    const lines = await Promise.all(Array.from({ length: 10 }, () => connect()))
    assert.equal(new Set(lines).size, 1)
    assert.deepEqual(Object.keys(JSON.parse(lines[0])), ['contract', 'version', 'url', 'key', 'proof_key'])
    const clients = [new Client(program), new Client(program)]
    for (const client of clients) assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    assert.equal(events('ready').length, 1, 'one worker for two apps')
    assert(await connect() === lines[0])
  },
  async 'the service does not hold on to the program that started it'() {
    const app = path.join(folder, 'app')
    fs.mkdirSync(app)
    // This also waits until the output is closed.
    const line = await connect({ cwd: app })
    assert(fs.existsSync(file), 'the output closes while the service runs')
    fs.rmdirSync(app)
    assert(await connect() === line)
  },
  async 'nobody can change or delete the address'() {
    await connect()
    for (const change of [() => fs.writeFileSync(file, 'x'), () => fs.rmSync(file), () => fs.renameSync(file, file + '.x')]) assert.throws(change, /EBUSY|EPERM|EACCES/)
  },
  async 'only the user can read the address'() {
    // The folder gives rights to all users, and so did an old file.
    fs.mkdirSync(home)
    execFileSync('icacls.exe', [home, '/grant', '*S-1-5-32-545:(OI)(CI)R'])
    fs.writeFileSync(file, 'old')
    const reader = path.join(folder, 'reader.exe'), read = () => spawnSync(reader, ['connect'], { encoding: 'utf8', timeout: 3000 }).stdout
    fs.copyFileSync(program, reader)
    const line = read(), rights = path.join(folder, 'rights')
    execFileSync('icacls.exe', [file, '/save', rights])
    assert.match(fs.readFileSync(rights, 'utf16le'), /\nD:P\(A;;FA;;;OW\)(?!\()/)
    assert(line && read() === line)
    // The same program again, now with low rights.
    fs.copyFileSync(program, reader + '.exe')
    execFileSync('icacls.exe', [reader + '.exe', '/setintegritylevel', 'low'])
    assert(!spawnSync(reader + '.exe', ['connect'], { encoding: 'utf8', timeout: 3000 }).stdout, 'a program with low rights cannot read the keys')
  },
  async 'no other program can open the same port'() {
    // PowerShell can start slowly, so it also starts the service.
    const { status } = spawnSync('powershell.exe', ['-NoProfile', '-Command', `$port = ([uri](& '${program}' connect | ConvertFrom-Json).url).Port
      $s = New-Object Net.Sockets.Socket 'InterNetwork','Stream','Tcp'; $s.SetSocketOption('Socket','ReuseAddress',$true)
      try { $s.Bind((New-Object Net.IPEndPoint ([Net.IPAddress]::Loopback),$port)); exit 7 } catch [Net.Sockets.SocketException] { exit 8 }`])
    assert.equal(status, 8)
  },
  async 'a job needs the key, and the proof is right'() {
    const { url, key, proof_key } = JSON.parse(await connect())
    for (const authorization of [undefined, 'Bearer x', 'Bearer ' + proof_key, 'Bearer ' + key + '0'])
      assert.equal((await fetch(url + '/v1/audio/transcriptions', { method: 'POST', headers: authorization ? { authorization } : {} })).status, 401)
    const nonce = '00112233445566778899aabbccddeeff'
    assert.equal(hmac('000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f', nonce), '49917e774f6e84abe2716754d2e548790a4b5db4ed356ab83b65ec923ec23fa0')
    assert.deepEqual(await (await fetch(`${url}/v1/service?nonce=${nonce}`)).json(), { proof: hmac(proof_key, nonce) })
  },
  async 'an old address does not lead to a wrong program'() {
    const fake = await listen_as_fake()
    write_old_address(fake.port)
    assert.notEqual(new URL(JSON.parse(await connect()).url).port, String(fake.port))
    fake.got_only_proofs('a'.repeat(64))
    fake.end()
  },
  async 'connect finds a later service with more fields in its answers'() {
    const fake = await listen_as_fake((request, response) => response.end(JSON.stringify({ later: 1, proof: hmac('b'.repeat(64), request.url.split('=')[1]) }, null, 1)))
    write_old_address(fake.port)
    assert.equal(new URL(JSON.parse(await connect()).url).port, String(fake.port))
    fake.end()
    fs.rmSync(file)
  },
  async 'a wrong program at the address gets no key and no sound'() {
    const client = new Client(program), fake = await listen_as_fake()
    await client.connect()
    client.service.url = 'http://127.0.0.1:' + fake.port
    const { key } = client.service
    const { text } = await client.transcribe(wav, fields)
    fake.got_only_proofs(key)
    assert.equal(text, 'verbatim')
    fake.end()
  },
  async 'a program that never answers does not stop an app'() {
    const client = new Client(program), fake = await listen_as_fake(() => {})
    write_old_address(fake.port)
    client.service = JSON.parse(await connect())
    client.service.url = 'http://127.0.0.1:' + fake.port
    let text
    client.transcribe(wav, fields).then((answer) => { text = answer.text })
    await until('the app waits 1 second for a proof', () => text)
    fake.end()
  },
  async 'an app looks for the service again after 401 and 503'() {
    for (const status of [401, 503]) {
      const client = new Client(program), fake = await listen_as_fake((request, response) => {
        if (request.method === 'POST') response.writeHead(status).end('{"error":{"message":"no"}}')
        else response.end(JSON.stringify({ proof: hmac('its key', request.url.split('=')[1]) }))
      })
      client.service = { url: 'http://127.0.0.1:' + fake.port, key: 'x', proof_key: 'its key' }
      assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
      fake.end()
    }
  },
  async 'a job goes on in a new service after a crash'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    const job = client.transcribe(wav, { ...fields, language: 'slow' })
    await sleep(500)
    const { key } = client.service
    await crash()
    assert.equal((await job).text, 'verbatim')
    assert(client.service.key !== key, 'each start makes new keys')
  },
  async 'a sound that is lost two times is not sent again'() {
    const client = new Client(program)
    const job = client.transcribe(wav, { ...fields, language: 'slower' })
    const lost = assert.rejects(job, (error) => !error.status)
    for (let i = 0, last; i < 2; i++) {
      await until('the job runs', () => fs.existsSync(file) && events('ready').length && events('start')[0].pid !== last)
      await sleep(500)
      last = await crash()
    }
    await lost
    await sleep(500)
    assert(!fs.existsSync(file), 'no new service for this sound')
  },
  async 'the answer tells the card and the times'() {
    const client = new Client(program)
    const { service, words, duration } = await client.transcribe(wav, { ...fields, response_format: 'verbose_json' })
    assert(service.device === 'vulkan' && service.run_ms < 500 && words.length === 1 && duration === 0.1, JSON.stringify(service))
    assert.equal((await client.transcribe(wav, fields)).words, undefined)
    await assert.rejects(client.transcribe(wav, { ...fields, model: 'other.gguf' }), { status: 400 })
    await assert.rejects(client.transcribe(silence(70), fields), { status: 413 })
    // The web library refuses this one by itself.
    const { url, key } = client.service, other = await fetch(url + '/v1/other', { headers: { authorization: 'Bearer ' + key } })
    assert(other.status === 404 && (await other.json()).error.message, 'each refused request gets a message')
  },
  async 'a job that takes longer than the time without a job gets its text'() {
    assert.equal((await new Client(program).transcribe(wav, { ...fields, language: 'slower' })).text, 'verbatim')
  },
  async 'a live job stops the job of another app, and an app can stop its own'() {
    const [one, other] = [new Client(program), new Client(program)], stop = new AbortController()
    let done
    const slow = one.transcribe(wav, { ...fields, language: 'slow', priority: 'background' }).then(() => { done = true })
    await until('the job runs', () => fs.existsSync(log) && events('ready').length)
    await other.transcribe(wav, { ...fields, priority: 'live' })
    assert(!done, 'the live job did not wait')
    await slow
    const left = one.transcribe(wav, { ...fields, language: 'slower' }, { signal: stop.signal })
    await sleep(500)
    stop.abort()
    await assert.rejects(left, { name: 'AbortError' })
    const begun = Date.now()
    await other.transcribe(wav, fields)
    assert(Date.now() - begun < 4000, 'the job without an app stopped')
  },
  async 'connect tells at once that the service cannot start'() {
    for (const model of ['', path.join(folder, 'wrong.gguf')]) {
      await assert.rejects(connect({ env: { ...process.env, MODELKETTLE_MODEL: model }, timeout: 5000 }), { code: 2, stderr: /The reason is in log\.txt/ }, 'model: ' + model)
      assert.match(events('error')[0].reason, /^MODELKETTLE_MODEL/)
    }
  },
  async 'it ends after some time without a job'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    const { url } = client.service
    // That time starts again with each job, and again when it is done.
    const pauses = []
    for (let i = 0; i < 2; i++) {
      const begun = Date.now()
      await sleep(1500)
      const { service } = await client.transcribe(wav, { ...fields, language: 'slow' })
      pauses.push(Date.now() - begun - service.run_ms)
    }
    assert.equal(client.service.url, url, `it is still the same service. This computer paused ${pauses} ms, and the service ends after 4000`)
    const begun = Date.now()
    await service_ends()
    assert(Date.now() - begun > 3000 && Date.now() - begun < 10_000 && !fs.existsSync(file))
    assert.equal(events('end').length, 1)
  }
}

const names = Object.keys(tests).filter((name) => name.includes(only ?? ''))
if (names.length === 1) {
  try {
    await tests[names[0]]()
  } catch (error) {
    console.error('FAIL', names[0], error, fs.existsSync(log) ? fs.readFileSync(log, 'utf8') : '')
    process.exit(1)
  }
  if (fs.existsSync(log)) await service_ends()
} else {
  const results = await Promise.all(names.map((name) => new Promise((resolve) => {
    const begun = Date.now()
    execFile(process.execPath, [import.meta.filename, program, name], (error, _, errors) => {
      console.log(error ? errors : `ok ${name} (${Date.now() - begun} ms)`)
      resolve(!error)
    })
  })))
  process.exitCode = names.length && results.every(Boolean) ? 0 : 1
}
// Windows keeps the folder until the last program in it is gone.
await until('the folder is free', () => {
  try {
    fs.rmSync(folder, { recursive: true, force: true })
    return true
  } catch {
    return false
  }
})
