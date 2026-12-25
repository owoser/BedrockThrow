import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs'
import { dirname, join, relative, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const siteRoot = resolve(here, '..')
const repoRoot = resolve(siteRoot, '..')
const dist = resolve(siteRoot, '.vitepress/dist')
const errors = []

function expectedSocialImage() {
  const raw = process.env.BT_SITE_URL?.trim() || 'https://owoser.github.io/BedrockThrow/'
  if (!raw) return null
  let url
  try {
    url = new URL(raw)
  } catch {
    errors.push('BT_SITE_URL must be a valid https:// origin, optionally with a deployment subpath.')
    return null
  }
  if (url.protocol !== 'https:' || !url.hostname || url.username || url.password) {
    errors.push('BT_SITE_URL must use https:// and contain a host without credentials.')
    return null
  }
  url.search = ''
  url.hash = ''
  if (!url.pathname.endsWith('/')) url.pathname += '/'
  return new URL('brand/banner.jpg', url.href).href
}

function pngInfo(file) {
  const bytes = readFileSync(file)
  const signature = '89504e470d0a1a0a'
  if (bytes.length < 26 || bytes.subarray(0, 8).toString('hex') !== signature) return null
  return {
    width: bytes.readUInt32BE(16),
    height: bytes.readUInt32BE(20),
    colorType: bytes[25]
  }
}

function jpegSize(file) {
  const bytes = readFileSync(file)
  if (bytes.length < 4 || bytes[0] !== 0xff || bytes[1] !== 0xd8) return null
  let offset = 2
  while (offset < bytes.length) {
    if (bytes[offset] !== 0xff) {
      offset++
      continue
    }
    while (offset < bytes.length && bytes[offset] === 0xff) offset++
    const marker = bytes[offset++]
    if (marker === 0xd9 || marker === 0xda || offset + 2 > bytes.length) break
    const length = bytes.readUInt16BE(offset)
    if ([0xc0, 0xc1, 0xc2, 0xc3, 0xc5, 0xc6, 0xc7, 0xc9, 0xca, 0xcb, 0xcd, 0xce, 0xcf].includes(marker)) {
      return { height: bytes.readUInt16BE(offset + 3), width: bytes.readUInt16BE(offset + 5) }
    }
    if (length < 2) break
    offset += length
  }
  return null
}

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
    if (link.startsWith('/images/') || link.startsWith('/brand/')) {
      if (!existsSync(join(siteRoot, 'public', link.slice(1)))) errors.push(`${relative(siteRoot, file)}: missing public asset ${link}`)
      continue
    }
    if (!routeToFile(link)) errors.push(`${relative(siteRoot, file)}: unresolved internal link ${link}`)
  }
  for (const match of text.matchAll(/!\[[^\]]*\]\(([^)\s]+)(?:\s+["'][^"']*["'])?\)/g)) {
    let target = match[1].replace(/^<|>$/g, '')
    if (/^(?:https?:|data:)/.test(target)) continue
    target = target.split('#')[0].split('?')[0]
    if (!target) continue
    const asset = target.startsWith('/') ? join(siteRoot, 'public', target.slice(1)) : resolve(dirname(file), target)
    if (!existsSync(asset)) errors.push(`${relative(siteRoot, file)}: missing markdown image ${target}`)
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
  'brand/logo.png',
  'brand/favicon.png',
  'brand/favicon-32.png',
  'brand/hero.jpg',
  'brand/banner.jpg'
]
for (const rel of requiredDist) {
  if (!existsSync(join(dist, rel))) errors.push(`missing build artifact: ${rel}`)
}

const home = existsSync(join(dist, 'index.html')) ? readFileSync(join(dist, 'index.html'), 'utf8') : ''
if (!home.includes('BedrockThrow')) errors.push('dist/index.html does not contain site title')
if (!home.includes('/_assets') && !home.includes('/assets/')) errors.push('dist/index.html missing bundled assets')
for (const asset of ['/brand/logo.png', '/brand/favicon.png', '/brand/favicon-32.png', '/brand/hero.jpg'])
  if (!home.includes(asset)) errors.push(`dist/index.html missing brand asset ${asset}`)
