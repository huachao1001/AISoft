import assert from 'node:assert/strict'
import {mkdirSync,readFileSync,writeFileSync} from 'node:fs'
import {join} from 'node:path'
import {createServer} from 'node:http'
import {createInterface} from 'node:readline'
import {setTimeout as delay} from 'node:timers/promises'

// Three isolated desktops, distinct mock credentials, identical model names.
// Exercise the same pairing, catalog and configuration commands as the UI.
export async function modelSharing({gateway,run,background,dir,url,password,until,direct,stun}) {
  const clients = {}, calls = []
  const mock = createServer(async (req,res) => {
    let body=''
    for await(const chunk of req) body+=chunk
    const source=req.url.split('/')[1]
    assert.equal(req.headers.authorization,'Bearer test-key-'+source)
    assert.equal(JSON.parse(body).model,'shared')
    calls.push(source)
    res.writeHead(200,{'Content-Type':'text/event-stream'})
    res.write('data: '+source+'\n\n')
    await delay(100)
    res.end('data: [DONE]\n\n')
  })
  const load=c=>JSON.parse(readFileSync(c.path,'utf8'))
  const cmd=(op,c,...args)=>run(gateway,[op,c.path,...args])
  function connect(c){
    c.proc=background(gateway,['run',c.path])
    c.replies={}
    c.status={}
    createInterface({input:c.proc.stdout}).on('line',line=>{
      const frame=JSON.parse(line)
      if(frame.type==='status')c.status=frame
      if(frame.type==='response')c.replies[frame.ticket]=frame
    })
  }
  const routes=[['A','B'],['A','C'],['B','A'],['C','B']]
  const configure=c=>run(gateway,['model-access',c.path,c.peer],JSON.stringify(c.selection)+'\n')
  async function stop(){
    for(const c of Object.values(clients))if(c.proc?.exitCode===null)c.proc.kill()
    await delay(500)
  }
  async function online(){
    await until(()=>Object.values(clients).every(c=>c.status.online &&
      c.status.devices.filter(d=>d.epoch && d.paired).length===2),'all model peers online')
  }
  try {
    await new Promise(resolve=>mock.listen(0,'127.0.0.1',resolve))
    for(const label of ['A','B','C']){
      const home=join(dir,'client-'+label)
      mkdirSync(home)
      const path=join(home,'remote.json')
      run(gateway,['login',path,url,'other',label],password+'\n')
      const c=clients[label]={path,label,choices:{}}
      const cfg=load(c)
      c.id=cfg.id
      cfg.directOnly=direct
      cfg.relayOnly=!direct
      cfg.stun=stun
      writeFileSync(path,JSON.stringify(cfg))
      const providers=['main','second'].map(id=>({
        id,name:id,base_url:'http://127.0.0.1:'+mock.address().port+'/'+label+id+'/v1',
        api_key:'test-key-'+label+id,models:[{id:'shared',context:64000},{id:'private'}]
      }))
      writeFileSync(join(home,'models.json'),JSON.stringify({providers}))
    }
    for(const [x,y] of [['A','B'],['A','C'],['B','C']]){
      const a=clients[x],b=clients[y]
      const key=cmd('pair',a,b.id)
      run(gateway,['accept',b.path,a.id],key)
      for(const [owner,peer] of [[a,b],[b,a]]){
        const shares={}
        if(routes.some(([to,from])=>from===owner.label&&to===peer.label))shares.main=['shared']
        if(x==='A'&&owner.label==='B')shares.second=['shared']
        const selection=owner.choices[peer.id]={shares,imports:{}}
        configure({...owner,peer:peer.id,selection})
        assert(!readFileSync(owner.path,'utf8').includes('test-key-'))
      }
    }
    for(const c of Object.values(clients))connect(c)
    await online()
    const rpc=async(c,p,method)=>{
      const ticket=p.id+method
      c.proc.stdin.write(JSON.stringify({type:'client',ticket,peer:p.id,method,params:{}})+'\n')
      await until(()=>c.replies[ticket],method)
      return c.replies[ticket]
    }
    assert((await rpc(clients.A,clients.B,'project.list')).error)
    assert.deepEqual((await rpc(clients.B,clients.C,'model.catalog')).result,[])
    for(const [x,y] of routes){
      const a=clients[x],b=clients[y]
      const list=(await rpc(a,b,'model.catalog')).result
      assert.equal(list.length,x==='A'&&y==='B'?2:1)
      for(const src of list){
        assert.deepEqual(Object.keys(src).sort(),['contexts','id','models','name','wire'])
        assert.deepEqual(src.contexts,{shared:64000})
        assert.deepEqual(src.models,['shared'])
        a.choices[b.id].imports[src.id]=src.models
      }
    }
    await stop()
    for(const c of Object.values(clients)){
      for(const [peer,selection] of Object.entries(c.choices))configure({...c,peer,selection})
      connect(c)
    }
    await online()
    const sources=[]
    for(const [x,y] of routes){
      const a=clients[x],b=clients[y]
      const access=a.status.modelAccess[b.id]
      for(const token of Object.values(access.tokens)){
        const base='http://127.0.0.1:'+access.port+'/v1/'
        const headers={authorization:'Bearer '+token,'content-type':'application/json'}
        const request=(model='shared')=>fetch(base+'responses',{headers,method:'POST',
          body:JSON.stringify({model,stream:true}),signal:AbortSignal.timeout(12000)})
        sources.push({request,base,headers})
      }
    }
    assert.equal(sources.length,5)
    await Promise.all(sources.map(async({base,headers})=>{
      assert.equal((await fetch(base+'models')).status,401)
      await until(async()=>(await fetch(base+'models',{headers,signal:AbortSignal.timeout(3500)})).ok,'model tunnel')
    }))
    await Promise.all(sources.map(async({request})=>{
      assert.equal((await request('private')).status,403)
      const result=await request()
      assert.equal(result.status,200)
      assert.match(await result.text(),/data: \[DONE\]/)
    }))
    assert.deepEqual(calls.sort(),['Amain','Bmain','Bmain','Bsecond','Cmain'])
    cmd('revoke',clients.B,clients.A.id)
    await until(()=>clients.B.proc.exitCode===42,'revoke reload')
    connect(clients.B)
    await until(()=>clients.B.status.online,'reconnected')
    assert.equal((await sources[0].request()).status,502)
    assert.equal(calls.length,5)
    console.log('PASS multi-source chat APIs, A <-> B, A -> C, C -> B, per-device grants, revoke',direct?'XTCP':'STCP')
  } finally {
    await stop()
    mock.close()
  }
}
