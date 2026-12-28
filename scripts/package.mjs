// The ZIP that passed the install check is the only one the local signer may sign.
import { execFileSync, spawnSync } from 'node:child_process'
import { createHash, createPublicKey, verify } from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'
import { isDeepStrictEqual } from 'node:util'

export const repository = 'raythurnvoid/modelkettle'
export const feed = 'https://github.com/' + repository + '/releases'
// Pin the verified public coordinates here and in the program at the first release.
export const pinned = '357cf4048df9fb72f9c190331f471f30b3baff61b5a3219da29442a9952600fde1cde4cc58904f2ce82f5711bdd50c2f3767d7731c6b84be82a70e14b03e5955'
const versionForm = /^(0|[1-9]\d{0,5})\.(0|[1-9]\d{0,5})\.(0|[1-9]\d{0,5})$/
const sha256 = (data) => createHash('sha256').update(data).digest('hex')

export function check_source(git, version) {
  const origin = 'https://github.com/' + repository + '.git'
  if (git('remote', 'get-url', '--all', 'origin') !== origin || git('remote', 'get-url', '--push', '--all', 'origin') !== origin)
    throw Error('Wrong release repository.')
  if (git('status', '--porcelain')) throw Error('Commit or remove your changes first.')
  if (!versionForm.test(version)) throw Error('Invalid release version.')
  const number = (v) => v.split('.').map((part) => part.padStart(6, '0')).join('')
  for (const tag of git('tag', '--list', 'v*').split(/\r?\n/)) {
    if (versionForm.test(tag.slice(1)) && number(tag.slice(1)) >= number(version)) throw Error('A release needs a higher version.')
  }
  return git('rev-parse', 'HEAD')
}

function inventory(folder) {
  const files = {}
  for (const name of fs.readdirSync(folder, { recursive: true })) {
    const file = path.join(folder, name), stat = fs.lstatSync(file)
    if (stat.isDirectory()) continue
    if (!stat.isFile() || !stat.size) throw Error('Unexpected release file.')
    files[name.replaceAll('\\', '/')] = sha256(fs.readFileSync(file))
  }
  if (!files['modelkettle.exe']) throw Error('Missing program.')
  return files
}

export function inspect(program, home) {
  const options = { cwd: path.dirname(program), env: { ...process.env, MODELKETTLE_HOME: home }, timeout: 10_000 }
  return JSON.parse(execFileSync(program, ['release-info'], options))
}

function check_signature(line, key, text) {
  const point = Buffer.from(key, 'hex')
  const publicKey = createPublicKey({ format: 'jwk', key: {
    kty: 'EC', crv: 'P-256', x: point.subarray(0, 32).toString('base64url'), y: point.subarray(32).toString('base64url')
  } })
  const signature = line.slice(text.length + 1, -1)
  if (line !== text + ' ' + signature + '\n' || !/^[0-9a-f]{128}$/.test(signature) ||
      !verify('sha256', Buffer.from(text), { key: publicKey, dsaEncoding: 'ieee-p1363' }, Buffer.from(signature, 'hex')))
    throw Error('Invalid signature from the local signer.')
}

// `tested_zip` names a ZIP that an earlier run made, and its SHA-256. The folder `install` with the tested files is next to it.
// Without `sign` it stops after the checks.
export async function make_release(out, version, key, check_commit, sign, tested_zip) {
  if (!/^[0-9a-f]{128}$/.test(key)) throw Error('No verified release key.')
  if (!versionForm.test(version)) throw Error('Invalid release version.')
  const asset = 'modelkettle-' + version + '.zip', zip = tested_zip?.zip ?? path.join(out, 'build', asset)
  if (path.basename(zip) !== asset) throw Error('Wrong name of the ZIP.')
  const install = path.join(path.dirname(zip), 'install'), tested = inventory(install)
  const tar = path.join(process.env.SystemRoot, 'System32/tar.exe')
  // With '.' all names start with './', and Windows Explorer shows an empty ZIP.
  if (!tested_zip) execFileSync(tar, ['-a', '-cf', zip, '-C', install, ...fs.readdirSync(install)])
  const bytes = fs.readFileSync(zip), hash = sha256(bytes)
  if (tested_zip && hash !== tested_zip.hash) throw Error('This is not the tested ZIP.')
  const names = execFileSync(tar, ['-tf', zip], { encoding: 'utf8' }).split(/\r?\n/)
  if (names.some((name) => name.startsWith('.'))) throw Error('Windows Explorer cannot show this ZIP.')
  const unpacked = path.join(out, 'unpacked'), home = path.join(out, 'home')
  fs.mkdirSync(unpacked)
  execFileSync(tar, ['-xf', zip, '-C', unpacked])
  if (!isDeepStrictEqual(inventory(unpacked), tested)) throw Error('Wrong files in the ZIP.')
  const program = path.join(unpacked, 'modelkettle.exe'), info = inspect(program, home)
  if (info.version !== version || info.feed !== feed || info.key !== key) throw Error('Wrong release identity in the ZIP.')

  // Use only this release, even if the install check takes longer than a minute.
  fs.mkdirSync(home)
  fs.writeFileSync(path.join(home, 'updates off'), '')
  const run = (exe, word) => {
    const result = spawnSync(exe, [word], { env: { ...process.env, MODELKETTLE_HOME: home }, encoding: 'utf8', timeout: 60_000 })
    if (result.status !== 0) throw Error('Install check failed at ' + word)
    return result.stdout
  }
  const line = run(program, 'connect'), installed = path.join(home, 'modelkettle.exe')
  if (JSON.parse(line).version !== version || run(installed, 'connect') !== line) throw Error('The program in the ZIP does not install.')
  run(installed, 'remove')
  const left = fs.readdirSync(home).join()
  if (left !== 'modelkettle.exe') throw Error('Something is left after remove: ' + left)
  fs.rmSync(home, { recursive: true, maxRetries: 10 })
  fs.rmSync(unpacked, { recursive: true })

  const target = path.join(out, asset), update = path.join(out, 'update.txt')
  const unchanged = () => {
    check_commit()
    if (!isDeepStrictEqual(inventory(install), tested) || sha256(fs.readFileSync(zip)) !== hash) throw Error('The tested files changed.')
    if (fs.existsSync(target) || fs.existsSync(update)) throw Error('Release files already exist.')
  }
  unchanged()
  if (!sign) return { target: zip, hash, length: bytes.length }
  const signed = await sign({ repository, feed, version, tag: 'v' + version, asset, compiledVersion: info.version,
    compiledKey: info.key, approvedHash: hash, approvedLength: bytes.length, testedFiles: tested, zipPath: zip })
  check_signature(signed, key, version + ' ' + hash + ' ' + bytes.length)
  unchanged()
  fs.writeFileSync(target, bytes, { flag: 'wx' })
  try {
    fs.writeFileSync(update, signed, { flag: 'wx' })
  } catch (error) {
    fs.unlinkSync(target)
    throw error
  }
  return { target, update, hash, length: bytes.length }
}
