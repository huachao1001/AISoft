import assert from 'node:assert/strict'
import { createRequire } from 'node:module'

// Optional UI regression test. Use an isolated browser context and the same
// ephemeral server and fake Codex as the transport test.
export async function mobile(url,password) {
  const { chromium } = createRequire(import.meta.url)('playwright-core')
  const browser = await chromium.launch({channel: process.env.CODEV_BROWSER || 'chrome'})
  try {
    const page = await browser.newPage({
      viewport:{width:390,height:844}, isMobile:true, hasTouch:true, locale:'zh-CN',
      userAgent:'Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 Chrome/131.0.0.0 Mobile Safari/537.36'
    })
    page.setDefaultTimeout(18000)
    const errors = []
    page.on('pageerror',error => errors.push(error.message))
    await page.goto(url)
    await page.fill('[name=user]','test')
    await page.fill('[name=password]',password)
    await page.tap('#loginForm button')
    await page.locator('#network',{hasText:'已登录'}).waitFor()
    const id = await page.textContent('#copy')
    assert.match(id,/^[a-f0-9]{32}$/)
    async function chat(host,key,peer) {
      await page.selectOption('#devices',host)
      await page.fill('#key',key)
      await page.tap('#pairForm button')
      await page.locator('#messages',{hasText:'hello'}).waitFor()
      assert.equal(await page.isVisible('#approval'),false)
      assert.equal(await page.isEnabled('#send'),true)
      async function pasteScreenshot() {
        await page.locator('#prompt').evaluate(async input => {
          const canvas = document.createElement('canvas')
          canvas.width = 180
          canvas.height = 110
          const ctx = canvas.getContext('2d')
          ctx.fillStyle = '#1188ff'
          ctx.fillRect(0,0,180,110)
          const data = new DataTransfer()
          const png = await new Promise(resolve => canvas.toBlob(resolve))
          data.items.add(new File([png],'clipboard.png',{type:'image/png'}))
          data.setData('text/plain','unwanted link')
          input.dispatchEvent(new ClipboardEvent('paste',{clipboardData:data,bubbles:true,cancelable:true}))
        })
        const thumbnail = page.locator('#attachments canvas')
        await thumbnail.waitFor()
        assert.deepEqual(await thumbnail.evaluate(c=>[...c.getContext('2d').getImageData(5,5,1,1).data]),[17,136,255,255])
      }
      await pasteScreenshot()
      await page.tap('#attachments canvas')
      await page.locator('#photoDialog canvas').waitFor()
      await page.tap('#closePhoto')
      await page.tap('#attachments button:last-child')
      assert.equal(await page.locator('#attachments canvas').count(),0)
      for(const prompt of ['第一轮','继续对话']) {
        await page.fill('#prompt',prompt)
        if (prompt === '继续对话') await pasteScreenshot()
        await page.tap('#send')
        await page.locator('#details',{hasText:'fixture only'}).waitFor()
        await page.locator('#attachments canvas').waitFor({state:'detached'})
        if (prompt === '继续对话') await page.locator('#live .user',{hasText:'[clipboard.png] 继续对话'}).waitFor()
        if (prompt === '第一轮') {
          await page.locator('#progress',{hasText:'等待审批'}).waitFor()
          const {run} = await peer('turn.subscribe')
          await peer('turn.input',{run,text:'旁端指令'})
          await page.locator('#live',{hasText:'处理中…旁端指令'}).waitFor()
          assert.equal(await page.isVisible('#stop'),true)
          assert.equal(await page.textContent('#send'),'发送 ↑')
          assert.equal(await page.locator('#control,#handoff').count(),0)
          await page.fill('#prompt','手机补充')
          await page.tap('#send')
          await page.locator('#live',{hasText:'处理中…手机补充'}).waitFor()
          await page.locator('#live .user',{hasText:/^手机补充$/}).waitFor()
          assert.deepEqual(await page.locator('#live .user').allTextContents(),['第一轮','旁端指令','手机补充'])
          const timeline = await page.locator('#live article').allTextContents()
          assert.deepEqual(timeline.map(t=>t.trim()),['第一轮','旁端指令','处理中…旁端指令','手机补充','处理中…手机补充'])
          assert.equal(await page.isVisible('#approval'),true)
        }
        await page.tap('#allow')
        await page.locator('#live',{hasText:'远程测试 OK'}).waitFor()
        await page.waitForSelector('#stop',{state:'hidden'})
        await page.waitForSelector('#send:enabled')
      }
      assert.match(await page.textContent('#feed'),/第一轮.*远程测试 OK.*继续对话.*远程测试 OK/s)
      await page.tap('#menu')
      assert.equal(await page.isVisible('#git'),false)
      await page.tap('#resume')
      assert.match(await page.textContent('#feed'),/第一轮.*继续对话/s)
      await page.tap('#menu')
      await page.tap('#files')
      await page.getByText('readme.txt',{exact:true}).tap()
      await page.locator('#entries',{hasText:'project file'}).waitFor()
      await page.tap('#close')
      await page.tap('#logout')
      await page.waitForSelector('#loginForm')
      assert.deepEqual(errors,[])
      console.log('PASS mobile login, pairing, shared chat, two turns, approvals, files, logout')
    }
    return {id,chat,close:()=>browser.close()}
  } catch(error) {
    await browser.close()
    throw error
  }
}
