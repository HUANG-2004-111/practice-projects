#!/usr/bin/env node
'use strict';

// 在 Node VM 中运行实际网页脚本，通过 DOM、HTTP 和时钟模型验证客户端行为。
// 运行：node tools/test_web_chat.cjs
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { TextEncoder } = require('node:util');

const htmlPath = path.join(__dirname, '..', 'components', 'web_chat', 'assets', 'index.html');
const html = fs.readFileSync(htmlPath, 'utf8');
const script = html.match(/<script>([\s\S]*?)<\/script>/)?.[1];
assert.ok(script, '实际产品网页必须包含脚本');

class Element {
  constructor(tag = 'div') {
    this.tagName = tag.toUpperCase();
    this.children = [];
    this.parentNode = null;
    this.dataset = {};
    this.listeners = new Map();
    this.className = '';
    this.hidden = false;
    this.disabled = false;
    this.value = '';
    this._text = '';
    this.scrollTop = 0;
    this.clientHeight = 260;
    this.classList = {
      toggle: (name, force) => {
        const classes = new Set(this.className.split(/\s+/).filter(Boolean));
        const enable = force === undefined ? !classes.has(name) : Boolean(force);
        if (enable) classes.add(name); else classes.delete(name);
        this.className = [...classes].join(' ');
        return enable;
      },
      contains: name => this.className.split(/\s+/).includes(name),
    };
  }
  set textContent(value) {
    this._text = String(value);
    for (const child of this.children) child.parentNode = null;
    this.children = [];
  }
  get textContent() { return this._text + this.children.map(child => child.textContent).join(''); }
  // 禁止动态 HTML 写入，使不安全的渲染路径在测试中显式失败。
  set innerHTML(_) { throw new Error('动态内容不得通过 innerHTML 渲染'); }
  get firstChild() { return this.children[0] || null; }
  get scrollHeight() { return Math.max(this.clientHeight, this.children.filter(child => !child.hidden).length * 84); }
  appendChild(child) {
    if (child.parentNode) child.parentNode.removeChild(child);
    child.parentNode = this;
    this.children.push(child);
    return child;
  }
  removeChild(child) {
    const index = this.children.indexOf(child);
    assert.notEqual(index, -1, '只能移除已有子节点');
    this.children.splice(index, 1);
    child.parentNode = null;
    return child;
  }
  remove() { if (this.parentNode) this.parentNode.removeChild(this); }
  querySelectorAll(selector) {
    assert.ok(selector.startsWith('.'), '测试 DOM 只接受实际网页使用的 class 查询');
    const className = selector.slice(1), result = [];
    function visit(node) {
      for (const child of node.children) {
        if (child.classList.contains(className)) result.push(child);
        visit(child);
      }
    }
    visit(this);
    return result;
  }
  addEventListener(type, listener) {
    const list = this.listeners.get(type) || [];
    list.push(listener); this.listeners.set(type, list);
  }
  async dispatch(type, fields = {}) {
    const event = { type, defaultPrevented: false, preventDefault() { this.defaultPrevented = true; }, ...fields };
    for (const listener of this.listeners.get(type) || []) await listener(event);
    return event;
  }
  click() {
    if (this.disabled) return;
    this.lastClick = this.dispatch('click');
    if (this.onClick) this.lastClick = this.onClick();
  }
}

