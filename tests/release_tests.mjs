// The production program only reports its identity. All installs use a fake worker in a new home.
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { generateKeyPairSync } from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { check_source, feed, inspect, make_release, pinned, repository } from '../scripts/package.mjs'
import { public_key, update_file } from '../scripts/update.mjs'

const [, , fake, program, builtVersion] = process.argv
const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'release test-'))
const version = '0.10.0', asset = 'modelkettle-' + version + '.zip'
const { privateKey } = generateKeyPairSync('ec', { namedCurve: 'P-256' }), key = public_key(privateKey)
const check = (name, ok) => { assert(ok, name); console.log('PASS', name) }
const source = (change = {}) => check_source((...args) => ({
  'remote get-url --all origin': 'https://github.com/' + repository + '.git',
  'remote get-url --push --all origin': 'https://github.com/' + repository + '.git',
  'status --porcelain': '', 'tag --list v*': 'v0.9.9', 'rev-parse HEAD': 'commit', ...change
})[args.join(' ')], version)

// The view of a ZIP in Windows Explorer has its own reader.
function explorer_check(zip, install, seen) {
  const files = (from) => fs.readdirSync(from, { recursive: true }).sort().filter((name) => fs.statSync(path.join(from, name)).isFile())
  const expected = files(install)
  fs.mkdirSync(seen)
  execFileSync('powershell.exe', ['-NoProfile', '-Command', `$shell = New-Object -ComObject Shell.Application
    $shell.NameSpace('${seen}').CopyHere($shell.NameSpace('${zip}').Items(), 1556)
    for ($i = 0; $i -lt 100 -and @(Get-ChildItem '${seen}' -Recurse -File).Count -lt ${expected.length}; $i++) { Start-Sleep -Milliseconds 100 }`])
  assert.deepEqual(files(seen), expected, 'Explorer unpacks every file')
  check('Explorer unpacks every file', expected.every((name) => fs.readFileSync(path.join(seen, name)).equals(fs.readFileSync(path.join(install, name)))))
}

async function attempt(name, expected, options = {}) {
  const out = fs.mkdtempSync(path.join(folder, 'build-')), install = path.join(out, 'build/install')
  fs.mkdirSync(install + '/licenses', { recursive: true })
  fs.writeFileSync(install + '/licenses/one.txt', 'x')
  fs.copyFileSync(fake, path.join(install, 'modelkettle.exe'))
  fs.writeFileSync(path.join(install, 'release.txt'), '\n' + (options.address ?? feed) + '\n' + (options.key ?? key) + '\n')
  const zip = path.join(out, 'build', asset), target = path.join(out, asset), update = path.join(out, 'update.txt')
  let called = false
  const sign = (request) => {
    called = true
    assert(request.asset === asset && request.tag === 'v' + version && request.compiledKey === key)
    const result = update_file(version, fs.readFileSync(request.zipPath), privateKey)
    return options.reply ? options.reply(result, zip) : result
  }
  const done = make_release(out, options.version ?? version, options.pin ?? key, () => options.before?.(zip, install, update), sign)
  if (expected) {
    const error = await done.then(() => null, (reason) => reason)
    assert(called === !!options.reply, name + ' reached the wrong step')
    assert(error, name + ' must be refused')
    assert.match(error.message, expected, name)
    check(name, !fs.existsSync(target) && (!fs.existsSync(update) || fs.readFileSync(update, 'utf8') === 'keep'))
  } else {
    const result = await done
    check(name, called && fs.readFileSync(target).equals(fs.readFileSync(zip)) && fs.readFileSync(update, 'utf8').includes(result.hash))
    const names = execFileSync(path.join(process.env.SystemRoot, 'System32/tar.exe'), ['-tf', zip], { encoding: 'utf8' }).split(/\r?\n/)
    check('the ZIP has plain names and the program at its top', names.includes('modelkettle.exe') && !names.some((name) => name.startsWith('.')))
    explorer_check(zip, install, path.join(out, 'explorer'))
  }
}

try {
  const home = path.join(folder, 'unused')
  const info = inspect(program, home)
  check('packaged settings match the release pins without a service', !fs.existsSync(home) &&
    info.version === builtVersion && info.feed === feed && /^[0-9a-f]{128}$/.test(pinned) && info.key === pinned)
  check('clean source and higher numeric version', source() === 'commit')
  for (const [field, value, reason] of [
    ['remote get-url --all origin', 'other', /repository/],
    ['remote get-url --push --all origin', 'other', /repository/],
    ['status --porcelain', ' M file', /Commit/],
    ['tag --list v*', 'v0.10.0', /higher/],
    ['tag --list v*', 'v1.0.0', /higher/]
  ]) {
    assert.throws(() => source({ [field]: value }), reason, field)
    console.log('PASS refused', field, value)
  }
  await attempt('disabled pin', /No verified/, { pin: '' })
  await attempt('wrong EXE version', /Wrong release identity/, { version: '0.11.0' })
  await attempt('wrong feed', /Wrong release identity/, { address: feed + '/other' })
  await attempt('empty EXE key', /Wrong release identity/, { key: '' })
  await attempt('wrong EXE key', /Wrong release identity/, { key: 'a'.repeat(128) })
  await attempt('changed ZIP before signing', /tested files changed/, { before: (zip) => fs.appendFileSync(zip, 'x') })
  await attempt('changed inventory', /tested files changed/, { before: (_, dir) => fs.writeFileSync(path.join(dir, 'extra'), 'x') })
  await attempt('existing update stays', /already exist/, { before: (_, dir, file) => fs.writeFileSync(file, 'keep') })
  await attempt('missing signer', /unavailable/, { reply: () => { throw Error('unavailable') } })
  await attempt('wrong signed fields', /Invalid signature/, { reply: (line) => '1' + line.slice(1) })
  await attempt('bad signature', /Invalid signature/, { reply: (line) => line.slice(0, -129) + '0'.repeat(128) + '\n' })
  await attempt('extra output', /Invalid signature/, { reply: (line) => line + 'x' })
  await attempt('changed ZIP after signing', /tested files changed/, { reply: (line, zip) => { fs.appendFileSync(zip, 'x'); return line } })
  await attempt('only the checked ZIP and valid signature pass')
} finally {
  fs.rmSync(folder, { recursive: true, force: true, maxRetries: 10 })
}
