const encoder = new TextEncoder()
const decoder = new TextDecoder()
const hex = bytes => Array.from(bytes, b => b.toString(16).padStart(2, '0')).join('')
function bytes(value) {
  if (!/^(?:[0-9a-f]{2})+$/.test(value)) throw new Error('密钥或消息格式错误')
  const out = new Uint8Array(value.length / 2)
  for (let i = 0; i < out.length; i++) out[i] = parseInt(value.slice(i*2, i*2+2), 16)
  return out
}
export const nonce = () => hex(crypto.getRandomValues(new Uint8Array(16)))
const algorithm = (iv, from, to) => ({
  name: 'AES-GCM', iv, additionalData: encoder.encode(['codev/1',from.id,to.id,from.epoch,to.epoch].join('/'))
})

export async function pair(secret) {
  if (!/^[0-9a-f]{64}$/.test(secret)) throw new Error('请输入执行端生成的 64 位配对密钥')
  return crypto.subtle.importKey('raw', bytes(secret), 'AES-GCM', false, ['encrypt','decrypt'])
}
export async function seal(key, from, to, obj) {
  const iv = crypto.getRandomValues(new Uint8Array(12))
  const cipher = await crypto.subtle.encrypt(algorithm(iv,from,to),key,encoder.encode(JSON.stringify(obj)))
  return hex(iv) + hex(new Uint8Array(cipher))
}
export async function openBox(key, from, to, box) {
  const data = bytes(box)
  const plaintext = await crypto.subtle.decrypt(algorithm(data.slice(0,12),from,to),key,data.slice(12))
  return JSON.parse(decoder.decode(plaintext))
}

// Only the large, append-only fields may be inherited from the prior event.
// Approval keys must disappear immediately after any client answers.
export function mergeTurn(previous, state) {
  if (state.base === undefined) return state
  if (previous?.seq !== state.base || previous.run !== state.run) return null
  const {base,append,...fields} = state
  return {...fields,text:previous.text + append,prompt:fields.prompt ?? previous.prompt,
    inputs:fields.inputs ?? previous.inputs}
}

export function clientPlatform(nav = globalThis.navigator) {
  const ua = nav?.userAgent || ''
  if (/Android/i.test(ua)) return 'android'
  if (/iPhone|iPad|iPod/i.test(ua) || (/Macintosh/i.test(ua) && nav.maxTouchPoints > 1)) return 'ios'
  if (/Windows/i.test(ua)) return 'windows'
  if (/Macintosh|Mac OS X/i.test(ua)) return 'macos'
  if (/CrOS/i.test(ua)) return 'chromeos'
  if (/Linux/i.test(ua)) return 'linux'
  return ''
}

export class Remote {
  constructor(server, session, onDevices, onEvent, onClose) {
    this.self = {id:session.id, epoch:nonce()}
    this.pending = new Map()
    this.socket = new WebSocket(server.replace(/^http/, 'ws') + '/v1/ws')
    this.socket.onopen = () => this.socket.send(JSON.stringify({
      token:session.token,epoch:this.self.epoch,platform:clientPlatform()
    }))
    this.socket.onclose = event => { this.clear(); onClose(event.code) }
    let queue = Promise.resolve()
    this.socket.onmessage = event => {
      queue = queue.then(async () => {
        const packet = JSON.parse(event.data)
        if (packet.type === 'devices') {
          if (!packet.devices.some(d => d.id === this.self.id && d.epoch === this.self.epoch)) return
          return onDevices(packet.devices)
        }
        if (packet.type !== 'packet' || this.peer?.id !== packet.from) return
        const peer = this.peer, key = this.key
        const msg = await openBox(key,peer,this.self,packet.box)
        if (this.peer !== peer || this.key !== key) return
        if (msg.method === 'turn.changed') return onEvent(msg.params)
        const call = this.pending.get(msg.id)
        if (!call) return
        this.pending.delete(msg.id)
        clearTimeout(call.timer)
        if (msg.error) call.reject(new Error(msg.error.message))
        else call.resolve(msg.result)
      }).catch(() => {}) // Never render or acknowledge unauthenticated data.
    }
  }
  clear() {
    for (const call of this.pending.values()) {
      clearTimeout(call.timer)
      call.reject(new Error('连接已切换，请刷新会话确认上次操作结果'))
    }
    this.pending.clear()
    this.key = null
    this.peer = null
  }
  select(peer,key) {
    this.clear()
    this.peer = peer
    this.key = key
  }
  async rpc(method,params = {}) {
    const id = nonce(), peer = this.peer
    if (!peer?.epoch || !this.key) throw new Error('请先连接在线设备')
    const box = await seal(this.key,this.self,peer,{jsonrpc:'2.0',id,method,params})
    if (this.peer !== peer || this.socket.readyState !== 1) throw new Error('连接已断开')
    this.socket.send(JSON.stringify({to:peer.id,box}))
    return new Promise((resolve,reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id)
        reject(new Error('未收到回复，请检查设备授权和配对密钥'))
      }, 15000)
      this.pending.set(id,{resolve,reject,timer})
    })
  }
}
