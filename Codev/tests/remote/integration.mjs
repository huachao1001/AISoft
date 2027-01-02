import assert from 'node:assert/strict'
import { spawn, spawnSync } from 'node:child_process'
import { mkdirSync, writeFileSync, readFileSync, mkdtempSync, rmSync } from 'node:fs'
import { createServer } from 'node:http'
import { createSocket } from 'node:dgram'
import { resolve, join } from 'node:path'
import { tmpdir } from 'node:os'
import { setTimeout as delay } from 'node:timers/promises'
import { Remote, pair, nonce, openBox, seal, mergeTurn, clientPlatform } from '../../web/protocol.mjs'

const root=resolve(import.meta.dirname,'../..')
const bin=resolve(process.argv.slice(2).find(arg=>!arg.startsWith('--')) || join(root,'dist/remote'))
const ext=process.platform==='win32'?'.exe':''
const server=join(process.env.CODEV_SERVER_BIN || join(root,'server/dist'),'codev-server'+ext)
const gateway=join(bin,'codev-gateway'+ext)
const desktop=process.argv.includes('--desktop')
const dir=mkdtempSync(join(tmpdir(),'codev-test-'))
const children=[]
const password=nonce(), db=join(dir,'hub.sqlite')
const upstream=createServer(async (req,res)=>{
  assert.equal(req.url,'/v1/responses')
  assert.equal(req.headers.authorization,'Bearer test-upstream')
  res.writeHead(200,{'Content-Type':'text/event-stream'})
  res.write('data: 你好\n\n')
  await delay(80)
  res.end('data: [DONE]\n\n')
})
function run(exe,args,input='') {
  const r=spawnSync(exe,args,{input,encoding:'utf8',windowsHide:true})
  assert.equal(r.status,0,r.error?.message || r.stderr)
  return r.stdout
}
function background(exe,args,env=process.env){
  const proc=spawn(exe,args,{cwd:dir,windowsHide:true,env,stdio:['pipe','pipe','inherit']})
  proc.stdout.on('data',()=>{})
  children.push(proc)
  return proc
}
async function until(f,label){
  for(let i=0;i<160;i++){
    try{if(await f())return}catch{}
    await delay(80)
  }
  throw Error('timeout: '+label)
}
async function port(){
  const tmp=createServer()
  await new Promise(resolve=>tmp.listen(0,'127.0.0.1',resolve))
  const value=tmp.address().port
  await new Promise(resolve=>tmp.close(resolve))
  return value
}
const [hub,serve,local,tunnel,visitor]=await Promise.all([port(),port(),port(),port(),port()])
// Use a local interface for STUN without accepting requests from other hosts.
const stun=createSocket('udp4')
const direct=process.argv.includes('--direct')
const stunIp=process.env.CODEV_TEST_STUN_IP || '127.0.0.1'
if (direct) {
  await new Promise(resolve=>stun.bind(0,stunIp,resolve))
  stun.on('message',(packet,peer)=>{
    if(peer.address!==stunIp || packet.length!==20 || packet.readUInt16BE(0)!==1)return
    const response=Buffer.alloc(44)
    packet.copy(response)
    response.writeUInt16BE(0x0101,0)
    response.writeUInt16BE(24,2)
    for(const [pos,type,port] of [[20,1,peer.port],[32,0x802c,stun.address().port]]) {
      response.writeUInt16BE(type,pos)
      response.writeUInt16BE(8,pos+2)
      response[pos+5]=1
      response.writeUInt16BE(port,pos+6)
      Buffer.from(stunIp.split('.').map(Number)).copy(response,pos+8)
    }
    stun.send(response,peer.port,stunIp)
  })
}
const url='http://127.0.0.1:'+hub
const login=(user,name,kind='agent',pw=password)=>fetch(url+'/v1/login',{
  method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({user,name,kind,password:pw})
})
let remote, browser, collaborator
try {
  await new Promise(resolve=>upstream.listen(0,'127.0.0.1',resolve))
  run(server,['add',db,'test'],password+'\n')
  run(server,['add',db,'other'],password+'\n')
  background(server,['serve',db,String(hub),url,join(root,'web')],
    {...process.env,CODEV_FRP_PORT:String(tunnel),CODEV_FRP_BIND:'127.0.0.1'})
  await until(async()=> (await fetch(url)).ok,'start')
  if(process.argv.includes('--models')) {
    const {modelSharing}=await import('./model-sharing.mjs')
    await modelSharing({gateway,run,background,dir,url,password,until,direct,
      stun:stunIp+':'+(direct?stun.address().port:1)})
  }
  assert.equal((await login('test','bad','client','wrong')).status,401)
  const phone=await (await login('test','phone','client')).json()
  const tablet=await (await login('test','tablet','client')).json()
  if(process.argv.includes('--browser')) {
    assert(desktop,'--browser requires --desktop')
    const { mobile }=await import('./mobile.mjs')
    browser=await mobile(url,password)
  }
  const other=await (await login('other','other')).json()
  const a=join(dir,'a.json'), b=join(dir,'remote.json')
  run(gateway,['login',a,url,'test','A'],password+'\n')
  run(gateway,['login',b,url,'test','B'],password+'\n')
  const load=file=>JSON.parse(readFileSync(file,'utf8'))
  const project=join(dir,'project')
  mkdirSync(project)
  writeFileSync(join(project,'readme.txt'),'project file')
  run(gateway,['project',b,'demo',project])
  run(gateway,['grant',b,phone.id,'read,run,approve,files','demo'])
  run(gateway,['grant',b,tablet.id,'read,run,approve','demo'])
  if(browser) run(gateway,['grant',b,browser.id,'read,run,approve,files','demo'])
  run(gateway,['grant',b,load(a).id,'read,model','demo'])
  writeFileSync(join(dir,'models.json'),JSON.stringify({providers:[
    {id:'test',base_url:'http://127.0.0.1:'+upstream.address().port+'/v1',
     api_key:'test-upstream',models:[{id:'ok'}]}]}))
  run(gateway,['provider',b,'test',String(serve),'ok'])
  const B=load(b)
  assert(!JSON.stringify(B).includes('test-upstream'))
  run(gateway,['accept',a,B.id],B.peers[load(a).id].key+'\n')
  run(gateway,['consumer',a,B.id,String(local),String(visitor)])
  const A=load(a)
  const token=A.consumer.token
  for(const [path,cfg] of [[a,A],[b,B]]) {
    cfg.directOnly=direct
    cfg.relayOnly=!direct&&!process.argv.includes('--xtcp')
    cfg.stun=stunIp+':'+(direct?stun.address().port:1)
    writeFileSync(path,JSON.stringify(cfg))
  }
  let devices=[], states=[]
  remote=new Remote(url,phone,list=>devices=list,state=>states.push(state),()=>{})
  await until(()=>devices.some(d=>d.id===phone.id && d.epoch),'mobile client connection')
  const client=background(gateway,['run',a])
  let localOutput=''
  client.stdout.on('data',chunk=>localOutput+=chunk)
  if(desktop){
    assert.equal(ext,'.exe')
    writeFileSync(join(dir,'codex.cmd'),'@echo off\r\n"'+process.execPath+'" "'+join(import.meta.dirname,'fake-codex.mjs')+'" %*\r\n')
    const home=join(dir,'codex')
    mkdirSync(home)
    mkdirSync(join(home,'sessions'))
    for(const [id,cwd] of [['old',project],['private',dir]]){
      const rows=[
        {type:'session_meta',payload:{session_id:id,cwd,thread_source:'user',originator:'codev'}},
        {type:'response_item',payload:{type:'message',role:'user',content:[{type:'input_text',text:'hello'}]}}
      ]
      writeFileSync(join(home,'sessions','rollout-'+id+'.jsonl'),rows.map(row=>JSON.stringify(row)).join('\n')+'\n')
    }
    writeFileSync(join(dir,'opencode.json'),'{}')
    const env={...process.env,CODEV_CODEX_HOME:home,CODEV_TEMP_DIR:join(dir,'temp'),CODEV_DATA_DIR:dir,
      CODEV_OPENCODE_CONFIG:join(dir,'opencode.json'),AIPY_UI_OFFSCREEN:'1',USERPROFILE:dir,
      PATH:dir+';'+process.env.PATH}
    background(join(bin,'Codev.exe'),[],env)
  }else background(gateway,['run',b])
  try { await until(()=>devices.filter(d=>d.epoch).length===(browser?4:3),'online') }
  catch (error) {
    console.error('online devices', devices.filter(d=>d.epoch).map(d=>d.name),
                  'exit codes',children.map(c=>c.exitCode),
                  'gateway status',localOutput.split('\n').filter(l=>l.includes('"type":"status"')).slice(-1))
    throw error
  }
  assert(!devices.some(d=>d.id===other.id))
  let host=devices.find(d=>d.id===B.id)
  if (process.platform === 'win32') {
    assert.equal(host.platform,'windows')
    assert.equal(host.computerName.toUpperCase(),process.env.COMPUTERNAME.toUpperCase())
    assert.equal(host.name,'B')
  }
  assert.equal(clientPlatform({userAgent:'Mozilla/5.0 (Linux; Android 14)'}),'android')
  assert.equal(clientPlatform({userAgent:'Mozilla/5.0 (Macintosh)',maxTouchPoints:5}),'ios')
  if (browser) assert.equal(devices.find(d=>d.id===browser.id).platform,'android')
  const key=await pair(B.peers[phone.id].key)
  const box=await seal(key,remote.self,host,{test:true})
  await assert.rejects(openBox(key,host,remote.self,box))
  await assert.rejects(openBox(key,remote.self,{...host,epoch:nonce()},box))
  remote.select(host,key)
  const rpc=(method,args={})=>remote.rpc(method,{project:'demo',...args})
  assert.deepEqual((await rpc('project.list')).projects,['demo'])
  client.stdin.write(JSON.stringify({type:'client',peer:B.id,ticket:'native',method:'project.list',params:{}})+'\n')
  await until(()=>localOutput.includes('"projects":["demo"]'),'native client connection')
  assert.equal(await rpc('file.read',{path:'readme.txt'}),'project file')
  await assert.rejects(rpc('file.read',{path:'../remote.json'}))
  await assert.rejects(rpc('git.status'))
  await assert.rejects(rpc('session.list',{project:'other'}))
  console.log('PASS accounts, pairing, scope, file boundaries')
  const proxy='http://127.0.0.1:'+local+'/v1/'
  const headers={Authorization:'Bearer '+token,'Content-Type':'application/json'}
  assert.equal((await fetch(proxy+'models')).status,401)
  await until(async()=>(await fetch(proxy+'models',{headers})).ok,'embedded FRP transport')
  const models=await fetch(proxy+'models',{headers})
  assert.equal(models.status,200)
  assert.equal((await models.json()).data[0].id,'ok')
  const call=model=>fetch(proxy+'responses',{method:'POST',headers,body:JSON.stringify({model,stream:true})})
  assert.equal((await call('forbidden')).status,403)
  assert.equal(await (await call('ok')).text(),'data: 你好\n\ndata: [DONE]\n\n')
  console.log('PASS embedded frpc + frps, model restrictions, upstream authentication, SSE')
  if(desktop){
    assert.deepEqual((await rpc('session.list')).map(s=>s.id),['old'])
    assert.equal((await rpc('session.history',{session:'old'})).messages[0].text,'hello')
    await assert.rejects(rpc('session.history',{session:'private'}))
    await assert.rejects(rpc('turn.start',{session:'private',text:'deny'}))
    let peers=[], updates=[], deltas=[]
    collaborator=new Remote(url,tablet,list=>peers=list,state=>{
      if (state.base !== undefined) deltas.push(state)
      updates.push(mergeTurn(updates.at(-1),state))
    },()=>{})
    await until(()=>peers.some(d=>d.id===B.id && d.epoch),'tablet online')
    collaborator.select(host,await pair(B.peers[tablet.id].key))
    const rpc2=(method,args={})=>collaborator.rpc(method,{project:'demo',deltas:true,...args})
    await Promise.all([rpc('turn.subscribe'),rpc2('turn.subscribe')])
    const starts=await Promise.all([
      rpc('turn.start',{text:'testing',join:true,permissions:':danger-full-access'}),
      rpc2('turn.start',{text:'shared',join:true})])
    assert.equal(starts[0].run,starts[1].run)
    const runId=starts[0].run
    await until(()=>[states,updates].every(list=>list.at(-1)?.approval && list.at(-1)?.inputs[0]?.state==='accepted'),'shared start')
    const pending={run:runId,approval:states.at(-1).approval.key,allow:true}
    assert.deepEqual(states.at(-1).approval,updates.at(-1).approval)
    assert.equal(states.at(-1).interactive,true)
    const readOnly = (method,ticket,params) => client.stdin.write(JSON.stringify({
      type:'client',peer:B.id,ticket,method,params:{project:'demo',...params}})+'\n')
    const response = ticket => localOutput.split('\n').filter(l=>l.includes('"ticket":"'+ticket+'"'))
      .map(l=>JSON.parse(l))[0]
    readOnly('turn.subscribe','watch',{})
    readOnly('turn.interrupt','stop',{run:runId})
    readOnly('approval.respond','approve',pending)
    await until(()=>response('watch')?.result?.run===runId && response('stop')?.error && response('approve')?.error,'read-only scope')
    assert.equal(response('watch').result.approval,undefined)
    await assert.rejects(rpc2('turn.input',{run:'stale',text:'wrong turn'}))
    client.stdin.write(JSON.stringify({type:'client',peer:B.id,ticket:'read-only',method:'turn.input',
      params:{project:'demo',run:runId,text:'unauthorized'}})+'\n')
    await until(()=>localOutput.split('\n').some(l=>l.includes('read-only') && l.includes('"error"')),'read-only denied')
    await Promise.all([rpc('turn.input',{run:runId,text:'来自手机',sender:tablet.id}),
                       rpc2('turn.input',{run:runId,text:'来自平板',sender:phone.id})])
    await until(()=>[states,updates].every(list=>{
      const s=list.at(-1)
      return s.inputs.length===3 && s.inputs.every(i=>i.state==='accepted') &&
        s.text.includes('处理中…来自手机') && s.text.includes('处理中…来自平板')
    }),'two live clients')
    assert.deepEqual(states.at(-1).inputs,updates.at(-1).inputs)
    assert.equal(updates.at(-1).model,'fixture-model')
    assert.ok(deltas.some(d=>d.append.includes('处理中') && !('text' in d) && !('prompt' in d)))
    assert.equal(mergeTurn(null,deltas[0]),null)
    const shared=states.at(-1)
    assert.equal(shared.inputs.length,3)
    assert.ok(shared.phase && shared.status && !shared.finished)
    for (const field of ['sender','controller','requester','requestKey'])
      assert.ok(!(field in shared))
    assert.ok(shared.inputs.every(i=>!('sender' in i)))
    const decisions=await Promise.allSettled([rpc('approval.respond',pending),rpc2('approval.respond',pending)])
    assert.equal(decisions.filter(d=>d.status==='fulfilled' && d.value===true).length,1)
    assert.equal(decisions.filter(d=>d.status==='rejected').length,1)
    await until(()=>states.at(-1)?.finished && updates.at(-1)?.finished,'shared completion')
    for(const list of [states,updates]) {
      assert.ok(list.some(s=>!s.finished && s.text.includes('远程测试')))
      assert.match(list.at(-1).text,/远程测试 OK/)
    }
    console.log('PASS concurrent starts, ordered steer, anonymous messages, live deltas, single approval')
    await rpc('turn.start',{text:'testing',permissions:':danger-full-access'})
    await until(()=>states.at(-1)?.approval,'approval')
    const running=states.at(-1)
    remote.socket.close()
    await until(()=>remote.socket.readyState===3,'disconnect')
    devices=[]
    remote=new Remote(url,phone,list=>devices=list,state=>states.push(state),()=>{})
    await until(()=>devices.some(d=>d.id===B.id&&d.epoch),'reconnect')
    host=devices.find(d=>d.id===B.id)
    remote.select(host,key)
    assert.equal((await rpc('turn.subscribe')).run,running.run)
    await assert.rejects(rpc('turn.start',{text:'duplicate'}))
    const decision={run:running.run,approval:running.approval.key,allow:true}
    assert.equal(await rpc('approval.respond',decision),true)
    await assert.rejects(rpc('approval.respond',decision))
    await until(()=>states.at(-1)?.finished,'completion')
    assert.match(states.at(-1).text,/远程测试 OK/)
    const stopped=await rpc('turn.start',{text:'stop me',session:'old'})
    await until(()=>states.at(-1)?.run===stopped.run && states.at(-1)?.approval,'second turn')
    await rpc2('turn.interrupt',{run:stopped.run})
    await until(()=>states.at(-1)?.finished,'interruption')
    assert.equal(states.at(-1).status,'已停止')
    console.log('PASS actual Codev desktop, test Codex process, interactive approval, stream')
    if(browser) await browser.chat(B.id,B.peers[browser.id].key,rpc2)
  }
  run(server,['revoke',db,'test',A.id])
  await until(()=>!devices.some(d=>d.id===A.id),'revocation')
  assert.equal((await fetch(proxy+'models',{headers})).status,502)
  console.log('PASS revoke connected device')
  run(gateway,['revoke',a,B.id])
  assert(!load(a).peers[B.id])
  assert(!load(a).consumer)
  console.log('PASS remove local pairing and its model route')
} finally {
  await browser?.close()
  remote?.socket.close()
  collaborator?.socket.close()
  upstream.close()
  if(direct)stun.close()
  for(const p of children.reverse())p.kill()
  await delay(400)
  rmSync(dir,{recursive:true,force:true,maxRetries:3})
}