const socialImage = expectedSocialImage()
if (socialImage) {
  if (!home.includes(`property="og:image" content="${socialImage}"`)) errors.push(`dist/index.html missing absolute Open Graph image ${socialImage}`)
  if (!home.includes('property="og:image:width" content="1280"')) errors.push('dist/index.html missing Open Graph image width')
  if (!home.includes('property="og:image:height" content="720"')) errors.push('dist/index.html missing Open Graph image height')
  if (!home.includes('property="og:image:alt"')) errors.push('dist/index.html missing Open Graph image alt text')
  if (!home.includes('name="twitter:card" content="summary_large_image"')) errors.push('dist/index.html missing Twitter large-image card')
  if (!home.includes(`name="twitter:image" content="${socialImage}"`)) errors.push(`dist/index.html missing absolute Twitter image ${socialImage}`)
  if (!home.includes('name="twitter:image:alt"')) errors.push('dist/index.html missing Twitter image alt text')
  const base = new URL('../', socialImage).pathname
  for (const file of walk(dist, name => name.endsWith('.html'))) {
    const html = readFileSync(file, 'utf8')
    for (const match of html.matchAll(/(?:href|src)="(\/[^"]*)"/g)) {
      const path = match[1].split(/[?#]/)[0]
      if (!path.startsWith(base)) errors.push(`${relative(dist, file)}: outside site base ${path}`)
      else if (!existsSync(join(dist, decodeURIComponent(path.slice(base.length)))))
        errors.push(`${relative(dist, file)}: missing deployed target ${path}`)
    }
  }
}
if (home.includes('/logo.svg')) errors.push('dist/index.html still references legacy /logo.svg')

if (existsSync(join(siteRoot, 'public/logo.svg'))) errors.push('legacy website/public/logo.svg must be removed')
for (const file of [...markdown, join(siteRoot, '.vitepress/config.mts')]) {
  if (readFileSync(file, 'utf8').includes('/logo.svg')) errors.push(`${relative(siteRoot, file)}: stale /logo.svg reference`)
}

const brand = join(siteRoot, 'public/brand')
const logo = pngInfo(join(brand, 'logo.png'))
if (!logo || logo.width !== 458 || logo.height !== 512 || logo.colorType !== 6)
  errors.push(`brand/logo.png must be 458x512 transparent RGBA (${JSON.stringify(logo)})`)
const favicon = pngInfo(join(brand, 'favicon.png'))
if (!favicon || favicon.width !== 128 || favicon.height !== 128 || favicon.colorType !== 6)
  errors.push(`brand/favicon.png must be 128x128 transparent RGBA (${JSON.stringify(favicon)})`)
const favicon32 = pngInfo(join(brand, 'favicon-32.png'))
if (!favicon32 || favicon32.width !== 32 || favicon32.height !== 32 || favicon32.colorType !== 6)
  errors.push(`brand/favicon-32.png must be 32x32 transparent RGBA (${JSON.stringify(favicon32)})`)
const hero = jpegSize(join(brand, 'hero.jpg'))
if (!hero || hero.width !== 1280 || hero.height !== 1280) errors.push(`brand/hero.jpg must stay 1:1 1280x1280 (${JSON.stringify(hero)})`)
const banner = jpegSize(join(brand, 'banner.jpg'))
if (!banner || banner.width !== 1280 || banner.height !== 720) errors.push(`brand/banner.jpg must stay 16:9 1280x720 (${JSON.stringify(banner)})`)

const readme = readFileSync(join(repoRoot, 'README.md'), 'utf8')
if (!readme.includes('![BedrockThrow 基岩投掷](website/public/brand/banner.jpg)')) errors.push('README.md must open with the relative brand banner')
for (const match of readme.matchAll(/!\[[^\]]*\]\(([^)\s]+)(?:\s+["'][^"']*["'])?\)/g)) {
  const target = match[1].replace(/^<|>$/g, '')
  if (/^(?:https?:|data:)/.test(target)) continue
  const clean = target.split('#')[0].split('?')[0]
  if (clean && !existsSync(resolve(repoRoot, clean))) errors.push(`README.md: missing image ${target}`)
}

const contentExpectations = {
  'development/sdk.md': ['GetBedrockThrowMatchApi', 'BT_TARGETABLE', '520', 'reset_actor'],
  'reference/api.md': ['BtMatchStatus', 'configure_actor', 'damage_item', 'BT_FRIENDLY_FIRE'],
  'guide/install.md': ['完全重启客户端', '只安装在独立服', '仅安装默认 `default` 包', '不能禁用'],
  'guide/commands.md': ['不需要在客户端手工安装该包', '不能停用'],
  'guide/faq.md': ['未指定烟色的 M18 还能切换颜色吗', '仅安装默认 `default` 包', '完全退出并重启客户端进程'],
  'development/tutorial-first-pack.md': ['钴蓝烟雾弹', 'minecraft:blue_dye', '完全退出并重启客户端'],
  'development/resources.md': ['geometry.test.blue_smoke', 'animation.test.blue_smoke.first', 'test.blue_smoke.vent', '完全重启客户端'],
  'reference/packs.md': ['16 位', '钴蓝烟雾弹', 'blue_dye', '不能被停用', '1.0.0'],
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

const forbidden = ['迁移说明', '0.4.0', '0.3.1', 'npm run dev', '同步部署双端', '下一次进入世界后生效', '重启/重进世界']
for (const file of markdown) {
  const text = readFileSync(file, 'utf8')
  for (const phrase of forbidden)
    if (text.includes(phrase)) errors.push(`${relative(siteRoot, file)}: stale deployment wording ${JSON.stringify(phrase)}`)
}

const data = JSON.parse(readFileSync(join(siteRoot, 'data/properties.json'), 'utf8'))
const siteVersion = JSON.parse(readFileSync(join(siteRoot, 'package.json'), 'utf8')).version
if (data.version !== siteVersion) errors.push(`property data version drifted: ${data.version}`)
if (!Array.isArray(data.fields) || data.fields.length !== 141) errors.push(`expected 141 property rows, found ${data.fields?.length}`)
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