class MessageServer {
  constructor(capacity = 32) {
    this.capacity = capacity;
    this.history = [];
    this.pending = [];
    this.nextId = 1;
    this.uptime = 100;
    this.requests = [];
    this.failNextGet = false;
    this.failNextPost = '';
    this.holdNextGet = false;
    this.held = null;
    this.activeGets = 0;
    this.maxActiveGets = 0;
  }
  response(status, body) { return { ok: status >= 200 && status < 300, status, json: async () => structuredClone(body) }; }
  get latestId() { return this.history.at(-1)?.id || 0; }
  async fetch(url, options = {}) {
    const method = options.method || 'GET';
    this.requests.push({ url, method, body: options.body ? JSON.parse(options.body) : null });
    if (method === 'POST') {
      const { name, text, peer } = JSON.parse(options.body);
      const failure = this.failNextPost; this.failNextPost = '';
      if (failure === 'before') throw new Error('网络已断开');
      if (Buffer.byteLength(name) > 20 || Buffer.byteLength(text) > 160) return this.response(400, { error: '消息超长' });
      const id = this.nextId++;
      this.pending.push({ id, source: 'WiFi', name, text, peer, uptime_ms: this.uptime * 1000 });
      if (failure === 'after') throw new Error('响应丢失');
      return this.response(202, { id, accepted: true });
    }
    this.activeGets++;
    this.maxActiveGets = Math.max(this.maxActiveGets, this.activeGets);
    try {
      if (this.failNextGet) { this.failNextGet = false; throw new Error('网络已断开'); }
      if (this.holdNextGet) {
        this.holdNextGet = false;
        await new Promise((resolve, reject) => {
          this.held = { resolve, reject };
          options.signal?.addEventListener('abort', () => reject(new Error('请求超时')), { once: true });
        });
      }
      const after = Number(new URL(url, 'http://192.168.4.1').searchParams.get('after'));
      const oldest = this.history[0]?.id || 0;
      return this.response(200, {
        messages: this.history.filter(message => message.id > after),
        oldest_id: oldest, latest_id: this.latestId,
        gap: after > 0 && oldest > after + 1,
        uptime_seconds: this.uptime, wifi_clients: 2, ble_clients: 1,
      });
    } finally { this.activeGets--; }
  }
  flush() {
    this.history.push(...this.pending.splice(0));
    if (this.history.length > this.capacity) this.history.splice(0, this.history.length - this.capacity);
  }
  add(source, name, text, peer = 0) {
    this.pending.push({ id: this.nextId++, source, name, text, peer, uptime_ms: this.uptime * 1000 });
    this.flush();
  }
  restart() { this.history = []; this.pending = []; this.nextId = 1; this.uptime = 0; }
}

let clientId = 100;
function createClient(server, { storage = new Map() } = {}) {
  const elements = new Map();
  for (const match of html.matchAll(/<([a-z][\w-]*)\b[^>]*\bid="([^"]+)"[^>]*>/gi)) {
    const element = new Element(match[1]);
    const className = match[0].match(/\bclass="([^"]+)"/);
    if (className) element.className = className[1];
    element.hidden = /\shidden(?:\s|>)/.test(match[0]);
    elements.set('#' + match[2], element);
  }
  elements.get('#messages').appendChild(elements.get('#empty'));
  const document = new Element('document'); document.hidden = false;
  document.querySelector = selector => {
    assert.ok(elements.has(selector), '页面引用的 ID 必须存在于实际 HTML：' + selector);
    return elements.get(selector);
  };
  document.createElement = tag => new Element(tag);
  const timers = new Map(); let nextTimer = 1;
  const window = new Element('window');
  const randomId = ++clientId;
  window.crypto = { getRandomValues: array => { array[0] = randomId; return array; } };
  const context = vm.createContext({
    document, window, navigator: { userAgent: 'Test Android Mobile' }, TextEncoder,
    AbortController, Uint32Array, console, fetch: server.fetch.bind(server),
    sessionStorage: { getItem: key => storage.get(key) ?? null, setItem: (key, value) => storage.set(key, value) },
    setTimeout: (fn, delay) => { const id = nextTimer++; timers.set(id, { fn, delay }); return id; },
    clearTimeout: id => timers.delete(id),
  });
  const evaluate = code => vm.runInContext(code, context, { filename: htmlPath });
  evaluate(script);
  const get = selector => document.querySelector(selector);
  get('#send').onClick = () => get('#form').dispatch('submit');
  return {
    server, context, document, window, timers, storage, get, evaluate,
    async ready() { for (let i = 0; i < 12; i++) await Promise.resolve(); assert.equal(evaluate('polling'), false); },
    async poll() { await evaluate('poll()'); },
    setInput(name, message) { get('#name').value = name; get('#message').value = message; evaluate('updateForm()'); },
    async submit() { await get('#form').dispatch('submit'); },
    cards() { return get('#messages').querySelectorAll('.message'); },
    visibleText() { return this.cards().map(card => card.textContent).join('\n'); },
    fireTimer(delay) {
      const entry = [...timers.entries()].find(([, timer]) => timer.delay === delay);
      assert.ok(entry, '应存在 ' + delay + 'ms 定时器');
      timers.delete(entry[0]); return entry[1].fn();
    },
  };
}

const tests = [];
const test = (name, run) => tests.push({ name, run });

