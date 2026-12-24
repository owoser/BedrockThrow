import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs'
import { dirname, join, relative, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const siteRoot = resolve(here, '..')
const repoRoot = resolve(siteRoot, '..')
const dist = resolve(siteRoot, '.vitepress/dist')
const errors = []

function walk(dir, predicate, output = []) {
  for (const name of readdirSync(dir)) {
    if (name === 'node_modules' || name === '.vitepress' || name === 'dist') continue
    const full = join(dir, name)
    if (statSync(full).isDirectory()) walk(full, predicate, output)
    else if (predicate(full)) output.push(full)
  }
  return output
}

const markdown = walk(siteRoot, (file) => file.endsWith('.md'))
const routeToFile = (route) => {
  const clean = route.split('#')[0].split('?')[0]
  if (!clean || clean === '/') return join(siteRoot, 'index.md')
  const rel = clean.replace(/^\//, '')
  const asMd = join(siteRoot, `${rel}.md`)
  if (existsSync(asMd)) return asMd
  const asIndex = join(siteRoot, rel, 'index.md')
  if (existsSync(asIndex)) return asIndex
  return null
}

for (const file of markdown) {
  const text = readFileSync(file, 'utf8')
  for (const match of text.matchAll(/\]\((\/[^)\s]+)\)/g)) {
    const link = match[1]
    if (link.startsWith('/images/') || link.startsWith('/logo.svg')) {
      if (!existsSync(join(siteRoot, 'public', link.slice(1)))) errors.push(`${relative(siteRoot, file)}: missing public asset ${link}`)
      continue
    }
    if (!routeToFile(link)) errors.push(`${relative(siteRoot, file)}: unresolved internal link ${link}`)
  }
}

const requiredDist = [
  'index.html',
  'guide/install.html',
  'guide/faq.html',
  'development/tutorial-first-pack.html',
  'development/models.html',
  'development/resources.html',
  'reference/properties.html',
  'reference/packs.html',
  'reference/license.html',
  'reference/migration.html'
]
for (const rel of requiredDist) {
  if (!existsSync(join(dist, rel))) errors.push(`missing build artifact: ${rel}`)
}

const home = existsSync(join(dist, 'index.html')) ? readFileSync(join(dist, 'index.html'), 'utf8') : ''
if (!home.includes('BedrockThrow')) errors.push('dist/index.html does not contain site title')
if (!home.includes('/_assets') && !home.includes('/assets/')) errors.push('dist/index.html missing bundled assets')

const contentExpectations = {
  'guide/install.md': ['完全重启客户端', '只安装在独立服', '仅安装默认 `default` 包', '不能禁用'],
  'guide/commands.md': ['不需要在客户端手工安装该包', '不能停用'],
  'guide/faq.md': ['未指定烟色的 M18 还能切换颜色吗', '仅安装默认 `default` 包', '完全退出并重启客户端进程'],
  'development/tutorial-first-pack.md': ['钴蓝烟雾弹', 'minecraft:blue_dye', '完全退出并重启客户端'],
  'development/resources.md': ['geometry.test.blue_smoke', 'animation.test.blue_smoke.first', 'test.blue_smoke.vent', '完全重启客户端'],
  'reference/packs.md': ['16 位', '钴蓝烟雾弹', 'blue_dye', '不能被停用', '0.4.0'],
  'reference/migration.md': ['schema 7', '0.4.0', '>=0.4.0 <0.5.0']
}
for (const [rel, needles] of Object.entries(contentExpectations)) {
  const text = readFileSync(join(siteRoot, rel), 'utf8')
  for (const needle of needles)
    if (!text.includes(needle)) errors.push(`${rel}: missing required documentation fact ${JSON.stringify(needle)}`)
}
if (!readFileSync(join(siteRoot, '.gitignore'), 'utf8').split(/\r?\n/).includes('data/properties.json'))
  errors.push('.gitignore must ignore machine-generated data/properties.json')

