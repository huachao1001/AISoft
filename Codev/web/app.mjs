import { Remote, pair, mergeTurn } from './protocol.mjs'
import { attachmentStrip } from './attachments.mjs'

const $ = id => document.getElementById(id)
const picking = value => $('workspace').classList.toggle('picking', value)
let session = JSON.parse(sessionStorage.getItem('codev') || 'null')
let remote, devices = [], target = '', key, rights = [], project = '', thread = ''
let active, cursor = 0, version = 0, notice, retry, seq = -1, sending = false
let recovering = -1
const show = text => {
  clearTimeout(notice)
  $('notice').textContent = text
  $('notice').hidden = false
  notice = setTimeout(() => $('notice').hidden = true, 5000)
}
const attachments = attachmentStrip(show, () => !sending && !$('send').disabled)
const safe = handler => async event => {
  event?.preventDefault()
  try { await handler(event) } catch (error) { show(error.message) }
}
function node(tag, text, cls = '') {
  const el = document.createElement(tag)
  el.textContent = text
  el.className = cls
  return el
}
function rpc(method, params = {}) {
  return remote.rpc(method, {project, ...params})
}
function resetRoom() {
  attachments.clear()
  ++version
  seq = -1
  thread = ''
  active = null
  cursor = 0
  $('messages').replaceChildren()
  $('sessions').replaceChildren()
  $('live').replaceChildren()
  $('older').hidden = $('approval').hidden = $('stop').hidden = $('activity').hidden = true
  $('models').hidden = false
  $('viewer').close()
  $('models').replaceChildren(new Option('执行端默认模型', ''))
  $('attach').disabled = $('send').disabled = true
  $('resume').hidden = true
  $('title').textContent = '远程会话'
}
function resetDevice() {
  resetRoom()
  project = ''
  rights = []
  $('projects').hidden = true
  $('pairForm').hidden = false
  $('project').replaceChildren()
  $('prompt').value = ''
  remote?.clear()
  picking(true)
}
function connect() {
  clearTimeout(retry)
  $('login').hidden = true
  $('workspace').hidden = false
  $('copy').textContent = session.id
  $('network').textContent = '连接中'
  const client = new Remote(location.origin, session, list => {
    if (client !== remote) return
    $('network').textContent = '已登录'
    devices = list.filter(d => d.kind === 'agent' && d.epoch)
    $('devices').replaceChildren(...devices.map(d =>
      new Option([d.computerName, d.computerName === d.name ? '' : d.name,
        d.id.slice(0,8)].filter(Boolean).join(' · '), d.id)))
    if (target && !list.some(d => d.id === target && d.kind === 'agent')) {
      key = null
      target = ''
      resetDevice()
    }
    if (!key && !devices.some(d => d.id === target)) target = devices[0]?.id || ''
    $('devices').value = target
    const host = devices.find(d => d.id === target)
    $('hostId').textContent = host ? target : ''
    if (!host?.epoch) {
      resetDevice()
      $('pairForm').hidden = true
      if (!devices.length) $('devices').add(new Option('暂无在线电脑',''))
      else if (key) show('设备离线，等待重新连接或选择其他电脑')
    } else if (key && host.epoch !== remote.peer?.epoch) safe(bind)()
    else if (!key) $('pairForm').hidden = false
  }, state => {
    if (client === remote && state.project === project) renderRun(state)
  }, code => {
    if (client !== remote || !session) return
    $('network').textContent = '已断开'
    resetRoom()
    picking(true)
    $('send').disabled = true
    if (code === 1008) {
      sessionStorage.removeItem('codev')
      location.reload()
    } else retry = setTimeout(connect, 2500)
  })
  remote = client
}
$('loginForm').onsubmit = safe(async () => {
  const fields = new FormData($('loginForm'))
  const result = await fetch('/v1/login', {method:'POST',headers:{'Content-Type':'application/json'},
    body:JSON.stringify({...Object.fromEntries(fields),kind:'client'})})
  if (!result.ok) throw new Error(result.status === 429 ? '请稍后再试' : '登录失败，请检查账号和密码')
  session = await result.json()
  sessionStorage.setItem('codev',JSON.stringify(session))
  $('loginForm').reset()
  connect()
})
$('logout').onclick = safe(async () => {
  const token = session.token
  session = null
  clearTimeout(retry)
  sessionStorage.removeItem('codev')
  remote.socket.close()
  try { await fetch('/v1/logout',{method:'POST',headers:{Authorization:'Bearer '+token}}) }
  finally { location.reload() }
})
$('copy').onclick = safe(async () => {
  await navigator.clipboard.writeText(session.id)
  show('已复制当前客户端 ID')
})
$('devices').onchange = () => {
  key = null
  target = $('devices').value
  $('hostId').textContent = target
  resetDevice()
}
$('pairForm').onsubmit = safe(async () => {
  const selected = target
  const imported = await pair($('key').value.trim())
  if (!selected || target !== selected) throw new Error('请先选择在线设备')
  key = imported
  $('key').value = ''
  await bind()
})
async function bind() {
  const host = devices.find(d => d.id === target)
  if (!host?.epoch) throw new Error('执行设备不在线')
  remote.select(host,key)
  const data = await rpc('project.list')
  rights = data.rights
  $('projects').hidden = false
  $('pairForm').hidden = true
  $('files').hidden = !rights.includes('files')
  $('git').hidden = !rights.includes('git')
  $('project').replaceChildren(...data.projects.map(id => new Option(id,id)))
  if (data.projects.includes(project)) $('project').value = project
  if (data.projects.length) await openProject(thread)
  else show('没有已授权的项目')
}
async function openProject(preferred) {
  resetRoom()
  project = $('project').value
  const rev = version
  const [sessions, models, run] = await Promise.all([rpc('session.list'),rpc('model.list'),rpc('turn.subscribe',{deltas:true})])
  if (version !== rev) return
  for (const m of models) $('models').add(new Option(m.provider+' / '+m.model,JSON.stringify(m)))
  for (const item of sessions) $('sessions').append(sessionButton(item.id,item.title))
  if (run.run && run.seq >= seq) {active = run;seq = run.seq}
  const wanted = active ? active.session : preferred || sessions[0]?.id
  await select(sessions.some(s => s.id === wanted) ? wanted : '')
}
function sessionButton(id,title) {
  const btn = node('button',title || id)
  btn.dataset.id = id
  btn.onclick = safe(() => select(id))
  return btn
}
async function select(id) {
  const rev = ++version
  if (id !== thread) {
    $('prompt').value = ''
    attachments.clear()
  }
  thread = id
  $('title').textContent = project
  $('messages').replaceChildren()
  $('live').replaceChildren()
  $('attach').disabled = $('send').disabled = $('approval').hidden = $('stop').hidden = $('activity').hidden = true
  $('older').hidden = true
  for (const btn of $('sessions').children) btn.classList.toggle('active',btn.dataset.id === id)
  picking(false)
  $('resume').hidden = false
  if (id && (id !== active?.session || [...$('sessions').children].some(btn => btn.dataset.id === id)))
    await historyPage(-1)
  if (rev !== version) return
  renderRun(active)
}
async function historyPage(before) {
  const rev = version
  const result = await rpc('session.history',{session:thread,before})
  if (rev !== version) return
  const feed = $('feed'), height = feed.scrollHeight
  const rows = result.messages.map(m => node('article',m.text,m.role))
  $('messages').prepend(...rows)
  cursor = result.before
  $('older').hidden = cursor <= 0
  feed.scrollTop = before < 0 ? feed.scrollHeight : feed.scrollHeight - height
}
const inputLabels = {queued:'排队中',sending:'发送中',
  failed:'发送失败',cancelled:'未发送',unknown:'结果未知'}
