// Keep original Files on this device until the user explicitly sends a turn.
const maximum = 1536 * 1024
const $ = id => document.getElementById(id)

async function readEntry(entry, budget, depth = 0) {
  if (++budget.count > 128 || depth > 12) throw Error('附件最多 128 项，文件夹最多 12 层')
  if (entry.isDirectory) {
    const reader = entry.createReader(), children = []
    for (;;) {
      const batch = await new Promise((resolve,reject) => reader.readEntries(resolve,reject))
      if (!batch.length) break
      for (const child of batch) {
        if (!child.name.startsWith('.')) children.push(await readEntry(child,budget,depth+1))
      }
    }
    return {name:entry.name, children}
  }
  const file = entry instanceof File ? entry : await new Promise((resolve,reject) => entry.file(resolve,reject))
  budget.bytes += file.size
  if (budget.bytes > maximum) throw Error('远程附件合计不能超过 1.5 MB')
  return {name:file.name || 'image.png', file}
}

async function pack({name, file, children}) {
  if (children) return [name, await Promise.all(children.map(pack))]
  const data = await new Promise((resolve,reject) => {
    const reader = new FileReader()
    reader.onload = () => resolve(reader.result)
    reader.onerror = () => reject(Error('文件无法读取，请重新添加'))
    reader.readAsDataURL(file)
  })
  return [name, data.slice(data.indexOf(',')+1)]
}

async function draw(canvas, file, edge) {
  const image = await createImageBitmap(file)
  try {
    const scale = Math.min(1, edge / Math.max(image.width,image.height))
    canvas.width = Math.max(1,Math.round(image.width * scale))
    canvas.height = Math.max(1,Math.round(image.height * scale))
    canvas.getContext('2d').drawImage(image,0,0,canvas.width,canvas.height)
  } finally { image.close() }
}

export function attachmentStrip(show, enabled) {
  const form = $('composer'), strip = $('attachments'), picker = $('picker')
  let items = [], generation = 0, reading = false
  function render() {
    strip.replaceChildren()
    for (const item of items) {
      const card = document.createElement('div')
      card.title = item.name
      if (item.thumb) {
        const preview = document.createElement('button')
        preview.type = 'button'
        preview.ariaLabel = '查看 ' + item.name
        preview.append(item.thumb)
        preview.onclick = async () => {
          const canvas = document.createElement('canvas')
          try {
            await draw(canvas,item.file,4096)
            if (!items.includes(item)) return
            $('photo').replaceChildren(canvas)
            $('photoDialog').showModal()
          } catch { show('无法打开原图') }
        }
        card.append(preview)
      } else {
        const name = document.createElement('span')
        name.textContent = (item.children ? '文件夹 · ' : '') + item.name
        card.append(name)
      }
      const remove = document.createElement('button')
      remove.type = 'button'
      remove.ariaLabel = '移除 ' + item.name
      remove.textContent = '×'
      remove.onclick = () => {
        if (!enabled() || reading) return
        items = items.filter(other => other !== item)
        render()
      }
      card.append(remove)
      strip.append(card)
    }
    strip.scrollLeft = strip.scrollWidth
    $('copyHint').hidden = !items.length
  }
  async function add(entries) {
    if (!enabled() || !entries.length) return
    if (reading) return show('正在读取附件，请稍候')
    if (items.length + entries.length > 32) return show('每条消息最多添加 32 个附件')
    const rev = generation, pending = []
    const budget = items.reduce((sum, item) => ({
      bytes:sum.bytes+item.bytes, count:sum.count+item.count
    }),{bytes:0,count:0})
    reading = true
    try {
      for (const entry of entries) {
        const {bytes,count} = budget
        const item = await readEntry(entry,budget)
        if (item.file && /\.(png|jpe?g|webp|gif|bmp)$/i.test(item.name)) {
          item.thumb = document.createElement('canvas')
          await draw(item.thumb,item.file,320)
        }
        if (rev !== generation) return
        pending.push({...item,bytes:budget.bytes-bytes,count:budget.count-count})
      }
      items.push(...pending)
      render()
    } catch (error) {
      if (rev === generation) show(error.message || '请检查文件能否读取')
    } finally {
      if (rev === generation) reading = false
    }
  }
  $('attach').onclick = () => { if (enabled()) picker.click() }
  picker.onchange = () => { add([...picker.files]); picker.value = '' }
  form.onpaste = event => {
    const files = [...event.clipboardData.files]
    if (files.length) {
      event.preventDefault()
      add(files)
    }
  }
  form.ondragover = event => {
    if (event.dataTransfer.types.includes('Files')) event.preventDefault()
  }
  form.ondrop = event => {
    if (!event.dataTransfer.types.includes('Files')) return
    event.preventDefault()
    const entries = [...event.dataTransfer.items].filter(item => item.kind === 'file')
      .map(item => item.webkitGetAsEntry?.() || item.getAsFile())
    add(entries.length ? entries : [...event.dataTransfer.files])
  }
  $('closePhoto').onclick = () => $('photoDialog').close()
  $('photoDialog').onclose = () => $('photo').replaceChildren()
  return {
    get busy() { return reading },
    get count() { return items.length },
    pack() { return Promise.all(items.map(pack)) },
    clear() {
      generation++
      items = []
      reading = false
      $('photoDialog').close()
      render()
    }
  }
}