test('两个独立客户端经服务器收发、回显并区分自己，提交确认不冒充已读', async () => {
  const server = new MessageServer(), a = createClient(server), b = createClient(server);
  await Promise.all([a.ready(), b.ready()]);
  assert.notEqual(a.evaluate('peer'), b.evaluate('peer'));
  a.setInput('手机甲', '你好，手机乙'); await a.submit();
  assert.equal(a.get('#message').value, '');
  assert.match(a.get('#feedback').textContent, /已交给 ESP32.*不表示其他设备已读/);
  assert.equal(a.cards().length, 0, '只有排队确认时还不伪造历史消息');
  server.flush(); await a.poll(); await b.poll();
  assert.match(b.visibleText(), /手机甲.*你好，手机乙/s);
  assert.equal(a.cards()[0].classList.contains('mine'), true);
  assert.equal(b.cards()[0].classList.contains('mine'), false);
  b.setInput('手机乙', '回复甲'); await b.submit(); server.flush();
  await a.poll(); await b.poll();
  assert.equal(a.cards().length, 2); assert.equal(b.cards().length, 2);
  assert.match(a.visibleText(), /回复甲/);
  assert.equal(a.get('#wifi-count').textContent, '2'); assert.equal(a.get('#ble-count').textContent, '1');
});

test('中文消息按 UTF-8 字节限制：160 可发、161 不发；昵称 20/21 边界', async () => {
  const server = new MessageServer(), client = createClient(server); await client.ready();
  const valid = '中'.repeat(53) + 'a'; assert.equal(Buffer.byteLength(valid), 160);
  client.setInput('中'.repeat(6) + 'ab', valid);
  assert.equal(client.get('#send').disabled, false);
  assert.equal(client.get('#message-count').textContent, '160 / 160 字节');
  await client.submit(); assert.equal(server.pending.length, 1);
  client.setInput('手机', valid + 'b');
  assert.equal(client.get('#send').disabled, true);
  await client.submit(); assert.equal(server.pending.length, 1, '超长内容不能产生 POST');
  client.setInput('中'.repeat(7), 'test'); assert.equal(client.get('#send').disabled, true);
  assert.equal(client.get('#name-count').classList.contains('over'), true);
  client.setInput('手机', '   \n'); assert.equal(client.get('#send').disabled, true);
  client.setInput('手机', 'a\0b'); assert.equal(client.get('#send').disabled, true);
});

test('响应丢失保留原文、提示可能重复，并且不会自动重发', async () => {
  const server = new MessageServer(), client = createClient(server); await client.ready();
  server.failNextPost = 'after'; client.setInput('甲', '尚未确认的消息'); await client.submit();
  assert.equal(client.get('#message').value, '尚未确认的消息');
  assert.match(client.get('#feedback').textContent, /没有收到提交确认.*再次发送可能产生重复/);
  assert.equal(client.get('#send').disabled, false);
  assert.equal(server.requests.filter(request => request.method === 'POST').length, 1);
  server.flush(); await client.poll(); await client.poll();
  assert.equal(client.cards().length, 1);
  assert.equal(server.requests.filter(request => request.method === 'POST').length, 1);
});

test('断线后保留历史，恢复后补收新消息并显示重连状态', async () => {
  const server = new MessageServer(); server.add('BLE', '蓝牙', '第一条');
  const client = createClient(server); await client.ready();
  server.failNextGet = true; await client.poll();
  assert.equal(client.cards().length, 1); assert.match(client.get('#connection-text').textContent, /自动重试/);
  server.add('USB', '电脑', '离线期间的消息'); await client.poll();
  assert.equal(client.cards().length, 2); assert.match(client.get('#connection-text').textContent, /已重新连接/);
});

test('ESP32 重启后清空旧记录并从新 cursor 继续收消息', async () => {
  const server = new MessageServer(); server.add('WiFi', '甲', '重启前');
  const client = createClient(server); await client.ready(); assert.equal(client.evaluate('after'), 1);
  server.restart(); await client.poll();
  assert.equal(client.evaluate('after'), 0); assert.equal(client.cards().length, 0);
  assert.match(client.get('#notice').textContent, /ESP32 已重启/);
  assert.equal(client.get('#empty').hidden, false);
  server.uptime = 2; server.add('BLE', '蓝牙', '重启后'); await client.poll();
  assert.equal(client.cards().length, 1); assert.match(client.visibleText(), /重启后/);
  assert.doesNotMatch(client.visibleText(), /重启前/);
  assert.ok(server.requests.some(request => request.url === '/api/messages?after=0'));
});

test('即使新 ID 已追上旧 cursor，运行时间回退仍能识别重启', async () => {
  const server = new MessageServer(); server.add('WiFi', '甲', '旧消息');
  const client = createClient(server); await client.ready();
  server.restart(); server.uptime = 1;
  server.add('BLE', '蓝牙', '新一'); server.add('BLE', '蓝牙', '新二');
  await client.poll(); assert.match(client.get('#notice').textContent, /ESP32 已重启/);
  await client.poll();
  assert.doesNotMatch(client.visibleText(), /旧消息/); assert.match(client.visibleText(), /新一/); assert.match(client.visibleText(), /新二/);
});