function command(text, status) {
  const row = node('article',text,'user')
  if (inputLabels[status]) row.append(node('span',inputLabels[status],'delivery ' + status))
  return row
}
function turnRows(state) {
  const rows = [command(state.prompt)]
  if (!state.inputs?.length) return [...rows,node('article',state.text)]
  // Backend offsets count Unicode code points, including non-BMP characters.
  const output = Array.from(state.text)
  let cursor = 0
  for (const item of state.inputs) {
    const end = Math.max(cursor,Math.min(output.length,item.after || 0))
    if (end > cursor) rows.push(node('article',output.slice(cursor,end).join('')))
    rows.push(command(item.text,item.state))
    cursor = end
  }
  rows.push(node('article',output.slice(cursor).join('')))
  return rows
}
async function recoverStream() {
  if (recovering === version) return
  const rev = recovering = version
  try {
    const current = await rpc('turn.subscribe',{deltas:true})
    if (rev === version && current.run) renderRun(current)
  } finally {
    if (rev === recovering) recovering = -1
  }
}
function renderRun(state) {
  const previous = active
  if (state?.run) {
    if (state.seq < seq) return
    state = mergeTurn(active,state)
    if (!state) {
      safe(recoverStream)()
      return
    }
    // A stream is rendered in place. Keep its final messages when the
    // next turn arrives, including turns started from another device.
    if (active?.finished && active.run !== state.run && thread === active.session)
      $('messages').append(...$('live').querySelectorAll('article'))
    seq = state.seq
    active = state
  }
  const running = !!active && !active.finished
  const selected = !!active && (!thread || thread === active.session)
  const canRun = rights.includes('run')
  const interactive = running && selected && canRun && active.interactive
  const feed = $('feed')
  const bottom = feed.scrollTop + feed.clientHeight >= feed.scrollHeight - 80
  $('attach').disabled = $('send').disabled = sending || !project || !canRun || (running && (!selected || !active.interactive))
  $('send').textContent = sending ? '发送中…' : '发送 ↑'
  $('new').disabled = running || sending
  $('models').hidden = running
  $('stop').hidden = !interactive
  $('approval').hidden = !interactive || !rights.includes('approve') || !active?.approval
  $('activity').hidden = !selected && !running
  $('follow').hidden = selected || !running
  const mode = !selected ? '其他会话' : !canRun || !active?.interactive ? '只读' : ''
  const progress = [active?.model || '默认模型',active?.status,running && mode,active?.detail].filter(Boolean).join(' · ')
  if ($('progress').textContent !== progress) $('progress').textContent = $('progress').title = progress
  if (!selected) {
    $('live').replaceChildren()
    return
  }
  if (active.approval) {
    const a = active.approval
    $('details').textContent = [a.method,a.command,a.reason].filter(Boolean).join('\n')
  }
  if (active.session) {
    thread = active.session
    const sessions = $('sessions')
    if (![...sessions.children].some(btn => btn.dataset.id === thread)) {
      const btn = sessionButton(thread,active.prompt.slice(0,80))
      btn.classList.add('active')
      sessions.prepend(btn)
    }
  }
  const live = $('live')
  // Keep already displayed commands and text selection stable as tokens arrive.
  if (previous?.run !== active.run || previous.inputs !== active.inputs ||
      !live.lastElementChild || !active.text.startsWith(previous.text)) {
    live.replaceChildren(...turnRows(active))
  } else if (previous.text !== active.text) {
    live.lastElementChild.append(active.text.slice(previous.text.length))
  }
  if (bottom) feed.scrollTop = feed.scrollHeight
}
$('composer').onsubmit = safe(async () => {
  const draft = $('prompt').value, text = draft.trim()
  if (attachments.busy) return show('正在读取附件，请稍候')
  if (sending || (!text && !attachments.count) || $('send').disabled) return
  const rev = version
  sending = true
  $('attach').disabled = $('send').disabled = true
  try {
    const choice = JSON.parse($('models').value || '{}')
    const running = active && !active.finished
    const params = running ? {run:active.run,text} : {session:thread,text,join:true,deltas:true,...choice}
    if (attachments.count) params.attachments = await attachments.pack()
    if (rev !== version) return
    const result = await rpc(running ? 'turn.input' : 'turn.start',params)
    if (rev === version) {
      if ($('prompt').value === draft) $('prompt').value = ''
      attachments.clear()
      renderRun(result)
    }
  } finally {
    sending = false
    renderRun(active)
  }
})
$('prompt').onkeydown = e => {
  if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) $('composer').requestSubmit()
}
$('stop').onclick = safe(() => rpc('turn.interrupt',{run:active.run}))
$('follow').onclick = safe(() => select(active.session || ''))
for (const id of ['deny','allow']) $(id).onclick = safe(async () => {
  await rpc('approval.respond',{run:active.run,approval:active.approval.key,allow:id === 'allow'})
})
$('older').onclick = safe(() => historyPage(cursor))
$('menu').onclick = () => picking(true)
$('resume').onclick = () => picking(false)
$('new').onclick = safe(() => {
  if (active?.finished) active = null
  return select('')
})
$('project').onchange = safe(() => { $('prompt').value = ''; return openProject('') })
$('sync').onclick = safe(() => openProject(thread))
let folder = ''
async function files(path, directory) {
  const rev = version
  const result = await rpc(directory?'file.list':'file.read',{path})
  if (rev !== version) return
  folder = path
  $('path').textContent = path || project
  $('back').hidden = !path
  $('entries').replaceChildren()
  if (directory) for (const item of result) {
    const button = node('button',item.name + (item.dir?'/':''))
    button.onclick = safe(() => files(path ? path+'/'+item.name : item.name,item.dir))
    $('entries').append(button)
  }
  else $('entries').append(node('pre',result))
  $('viewer').showModal()
}
$('files').onclick = safe(() => files('',true))
$('back').onclick = safe(() => files(folder.split('/').slice(0,-1).join('/'),true))
$('close').onclick = () => $('viewer').close()
$('git').onclick = safe(async () => {
  const rows = await rpc('git.status')
  $('back').hidden = true
  $('path').textContent = 'Git · ' + project
  $('entries').replaceChildren(node('pre',rows.join('\n') || '工作区干净'))
  $('viewer').showModal()
})
picking(true)
if (session) connect()
