// Build and sign one release. This command never publishes.
// node scripts/release.mjs --out <new folder> [--downloads <folder>] [--unsigned]
// --unsigned stops before the signer. Test that ZIP, then sign it without a new build:
// node scripts/release.mjs --out <new folder> --zip <tested ZIP> --sha256 <its hash> --commit <its commit>
import { execFileSync, spawnSync } from 'node:child_process'
import { createHash } from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'
import { parseArgs } from 'node:util'
import { check_source, make_release, pinned, repository } from './package.mjs'

const root = path.resolve(import.meta.dirname, '..')
const { values } = parseArgs({ options: { out: { type: 'string' }, downloads: { type: 'string' }, unsigned: { type: 'boolean' },
  zip: { type: 'string' }, sha256: { type: 'string' }, commit: { type: 'string' } } })
if (!values.out) throw Error('Name --out.')
const { zip, sha256, commit: tested } = values
if ((zip || sha256 || tested) && !(zip && sha256 && tested)) throw Error('Name --zip, --sha256 and --commit together.')
if (zip && (values.downloads || values.unsigned)) throw Error('A tested ZIP needs no build.')
if (!pinned) throw Error('No verified release key.')
const out = path.resolve(values.out)
const git = (...args) => execFileSync('git', ['-C', root, ...args], { encoding: 'utf8' }).trim()
const version = /project\(modelkettle VERSION (\S+)/.exec(fs.readFileSync(root + '/CMakeLists.txt', 'utf8'))[1]
const commit = check_source(git, version)
if (zip && tested !== commit) throw Error('The tested ZIP is from another commit.')
const check_commit = () => {
  if (check_source(git, version) !== commit) throw Error('The commit changed during the release.')
}

// Send only public metadata and the ZIP path. The signing tool belongs to the publisher.
function sign(request) {
  const command = "& (Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'ModelKettleSigner/sign.ps1')"
  const result = spawnSync('pwsh.exe', ['-NoProfile', '-NonInteractive', '-Command', command],
    { cwd: path.join(process.env.SystemRoot, 'System32'), input: JSON.stringify(request), encoding: 'utf8', windowsHide: true, timeout: 60_000 })
  if (result.status !== 0 || result.stderr) throw Error('The local signer failed.')
  return result.stdout
}

fs.mkdirSync(out)
if (!zip) execFileSync(process.execPath, [root + '/scripts/build.mjs', '--build', out + '/build', ...(values.downloads ? ['--downloads', values.downloads] : [])], { stdio: 'inherit' })
const { target, update, hash, length } = await make_release(out, version, pinned, check_commit, values.unsigned ? null : sign,
  zip && { zip: path.resolve(zip), hash: sha256 })
if (values.unsigned) console.log(`
${target}
  ${length} bytes, SHA-256 ${hash}, from commit ${commit}

Nothing is signed. Keep the folder install next to this ZIP. Test these exact files with the real model.
  node scripts/release.mjs --out <new folder> --zip "${target}" --sha256 ${hash} --commit ${commit}`)
else console.log(`
${target}
  ${length} bytes, SHA-256 ${hash}, from commit ${commit}
${update}
  SHA-256 ${createHash('sha256').update(fs.readFileSync(update)).digest('hex')}

Nothing is published. Test these exact files with the real model and check the text and word times.
Get the owner's approval for this commit and both files. Check the remote tag is free and both hashes still match.
  git tag v${version} ${commit} && git push origin v${version}
  gh release create v${version} --repo ${repository} --verify-tag --draft "${target}" "${update}"
Check the tag's commit and both downloads from the draft against the values above before making it Latest.
Give the installing app the versioned URL and SHA-256 of the ZIP.`)