test('环形历史覆盖时提示 gap，按 ID 去重并继续追到最新消息', async () => {
  const server = new MessageServer(3); server.add('WiFi', '甲', '第一条');
  const client = createClient(server); await client.ready();
  for (let i = 2; i <= 6; i++) server.add('BLE', '蓝牙', '消息' + i);
  await client.poll();
  assert.match(client.get('#notice').textContent, /较早的部分记录已经被覆盖/);
  assert.equal(client.evaluate('after'), 6);
  assert.deepEqual(client.cards().map(card => Number(card.dataset.id)), [1, 4, 5, 6]);
  await client.poll(); assert.equal(client.cards().length, 4, '重复轮询不能重复渲染');
});

test('恶意昵称与消息只作为文本显示，不创建脚本或图片节点', async () => {
  const server = new MessageServer();
  const payload = '<img src=x onerror="globalThis.pwned=1"><script>globalThis.pwned=2</script>';
  server.add('BLE', '<svg onload=evil()>', payload);
  const client = createClient(server); await client.ready();
  assert.ok(client.visibleText().includes(payload));
  assert.equal(client.evaluate('globalThis.pwned'), undefined);
  function visit(node) {
    assert.ok(!['SCRIPT', 'IMG', 'SVG'].includes(node.tagName));
    node.children.forEach(visit);
  }
  visit(client.get('#messages'));
});

test('DOM 最多保留 100 条，查看旧消息时不会强制滚到最新', async () => {
  const server = new MessageServer(200), client = createClient(server); await client.ready();
  for (let i = 0; i < 110; i++) server.add('USB', '电脑', String(i));
  await client.poll(); assert.equal(client.cards().length, 100);
  assert.equal(client.cards()[0].dataset.id, '11');
  client.get('#messages').scrollTop = 0;
  server.add('BLE', '蓝牙', '新消息'); await client.poll();
  assert.equal(client.get('#messages').scrollTop, 0);
  assert.equal(client.get('#new-messages').hidden, false);
  await client.get('#new-messages').dispatch('click');
  assert.equal(client.get('#new-messages').hidden, true);
  assert.equal(client.get('#messages').scrollTop, client.get('#messages').scrollHeight);
});

test('轮询不重叠，前后台间隔不同，请求超时可以恢复', async () => {
  const server = new MessageServer(), client = createClient(server); await client.ready();
  assert.ok([...client.timers.values()].some(timer => timer.delay === 800));
  client.document.hidden = true; await client.poll();
  assert.ok([...client.timers.values()].some(timer => timer.delay === 2500));
  server.holdNextGet = true;
  const pending = client.poll();
  for (let i = 0; i < 4; i++) await Promise.resolve();
  const count = server.requests.length;
  await client.poll(); assert.equal(server.requests.length, count, '已有请求时不得再发并行 GET');
  assert.equal(server.maxActiveGets, 1);
  client.fireTimer(7000); await pending;
  assert.match(client.get('#connection-text').textContent, /自动重试/);
  assert.equal(client.evaluate('polling'), false);
  client.document.hidden = false; await client.poll();
  assert.match(client.get('#connection-text').textContent, /已重新连接/);
});

test('同一会话昵称和 peer 可以恢复，存储不可用时仍可工作', async () => {
  const server = new MessageServer(), storage = new Map(), a = createClient(server, { storage }); await a.ready();
  a.setInput('我的电脑', '保存名字'); await a.submit();
  const b = createClient(server, { storage }); await b.ready();
  assert.equal(b.evaluate('peer'), a.evaluate('peer')); assert.equal(b.get('#name').value, '我的电脑');
  const blocked = { get() { throw new Error('storage blocked'); }, set() { throw new Error('storage blocked'); } };
  const c = createClient(server, { storage: blocked }); await c.ready();
  c.setInput('甲', '仍可发送'); await c.submit();
  assert.match(c.get('#feedback').textContent, /已交给 ESP32/);
});

(async () => {
  let passed = 0;
  for (const { name, run } of tests) {
    try { await run(); passed++; console.log('PASS ' + name); }
    catch (error) { console.error('FAIL ' + name); console.error(error.stack); process.exitCode = 1; }
  }
  console.log('\n' + passed + '/' + tests.length + ' 网页行为测试通过');
  console.log('验证范围：执行真实 index.html 脚本；模拟 DOM、HTTP、时间和两个独立浏览器会话。');
  console.log('不包含：真实浏览器布局、无线链路和 ESP32 硬件验证。');
})();
