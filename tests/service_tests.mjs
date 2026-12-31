// The real front with a fake worker, tested from outside.
// node tests/service_tests.mjs <modelkettle-fake.exe> <modelkettle-fake-next.exe> <fake-llama.exe> [part of a test name]
// Each test runs in its own process with its own home folder. A failed test must not print a key.
import assert from 'node:assert/strict'
import { execFile, execFileSync, spawn, spawnSync } from 'node:child_process'
import { createHash, createHmac, generateKeyPairSync } from 'node:crypto'
import { once } from 'node:events'
import fs from 'node:fs'
import http from 'node:http'
import net from 'node:net'
import os from 'node:os'
import path from 'node:path'
import { setTimeout as sleep } from 'node:timers/promises'
import { promisify } from 'node:util'
import { Client, install, shareModel } from '../examples/client.mjs'
import { public_key, update_file } from '../scripts/update.mjs'

const [, , fake, fake_next, fake_llama, only] = process.argv, folder = fs.mkdtempSync(path.join(os.tmpdir(), 'modelkettle test-'))
const home = path.join(folder, 'home'), file = path.join(home, 'service.txt'), log = path.join(home, 'log.txt'), versions = path.join(home, 'versions')
process.env.MODELKETTLE_HOME = home
// Each app has the program in a folder of its own. `next` has a newer version.
const app = (name, from = fake) => {
  const program = path.join(folder, name, 'modelkettle.exe')
  fs.mkdirSync(path.dirname(program))
  fs.copyFileSync(from, program)
  return program
}
const program = app('app'), next = app('next', fake_next)
const connect = async (from = program, options) => (await promisify(execFile)(from, ['connect'], { timeout: 60_000, ...options })).stdout
// The fake worker does not read the model file, but the service checks it.
const sha256 = (text) => createHash('sha256').update(text).digest('hex'), commit = 'c'.repeat(40)
const add_model = (file, text) => {
  const place = path.join(home, 'hub/models--some--model/snapshots', commit, file), name = `some/model@${commit}/${file}#sha256:${sha256(text)}`
  fs.writeFileSync(path.join(folder, file), text)
  shareModel(path.join(folder, file), name)
  return { place, name }
}
const model = add_model('model.gguf', 'one')
const events = (event) => fs.readFileSync(log, 'utf8').split('\n').filter(Boolean).map((line) => JSON.parse(line)).filter((line) => line.event === event)
const until = async (what, done, time = 15_000) => {
  for (const end = Date.now() + time; !done(); await sleep(50)) assert(Date.now() < end, what)
}
const service_ends = async (pid = events('start')[0].pid) => {
  await until('the service ends', () => { try { return !process.kill(pid, 0) } catch { return true } })
  return pid
}
// Ends the service as a crash does.
const crash = async () => {
  const { pid } = running()
  process.kill(pid)
  return service_ends(pid)
}

// Another program that holds the model until it is killed. `devices` is what the service told it.
const holder = async (from = program) => {
  const child = spawn(process.execPath, ['--input-type=module', '-e', `import { Client } from '${new URL('../examples/client.mjs', import.meta.url)}'
    await new Client(process.argv[1]).hold(process.argv[2], { onDevice: (device) => console.log(device) })`, from, model.name], { stdio: ['ignore', 'pipe', 'inherit'] })
  const devices = []
  child.stdout.on('data', (data) => devices.push(...String(data).trim().split('\n')))
  await until('the held model is on the card', () => devices.at(-1) === 'vulkan')
  return { devices, end: () => { child.kill(); return new Promise((resolve) => child.on('exit', resolve)) } }
}
// A program that starts with the word `serve` and never answers: Node, with this file in the folder where it works. Not
// waitfor.exe: on one computer only one of them can wait for the same word, and the tests run next to each other.
const hanging = () => {
  fs.writeFileSync(path.join(home, 'serve'), 'setInterval(() => {}, 1000)')
  return process.execPath
}
// The program at the path that the contract promises.
const promised = path.join(home, 'modelkettle.exe')
const old_program = path.join(versions, 'old-program')
const same = (version) => fs.statSync(promised, { bigint: true }).ino ===
  fs.statSync(path.join(versions, version, 'modelkettle.exe'), { bigint: true }).ino
// Keep the program readable, but deny replacement until the pipe closes.
const while_blocked = async (check) => {
  const reader = spawn('powershell.exe', ['-NoProfile', '-Command', `
    $ErrorActionPreference = 'Stop'
    $file = [IO.File]::Open((Join-Path $env:MODELKETTLE_HOME 'modelkettle.exe'), 'Open', 'Read', 'Read')
    'held'
    [Console]::ReadLine()`])
  const closed = once(reader, 'exit')
  try {
    const [message] = await Promise.race([once(reader.stdout, 'data'), closed])
    assert.equal(String(message).trim(), 'held')
    await check()
  } finally {
    reader.stdin.end()
    await closed
  }
}
const update = async () => (await promisify(execFile)(promised, ['update'], { timeout: 30_000 })).stdout.trim()
// All files below a folder, with their size and the time of their last change.
const files_in = (from) => Object.fromEntries(fs.readdirSync(from, { recursive: true }).sort().map((name) => {
  const { size, mtimeMs } = fs.statSync(path.join(from, name))
  return [name, [size, mtimeMs]]
}))
// The Windows list of installed apps of this user.
const list = 'HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall'
const registry = (...args) => spawnSync('reg.exe', args, { encoding: 'utf8' }).stdout
const running = () => JSON.parse(fs.readFileSync(file, 'utf8'))
const entry = 'modelkettle-test-' + process.pid
// The line of the Windows list that removes modelkettle, and what the settings of Windows do with it.
const line_of_list = () => /UninstallString\s+REG_SZ\s+(.+?)\r?\n/.exec(registry('query', list + '\\' + entry))[1]
const remove = (line = line_of_list(), env = process.env) => new Promise((resolve) => execFile('cmd.exe', [line.slice('cmd.exe '.length)], { windowsVerbatimArguments: true, env }, (_, out, errors) => resolve(out + errors)))
// One job without the client, which would send it again. Gives its status.
const raw_job = async (language, priority = 'interactive', name = model.name) => {
  const { url, key } = running(), form = new FormData()
  for (const [field, value] of Object.entries({ model: name, language, priority })) form.set(field, value)
  form.set('file', new Blob([wav]), 'sound.wav')
  return (await fetch(url + '/v1/audio/transcriptions', { method: 'POST', body: form, headers: { authorization: 'Bearer ' + key } })).status
}
// The version of the service. In the middle of a change the file is empty for a moment.
const version_now = () => {
  try {
    return running().version
  } catch {}
}
// The text engine of a version, see fake_llama.cpp.
const put_text = (to = path.join(versions, '0.1.0')) => {
  for (const name of ['llama-server.exe', 'llama-fit-params.exe']) fs.copyFileSync(fake_llama, path.join(to, name))
}
// Puts a newer version next to the one that runs, as a requested update does.
const add_version = (version, behaves = '', from = fake) => {
  const copy = path.join(versions, 'new-' + version)
  fs.mkdirSync(copy, { recursive: true })
  fs.copyFileSync(from, path.join(copy, 'modelkettle.exe'))
  fs.writeFileSync(path.join(copy, 'behaves'), behaves)
  if (behaves !== 'no text') put_text(copy)
  fs.renameSync(copy, path.join(versions, version))
}
const has = (version, mark) => fs.existsSync(path.join(versions, version, mark))
// As a virus scanner: it has the file `name` of each new folder in `versions` open for a second.
const scan = (name) => {
  const seen = new Set(), look = () => {
    for (const folder of fs.existsSync(versions) ? fs.readdirSync(versions) : []) {
      if (!folder.startsWith('new-') || seen.has(folder)) continue
      try {
        const open = fs.openSync(path.join(versions, folder, name))
        seen.add(folder)
        setTimeout(() => fs.closeSync(open), 1000)
      } catch {}
    }
  }
  const timer = setInterval(look, 2)
  return () => { clearInterval(timer); return seen.size }
}

// A web server with releases, and a key that exists only in this test. The program knows both from a file in its home folder.
const { privateKey } = generateKeyPairSync('ec', { namedCurve: 'P-256' })
const release_server = async (key = public_key(privateKey)) => {
  // What it answers for each path: a text, a Buffer, or a function that writes the answer. `asked` has all paths that came.
  const files = {}, asked = []
  const server = http.createServer(({ url }, response) => {
    asked.push(url)
    if (typeof files[url] === 'function') return files[url](response)
    response.writeHead(files[url] ? 200 : 404).end(files[url])
  })
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve))
  fs.mkdirSync(home, { recursive: true })
  fs.writeFileSync(path.join(home, 'release.txt'), `\nhttp://127.0.0.1:${server.address().port}\n${key}\n`)
  return { files, asked, end: () => { server.close(), server.closeAllConnections() } }
}
const info_url = '/latest/download/update.txt', zip_url = (version) => `/download/v${version}/modelkettle-${version}.zip`
// The ZIP of a release, as scripts/release.mjs makes it.
const zip_of = (version, licenses = 1, behaves = '') => {
  const from = path.join(folder, 'release ' + version), zip = from + '.zip'
  fs.mkdirSync(from + '/licenses', { recursive: true })
  fs.copyFileSync(version === '0.10.0' ? fake_next : fake, path.join(from, 'modelkettle.exe'))
  if (behaves) fs.writeFileSync(from + '/behaves', behaves)
  for (let i = 0; i < licenses; i++) fs.writeFileSync(from + `/licenses/${i}.txt`, 'x')
  // The ZIP can be much older than the download.
  fs.utimesSync(from, 1, 1)
  execFileSync(path.join(process.env.SystemRoot, 'System32/tar.exe'), ['-a', '-cf', zip, '-C', from, ...fs.readdirSync(from)])
  return fs.readFileSync(zip)
}

const for_ever = (response) => {
  const more = setInterval(() => response.write(Buffer.alloc(100_000, 'x')), 10)
  response.on('close', () => clearInterval(more))
}
// Each case gives the fault, manifest, ZIP and request count. A valid older or current release is a success.
const no_release_is_installed = async (cases) => {
  const server = await release_server(), { files, asked } = server, client = new Client(program)
  await client.transcribe(wav, fields)
  const { pid } = client.service
  for (const [what, info, content, questions, current] of cases) {
    files[info_url] = info
    for (const version of ['0.0.9', '0.1.0', '0.2.0', '0.3.0']) files[zip_url(version)] = content
    asked.length = 0
    const begun = Date.now()
    if (current) assert.match(await update(), /No newer release/, what)
    else await assert.rejects(update(), { code: 2, stderr: /Update failed/ }, what)
    assert(Date.now() - begun < 5000, what + ': it stops at the size of the signed file')
    assert.equal(asked.length, questions, what)
    assert.deepEqual(fs.readdirSync(versions), ['0.1.0'], what)
    assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    assert.equal(client.service.pid, pid, what)
  }
  return { ...server, client }
}

// The fake worker looks only at the language.
const silence = (seconds) => {
  const size = seconds * 32_000, wav = Buffer.alloc(44 + size)
  wav.write('RIFF', 0), wav.writeUInt32LE(36 + size, 4), wav.write('WAVEfmt ', 8), wav.writeUInt32LE(16, 16), wav.writeUInt16LE(1, 20), wav.writeUInt16LE(1, 22)
  wav.writeUInt32LE(16_000, 24), wav.writeUInt32LE(32_000, 28), wav.writeUInt16LE(2, 32), wav.writeUInt16LE(16, 34), wav.write('data', 36), wav.writeUInt32LE(size, 40)
  return wav
}
const wav = silence(0.1)
const fields = { model: model.name, language: 'en' }
const hmac = (key, text) => createHmac('sha256', key).update(text).digest('hex')

