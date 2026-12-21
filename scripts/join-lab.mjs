// SPDX-License-Identifier: GPL-3.0-only
// Node.js 22+, local BeDD slot 1 only. No screenshots or saved credentials.
import {readFileSync, readdirSync} from 'node:fs'
import {join} from 'node:path'
import {setTimeout as delay} from 'node:timers/promises'

const host = '127.0.0.1', port = 19140
const dir = join(process.env.LOCALAPPDATA, 'BeDD', 'run')
function discover() {
  return readdirSync(dir).filter(f => f.endsWith('.json'))
  .map(f => JSON.parse(readFileSync(join(dir, f), 'utf8')))
  .find(e => e.kind === 'client' && e.instance === '1.26.60.05-1')
}
let client = discover()
for (let i=0; !client && i<160; i++) {
  await delay(250)
  client = discover()
}
if (!client || new URL(client.url).hostname !== host) throw Error('Local slot 1 unavailable')
const endpoint = new URL(client.url)
endpoint.searchParams.set('token', client.token)
const ws = new WebSocket(endpoint)
let id = 0
const start = Date.now()
const timeout = setTimeout(() => { console.error('Lab join timed out'); process.exit(1) }, 60000)
function call(request) {
  return new Promise((resolve, reject) => {
    ws.onmessage = ({data}) => {
      const reply = JSON.parse(data)
      if (reply.id === id) resolve(reply)
    }
    ws.onclose = () => reject(Error('BeDD disconnected'))
    ws.send(JSON.stringify({...request,id:++id}))
  })
}
try {
  await new Promise((resolve,reject) => {
    ws.onopen = resolve
    ws.onerror = () => reject(Error('BeDD unavailable'))
  })
  let status = await call({op:'join'})
  while (!status.ok && ['no_client','unavailable'].includes(status.code)) {
    await delay(250)
    status = await call({op:'join'})
  }
  if (!status.ok || status.joining || (status.inLevel && (status.host !== host || status.port !== port)))
    throw Error('Slot busy or unavailable')
  if (!status.inLevel) {
    for (;;) {
      const result = await call({op:'join',host,port,wait:false})
      if (result.ok) break
      if (!['no_client','unavailable'].includes(result.code)) throw Error('Join rejected ('+result.code+')')
      await delay(250)
    }
  }
  let accepted = false, screen = ''
  for (;;) {
    const s = await call({op:'join'})
    if (s.inLevel) {
      if (s.host !== host || s.port !== port) throw Error('Wrong server')
      console.log('Joined lab in', Date.now()-start, 'ms. Pack accepted:',accepted)
      break
    }
    if (!s.ok || (s.joining?.host && (s.joining.host !== host || s.joining.port !== port)))
      throw Error('Unexpected destination')
    if (!accepted && s.joining) {
      const ui = await call({op:'ui'})
      if (screen !== ui.screen) {
        screen = ui.screen
        console.log(Date.now()-start,'ms',screen)
      }
      const button = ui.view?.match(/button "(?:全部下载并加入|下载并加入|Download(?: All)? (?:and|&) Join)[^"]*"\s*\[([^\]]+)\]/i)
      if (button) {
        const click = await call({op:'ui',action:'click',ref:button[1]})
        accepted = click.ok
        if (accepted) console.log('Pack confirmed after',Date.now()-start,'ms')
      }
    }
    if (!s.joining && Date.now()-start > 3000) throw Error('Join terminated')
    await delay(200)
  }
} finally {
  clearTimeout(timeout)
  ws.close()
}
