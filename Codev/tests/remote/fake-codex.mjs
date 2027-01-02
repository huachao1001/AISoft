import {createInterface} from 'node:readline'
import {readFileSync} from 'node:fs'
const send = obj => console.log(JSON.stringify({jsonrpc:'2.0',...obj}))
const event = (method,params) => send({method,params})
let thread, count = 0
for await (const line of createInterface({input:process.stdin})) {
  const {id,method,params,result} = JSON.parse(line)
  if (method==='initialize') send({id,result:{userAgent:'test'}})
  if (method==='thread/start' || method==='thread/resume') {
    thread = params.threadId || 'fixture-thread'
    send({id,result:{thread:{id:thread},model:'fixture-model'}})
  }
  if (method==='turn/steer') {
    if (params.threadId!==thread || params.expectedTurnId!=='t1' || params.input[0].type!=='text') process.exit(5)
    const itemId = 'steer-' + ++count
    event('item/started',{item:{id:itemId,type:'agentMessage',text:''}})
    event('item/agentMessage/delta',{itemId,delta:'处理中…'+params.input[0].text})
    await new Promise(resolve=>setTimeout(resolve,140))
    send({id,result:{turnId:'t1'}})
  }
  if (method==='turn/start') {
    if (params.permissions!==':workspace' || params.approvalPolicy!=='on-request') process.exit(4)
    if (params.input[0].text==='继续对话') {
      const image = params.input.find(part=>part.type==='localImage')
      if (!image || readFileSync(image.path).subarray(0,8).toString('hex')!=='89504e470d0a1a0a') process.exit(6)
    }
    const turn = {id:'t1',status:'inProgress',items:[]}
    event('turn/started',{turn})
    send({id,result:{turn}})
    send({id:451,method:'item/commandExecution/requestApproval',params:{command:'fixture only',reason:'test'}})
  }
  if (id===451 && result?.decision==='accept') {
    event('item/started',{item:{id:'item',type:'agentMessage',text:''}})
    event('item/agentMessage/delta',{itemId:'item',delta:'远程测试'})
    await new Promise(resolve=>setTimeout(resolve,200))
    event('item/completed',{item:{id:'item',type:'agentMessage',text:'远程测试 OK'}})
    event('turn/completed',{turn:{id:'t1',status:'completed',items:[]}})
  }
  if (method==='turn/interrupt')
    event('turn/completed',{turn:{id:'t1',status:'interrupted',items:[]}})
}