const requiredRepoFiles = [
  'examples/packs/test/pack.json',
  'examples/packs/test/data/test/throwables/blue_smoke.json',
  'examples/packs/test/data/test/recipes/blue_smoke.json',
  'examples/packs/test/assets/test/textures/items/blue_smoke.png',
  'examples/packs/test/assets/test/textures/entity/blue_smoke.png',
  'packs/default/pack.json',
  'resource_pack/textures/items/bedrock_throw/m18_smoke.png',
  'resource_pack/textures/entity/bedrock_throw/m18_smoke_default.png',
  'resource_pack/sounds/bedrock_throw/draw_smoke.ogg',
  'resource_pack/sounds/bedrock_throw/toss.ogg',
  'resource_pack/sounds/bedrock_throw/vent.ogg',
  'resource_pack/sounds/bedrock_throw/soft.ogg',
  'tools/btpack/resources.py',
  'scripts/build-btpack.ps1',
  'tests/unit/menu.cpp'
]
for (const rel of requiredRepoFiles)
  if (!existsSync(join(repoRoot, rel))) errors.push(`documented repository path missing: ${rel}`)

const exampleItem = JSON.parse(readFileSync(join(repoRoot, 'examples/packs/test/data/test/throwables/blue_smoke.json'), 'utf8'))
if (exampleItem.effects?.smoke?.color !== '#438AFF') errors.push('examples/packs/test smoke color drift')
if (exampleItem.rules?.smokeHeight !== 5) errors.push('examples/packs/test smokeHeight drift')
const exampleRecipe = JSON.parse(readFileSync(join(repoRoot, 'examples/packs/test/data/test/recipes/blue_smoke.json'), 'utf8'))
const ingredients = exampleRecipe['minecraft:recipe_shapeless']?.ingredients?.map((entry) => entry.item) ?? []
if (!ingredients.includes('bedrock_throw:m18_smoke') || !ingredients.includes('minecraft:blue_dye'))
  errors.push('examples/packs/test recipe drift: expected M18 + blue dye')

const forbidden = ['同步部署双端', '下一次进入世界后生效', '重启/重进世界']
for (const file of markdown) {
  const text = readFileSync(file, 'utf8')
  for (const phrase of forbidden)
    if (text.includes(phrase)) errors.push(`${relative(siteRoot, file)}: stale deployment wording ${JSON.stringify(phrase)}`)
}

const data = JSON.parse(readFileSync(join(siteRoot, 'data/properties.json'), 'utf8'))
if (data.version !== '0.4.0') errors.push(`property data version drifted: ${data.version}`)
if (!Array.isArray(data.fields) || data.fields.length !== 138) errors.push(`expected 138 property rows, found ${data.fields?.length}`)
const mode = data.fields.find(f => f.key === 'smokeFollow')
if (!mode?.choice || mode.toggle || mode.options.join('/') !== '固定爆点/跟随弹体') errors.push('smoke mode must be a choice')
if (data.fields.filter(f => f.module === 'Physics').length !== 6) errors.push('physics controls incomplete')
if (data.fields.filter(f => f.module === 'Perception').length !== 18) errors.push('perception controls incomplete')
if (data.fields.filter(f => f.module === 'M18' && f.key.startsWith('smokeCarve')).length !== 3) errors.push('smoke carve controls incomplete')
if (data.fields.filter(f => f.key.startsWith('ceiling')).length !== 4) errors.push('ceiling controls incomplete')
const back = data.fields.find(f => f.key === 'back')
if (!back || back.initial !== 12 || back.step !== 1) errors.push('flash back default or step drifted')
const height = data.fields.find(f => f.key === 'smokeHeight')
if (!height || height.initial !== 5 || height.step !== 0.5) errors.push('smokeHeight default or step drifted')
if (data.stats.properties !== data.fields.length) errors.push('property stats mismatch')
for (const field of data.fields) {
  if (!field.key || !field.title || !field.module) errors.push(`invalid property row: ${JSON.stringify(field)}`)
  if (!Number.isFinite(field.initial) || field.initial < field.min || field.initial > field.max) errors.push(`bad range for ${field.key}`)
}

if (errors.length) {
  console.error(errors.join('\n'))
  process.exit(1)
}
console.log(`site check passed: ${markdown.length} markdown pages, ${data.fields.length} generated properties, ${requiredDist.length} required artifacts`)