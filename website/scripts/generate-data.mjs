import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import { dirname, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const siteRoot = resolve(here, '..')
const repoRoot = resolve(siteRoot, '..')

function read(rel) {
  const file = resolve(repoRoot, rel)
  if (!existsSync(file)) return ''
  return readFileSync(file, 'utf8')
}

function number(text) {
  const value = Number(text.trim())
  if (!Number.isFinite(value)) throw new Error(`invalid number: ${text}`)
  return value
}

function parseProperties() {
  const source = read('src-common/config/Rules.h')
  if (!source) throw new Error('missing src-common/config/Rules.h')
  const start = source.indexOf('#define BT_FIELDS(X)')
  const end = source.indexOf('// clang-format on', start)
  if (start < 0 || end < 0) throw new Error('cannot locate BT_FIELDS block')
  const block = source.slice(start, end)
  const row = /X\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*,\s*([A-Za-z_][A-Za-z0-9_]*)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*([^,]+?)\s*,\s*([^,]+?)\s*,\s*([^,]+?)\s*,\s*([^)]+?)\s*\)/g
  const modules = {
    General: { id: 'General', label: '通用设置', kind: 'global' },
    M67: { id: 'M67', label: 'M67 破片手榴弹', kind: 'frag' },
    M18: { id: 'M18', label: 'M18 烟雾弹', kind: 'smoke' },
    M84: { id: 'M84', label: 'M84 闪光震撼弹', kind: 'flash' },
    Molotov: { id: 'Molotov', label: '燃烧瓶', kind: 'bottle' },
    Physics: { id: 'Physics', label: '弹跳与水阻', kind: 'physics' },
    Perception: { id: 'Perception', label: '生物感知', kind: 'shared' },
    Debug: { id: 'Debug', label: '创造测试与调试', kind: 'debug' }
  }
  const fields = []
  for (const match of block.matchAll(row)) {
    const [, key, module, rawTitle, rawInitial, rawMin, rawMax, rawStep] = match
    const initial = number(rawInitial)
    const min = number(rawMin)
    const max = number(rawMax)
    const step = number(rawStep)
    const title = rawTitle.replaceAll('\\"', '"').replaceAll('\\\\', '\\')
    const enumId = key === 'smokeFollow' ? key : key === 'curve' ? 'curve' : key === 'tint' ? 'tint' : ''
    fields.push({
      key,
      module,
      moduleLabel: modules[module]?.label ?? module,
      title,
      initial,
      min,
      max,
      step,
      toggle: !enumId && min === 0 && max === 1 && step === 1,
      choice: Boolean(enumId),
      options: key === 'smokeFollow' ? ['固定爆点', '跟随弹体'] : key === 'curve' ? ['线性', '平方', '固定'] : key === 'tint' ? ['灰白', '红色', '绿色', '紫色'] : []
    })
  }
  if (fields.length < 50) throw new Error(`unexpectedly parsed only ${fields.length} property rows`)
  return { fields, modules: Object.values(modules).filter((m) => fields.some((f) => f.module === m.id)) }
}

function parseVersion() {
  const match = read('version.lua').match(/BT_VERSION\s*=\s*"([^"]+)"/)
  if (!match) throw new Error('version.lua must declare BT_VERSION')
  return match[1]
}

function parseCommands() {
  const source = read('tools/btpack/cli.py')
  const commands = [...source.matchAll(/add_parser\("([^"]+)"/g)].map((m) => m[1])
  return [...new Set(commands)]
}

const { fields, modules } = parseProperties()
const version = parseVersion()
const commands = parseCommands()
const data = {
  version,
  generatedFrom: ['src-common/config/Rules.h', 'version.lua', 'tools/btpack/cli.py'],
  stats: {
    properties: fields.length,
    toggles: fields.filter((f) => f.toggle).length,
    numeric: fields.filter((f) => !f.toggle).length,
    modules: modules.length
  },
  modules,
  fields,
  cli: {
    compiler: existsSync(resolve(repoRoot, 'tools/btpack/compiler.py')),
    commands
  }
}
mkdirSync(resolve(siteRoot, 'data'), { recursive: true })
writeFileSync(resolve(siteRoot, 'data/properties.json'), JSON.stringify(data, null, 2) + '\n', 'utf8')
console.log(`generated property data: ${fields.length} fields, ${modules.length} modules, version ${version}`)