// A file of a service that is gone, as after a power cut.
const write_old_address = (port) => {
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

// The fake worker needs these four files. The real one has its own sizes and hashes.
const cuda = path.join(versions, 'cuda-b13146')
function put_cuda() {
  fs.mkdirSync(cuda, { recursive: true })
  for (const [file, text] of Object.entries({ 'ggml-cuda.dll': 'one', 'cublas64_12.dll': 'two', 'cublasLt64_12.dll': 'three', 'cudart64_12.dll': 'four' }))
    fs.writeFileSync(path.join(cuda, file), text)
}

// It can take a moment for the service to see the closed hold.
async function after_cuda(client) {
  for (const end = Date.now() + 5000; ; await sleep(50)) {
    try {
      return (await client.transcribe(wav, { ...fields, device: 'vulkan' })).service.device
    } catch (error) {
      if (error.code !== 'cuda_in_use' || Date.now() >= end) throw error
    }
  }
}

// Text models. The fake server does what the last message says.
const text_model = add_model('text.gguf', 'text').name
const question = (content, fields) => ({ model: text_model, messages: [{ role: 'user', content }], ...fields })
const with_text = async () => {
  await connect()
  put_text()
  return new Client(promised)
}
const text_of = async (job) => (await job).choices[0].message.content
// Calls the service without the client. Gives the status and the answer.
const call = async (method, route, body) => {
  const { url, key } = running()
  const answer = await fetch(url + route, { method, body: body && JSON.stringify(body), headers: { authorization: 'Bearer ' + key } })
  return { status: answer.status, body: await answer.text() }
}
const chat = (body) => call('POST', '/v1/chat/completions', body)
// Holds a model until end(). `lines` has what the service sent, with the ms from the start.
const hold = (model, kind = 'text', device = 'gpu') => {
  const { url, key } = running(), begun = Date.now(), lines = []
  const request = http.get(`${url}/v1/hold?kind=${kind}&device=${device}&model=${encodeURIComponent(model)}`, { headers: { authorization: 'Bearer ' + key } }, (answer) => {
    answer.on('data', (data) => lines.push(...String(data).trim().split('\n').map((line) => ({ ...JSON.parse(line), ms: Date.now() - begun }))))
    answer.on('end', () => lines.push('end')).on('error', () => {})
  }).on('error', () => {})
  return { lines, end: () => request.destroy(), loaded: () => until('the model is loaded', () => lines.at(-1)?.device) }
}
const unload = (id) => call('DELETE', '/v1/hold?id=' + id)
// The process numbers of the text engines of this test only.
const engines = () => JSON.parse(execFileSync('powershell.exe', ['-NoProfile', '-Command',
  `ConvertTo-Json @(Get-CimInstance Win32_Process -Filter "name='llama-server.exe'" | Where-Object { $_.CommandLine -like '*${path.basename(folder)}*' } | ForEach-Object { $_.ProcessId })`], { encoding: 'utf8' }) || '[]')

const tests = {
  async 'update test: a speech model without a hold tests the newer version before it leaves'() {
    // It leaves after 2 seconds, and the quiet minute has 3.
    const client = new Client(program)
    await client.transcribe(wav, fields)
    const { pid } = client.service
    add_version('0.2.0', 'no job')
    await until('the bad version fails its test', () => has('0.2.0', 'failed'))
    assert.equal(running().pid, pid, 'the older version goes on')
    await client.transcribe(wav, fields)
    add_version('0.3.0')
    await until('the good version has the address', () => version_now() === '0.3.0')
    assert.equal(events('start').at(-1).version, '0.3.0')
    assert(has('0.3.0', 'works'), 'it did a speech job before it got the address')
    await service_ends(pid)
  },
  async 'update test: a model whose time is over does not start the change while another app works'() {
    const client = await with_text(), app = hold(model.name, 'speech')
    await app.loaded()
    // Nobody holds it, so its time is over after 2 seconds.
    await client.chat(question('once'))
    add_version('0.2.0')
    // The pauses are shorter than that.
    for (const begun = Date.now(); Date.now() < begun + 5000; await sleep(500)) await client.transcribe(wav, { ...fields, priority: 'live' })
    assert.equal(events('change').length, 0, 'the other app still works')
    await until('the change comes after the last job', () => version_now() === '0.2.0')
    app.end()
  },
  async 'update test: after a day and a restart a newer version still needs a loaded model'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    add_version('0.2.0', 'no job')
    await crash()
    await sleep(9100)
    assert.equal(JSON.parse(await connect()).version, '0.1.0')
    const { pid } = running()
    await sleep(3000)
    assert.equal(events('change').length, 0, 'nothing is loaded, so the newer version waits')
    await client.transcribe(wav, fields)
    await until('the first loaded model tests it', () => has('0.2.0', 'failed'))
    assert.equal(running().pid, pid)
  },
  async 'update test: DELETE frees the last model at once, and the next loaded one tests the newer version'() {
    const client = new Client(program)
    await client.connect()
    const app = hold(model.name, 'speech')
    await app.loaded()
    await client.transcribe(wav, fields)
    // It waits for the quiet minute, because the model is held.
    add_version('0.2.0', 'no job')
    await sleep(1000)
    const begun = Date.now(), { body } = await unload(app.lines[0].hold)
    assert.equal(body, '{"unloaded":true}')
    assert(Date.now() - begun < 1500, 'it does not wait for the newer version')
    await sleep(3500)
    assert.equal(events('change').length, 0, 'nothing is loaded after the quiet minute, so the newer version waits')
    await client.transcribe(wav, fields)
    await until('the next model tests it', () => has('0.2.0', 'failed'))
    assert.equal(running().version, '0.1.0')
  },
  async 'update test: with only a text model loaded, its engine must work in the newer version'() {
    const client = await with_text(), { pid } = running()
    const app = hold(text_model)
    await app.loaded()
    add_version('0.2.0', 'no text')
    await until('a version without its text engine fails', () => has('0.2.0', 'failed'))
    assert.equal(running().pid, pid)
    assert.equal(await text_of(client.chat(question('again'))), 'You said: again', 'the text model is back')
    add_version('0.3.0')
    await until('the good version has the address', () => version_now() === '0.3.0')
    assert(has('0.3.0', 'works'), 'it did a text job')
    assert.equal(await text_of(client.chat(question('new'))), 'You said: new')
    assert.equal(client.service.version, '0.3.0')
  },
  async 'speech mark: after an update with only a text model, speech that fails puts the older version back at a restart'() {
    const client = await with_text(), app = hold(text_model)
    await app.loaded()
    add_version('0.2.0', 'broken')
    await until('0.2.0 has the address', () => version_now() === '0.2.0')
    assert.equal(await text_of(client.chat(question('one'))), 'You said: one')
    assert(has('0.2.0', 'works') && !has('0.2.0', 'speech'), 'a text job says nothing about speech')
    const damaged = add_model('damaged.gguf', 'bad').name.replace(sha256('bad'), sha256('one'))
    assert.equal(await raw_job('en', 'interactive', damaged), 409)
    assert(!has('0.2.0', 'failed'), 'a damaged copy of the tested model cannot put the version back')
    assert.equal(await raw_job('en'), 409)
    await until('the version is put back', () => has('0.2.0', 'failed'))
    assert.equal(await text_of(client.chat(question('two'))), 'You said: two', 'it goes on until the restart')
    app.end()
    await crash()
    // More than a day after the update.
    const old = new Date(Date.now() - 10_000)
    fs.utimesSync(path.join(versions, '0.2.0'), old, old)
    assert.equal(JSON.parse(await connect(promised)).version, '0.1.0')
    await sleep(4000)
    assert.equal(version_now(), '0.1.0', 'the older version keeps the address')
    assert.equal(events('change').length, 0)
    assert.equal(await raw_job('en'), 200)
  },
  async 'speech mark: a user with only text models stays on the newer version'() {
    const client = await with_text(), app = hold(text_model)
    await app.loaded()
    add_version('0.2.0')
    await until('0.2.0 has the address', () => version_now() === '0.2.0')
    assert.equal(await text_of(client.chat(question('one'))), 'You said: one')
    assert.equal((await chat(question('crash'))).status, 500)
    await sleep(1500)
    assert(!has('0.2.0', 'failed') && !has('0.2.0', 'speech'), 'a text model never counts')
    app.end()
    await crash()
    assert.equal(JSON.parse(await connect(promised)).version, '0.2.0')
    assert.equal(await text_of(client.chat(question('two'))), 'You said: two')
  },
  async 'speech mark: the only version stays when its speech is broken'() {
    const client = await with_text()
    fs.writeFileSync(path.join(versions, '0.1.0/behaves'), 'broken')
    assert.equal(await raw_job('en'), 409)
    assert.equal(await text_of(client.chat(question('one'))), 'You said: one')
    await sleep(1500)
    // With this mark a requested update would find no version to go back to, and refuse.
    assert(!has('0.1.0', 'failed'), 'there is no older version')
    await crash()
    assert.equal(JSON.parse(await connect(promised)).version, '0.1.0')
    assert.equal(await text_of(client.chat(question('two'))), 'You said: two')
  },
  async 'speech mark: a mark that Windows cannot read ends nothing'() {
    await with_text()
    const app = hold(text_model)
    await app.loaded()
    add_version('0.2.0')
    await until('0.2.0 has the address', () => version_now() === '0.2.0')
    const { pid } = running()
    // A link to itself. Windows gives an error for it, not "no file".
    const while_locked = async (name, check) => {
      const mark = path.join(versions, '0.2.0', name)
      fs.rmSync(mark, { force: true })
      fs.symlinkSync(mark, mark, 'junction')
      try { await check() } finally { fs.unlinkSync(mark) }
    }
    await while_locked('works', async () => {
      const { status, body } = await chat(question('one', { stream: true }))
      assert.equal(status, 200)
      assert.match(body, /\[DONE\]/)
      assert.equal(await raw_job('en'), 200, 'a good answer stays good')
    })
    await while_locked('failed', async () => {
      assert.equal(await raw_job('crash'), 500)
      await sleep(2500)
      // Not with the client: `connect` cannot read the mark either.
      assert.equal(running().pid, pid, 'the service goes on')
      assert.equal((await chat(question('two'))).status, 200)
    })
    assert(events('error').some(({ reason }) => reason.includes('works')) && events('error').some(({ reason }) => reason.includes('failed')), 'the log has the reason')
    app.end()
  },
  async 'speech mark: one bad sound does not put back a version whose speech works'() {
    const wrong = add_model('broken.gguf', 'broken').name
    await with_text()
    const app = hold(text_model)
    await app.loaded()
    add_version('0.2.0', 'full')
    await until('0.2.0 has the address', () => version_now() === '0.2.0')
    assert.equal(await raw_job('en'), 409)
    await sleep(1500)
    assert(!has('0.2.0', 'failed'), 'a full card says nothing about the version')
    fs.writeFileSync(path.join(home, 'room'), '')
    assert.equal(await raw_job('en', 'interactive', wrong), 409)
    await sleep(1500)
    assert(!has('0.2.0', 'failed'), 'the wrong file of an app says nothing about the version')
    await crash()
    assert.equal(JSON.parse(await connect(promised)).version, '0.2.0', 'also after a restart')
    // It is the very first sound. The next good one takes the mark away.
    assert.equal(await raw_job('crash'), 500)
    await until('the version is put back', () => has('0.2.0', 'failed'))
    assert.equal(await raw_job('en'), 200)
    assert(has('0.2.0', 'speech') && !has('0.2.0', 'failed'), 'speech works')
    assert.equal(await raw_job('crash'), 500)
    await sleep(1500)
    assert(!has('0.2.0', 'failed'), 'speech has worked before')
    app.end()
    await crash()
    assert.equal(JSON.parse(await connect(promised)).version, '0.2.0')
    // The test job of an update counts too.
    const speech = await holder(promised)
    add_version('0.3.0')
    await until('0.3.0 has the address', () => version_now() === '0.3.0')
    assert(has('0.3.0', 'speech'))
    await speech.end()
  },
  async 'update test: the older version ends its text model for the test, never in a job, and no text job is lost'() {
    const client = await with_text(), { pid } = running(), app = hold(text_model)
    await app.loaded()
    const first = chat(question('slow'))
    await sleep(500)
    add_version('0.2.0', 'late')
    fs.utimesSync(path.join(versions, '0.2.0'), 1, 1)
    await until('the change begins', () => events('change').length)
    // More than a day, so it begins in the middle of a job.
    // Not with the client: that sends a lost job again.
    const { status, body } = await first
    assert.equal(status, 200, 'the update does not end the job')
    assert.match(JSON.parse(body).choices[0].message.content, /^(word ){30}/)
    await new Client(promised).transcribe(wav, { ...fields, device: 'cpu' })
    const second = client.chat(question('waits'))
    assert.equal(await text_of(second), 'You said: waits')
    assert.equal(version_now(), '0.2.0')
    await service_ends(pid)
    assert(!app.lines.some((line) => line.error), 'a replacement ends the hold without a model failure')
    // One start in each version. The older one did not load it again.
    assert.equal(events('ready').filter(({ device }) => device.loadMs !== undefined).length, 2)
  },
  async 'update test: a text model without room cannot push out tested speech'() {
    await with_text()
    const speech = hold(model.name, 'speech'), text = hold(text_model)
    await Promise.all([speech.loaded(), text.loaded()])
    fs.writeFileSync(path.join(home, 'free'), '1000')
    add_version('0.2.0')
    await until('the newer version has the address', () => version_now() === '0.2.0')
    const again = hold(model.name, 'speech')
    await again.loaded()
    assert.equal(again.lines[0].device, 'vulkan', 'the first line has the tested speech model')
    for (const app of [speech, text, again]) app.end()
  },
  async 'update test: the models get their time in the newer version only when it has the address'() {
    const second = add_model('second.gguf', 'second').name
    const client = new Client(program)
    await client.transcribe(wav, fields)
    await client.transcribe(wav, { ...fields, model: second })
    const apps = [hold(model.name, 'speech'), hold(second, 'speech')]
    await apps[1].loaded()
    // Each model takes 3 s there. So the first one is loaded for longer than its 2 s when the second one is ready.
    add_version('0.2.0', 'late')
    await until('the newer version has the address', () => version_now() === '0.2.0')
    const count = events('ready').length
    assert.equal(count, 4)
    await sleep(1200)
    const again = [hold(model.name, 'speech'), hold(second, 'speech')]
    await sleep(500)
    assert.deepEqual(again.map(({ lines }) => lines[0].device), ['vulkan', 'vulkan'], 'both models are still loaded')
    assert.equal(events('ready').length, count)
    for (const app of again) app.end()
  },
  async 'the first line of a hold comes at once and tells the truth'() {
    await with_text()
    const first = hold(text_model)
    await until('the first line', () => first.lines.length)
    assert.equal(first.lines[0].device, null, 'the model still loads')
    assert.match(first.lines[0].hold, /^[0-9a-f]{32}$/)
    await first.loaded()
    assert.equal(first.lines.at(-1).hold, undefined, 'only the first line has the ID')
    const second = hold(text_model)
    await until('the first line of a loaded model', () => second.lines.length)
    assert.equal(second.lines[0].device, 'vulkan', 'no line with null before it')
    assert.notEqual(second.lines[0].hold, first.lines[0].hold)
    // This model has to wait for the end of a slow load, and the app sees at once that it lives.
    fs.writeFileSync(path.join(versions, '0.1.0/behaves'), 'late')
    const slow = hold(model.name, 'speech')
    await until('the slow load begins', () => slow.lines.length)
    await sleep(300)
    const other = hold(add_model('waits.gguf', 'waits').name)
    await until('the first line of a model that waits', () => other.lines.length)
    assert(other.lines[0].ms < 1000 && other.lines[0].device === null, JSON.stringify(other.lines))
    await other.loaded()
    assert(other.lines.at(-1).ms > 2000, 'it waited for the other load')
  },
  async 'text jobs that wait never refuse speech'() {
    await with_text()
    const app = hold(text_model)
    await app.loaded()
    const end = new AbortController(), { url, key } = running()
    const jobs = Array.from({ length: 48 }, () => fetch(url + '/v1/chat/completions', { method: 'POST', body: JSON.stringify(question('hang')), signal: end.signal, headers: { authorization: 'Bearer ' + key } }).catch(() => {}))
    let status
    for (const last = Date.now() + 10_000; status !== 429; await sleep(50)) {
      assert(Date.now() < last, 'the 49th text job is refused')
      const one = new AbortController(), answer = fetch(url + '/v1/chat/completions', { method: 'POST', body: JSON.stringify(question('hang')), signal: one.signal, headers: { authorization: 'Bearer ' + key } }).then((answer) => answer.status, () => {})
      status = await Promise.race([answer, sleep(300)])
      one.abort()
    }
    assert.equal(await raw_job('en', 'live'), 200, 'speech still has its places')
    end.abort()
    await Promise.all(jobs)
  },
  async 'two apps share one text model, and the last DELETE frees it'() {
    const client = await with_text(), one = hold(text_model), two = hold(text_model)
    await one.loaded(), await two.loaded()
    assert.equal(events('ready').length, 1)
    // It keeps the service.
    const speech = hold(model.name, 'speech')
    await speech.loaded()
    assert.equal((await unload(one.lines[0].hold)).body, '{"unloaded":false}', 'the other app still holds it')
    await until('its own hold ends', () => one.lines.at(-1) === 'end')
    await sleep(3000)
    assert.equal(await text_of(client.chat(question('still here'))), 'You said: still here')
    assert.equal(events('ready').length, 2, 'the model stayed for the other app')
    const [pid] = engines()
    assert(pid)
    assert.equal((await unload(two.lines[0].hold)).body, '{"unloaded":true}')
    assert.deepEqual(engines(), [], 'the engine has ended before the answer')
    assert.equal((await unload(two.lines[0].hold)).status, 404, 'an ID works once')
    assert.equal((await unload('x')).status, 404)
    assert.equal(fs.readdirSync(versions).filter((name) => name.endsWith('.sock')).length, 0, 'its file is gone')
    speech.end()
  },
  async 'a job keeps the model that its app unloads'() {
    const client = await with_text(), app = hold(text_model)
    await app.loaded()
    const job = client.chat(question('slow'))
    await sleep(1500)
    assert.equal((await unload(app.lines[0].hold)).body, '{"unloaded":false}')
    assert.match(await text_of(job), /word/)
  },
  async 'a model stays for a moment after its last hold closes'() {
    await with_text()
    const app = hold(text_model)
    await app.loaded()
    await sleep(3000)
    app.end()
    await sleep(1000)
    const again = hold(text_model)
    await again.loaded()
    assert.equal(events('ready').length, 1, 'an app that comes back finds it loaded')
    again.end()
    await until('it leaves', () => engines().length === 0)
  },
  async 'the client holds and unloads a text model'() {
    const client = await with_text(), devices = []
    let id
    const held = client.hold(text_model, { kind: 'text', onDevice: (device) => devices.push(device), onHold: (hold) => { id = hold } })
    await until('it is loaded', () => devices.at(-1) === 'vulkan')
    assert.equal(await client.unload(id), true)
    await held
    client.service = { ...client.service, contract: '0.4' }
    const old = { ...client.service }
    assert.equal(await text_of(client.chat(question('hi'))), 'You said: hi', 'it looks for a newer service')
    assert.notEqual(client.service.contract, old.contract)
  },
  async 'a text job gives the answer of the contract, whole and in pieces'() {
    const client = await with_text()
    const { id, created, service, ...answer } = await client.chat(question('Grüße\n"x"', { temperature: 0, max_tokens: 9, reasoning_effort: 'none' }))
    assert.deepEqual(answer, { object: 'chat.completion', model: text_model, choices: [{ index: 0, message: { role: 'assistant', content: 'You said: Grüße\n"x"' }, finish_reason: 'stop' }],
      usage: { prompt_tokens: 7, completion_tokens: 2, total_tokens: 9 } })
    assert(/^job-/.test(id) && Math.abs(created - Date.now() / 1000) < 60 && service.device === 'vulkan' && service.run_ms >= 0)
    assert.equal((await client.chat(question('cut'))).choices[0].finish_reason, 'length')
    assert.equal((await client.chat(question('think'))).choices[0].message.reasoning_content, 'hm')
    const { status, body } = await chat(question('think', { stream: true })), events = body.split('\n\n').filter(Boolean)
    assert.equal(status, 200)
    assert.equal(events.pop(), 'data: [DONE]')
    const chunks = events.map((event) => JSON.parse(event.slice(6)))
    assert.deepEqual(chunks[0].choices[0], { index: 0, delta: { role: 'assistant', reasoning_content: 'hm' }, finish_reason: null })
    assert.equal(chunks.map(({ choices }) => choices[0].delta.content ?? '').join(''), 'You said: think')
    assert.equal(chunks.at(-1).choices[0].finish_reason, 'stop')
    assert.deepEqual(chunks.at(-1).usage, answer.usage)
    assert.equal(chunks.at(-1).service.device, 'vulkan')
    const pieces = []
    await client.chat(question('slow'), { onText: (text) => pieces.push([text, Date.now()]) })
    assert(pieces.at(-1)[1] - pieces[0][1] > 2000, 'the pieces come while the model writes')
  },
  async 'llama-server gets exactly the fields of the job'() {
    const client = await with_text()
    const form = { type: 'json_schema', json_schema: { name: 'a', strict: true, schema: { type: 'object' } } }
    const fields = { temperature: 0.5, top_p: 0.9, top_k: 40, min_p: 0.1, seed: 7, stop: ['a', 'b'], max_tokens: 5, response_format: form }
    const got = JSON.parse(await text_of(client.chat(question('body', { ...fields, priority: 'live', device: 'gpu', reasoning_effort: 'none' }))))
    assert.deepEqual(got, { messages: [{ role: 'user', content: 'body' }], ...fields, chat_template_kwargs: { enable_thinking: false }, reasoning_budget_tokens: 0,
      stream: true, return_progress: true, stream_options: { include_usage: true } })
  },
  async 'a stream in the example needs a callback'() {
    const client = await with_text()
    await assert.rejects(client.chat(question('hi', { stream: true })), /requires onText/)
  },
  async 'a wrong field of a text job is never ignored in silence'() {
    await with_text()
    for (const [param, fields] of Object.entries({ tools: { tools: [] }, n: { n: 2 }, 'cache_prompt': { cache_prompt: false }, temperature: { temperature: 3 }, top_p: { top_p: '1' }, top_k: { top_k: 1.5 }, max_tokens: { max_tokens: 0 },
      seed: { seed: -1 }, stop: { stop: ['a', 'b', 'c', 'd', 'e'] }, stream: { stream: 'true' }, reasoning_effort: { reasoning_effort: 'low' }, priority: { priority: 'high' }, device: { device: 'tpu' }, model: { model: 'text.gguf' },
      response_format: { response_format: { type: 'json_schema', json_schema: { schema: {}, other: 1 } } }, messages: { messages: [{ role: 'user', content: [{ type: 'text', text: 'a' }] }] } })) {
      const { status, body } = await chat(question('hi', fields))
      assert.equal(status, 400, param)
      assert.equal(JSON.parse(body).error.param, param, body)
    }
    for (const messages of [[], [{ content: 'a' }], [{ role: 'tool', content: 'a' }], [{ role: 'user' }], [{ role: 'user', content: 'a', name: 'b' }]]) assert.equal((await chat({ model: text_model, messages })).status, 400)
    assert.equal((await chat({ model: text_model })).status, 400)
    assert.equal((await chat(question('x'.repeat(1 << 20)))).status, 400)
    assert.equal((await call('POST', '/v1/chat/completions', 'no object')).status, 400)
    assert.equal((await call('GET', '/v1/hold?kind=picture&model=' + encodeURIComponent(text_model))).status, 400)
    const long = JSON.parse((await chat(question('long'))).body).error
    assert.deepEqual([long.param, long.code], ['messages', 'context_full'])
  },
  async 'a more important text job stops another one, which runs again'() {
    const client = await with_text(), order = []
    const low = client.chat(question('slow', { priority: 'background' })).then((answer) => { order.push('low'); return answer })
    await until('the model is loaded', () => events('ready').length)
    await sleep(500)
    const begun = Date.now()
    assert.equal(await text_of(client.chat(question('live', { priority: 'live' }))), 'You said: live')
    order.push('live')
    assert(Date.now() - begun < 1000, 'it did not wait for the end of the other one')
    assert.match(await text_of(low), /^(word ){30}/, 'the other one has its whole text')
    assert.deepEqual(order, ['live', 'low'])
  },
  async 'a stopped job that has sent text ends with an error'() {
    const client = await with_text()
    const low = chat(question('slow', { priority: 'background', stream: true }))
    await until('the model is loaded', () => events('ready').length)
    await sleep(500)
    await client.chat(question('live', { priority: 'live' }))
    const { status, body } = await low, last = body.trim().split('\n\n').at(-1)
    assert.equal(status, 200)
    assert.equal(JSON.parse(last.slice(6)).error.code, 'stopped')
    assert(!body.includes('[DONE]'))
  },
  async 'the same priority waits, so a prompt that is read early is used'() {
    const client = await with_text()
    await client.chat(question('hi'))
    const first = client.chat(question('read', { priority: 'live', max_tokens: 1 }))
    await sleep(300)
    const begun = Date.now()
    await client.chat(question('hi', { priority: 'live' }))
    assert(Date.now() - begun > 2000, 'the reading was not stopped')
    await first
  },
  async 'an app that goes away stops even a fast stream'() {
    const client = await with_text(), end = new AbortController()
    await assert.rejects(client.chat(question('fast'), { signal: end.signal, onText: () => end.abort() }))
    const begun = Date.now()
    await client.chat(question('hi'))
    assert(Date.now() - begun < 2000, 'the next job did not wait for the rest of the stream')
  },
  async 'an app that goes away stops its text job'() {
    const client = await with_text()
    await client.chat(question('hi'))
    for (const stream of [false, true]) {
      const end = new AbortController(), { url, key } = running()
      fetch(url + '/v1/chat/completions', { method: 'POST', body: JSON.stringify(question('hang', { stream })), signal: end.signal, headers: { authorization: 'Bearer ' + key } }).catch(() => {})
      await sleep(500)
      end.abort()
      await sleep(600)
      assert.equal(await text_of(client.chat(question('running'))), '0', 'the engine does nothing for it')
    }
    assert.equal(events('failed').length, 0, 'the next job did not wait for its limit')
  },
  async 'a text engine that ends or stands still gives one clear error, and the next job works'() {
    await with_text()
    const app = hold(text_model)
    for (const [what, reason] of [['crash', /ended/], ['hang', /in time/], ['half', /no answer/]]) {
      const { status, body } = await chat(question(what))
      assert.equal(status, 500, what)
      assert.match(JSON.parse(body).error.message, reason)
      assert.equal((await chat(question('next'))).status, 200, what)
    }
    assert.equal(engines().length, 1, 'no engine is left over')
    assert.equal(events('failed').length, 2, 'the job that ended the engine ran only once')
    const lost = await chat(question('half', { stream: true }))
    assert.match(lost.body, /half[^]*"error"/)
    const [pid] = engines()
    process.kill(pid)
    await until('the service sees it', () => events('failed').some(({ while: when }) => when === 'idle'))
    assert.equal((await chat(question('next'))).status, 200)
    app.end()
  },
  async 'a text model loads when it fits on the card'() {
    await with_text()
    const free = (text) => fs.writeFileSync(path.join(home, 'free'), text)
    // It needs 1,356 MiB.
    free('1355')
    const { status, body } = await chat(question('hi'))
    assert.equal(status, 409)
    assert.deepEqual([JSON.parse(body).error.param, JSON.parse(body).error.code], ['device', 'card_full'], body)
    assert.deepEqual(engines(), [])
    free('1356')
    assert.equal((await chat(question('hi'))).status, 200)
  },
  async 'speech waits while a text model loads on the card'() {
    // Two loads at once would both count the same free memory.
    const client = await with_text(), late = add_model('late.gguf', 'late').name
    for (const [device, first] of [['gpu', 'text'], ['cpu', 'speech']]) {
      const done = []
      const text = chat(question('hi', { model: late, device })).then(({ status }) => done.push(status === 200 ? 'text' : status))
      await sleep(500)
      await client.transcribe(wav, { ...fields, model: add_model(device + '.gguf', device).name })
      done.push('speech')
      await text
      assert.equal(done[0], first, device)
    }
  },
  async 'a load without room ends the models that nobody holds'() {
    const client = await with_text(), full = add_model('full.gguf', 'full').name
    await client.chat(question('hi'))
    await assert.rejects(client.transcribe(wav, { ...fields, model: full }), { code: 'card_full' })
    assert.deepEqual(engines(), [], 'the text model has left for it')
    assert.equal(events('failed').length, 1, 'it tried again before it gave up')
    await connect()
    const app = hold(text_model)
    await app.loaded()
    // The idle service may have ended before connect, which starts a new log.
    const held = engines()
    assert.equal(held.length, 1)
    await assert.rejects(client.transcribe(wav, { ...fields, model: full }), { code: 'card_full' })
    await client.chat(question('hi'))
    assert.deepEqual(engines(), held, 'a held model never leaves')
    fs.writeFileSync(path.join(home, 'room'), '')
    assert.equal((await client.transcribe(wav, { ...fields, model: full })).text, 'verbatim', 'it works again when there is room')
    app.end()
  },
  async 'a text model that does not load tells why'() {
    await with_text()
    for (const [file, code, reason] of [['bad.gguf', 'card_failed', /missing tensor/], ['wrong.gguf', 'card_failed', /cannot work/]]) {
      const { error } = JSON.parse((await chat(question('hi', { model: add_model(file, file).name }))).body)
      assert.equal(error.code, code, file)
      assert.match(error.message, reason)
      assert(!error.message.includes(folder), 'the reason has no path')
    }
    fs.writeFileSync(path.join(home, 'no card'), '')
    assert.equal(JSON.parse((await chat(question('hi'))).body).error.code, 'no_card')
    assert.equal(await text_of(new Client(promised).chat(question('hi', { device: 'cpu' }))), 'You said: hi')
    assert.equal(JSON.parse((await chat(question('hi', { device: 'cuda' }))).body).error.code, 'cuda_files')
  },
  async 'no setting of the user, no key and no text can leak'() {
    process.env.LLAMA_ARG_SLOT_SAVE_PATH = folder, process.env.HF_TOKEN = 'secret'
    const client = await with_text(), secret = 'only for the model ' + Math.random()
    const settings = (await text_of(client.chat(question('settings', { device: 'cpu' })))).split('\n')
    const names = settings.filter((line) => /^\w+=/.test(line)).map((line) => line.split('=')[0].toUpperCase())
    const known = ['SYSTEMROOT', 'TEMP', 'GGML_VK_DISABLE_COOPMAT2', 'GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM', 'CUDA_CACHE_PATH', 'LLAMA_API_KEY']
    assert.deepEqual(names.filter((name) => !known.includes(name)), [])
    assert(settings.includes('LLAMA_API_KEY=<key>'))
    assert(!settings.slice(settings.indexOf('-m')).some((line) => line.includes('<key>')), 'the key is on no command line')
    await client.chat(question(secret))
    await chat(question(secret, { tools: [] }))
    for (const name of fs.readdirSync(home, { recursive: true })) {
      const place = path.join(home, name)
      if (!name.endsWith('.sock') && fs.statSync(place, { throwIfNoEntry: false })?.isFile()) assert(!fs.readFileSync(place).includes(secret), name + ' has the text')
    }
  },
  async 'a text engine starts again after many jobs'() {
    const client = await with_text(), app = hold(text_model)
    await app.loaded()
    const [pid] = engines()
    for (let i = 0; i < 5; i++) await client.chat(question('hi'))
    await until('it started again', () => events('ready').length === 2)
    await app.loaded()
    assert.notEqual(engines()[0], pid)
    assert.equal(engines().length, 1)
    app.end()
  },
  async 'after a crash of the service no text engine is left'() {
    await with_text()
    const app = hold(text_model)
    await app.loaded()
    assert.equal(engines().length, 1)
    await crash()
    await until('the engine has ended', () => engines().length === 0)
    assert(fs.readdirSync(versions).some((name) => name.endsWith('.sock')), 'its file is still there')
    await connect()
    assert(!fs.readdirSync(versions).some((name) => name.endsWith('.sock')), 'the next start removes it')
  },
  async 'card choice shares one worker and refuses a different card library'() {
    put_cuda()
    const client = new Client(program), other = new Client(program), end = new AbortController(), devices = []
    const device = async (device) => (await client.transcribe(wav, { ...fields, device })).service.device
    assert.equal(await device('cuda'), 'cuda', 'the job uses CUDA when asked')
    other.hold(model.name, { device: 'cuda', signal: end.signal, onDevice: (name) => devices.push(name) }).catch(() => {})
    await until('the hold uses CUDA too', () => devices.at(-1) === 'cuda')
    assert.equal(await device('gpu'), 'cuda', 'a generic request joins the loaded worker')
    const conflict = { status: 409, param: 'device', code: 'cuda_in_use' }
    await assert.rejects(client.hold(model.name, { device: 'vulkan' }), conflict)
    await assert.rejects(device('vulkan'), conflict)
    assert.equal(events('ready').length, 1)
    end.abort()
    assert.equal(await after_cuda(client), 'vulkan', 'an idle model can change to Vulkan')
    assert.equal(await device('gpu'), 'vulkan')
    assert.deepEqual(events('ready').map(e => e.device.device), ['cuda', 'vulkan'])
  },
  async 'card choice never changes a running job'() {
    put_cuda()
    const client = new Client(program), other = new Client(program)
    const first = client.transcribe(wav, { ...fields, language: 'slow' })
    await until('the default worker starts', () => fs.existsSync(log) && events('ready').length)
    await assert.rejects(other.transcribe(wav, { ...fields, device: 'cuda' }), { status: 409, param: 'device', code: 'vulkan_in_use' })
    assert.equal((await first).service.device, 'vulkan')
    assert.equal(events('ready').length, 1)
  },
  async 'card choice does not leave a failed CUDA request as the default'() {
    const client = new Client(program)
    await assert.rejects(client.transcribe(wav, { ...fields, device: 'cuda' }), { code: 'cuda_files' })
    assert.equal((await client.transcribe(wav, fields)).service.device, 'vulkan', 'the default still starts Vulkan')
  },
  async 'card choice survives an update while the model is held'() {
    put_cuda()
    const client = new Client(program), end = new AbortController(), devices = []
    client.hold(model.name, { device: 'cuda', signal: end.signal, onDevice: (name) => devices.push(name) }).catch(() => {})
    await until('the first hold starts CUDA', () => devices.at(-1) === 'cuda')
    add_version('0.10.0', '', fake_next)
    await until('the new version takes over with CUDA', () => version_now() === '0.10.0')
    assert.deepEqual(events('ready').map(e => e.device.device), ['cuda', 'cuda'])
    end.abort()
  },
  async 'card choice defers an update without usable CUDA files'() {
    put_cuda()
    const client = new Client(program), end = new AbortController(), devices = []
    client.hold(model.name, { device: 'cuda', signal: end.signal, onDevice: (name) => devices.push(name) }).catch(() => {})
    await until('the current version uses CUDA', () => devices.at(-1) === 'cuda')
    const { pid } = running()
    // The old worker has its four files open. A new worker must reject this folder.
    fs.writeFileSync(path.join(cuda, 'other.dll'), 'extra')
    add_version('0.10.0', '', fake_next)
    await until('the service decides on the update', () => events('later').length || has('0.10.0', 'failed') || version_now() === '0.10.0')
    assert.equal(events('later').length, 1, 'a version without CUDA must wait')
    assert.equal(running().pid, pid)
    assert.equal((await client.transcribe(wav, { ...fields, device: 'cuda' })).service.device, 'cuda')
    assert.deepEqual(events('ready').map(e => e.device.device), ['cuda', 'cpu'])
    end.abort()
  },
  async 'card choice checks CUDA files before loading and allows an explicit fallback'() {
    const client = new Client(program), end = new AbortController(), lines = []
    const job = () => client.transcribe(wav, { ...fields, device: 'cuda' })
    const bad = { status: 409, param: 'device', code: 'cuda_files' }
    await assert.rejects(job(), bad, 'missing CUDA files must be reported')
    put_cuda()
    fs.writeFileSync(path.join(cuda, 'cublas64_12.dll'), 'xxx')
    await assert.rejects(job(), bad, 'a wrong hash with the right size is refused')
    put_cuda()
    fs.linkSync(path.join(cuda, 'ggml-cuda.dll'), path.join(folder, 'other.dll'))
    await assert.rejects(job(), bad, 'the files must belong to this service alone')
    fs.rmSync(path.join(folder, 'other.dll'))
    fs.writeFileSync(path.join(cuda, 'other.dll'), 'extra')
    client.hold(model.name, { device: 'cuda', signal: end.signal, onDevice: (...line) => lines.push(line) }).catch(() => {})
    await until('the hold reports extra CUDA files', () => lines.at(-1)?.[2] === 'cuda_files')
    assert.equal(events('ready').length, 0, 'there was no automatic fallback')
    const failed = events('failed').length
    await assert.rejects(new Client(program).transcribe(wav, fields), { status: 409, param: 'device', code: 'cuda_in_use' })
    assert.equal(events('failed').length, failed, 'a generic job must not restart a failed CUDA hold')
    end.abort()
    assert.equal(await after_cuda(client), 'vulkan')
  },
  async 'the app chooses the device, and two devices are two copies'() {
    const client = new Client(program), one = new Client(program), devices = [], end = new AbortController()
    client.hold(model.name, { device: 'cpu', signal: end.signal, onDevice: (device) => devices.push(device) }).catch(() => {})
    await until('the held model is on the processor', () => devices.at(-1) === 'cpu')
    assert.equal(events('ready').length, 1, 'a hold loads only the device that it names')
    assert.equal((await client.transcribe(wav, fields)).service.device, 'vulkan', 'the card is the default')
    // The two copies do not wait for each other.
    let done
    const slow = one.transcribe(wav, { ...fields, device: 'gpu', language: 'slow', priority: 'live' }).then(() => { done = true })
    await sleep(300)
    assert.equal((await client.transcribe(wav, { ...fields, device: 'cpu', priority: 'background' })).service.device, 'cpu')
    assert(!done, 'the processor did not wait for the card')
    await slow
    assert.deepEqual(events('ready').map(({ device }) => device.device), ['cpu', 'vulkan'])
    const { url, key } = client.service
    assert.equal((await fetch(url + '/v1/hold?device=npu&model=' + encodeURIComponent(model.name), { headers: { authorization: 'Bearer ' + key } })).status, 400)
    end.abort()
  },
  async 'a model that does not load gives a fixed reason, and nothing else runs'() {
    const client = new Client(program)
    for (const [name, code] of [['none.gguf', 'no_card'], ['full.gguf', 'card_full'], ['broken.gguf', 'card_failed']]) {
      const wanted = { ...fields, model: add_model(name, name).name }, lines = [], end = new AbortController()
      client.hold(wanted.model, { signal: end.signal, onDevice: (...line) => lines.push(line) }).catch(() => {})
      await until('the hold tells the reason', () => lines.at(-1)?.[2] === code)
      assert.deepEqual(lines.at(-1), [null, 'It is broken.', code])
      const failures = events('failed').length
      await sleep(1500)
      assert.equal(events('failed').length, failures, 'nothing tries it again by itself')
      await assert.rejects(client.transcribe(wav, wanted), { status: 409, param: 'device', code, message: 'It is broken.' })
      assert.equal(events('failed').length, failures + 1, 'a job tries it once')
      const again = []
      client.hold(wanted.model, { signal: end.signal, onDevice: (...line) => again.push(line) }).catch(() => {})
      await until('a new hold tries it too', () => again.length === 2)
      assert.deepEqual(again, [[null, undefined, undefined], [null, 'It is broken.', code]], 'it does not get the old reason first')
      assert.equal(events('failed').length, failures + 2)
      assert.equal(events('ready').length, 0, 'the processor does not help')
      if (code === 'card_full') {
        fs.writeFileSync(path.join(home, 'room'), '')
        assert.equal((await client.transcribe(wav, wanted)).service.device, 'vulkan', 'the next job uses the room')
        await until('the hold tells the device', () => lines.at(-1)[0] === 'vulkan')
        assert.equal(lines.at(-1)[1], undefined, 'the old reason is gone')
      }
      assert.equal((await client.transcribe(wav, { ...wanted, device: 'cpu' })).service.device, 'cpu', 'the app can choose the processor')
      await crash()
      end.abort()
    }
  },
  async 'a job whose model ends gets an error, and the client sends it once more'() {
    const client = new Client(program)
    await client.connect()
    assert.equal(await raw_job('crash'), 500)
    assert.equal(events('ready').length, 1, 'the service does not try it again')
    assert.equal(await raw_job('en'), 200)
    assert.equal(events('ready').length, 2, 'the next job loads the model again')
    const { pid } = client.service
    await assert.rejects(client.transcribe(wav, { ...fields, language: 'crash' }), { status: 500, message: 'The worker ended.' })
    assert.equal(events('failed').length, 3, 'the client sends the sound two times')
    assert.equal(running().pid, pid, 'the service goes on')
  },
  async 'ten programs that start at once get the same service'() {
    const lines = await Promise.all(Array.from({ length: 10 }, () => connect()))
    assert.equal(spawnSync(program, ['serve'], { cwd: home, timeout: 10_000 }).status, 3, 'a second service ends at once')
    assert.equal(new Set(lines).size, 1)
    assert.deepEqual(Object.keys(JSON.parse(lines[0])), ['contract', 'version', 'url', 'key', 'proof_key', 'pid'])
    const clients = [new Client(program), new Client(app('other'))]
    for (const client of clients) assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    assert.equal(events('ready').length, 1, 'one worker for two apps')
    assert(await connect() === lines[0])
  },
  async 'the service does not hold on to the program that started it'() {
    // This also waits until the output is closed.
    const line = await connect(program, { cwd: path.dirname(program) })
    assert(fs.existsSync(file), 'the output closes while the service runs')
    fs.rmSync(path.dirname(program), { recursive: true })
    assert(await connect(app('other')) === line)
  },
  async 'an app with low priority starts a service with normal priority'() {
    os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL)
    assert.equal(os.getPriority(JSON.parse(await connect()).pid), os.constants.priority.PRIORITY_NORMAL)
  },
  async 'nobody can change or delete the address'() {
    await connect()
    for (const change of [() => fs.writeFileSync(file, 'x'), () => fs.rmSync(file), () => fs.renameSync(file, file + '.x')]) assert.throws(change, /EBUSY|EPERM|EACCES/)
  },
  async 'only the user can read the address'() {
    // The folder gives rights to all users, and so did an old file.
    execFileSync('icacls.exe', [home, '/grant', '*S-1-5-32-545:(OI)(CI)R'])
    fs.writeFileSync(file, 'old')
    const read = (from) => spawnSync(from, ['connect'], { encoding: 'utf8', timeout: 60_000 }).stdout
    const line = read(program), rights = path.join(folder, 'rights')
    execFileSync('icacls.exe', [file, '/save', rights])
    assert.match(fs.readFileSync(rights, 'utf16le'), /\nD:P\(A;;FA;;;OW\)(?!\()/)
    assert(line && read(program) === line)
    // The same program again, now with low rights.
    const low = app('low')
    execFileSync('icacls.exe', [low, '/setintegritylevel', 'low'])
    assert(!read(low), 'a program with low rights cannot read the keys')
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
  async 'the key and the sound go only to the program that gave the proof'() {
    // The service ends after its proof, and another program gets its port.
    const client = new Client(program), fake = await listen_as_fake((request, response) => {
      response.writeHead(200, { connection: 'close' }).end(JSON.stringify({ proof: hmac('its key', String(request.url.split('=')[1])) }))
    })
    const service = { url: 'http://127.0.0.1:' + fake.port, key: 'a'.repeat(64), proof_key: 'its key' }
    client.service = service
    const { text } = await client.transcribe(wav, fields)
    fake.got_only_proofs(service.key)
    assert.equal(text, 'verbatim')
    const other = new Client(program), devices = [], end = new AbortController()
    other.service = service
    other.hold(model.name, { signal: end.signal, onDevice: (device) => devices.push(device) }).catch(() => {})
    await until('the app holds the model in the real service', () => devices.at(-1) === 'vulkan')
    end.abort()
    fake.got_only_proofs(service.key)
    fake.end()
  },
  async 'the app ends the connection of a job, not the service'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    // Windows remembers a connection for some time on the side that ended it.
    const own = new RegExp(`TCP +${new URL(client.service.url).host} .*TIME_WAIT`, 'g')
    const ended = () => (execFileSync('netstat.exe', ['-n', '-p', 'tcp'], { encoding: 'utf8' }).match(own) ?? []).length
    const before = ended()
    for (let i = 0; i < 5; i++) await client.transcribe(wav, fields)
    assert.equal(ended(), before)
  },
  async 'an app leaves out the lines of a hold that it does not know'() {
    const client = new Client(program), devices = [], end = new AbortController(), fake = await listen_as_fake((request, response) => {
      if (request.url.startsWith('/v1/hold')) response.write('{"device":"vulkan"}\n{"later":1}\n')
      else response.end(JSON.stringify({ proof: hmac('its key', request.url.split('=')[1]) }))
    })
    client.service = { url: 'http://127.0.0.1:' + fake.port, key: 'x', proof_key: 'its key' }
    client.hold(model.name, { signal: end.signal, onDevice: (device) => devices.push(device) }).catch(() => {})
    await until('the app gets the device', () => devices.length)
    await sleep(300)
    assert.deepEqual(devices, ['vulkan'])
    end.abort()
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
      // A new service begins a new log, also between two looks. So first the start, then the rest of the same log.
      await until('the job runs', () => fs.existsSync(log) && events('start')[0]?.pid !== last && events('ready').length)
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
    assert.equal(service.suspect, false)
    assert.equal(service.suspect_reason, undefined)
    const { suspect, suspect_reason } = (await client.transcribe(wav, { ...fields, language: 'repeats' })).service
    assert.deepEqual({ suspect, suspect_reason }, { suspect: true, suspect_reason: 'repeats' })
    for (const more of [{ repair: 'true', priority: 'live' }, { priority: 'background' }])
      assert.equal((await client.transcribe(wav, { ...fields, ...more, language: 'repeats' })).service.suspect, false, 'the text is repaired')
    await assert.rejects(client.transcribe(silence(70), fields), { status: 413 })
    // The web library refuses this one by itself.
    const { url, key } = client.service, other = await fetch(url + '/v1/other', { headers: { authorization: 'Bearer ' + key } })
    assert(other.status === 404 && await other.text(), 'each refused request gets a message')
  },
  async 'a job that takes longer than the time without a job gets its text'() {
    const client = new Client(program), begun = Date.now()
    await client.connect()
    const { pid } = client.service, job = client.transcribe(wav, { ...fields, language: 'slower', priority: 'background' })
    await sleep(begun + 8500 - Date.now())
    assert.equal((await client.transcribe(wav, { ...fields, priority: 'background' })).text, 'verbatim')
    assert.equal((await job).text, 'verbatim')
    assert(client.service.pid === pid && events('ready').length === 1, 'the model stays while a job runs')
  },
  async 'a live job stops the job of another app, and an app can stop its own'() {
    const [one, other] = [new Client(program), new Client(program)], stop = new AbortController()
    let done
    await other.connect()
    const slow = one.transcribe(wav, { ...fields, language: 'slow', priority: 'background' }).then(() => { done = true })
    await until('the job runs', () => fs.existsSync(log) && events('ready').length)
    await other.transcribe(wav, { ...fields, priority: 'live' })
    // Without a stop, the slow job is done before the live one, and its answer comes at the same moment.
    await sleep(300)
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
  async 'a word list goes to the worker with each job'() {
    const client = new Client(program), list = { ...fields, language: 'hotwords', hotwords: 'Zoë, Rossi\nNguyễn' }
    assert.equal((await client.transcribe(wav, list)).text, 'Zoë, Rossi,Nguyễn')
    assert.equal((await client.transcribe(wav, { ...list, hotwords: '' })).text, '')
    // A checked list has one name on each line, and a comma belongs to the name.
    assert.equal((await client.transcribe(wav, { ...list, hotwords: 'Rossi, Inc\nZoë', hotwords_mode: 'checked' })).text, 'checked Rossi, Inc\nZoë')
    // A web form sends two bytes for each new line. They count as one.
    const long = 'x\n'.repeat(128_000)
    const { text } = await client.transcribe(silence(30), { ...list, hotwords: long })
    // Not assert.equal: when it fails, it takes many GB of memory for a text with so many lines.
    assert(text === long.replaceAll('\n', ','), 'the whole list goes to the worker')
  },
  async 'a field or value that the service cannot use is refused'() {
    const client = new Client(program), other = add_model('other.gguf', 'other')
    const wrong = {
      temperature: '0.5', language: 'xx', response_format: 'srt', priority: 'high', transcript_mode: 'short', 'timestamp_granularities[]': 'segment',
      model: 'model.gguf', hotwords: 'x'.repeat(256_001), hotwords_mode: 'strict', repair: 'yes'
    }
    for (const [name, value] of Object.entries(wrong))
      await assert.rejects(client.transcribe(wav, { ...fields, response_format: 'verbose_json', [name]: value }), (error) => error.status === 400 && error.param === name, name)
    await assert.rejects(client.transcribe(wav, { ...fields, 'timestamp_granularities[]': 'word' }), { status: 400 }, 'json has no word times')
    await assert.rejects(client.transcribe(wav, { ...fields, language: 'e'.repeat(36) }), { status: 400, param: 'language' }, 'a long language')
    // A second language, and a second file.
    for (const more of [['language', 'en'], ['more', new Blob(['x'])]]) {
      const form = new FormData(), { url, key } = client.service
      for (const [name, value] of [...Object.entries(fields), ['file', new Blob([wav])], more]) form.append(name, value)
      assert.equal((await fetch(url + '/v1/audio/transcriptions', { method: 'POST', headers: { authorization: 'Bearer ' + key }, body: form })).status, 400, 'nothing is ignored')
    }
    await assert.rejects(client.transcribe(Buffer.from('no sound'), fields), { status: 400, param: 'file' })
    // Neither of these can leave the model folder.
    for (const place of ['../' + path.basename(model.place), model.place, 'x\\..\\model.gguf'])
      await assert.rejects(client.transcribe(wav, { ...fields, model: model.name.replace('model.gguf', () => place) }), { status: 400, param: 'model' })
    assert.equal((await client.transcribe(wav, { ...fields, model: other.name, response_format: 'verbose_json', 'timestamp_granularities[]': 'word' })).text, 'verbatim')
  },
  async 'only the file with the right SHA-256 is used'() {
    const client = new Client(program), refused = { status: 409, param: 'model' }
    shareModel(path.join(folder, 'none.gguf'), model.name)
    assert(fs.existsSync(model.place), 'an app without the file leaves the file of another app there')
    await assert.rejects(client.transcribe(wav, { ...fields, model: model.name.replace('model.gguf', 'none.gguf').replace(/.{8}$/, '00000000') }), refused)
    await assert.rejects(client.transcribe(wav, { ...fields, model: model.name.replace(/.{8}$/, '00000000') }), refused, 'the same file name with another SHA-256')
    fs.writeFileSync(model.place, 'onx')
    for (let i = 0; i < 2; i++) await assert.rejects(client.transcribe(wav, fields), refused, 'one changed byte')
    await crash()
    await assert.rejects(client.transcribe(wav, fields), refused, 'one changed byte, in a new service')
    // Another app has the right file.
    fs.writeFileSync(path.join(folder, 'right.gguf'), 'one')
    shareModel(path.join(folder, 'right.gguf'), model.name)
    assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    shareModel(path.join(folder, 'model.gguf'), model.name)
    assert.equal(fs.readFileSync(model.place, 'utf8'), 'one', 'the file in use stays')
    // Windows gives no second name for this file. An app in C:\Program Files has the same problem.
    const fixed = path.join(process.env.SystemRoot, 'System32/license.rtf')
    shareModel(fixed, model.name.replace('model.gguf', 'fixed.gguf'))
    assert(fs.readFileSync(path.join(path.dirname(model.place), 'fixed.gguf')).equals(fs.readFileSync(fixed)), 'the service gets a copy')
    // The folder can be a link, and a link can change. So the worker gets the path of the file that was checked.
    const real = path.join(folder, 'real'), linked = 'd'.repeat(40)
    fs.mkdirSync(real)
    fs.writeFileSync(path.join(real, 'linked.gguf'), 'linked')
    fs.symlinkSync(real, path.join(home, 'hub/models--some--model/snapshots', linked), 'junction')
    const { text } = await client.transcribe(wav, { ...fields, language: 'settings', model: `some/model@${linked}/linked.gguf#sha256:${sha256('linked')}` })
    assert(text.endsWith(path.join('real', 'linked.gguf')), 'the worker gets the file and not the link')
  },
  async 'each model file has one worker, which holds it and leaves alone'() {
    const client = new Client(program), other = add_model('other.gguf', 'other'), again = add_model('again.gguf', 'one')
    for (const { name } of [model, other, again]) assert.equal((await client.transcribe(wav, { ...fields, model: name })).text, 'verbatim')
    assert.equal(events('ready').length, 2, 'one worker for each SHA-256')
    const { url } = client.service
    for (const change of [() => fs.writeFileSync(model.place, 'x'), () => fs.rmSync(model.place), () => fs.renameSync(path.dirname(model.place), folder + '/x')])
      assert.throws(change, /EBUSY|EPERM|EACCES/, 'nobody can change a model file in use')
    // One model stays in use, so the service goes on.
    for (const end = Date.now() + 9000; Date.now() < end; await sleep(500)) await client.transcribe(wav, { ...fields, model: other.name })
    fs.rmSync(model.place)
    assert.throws(() => fs.rmSync(other.place), /EBUSY|EPERM|EACCES/)
    assert.equal(client.service.url, url)
  },
  async 'a thousand broken requests do not stop the service'() {
    const { url, key, proof_key } = JSON.parse(await connect()), form = new FormData()
    form.set('file', new Blob([wav]))
    for (const [name, value] of Object.entries(fields)) form.set(name, value)
    const message = new Response(form), body = Buffer.from(await message.arrayBuffer())
    const good = Buffer.concat([Buffer.from(`POST /v1/audio/transcriptions HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer ${key}\r\n` +
      `Content-Type: ${message.headers.get('content-type')}\r\nContent-Length: ${body.length}\r\n\r\n`), body])
    // The same requests in each run.
    let number = 1
    const random = (end) => (number = number * 48_271 % 2_147_483_647) % end
    const send = () => new Promise((resolve) => {
      const broken = Buffer.from(good)
      // The first part has the headers, the fields and the start of the sound.
      for (let i = random(5); i >= 0; i--) broken[random(i % 2 ? broken.length : 900)] = random(256)
      const end = random(3) ? broken.length : random(broken.length)
      net.connect(new URL(url).port, '127.0.0.1').on('error', () => {}).on('close', resolve).resume().end(broken.subarray(0, end))
    })
    await Promise.all(Array.from({ length: 20 }, async () => { for (let i = 0; i < 50; i++) await send() }))
    const { proof } = await (await fetch(url + '/v1/service?nonce=1')).json()
    assert.equal(proof, hmac(proof_key, '1'))
    const client = new Client(program)
    assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    assert(client.service.url === url, 'it is still the same service')
  },
  async 'forty-eight jobs can wait, and the service still answers'() {
    const { url, key, proof_key } = JSON.parse(await connect())
    const form = new FormData()
    form.set('file', new Blob([wav]))
    for (const [name, value] of Object.entries({ ...fields, language: 'slow' })) form.set(name, value)
    const answers = Array.from({ length: 60 }, () => fetch(url + '/v1/audio/transcriptions', { method: 'POST', headers: { authorization: 'Bearer ' + key }, body: form, signal: AbortSignal.timeout(8000) }).then(({ status }) => status, () => 'waits'))
    await sleep(1500)
    const { proof } = await fetch(url + '/v1/service?nonce=1', { signal: AbortSignal.timeout(1000) }).then((answer) => answer.json()).catch(() => ({}))
    assert.equal(proof, hmac(proof_key, '1'), 'the proof comes in a second')
    // Apps that hold the model take no place of a job. The answer of a hold does not end. We keep the answers: Node closes the
    // connection of one that nobody keeps.
    const end = new AbortController()
    const holds = await Promise.all(Array.from({ length: 40 }, () => fetch(url + '/v1/hold?model=' + encodeURIComponent(model.name), { headers: { authorization: 'Bearer ' + key }, signal: end.signal })))
    assert.equal(holds.filter(({ status }) => status === 200).length, 32, String(holds.map(({ status }) => status)))
    end.abort()
    // An app that gets 429 asks again until there is room.
    const late = new Client(program).transcribe(wav, fields)
    const all = await Promise.all(answers)
    assert.equal(all.filter((status) => status === 429).length, 12, String(all))
    assert.equal((await late).text, 'verbatim')
  },
  async 'the service has the settings of the user, not of the app that started it'() {
    const env = { ...process.env, GGML_VK_DISABLE_F16: 'app', GGML_BACKEND_PATH: 'app', CRISPASR_COHERE_V2_VERIFIED_TRACE: 'app', CRISPASR_COHERE_V2_VERIFIED_PRESET: 'app', HF_HOME: 'app' }, client = new Client(program)
    await connect(program, { env })
    assert.doesNotMatch((await client.transcribe(wav, { ...fields, language: 'settings' })).text, /app/)
    await crash()
    // Windows closes the files of a program a moment after its end.
    await until('the address is gone', () => !fs.existsSync(file))
    // This one is started as if the user had these settings.
    spawn(path.join(versions, '0.1.0', 'modelkettle.exe'), ['serve'], { cwd: home, env, stdio: 'ignore' })
    await until('the service starts', () => fs.existsSync(file) && fs.statSync(file).size)
    const { text } = await client.transcribe(wav, { ...fields, language: 'settings' })
    assert.match(text, /F16=app.*HF_HOME=app/)
    assert.doesNotMatch(text, /GGML_BACKEND_PATH/, 'this one can load a wrong library')
    assert.doesNotMatch(text, /TRACE/, 'this one writes words of the lists')
    assert.doesNotMatch(text, /PRESET/, 'this one changes the check of the lists')
  },
  async 'a newer version takes over while an app holds the model'() {
    const app = await holder(), client = new Client(program)
    await client.transcribe(wav, fields)
    const { pid } = running()
    // As a text 0.9.0 is higher than 0.10.0.
    add_version('0.9.0')
    add_version('0.10.0', '', fake_next)
    assert.equal(JSON.parse(await connect(next)).pid, pid, 'the newer app uses the old service at first')
    await until('the newer version has the address', () => version_now() === '0.10.0')
    assert.deepEqual(events('start').map(({ version }) => version), ['0.1.0', '0.10.0'])
    assert.equal(events('ready').length, 2, 'the newer version has loaded the model before')
    await service_ends(pid)
    await until('the app holds the model in the new service', () => app.devices.filter((device) => device === 'vulkan').length === 2)
    assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    assert.equal(client.service.version, '0.10.0')
    assert.equal(JSON.parse(await connect()).version, '0.10.0', 'an older app gets the new one')
    // A version that nobody tried does not start before one that did a job.
    await app.end()
    await crash()
    add_version('0.11.0')
    assert.equal(JSON.parse(await connect()).version, '0.10.0')
  },
  async 'a newer version does not cut a load of the older one'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    const { pid } = client.service
    await sleep(1500)
    fs.writeFileSync(path.join(versions, '0.1.0/behaves'), 'late')
    const end = new AbortController()
    client.hold(model.name, { device: 'cpu', signal: end.signal }).catch(() => {})
    // It does not test this copy, so it is faster than this load.
    add_version('0.2.0')
    await until('the newer version has the address', () => version_now() === '0.2.0')
    assert.equal(events('ready').length, 2, 'the older version still loads')
    await service_ends(pid)
    assert.equal(events('ready').length, 3, 'the older version ends after its load')
    end.abort()
  },
  async 'a newer version takes over also when its card starts late or another model cannot start'() {
    const app = await holder(), end = new AbortController(), dead = add_model('dead.gguf', 'two')
    new Client(program).hold(dead.name, { signal: end.signal }).catch(() => {})
    await sleep(1000)
    add_version('0.2.0', 'late')
    await until('the newer version has the address', () => version_now() === '0.2.0')
    await until('the held model is on the card', () => app.devices.filter((device) => device === 'vulkan').length === 2)
    end.abort()
    await app.end()
  },
  async 'a newer version waits for a minute without a job, but only for a day'() {
    // A minute has 3 seconds here, and a day has 9.
    const client = new Client(program), change = async (version) => {
      const begun = Date.now()
      add_version(version)
      await until(version + ' has the address', () => version_now() === version)
      return Date.now() - begun
    }
    await client.transcribe(wav, fields)
    let working = true
    const jobs = (async () => { while (working) await client.transcribe(wav, fields), await sleep(100) })()
    await sleep(1000)
    const busy = await change('0.3.0')
    working = false
    await jobs
    assert(busy > 8500, `a job came all the time, but the change began after ${busy} ms`)
    const quiet = await change('0.4.0')
    assert(quiet < 8500, `nobody worked, but the change took ${quiet} ms`)
  },
  async 'a restart keeps the time a newer version has waited'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    add_version('0.2.0')
    await crash()
    // The computer was off for a day. Now jobs keep arriving.
    await sleep(9100)
    assert.equal(JSON.parse(await connect()).version, '0.1.0')
    for (const end = Date.now() + 4000; version_now() !== '0.2.0'; await sleep(100)) {
      assert(Date.now() < end, 'a staged version must not wait another day after a restart')
      await client.transcribe(wav, fields)
    }
  },
  async 'a job that runs in a change gets its text'() {
    const client = new Client(program), other = new Client(program)
    await client.transcribe(wav, fields)
    other.service = client.service
    const { pid, url } = client.service, job = client.transcribe(wav, { ...fields, language: 'slower', priority: 'background' })
    let done = false
    job.then(() => { done = true })
    add_version('0.2.0')
    for (const end = Date.now() + 15_000; (await fetch(url + '/v1/service?nonce=1')).status !== 503; await sleep(50)) assert(Date.now() < end, 'the old service sends apps away')
    assert.equal((await other.transcribe(wav, fields)).text, 'verbatim')
    assert(!done && other.service.pid !== pid, 'the new service works next to the old one')
    assert.equal((await job).text, 'verbatim')
    assert.equal(client.service.pid, pid, 'the old service did its last job')
    await service_ends(pid)
  },
  async 'many changes lose no job and never go back'() {
    // CHANGES=50 is the long run.
    const count = Number(process.env.CHANGES ?? 12), end = new AbortController()
    const number = (version) => Number(version.split('.')[2])
    let jobs = 0
    const apps = [1, 2].map(async () => {
      const client = new Client(program)
      client.hold(model.name, { signal: end.signal }).catch(() => {})
      for (let last = 0; !end.signal.aborted; await sleep(2200))
        for (let i = 0; i < 5; i++, jobs++) {
          const { version } = JSON.parse(await connect())
          assert(number(version) >= last, `after 0.1.${last} came ${version}`)
          last = number(version)
          assert.equal((await client.transcribe(wav, { ...fields, language: i ? 'en' : 'slow' })).text, 'verbatim')
        }
    })
    for (let i = 1; i <= count; i++) {
      add_version('0.1.' + i)
      await Promise.race([until('change ' + i, () => version_now() === '0.1.' + i), Promise.all(apps)])
    }
    end.abort()
    await Promise.all(apps)
    const starts = events('start').map(({ version }) => version)
    assert.equal(new Set(starts).size, starts.length, 'no version started two times')
    console.log(`${count} changes, ${jobs} jobs`)
  },
  async 'a newer version that is no good is never used'() {
    const app = await holder(), client = new Client(program), { pid } = running()
    await client.transcribe(wav, fields)
    const windows = path.join(process.env.SystemRoot, 'System32')
    // No program, one that ends at once, one that fails each job, one that cannot use the card, and one that hangs.
    const bad = [['0.2.0', '', windows + '/license.rtf'], ['0.3.0', '', windows + '/where.exe'], ['0.4.0', 'no job'], ['0.5.0', 'broken'], ['0.6.0', 'hang']]
    for (const [version, ...kind] of bad) {
      add_version(version, ...kind)
      await until(version + ' has failed', () => has(version, 'failed'), 45_000)
      assert(!has(version, 'works'))
      assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
      assert.equal(client.service.pid, pid)
    }
    // More than a day.
    await sleep(11_000)
    assert.equal(events('change').length, bad.length, 'none is tried again in the first week')
    assert.equal(running().pid, pid)
    assert.equal(app.devices.filter((device) => device === 'vulkan').length, 1, 'the app held the model all the time')
    // A week later, and the reason is gone.
    fs.writeFileSync(path.join(versions, '0.5.0/behaves'), '')
    fs.utimesSync(path.join(versions, '0.5.0/failed'), new Date(Date.now() - 64_000), new Date(Date.now() - 64_000))
    await until('0.5.0 has the address', () => version_now() === '0.5.0')
    await service_ends(pid)
    await app.end()
    await crash()
    assert.equal(JSON.parse(await connect()).version, '0.5.0')
  },
  async 'a version that failed never starts before the one that it failed next to'() {
    // The app only holds the model, so this version has no good job yet.
    const app = await holder()
    add_version('0.2.0', 'no job')
    await until('0.2.0 has failed', () => has('0.2.0', 'failed'))
    await app.end()
    await crash()
    assert.equal(JSON.parse(await connect()).version, '0.1.0')
    // Older programs could mark a version good after its first model, before another failed.
    await crash()
    fs.writeFileSync(path.join(versions, '0.2.0/works'), '')
    assert.equal(JSON.parse(await connect()).version, '0.1.0', 'a failure must count even with an old works mark')
  },
  async 'a failed second model cannot win after a restart'() {
    // The test jobs run in hash order. The model with "three" comes after "one".
    const second = add_model('second.gguf', 'three'), end = new AbortController()
    await connect()
    for (const name of [model.name, second.name])
      new Client(program).hold(name, { signal: end.signal }).catch(() => {})
    await until('both models are held', () => events('ready').length === 2)
    add_version('0.2.0', 'no job for second.gguf')
    await until('the second model fails', () => has('0.2.0', 'failed'))
    assert.equal(events('ready').length, 4, 'both models were tested')
    end.abort()
    await crash()
    assert.equal(JSON.parse(await connect()).version, '0.1.0', 'a failed second model must keep the old version')
    assert(!has('0.2.0', 'works'), 'one good model cannot approve the whole version')
  },
  async 'an error in a change does not end the service, and a new version that hangs is ended'() {
    const app = await holder(), { pid } = running()
    add_version('0.2.0', 'hang')
    await until('0.2.0 has failed', () => has('0.2.0', 'failed'), 45_000)
    await service_ends(events('start')[1].pid)
    // A mark that nobody can delete: it is a folder with a file in it.
    const mark = path.join(versions, '0.3.0/failed'), then = new Date(Date.now() - 64_000)
    fs.mkdirSync(mark, { recursive: true })
    fs.writeFileSync(path.join(mark, 'x'), '')
    fs.utimesSync(mark, then, then)
    // The service skips a version without its program.
    fs.writeFileSync(path.join(versions, '0.3.0/modelkettle.exe'), '')
    await until('the error is in the log', () => events('error').length)
    assert.equal((await new Client(program).transcribe(wav, fields)).text, 'verbatim')
    assert.equal(running().pid, pid, 'the service goes on')
    await app.end()
  },
  async 'nothing is left of a longer address'() {
    const client = new Client(program)
    // The number of a process has up to 6 digits, so a long version makes the first address longer in any case.
    add_version('0.9999999.0')
    await client.transcribe(wav, fields)
    assert.equal(client.service.version, '0.9999999.0')
    add_version('1.0.0')
    await until('1.0.0 has the address', () => version_now() === '1.0.0')
    assert.equal(JSON.parse(await connect()).version, '1.0.0')
  },
  async 'a failed newer update does not shorten the wait for a version without room'() {
    const app = await holder()
    try {
      add_version('0.2.0', 'full')
      await until('the new version has no room', () => events('later').length)
      const tested = Date.now()
      add_version('0.3.0', 'no job')
      await until('the next update fails', () => has('0.3.0', 'failed'))
      await until('the version without room gets another try', () => events('change').length === 3)
      assert.deepEqual(events('change').map(({ version }) => version), ['0.2.0', '0.3.0', '0.2.0'])
      assert(Date.now() - tested >= 4500, 'a failed newer update must not reset the timer of the other one')
    } finally { await app.end() }
  },
  async 'a newer version without room waits for the next start'() {
    const app = await holder(), client = new Client(program)
    const device = async () => (await client.transcribe(wav, fields)).service.device
    assert.equal(await device(), 'vulkan')
    // Let part of the service's first day pass before the new version arrives.
    await sleep(2200)
    const { pid } = running()
    add_version('0.2.0', 'full')
    await until('it did a job', () => has('0.2.0', 'works'))
    assert.equal(events('failed').length, 1, 'it tries the card once')
    const tested = Date.now()
    await until('it is tried again a day later', () => events('change').length === 2)
    assert(Date.now() - tested >= 4500, 'it waits a full day from the test')
    // A day has 5 seconds here.
    await sleep(3000)
    assert.equal(events('change').length, 2, 'only once a day')
    assert.equal(await device(), 'vulkan')
    assert.equal(running().pid, pid)
    assert(!has('0.2.0', 'failed'))
    await crash()
    assert.equal(JSON.parse(await connect()).version, '0.2.0', 'nobody else has the card now')
    fs.rmSync(path.join(versions, '0.2.0/behaves'))
    assert.equal(await device(), 'vulkan')
    await app.end()
  },
  async 'the old service stays when the new one has an address but does not answer'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    const { pid } = running()
    add_version('0.2.0', 'late')
    await until('0.2.0 starts', () => events('start').length === 2)
    // Pause the old service until the new one has written its address and frozen.
    const job = client.transcribe(wav, { ...fields, language: 'sleep-' + pid })
    await until('0.2.0 has the address', () => version_now() === '0.2.0')
    const frozen = running().pid
    raw_job('freeze-' + frozen).catch(() => {})
    try {
      await while_blocked(async () => {
        assert.equal((await job).text, 'verbatim')
        await until('the old service takes its address back', () => version_now() === '0.1.0', 45_000)
        assert.equal(JSON.parse(await connect()).pid, pid)
        assert(same('0.2.0'), 'the reader blocked the return to the old program')
        assert(events('error').some(({ reason }) => /Could not replace the program/.test(reason)), 'a blocked rollback is logged')
        assert.equal(await raw_job('en'), 200)
      })
    } finally {
      if (version_now() === '0.2.0') process.kill(frozen)
    }
  },
  async 'after a crash in a change there is one service'() {
    const client = new Client(program), starts = (version) => events('start').filter((line) => line.version === version)
    await client.transcribe(wav, fields)
    const begins = async (version) => {
      // The test of the new version needs a loaded model.
      await client.transcribe(wav, fields)
      add_version(version, 'late')
      return until(version + ' starts', () => starts(version).length)
    }
    // The old one crashes: the new one ends too, and the next service begins the change again.
    await begins('0.2.0')
    process.kill(running().pid)
    assert.equal(JSON.parse(await connect()).version, '0.1.0')
    assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    await until('0.2.0 has the address', () => version_now() === '0.2.0')
    await service_ends(client.service.pid)
    // The new one crashes before it has the address: nothing changes.
    await client.transcribe(wav, fields)
    const { pid } = running()
    await begins('0.3.0')
    process.kill(starts('0.3.0')[0].pid)
    await until('0.3.0 has failed', () => has('0.3.0', 'failed'))
    assert.equal(JSON.parse(await connect()).pid, pid)
    // It crashes after it wrote its address, and the old one has not seen it: this job stops the old one for 7 seconds.
    await begins('0.3.1')
    const job = client.transcribe(wav, { ...fields, language: 'sleep-' + pid })
    await until('0.3.1 has the address', () => version_now() === '0.3.1')
    assert(same('0.3.1'))
    process.kill(running().pid)
    assert.equal(JSON.parse(await connect(program, { timeout: 20_000 })).pid, pid, 'the old one has its address again')
    assert(same('0.2.0'), 'the old service takes the promised path back')
    assert.equal((await job).text, 'verbatim')
    // The new one crashes after it has the address: the next start takes it again.
    await begins('0.4.0')
    await until('0.4.0 has the address', () => version_now() === '0.4.0')
    await service_ends(pid)
    await crash()
    assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
    assert.equal(client.service.version, '0.4.0')
    assert.equal(JSON.parse(await connect()).pid, client.service.pid)
  },
  async 'ordinary use never asks for a release or installs one'() {
    const { files, asked, end } = await release_server(), client = new Client(program), zip = zip_of('0.10.0')
    files[info_url] = update_file('0.10.0', zip, privateKey)
    files[zip_url('0.10.0')] = zip
    try {
      await client.transcribe(wav, fields)
      const off = path.join(home, 'updates off'), old = path.join(home, 'update.txt')
      for (const args of [['updates'], ['updates', 'off']])
        assert.match(execFileSync(promised, args, { encoding: 'utf8' }), /Automatic updates are off/)
      await assert.rejects(promisify(execFile)(promised, ['updates', 'on']), { code: 2 })
      assert(!fs.existsSync(off), 'the old commands store no setting')
      const url = fs.readFileSync(path.join(home, 'release.txt'), 'utf8').split('\n')[1]
      await install(url + zip_url('0.10.0'), sha256(zip))
      assert.deepEqual(asked, [], 'initial setup skips an existing installation')
      assert.equal(JSON.parse(await connect(next)).version, '0.1.0')
      assert.deepEqual(fs.readdirSync(versions), ['0.1.0'], 'connect did not install another version')
      for (const legacy of [false, true]) {
        if (legacy) {
          fs.writeFileSync(old, 'old check')
          fs.utimesSync(old, 1, 1)
          fs.writeFileSync(off, '')
        }
        await crash()
        const app = await holder(promised)
        try {
          for (let day = 0; day < 2; day++) {
            await client.transcribe(wav, fields)
            await sleep(5200)
            assert.deepEqual(asked, [], 'no background release requests')
            assert.deepEqual(fs.readdirSync(versions), ['0.1.0'], 'no surprise install')
          }
        } finally { await app.end() }
      }
      assert.equal(fs.readFileSync(old, 'utf8'), 'old check')
      assert.match(await update(), /Installed version 0.10.0/)
      assert.deepEqual(asked, [info_url, zip_url('0.10.0')], 'only the request uses the network')
    } finally { end() }
  },
  async 'one requested update installs without starting the service'() {
    const { files, asked, end } = await release_server(), zip = zip_of('0.10.0')
    try {
      await connect()
      await crash()
      files[info_url] = update_file('0.10.0', zip, privateKey)
      files[zip_url('0.10.0')] = zip
      assert.match(await update(), /Installed version 0.10.0.*when safe/)
      assert(has('0.10.0', 'modelkettle.exe'), 'a requested update must install the checked files')
      assert(!fs.existsSync(file), 'update did not start a service')
      assert.match(await update(), /0.10.0 is already installed/)
      assert.deepEqual(asked, [info_url, zip_url('0.10.0'), info_url])
      assert.equal(JSON.parse(await connect(promised)).version, '0.1.0')
      const { pid } = running()
      assert.equal(await raw_job('en'), 200)
      await until('the new version passes its test', () => version_now() === '0.10.0')
      await service_ends(pid)
      await crash()
      assert.equal(JSON.parse(await connect(promised)).version, '0.10.0', 'the approved update starts after a restart')
      assert.match(await update(), /No newer release.*0.10.0/)
      assert.deepEqual(asked, [info_url, zip_url('0.10.0'), info_url, info_url])
    } finally { end() }
  },
  async 'a second request can finish after the switch'() {
    const { files, asked, end } = await release_server()
    let app, paused
    try {
      await connect()
      for (const version of ['0.2.0', '0.10.0']) {
        const zip = files[zip_url(version)] = zip_of(version)
        files[info_url] = update_file(version, zip, privateKey)
        await update()
      }
      const latest = files[info_url]
      files[info_url] = (response) => { paused = response }
      const check = update()
      // Else its end hides the error of another step.
      check.catch(() => {})
      await until('the release check starts', () => paused)
      assert.equal(await raw_job('en'), 200)
      await until('the newest version takes over', () => version_now() === '0.10.0')
      assert(same('0.10.0'), 'the announced version owns the promised path')
      app = await holder(promised)
      paused.end(latest)
      assert.match(await check, /No newer release.*0.10.0/, 'a completed switch is current')
      assert.deepEqual(asked, [info_url, zip_url('0.2.0'), info_url, zip_url('0.10.0'), info_url])
      // The cleanup waits for a good job.
      assert.equal(await raw_job('en'), 200)
      await until('cleanup removes the skipped update', () => !has('0.2.0', 'modelkettle.exe'))
      assert(has('0.1.0', 'modelkettle.exe'), 'cleanup keeps the previous service')
      await app.end()
      app = null
      await crash()
      fs.unlinkSync(path.join(versions, '0.10.0/modelkettle.exe'))
      assert.equal(JSON.parse(await connect(promised)).version, '0.1.0')
      assert(same('0.1.0'), 'the fallback owns the path after the program was lost')
      assert.equal(await raw_job('en'), 200)
      await until('cleanup frees the old name before repair', () => !fs.existsSync(old_program))
      assert.equal(asked.length, 5, 'the fallback does not download a repair')
      files[info_url] = latest
      const url = zip_url('0.10.0'), zip = files[url]
      files[url] = Buffer.alloc(zip.length)
      await assert.rejects(update(), { code: 2, stderr: /does not match/ }, 'a repair still checks the signed hash')
      assert.equal(version_now(), '0.1.0')
      assert.equal(await raw_job('en'), 200, 'a failed repair leaves a working service')
      const fallback = running().pid
      files[url] = zip
      await assert.doesNotReject(update(), 'a requested update repairs a lost program')
      assert(has('0.10.0', 'modelkettle.exe'), 'the working fallback did not prevent repair')
      assert.deepEqual(asked.slice(5), [info_url, url, info_url, url])
      assert.equal(await raw_job('en'), 200)
      await until('the repaired version passes its test', () => version_now() === '0.10.0')
      await service_ends(fallback)
      assert.equal(await raw_job('en'), 200)
      await crash()
      fs.unlinkSync(path.join(versions, '0.10.0/modelkettle.exe'))
      fs.writeFileSync(path.join(versions, '0.10.0/failed'), '')
      await assert.rejects(update(), { code: 2, stderr: /failed its test/ }, 'repair never clears a failed test')
      assert.deepEqual(asked.slice(9), [info_url])
      fs.linkSync(next, old_program)
      await promisify(execFile)(promised, ['remove'])
      assert(!fs.existsSync(old_program), 'removal clears a name left by a crash')
    } finally { await app?.end(); end() }
  },
  async 'an update before the first job must pass the model test too'() {
    const { files, asked, end } = await release_server(), zip = zip_of('0.10.0', 1, 'no job')
    try {
      await connect()
      await crash()
      files[info_url] = update_file('0.10.0', zip, privateKey)
      files[zip_url('0.10.0')] = zip
      await update()
      await connect(promised)
      assert.equal(await raw_job('en'), 200, 'the first job stays with the old version')
      await until('the new version fails its test', () => has('0.10.0', 'failed'))
      assert.equal(version_now(), '0.1.0')
      await crash()
      assert.equal(JSON.parse(await connect(promised)).version, '0.1.0')
      assert.deepEqual(asked, [info_url, zip_url('0.10.0')])
    } finally { end() }
  },
  async 'a newer version takes over without a test only when a model does not work here, and then starts first only after a good job'() {
    const { files, end } = await release_server(), broken = add_model('broken.gguf', 'broken').name
    try {
      for (const [behaves, old_worked] of [['', false], ['', true], ['no job', false], ['no job', true]]) {
        const zip = zip_of('0.10.0', 1, behaves)
        files[info_url] = update_file('0.10.0', zip, privateKey)
        files[zip_url('0.10.0')] = zip
        await connect()
        if (old_worked) {
          assert.equal(await raw_job('en'), 200)
          await crash()
          await connect(promised)
        }
        assert.equal(has('0.1.0', 'works'), old_worked)
        // An app waits for a model that this version cannot load. The new version can be the repair.
        const app = new AbortController(), reasons = []
        new Client(promised).hold(broken, { signal: app.signal, onDevice: (_, reason) => reasons.push(reason) }).catch(() => {})
        await until('the model cannot load', () => reasons.at(-1))
        await update()
        await until('the new version has the address', () => version_now() === '0.10.0')
        await service_ends()
        app.abort()
        assert.equal(events('ready').length, 0, 'no app loaded a model')
        assert.equal(await raw_job('en'), behaves ? 500 : 200)
        await crash()
        if (behaves) {
          assert(has('0.10.0', 'pending') && same('0.10.0'))
          await while_blocked(async () => {
            await assert.rejects(connect(promised), { code: 2, stderr: /No version of the service started/ }, 'a blocked cold start cannot publish a mismatched path')
            assert.deepEqual(events('start').map(({ version }) => version), ['0.1.0'], 'a pending version cannot start first')
          })
        }
        assert.equal(JSON.parse(await connect(promised)).version, behaves ? '0.1.0' : '0.10.0')
        assert(same(behaves ? '0.1.0' : '0.10.0'))
        await promisify(execFile)(promised, ['remove'])
        fs.rmSync(promised)
        for (const name of [model.name, broken]) shareModel(path.join(folder, /([^/]+)#/.exec(name)[1]), name)
      }
    } finally { end() }
  },
  async 'a good job stays good when Windows does not delete the mark of the update'() {
    await connect()
    // Windows does not delete a folder with a file in it, as it does not delete a file in use.
    const mark = path.join(versions, '0.1.0/pending')
    fs.mkdirSync(mark), fs.writeFileSync(path.join(mark, 'x'), '')
    assert.equal(await raw_job('en'), 200)
    assert(!has('0.1.0', 'works'), 'a version never has both marks')
    fs.rmSync(path.join(mark, 'x'))
    assert.equal(await raw_job('en'), 200)
    assert(has('0.1.0', 'works') && !has('0.1.0', 'pending'), 'the next job does it')
  },
  async 'the example client uses no older service'() {
    // Node runs the file with the name `connect` in the folder where it works.
    process.chdir(folder)
    fs.writeFileSync('connect', "console.log(JSON.stringify({ contract: require('fs').readFileSync('contract', 'utf8') }))")
    try {
      for (const contract of ['0.3', '0.4', '0.10', '1.0']) {
        fs.writeFileSync('contract', contract)
        const client = new Client(process.execPath), old = { status: 426 }
        if (contract !== '0.3') await client.connect()
        else for (const job of [() => client.connect(), () => client.transcribe(wav, fields), () => client.hold(model.name)]) await assert.rejects(job, old)
        assert.equal(client.service?.contract, contract === '0.3' ? undefined : contract)
      }
    } finally { process.chdir(os.tmpdir()) }
  },
  async 'an incomplete update is not reported as installed'() {
    const { files, asked, end } = await release_server(), zip = zip_of('0.10.0')
    try {
      await connect()
      await crash()
      files[info_url] = update_file('0.10.0', zip, privateKey)
      files[zip_url('0.10.0')] = zip
      await update()
      fs.unlinkSync(path.join(versions, '0.10.0/modelkettle.exe'))
      await assert.rejects(update(), { code: 2, stderr: /incomplete/ }, 'a missing program cannot take over')
      assert.deepEqual(asked, [info_url, zip_url('0.10.0'), info_url])
      assert.equal(JSON.parse(await connect(promised)).version, '0.1.0')
      assert.equal(await raw_job('en'), 200)
    } finally { end() }
  },
  async 'a requested update lets jobs finish and waits for a safe switch'() {
    const { files, asked, end } = await release_server(), zip = zip_of('0.10.0', 300)
    const app = await holder(), client = new Client(program)
    let paused
    files[info_url] = update_file('0.10.0', zip, privateKey)
    files[zip_url('0.10.0')] = (response) => response.writeHead(302, { location: '/the.zip' }).end()
    files['/the.zip'] = (response) => { paused = response }
    try {
      const pid = running().pid, request = update()
      await until('the ZIP starts', () => paused)
      await assert.rejects(update(), { code: 2, stderr: /Another update/ })
      assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
      const job = raw_job('slow')
      await sleep(200)
      const scanned = scan('files/licenses/200.txt')
      const last = Date.now()
      paused.end(zip)
      assert.match(await request, /Installed version 0.10.0/)
      assert(fs.statSync(path.join(versions, '0.10.0')).mtimeMs >= last - 1000, 'the wait starts at installation')
      assert.equal(scanned(), 1, 'a scanner held an extracted file')
      assert.equal(await job, 200, 'the old service finished the job')
      assert.equal(version_now(), '0.1.0')
      await until('the new service takes over', () => version_now() === '0.10.0')
      await service_ends(pid)
      assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
      assert.equal(client.service.version, '0.10.0')
      assert.equal(fs.readdirSync(path.join(versions, '0.10.0/licenses')).length, 300)
      await sleep(5500)
      assert.deepEqual(asked, [info_url, zip_url('0.10.0'), '/the.zip'], 'no second check')
    } finally { await app.end(); end() }
  },
  async 'remove cancels a requested update without a running service'() {
    const { files, asked, end } = await release_server()
    files[info_url] = (response) => response.flushHeaders()
    try {
      await connect()
      await crash()
      const refused = assert.rejects(update(), { code: 2, stderr: /Update failed/ })
      await until('the request starts', () => asked.length === 1)
      // Another home can update while this one waits.
      const other = path.join(folder, 'other'), exe = path.join(other, 'modelkettle.exe')
      fs.mkdirSync(path.join(other, 'versions/0.1.0'), { recursive: true })
      fs.copyFileSync(promised, exe)
      fs.copyFileSync(promised, path.join(other, 'versions/0.1.0/modelkettle.exe'))
      fs.copyFileSync(path.join(home, 'release.txt'), path.join(other, 'release.txt'))
      files[info_url] = update_file('0.1.0', Buffer.from('same'), privateKey)
      const result = spawn(exe, ['update'], { env: { ...process.env, MODELKETTLE_HOME: other }, windowsHide: true })
      assert.equal((await once(result, 'exit'))[0], 0, 'another home has its own update lock')
      await promisify(execFile)(promised, ['remove'])
      await refused
      assert(!fs.existsSync(versions), 'no version after removal')
      await assert.rejects(update(), { code: 2, stderr: /installed copy/ })
      await assert.rejects(connect(promised), { code: 2 })
      assert(!fs.existsSync(versions), 'no reinstall')
      assert.deepEqual(asked, [info_url, info_url])
    } finally { end() }
  },
  async 'an update without a key asks nobody'() {
    const { asked, end } = await release_server('')
    try {
      await connect()
      await assert.rejects(update(), { code: 2, stderr: /no release key/ })
      assert.deepEqual(asked, [])
    } finally { end() }
  },
  async 'a signed file that is not right installs nothing'() {
    const zip = zip_of('0.2.0'), good = update_file('0.2.0', zip, privateKey), other_key = generateKeyPairSync('ec', { namedCurve: 'P-256' }).privateKey
    const { end } = await no_release_is_installed([
      ['a wrong signature', good.replace(/.\n$/, (last) => (last[0] === '0' ? '1' : '0') + '\n'), zip, 1],
      ['another key', update_file('0.2.0', zip, other_key), zip, 1],
      ['a changed version', good.replace('0.2.0', '0.3.0'), zip, 1],
      ['no signature', good.slice(0, good.lastIndexOf(' ')) + '\n', zip, 1],
      ['an older release that is sent again', update_file('0.0.9', zip, privateKey), zip, 1, true],
      ['this version', update_file('0.1.0', zip, privateKey), zip, 1, true],
      ['no signed file', undefined, zip, 1],
      ['a signed file without an end', for_ever, zip, 1],
    ])
    end()
  },
  async 'a ZIP that is not right is not installed'() {
    const zip = zip_of('0.2.0'), good = update_file('0.2.0', zip, privateKey)
    const changed = Buffer.from(zip)
    changed[10] ^= 1 // change a timestamp, so the ZIP still opens
    const { files, asked, client, end } = await no_release_is_installed([
      ['another ZIP of the same size', good, changed, 2],
      ['a longer ZIP', good, Buffer.concat([zip, zip]), 2],
      ['a ZIP without an end', good, for_ever, 2],
      ['half a ZIP', good, (response) => { response.writeHead(200, { 'content-length': zip.length }).write(zip.subarray(0, zip.length / 2)), setTimeout(() => response.destroy(), 200) }, 2],
      ['no ZIP', good, undefined, 2]
    ])
    const app = await holder()
    try {
      const bad = zip_of('0.1.5', 1, 'no job')
      files[info_url] = update_file('0.1.5', bad, privateKey), files[zip_url('0.1.5')] = bad
      asked.length = 0
      assert.match(await update(), /Installed version 0.1.5/)
      await until('0.1.5 has failed', () => has('0.1.5', 'failed'))
      await assert.rejects(update(), { code: 2, stderr: /failed its test/ })
      assert.deepEqual(asked, [info_url, zip_url('0.1.5'), info_url], 'the failed version is not downloaded twice')
      assert.equal(client.service.pid, running().pid)
      assert.equal((await client.transcribe(wav, fields)).text, 'verbatim')
      files[info_url] = good, files[zip_url('0.2.0')] = zip
      await update()
      await until('the new release has the address', () => version_now() === '0.2.0')
    } finally { await app.end(); end() }
  },
  async 'a model stays while an app holds it, and leaves later than the last one'() {
    const apps = [await holder(), await holder()], { pid, url, key } = running()
    await apps[0].end()
    await sleep(9000)
    assert.equal(running().pid, pid, 'no job came, and one app still holds the model')
    const client = new Client(program)
    await client.transcribe(wav, fields)
    assert.equal(events('ready').length, 1, 'the model was loaded all the time')
    const hold = (name, headers) => fetch(url + '/v1/hold?model=' + encodeURIComponent(name), { headers })
    assert.equal((await hold(model.name)).status, 401)
    await assert.rejects(client.hold(model.name.replace(/.{8}$/, '00000000')), { status: 409 })
    assert.equal((await hold('model.gguf', { authorization: 'Bearer ' + key })).status, 400)
    // The time without a job is over, but it begins when the last app is gone. The service had its time too.
    await sleep(7000)
    const begun = Date.now()
    await apps[1].end()
    await service_ends()
    const time = Date.now() - begun
    assert(time > 1900 && time < 7000, `it ended after ${time} ms`)
  },
  async 'a held model comes back with the next job, or in a new service without a job'() {
    const app = await holder()
    // Its worker ends after the answer.
    await new Client(program).transcribe(wav, { ...fields, language: 'last' })
    await until('the app sees that no model is loaded', () => app.devices.at(-1) === 'null')
    await new Client(program).transcribe(wav, fields)
    await until('the app sees the card again', () => app.devices.at(-1) === 'vulkan')
    app.devices.push('the service ends')
    const { pid } = running()
    await crash()
    // A line of the old service can come late. Its file goes away, and the new one is empty at first.
    await until('the app holds the model in a new service', () => { try { return running().pid !== pid && app.devices.at(-1) === 'vulkan' } catch { return false } })
    await app.end()
  },
  async 'an app that knows only an old address can hold a model'() {
    const client = new Client(program), devices = [], end = new AbortController()
    await client.connect()
    await crash()
    client.hold(model.name, { signal: end.signal, onDevice: (device) => devices.push(device) }).catch(() => {})
    await until('the app holds the model in a new service', () => devices.at(-1) === 'vulkan')
    end.abort()
  },
  async 'a client that used another copy does not reinstall on reconnect'() {
    const client = new Client(program)
    await client.connect()
    await promisify(execFile)(promised, ['remove'])
    await assert.rejects(client.connect(), 'reconnect cannot install after removal')
    assert(!fs.existsSync(versions))
  },
  async 'requested setup can repair a missing program'() {
    const { files, asked, end } = await release_server(), zip = zip_of('0.1.0')
    files['/app.zip'] = zip
    files[info_url] = update_file('0.1.0', zip, privateKey)
    files[zip_url('0.1.0')] = zip
    const url = fs.readFileSync(path.join(home, 'release.txt'), 'utf8').split('\n')[1] + '/app.zip'
    try {
      await connect()
      assert.equal(await raw_job('en'), 200)
      await crash()
      fs.unlinkSync(path.join(versions, '0.1.0/modelkettle.exe'))
      await assert.rejects(update(), { code: 2, stderr: /incomplete.*setup/ }, 'no service could test a pending repair')
      const newer = files[zip_url('0.10.0')] = zip_of('0.10.0')
      files[info_url] = update_file('0.10.0', newer, privateKey)
      await assert.rejects(update(), { code: 2, stderr: /incomplete.*setup/ }, 'no service could test a newer download')
      await install(url, sha256(zip))
      assert(has('0.1.0', 'modelkettle.exe'), 'explicit setup repairs the missing copy')
      assert.equal(await raw_job('en'), 200)
      await promisify(execFile)(promised, ['remove'])
      await install(url, sha256(zip))
      assert(has('0.1.0', 'modelkettle.exe'), 'a user can request setup after removal')
      assert.deepEqual(asked, [info_url, info_url, '/app.zip', '/app.zip'])
    } finally { end() }
  },
  async 'two apps that install at the same moment make one good copy'() {
    const { files, end } = await release_server(''), zip = zip_of('0.1.0', 100)
    files['/app.zip'] = zip, files['/other.zip'] = zip.subarray(1)
    const url = fs.readFileSync(path.join(home, 'release.txt'), 'utf8').split('\n')[1]
    process.env.TEMP = process.env.TMP = path.join(folder, 'temporary')
    fs.mkdirSync(process.env.TEMP)
    for (let round = 0; round < 20; round++) {
      const home = process.env.MODELKETTLE_HOME = path.join(folder, 'home ' + round)
      await assert.rejects(install(url + '/other.zip', sha256(zip)), /not the right release/)
      assert(!fs.existsSync(home), 'a wrong download changes nothing')
      const apps = [new Client(), new Client()]
      await Promise.all(apps.map(async (app) => {
        await install(url + '/app.zip', sha256(zip))
        await app.connect()
      }))
      assert.equal(apps[1].service.pid, apps[0].service.pid, 'both apps have the same service')
      assert.deepEqual(fs.readdirSync(path.join(home, 'versions')), ['0.1.0'])
      assert.deepEqual(fs.readdirSync(path.join(home, 'versions/0.1.0')), ['licenses', 'modelkettle.exe'])
      assert.equal(fs.readdirSync(path.join(home, 'versions/0.1.0/licenses')).length, 100)
      assert.deepEqual(fs.readdirSync(home), ['log.txt', 'modelkettle.exe', 'service.txt', 'versions'])
      assert.deepEqual(fs.readdirSync(process.env.TEMP), [], 'the temporary folders are gone')
      process.kill(apps[0].service.pid)
    }
    end()
  },
  async 'the old service stays while Windows blocks the new program at the promised path'() {
    const app = await holder(), { pid } = running()
    try {
      await while_blocked(async () => {
        add_version('0.10.0', '', fake_next)
        await until('the service decides on the update', () => events('later').length || has('0.10.0', 'failed') || version_now() === '0.10.0')
        assert(same('0.1.0'), 'the reader blocked replacement')
        assert.equal(version_now(), '0.1.0', 'a blocked launcher keeps the old address')
        assert.equal(running().pid, pid)
        assert(events('error').some(({ reason }) => /Could not replace the program/.test(reason)))
        assert.equal(events('later').length, 1)
        assert.equal(await raw_job('en'), 200)
      })
      await until('the new version takes over after the file closes', () => version_now() === '0.10.0')
      assert(same('0.10.0'))
      await service_ends(pid)
    } finally { await app.end() }
  },
  async 'the promised program is the newest one that started'() {
    await connect()
    assert(same('0.1.0'))
    const broken = path.join(versions, '0.9.0')
    fs.mkdirSync(broken)
    fs.copyFileSync(path.join(process.env.SystemRoot, 'System32/license.rtf'), path.join(broken, 'modelkettle.exe'))
    await crash()
    // An app can use the promised program while it gets a newer one.
    const old = once(spawn(promised, ['connect'], { stdio: 'ignore' }), 'exit')
    assert.equal(JSON.parse(await connect()).version, '0.1.0')
    assert(same('0.1.0'), 'a version that does not start never gets the path')
    await old
    await crash()
    add_version('0.10.0', '', fake_next)
    const { version } = JSON.parse(await connect(next))
    // A service started by the other connect can still win after the crash.
    if (version === '0.1.0') await until('the newer version has the address', () => version_now() === '0.10.0')
    else assert.equal(version, '0.10.0')
    assert(same('0.10.0'))
    const first = events('start')[0]
    if (first.version === '0.1.0') await service_ends(first.pid)
    await crash()
    // The previous service ended before it could remove the temporary name.
    fs.linkSync(program, old_program)
    assert.equal(JSON.parse(await connect(promised)).version, '0.10.0')
    assert(same('0.10.0'))
    await until('restart clears the old name', () => !fs.existsSync(old_program))
    await crash()
    // It repairs no version: its own folder is the home folder.
    const newest = path.join(versions, '0.10.0/modelkettle.exe')
    fs.rmSync(newest), fs.writeFileSync(newest, 'damaged')
    await while_blocked(async () => {
      await assert.rejects(connect(promised), { code: 2, stderr: /No version of the service started/ }, 'a reader can still block the last link')
    })
    assert.equal(fs.statSync(promised).nlink, 1, 'a blocked replacement leaves no extra name')
    assert.equal(JSON.parse(await connect(promised)).version, '0.1.0')
    assert(same('0.1.0'), 'the fallback owns the path after damage')
    assert.equal(await raw_job('en'), 200)
    assert.equal(fs.readFileSync(newest, 'utf8'), 'damaged')
    await until('the old name goes after connect exits', () => !fs.existsSync(old_program))
    assert.equal(fs.readdirSync(versions).length, 3, 'the folder of versions is as before')
    // For another home folder it does not copy this one, with the keys and the models.
    const other = path.join(folder, 'other home')
    await assert.rejects(connect(promised, { env: { ...process.env, MODELKETTLE_HOME: other } }), { code: 2, stderr: /No version of the service started/ })
    assert(!fs.existsSync(path.join(other, 'versions')), 'nothing is copied')
    // Without any version it starts nothing, and it does not copy the folder that it is in.
    await crash()
    await until('the versions are gone', () => { try { fs.rmSync(versions, { recursive: true }); return true } catch { return false } })
    await assert.rejects(connect(promised), { code: 2, stderr: /No version of the service started/ })
    assert(!fs.existsSync(versions))
  },
  async 'what nobody needs goes after a day'() {
    const add = (name, ...files) => {
      fs.mkdirSync(path.join(versions, name), { recursive: true })
      for (const file of files) fs.writeFileSync(path.join(versions, name, file), 'x')
    }
    const app = await holder(), client = new Client(program)
    add('0.0.1', 'works'), add('0.0.2', 'works'), add('0.0.3', 'works'), add('0.0.4', 'works'), add('0.0.5')
    // The program of 0.0.4 is gone, so 0.0.3 must stay.
    fs.copyFileSync(program, path.join(versions, '0.0.3/modelkettle.exe'))
    // Somebody runs a program in this one, so Windows does not delete it.
    fs.copyFileSync(path.join(process.env.SystemRoot, 'System32/waitfor.exe'), path.join(versions, '0.0.1/modelkettle.exe'))
    const other = spawn(path.join(versions, '0.0.1/modelkettle.exe'), ['modelkettle' + process.pid], { stdio: 'ignore' })
    // A version before 0.4 left the CUDA files of an app.
    const cuda = path.join(home, 'cuda'), of_app = path.join(folder, 'the file of the app.dll')
    fs.mkdirSync(path.join(cuda, 'b13146'), { recursive: true })
    fs.writeFileSync(of_app, 'x'), fs.linkSync(of_app, path.join(cuda, 'b13146/shared.dll'))
    // An app gave a link to its whole folder.
    const letter = path.join(folder, 'linked/letter.txt')
    fs.mkdirSync(path.dirname(letter)), fs.writeFileSync(letter, 'x')
    fs.symlinkSync(path.dirname(letter), path.join(cuda, 'b3'), 'junction')
    const before = Object.keys(files_in(home)).filter((name) => !name.startsWith('hub'))
    const left = () => Object.keys(files_in(home)).filter((name) => before.includes(name))
    // A day has 5 seconds here. It begins with the first good job.
    await sleep(7000)
    assert.deepEqual(left(), before, 'a version without a good job removes nothing')
    await client.transcribe(wav, fields)
    await sleep(3000)
    assert.deepEqual(left(), before, 'a version removes nothing on its first day')
    await until('the old versions are gone', () => !fs.existsSync(path.join(versions, '0.0.2')) && !fs.existsSync(cuda))
    assert.deepEqual(fs.readdirSync(versions), ['0.0.1', '0.0.3', '0.1.0'], 'the last two that work stay')
    assert.deepEqual(fs.readdirSync(path.join(versions, '0.0.1')), ['modelkettle.exe'], 'what is left of another one does not count as good')
    assert(fs.existsSync(of_app) && fs.existsSync(letter), 'the files of the apps stay')
    other.kill()
    await until('the rest goes a day later', () => fs.readdirSync(versions).length === 2)
    await app.end()
  },
  async 'remove takes away all of modelkettle and nothing else'() {
    // Other tests can have entries of their own at this moment.
    const others = () => registry('query', list).split('\n').filter((line) => !line.includes('modelkettle-test-')), before = others()
    const hub = path.join(folder, 'huggingface'), other = path.join(folder, 'other')
    // The model of the user, with a second name in our folder, and a link from our folder to another one.
    fs.mkdirSync(hub), fs.mkdirSync(other)
    fs.linkSync(model.place, path.join(hub, 'model.gguf'))
    fs.writeFileSync(path.join(other, 'letter.txt'), 'x')
    fs.symlinkSync(other, path.join(home, 'hub/link'), 'junction')
    fs.mkdirSync(path.join(home, 'cuda/b13146'), { recursive: true })
    fs.writeFileSync(path.join(home, 'release.txt'), entry + '\n')
    try {
      const app = await holder()
      const line = line_of_list()
      assert.match(registry('query', list + '\\' + entry), /DisplayName\s+REG_SZ\s+modelkettle\r?\n/)
      await app.end()
      const outside = () => Object.fromEntries(Object.entries(files_in(folder)).filter(([name]) => !name.startsWith('home')))
      const pid = running().pid
      // As the settings of Windows do it. This user has a MODELKETTLE_HOME for another service.
      const another = path.join(folder, 'another home')
      fs.mkdirSync(path.join(another, 'hub'), { recursive: true }), fs.writeFileSync(path.join(another, 'hub/letter.txt'), 'x')
      const before_remove = outside(), env = { ...process.env, MODELKETTLE_HOME: another }
      // Windows does not delete a program that runs, so `remove` has to try again.
      const busy = path.join(versions, '0.0.1/modelkettle.exe')
      fs.mkdirSync(path.dirname(busy)), fs.copyFileSync(path.join(process.env.SystemRoot, 'System32/waitfor.exe'), busy)
      const runs = spawn(busy, ['modelkettle' + process.pid], { stdio: 'ignore' })
      setTimeout(() => runs.kill(), 4000)
      // And an app runs the program at the fixed path until after the end of `remove`.
      const last = spawn(promised, ['worker', 'model', '', versions, '1'], { stdio: ['pipe', 'ignore', 'ignore'] })
      setTimeout(() => last.kill(), 7000)
      assert.match(await remove(line, env), /^Removed/)
      assert(runs.killed, '`remove` has waited for the program in the way')
      // Windows can already have given the same number to another process.
      const current = execFileSync('powershell.exe', ['-NoProfile', '-Command',
        `(Get-Process -Id ${pid} -ErrorAction SilentlyContinue).Path`], { encoding: 'utf8' }).trim()
      assert(!current.toLowerCase().startsWith(versions.toLowerCase() + path.sep), 'the service has ended')
      // This file is not ours.
      assert.deepEqual(fs.readdirSync(home), ['release.txt'])
      assert.deepEqual(outside(), before_remove, 'nothing outside has changed')
      assert.deepEqual(others(), before)
      assert(!registry('query', list).includes(entry), 'the entry in the list of Windows is gone')
      fs.rmSync(home, { recursive: true })
      // An app holds the model and starts the service again at once. The user removes modelkettle a second time.
      fs.mkdirSync(home)
      shareModel(path.join(folder, 'model.gguf'), model.name)
      await connect()
      const holding = await holder(promised)
      // A job that runs is done first.
      const job = raw_job('slow').catch(String)
      await sleep(300)
      const from = performance.now()
      assert.match(await remove(line), /^Removed/)
      assert.equal(await job, 200, 'the job is done before the service ends')
      assert(performance.now() - from < 5800, 'the service ends by itself')
      await sleep(1000)
      assert(!fs.existsSync(home), 'the folder is gone')
      await holding.end()
    } finally {
      registry('delete', list + '\\' + entry, '/f')
    }
  },
  async 'remove tells when a file stays in use, and the user can try again'() {
    fs.writeFileSync(path.join(home, 'release.txt'), entry + '\n')
    let runs
    try {
      await connect()
      // Windows does not delete a program that runs.
      const busy = path.join(versions, '0.0.1/modelkettle.exe')
      fs.mkdirSync(path.dirname(busy)), fs.copyFileSync(path.join(process.env.SystemRoot, 'System32/waitfor.exe'), busy)
      runs = spawn(busy, ['modelkettle' + process.pid], { stdio: 'ignore' })
      const line = line_of_list()
      assert.match(registry('query', list + '\\' + entry), /DisplayVersion\s+REG_SZ\s+0\.1\.0\r?\n/)
      assert.match(await remove(line), /^Some files are still in use/)
      assert(registry('query', list).includes(entry) && fs.existsSync(promised), 'the user can try again')
      runs.kill()
      assert.match(await remove(line), /^Removed/)
      assert.deepEqual(fs.readdirSync(home), ['release.txt'])
      assert(!registry('query', list).includes(entry))
    } finally {
      runs?.kill()
      registry('delete', list + '\\' + entry, '/f')
    }
  },
  async 'a service that starts after the end of remove writes nothing'() {
    const place = path.join(folder, 'late/modelkettle.exe'), before = fs.readdirSync(home)
    fs.mkdirSync(path.dirname(place))
    // Windows deletes this name although the program runs, because the file has a second name. In versions it is the same.
    fs.linkSync(program, place)
    const late = spawn(place, ['serve'], { cwd: home, stdio: 'ignore' })
    fs.rmSync(place)
    const [code] = await once(late, 'exit')
    assert.deepEqual(fs.readdirSync(home), before)
    assert.equal(code, 2)
  },
  async 'remove goes on after the computer was busy, and when versions is gone'() {
    await new Client(program).transcribe(wav, fields)
    // The first job keeps the service until `remove` waits for it. The second one then stops `remove` for 7 seconds.
    raw_job('slow', 'background').catch(() => {})
    await sleep(300)
    const removing = spawn(promised, ['remove'], { stdio: 'ignore' }), from = performance.now()
    raw_job('sleep-' + removing.pid, 'background').catch(() => {})
    assert.equal((await once(removing, 'exit'))[0], 0)
    assert(performance.now() - from > 7000, '`remove` had to stop')
    assert.deepEqual(fs.readdirSync(home), ['modelkettle.exe'])
    // An app holds the model. Else the service ends by itself.
    shareModel(path.join(folder, 'model.gguf'), model.name)
    const { url, key } = JSON.parse(await connect())
    fetch(url + '/v1/hold?model=' + encodeURIComponent(model.name), { headers: { authorization: 'Bearer ' + key } }).then((answer) => answer.text()).catch(() => {})
    await sleep(300)
    // Windows deletes a program that runs when it has a second name.
    fs.rmSync(versions, { recursive: true })
    await promisify(execFile)(promised, ['remove'])
    assert.deepEqual(fs.readdirSync(home), ['modelkettle.exe'])
  },
  async 'remove also wins against apps that connect at that moment'() {
    fs.writeFileSync(path.join(home, 'release.txt'), entry + '\n')
    try {
      await new Client(program).transcribe(wav, fields)
      // This app connects again as soon as its connection ends, until `connect` gives an error.
      const app = (async () => {
        for (;;) {
          const { url, key } = JSON.parse(await connect(promised))
          await fetch(url + '/v1/hold?model=' + encodeURIComponent(model.name), { headers: { authorization: 'Bearer ' + key } }).then((answer) => answer.text()).catch(() => {})
        }
      })().catch(() => {})
      await sleep(1000)
      assert.match(await remove(), /^Removed/)
      await app
      await sleep(1000)
      assert.deepEqual(fs.readdirSync(home), ['release.txt'], 'the app does not bring it back')
      // An app installs it again before `remove` has ended.
      shareModel(path.join(folder, 'model.gguf'), model.name)
      await new Client(program).transcribe(wav, fields)
      const removed = remove()
      await until('the programs are gone', () => !fs.existsSync(versions))
      await sleep(100)
      await connect().catch(() => {})
      assert.match(await removed, /^Removed/)
      assert.deepEqual(fs.readdirSync(home), ['release.txt'], 'nothing was there for a whole second')
      // All goes away while an app with its own copy waits for this program, which never answers. Windows can delete a program
      // that runs when it has a second name.
      const slow = path.join(folder, 'slow.exe'), copy = path.join(versions, '0.1.0/modelkettle.exe')
      fs.copyFileSync(hanging(), slow)
      fs.mkdirSync(path.dirname(copy), { recursive: true }), fs.linkSync(slow, copy)
      const waiting = assert.rejects(connect(), /No version of the service started/, 'an own copy does not come back')
      const find = () => Number(spawnSync('powershell.exe', ['-NoProfile', '-Command', `(Get-Process modelkettle | Where-Object Path -eq '${copy}').Id`], { encoding: 'utf8' }).stdout)
      await until('the program runs', find)
      const pid = find()
      fs.rmSync(versions, { recursive: true })
      process.kill(pid)
      await waiting
    } finally {
      registry('delete', list + '\\' + entry, '/f')
    }
  },
  async 'remove ends no job in the middle, also in a change or a download'() {
    const { files, asked, end } = await release_server(), zip = zip_of('0.2.0')
    const uninstall = async () => (await promisify(execFile)(promised, ['remove'])).stdout
    // Jobs of 2 seconds, one after the other, until one gets no text. The 5 seconds of `remove` end in the middle of the third one.
    const last_job = async () => {
      for (;;) {
        const begun = Date.now(), status = await raw_job('slow').catch(({ cause }) => cause?.code !== 'ECONNREFUSED' && Date.now() - begun > 300 ? 'ended in the middle' : 'no service')
        if (status !== 200) return status
      }
    }
    const start = async () => {
      shareModel(path.join(folder, 'model.gguf'), model.name)
      await new Client(program).transcribe(wav, fields)
    }
    try {
      await start()
      await crash()
      const mark = path.join(versions, 'remove'), then = Date.now() / 1000 - 5
      fs.writeFileSync(mark, ''), fs.utimesSync(mark, then, then)
      assert.equal(JSON.parse(await connect(promised).catch(() => '{}')).version, '0.1.0', 'a `remove` that was stopped does not count')
      await new Client(program).transcribe(wav, fields)
      add_version('0.2.0', 'hang')
      await until('0.2.0 starts', () => events('start').some(({ version }) => version === '0.2.0'))
      const in_change = last_job()
      assert.match(await uninstall(), /^Removed/, 'both services have ended')
      assert.notEqual(await in_change, 'ended in the middle', 'a job in a change')
      // The server begins an answer and does not go on.
      files[info_url] = update_file('0.2.0', zip, privateKey)
      files[zip_url('0.2.0')] = (response) => response.writeHead(200, { 'content-length': zip.length }).flushHeaders()
      await start()
      const refused = assert.rejects(update(), { code: 2, stderr: /Update failed/ })
      await until('the update loads', () => asked.includes(zip_url('0.2.0')))
      const in_download = last_job()
      assert.match(await uninstall(), /^Removed/, 'the download has ended')
      await refused
      assert.notEqual(await in_download, 'ended in the middle', 'a job in a download')
      // This one cannot end by itself.
      await start()
      raw_job('freeze-' + running().pid).catch(() => {})
      await sleep(1000)
      assert.match(await uninstall(), /^Removed/, 'a service that hangs is ended')
      assert.deepEqual(fs.readdirSync(home), ['modelkettle.exe', 'release.txt'])
    } finally {
      end()
    }
  },
  async 'a half copy is never used'() {
    // Many files, so that the copy takes some time. The scanner opens one of the last, so it still has it when the copy is ready.
    const files = path.join(path.dirname(program), 'files')
    fs.mkdirSync(files)
    for (let i = 0; i < 1000; i++) fs.writeFileSync(path.join(files, String(i)), 'x')
    const first = spawn(program, ['connect'], { stdio: 'ignore' })
    await until('the copy begins', () => fs.existsSync(versions) && fs.readdirSync(versions).some((name) => fs.existsSync(path.join(versions, name, 'files'))))
    first.kill()
    await new Promise((resolve) => first.on('exit', resolve))
    assert(!fs.existsSync(path.join(versions, '0.1.0')), 'it ended in the middle of the copy')
    const scanned = scan('files/900'), lines = await Promise.all([connect(), connect(), connect()])
    assert(scanned() > 1, 'somebody had files of the copies open')
    assert.equal(new Set(lines).size, 1)
    assert.equal(fs.readdirSync(path.join(versions, '0.1.0', 'files')).length, 1000)
    assert.equal(fs.readdirSync(versions).length, 2, 'only the copy that was ended is left')
  },
  async 'an older version runs when the newest ones are broken'() {
    await connect()
    await crash()
    // One ends at once, one never answers, and one is no program.
    const broken = { '0.3.0': 'where.exe', '0.4.0': hanging(), '0.10.0': 'license.rtf' }, begun = Date.now()
    for (const [version, name] of Object.entries(broken)) {
      fs.mkdirSync(path.join(versions, version), { recursive: true })
      fs.copyFileSync(path.resolve(process.env.SystemRoot, 'System32', name), path.join(versions, version, 'modelkettle.exe'))
    }
    assert.equal(JSON.parse(await connect()).version, '0.1.0')
    assert(Date.now() - begun > 15_000, 'the one that never answers gets 15 seconds')
  },
  async 'a damaged copy is replaced, and connect tells at once when that does not work'() {
    const copy = path.join(versions, '0.1.0', 'modelkettle.exe')
    fs.mkdirSync(path.dirname(copy), { recursive: true })
    fs.writeFileSync(copy, 'x')
    // While somebody has the file open, Windows does not let the folder go.
    const open = fs.openSync(copy)
    // With a wait for the service this takes 55 seconds.
    await assert.rejects(connect(program, { timeout: 30_000 }), { code: 2, stderr: /No version of the service started/ })
    // Two apps start at the same moment, and somebody has the file open a little longer.
    setTimeout(() => fs.closeSync(open), 500)
    const lines = await Promise.all([connect(), connect()].map((line) => line.catch(() => '{}')))
    assert.equal(JSON.parse(lines[0]).version, '0.1.0', 'the damaged copy is replaced')
    assert.equal(lines[1], lines[0], 'the other app gets the same service')
    await crash()
    // Windows closes the files of a program a moment after its end.
    await until('the program file is free', () => {
      try {
        fs.rmSync(copy)
        return true
      } catch {
        return false
      }
    })
    await connect()
    assert.deepEqual(fs.readdirSync(versions), ['0.1.0'], 'nothing of the damaged copies is left')
  },
  async 'a service that hangs is ended, and a slow one is not'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    const { pid } = client.service, begun = Date.now()
    // The fake worker freezes the service.
    const job = client.transcribe(wav, { ...fields, language: 'sleep-' + pid })
    await sleep(1000)
    assert.equal(JSON.parse(await connect()).pid, pid, 'a slow service goes on')
    assert(Date.now() - begun > 6000, 'it was slow')
    await job
    const lost = client.transcribe(wav, { ...fields, language: 'freeze-' + pid })
    await sleep(1000)
    const frozen = Date.now()
    assert.notEqual(JSON.parse(await connect()).pid, pid)
    assert(Date.now() - frozen < 50_000)
    assert.equal((await lost).text, 'verbatim', 'the job goes on in the new service')
  },
  async 'connect does not end another program'() {
    // An old address after a crash of the computer has the number of any program, and here somebody holds the file.
    const other = spawn('waitfor.exe', ['modelkettle' + process.pid], { stdio: 'ignore' })
    write_old_address(1)
    fs.writeFileSync(file, fs.readFileSync(file, 'utf8').replace('}', `,"pid":${other.pid}}`))
    const holder = spawn('powershell.exe', ['-NoProfile', '-Command', `$file = [IO.File]::Open('${file}', 'Open', 'Read', 'Read'); 'held'; Start-Sleep 100`])
    await new Promise((resolve) => holder.stdout.once('data', resolve))
    // After 35 seconds it ends a service that holds the file.
    await assert.rejects(connect(program, { timeout: 42_000 }), { killed: true })
    assert.equal(other.exitCode, null, 'the other program goes on')
    other.kill()
    holder.kill()
    await new Promise((resolve) => holder.on('exit', resolve))
    // A service that connect started last can have the address now. It ends by itself.
    await until('the address can go', () => {
      try {
        fs.rmSync(file, { force: true })
        return true
      } catch {
        return false
      }
    })
  },
  async 'it ends after some time without a job'() {
    const client = new Client(program)
    await client.transcribe(wav, fields)
    const { url } = client.service
    // That time starts again with each job, and again when it is done.
    const pauses = []
    for (let i = 0; i < 2; i++) {
      const begun = Date.now()
      await sleep(1000)
      const { service } = await client.transcribe(wav, { ...fields, language: 'slow' })
      pauses.push(Date.now() - begun - service.run_ms)
    }
    assert.equal(client.service.url, url, `it is still the same service. This computer paused ${pauses} ms, and the model leaves after 2000`)
    assert.equal(events('ready').length, 1)
    const begun = Date.now()
    await service_ends()
    const time = Date.now() - begun
    assert(time > 1500 && time < 7000, `it ended after ${time} ms`)
    // Windows closes the files of a program a moment after its end.
    await until('the address is gone', () => !fs.existsSync(file))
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
  // It can end by itself at this moment.
  if (fs.existsSync(file)) await crash().catch(() => {})
} else {
  // All at once would slow down the computer, and the times in the tests are short.
  const waiting = [...names]
  process.exitCode = names.length ? 0 : 1
  await Promise.all(Array.from({ length: 24 }, async () => {
    for (let name; (name = waiting.shift()); ) await new Promise((resolve) => {
      const begun = Date.now()
      execFile(process.execPath, [import.meta.filename, fake, fake_next, fake_llama, name], (error, _, errors) => {
        console.log(error ? errors : `ok ${name} (${Date.now() - begun} ms)`)
        if (error) process.exitCode = 1
        resolve()
      })
    })
  }))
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
