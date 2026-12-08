/*
 * MatrixOS Web: the browser that page scripts see.
 *
 * document, window, elements, events, timers, fetch, XMLHttpRequest,
 * localStorage, URL... built on the native document functions (__mx) in
 * webdom.c. Runs once per page, before the page's own scripts.
 */
(function () {
'use strict';
const M = globalThis.__mx;
delete globalThis.__mx;
const G = globalThis;

/* ---------------- URLs ---------------- */

function parseURL(s) {
    const m = /^([a-zA-Z][a-zA-Z0-9+.-]*:)(?:\/\/(?:([^:@\/?#]*)(?::([^@\/?#]*))?@)?([^:\/?#]*)(?::(\d*))?)?([^?#]*)(\?[^#]*)?(#.*)?$/.exec(s);
    if (!m) return null;
    return { protocol: m[1].toLowerCase(), username: m[2] || '', password: m[3] || '',
             hostname: (m[4] || '').toLowerCase(), port: m[5] || '', pathname: m[6] || '',
             search: m[7] && m[7] !== '?' ? m[7] : '', hash: m[8] && m[8] !== '#' ? m[8] : '',
             special: m[4] !== undefined };
}

function normalizePath(p) {
    const out = [];
    const parts = p.split('/');
    for (let i = 0; i < parts.length; i++) {
        const s = parts[i];
        if (s === '..') { if (out.length > 1) out.pop(); if (i === parts.length - 1) out.push(''); }
        else if (s === '.') { if (i === parts.length - 1) out.push(''); }
        else out.push(s);
    }
    let r = out.join('/');
    if (r[0] !== '/') r = '/' + r;
    return r;
}

function resolveURL(href, base) {
    href = String(href).trim();
    if (/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(href)) return href;
    const b = parseURL(base);
    if (!b) return href;
    const origin = b.protocol + (b.special ? '//' + b.hostname + (b.port ? ':' + b.port : '') : '');
    if (href.startsWith('//')) return b.protocol + href;
    if (href === '') return base.replace(/#.*$/, '');
    if (href[0] === '#') return base.replace(/#.*$/, '') + href;
    if (href[0] === '?') return origin + b.pathname + href;
    if (href[0] === '/') {
        const m = /^([^?#]*)(.*)$/.exec(href);
        return origin + normalizePath(m[1]) + m[2];
    }
    const dir = b.pathname.replace(/[^\/]*$/, '');
    const m = /^([^?#]*)(.*)$/.exec(href);
    return origin + normalizePath(dir + m[1]) + m[2];
}

class URLSearchParams {
    constructor(init) {
        this._list = [];
        if (init == null) return;
        if (typeof init === 'string') {
            const s = init[0] === '?' ? init.slice(1) : init;
            for (const part of s.split('&')) {
                if (!part) continue;
                const i = part.indexOf('=');
                const dec = x => { try { return decodeURIComponent(x.replace(/\+/g, ' ')); } catch (e) { return x; } };
                this._list.push(i < 0 ? [dec(part), ''] : [dec(part.slice(0, i)), dec(part.slice(i + 1))]);
            }
        } else if (Array.isArray(init)) {
            for (const [k, v] of init) this._list.push([String(k), String(v)]);
        } else if (typeof init === 'object') {
            for (const k of Object.keys(init)) this._list.push([k, String(init[k])]);
        }
    }
    _changed() { if (this._url) this._url.search = this.toString() ? '?' + this.toString() : ''; }
    append(k, v) { this._list.push([String(k), String(v)]); this._changed(); }
    delete(k) { this._list = this._list.filter(p => p[0] !== k); this._changed(); }
    get(k) { const p = this._list.find(p => p[0] === k); return p ? p[1] : null; }
    getAll(k) { return this._list.filter(p => p[0] === k).map(p => p[1]); }
    has(k) { return this._list.some(p => p[0] === k); }
    set(k, v) {
        const i = this._list.findIndex(p => p[0] === k);
        if (i < 0) this._list.push([String(k), String(v)]);
        else { this._list[i][1] = String(v); this._list = this._list.filter((p, j) => j <= i || p[0] !== k); }
        this._changed();
    }
    sort() { this._list.sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0); this._changed(); }
    forEach(f, t) { for (const [k, v] of this._list) f.call(t, v, k, this); }
    keys() { return this._list.map(p => p[0])[Symbol.iterator](); }
    values() { return this._list.map(p => p[1])[Symbol.iterator](); }
    entries() { return this._list.map(p => [p[0], p[1]])[Symbol.iterator](); }
    [Symbol.iterator]() { return this.entries(); }
    get size() { return this._list.length; }
    toString() {
        const enc = x => encodeURIComponent(x).replace(/%20/g, '+');
        return this._list.map(p => enc(p[0]) + '=' + enc(p[1])).join('&');
    }
}

class URL {
    constructor(href, base) {
        let full = base !== undefined ? resolveURL(href, String(base instanceof URL ? base.href : base)) : String(href);
        const p = parseURL(full);
        if (!p) throw new TypeError('Invalid URL: ' + href);
        Object.assign(this, p);
        if (this.special && !this.pathname) this.pathname = '/';
        this._sp = null;
    }
    get host() { return this.hostname + (this.port ? ':' + this.port : ''); }
    set host(v) { const i = v.indexOf(':'); if (i < 0) { this.hostname = v; this.port = ''; } else { this.hostname = v.slice(0, i); this.port = v.slice(i + 1); } }
    get origin() { return this.special ? this.protocol + '//' + this.host : 'null'; }
    get href() {
        return this.protocol + (this.special ? '//' + (this.username ? this.username + (this.password ? ':' + this.password : '') + '@' : '') + this.host : '') +
               this.pathname + this.search + this.hash;
    }
    set href(v) { const u = new URL(v); Object.assign(this, u); }
    get searchParams() {
        if (!this._sp) { this._sp = new URLSearchParams(this.search); this._sp._url = this; }
        return this._sp;
    }
    toString() { return this.href; }
    toJSON() { return this.href; }
    static canParse(u, b) { try { new URL(u, b); return true; } catch (e) { return false; } }
}

/* ---------------- events ---------------- */

const NONE = 0, CAPTURING = 1, AT_TARGET = 2, BUBBLING = 3;

class Event {
    constructor(type, init) {
        init = init || {};
        this.type = String(type);
        this.bubbles = !!init.bubbles;
        this.cancelable = !!init.cancelable;
        this.composed = !!init.composed;
        this.defaultPrevented = false;
        this.target = null;
        this.currentTarget = null;
        this.eventPhase = NONE;
        this.isTrusted = false;
        this.timeStamp = M.now();
        this._stop = false;
        this._stopNow = false;
    }
    preventDefault() { if (this.cancelable) this.defaultPrevented = true; }
    stopPropagation() { this._stop = true; }
    stopImmediatePropagation() { this._stop = this._stopNow = true; }
    composedPath() { return this._path ? this._path.slice() : []; }
    get srcElement() { return this.target; }
    get returnValue() { return !this.defaultPrevented; }
    set returnValue(v) { if (!v) this.preventDefault(); }
    initEvent(type, bubbles, cancelable) { this.type = type; this.bubbles = !!bubbles; this.cancelable = !!cancelable; }
}
Event.NONE = NONE; Event.CAPTURING_PHASE = CAPTURING; Event.AT_TARGET = AT_TARGET; Event.BUBBLING_PHASE = BUBBLING;

class CustomEvent extends Event {
    constructor(type, init) { super(type, init); this.detail = init && init.detail !== undefined ? init.detail : null; }
    initCustomEvent(type, b, c, detail) { this.initEvent(type, b, c); this.detail = detail; }
}
class UIEvent extends Event { constructor(t, i) { super(t, i); this.view = G; this.detail = (i && i.detail) || 0; } }
class MouseEvent extends UIEvent {
    constructor(t, i) {
        super(t, i); i = i || {};
        this.clientX = i.clientX || 0; this.clientY = i.clientY || 0; this.pageX = this.clientX; this.pageY = this.clientY;
        this.screenX = this.clientX; this.screenY = this.clientY; this.offsetX = 0; this.offsetY = 0;
        this.button = i.button || 0; this.buttons = i.buttons || 0; this.relatedTarget = i.relatedTarget || null;
        this.ctrlKey = !!i.ctrlKey; this.shiftKey = !!i.shiftKey; this.altKey = !!i.altKey; this.metaKey = !!i.metaKey;
    }
    getModifierState() { return false; }
}
class PointerEvent extends MouseEvent { constructor(t, i) { super(t, i); this.pointerId = 1; this.pointerType = 'mouse'; this.isPrimary = true; } }
class KeyboardEvent extends UIEvent {
    constructor(t, i) {
        super(t, i); i = i || {};
        this.key = i.key || ''; this.code = i.code || ''; this.keyCode = i.keyCode || 0; this.which = this.keyCode;
        this.charCode = i.charCode || 0; this.repeat = false; this.location = 0; this.isComposing = false;
        this.ctrlKey = !!i.ctrlKey; this.shiftKey = !!i.shiftKey; this.altKey = !!i.altKey; this.metaKey = !!i.metaKey;
    }
    getModifierState() { return false; }
}
class FocusEvent extends UIEvent { constructor(t, i) { super(t, i); this.relatedTarget = (i && i.relatedTarget) || null; } }
class InputEvent extends UIEvent { constructor(t, i) { super(t, i); this.data = (i && i.data) || null; this.inputType = (i && i.inputType) || 'insertText'; } }
class SubmitEvent extends Event { constructor(t, i) { super(t, i); this.submitter = (i && i.submitter) || null; } }
class ProgressEvent extends Event { constructor(t, i) { super(t, i); i = i || {}; this.loaded = i.loaded || 0; this.total = i.total || 0; this.lengthComputable = !!i.lengthComputable; } }
class ErrorEvent extends Event { constructor(t, i) { super(t, i); i = i || {}; this.message = i.message || ''; this.error = i.error || null; } }
class PopStateEvent extends Event { constructor(t, i) { super(t, i); this.state = i ? i.state : null; } }
class HashChangeEvent extends Event { constructor(t, i) { super(t, i); this.oldURL = (i && i.oldURL) || ''; this.newURL = (i && i.newURL) || ''; } }
class MessageEvent extends Event { constructor(t, i) { super(t, i); this.data = i ? i.data : undefined; this.origin = (i && i.origin) || ''; } }
class StorageEvent extends Event {}
class WheelEvent extends MouseEvent { constructor(t, i) { super(t, i); this.deltaX = (i && i.deltaX) || 0; this.deltaY = (i && i.deltaY) || 0; this.deltaMode = 0; } }
class TouchEvent extends UIEvent {}
class AnimationEvent extends Event {}
class TransitionEvent extends Event {}

const handlerCache = new WeakMap();

class EventTarget {
    constructor() { this._listeners = null; }
    addEventListener(type, fn, opts) {
        if (!fn) return;
        const capture = typeof opts === 'boolean' ? opts : !!(opts && opts.capture);
        const once = !!(opts && typeof opts === 'object' && opts.once);
        if (!this._listeners) this._listeners = {};
        const list = this._listeners[type] || (this._listeners[type] = []);
        if (list.some(l => l.fn === fn && l.capture === capture)) return;
        const l = { fn, capture, once };
        list.push(l);
        if (opts && typeof opts === 'object' && opts.signal) opts.signal.addEventListener('abort', () => this.removeEventListener(type, fn, opts));
    }
    removeEventListener(type, fn, opts) {
        const capture = typeof opts === 'boolean' ? opts : !!(opts && opts.capture);
        const list = this._listeners && this._listeners[type];
        if (!list) return;
        const i = list.findIndex(l => l.fn === fn && l.capture === capture);
        if (i >= 0) list.splice(i, 1);
    }
    _parentTarget() { return null; }
    dispatchEvent(ev) {
        ev.target = this;
        const path = [];
        for (let t = this; t; t = t._parentTarget(ev)) path.push(t);
        ev._path = path;
        /* capture: from the top down to the parent */
        for (let i = path.length - 1; i > 0 && !ev._stop; i--) { ev.eventPhase = CAPTURING; invoke(path[i], ev, true); }
        if (!ev._stop) { ev.eventPhase = AT_TARGET; invoke(this, ev, true); if (!ev._stopNow) invoke(this, ev, false); }
        if (ev.bubbles)
            for (let i = 1; i < path.length && !ev._stop; i++) { ev.eventPhase = BUBBLING; invoke(path[i], ev, false); }
        ev.eventPhase = NONE;
        ev.currentTarget = null;
        return !ev.defaultPrevented;
    }
}

function inlineHandler(t, type) {
    /* el.onclick = ... */
    const own = t._on && t._on[type];
    if (own) return own;
    /* onclick="..." */
    if (t instanceof Element) {
        const code = M.getAttr(t._id, 'on' + type);
        if (code) {
            let cache = handlerCache.get(t);
            if (!cache) handlerCache.set(t, cache = {});
            const c = cache[type];
            if (c && c.code === code) return c.fn;
            let fn = null;
            try {
                fn = new Function('event', 'with (this.ownerDocument || document) { with (this.form || {}) { with (this) { ' + code + '\n} } }');
            } catch (e) {
                try { fn = new Function('event', code); } catch (e2) { reportError(e2); }
            }
            cache[type] = { code, fn };
            return fn;
        }
    }
    return null;
}

function invoke(t, ev, capturePhase) {
    ev.currentTarget = t;
    if (!capturePhase) {
        const h = inlineHandler(t, ev.type);
        if (h) {
            try {
                const r = h.call(t, ev);
                if (r === false) ev.preventDefault();
            } catch (e) { reportError(e); }
        }
    }
    const list = t._listeners && t._listeners[ev.type];
    if (!list) return;
    for (const l of list.slice()) {
        if (ev._stopNow) break;
        if (l.capture !== capturePhase) continue;
        if (l.once) t.removeEventListener(ev.type, l.fn, l.capture);
        try {
            if (typeof l.fn === 'function') l.fn.call(t, ev);
            else if (l.fn && typeof l.fn.handleEvent === 'function') l.fn.handleEvent(ev);
        } catch (e) { reportError(e); }
    }
}

function reportError(e) {
    try { console.error(e && e.stack ? (e.message + '\n' + e.stack) : String(e)); } catch (x) {}
}

const EVENT_NAMES = ['click', 'dblclick', 'submit', 'input', 'change', 'keydown', 'keyup', 'keypress', 'load', 'error',
    'focus', 'blur', 'mouseover', 'mouseout', 'mousedown', 'mouseup', 'mousemove', 'mouseenter', 'mouseleave',
    'scroll', 'resize', 'contextmenu', 'reset', 'select', 'abort', 'pointerdown', 'pointerup', 'touchstart',
    'touchend', 'beforeunload', 'unload', 'hashchange', 'popstate', 'message', 'wheel', 'animationend', 'transitionend',
    'readystatechange', 'toggle', 'invalid', 'search', 'focusin', 'focusout', 'storage', 'pageshow', 'pagehide'];
for (const n of EVENT_NAMES) {
    Object.defineProperty(EventTarget.prototype, 'on' + n, {
        get() { return (this._on && this._on[n]) || null; },
        set(v) { if (!this._on) this._on = {}; this._on[n] = typeof v === 'function' ? v : null; },
        configurable: true
    });
}

class AbortSignal extends EventTarget {
    constructor() { super(); this.aborted = false; this.reason = undefined; }
    throwIfAborted() { if (this.aborted) throw this.reason; }
    static abort(r) { const c = new AbortController(); c.abort(r); return c.signal; }
    static timeout(ms) { const c = new AbortController(); setTimeout(() => c.abort(new DOMException('timeout', 'TimeoutError')), ms); return c.signal; }
}
class AbortController {
    constructor() { this.signal = new AbortSignal(); }
    abort(reason) {
        if (this.signal.aborted) return;
        this.signal.aborted = true;
        this.signal.reason = reason !== undefined ? reason : new DOMException('The operation was aborted.', 'AbortError');
        this.signal.dispatchEvent(new Event('abort'));
    }
}

class DOMException extends Error {
    constructor(message, name) { super(message); this.name = name || 'Error'; this.code = 0; }
}

/* ---------------- nodes ---------------- */

const wrappers = new Map();
const TAG_CLASSES = {};

function W(id) {
    if (id === null || id === undefined || id < 0) return null;
    let o = wrappers.get(id);
    if (o) return o;
    const t = M.type(id);
    if (t === 1) {
        const C = TAG_CLASSES[M.name(id)] || HTMLElement;
        o = Object.create(C.prototype);
    } else if (t === 3) o = Object.create(Text.prototype);
    else if (t === 8) o = Object.create(Comment.prototype);
    else if (t === 9) return document;
    else return null;
    o._id = id;
    o._listeners = null;
    wrappers.set(id, o);
    return o;
}

function list(ids) {
    const a = ids.map(W);
    a.item = i => a[i] || null;
    a.namedItem = n => a.find(e => e.id === n || e.getAttribute('name') === n) || null;
    return a;
}

function toNode(x) {
    if (x instanceof Node) return x;
    return document.createTextNode(String(x));
}

class Node extends EventTarget {
    get nodeType() { return M.type(this._id); }
    get nodeName() { const n = M.name(this._id); return this.nodeType === 1 ? n.toUpperCase() : n; }
    get parentNode() { const p = M.parent(this._id); return p === null ? null : W(p); }
    get parentElement() { const p = this.parentNode; return p && p.nodeType === 1 ? p : null; }
    get childNodes() { return list(M.children(this._id, false)); }
    get firstChild() { return W(M.first(this._id)); }
    get lastChild() { return W(M.last(this._id)); }
    get nextSibling() { return W(M.next(this._id)); }
    get previousSibling() { return W(M.prev(this._id)); }
    get ownerDocument() { return document; }
    get isConnected() { for (let p = this._id; p !== null; p = M.parent(p)) if (p === M.doc()) return true; return false; }
    get nodeValue() { return this.nodeType === 1 ? null : M.text(this._id); }
    set nodeValue(v) { if (this.nodeType !== 1) M.setText(this._id, String(v)); }
    get textContent() { return M.text(this._id); }
    set textContent(v) { M.setText(this._id, v == null ? '' : String(v)); }
    getRootNode() { let n = this; while (n.parentNode) n = n.parentNode; return n; }
    hasChildNodes() { return M.first(this._id) !== null; }
    contains(o) { for (let n = o; n; n = n.parentNode) if (n === this) return true; return false; }
    _parentTarget(ev) {
        const p = this.parentNode;
        if (p) return p;
        return this === document ? (ev && ev.type === 'load' ? null : G) : null;
    }
    appendChild(c) { return this.insertBefore(c, null); }
    insertBefore(c, ref) {
        if (c instanceof DocumentFragment) {
            for (const k of c.childNodes) this.insertBefore(k, ref);
            return c;
        }
        if (!(c instanceof Node)) throw new TypeError('not a Node');
        if (!M.insert(this._id, c._id, ref ? ref._id : null)) throw new DOMException('The new child element contains the parent.', 'HierarchyRequestError');
        afterInsert(c);
        return c;
    }
    removeChild(c) { if (c && c.parentNode === this) M.remove(c._id); return c; }
    replaceChild(n, old) { this.insertBefore(n, old); this.removeChild(old); return old; }
    cloneNode(deep) { return W(M.clone(this._id, !!deep)); }
    isEqualNode(o) { return o instanceof Node && M.html(this._id, true) === M.html(o._id, true); }
    isSameNode(o) { return this === o; }
    compareDocumentPosition(o) {
        if (o === this) return 0;
        if (this.contains(o)) return 20;
        if (o.contains(this)) return 10;
        const all = M.query(M.doc(), '*', true);
        return all.indexOf(this._id) < all.indexOf(o._id) ? 4 : 2;
    }
    normalize() {}
    lookupNamespaceURI() { return null; }
}
Node.ELEMENT_NODE = 1; Node.ATTRIBUTE_NODE = 2; Node.TEXT_NODE = 3; Node.CDATA_SECTION_NODE = 4;
Node.COMMENT_NODE = 8; Node.DOCUMENT_NODE = 9; Node.DOCUMENT_TYPE_NODE = 10; Node.DOCUMENT_FRAGMENT_NODE = 11;
Node.DOCUMENT_POSITION_PRECEDING = 2; Node.DOCUMENT_POSITION_FOLLOWING = 4; Node.DOCUMENT_POSITION_CONTAINS = 8; Node.DOCUMENT_POSITION_CONTAINED_BY = 16;

class CharacterData extends Node {
    get data() { return M.text(this._id); }
    set data(v) { M.setText(this._id, String(v)); }
    get length() { return this.data.length; }
    appendData(s) { this.data += s; }
    get nextElementSibling() { let n = this.nextSibling; while (n && n.nodeType !== 1) n = n.nextSibling; return n; }
    get previousElementSibling() { let n = this.previousSibling; while (n && n.nodeType !== 1) n = n.previousSibling; return n; }
    remove() { M.remove(this._id); }
    before(...n) { const p = this.parentNode; if (p) for (const x of n) p.insertBefore(toNode(x), this); }
    after(...n) { const p = this.parentNode, nx = this.nextSibling; if (p) for (const x of n) p.insertBefore(toNode(x), nx); }
    replaceWith(...n) { this.before(...n); this.remove(); }
}
class Text extends CharacterData {
    constructor(s) { super(); const t = document.createTextNode(s === undefined ? '' : s); return t; }
    get wholeText() { return this.data; }
    splitText(off) { const rest = document.createTextNode(this.data.slice(off)); this.data = this.data.slice(0, off); this.after(rest); return rest; }
}
class Comment extends CharacterData {}

/* Inserted <script> elements run, like in a browser. */
function afterInsert(n) {
    if (!(n instanceof Element) || !n.isConnected) return;
    const scripts = n.tagName === 'SCRIPT' ? [n] : Array.from(n.querySelectorAll('script'));
    for (const s of scripts) runInserted(s);
}

const ranScripts = new WeakSet();
function runInserted(s) {
    if (ranScripts.has(s) || !loaded.started) return;
    ranScripts.add(s);
    const type = s.getAttribute('type');
    if (type && !/^(text|application)\/(x-)?(java|ecma)script$|^module$/i.test(type)) return;
    const src = s.getAttribute('src');
    if (src) {
        const url = resolveURL(src, location.href);
        request('GET', url, null).then(r => {
            if (r.status >= 200 && r.status < 400) { runCode(r.body, url, s); s.dispatchEvent(new Event('load')); }
            else s.dispatchEvent(new Event('error'));
        });
    } else runCode(s.textContent, '<inline>', s);
}

function runCode(code, name, script) {
    const prev = current;
    current = script;
    try { (0, eval)(code); } catch (e) { reportError(e); }
    current = prev;
}

/* ---------------- CSS of an element: style="" ---------------- */

const camel = s => s.replace(/-([a-z])/g, (m, c) => c.toUpperCase());
const kebab = s => s.replace(/[A-Z]/g, c => '-' + c.toLowerCase()).replace(/^(webkit|moz|ms)-/, '-$1-');

function parseStyle(text) {
    const o = {};
    for (const part of (text || '').split(';')) {
        const i = part.indexOf(':');
        if (i < 0) continue;
        const k = part.slice(0, i).trim().toLowerCase();
        if (k) o[k] = part.slice(i + 1).trim();
    }
    return o;
}

function styleFor(el) {
    const get = () => parseStyle(M.getAttr(el._id, 'style'));
    const put = o => {
        const s = Object.keys(o).filter(k => o[k] !== '' && o[k] != null).map(k => k + ': ' + o[k]).join('; ');
        if (s) M.setAttr(el._id, 'style', s); else M.removeAttr(el._id, 'style');
    };
    const api = {
        getPropertyValue: k => get()[k.toLowerCase()] || '',
        setProperty: (k, v) => { const o = get(); o[k.toLowerCase()] = v == null ? '' : String(v); put(o); },
        removeProperty: k => { const o = get(); const v = o[k.toLowerCase()] || ''; delete o[k.toLowerCase()]; put(o); return v; },
        getPropertyPriority: () => '',
        item: i => Object.keys(get())[i] || '',
    };
    return new Proxy(api, {
        get(t, k) {
            if (typeof k === 'symbol') return undefined;
            if (k in api) return api[k];
            if (k === 'cssText') return M.getAttr(el._id, 'style') || '';
            if (k === 'length') return Object.keys(get()).length;
            if (k === 'cssFloat') return get()['float'] || '';
            return get()[kebab(k)] || '';
        },
        set(t, k, v) {
            if (k === 'cssText') { if (v) M.setAttr(el._id, 'style', String(v)); else M.removeAttr(el._id, 'style'); return true; }
            const o = get();
            o[k === 'cssFloat' ? 'float' : kebab(k)] = v == null ? '' : String(v);
            put(o);
            return true;
        },
        has(t, k) { return k in api || kebab(String(k)) in get(); },
    });
}

/* ---------------- elements ---------------- */

class DOMTokenList {
    constructor(el, attr) { this._el = el; this._attr = attr; }
    _get() { return (M.getAttr(this._el._id, this._attr) || '').split(/\s+/).filter(Boolean); }
    _set(a) { M.setAttr(this._el._id, this._attr, a.join(' ')); }
    get length() { return this._get().length; }
    get value() { return M.getAttr(this._el._id, this._attr) || ''; }
    set value(v) { M.setAttr(this._el._id, this._attr, String(v)); }
    item(i) { return this._get()[i] || null; }
    contains(c) { return this._get().includes(c); }
    add(...c) { const a = this._get(); for (const x of c) if (!a.includes(x)) a.push(x); this._set(a); }
    remove(...c) { this._set(this._get().filter(x => !c.includes(x))); }
    toggle(c, force) {
        const has = this.contains(c);
        const want = force === undefined ? !has : !!force;
        if (want && !has) this.add(c);
        if (!want && has) this.remove(c);
        return want;
    }
    replace(a, b) { const l = this._get(); const i = l.indexOf(a); if (i < 0) return false; l[i] = b; this._set(l); return true; }
    supports() { return true; }
    forEach(f, t) { this._get().forEach(f, t); }
    toString() { return this.value; }
    [Symbol.iterator]() { return this._get()[Symbol.iterator](); }
}

function reflect(cls, props) {
    for (const p of props) {
        const [name, attr, kind] = Array.isArray(p) ? p : [p, p.toLowerCase(), 'string'];
        Object.defineProperty(cls.prototype, name, {
            get() {
                const v = M.getAttr(this._id, attr);
                if (kind === 'bool') return v !== null;
                if (kind === 'url') return v === null ? '' : resolveURL(v, document.baseURI);
                if (kind === 'int') { const n = parseInt(v, 10); return isNaN(n) ? 0 : n; }
                return v === null ? '' : v;
            },
            set(v) {
                if (kind === 'bool') { if (v) M.setAttr(this._id, attr, ''); else M.removeAttr(this._id, attr); }
                else M.setAttr(this._id, attr, String(v));
            },
            configurable: true,
        });
    }
}

class Element extends Node {
    get tagName() { return M.name(this._id).toUpperCase(); }
    get localName() { return M.name(this._id); }
    get namespaceURI() { return 'http://www.w3.org/1999/xhtml'; }
    get prefix() { return null; }
    getAttribute(n) { return M.getAttr(this._id, String(n)); }
    getAttributeNS(ns, n) { return this.getAttribute(n); }
    setAttribute(n, v) {
        M.setAttr(this._id, String(n), String(v));
        if (/^on/i.test(n)) { const c = handlerCache.get(this); if (c) delete c[n.slice(2).toLowerCase()]; }
    }
    setAttributeNS(ns, n, v) { this.setAttribute(n.replace(/^.*:/, ''), v); }
    removeAttribute(n) { M.removeAttr(this._id, String(n)); }
    removeAttributeNS(ns, n) { this.removeAttribute(n); }
    hasAttribute(n) { return M.getAttr(this._id, String(n)) !== null; }
    hasAttributes() { return M.attrNames(this._id).length > 0; }
    toggleAttribute(n, force) {
        const has = this.hasAttribute(n);
        const want = force === undefined ? !has : !!force;
        if (want && !has) this.setAttribute(n, '');
        if (!want && has) this.removeAttribute(n);
        return want;
    }
    getAttributeNames() { return M.attrNames(this._id); }
    get attributes() {
        const a = M.attrNames(this._id).map(n => ({ name: n, localName: n, value: M.getAttr(this._id, n), nodeName: n, nodeValue: M.getAttr(this._id, n), specified: true }));
        a.getNamedItem = n => a.find(x => x.name === n.toLowerCase()) || null;
        a.item = i => a[i] || null;
        return a;
    }
    get id() { return M.getAttr(this._id, 'id') || ''; }
    set id(v) { M.setAttr(this._id, 'id', String(v)); }
    get className() { return M.getAttr(this._id, 'class') || ''; }
    set className(v) { M.setAttr(this._id, 'class', String(v)); }
    get classList() { return this._cl || (this._cl = new DOMTokenList(this, 'class')); }
    set classList(v) { this.className = v; }
    get relList() { return new DOMTokenList(this, 'rel'); }
    get style() { return this._st || (this._st = styleFor(this)); }
    set style(v) { this.style.cssText = v; }
    get dataset() {
        const el = this;
        return this._ds || (this._ds = new Proxy({}, {
            get(t, k) { return typeof k === 'string' ? (M.getAttr(el._id, 'data-' + kebab(k)) ?? undefined) : undefined; },
            set(t, k, v) { M.setAttr(el._id, 'data-' + kebab(k), String(v)); return true; },
            deleteProperty(t, k) { M.removeAttr(el._id, 'data-' + kebab(k)); return true; },
            has(t, k) { return M.getAttr(el._id, 'data-' + kebab(k)) !== null; },
            ownKeys() { return M.attrNames(el._id).filter(n => n.startsWith('data-') && n !== 'data-mx').map(n => camel(n.slice(5))); },
            getOwnPropertyDescriptor(t, k) {
                const v = M.getAttr(el._id, 'data-' + kebab(k));
                return v === null ? undefined : { value: v, enumerable: true, configurable: true, writable: true };
            },
        }));
    }
    get children() { return list(M.children(this._id, true)); }
    get childElementCount() { return M.children(this._id, true).length; }
    get firstElementChild() { const c = M.children(this._id, true); return W(c.length ? c[0] : null); }
    get lastElementChild() { const c = M.children(this._id, true); return W(c.length ? c[c.length - 1] : null); }
    get nextElementSibling() { let n = this.nextSibling; while (n && n.nodeType !== 1) n = n.nextSibling; return n; }
    get previousElementSibling() { let n = this.previousSibling; while (n && n.nodeType !== 1) n = n.previousSibling; return n; }
    get innerHTML() { return M.html(this._id, false); }
    set innerHTML(v) { M.setHtml(this._id, v == null ? '' : String(v)); afterHTML(this); }
    get outerHTML() { return M.html(this._id, true); }
    set outerHTML(v) {
        const p = this.parentNode;
        if (!p) return;
        const holder = M.fragment(String(v));
        for (const k of M.children(holder, false)) M.insert(p._id, k, this._id);
        this.remove();
    }
    get innerText() { return this.textContent; }
    set innerText(v) { this.textContent = v; }
    get outerText() { return this.textContent; }
    querySelector(s) { return W(M.query(this._id, String(s), false)); }
    querySelectorAll(s) { return list(M.query(this._id, String(s), true)); }
    getElementsByTagName(t) { return list(M.query(this._id, t === '*' ? '*' : String(t), true)); }
    getElementsByTagNameNS(ns, t) { return this.getElementsByTagName(t); }
    getElementsByClassName(c) { return list(M.query(this._id, String(c).trim().split(/\s+/).map(x => '.' + x).join(''), true)); }
    matches(s) { return M.matches(this._id, String(s)); }
    webkitMatchesSelector(s) { return this.matches(s); }
    msMatchesSelector(s) { return this.matches(s); }
    closest(s) { for (let e = this; e && e.nodeType === 1; e = e.parentNode) if (e.matches(s)) return e; return null; }
    remove() { M.remove(this._id); }
    append(...n) { for (const x of n) this.appendChild(toNode(x)); }
    prepend(...n) { const f = this.firstChild; for (const x of n) this.insertBefore(toNode(x), f); }
    before(...n) { const p = this.parentNode; if (p) for (const x of n) p.insertBefore(toNode(x), this); }
    after(...n) { const p = this.parentNode, nx = this.nextSibling; if (p) for (const x of n) p.insertBefore(toNode(x), nx); }
    replaceWith(...n) { this.before(...n); this.remove(); }
    replaceChildren(...n) { M.setHtml(this._id, ''); this.append(...n); }
    insertAdjacentHTML(where, html) {
        const holder = M.fragment(String(html));
        const kids = M.children(holder, false);
        where = String(where).toLowerCase();
        for (const k of kids) {
            if (where === 'beforebegin') M.insert(M.parent(this._id), k, this._id);
            else if (where === 'afterbegin') M.insert(this._id, k, M.first(this._id));
            else if (where === 'beforeend') M.insert(this._id, k, null);
            else if (where === 'afterend') M.insert(M.parent(this._id), k, M.next(this._id) === k ? null : M.next(this._id));
        }
        afterHTML(this.parentNode || this);
    }
    insertAdjacentElement(where, el) {
        where = String(where).toLowerCase();
        if (where === 'beforebegin') this.before(el);
        else if (where === 'afterbegin') this.prepend(el);
        else if (where === 'beforeend') this.append(el);
        else if (where === 'afterend') this.after(el);
        return el;
    }
    insertAdjacentText(where, t) { this.insertAdjacentElement(where, document.createTextNode(t)); }
    getBoundingClientRect() { return { x: 0, y: 0, top: 0, left: 0, right: 100, bottom: 20, width: 100, height: 20, toJSON() { return this; } }; }
    getClientRects() { return [this.getBoundingClientRect()]; }
    get offsetWidth() { return 100; }
    get offsetHeight() { return 20; }
    get offsetTop() { return 0; }
    get offsetLeft() { return 0; }
    get offsetParent() { return document.body; }
    get clientWidth() { return G.innerWidth; }
    get clientHeight() { return 20; }
    get clientTop() { return 0; }
    get clientLeft() { return 0; }
    get scrollWidth() { return G.innerWidth; }
    get scrollHeight() { return 20; }
    get scrollTop() { return 0; }
    set scrollTop(v) {}
    get scrollLeft() { return 0; }
    set scrollLeft(v) {}
    scrollIntoView() { M.scrollTo(this._id); }
    scroll() {}
    scrollTo() {}
    scrollBy() {}
    focus() { M.focus(this._id); document._active = this; }
    blur() { if (document._active === this) document._active = null; }
    click() {
        const ev = new MouseEvent('click', { bubbles: true, cancelable: true });
        this.dispatchEvent(ev);
        if (!ev.defaultPrevented) defaultAction(this, ev);
    }
    attachShadow() { return this; }
    animate() { return { finished: Promise.resolve(), cancel() {}, play() {}, pause() {}, onfinish: null }; }
    getAnimations() { return []; }
    setPointerCapture() {}
    releasePointerCapture() {}
    hasPointerCapture() { return false; }
    get isContentEditable() { return false; }
    get shadowRoot() { return null; }
    get assignedSlot() { return null; }
    toString() { return '[object HTML' + this.tagName[0] + this.tagName.slice(1).toLowerCase() + 'Element]'; }
}

function afterHTML(el) {
    if (el && loaded.started) for (const s of el.querySelectorAll('script')) runInserted(s);
}

class HTMLElement extends Element {
    get hidden() { return this.hasAttribute('hidden'); }
    set hidden(v) { this.toggleAttribute('hidden', !!v); }
    get tabIndex() { return parseInt(this.getAttribute('tabindex') || '-1', 10); }
    set tabIndex(v) { this.setAttribute('tabindex', String(v)); }
    get contentEditable() { return this.getAttribute('contenteditable') || 'inherit'; }
    get dir() { return this.getAttribute('dir') || ''; }
    get draggable() { return this.getAttribute('draggable') === 'true'; }
}
reflect(HTMLElement, ['title', 'lang', ['accessKey', 'accesskey', 'string'], ['translate', 'translate', 'string']]);

const def = (tags, cls) => { for (const t of tags.split(' ')) TAG_CLASSES[t] = cls; return cls; };

class HTMLAnchorElement extends HTMLElement {
    get pathname() { return new URL(this.href).pathname; }
    get hostname() { return new URL(this.href).hostname; }
    get host() { return new URL(this.href).host; }
    get protocol() { return new URL(this.href).protocol; }
    get search() { return new URL(this.href).search; }
    get hash() { return new URL(this.href).hash; }
    get origin() { return new URL(this.href).origin; }
    toString() { return this.href; }
}
reflect(HTMLAnchorElement, [['href', 'href', 'url'], 'target', 'rel', 'download', 'type', 'hreflang', 'name', 'text']);
Object.defineProperty(HTMLAnchorElement.prototype, 'text', { get() { return this.textContent; }, set(v) { this.textContent = v; } });
def('a area', HTMLAnchorElement);

class HTMLImageElement extends HTMLElement {
    get complete() { return true; }
    get naturalWidth() { return this.width; }
    get naturalHeight() { return this.height; }
    get currentSrc() { return this.src; }
    decode() { return Promise.resolve(); }
}
reflect(HTMLImageElement, [['src', 'src', 'url'], 'alt', ['width', 'width', 'int'], ['height', 'height', 'int'], 'srcset', 'sizes', 'loading', 'decoding', ['crossOrigin', 'crossorigin', 'string'], ['useMap', 'usemap', 'string'], ['isMap', 'ismap', 'bool']]);
def('img', HTMLImageElement);

function formOf(el) {
    const f = el.getAttribute('form');
    if (f) return document.getElementById(f);
    return el.closest('form');
}

class HTMLInputElement extends HTMLElement {
    get value() { return M.value(this._id); }
    set value(v) { M.setValue(this._id, v == null ? '' : String(v)); }
    get defaultValue() { return this.getAttribute('value') || ''; }
    set defaultValue(v) { this.setAttribute('value', v); }
    get checked() { return M.checked(this._id); }
    set checked(v) { M.setChecked(this._id, !!v); }
    get defaultChecked() { return this.hasAttribute('checked'); }
    get type() { return (this.getAttribute('type') || 'text').toLowerCase(); }
    set type(v) { this.setAttribute('type', v); }
    get form() { return formOf(this); }
    get valueAsNumber() { const n = parseFloat(this.value); return isNaN(n) ? NaN : n; }
    set valueAsNumber(v) { this.value = String(v); }
    get files() { return []; }
    get labels() { return this.id ? document.querySelectorAll('label[for="' + this.id + '"]') : []; }
    get validity() { return { valid: this.checkValidity(), valueMissing: this.required && !this.value }; }
    get validationMessage() { return ''; }
    get willValidate() { return true; }
    checkValidity() { return !(this.required && !this.value); }
    reportValidity() { return this.checkValidity(); }
    setCustomValidity() {}
    select() { this.focus(); }
    setSelectionRange() {}
    get selectionStart() { return this.value.length; }
    get selectionEnd() { return this.value.length; }
    stepUp() {}
    stepDown() {}
}
reflect(HTMLInputElement, ['name', 'placeholder', ['disabled', 'disabled', 'bool'], ['required', 'required', 'bool'],
    ['readOnly', 'readonly', 'bool'], ['multiple', 'multiple', 'bool'], ['autofocus', 'autofocus', 'bool'], 'min', 'max', 'step', 'pattern',
    'accept', 'autocomplete', ['maxLength', 'maxlength', 'int'], ['size', 'size', 'int'], ['src', 'src', 'url'], 'alt',
    ['formAction', 'formaction', 'url'], ['inputMode', 'inputmode', 'string']]);
def('input', HTMLInputElement);

class HTMLTextAreaElement extends HTMLInputElement {
    get type() { return 'textarea'; }
    get defaultValue() { return this.textContent; }
    set defaultValue(v) { this.textContent = v; }
}
reflect(HTMLTextAreaElement, [['rows', 'rows', 'int'], ['cols', 'cols', 'int']]);
def('textarea', HTMLTextAreaElement);

class HTMLOptionElement extends HTMLElement {
    get value() { const v = this.getAttribute('value'); return v === null ? this.textContent.trim() : v; }
    set value(v) { this.setAttribute('value', v); }
    get text() { return this.textContent.trim(); }
    set text(v) { this.textContent = v; }
    get selected() { const s = this.closest('select'); return s ? s.value === this.value : this.hasAttribute('selected'); }
    set selected(v) { const s = this.closest('select'); if (v && s) s.value = this.value; this.toggleAttribute('selected', !!v); }
    get index() { const s = this.closest('select'); return s ? Array.from(s.options).indexOf(this) : 0; }
    get form() { return formOf(this); }
}
reflect(HTMLOptionElement, ['label', ['disabled', 'disabled', 'bool'], ['defaultSelected', 'selected', 'bool']]);
def('option', HTMLOptionElement);
G.Option = function (text, value, defSel, sel) {
    const o = document.createElement('option');
    if (text !== undefined) o.text = text;
    if (value !== undefined) o.value = value;
    if (defSel || sel) o.setAttribute('selected', '');
    return o;
};

class HTMLSelectElement extends HTMLInputElement {
    get type() { return this.multiple ? 'select-multiple' : 'select-one'; }
    get options() {
        const o = this.querySelectorAll('option');
        o.add = (opt, before) => this.insertBefore(opt, before || null);
        o.remove = i => { if (o[i]) o[i].remove(); };
        Object.defineProperty(o, 'selectedIndex', { get: () => this.selectedIndex, set: v => { this.selectedIndex = v; } });
        return o;
    }
    get length() { return this.options.length; }
    get selectedIndex() { const v = this.value; return Array.from(this.options).findIndex(o => o.value === v); }
    set selectedIndex(i) { const o = this.options[i]; if (o) this.value = o.value; }
    get selectedOptions() { return Array.from(this.options).filter(o => o.selected); }
    add(o, before) { this.insertBefore(o, typeof before === 'number' ? this.options[before] : before || null); }
    remove(i) { if (i === undefined) Element.prototype.remove.call(this); else if (this.options[i]) this.options[i].remove(); }
    item(i) { return this.options[i] || null; }
}
def('select', HTMLSelectElement);

class HTMLButtonElement extends HTMLElement {
    get type() { return (this.getAttribute('type') || 'submit').toLowerCase(); }
    set type(v) { this.setAttribute('type', v); }
    get form() { return formOf(this); }
    get value() { return this.getAttribute('value') || ''; }
    set value(v) { this.setAttribute('value', v); }
    checkValidity() { return true; }
}
reflect(HTMLButtonElement, ['name', ['disabled', 'disabled', 'bool']]);
def('button', HTMLButtonElement);

class HTMLFormElement extends HTMLElement {
    get elements() {
        const els = this.querySelectorAll('input, select, textarea, button, fieldset, output');
        for (const e of els) { const n = e.getAttribute('name') || e.id; if (n && !(n in els)) els[n] = e; }
        return els;
    }
    get length() { return this.elements.length; }
    submit() { submitForm(this, null, false); }
    requestSubmit(sub) {
        const ev = new SubmitEvent('submit', { bubbles: true, cancelable: true, submitter: sub || null });
        if (this.dispatchEvent(ev)) submitForm(this, sub, false);
    }
    reset() { for (const e of this.elements) if ('defaultValue' in e && e.tagName !== 'BUTTON') e.value = e.defaultValue; }
    checkValidity() { return Array.from(this.elements).every(e => !e.checkValidity || e.checkValidity()); }
    reportValidity() { return this.checkValidity(); }
}
reflect(HTMLFormElement, [['action', 'action', 'url'], 'method', 'name', 'target', 'enctype', ['noValidate', 'novalidate', 'bool'], ['acceptCharset', 'accept-charset', 'string']]);
def('form', HTMLFormElement);

class HTMLLabelElement extends HTMLElement {
    get control() { const f = this.htmlFor; return f ? document.getElementById(f) : this.querySelector('input, select, textarea'); }
    get form() { return formOf(this); }
}
reflect(HTMLLabelElement, [['htmlFor', 'for', 'string']]);
def('label', HTMLLabelElement);

class HTMLScriptElement extends HTMLElement {
    get text() { return this.textContent; }
    set text(v) { this.textContent = v; }
}
reflect(HTMLScriptElement, [['src', 'src', 'url'], 'type', ['async', 'async', 'bool'], ['defer', 'defer', 'bool'], ['noModule', 'nomodule', 'bool'], 'charset', ['crossOrigin', 'crossorigin', 'string'], 'integrity', 'nonce']);
def('script', HTMLScriptElement);

class HTMLLinkElement extends HTMLElement { get sheet() { return null; } }
reflect(HTMLLinkElement, [['href', 'href', 'url'], 'rel', 'type', 'media', 'as', ['crossOrigin', 'crossorigin', 'string'], 'integrity']);
def('link', HTMLLinkElement);

class HTMLStyleElement extends HTMLElement { get sheet() { return { cssRules: [], insertRule() { return 0; }, deleteRule() {} }; } }
def('style', HTMLStyleElement);

class HTMLMediaElement extends HTMLElement {
    play() { return Promise.resolve(); }
    pause() {}
    load() {}
    canPlayType(t) { return /mpeg/.test(t) ? 'maybe' : ''; }
    get paused() { return true; }
    get currentTime() { return 0; }
    set currentTime(v) {}
    get duration() { return NaN; }
    get volume() { return 1; }
    set volume(v) {}
    get muted() { return this.hasAttribute('muted'); }
    set muted(v) { this.toggleAttribute('muted', !!v); }
    get readyState() { return 0; }
}
reflect(HTMLMediaElement, [['src', 'src', 'url'], ['controls', 'controls', 'bool'], ['autoplay', 'autoplay', 'bool'], ['loop', 'loop', 'bool'], 'preload', 'poster']);
def('video audio', HTMLMediaElement);

class HTMLCanvasElement extends HTMLElement {
    getContext() { return null; }
    toDataURL() { return 'data:,'; }
    toBlob(cb) { cb(null); }
}
reflect(HTMLCanvasElement, [['width', 'width', 'int'], ['height', 'height', 'int']]);
def('canvas', HTMLCanvasElement);

class HTMLIFrameElement extends HTMLElement { get contentWindow() { return null; } get contentDocument() { return null; } }
reflect(HTMLIFrameElement, [['src', 'src', 'url'], 'name', 'width', 'height', 'allow', 'loading']);
def('iframe', HTMLIFrameElement);

class HTMLTemplateElement extends HTMLElement {
    get content() {
        const f = document.createDocumentFragment();
        for (const c of this.childNodes) f.appendChild(c.cloneNode(true));
        return f;
    }
}
def('template', HTMLTemplateElement);

class HTMLDetailsElement extends HTMLElement {}
reflect(HTMLDetailsElement, [['open', 'open', 'bool']]);
def('details', HTMLDetailsElement);
class HTMLDialogElement extends HTMLElement {
    show() { this.setAttribute('open', ''); }
    showModal() { this.setAttribute('open', ''); }
    close(v) { this.removeAttribute('open'); this.returnValue = v || ''; this.dispatchEvent(new Event('close')); }
}
reflect(HTMLDialogElement, [['open', 'open', 'bool']]);
def('dialog', HTMLDialogElement);

const simpleTags = { HTMLDivElement: 'div', HTMLSpanElement: 'span', HTMLParagraphElement: 'p', HTMLHeadingElement: 'h1 h2 h3 h4 h5 h6',
    HTMLUListElement: 'ul', HTMLOListElement: 'ol', HTMLLIElement: 'li', HTMLTableElement: 'table', HTMLTableRowElement: 'tr',
    HTMLTableCellElement: 'td th', HTMLTableSectionElement: 'thead tbody tfoot', HTMLBodyElement: 'body', HTMLHeadElement: 'head',
    HTMLHtmlElement: 'html', HTMLBRElement: 'br', HTMLHRElement: 'hr', HTMLPreElement: 'pre', HTMLMetaElement: 'meta',
    HTMLTitleElement: 'title', HTMLFieldSetElement: 'fieldset', HTMLLegendElement: 'legend', HTMLSourceElement: 'source',
    HTMLPictureElement: 'picture', HTMLSlotElement: 'slot', HTMLDataListElement: 'datalist', HTMLOutputElement: 'output',
    HTMLProgressElement: 'progress', HTMLQuoteElement: 'blockquote q', HTMLDListElement: 'dl', HTMLBaseElement: 'base',
    HTMLEmbedElement: 'embed', HTMLObjectElement: 'object', HTMLMapElement: 'map', HTMLTimeElement: 'time',
    HTMLUnknownElement: '' };
const htmlClasses = { HTMLElement, HTMLAnchorElement, HTMLImageElement, HTMLInputElement, HTMLTextAreaElement, HTMLOptionElement,
    HTMLSelectElement, HTMLButtonElement, HTMLFormElement, HTMLLabelElement, HTMLScriptElement, HTMLLinkElement, HTMLStyleElement,
    HTMLMediaElement, HTMLVideoElement: HTMLMediaElement, HTMLAudioElement: HTMLMediaElement, HTMLCanvasElement, HTMLIFrameElement,
    HTMLTemplateElement, HTMLDetailsElement, HTMLDialogElement };
for (const name of Object.keys(simpleTags)) {
    const C = { [name]: class extends HTMLElement {} }[name];
    if (simpleTags[name]) def(simpleTags[name], C);
    htmlClasses[name] = C;
}
TAG_CLASSES['title'].prototype && Object.defineProperty(TAG_CLASSES['title'].prototype, 'text', { get() { return this.textContent; }, set(v) { this.textContent = v; } });

class SVGElement extends Element {}

class DocumentFragment extends Node {
    constructor() { super(); const f = document.createDocumentFragment(); return f; }
    get children() { return list(M.children(this._id, true)); }
    get firstElementChild() { const c = M.children(this._id, true); return W(c.length ? c[0] : null); }
    get childElementCount() { return M.children(this._id, true).length; }
    querySelector(s) { return W(M.query(this._id, String(s), false)); }
    querySelectorAll(s) { return list(M.query(this._id, String(s), true)); }
    getElementById(id) { return this.querySelector('#' + CSS.escape(id)); }
    append(...n) { for (const x of n) this.appendChild(toNode(x)); }
    prepend(...n) { const f = this.firstChild; for (const x of n) this.insertBefore(toNode(x), f); }
    get nodeType() { return 11; }
    get nodeName() { return '#document-fragment'; }
    get parentNode() { return null; }
    replaceChildren(...n) { M.setHtml(this._id, ''); this.append(...n); }
}

/* ---------------- the document ---------------- */

let current = null;                 /* the script running now */
const loaded = { started: false };

class Document extends Node {
    get nodeType() { return 9; }
    get nodeName() { return '#document'; }
    get documentElement() { return W(M.query(M.doc(), 'html', false)); }
    get head() { return W(M.query(M.doc(), 'head', false)); }
    get body() { return W(M.query(M.doc(), 'body', false)); }
    set body(v) {}
    get title() { const t = this.querySelector('title'); return t ? t.textContent.trim().replace(/\s+/g, ' ') : ''; }
    set title(v) {
        let t = this.querySelector('title');
        if (!t) { t = this.createElement('title'); this.head.appendChild(t); }
        t.textContent = v;
        M.setTitle(String(v));
    }
    get parentNode() { return null; }
    get ownerDocument() { return null; }
    get defaultView() { return G; }
    get location() { return location; }
    set location(v) { location.href = v; }
    get URL() { return location.href; }
    get documentURI() { return location.href; }
    get baseURI() { const b = this.querySelector('base[href]'); return b ? resolveURL(b.getAttribute('href'), location.href) : location.href; }
    get domain() { return location.hostname; }
    get referrer() { return ''; }
    get characterSet() { return 'UTF-8'; }
    get charset() { return 'UTF-8'; }
    get inputEncoding() { return 'UTF-8'; }
    get contentType() { return 'text/html'; }
    get compatMode() { return 'CSS1Compat'; }
    get doctype() { return { name: 'html', nodeType: 10 }; }
    get visibilityState() { return 'visible'; }
    get hidden() { return false; }
    hasFocus() { return true; }
    get activeElement() { return this._active || this.body; }
    get currentScript() { return current; }
    get scripts() { return this.querySelectorAll('script'); }
    get forms() { return this.querySelectorAll('form'); }
    get images() { return this.querySelectorAll('img'); }
    get links() { return this.querySelectorAll('a[href], area[href]'); }
    get anchors() { return this.querySelectorAll('a[name]'); }
    get styleSheets() { return []; }
    get fonts() { return { ready: Promise.resolve(), add() {}, check() { return true; }, load() { return Promise.resolve([]); }, addEventListener() {} }; }
    get children() { return list(M.children(M.doc(), true)); }
    get childElementCount() { return 1; }
    get firstElementChild() { return this.documentElement; }
    get scrollingElement() { return this.documentElement; }
    get fullscreenElement() { return null; }
    get pointerLockElement() { return null; }
    get implementation() { return { createHTMLDocument: () => document, hasFeature: () => true }; }
    getElementById(id) { return W(M.byId(String(id))); }
    getElementsByName(n) { return this.querySelectorAll('[name="' + String(n).replace(/"/g, '\\"') + '"]'); }
    querySelector(s) { return W(M.query(M.doc(), String(s), false)); }
    querySelectorAll(s) { return list(M.query(M.doc(), String(s), true)); }
    getElementsByTagName(t) { return list(M.query(M.doc(), String(t), true)); }
    getElementsByTagNameNS(ns, t) { return this.getElementsByTagName(t); }
    getElementsByClassName(c) { return list(M.query(M.doc(), String(c).trim().split(/\s+/).map(x => '.' + x).join(''), true)); }
    createElement(t) { return W(M.create(String(t))); }
    createElementNS(ns, t) { return W(M.create(String(t).replace(/^.*:/, ''))); }
    createTextNode(s) { return W(M.createText(String(s), false)); }
    createComment(s) { return W(M.createText(String(s), true)); }
    createDocumentFragment() {
        const id = M.fragment('');
        const f = Object.create(DocumentFragment.prototype);
        f._id = id;
        f._listeners = null;
        wrappers.set(id, f);
        return f;
    }
    createEvent(kind) {
        const C = { MouseEvents: MouseEvent, MouseEvent, KeyboardEvent, KeyEvents: KeyboardEvent, CustomEvent, UIEvent, UIEvents: UIEvent, FocusEvent }[kind] || Event;
        return new C('');
    }
    createRange() {
        return { setStart() {}, setEnd() {}, collapse() {}, selectNodeContents() {}, setStartBefore() {}, setEndAfter() {},
                 createContextualFragment: h => { const f = this.createDocumentFragment(); const holder = M.fragment(String(h));
                     for (const k of M.children(holder, false)) M.insert(f._id, k, null); return f; },
                 getBoundingClientRect: () => ({ top: 0, left: 0, width: 0, height: 0, right: 0, bottom: 0 }), getClientRects: () => [],
                 cloneRange() { return this; }, detach() {} };
    }
    createTreeWalker(root, what, filter) {
        const all = [root, ...root.querySelectorAll('*')];
        let i = 0;
        return { currentNode: root, nextNode() { i++; return this.currentNode = all[i] || null; }, root };
    }
    importNode(n, deep) { return n.cloneNode(deep); }
    adoptNode(n) { n.remove(); return n; }
    write(...parts) {
        const html = parts.join('');
        if (!current || !current.parentNode) { if (!loaded.done) { const b = this.body; if (b) b.insertAdjacentHTML('beforeend', html); } return; }
        const holder = M.fragment(html);
        const p = current.parentNode._id;
        const after = M.next(current._id);
        for (const k of M.children(holder, false)) M.insert(p, k, after);
    }
    writeln(...parts) { this.write(...parts, '\n'); }
    open() { return this; }
    close() {}
    execCommand() { return false; }
    queryCommandSupported() { return false; }
    getSelection() { return G.getSelection(); }
    elementFromPoint() { return this.body; }
    elementsFromPoint() { return [this.body]; }
    exitFullscreen() { return Promise.resolve(); }
    get cookie() { return Object.keys(cookies).map(k => k + '=' + cookies[k]).join('; '); }
    set cookie(v) {
        const first = String(v).split(';')[0];
        const i = first.indexOf('=');
        if (i <= 0) return;
        const name = first.slice(0, i).trim(), value = first.slice(i + 1).trim();
        if (/;\s*(max-age=0|expires=Thu, 01 Jan 1970)/i.test(v)) delete cookies[name];
        else cookies[name] = value;
    }
    _parentTarget(ev) { return ev && ev.type === 'load' ? null : G; }
}
const cookies = {};

const document = Object.create(Document.prototype);
document._id = M.doc();
document._listeners = null;
document.readyState = 'loading';
wrappers.set(document._id, document);
G.document = document;

/* ---------------- forms: what clicking does ---------------- */

function fieldsOf(form) {
    const out = [];
    for (const e of form.elements) {
        const name = e.getAttribute('name');
        if (!name || e.disabled) continue;
        const t = e.type;
        if (t === 'submit' || t === 'button' || t === 'reset' || t === 'image' || t === 'file' || e.tagName === 'FIELDSET') continue;
        if ((t === 'checkbox' || t === 'radio') && !e.checked) continue;
        out.push([name, t === 'checkbox' || t === 'radio' ? (e.getAttribute('value') ?? 'on') : e.value]);
    }
    return out;
}

function submitForm(form, submitter, events) {
    const pairs = fieldsOf(form);
    if (submitter && submitter.getAttribute && submitter.getAttribute('name')) pairs.push([submitter.getAttribute('name'), submitter.value]);
    const body = new URLSearchParams(pairs).toString();
    const action = (submitter && submitter.getAttribute && submitter.getAttribute('formaction')) || form.getAttribute('action') || location.href;
    const url = resolveURL(action, document.baseURI);
    const method = (form.getAttribute('method') || 'get').toLowerCase();
    if (method === 'post') M.navigate('POST ' + url + '\n' + body);
    else M.navigate(url.replace(/[?#].*$/, '') + '?' + body);
}

function defaultAction(el, ev) {
    /* Done by Web itself when the click came from the mouse: here for el.click(). */
    const a = el.closest('a[href]');
    if (a && !ev._fromWeb) { const h = a.getAttribute('href'); if (h && !/^javascript:/i.test(h)) location.href = resolveURL(h, document.baseURI); else if (h) runCode(decodeURIComponent(h.slice(11)), 'javascript:', null); return; }
    const b = el.closest('button, input[type=submit], input[type=image]');
    if (b && b.form && b.type === 'submit' && !ev._fromWeb) b.form.requestSubmit(b);
    if (el.tagName === 'INPUT' && (el.type === 'checkbox' || el.type === 'radio') && !ev._fromWeb) {
        el.checked = el.type === 'radio' ? true : !el.checked;
        el.dispatchEvent(new Event('input', { bubbles: true }));
        el.dispatchEvent(new Event('change', { bubbles: true }));
    }
    const lab = el.closest('label');
    if (lab && !ev._fromWeb) { const c = lab.control; if (c && c !== el) c.click(); }
}

/* ---------------- window ---------------- */

const location = {
    get href() { return M.url(); },
    set href(v) { M.navigate(resolveURL(String(v), M.url())); },
    assign(v) { this.href = v; },
    replace(v) { this.href = v; },
    reload() { M.navigate(M.url()); },
    toString() { return this.href; },
    get ancestorOrigins() { return []; },
};
for (const k of ['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin']) {
    Object.defineProperty(location, k, {
        get() { try { return new URL(M.url())[k]; } catch (e) { return ''; } },
        set(v) {
            const u = new URL(M.url());
            if (k === 'hash') {
                const old = u.href;
                u.hash = v ? (String(v)[0] === '#' ? v : '#' + v) : '';
                pageURL = u.href;
                M.navigate('#' + u.hash.slice(1));
                G.dispatchEvent(new HashChangeEvent('hashchange', { oldURL: old, newURL: u.href }));
                return;
            }
            u[k] = v;
            this.href = u.href;
        },
        enumerable: true,
    });
}
let pageURL = M.url();

const historyStates = [null];
const history = {
    get length() { return historyStates.length; },
    get state() { return historyStates[historyStates.length - 1]; },
    scrollRestoration: 'auto',
    pushState(s, t, url) { historyStates.push(s); if (url) M.navigate('#push ' + resolveURL(String(url), M.url())); },
    replaceState(s, t, url) { historyStates[historyStates.length - 1] = s; if (url) M.navigate('#replace ' + resolveURL(String(url), M.url())); },
    back() { M.navigate('#back'); },
    forward() { M.navigate('#forward'); },
    go(n) { M.navigate(n < 0 ? '#back' : n > 0 ? '#forward' : M.url()); },
};

/* Timers. */
let timerId = 0;
const timers = new Map();
function addTimer(fn, ms, args, repeat) {
    const id = ++timerId;
    ms = Math.max(0, +ms || 0);
    timers.set(id, { fn, ms, args, repeat, at: M.now() + ms });
    M.timers(true);
    return id;
}
G.setTimeout = (fn, ms, ...args) => addTimer(fn, ms, args, false);
G.setInterval = (fn, ms, ...args) => addTimer(fn, Math.max(10, +ms || 0), args, true);
G.clearTimeout = G.clearInterval = id => { timers.delete(id); if (!timers.size) M.timers(false); };
G.setImmediate = (fn, ...args) => addTimer(fn, 0, args, false);
G.requestAnimationFrame = fn => addTimer(() => fn(M.now()), 16, [], false);
G.cancelAnimationFrame = G.clearTimeout;
G.requestIdleCallback = fn => addTimer(() => fn({ didTimeout: false, timeRemaining: () => 10 }), 1, [], false);
G.cancelIdleCallback = G.clearTimeout;
if (typeof G.queueMicrotask !== 'function') G.queueMicrotask = fn => Promise.resolve().then(fn);

G.__mx_tick = function () {
    const now = M.now();
    const due = [];
    for (const [id, t] of timers) if (t.at <= now) due.push([id, t]);
    due.sort((a, b) => a[1].at - b[1].at || a[0] - b[0]);
    for (const [id, t] of due) {
        if (!timers.has(id)) continue;
        if (t.repeat) t.at = now + t.ms; else timers.delete(id);
        try {
            if (typeof t.fn === 'function') t.fn(...t.args);
            else (0, eval)(String(t.fn));
        } catch (e) { reportError(e); }
    }
    if (!timers.size) M.timers(false);
};

/* The internet: fetch() and XMLHttpRequest, through Web (one request at a time). */
let requestId = 0;
const pending = new Map();
function request(method, url, body) {
    return new Promise((resolve, reject) => {
        const id = ++requestId;
        method = String(method || 'GET').toUpperCase();
        if (!/^(https?:|\/)/.test(url)) { reject(new TypeError('Failed to fetch')); return; }
        if (!M.request(id, method === 'POST' ? 'POST' : 'GET', url, body == null ? null : String(body))) { reject(new TypeError('Failed to fetch')); return; }
        pending.set(id, { resolve, reject });
        M.timers(true);
    });
}
G.__mx_response = function (id, status, url, type, body) {
    const p = pending.get(id);
    if (!p) return;
    pending.delete(id);
    if (status <= 0) p.reject(new TypeError('Failed to fetch'));
    else p.resolve({ status, url, type, body });
};

class Headers {
    constructor(init) {
        this._m = new Map();
        if (init instanceof Headers) init.forEach((v, k) => this.set(k, v));
        else if (Array.isArray(init)) for (const [k, v] of init) this.append(k, v);
        else if (init) for (const k of Object.keys(init)) this.set(k, init[k]);
    }
    append(k, v) { k = k.toLowerCase(); this._m.set(k, this._m.has(k) ? this._m.get(k) + ', ' + v : String(v)); }
    set(k, v) { this._m.set(k.toLowerCase(), String(v)); }
    get(k) { return this._m.has(k.toLowerCase()) ? this._m.get(k.toLowerCase()) : null; }
    has(k) { return this._m.has(k.toLowerCase()); }
    delete(k) { this._m.delete(k.toLowerCase()); }
    forEach(f, t) { for (const [k, v] of this._m) f.call(t, v, k, this); }
    entries() { return this._m.entries(); }
    keys() { return this._m.keys(); }
    values() { return this._m.values(); }
    [Symbol.iterator]() { return this._m.entries(); }
}

class Blob {
    constructor(parts, opts) { this._text = (parts || []).map(p => p instanceof Blob ? p._text : String(p)).join(''); this.type = (opts && opts.type) || ''; }
    get size() { return this._text.length; }
    text() { return Promise.resolve(this._text); }
    arrayBuffer() { return Promise.resolve(new TextEncoder().encode(this._text).buffer); }
    slice(a, b, t) { return new Blob([this._text.slice(a, b)], { type: t }); }
}
class File extends Blob { constructor(parts, name, opts) { super(parts, opts); this.name = name; this.lastModified = Date.now(); } }
class FormData {
    constructor(form) { this._l = form ? fieldsOf(form) : []; }
    append(k, v) { this._l.push([k, String(v)]); }
    set(k, v) { this.delete(k); this.append(k, v); }
    get(k) { const p = this._l.find(p => p[0] === k); return p ? p[1] : null; }
    getAll(k) { return this._l.filter(p => p[0] === k).map(p => p[1]); }
    has(k) { return this._l.some(p => p[0] === k); }
    delete(k) { this._l = this._l.filter(p => p[0] !== k); }
    entries() { return this._l.map(p => p.slice())[Symbol.iterator](); }
    keys() { return this._l.map(p => p[0])[Symbol.iterator](); }
    values() { return this._l.map(p => p[1])[Symbol.iterator](); }
    forEach(f, t) { for (const [k, v] of this._l) f.call(t, v, k, this); }
    [Symbol.iterator]() { return this.entries(); }
}

class Response {
    constructor(body, init) {
        init = init || {};
        this._body = body == null ? '' : body instanceof Blob ? body._text : String(body);
        this.status = init.status === undefined ? 200 : init.status;
        this.statusText = init.statusText || '';
        this.headers = new Headers(init.headers);
        this.url = init.url || '';
        this.redirected = false;
        this.type = 'basic';
        this.bodyUsed = false;
    }
    get ok() { return this.status >= 200 && this.status < 300; }
    text() { this.bodyUsed = true; return Promise.resolve(this._body); }
    json() { this.bodyUsed = true; return Promise.resolve().then(() => JSON.parse(this._body)); }
    blob() { return Promise.resolve(new Blob([this._body], { type: this.headers.get('content-type') || '' })); }
    arrayBuffer() { return Promise.resolve(new TextEncoder().encode(this._body).buffer); }
    formData() { return Promise.resolve(new FormData()); }
    clone() { return new Response(this._body, { status: this.status, headers: this.headers, url: this.url }); }
    get body() { return null; }
    static json(d, init) { return new Response(JSON.stringify(d), Object.assign({ headers: { 'content-type': 'application/json' } }, init)); }
    static error() { return new Response('', { status: 0 }); }
    static redirect(url, status) { return new Response('', { status: status || 302, headers: { location: url } }); }
}
class Request {
    constructor(input, init) {
        init = init || {};
        this.url = input instanceof Request ? input.url : resolveURL(String(input), document.baseURI);
        this.method = (init.method || (input instanceof Request ? input.method : 'GET')).toUpperCase();
        this.headers = new Headers(init.headers || (input instanceof Request ? input.headers : undefined));
        this._body = init.body !== undefined ? init.body : input instanceof Request ? input._body : null;
        this.signal = init.signal || null;
        this.credentials = init.credentials || 'same-origin';
        this.mode = init.mode || 'cors';
    }
    clone() { return new Request(this); }
}
function bodyText(b) {
    if (b == null) return null;
    if (b instanceof URLSearchParams) return b.toString();
    if (b instanceof FormData) return new URLSearchParams(b._l).toString();
    if (b instanceof Blob) return b._text;
    return String(b);
}
G.fetch = function (input, init) {
    const req = new Request(input, init);
    if (req.signal && req.signal.aborted) return Promise.reject(req.signal.reason);
    return request(req.method, req.url, bodyText(req._body)).then(r => {
        if (req.signal && req.signal.aborted) throw req.signal.reason;
        return new Response(r.body, { status: r.status, url: r.url || req.url, headers: { 'content-type': r.type } });
    });
};

class XMLHttpRequest extends EventTarget {
    constructor() {
        super();
        this.readyState = 0; this.status = 0; this.statusText = ''; this.responseText = ''; this.response = '';
        this.responseType = ''; this.responseURL = ''; this.timeout = 0; this.withCredentials = false;
        this.upload = new EventTarget(); this._headers = {}; this._type = '';
    }
    open(method, url, async) {
        this._method = String(method).toUpperCase();
        this._url = resolveURL(String(url), document.baseURI);
        this.readyState = 1;
        this._fire('readystatechange');
    }
    setRequestHeader(k, v) { this._headers[k.toLowerCase()] = v; }
    getResponseHeader(k) { return k.toLowerCase() === 'content-type' ? this._type || null : null; }
    getAllResponseHeaders() { return this._type ? 'content-type: ' + this._type + '\r\n' : ''; }
    overrideMimeType() {}
    abort() { this._aborted = true; this.readyState = 0; this._fire('abort'); }
    _fire(t) {
        const ev = t === 'readystatechange' ? new Event(t) : new ProgressEvent(t);
        this.dispatchEvent(ev);
    }
    send(body) {
        request(this._method, this._url, bodyText(body)).then(r => {
            if (this._aborted) return;
            this.status = r.status;
            this.statusText = r.status === 200 ? 'OK' : '';
            this.responseURL = r.url || this._url;
            this._type = r.type;
            this.responseText = r.body;
            if (this.responseType === 'json') { try { this.response = JSON.parse(r.body); } catch (e) { this.response = null; } }
            else if (this.responseType === 'document') this.response = new DOMParser().parseFromString(r.body, 'text/html');
            else this.response = r.body;
            this.readyState = 2; this._fire('readystatechange');
            this.readyState = 3; this._fire('readystatechange');
            this.readyState = 4; this._fire('readystatechange');
            this._fire('load');
            this._fire('loadend');
        }, () => {
            if (this._aborted) return;
            this.readyState = 4;
            this._fire('readystatechange');
            this._fire('error');
            this._fire('loadend');
        });
    }
}
XMLHttpRequest.UNSENT = 0; XMLHttpRequest.OPENED = 1; XMLHttpRequest.HEADERS_RECEIVED = 2; XMLHttpRequest.LOADING = 3; XMLHttpRequest.DONE = 4;

class DOMParser {
    parseFromString(html, type) {
        const holder = M.fragment(String(html));
        const f = document.createDocumentFragment();
        for (const k of M.children(holder, false)) M.insert(f._id, k, null);
        const d = Object.create(f);
        d.body = f; d.documentElement = f; d.head = f;
        d.getElementById = id => f.querySelector('#' + CSS.escape(id));
        d.getElementsByTagName = t => f.querySelectorAll(t);
        d.title = (f.querySelector('title') || { textContent: '' }).textContent;
        return d;
    }
}

/* Storage: kept on the disk per site. */
function makeStorage(persist) {
    let data = {};
    if (persist) { try { data = JSON.parse(M.storageLoad()) || {}; } catch (e) { data = {}; } }
    const save = () => { if (persist) M.storageSave(JSON.stringify(data)); };
    const api = {
        getItem: k => Object.prototype.hasOwnProperty.call(data, k) ? data[k] : null,
        setItem: (k, v) => { data[String(k)] = String(v); save(); },
        removeItem: k => { delete data[k]; save(); },
        clear: () => { data = {}; save(); },
        key: i => Object.keys(data)[i] ?? null,
    };
    return new Proxy(api, {
        get(t, k) { if (k in api) return api[k]; if (k === 'length') return Object.keys(data).length; return typeof k === 'string' && k in data ? data[k] : undefined; },
        set(t, k, v) { api.setItem(k, v); return true; },
        deleteProperty(t, k) { api.removeItem(k); return true; },
        ownKeys() { return Object.keys(data); },
        has(t, k) { return k in data; },
        getOwnPropertyDescriptor(t, k) { return k in data ? { value: data[k], enumerable: true, configurable: true, writable: true } : undefined; },
    });
}
let local = null;
Object.defineProperty(G, 'localStorage', { get() { return local || (local = makeStorage(true)); }, configurable: true });
G.sessionStorage = makeStorage(false);

/* The console: Web keeps what's printed. */
const fmt = a => {
    if (typeof a === 'string') return a;
    if (a instanceof Error) return a.name + ': ' + a.message;
    if (a instanceof Node) return a.nodeType === 1 ? '<' + a.tagName.toLowerCase() + '>' : String(a.textContent);
    try { return JSON.stringify(a); } catch (e) { return String(a); }
};
const consoleLog = level => (...a) => M.log((level ? level + ': ' : '') + a.map(fmt).join(' '));
G.console = {
    log: consoleLog(''), info: consoleLog(''), debug: consoleLog(''), warn: consoleLog('warning'), error: consoleLog('error'),
    trace: consoleLog('trace'), dir: consoleLog(''), table: consoleLog(''), group: consoleLog(''), groupCollapsed: consoleLog(''),
    groupEnd() {}, time() {}, timeEnd() {}, timeLog() {}, count() {}, countReset() {}, assert(c, ...a) { if (!c) consoleLog('assert')(...a); }, clear() {},
};

G.alert = msg => M.log('alert: ' + msg);
G.confirm = msg => { M.log('confirm: ' + msg); return true; };
G.prompt = (msg, def) => { M.log('prompt: ' + msg); return def === undefined ? '' : String(def); };
G.print = () => {};
G.open = (url) => { if (url) location.href = url; return null; };
G.close = () => {};
G.stop = () => {};
G.focus = () => {};
G.blur = () => {};
G.postMessage = (data) => { setTimeout(() => G.dispatchEvent(new MessageEvent('message', { data, origin: location.origin })), 0); };
G.scrollTo = G.scroll = G.scrollBy = () => {};
G.getSelection = () => ({ toString: () => '', rangeCount: 0, removeAllRanges() {}, addRange() {}, getRangeAt() { return document.createRange(); }, collapse() {} });
G.getComputedStyle = el => {
    const s = parseStyle(el && el.getAttribute ? el.getAttribute('style') : '');
    const t = el && el.tagName ? el.tagName.toLowerCase() : '';
    const display = s.display || (el && el.hidden ? 'none' : /^(span|a|b|i|em|strong|img|input|button|select|label|code|small)$/.test(t) ? 'inline' : 'block');
    const api = { getPropertyValue: k => k === 'display' ? display : s[k] || '' };
    return new Proxy(api, { get(o, k) { if (k in api) return api[k]; if (k === 'display') return display; if (k === 'visibility') return s.visibility || 'visible'; return typeof k === 'string' ? s[kebab(k)] || '' : undefined; } });
};
G.matchMedia = q => ({ matches: /prefers-color-scheme:\s*light|min-width:\s*([0-9]+)px/.test(q) ? (/min-width:\s*([0-9]+)px/.exec(q) ? +/min-width:\s*([0-9]+)px/.exec(q)[1] <= G.innerWidth : true) : /max-width:\s*([0-9]+)px/.test(q) ? +/max-width:\s*([0-9]+)px/.exec(q)[1] >= G.innerWidth : false,
    media: q, onchange: null, addListener() {}, removeListener() {}, addEventListener() {}, removeEventListener() {}, dispatchEvent() { return true; } });
G.innerWidth = 1024; G.innerHeight = 700; G.outerWidth = 1280; G.outerHeight = 720;
G.devicePixelRatio = 1; G.scrollX = G.scrollY = G.pageXOffset = G.pageYOffset = 0;
G.screen = { width: 1280, height: 720, availWidth: 1280, availHeight: 720, colorDepth: 24, pixelDepth: 24, orientation: { type: 'landscape-primary', angle: 0, addEventListener() {} } };
G.screenX = G.screenY = G.screenLeft = G.screenTop = 0;
G.navigator = {
    userAgent: 'Mozilla/5.0 (MatrixOS 2.0; x86) MatrixWeb/2.0 (KHTML, like Gecko)', appName: 'Netscape', appVersion: '5.0 (MatrixOS)',
    appCodeName: 'Mozilla', product: 'Gecko', vendor: 'MatrixOS Co.', platform: 'MatrixOS', language: 'en-US', languages: ['en-US', 'en'],
    onLine: true, cookieEnabled: true, doNotTrack: '1', hardwareConcurrency: 1, maxTouchPoints: 0, webdriver: false, pdfViewerEnabled: false,
    plugins: [], mimeTypes: [], javaEnabled: () => false, sendBeacon: () => true, vibrate: () => false,
    clipboard: { writeText: () => Promise.resolve(), readText: () => Promise.resolve('') },
    serviceWorker: undefined, geolocation: { getCurrentPosition(ok, err) { if (err) err({ code: 1, message: 'denied' }); }, watchPosition() { return 0; }, clearWatch() {} },
    permissions: { query: () => Promise.resolve({ state: 'denied', addEventListener() {} }) },
    mediaDevices: undefined, userAgentData: undefined, connection: { effectiveType: '3g', downlink: 1, saveData: false, addEventListener() {} },
};
G.location = location;
G.history = history;
G.performance = { now: () => M.now(), timeOrigin: Date.now(), mark() {}, measure() {}, getEntriesByType: () => [], getEntriesByName: () => [], getEntries: () => [], clearMarks() {}, clearMeasures() {}, timing: { navigationStart: Date.now() } };
G.crypto = {
    getRandomValues(a) { for (let i = 0; i < a.length; i++) a[i] = Math.floor(Math.random() * 4294967296); return a; },
    randomUUID() { const h = '0123456789abcdef'; let s = ''; for (let i = 0; i < 36; i++) s += i === 8 || i === 13 || i === 18 || i === 23 ? '-' : i === 14 ? '4' : h[Math.random() * 16 | 0]; return s; },
    subtle: {},
};
G.CSS = { supports: () => false, escape: s => String(s).replace(/([^a-zA-Z0-9_ -￿-])/g, '\\$1') };

/* Observers: told once that everything is visible, then quiet. */
class MutationObserver { constructor(cb) { this._cb = cb; } observe() {} disconnect() {} takeRecords() { return []; } }
class IntersectionObserver {
    constructor(cb, opts) { this._cb = cb; this.root = null; this.rootMargin = '0px'; this.thresholds = [0]; }
    observe(el) {
        setTimeout(() => {
            try { this._cb([{ target: el, isIntersecting: true, intersectionRatio: 1, boundingClientRect: el.getBoundingClientRect(), intersectionRect: el.getBoundingClientRect(), rootBounds: null, time: M.now() }], this); }
            catch (e) { reportError(e); }
        }, 0);
    }
    unobserve() {} disconnect() {} takeRecords() { return []; }
}
class ResizeObserver { constructor(cb) {} observe() {} unobserve() {} disconnect() {} }
class PerformanceObserver { constructor() {} observe() {} disconnect() {} }
PerformanceObserver.supportedEntryTypes = [];

G.customElements = { _d: {}, define(n, c) { this._d[n] = c; }, get(n) { return this._d[n]; }, whenDefined: () => Promise.resolve(), upgrade() {} };

/* Text <-> bytes, base64. */
class TextEncoder {
    get encoding() { return 'utf-8'; }
    encode(s) {
        s = String(s === undefined ? '' : s);
        const out = [];
        for (const ch of s) {
            let c = ch.codePointAt(0);
            if (c < 0x80) out.push(c);
            else if (c < 0x800) out.push(0xC0 | c >> 6, 0x80 | c & 63);
            else if (c < 0x10000) out.push(0xE0 | c >> 12, 0x80 | c >> 6 & 63, 0x80 | c & 63);
            else out.push(0xF0 | c >> 18, 0x80 | c >> 12 & 63, 0x80 | c >> 6 & 63, 0x80 | c & 63);
        }
        return new Uint8Array(out);
    }
}
class TextDecoder {
    constructor(label) { this.encoding = 'utf-8'; }
    decode(b) {
        if (!b) return '';
        const a = b instanceof ArrayBuffer ? new Uint8Array(b) : new Uint8Array(b.buffer || b, b.byteOffset || 0, b.byteLength || b.length);
        let s = '';
        for (let i = 0; i < a.length;) {
            const c = a[i++];
            if (c < 0x80) s += String.fromCharCode(c);
            else if (c < 0xE0) s += String.fromCharCode((c & 31) << 6 | a[i++] & 63);
            else if (c < 0xF0) { s += String.fromCharCode((c & 15) << 12 | (a[i] & 63) << 6 | a[i + 1] & 63); i += 2; }
            else { s += String.fromCodePoint((c & 7) << 18 | (a[i] & 63) << 12 | (a[i + 1] & 63) << 6 | a[i + 2] & 63); i += 3; }
        }
        return s;
    }
}
const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
G.btoa = s => {
    s = String(s);
    let out = '';
    for (let i = 0; i < s.length; i += 3) {
        const a = s.charCodeAt(i), b = s.charCodeAt(i + 1), c = s.charCodeAt(i + 2);
        if (a > 255 || b > 255 || c > 255) throw new DOMException('Invalid character', 'InvalidCharacterError');
        const n = a << 16 | (b || 0) << 8 | (c || 0);
        out += B64[n >> 18 & 63] + B64[n >> 12 & 63] + (i + 1 < s.length ? B64[n >> 6 & 63] : '=') + (i + 2 < s.length ? B64[n & 63] : '=');
    }
    return out;
};
G.atob = s => {
    s = String(s).replace(/[\s=]/g, '');
    let out = '', bits = 0, n = 0;
    for (const ch of s) {
        const v = B64.indexOf(ch === '-' ? '+' : ch === '_' ? '/' : ch);
        if (v < 0) throw new DOMException('Invalid character', 'InvalidCharacterError');
        n = n << 6 | v; bits += 6;
        if (bits >= 8) { bits -= 8; out += String.fromCharCode(n >> bits & 255); }
    }
    return out;
};
G.structuredClone = v => v === undefined ? undefined : JSON.parse(JSON.stringify(v));
G.reportError = reportError;

G.Image = function (w, h) { const i = document.createElement('img'); if (w) i.width = w; if (h) i.height = h; return i; };
G.Audio = function (src) { const a = document.createElement('audio'); if (src) a.src = src; return a; };

Object.assign(G, {
    window: G, self: G, top: G, parent: G, frames: G, globalThis: G, frameElement: null, opener: null, closed: false, name: '',
    isSecureContext: true, origin: location.origin, length: 0, status: '', defaultStatus: '', event: undefined,
    URL, URLSearchParams, Event, CustomEvent, UIEvent, MouseEvent, PointerEvent, KeyboardEvent, FocusEvent, InputEvent,
    SubmitEvent, ProgressEvent, ErrorEvent, PopStateEvent, HashChangeEvent, MessageEvent, StorageEvent, WheelEvent, TouchEvent,
    AnimationEvent, TransitionEvent, EventTarget, AbortController, AbortSignal, DOMException, Node, CharacterData, Text, Comment,
    Element, SVGElement, DocumentFragment, Document, HTMLDocument: Document, DOMTokenList, Headers, Response, Request, Blob, File, FormData,
    XMLHttpRequest, DOMParser, MutationObserver, IntersectionObserver, ResizeObserver, PerformanceObserver, TextEncoder, TextDecoder,
    NodeList: Array, HTMLCollection: Array, NodeFilter: { SHOW_ALL: -1, SHOW_ELEMENT: 1, SHOW_TEXT: 4, FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3 },
    Window: function Window() {}, Location: function Location() {}, Navigator: function Navigator() {}, Storage: function Storage() {},
    CSSStyleDeclaration: function CSSStyleDeclaration() {}, ShadowRoot: function ShadowRoot() {},
});
Object.assign(G, htmlClasses);

/* The window is an EventTarget too. */
for (const k of ['addEventListener', 'removeEventListener', 'dispatchEvent'])
    G[k] = EventTarget.prototype[k].bind(G);
G._listeners = null;
G._parentTarget = () => null;
for (const n of EVENT_NAMES) {
    Object.defineProperty(G, 'on' + n, {
        get() { if (n === 'load' || n === 'error' || n === 'focus' || n === 'blur' || n === 'scroll' || n === 'resize') { const b = document.body; } return (G._on && G._on[n]) || null; },
        set(v) { if (!G._on) G._on = {}; G._on[n] = typeof v === 'function' ? v : null; },
        configurable: true,
    });
}
Object.defineProperty(G, 'onerror', { get() { return (G._on && G._on.error) || null; }, set(v) { if (!G._on) G._on = {}; G._on.error = v; }, configurable: true });

/* ---------------- from Web to the page ---------------- */

G.__mx_current = id => { current = id === null ? null : W(id); if (current) ranScripts.add(current); loaded.started = true; };

G.__mx_ready = () => {
    loaded.done = true;
    document.readyState = 'interactive';
    document.dispatchEvent(new Event('readystatechange'));
    document.dispatchEvent(new Event('DOMContentLoaded', { bubbles: true }));
    document.readyState = 'complete';
    document.dispatchEvent(new Event('readystatechange'));
    /* <body onload="..."> */
    const b = document.body;
    const code = b && b.getAttribute('onload');
    const ev = new Event('load');
    if (code && !(G._on && G._on.load)) { try { new Function('event', code).call(G, ev); } catch (e) { reportError(e); } }
    G.dispatchEvent(ev);
    G.dispatchEvent(new Event('pageshow'));
};

const KEY_NAMES = { 10: 'Enter', 13: 'Enter', 8: 'Backspace', 9: 'Tab', 27: 'Escape', 0x7F: 'Delete', 0x11: 'ArrowUp', 0x12: 'ArrowDown',
    0x13: 'ArrowLeft', 0x14: 'ArrowRight', 0x02: 'Home', 0x05: 'End', 0x0E: 'PageUp', 0x0F: 'PageDown', 32: ' ' };
const KEY_CODES = { Enter: 13, Backspace: 8, Tab: 9, Escape: 27, Delete: 46, ArrowUp: 38, ArrowDown: 40, ArrowLeft: 37, ArrowRight: 39, Home: 36, End: 35, PageUp: 33, PageDown: 34, ' ': 32 };

G.__mx_dispatch = (type, id, extra) => {
    let target = id >= 0 ? W(id) : document.body;
    while (target && target.nodeType !== 1 && target !== document) target = target.parentNode;
    if (!target) target = document.body || document;
    let ev;
    if (type === 'click') {
        for (const t of ['pointerdown', 'mousedown', 'pointerup', 'mouseup']) target.dispatchEvent(new MouseEvent(t, { bubbles: true, cancelable: true, button: 0 }));
        ev = new MouseEvent('click', { bubbles: true, cancelable: true, button: 0, detail: 1 });
        ev._fromWeb = true;
        const ok = target.dispatchEvent(ev);
        if (!ok) return true;
        /* javascript: links */
        const a = target.closest && target.closest('a[href]');
        if (a) {
            const h = a.getAttribute('href');
            if (/^javascript:/i.test(h)) { runCode(decodeURIComponent(h.slice(11)), 'javascript:', null); return true; }
            if (h === '#' || h === '') return true;
        }
        /* <label>: the field it's for */
        const lab = target.closest && target.closest('label');
        if (lab && lab.control && lab.control !== target) { M.focus(lab.control._id); }
        /* <button type="button"> does nothing more */
        const b = target.closest && target.closest('button');
        if (b && b.type === 'button') return true;
        return false;
    }
    if (type === 'submit') {
        ev = new SubmitEvent('submit', { bubbles: true, cancelable: true });
        return !target.dispatchEvent(ev);
    }
    if (type === 'input') {
        target.dispatchEvent(new InputEvent('input', { bubbles: true }));
        target.dispatchEvent(new Event('change', { bubbles: true }));
        return false;
    }
    if (type === 'keydown') {
        const key = KEY_NAMES[extra] || (extra > 32 && extra < 127 ? String.fromCharCode(extra) : 'Unidentified');
        const keyCode = KEY_CODES[key] || (key.length === 1 ? key.toUpperCase().charCodeAt(0) : 0);
        const init = { bubbles: true, cancelable: true, key, code: key.length === 1 ? 'Key' + key.toUpperCase() : key, keyCode };
        const down = target.dispatchEvent(new KeyboardEvent('keydown', init));
        if (down && key.length === 1) target.dispatchEvent(new KeyboardEvent('keypress', Object.assign({ charCode: key.charCodeAt(0) }, init)));
        target.dispatchEvent(new KeyboardEvent('keyup', init));
        return !down;
    }
    ev = new Event(type, { bubbles: true, cancelable: true });
    return !target.dispatchEvent(ev);
};
})();
