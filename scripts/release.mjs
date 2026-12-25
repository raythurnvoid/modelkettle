// Makes a release and tests it, but publishes nothing: it ends with a list of what is left to do.
// node scripts/release.mjs --key <private P-256 key, PEM> --out <new folder> [--downloads <folder>]
import { execFileSync } from 'node:child_process'
import { createHash } from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'
import { parseArgs } from 'node:util'
import { public_key, update_file } from './update.mjs'

const root = path.resolve(import.meta.dirname, '..')
const { values } = parseArgs({ options: { key: { type: 'string' }, out: { type: 'string' }, downloads: { type: 'string' } } })
if (!values.key || !values.out) throw Error('Name --key and --out.')
const key = fs.readFileSync(values.key, 'utf8'), out = path.resolve(values.out)
const git = (...args) => execFileSync('git', ['-C', root, ...args], { encoding: 'utf8' }).trim()

if (git('status', '--porcelain')) throw Error('Commit or remove your changes first.')
const commit = git('rev-parse', 'HEAD'), version = /project\(modelkettle VERSION (\S+)/.exec(fs.readFileSync(root + '/CMakeLists.txt', 'utf8'))[1]
if (git('tag', '--list', 'v' + version)) throw Error(`v${version} is already there. Give project() in CMakeLists.txt a higher number.`)

// All from new, with all tests.
fs.mkdirSync(out)
execFileSync(process.execPath, [root + '/scripts/build.mjs', '--build', out + '/build', ...(values.downloads ? ['--downloads', values.downloads] : [])], { stdio: 'inherit' })
const name = `modelkettle-${version}.zip`, zip = path.join(out, name), tar = process.env.SystemRoot + '/System32/tar.exe'
execFileSync(tar, ['-a', '-cf', zip, '-C', out + '/build/install', '.'])

// The way of an app: unpack, connect, and then the program at its fixed path. At the end all of it goes away again.
const unpacked = out + '/unpacked', home = path.join(out, 'home'), env = { ...process.env, MODELKETTLE_HOME: home }
fs.mkdirSync(unpacked)
execFileSync(tar, ['-xf', zip, '-C', unpacked])
const run = (program, word) => execFileSync(program, [word], { env, encoding: 'utf8', timeout: 60_000 })
const line = run(unpacked + '/modelkettle.exe', 'connect'), installed = home + '/modelkettle.exe'
if (JSON.parse(line).version !== version || run(installed, 'connect') !== line) throw Error('The program in the ZIP does not install.')
run(installed, 'remove')
if (fs.readdirSync(home).join() !== 'modelkettle.exe') throw Error('Something is left after remove: ' + fs.readdirSync(home))
fs.rmSync(home, { recursive: true })
fs.rmSync(unpacked, { recursive: true })

const content = fs.readFileSync(zip)
fs.writeFileSync(out + '/update.txt', update_file(version, content, key))
const values_of_program = fs.readFileSync(root + '/service/release.cpp', 'utf8'), known = values_of_program.includes(public_key(key)) && values_of_program.includes('https://')
console.log(`
${zip}
  ${content.length} bytes, SHA-256 ${createHash('sha256').update(content).digest('hex')}, from commit ${commit}
${path.join(out, 'update.txt')}

NOTHING IS PUBLISHED. What is left:
${known ? '' : `  0. service/release.cpp does not have the address of the releases and the public half of this key, so this program never updates
     itself. The key is:
     ${public_key(key)}
`}  1. Test the ZIP with the real model: the same text and word times as the last release.
  2. Get the owner's yes for this version.
  3. git tag v${version} ${commit} && git push origin v${version}
  4. gh release create v${version} "${zip}" "${path.join(out, 'update.txt')}"
     From then on installed programs take this version, within a day.
  5. Give the apps the address of the ZIP and its SHA-256.`)
