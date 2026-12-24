// Builds, tests and installs the program. node scripts/build.mjs [--build <folder>] [--install <folder>] [--downloads <folder>]
// On Windows it needs the Visual Studio 2022 build tools with CMake, on other systems CMake, Ninja and a C++20 compiler.
// cmake/downloads.cmake holds the fixed version and the SHA-256 of each download.
import { execFileSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { parseArgs } from 'node:util'

const root = path.resolve(import.meta.dirname, '..')
const { values } = parseArgs({ options: { build: { type: 'string' }, install: { type: 'string' }, downloads: { type: 'string' } } })
const build = path.resolve(values.build ?? root + '/build')
const install = path.resolve(values.install ?? build + '/install')
let env = process.env, tools = ''

if (process.platform === 'win32') {
  const where = process.env['ProgramFiles(x86)'] + '/Microsoft Visual Studio/Installer/vswhere.exe'
  const studio = execFileSync(where, ['-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath'], { encoding: 'utf8' }).trim()
  if (!studio) throw Error('Install the Visual Studio 2022 build tools with the C++ workload.')
  const lines = execFileSync('cmd.exe', ['/d', '/s', '/c', `""${studio}\\Common7\\Tools\\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul && set"`], { encoding: 'utf8', windowsVerbatimArguments: true, stdio: ['ignore', 'pipe', 'ignore'] })
  env = Object.fromEntries(lines.split(/\r?\n/).filter((line) => line.indexOf('=') > 0).map((line) => [line.slice(0, line.indexOf('=')), line.slice(line.indexOf('=') + 1)]))
  tools = studio + '/Common7/IDE/CommonExtensions/Microsoft/CMake/'
}
const run = (program, args) => execFileSync(program, args, { env, stdio: 'inherit' })
const cmake = tools && tools + 'CMake/bin/cmake.exe'

// Another folder can hold files of somebody else.
if (!values.install) fs.rmSync(install, { recursive: true, force: true })
else if (fs.existsSync(install) && fs.readdirSync(install).length) throw Error('The install folder is not empty: ' + install)
run(cmake || 'cmake', ['-S', root, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_INSTALL_PREFIX=' + install, '-DNODE=' + process.execPath,
  ...(tools ? ['-DCMAKE_MAKE_PROGRAM=' + tools + 'Ninja/ninja.exe', '-DCMAKE_C_COMPILER=cl', '-DCMAKE_CXX_COMPILER=cl'] : []),
  ...(values.downloads ? ['-DDOWNLOADS=' + path.resolve(values.downloads)] : [])])
run(cmake || 'cmake', ['--build', build, '-j', String(Math.max(1, os.availableParallelism() - 4))])
run(tools ? tools + 'CMake/bin/ctest.exe' : 'ctest', ['--test-dir', build, '--output-on-failure'])
run(cmake || 'cmake', ['--install', build])
console.log('Installed in ' + install)
