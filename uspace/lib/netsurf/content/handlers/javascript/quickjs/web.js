/*
 * Web interfaces for scripts of pages. The first argument has functions of
 * runtime.c and dom.c which pages must not see, the second is the global object.
 */
(function (ns, window) {
'use strict';

const HTML = 'http://www.w3.org/1999/xhtml';
const listeners = Symbol('listeners');
const state = Symbol('state');
const { log, now, request, rect: nodeRect, style: nodeStyle, view } = ns;
let document = null;

/* Helpers -----------------------------------------------------------------*/

/** Copy properties with their getters. */
const define = (object, props) => {
	for (const key of Reflect.ownKeys(props)) {
		const d = Object.getOwnPropertyDescriptor(props, key);
		d.enumerable = typeof key === 'string';
		d.configurable = true;
		Object.defineProperty(object, key, d);
	}
	return object;
};
/** Add properties which are not listed to the window. */
const expose = (props) => {
	for (const key of Object.keys(props)) {
		Object.defineProperty(window, key, { value: props[key],
			writable: true, configurable: true, enumerable: false });
	}
};
const illegal = () => { throw new TypeError('Illegal constructor'); };
const tagged = (c, name = c.name) => Object.defineProperty(c.prototype,
	Symbol.toStringTag, { value: name, configurable: true });
const camel = (s) => s.replace(/-([a-z])/g, (m, c) => c.toUpperCase());
const dashed = (s) => s.replace(/[A-Z]/g, (c) => '-' + c.toLowerCase());
/** Get private data of an object, such as handlers. */
const stateOf = (object) => {
	if (!object[state]) {
		Object.defineProperty(object, state, { value: {} });
	}
	return object[state];
};

const codes = { IndexSizeError: 1, HierarchyRequestError: 3,
	WrongDocumentError: 4, InvalidCharacterError: 5,
	NoModificationAllowedError: 7, NotFoundError: 8, NotSupportedError: 9,
	InvalidStateError: 11, SyntaxError: 12, InvalidAccessError: 15,
	SecurityError: 18, NetworkError: 19, AbortError: 20,
	QuotaExceededError: 22, TimeoutError: 23, DataCloneError: 25 };

class DOMException extends Error {
	#name;
	constructor(message = '', name = 'Error') {
		super(message);
		this.#name = name;
	}
	get name() { return this.#name; }
	get code() { return codes[this.#name] || 0; }
}
tagged(DOMException);
ns.error = (message, name) => new DOMException(name === 'SyntaxError' ?
	`'${message}' is not a valid selector` : message, name);

/* Events ------------------------------------------------------------------*/

const origin = now();

class Event {
	#type; #bubbles; #cancelable; #composed;
	constructor(type, init = {}) {
		if (arguments.length === 0) {
			throw new TypeError('An event needs a type');
		}
		init = init || {};
		this.#type = String(type);
		this.#bubbles = !!init.bubbles;
		this.#cancelable = !!init.cancelable;
		this.#composed = !!init.composed;
		Object.defineProperty(this, state, { value: { target: null,
			current: null, phase: 0, prevented: false, stop: false,
			stopNow: false, trusted: false, path: [], passive: false,
			busy: false, atTarget: false } });
		Object.defineProperty(this, 'timeStamp',
			{ value: now() - origin, enumerable: true });
	}
	get type() { return this.#type; }
	get bubbles() { return this.#bubbles; }
	get cancelable() { return this.#cancelable; }
	get composed() { return this.#composed; }
	get target() { return this[state].target; }
	get srcElement() { return this[state].target; }
	get currentTarget() { return this[state].current; }
	get eventPhase() { return this[state].phase; }
	get isTrusted() { return this[state].trusted; }
	get defaultPrevented() { return this[state].prevented; }
	get returnValue() { return !this[state].prevented; }
	set returnValue(v) { if (!v) this.preventDefault(); }
	get cancelBubble() { return this[state].stop; }
	set cancelBubble(v) { if (v) this[state].stop = true; }
	composedPath() { return this[state].path.slice(); }
	preventDefault() {
		if (this.#cancelable && !this[state].passive) {
			this[state].prevented = true;
		}
	}
	stopPropagation() { this[state].stop = true; }
	stopImmediatePropagation() {
		this[state].stop = this[state].stopNow = true;
	}
	initEvent(type, bubbles = false, cancelable = false) {
		if (this[state].busy) return;
		this.#type = String(type);
		this.#bubbles = !!bubbles;
		this.#cancelable = !!cancelable;
		Object.assign(this[state], { prevented: false, stop: false,
			stopNow: false });
	}
}
tagged(Event);
for (const [name, value] of Object.entries({ NONE: 0, CAPTURING_PHASE: 1,
		AT_TARGET: 2, BUBBLING_PHASE: 3 })) {
	Event[name] = Event.prototype[name] = value;
}

/** Make a class of events with more properties. */
const eventClass = (name, base, fields) => {
	const c = { [name]: class extends base {
		constructor(type, init = {}) {
			super(type, init);
			init = init || {};
			for (const key in fields) {
				this[key] = init[key] !== undefined ?
					init[key] : fields[key];
			}
		}
	} }[name];
	tagged(c, name);
	return c;
};
const modifiers = { ctrlKey: false, shiftKey: false, altKey: false,
	metaKey: false };
const ViewEvent = class extends Event {
	constructor(type, init = {}) {
		super(type, init);
		const view = init ? init.view : undefined;
		if (view !== undefined && view !== null && view !== window) {
			throw new TypeError('The view is not a window');
		}
	}
};
const UIEvent = eventClass('UIEvent', ViewEvent, { view: null, detail: 0,
	which: 0 });
Object.setPrototypeOf(UIEvent.prototype, Event.prototype);
const MouseEvent = eventClass('MouseEvent', UIEvent, { ...modifiers,
	screenX: 0, screenY: 0, clientX: 0, clientY: 0, button: 0, buttons: 0,
	relatedTarget: null, movementX: 0, movementY: 0 });
define(MouseEvent.prototype, {
	get x() { return this.clientX; },
	get y() { return this.clientY; },
	get pageX() { return this.clientX + view()[2]; },
	get pageY() { return this.clientY + view()[3]; },
	get offsetX() { return this.clientX - boxOf(this.target).x; },
	get offsetY() { return this.clientY - boxOf(this.target).y; },
	getModifierState(key) {
		return !!{ Control: this.ctrlKey, Shift: this.shiftKey,
			Alt: this.altKey, Meta: this.metaKey }[key];
	},
	initMouseEvent(type, bubbles, cancelable, view, detail, screenX,
			screenY, clientX, clientY, ctrlKey, altKey, shiftKey,
			metaKey, button, relatedTarget) {
		this.initEvent(type, bubbles, cancelable);
		Object.assign(this, { view, detail, screenX, screenY, clientX,
			clientY, ctrlKey, altKey, shiftKey, metaKey, button,
			relatedTarget });
	}
});
const PointerEvent = eventClass('PointerEvent', MouseEvent, { pointerId: 1,
	width: 1, height: 1, pressure: 0, tiltX: 0, tiltY: 0,
	pointerType: 'mouse', isPrimary: true });
const WheelEvent = eventClass('WheelEvent', MouseEvent, { deltaX: 0,
	deltaY: 0, deltaZ: 0, deltaMode: 0 });
const DragEvent = eventClass('DragEvent', MouseEvent, { dataTransfer: null });
const KeyboardEvent = eventClass('KeyboardEvent', UIEvent, { ...modifiers,
	key: '', code: '', location: 0, repeat: false, isComposing: false,
	keyCode: 0, charCode: 0 });
define(KeyboardEvent.prototype, {
	getModifierState: MouseEvent.prototype.getModifierState });
const FocusEvent = eventClass('FocusEvent', UIEvent, { relatedTarget: null });
const InputEvent = eventClass('InputEvent', UIEvent, { data: null,
	inputType: '', isComposing: false });
const CompositionEvent = eventClass('CompositionEvent', UIEvent, { data: '' });
const CustomEvent = eventClass('CustomEvent', Event, { detail: null });
define(CustomEvent.prototype, {
	initCustomEvent(type, bubbles, cancelable, detail) {
		this.initEvent(type, bubbles, cancelable);
		this.detail = detail;
	} });
const MessageEvent = eventClass('MessageEvent', Event, { data: null,
	origin: '', lastEventId: '', source: null, ports: [] });
const CloseEvent = eventClass('CloseEvent', Event, { wasClean: false,
	code: 0, reason: '' });
const ErrorEvent = eventClass('ErrorEvent', Event, { message: '',
	filename: '', lineno: 0, colno: 0, error: null });
const PromiseRejectionEvent = eventClass('PromiseRejectionEvent', Event,
	{ promise: null, reason: undefined });
const PopStateEvent = eventClass('PopStateEvent', Event, { state: null });
const HashChangeEvent = eventClass('HashChangeEvent', Event, { oldURL: '',
	newURL: '' });
const ProgressEvent = eventClass('ProgressEvent', Event, {
	lengthComputable: false, loaded: 0, total: 0 });
const SubmitEvent = eventClass('SubmitEvent', Event, { submitter: null });
const FormDataEvent = eventClass('FormDataEvent', Event, { formData: null });
const StorageEvent = eventClass('StorageEvent', Event, { key: null,
	oldValue: null, newValue: null, url: '', storageArea: null });
const TransitionEvent = eventClass('TransitionEvent', Event, {
	propertyName: '', elapsedTime: 0, pseudoElement: '' });
const AnimationEvent = eventClass('AnimationEvent', Event, {
	animationName: '', elapsedTime: 0, pseudoElement: '' });
const PageTransitionEvent = eventClass('PageTransitionEvent', Event, {
	persisted: false });
const MediaQueryListEvent = eventClass('MediaQueryListEvent', Event,
	{ matches: false, media: '' });

const handlerTexts = new Map();
/** Get a function from an attribute such as onclick. */
const fromAttribute = (element, name) => {
	const text = element.getAttribute(name);

	if (text === null) return null;
	let f = handlerTexts.get(text);
	if (!f) {
		try {
			f = new Function('event',
				`with (document) { with (this) { ${text}\n} }`);
		} catch (e) {
			ns.report(e);
			f = () => undefined;
		}
		handlerTexts.set(text, f);
	}
	return f;
};

/** Events of the window whose handlers are written as attributes of body. */
const bodyEvents = new Set(['afterprint', 'beforeprint', 'beforeunload', 'blur',
	'error', 'focus', 'hashchange', 'load', 'message', 'offline', 'online',
	'pagehide', 'pageshow', 'popstate', 'resize', 'scroll', 'storage',
	'unload']);

/** Call what was set as onclick and so on. */
const callHandler = (target, event) => {
	const name = 'on' + event.type;
	let f = target[state] && target[state][name];

	if (f === undefined && target.nodeType === 1) {
		f = fromAttribute(target, name);
	} else if (f === undefined && target === window &&
			bodyEvents.has(event.type) && document.body) {
		f = fromAttribute(document.body, name);
	}
	if (typeof f !== 'function') return;
	try {
		if (event.type === 'error' && target === window) {
			if (f.call(target, event.message, event.filename,
				event.lineno, event.colno, event.error) ===
				true) event.preventDefault();
		} else if (f.call(target, event) === false) {
			event.preventDefault();
		}
	} catch (e) {
		ns.report(e);
	}
};

/** Call listeners of one target. */
const invoke = (target, event, capture) => {
	const s = event[state];
	const list = target[listeners] && target[listeners].get(event.type);

	s.current = target;
	for (const l of list ? list.slice() : []) {
		if (l.removed || l.capture !== capture) continue;
		if (l.once) target.removeEventListener(event.type, l.callback,
			l.capture);
		s.passive = l.passive;
		try {
			if (typeof l.callback === 'function') {
				l.callback.call(target, event);
			} else {
				l.callback.handleEvent(event);
			}
		} catch (e) {
			ns.report(e);
		}
		s.passive = false;
		if (s.stopNow) return;
	}
	if (!capture) callHandler(target, event);
};

/** Send an event, false if its default action was prevented. */
const dispatch = (target, event) => {
	const s = event[state];
	const path = [target];

	if (s.busy) {
		throw new DOMException('The event is already being sent',
			'InvalidStateError');
	}
	if (target instanceof Node) {
		for (let n = target.parentNode; n; n = n.parentNode) {
			path.push(n);
		}
		if (path[path.length - 1] === document &&
				event.type !== 'load') path.push(window);
	}
	s.busy = true;
	s.target = target;
	s.path = path;
	s.phase = 1;
	for (let i = path.length - 1; i > 0 && !s.stop; i--) {
		invoke(path[i], event, true);
	}
	s.phase = 2;
	if (!s.stop) invoke(target, event, true);
	if (!s.stop) invoke(target, event, false);
	s.phase = 3;
	for (let i = 1; event.bubbles && i < path.length && !s.stop; i++) {
		invoke(path[i], event, false);
	}
	s.phase = 0;
	s.current = null;
	s.busy = s.stop = s.stopNow = false;
	return !s.prevented;
};
/** Make and send an event of the browser. */
const fire = (target, type, Class, init = {}) => {
	const e = new Class(type, { bubbles: true, ...init });
	e[state].trusted = true;
	return dispatch(target, e);
};

/* Events which are made of other ones of the browser */
const sources = { pointerdown: 'mousedown', pointerup: 'mouseup',
	mouseover: 'mousemove', mouseout: 'mousemove', mouseenter: 'mousemove',
	mouseleave: 'mousemove', pointermove: 'mousemove',
	pointerover: 'mousemove', pointerout: 'mousemove',
	pointerenter: 'mousemove', pointerleave: 'mousemove',
	keypress: 'keydown', keyup: 'keydown' };
const waitFor = (type) => ns.listen(sources[type] || type);

class EventTarget {
	addEventListener(type, callback, options) {
		const self = this || window;
		if (callback === null || callback === undefined) return;
		if (typeof callback !== 'function' &&
				typeof callback !== 'object') {
			throw new TypeError('The listener is not a function');
		}
		const o = typeof options === 'object' && options ? options :
			{ capture: !!options };
		const capture = !!o.capture;
		type = String(type);
		if (o.signal && o.signal.aborted) return;
		if (!self[listeners]) {
			Object.defineProperty(self, listeners,
				{ value: new Map() });
		}
		let list = self[listeners].get(type);
		if (!list) self[listeners].set(type, list = []);
		if (list.some((l) => l.callback === callback &&
				l.capture === capture)) return;
		list.push({ callback, capture, once: !!o.once,
			passive: !!o.passive, removed: false });
		waitFor(type);
		if (o.signal) {
			o.signal.addEventListener('abort', () =>
				self.removeEventListener(type, callback,
					capture), { once: true });
		}
	}
	removeEventListener(type, callback, options) {
		const self = this || window;
		const list = self[listeners] && self[listeners].get(String(type));
		const capture = typeof options === 'object' && options ?
			!!options.capture : !!options;
		if (!list) return;
		const i = list.findIndex((l) => l.callback === callback &&
			l.capture === capture);
		if (i >= 0) {
			list[i].removed = true;
			list.splice(i, 1);
		}
	}
	dispatchEvent(event) {
		if (!(event instanceof Event)) {
			throw new TypeError('This is not an event');
		}
		event[state].trusted = false;
		/* A click of a script does the same as one of the user */
		if (event.type === 'click' && event instanceof MouseEvent &&
			this instanceof Element) return activate(this, event);
		return dispatch(this || window, event);
	}
}
tagged(EventTarget);

/** Add properties such as onclick. */
const handlers = (proto, names) => {
	for (const name of names) {
		const key = 'on' + name;
		Object.defineProperty(proto, key, { configurable: true,
			enumerable: true,
			get() {
				const s = this[state];
				if (s && s[key] !== undefined) return s[key];
				return this.nodeType === 1 ?
					fromAttribute(this, key) : null;
			},
			set(f) {
				stateOf(this)[key] = typeof f === 'function' ?
					f : null;
				waitFor(name);
			} });
	}
};

class AbortSignal extends EventTarget {
	constructor(key) {
		if (key !== state) illegal();
		super();
		this.aborted = false;
		this.reason = undefined;
	}
	throwIfAborted() { if (this.aborted) throw this.reason; }
	static abort(reason) {
		const c = new AbortController();
		c.abort(reason);
		return c.signal;
	}
	static timeout(ms) {
		const c = new AbortController();
		window.setTimeout(() => c.abort(new DOMException(
			'The time is over', 'TimeoutError')), ms);
		return c.signal;
	}
	static any(signals) {
		const c = new AbortController();
		for (const s of signals) {
			if (s.aborted) { c.abort(s.reason); break; }
			s.addEventListener('abort', () => c.abort(s.reason));
		}
		return c.signal;
	}
}
tagged(AbortSignal);
handlers(AbortSignal.prototype, ['abort']);
class AbortController {
	constructor() { this.signal = new AbortSignal(state); }
	abort(reason) {
		const s = this.signal;
		if (s.aborted) return;
		s.aborted = true;
		s.reason = reason !== undefined ? reason : new DOMException(
			'The operation was aborted', 'AbortError');
		dispatch(s, new Event('abort'));
	}
}
tagged(AbortController);

/* Nodes -------------------------------------------------------------------*/

/* Lists are objects of the engine, they follow changes of the document */
class NodeList {
	constructor() { illegal(); }
	get length() { return ns.listLength(this); }
	item(i) { return this[i] ?? null; }
}
class HTMLCollection {
	constructor() { illegal(); }
	get length() { return ns.listLength(this); }
	item(i) { return this[i] ?? null; }
	namedItem(name) { return findNamed.call(this, String(name)) ?? null; }
}
const findNamed = function (name) {
	if (name === '') return undefined;
	return ns.readList(this).find((n) => n.getAttribute('id') === name ||
		n.getAttribute('name') === name);
};
for (const c of [NodeList, HTMLCollection]) {
	tagged(c);
	for (const key of ['forEach', 'entries', 'keys', 'values',
			Symbol.iterator]) {
		if (c === HTMLCollection && key !== Symbol.iterator) continue;
		Object.defineProperty(c.prototype, key, {
			value: Array.prototype[key === Symbol.iterator ? 'values' :
				key], writable: true, configurable: true,
			enumerable: typeof key === 'string' });
	}
}
class RadioNodeList extends NodeList {
	get value() {
		return ns.readList(this).find((n) => n.type === 'radio' &&
			n.checked)?.value ?? '';
	}
	set value(v) {
		const n = ns.readList(this).find((x) => x.type === 'radio' &&
			x.value === String(v));
		if (n) n.checked = true;
	}
}
tagged(RadioNodeList);
/** Make a list of an array, or of a function which makes it again. */
const asList = (nodes) => ns.makeList(NodeList.prototype, nodes);
const collection = (nodes) => ns.makeList(HTMLCollection.prototype, nodes,
	findNamed);

/** Trees have an order too, it is only always the same */
const orders = new WeakMap();
let lastOrder = 0;
const orderOf = (root) => {
	if (!orders.has(root)) orders.set(root, ++lastOrder);
	return orders.get(root);
};
class Node extends EventTarget {
	constructor() { illegal(); super(); }
	get childNodes() {
		return asList(() => listChildren.call(this, false));
	}
	get isConnected() {
		return document !== null && document.contains(this);
	}
	get baseURI() { return ns.url(true); }
	hasChildNodes() { return this.firstChild !== null; }
	getRootNode() {
		let n = this;
		while (n.parentNode) n = n.parentNode;
		return n;
	}
	isSameNode(other) { return this === other; }
	isEqualNode(other) {
		return !!other && this.nodeType === other.nodeType &&
			(this.nodeType === 1 ? this.outerHTML === other.outerHTML :
			this.nodeValue === other.nodeValue);
	}
	normalize() {
		let n = this.firstChild;
		while (n) {
			const next = n.nextSibling;
			if (n.nodeType !== 3) {
				n.normalize();
			} else if (n.data === '') {
				n.remove();
			} else if (next && next.nodeType === 3) {
				n.data += next.data;
				next.remove();
				continue;
			}
			n = next;
		}
	}
	compareDocumentPosition(other) {
		const up = (n) => {
			const list = [];
			for (; n; n = n.parentNode) list.unshift(n);
			return list;
		};
		if (this === other) return 0;
		if (!(other instanceof Node)) throw new TypeError(
			'This is not a node');
		if (this.contains(other)) return 20;
		if (other.contains(this)) return 10;
		const a = up(this), b = up(other);
		if (a[0] !== b[0]) {
			return 33 | (orderOf(a[0]) < orderOf(b[0]) ? 4 : 2);
		}
		let i = 0;
		while (a[i] === b[i]) i++;
		for (let n = a[i]; n; n = n.nextSibling) {
			if (n === b[i]) return 4;
		}
		return 2;
	}
	lookupNamespaceURI() { return HTML; }
	isDefaultNamespace(uri) { return uri === HTML; }
}
/** Take functions which are only for this file from a prototype. */
const take = (proto, names) => names.map((name) => {
	const d = Object.getOwnPropertyDescriptor(proto, name);
	delete proto[name];
	return d.value || d.get;
});
ns.defineNode(Node.prototype);
const [listChildren, queryAll] = take(Node.prototype, ['listChildren',
	'queryAll']);
Object.defineProperty(Node.prototype, 'ownerDocument', { configurable: true,
	enumerable: true, get() {
		return this.nodeType === 9 ? null : ownerOf(this);
	} });
tagged(Node);
const nodeTypes = { ELEMENT_NODE: 1, ATTRIBUTE_NODE: 2, TEXT_NODE: 3,
	CDATA_SECTION_NODE: 4, PROCESSING_INSTRUCTION_NODE: 7, COMMENT_NODE: 8,
	DOCUMENT_NODE: 9, DOCUMENT_TYPE_NODE: 10, DOCUMENT_FRAGMENT_NODE: 11,
	DOCUMENT_POSITION_DISCONNECTED: 1, DOCUMENT_POSITION_PRECEDING: 2,
	DOCUMENT_POSITION_FOLLOWING: 4, DOCUMENT_POSITION_CONTAINS: 8,
	DOCUMENT_POSITION_CONTAINED_BY: 16,
	DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC: 32, ENTITY_REFERENCE_NODE: 5,
	ENTITY_NODE: 6, NOTATION_NODE: 12 };
for (const key in nodeTypes) {
	Node[key] = nodeTypes[key];
	Object.defineProperty(Node.prototype, key, { value: nodeTypes[key] });
}

/** Make one node of the arguments of append() and similar functions. */
const gather = (nodes) => {
	const list = nodes.map((n) => n instanceof Node ? n :
		makeText.call(document, String(n)));
	if (list.length === 1) return list[0];
	const f = document.createDocumentFragment();
	for (const n of list) f.appendChild(n);
	return f;
};
const childNode = {
	remove() { if (this.parentNode) this.parentNode.removeChild(this); },
	before(...nodes) {
		if (this.parentNode && nodes.length) {
			this.parentNode.insertBefore(gather(nodes), this);
		}
	},
	after(...nodes) {
		if (this.parentNode && nodes.length) {
			const next = this.nextSibling;
			this.parentNode.insertBefore(gather(nodes),
				nodes.includes(next) ? null : next);
		}
	},
	replaceWith(...nodes) {
		const parent = this.parentNode, next = this.nextSibling;
		if (!parent) return;
		parent.removeChild(this);
		if (nodes.length) parent.insertBefore(gather(nodes), next);
	}
};
const escapeName = (s) => String(s).replace(/[^\w\u0080-\uffff-]/g,
	(c) => '\\' + c).replace(/^(-?)(\d)/, (m, dash, d) =>
	`${dash}\\3${d} `);
const parentNode = {
	get children() {
		return collection(() => listChildren.call(this, true));
	},
	get childElementCount() { return listChildren.call(this, true).length; },
	append(...nodes) { if (nodes.length) this.appendChild(gather(nodes)); },
	prepend(...nodes) {
		if (nodes.length) {
			this.insertBefore(gather(nodes), this.firstChild);
		}
	},
	replaceChildren(...nodes) {
		while (this.firstChild) this.removeChild(this.firstChild);
		if (nodes.length) this.appendChild(gather(nodes));
	},
	querySelectorAll(text) { return asList(queryAll.call(this, text)); },
	getElementsByTagName(name) {
		name = String(name);
		const text = name === '*' ? '*' : escapeName(name);
		return collection(() => queryAll.call(this, text));
	},
	getElementsByTagNameNS(uri, name) {
		return this.getElementsByTagName(name);
	},
	getElementsByClassName(names) {
		const list = String(names).trim().split(/\s+/).filter(Boolean);
		const text = list.map((n) => '.' + escapeName(n)).join('');
		return collection(() => text ? queryAll.call(this, text) : []);
	}
};

const checkPlace = (text, i) => {
	i = Number(i) >>> 0;
	if (i > text.length) throw new DOMException(
		'The place is after the end', 'IndexSizeError');
	return i;
};
class CharacterData extends Node {
	get data() { return plainValue.get.call(this); }
	set data(v) { this.nodeValue = v === null ? '' : String(v); }
	get length() { return this.nodeValue.length; }
	appendData(s) { this.replaceData(this.length, 0, s); }
	insertData(i, s) { this.replaceData(i, 0, s); }
	deleteData(i, n) { this.replaceData(i, n, ''); }
	replaceData(i, n, s) {
		i = checkPlace(this, i);
		const d = this.nodeValue, end = Math.min(d.length, i + (Number(n) >>>
			0));
		s = String(s);
		setData.call(this, d.slice(0, i) + s + d.slice(end));
		if (!ranges.size) return;
		eachRange((r) => {
			for (const [node, at] of [['start', 'from'], ['end', 'to']]) {
				if (r[node] !== this || r[at] <= i) continue;
				r[at] = r[at] <= end ? i : r[at] + s.length - (end - i);
			}
		});
	}
	substringData(i, n) {
		i = checkPlace(this, i);
		return this.nodeValue.slice(i, i + (Number(n) >>> 0));
	}
}
const plainValue = Object.getOwnPropertyDescriptor(Node.prototype, 'nodeValue');
const setData = plainValue.set;
/* The value of a text is changed here, so that ranges can follow */
Object.defineProperty(CharacterData.prototype, 'nodeValue', { ...plainValue,
	set(v) {
		if (ranges.size) this.replaceData(0, this.length, v ?? '');
		else setData.call(this, v);
	} });
define(CharacterData.prototype, childNode);
class Text extends CharacterData {
	constructor(text = '') {
		return Object.setPrototypeOf(document.createTextNode(text),
			new.target.prototype);
	}
	get wholeText() {
		let n = this, text = '';
		while (n.previousSibling && /^[34]$/.test(n.previousSibling
			.nodeType)) n = n.previousSibling;
		for (; n && /^[34]$/.test(n.nodeType); n = n.nextSibling) {
			text += n.data;
		}
		return text;
	}
	splitText(i) {
		i = Number(i) >>> 0;
		if (i > this.length) throw new DOMException(
			'The place is after the end', 'IndexSizeError');
		const rest = this.cloneNode(false), parent = this.parentNode;
		setData.call(rest, this.data.slice(i));
		if (parent) {
			parent.insertBefore(rest, this.nextSibling);
			if (ranges.size) {
				const at = indexOf(this);
				eachRange((r) => {
					for (const [n, o] of [['start', 'from'],
						['end', 'to']]) {
						if (r[n] === this && r[o] > i) {
							r[n] = rest;
							r[o] -= i;
						} else if (r[n] === parent && r[o] === at + 1) {
							r[o]++;
						}
					}
				});
			}
		}
		this.replaceData(i, this.length - i, '');
		return rest;
	}
}
class Comment extends CharacterData {
	constructor(text = '') {
		return Object.setPrototypeOf(document.createComment(text),
			new.target.prototype);
	}
}
class CDATASection extends Text {}
class DocumentType extends Node {
	get name() { return this.nodeName; }
	get publicId() { return publicOf.call(document, this) ?? ''; }
	get systemId() { return systemOf.call(document, this) ?? ''; }
}
define(DocumentType.prototype, childNode);
class DocumentFragment extends Node {
	constructor() {
		return Object.setPrototypeOf(document.createDocumentFragment(),
			new.target.prototype);
	}
	getElementById(id) { return this.querySelector('#' + escapeName(id)); }
}
define(DocumentFragment.prototype, parentNode);
class ShadowRoot extends DocumentFragment {}
for (const c of [CharacterData, Text, Comment, CDATASection, DocumentType,
	DocumentFragment, ShadowRoot]) tagged(c);

/* Styles ------------------------------------------------------------------*/

const sideNames = ['top', 'right', 'bottom', 'left'];

/* Values of styles ----------------------------------------------------------*/

/* A value is read here only to find out if it is valid and how it is written,
 * the engine for styles reads it again. Names of properties which are not in
 * the table are kept as they are, but nobody is told that they are supported.
 */
const cssToken = new RegExp([/\/\*[^]*?(?:\*\/|$)/, /(\s+)/,
	/("(?:[^"\\\n]|\\[^])*(?:"|$)|'(?:[^'\\\n]|\\[^])*(?:'|$))/,
	/url\(\s*([^"'()\s]*)\s*\)/,
	/(--[-\w\u0080-\uffff]*|-?(?:[a-z_\u0080-\uffff]|\\.)(?:[-\w\u0080-\uffff]|\\.)*)(\()?/,
	/(#[-\w\u0080-\uffff]+)/,
	/([-+]?(?:\d*\.)?\d+(?:e[-+]?\d+)?)(%|-?[a-z_][-\w]*)?/,
	/([^])/].map((r) => r.source).join('|'), 'iy');
/** Read a text as a tree of words, null if brackets do not match. */
const readValue = (text) => {
	const top = [], stack = [];
	let list = top, space = false;
	const add = (t) => {
		t.space = space;
		space = false;
		list.push(t);
		return t;
	};
	cssToken.lastIndex = 0;
	for (let m; cssToken.lastIndex < text.length &&
			(m = cssToken.exec(text));) {
		const [, gap, string, url, id, open, hash, number, unit, c] = m;
		if (gap !== undefined) {
			space = true;
		} else if (string !== undefined) {
			const quote = string[0];
			add({ t: 's', v: string.slice(1, string.length > 1 &&
				string.endsWith(quote) ? -1 : undefined) });
		} else if (url !== undefined) {
			add({ t: 'url', v: url });
		} else if (id !== undefined && open) {
			const t = add({ t: 'f', v: id.startsWith('--') ? id :
				id.toLowerCase(), a: [] });
			stack.push(list, ')');
			list = t.a;
		} else if (id !== undefined) {
			add({ t: 'id', v: id, l: id.toLowerCase() });
		} else if (hash !== undefined) {
			add({ t: '#', v: hash.slice(1) });
		} else if (number !== undefined) {
			add({ t: 'n', n: +number, u: (unit || '').toLowerCase(),
				whole: /^[-+]?\d+$/.test(number) });
		} else if (c === '(' || c === '[' || c === '{') {
			const t = add({ t: c, a: [] });
			stack.push(list, { '(': ')', '[': ']', '{': '}' }[c]);
			list = t.a;
		} else if (c === ')' || c === ']' || c === '}') {
			if (stack.pop() !== c) return null;
			list = stack.pop();
		} else if (c !== undefined) {
			if (c === ';' || c === '!') return null;
			add({ t: 'd', v: c });
		}
	}
	/* What is open at the end is closed there */
	return top;
};
/** Write a number in the way all browsers do. */
const writeNumber = (n) => {
	if (!isFinite(n)) return isNaN(n) ? 'NaN' : n < 0 ? '-infinity' :
		'infinity';
	let s = Number(n.toPrecision(6));
	if (Math.abs(n) >= 1e6) s = Math.round(n);
	if (Math.abs(s) < 1e-6) return '0';
	s = String(s);
	return s.includes('e') ? n.toFixed(6).replace(/\.?0+$/, '') : s;
};
const unitKinds = {};
for (const [kind, units] of Object.entries({
	length: 'px cm mm q in pt pc em rem ex rex ch rch ic ric cap rcap lh ' +
		'rlh vw vh vi vb vmin vmax svw svh svi svb svmin svmax lvw lvh ' +
		'lvi lvb lvmin lvmax dvw dvh dvi dvb dvmin dvmax cqw cqh cqi ' +
		'cqb cqmin cqmax',
	angle: 'deg grad rad turn', time: 's ms', percent: '%',
	resolution: 'dppx x dpi dpcm', frequency: 'hz khz', fr: 'fr' })) {
	for (const u of units.split(' ')) unitKinds[u] = kind;
}
unitKinds[''] = 'number';
/* Units which are always the same many of another one */
const unitSizes = { cm: ['px', 96 / 2.54], mm: ['px', 9.6 / 2.54],
	q: ['px', 2.4 / 2.54], in: ['px', 96], pt: ['px', 4 / 3], pc: ['px', 16],
	grad: ['deg', 0.9], rad: ['deg', 180 / Math.PI], turn: ['deg', 360],
	ms: ['s', 0.001], x: ['dppx', 1], dpi: ['dppx', 1 / 96],
	dpcm: ['dppx', 2.54 / 96], khz: ['hz', 1000] };
const writeTokens = (list) => list.map((t, i) => (i && t.space ? ' ' : '') +
	writeToken(t)).join('');
const quoted = (s) => '"' + s.replace(/\\'/g, '\'').replace(/(^|[^\\])"/g,
	'$1\\"') + '"';
const writeToken = (t) => {
	switch (t.t) {
	case 's': return quoted(t.v);
	case 'url': return `url("${t.v}")`;
	case 'f': return `${t.v}(${writeTokens(t.a)})`;
	case '#': return '#' + t.v;
	case 'n': return writeNumber(t.n) + (t.u === 'q' ? 'Q' : t.u);
	case '(': return `(${writeTokens(t.a)})`;
	case '[': return `[${writeTokens(t.a)}]`;
	case '{': return `{${writeTokens(t.a)}}`;
	default: return t.v;
	}
};
/** Split a list at its commas. */
const splitList = (list) => {
	const parts = [[]];
	for (const t of list) {
		if (t.t === 'd' && t.v === ',') parts.push([]);
		else parts.at(-1).push(t);
	}
	return parts;
};

/* Calculations are sums: how many of every unit, and functions which cannot be
 * calculated before the size of something is known */
const bad = () => { throw new SyntaxError('Invalid calculation'); };
const sumKind = (s) => {
	const kinds = new Set([...Object.keys(s.of).map((u) => unitKinds[u]),
		...s.more.map((m) => m.kind)]);
	if (kinds.size === 0) return 'number';
	if (kinds.size === 1) return [...kinds][0];
	if (kinds.has('percent') || kinds.has('mixed')) {
		kinds.delete('percent');
		kinds.delete('mixed');
		if (kinds.size === 0 || (kinds.size === 1 && !kinds.has('number'))) {
			return 'mixed';
		}
	}
	return bad();
};
const sumOf = (n, u) => {
	const same = unitSizes[u];
	return { of: same ? { [same[0]]: n * same[1] } : { [u]: n }, more: [] };
};
/** Get the number of a sum with one unit, or undefined. */
const plain = (s) => {
	const units = Object.keys(s.of);
	return units.length === 1 && !s.more.length ? units[0] : undefined;
};
const scaleSum = (s, n) => ({ of: Object.fromEntries(Object.entries(s.of)
	.map(([u, x]) => [u, x * n])),
	more: s.more.map((m) => ({ ...m, n: m.n * n })) });
const addSums = (a, b) => {
	const of = { ...a.of };
	for (const u in b.of) of[u] = (of[u] || 0) + b.of[u];
	const s = { of, more: [...a.more, ...b.more] };
	sumKind(s);
	return s;
};
const mathWords = { e: Math.E, pi: Math.PI, infinity: Infinity,
	'-infinity': -Infinity, nan: NaN };
const readUnitMath = (t) => {
	if (t === undefined) bad();
	if (t.t === 'n') {
		if (unitKinds[t.u] === undefined) bad();
		return sumOf(t.n, t.u);
	}
	if (t.t === 'id' && t.l in mathWords) return sumOf(mathWords[t.l], '');
	if (t.t === '(') return readSum(t.a);
	if (t.t === 'f' && isMath(t)) return readMath(t);
	return bad();
};
const readSum = (list) => {
	let i = 0;
	const product = () => {
		let a = readUnitMath(list[i++]);
		while (list[i] && list[i].t === 'd' && /[*/]/.test(list[i].v)) {
			const op = list[i++].v, b = readUnitMath(list[i++]);
			const number = (s) => plain(s) === '';
			if (op === '/') {
				if (!number(b)) bad();
				a = scaleSum(a, 1 / b.of['']);
			} else if (number(b)) {
				a = scaleSum(a, b.of['']);
			} else if (number(a)) {
				a = scaleSum(b, a.of['']);
			} else {
				bad();
			}
		}
		return a;
	};
	let sum = product();
	while (i < list.length) {
		const op = list[i++];
		if (op.t !== 'd' || !/[-+]/.test(op.v) || !op.space ||
			!list[i] || !list[i].space) bad();
		const b = product();
		sum = addSums(sum, op.v === '-' ? scaleSum(b, -1) : b);
	}
	return sum;
};
const turns = (s) => plain(s) === 'deg' ? s.of.deg * Math.PI / 180 :
	plain(s) === '' ? s.of[''] : bad();
const mathFunctions = {
	sin: (a) => sumOf(Math.sin(turns(a)), ''),
	cos: (a) => sumOf(Math.cos(turns(a)), ''),
	tan: (a) => sumOf(Math.tan(turns(a)), ''),
	asin: (a) => sumOf(Math.asin(a.of['']), 'rad'),
	acos: (a) => sumOf(Math.acos(a.of['']), 'rad'),
	atan: (a) => sumOf(Math.atan(a.of['']), 'rad'),
	sqrt: (a) => sumOf(Math.sqrt(a.of['']), ''),
	exp: (a) => sumOf(Math.exp(a.of['']), ''),
	pow: (a, b) => sumOf(a.of[''] ** b.of[''], ''),
	log: (a, b) => sumOf(Math.log(a.of['']) / (b ? Math.log(b.of['']) : 1),
		'')
};
const sameUnit = {
	min: Math.min, max: Math.max,
	clamp: (a, b, c) => Math.max(a, Math.min(b, c)),
	mod: (a, b) => a - b * Math.floor(a / b), rem: (a, b) => a % b,
	hypot: Math.hypot, abs: Math.abs, sign: Math.sign,
	round: (a, b = 1) => Math.floor(a / b + 0.5) * b
};
const argCounts = { clamp: [3, 3], mod: [2, 2], rem: [2, 2], abs: [1, 1],
	sign: [1, 1], round: [1, 2], pow: [2, 2], log: [1, 2] };
const isMath = (t) => t.v === 'calc' || t.v === '-webkit-calc' ||
	Object.hasOwn(mathFunctions, t.v) || Object.hasOwn(sameUnit, t.v);
const readMath = (t) => {
	const parts = splitList(t.a), args = parts.map(readSum);
	if (/calc$/.test(t.v)) return args.length === 1 ? args[0] : bad();
	const [least, most] = argCounts[t.v] || [1, sameUnit[t.v] ? Infinity : 1];
	if (args.length < least || args.length > most) bad();
	if (mathFunctions[t.v]) {
		if (!/^(sin|cos|tan)$/.test(t.v) &&
			args.some((a) => plain(a) !== '')) bad();
		return mathFunctions[t.v](...args);
	}
	let kind;
	for (const a of args) {
		const k = sumKind(a);
		if (kind === undefined || kind === k) kind = k;
		else if (kind === 'number' || k === 'number') bad();
		else if (![kind, k].some((x) => x === 'percent' || x === 'mixed')) {
			bad();
		} else kind = 'mixed';
	}
	const unit = plain(args[0]);
	if (unit !== undefined && args.every((a) => plain(a) === unit)) {
		const n = sameUnit[t.v](...args.map((a) => a.of[unit]));
		return sumOf(n, t.v === 'sign' ? '' : unit);
	}
	return { of: {}, more: [{ n: 1, kind: t.v === 'sign' ? 'number' : kind,
		text: `${t.v}(${args.map((a) => writeSum(a)).join(', ')})` }] };
};
const writeSum = (s) => {
	const units = Object.keys(s.of).sort((a, b) => (a !== '') - (b !== '') ||
		(a !== '%') - (b !== '%') || (a < b ? -1 : 1));
	const parts = units.map((u) => {
		const n = s.of[u];
		const text = writeNumber(Math.abs(n));
		return [n < 0 || Object.is(n, -0) && n !== 0, isFinite(n) || u === '' ?
			text + (u === 'q' ? 'Q' : u) : `${text} * 1${u}`];
	});
	for (const m of s.more) {
		const n = Math.abs(m.n);
		parts.push([m.n < 0, n === 1 ? m.text :
			`${writeNumber(n)} * ${m.text}`]);
	}
	return parts.map(([minus, text], i) => i ? (minus ? ' - ' : ' + ') +
		text : (minus ? '-' : '') + text).join('');
};
const writeMath = (s) => s.more.length === 1 && s.more[0].n === 1 &&
	!Object.keys(s.of).length ? s.more[0].text : `calc(${writeSum(s)})`;

/* Colors */
const colorNames = new Set(`aliceblue antiquewhite aqua aquamarine azure beige
bisque black blanchedalmond blue blueviolet brown burlywood cadetblue
chartreuse chocolate coral cornflowerblue cornsilk crimson cyan darkblue
darkcyan darkgoldenrod darkgray darkgreen darkgrey darkkhaki darkmagenta
darkolivegreen darkorange darkorchid darkred darksalmon darkseagreen
darkslateblue darkslategray darkslategrey darkturquoise darkviolet deeppink
deepskyblue dimgray dimgrey dodgerblue firebrick floralwhite forestgreen fuchsia
gainsboro ghostwhite gold goldenrod gray green greenyellow grey honeydew hotpink
indianred indigo ivory khaki lavender lavenderblush lawngreen lemonchiffon
lightblue lightcoral lightcyan lightgoldenrodyellow lightgray lightgreen
lightgrey lightpink lightsalmon lightseagreen lightskyblue lightslategray
lightslategrey lightsteelblue lightyellow lime limegreen linen magenta maroon
mediumaquamarine mediumblue mediumorchid mediumpurple mediumseagreen
mediumslateblue mediumspringgreen mediumturquoise mediumvioletred midnightblue
mintcream mistyrose moccasin navajowhite navy oldlace olive olivedrab orange
orangered orchid palegoldenrod palegreen paleturquoise palevioletred papayawhip
peachpuff peru pink plum powderblue purple rebeccapurple red rosybrown royalblue
saddlebrown salmon sandybrown seagreen seashell sienna silver skyblue slateblue
slategray slategrey snow springgreen steelblue tan teal thistle tomato turquoise
violet wheat white whitesmoke yellow yellowgreen transparent currentcolor
accentcolor accentcolortext activetext buttonborder buttonface buttontext canvas
canvastext field fieldtext graytext highlight highlighttext linktext mark
marktext selecteditem selecteditemtext visitedtext`.split(/\s+/));
const clampTo = (n, a, b) => Math.min(b, Math.max(a, n));
const writeAlpha = (a) => {
	const byte = Math.round(a * 255), short = Math.round(byte / 2.55) / 100;
	return writeNumber(Math.round(short * 255) === byte ? short :
		Math.round(byte / 0.255) / 1000);
};
const writeRGB = (c, a) => {
	const list = c.map((x) => Math.round(clampTo(x, 0, 255))).join(', ');
	return a >= 1 ? `rgb(${list})` : `rgba(${list}, ${writeAlpha(a)})`;
};
const fromHSL = (h, s, l) => {
	h = (h % 360 + 360) % 360;
	const a = s * Math.min(l, 1 - l);
	return [0, 8, 4].map((n) => {
		const k = (n + h / 30) % 12;
		return 255 * (l - a * clampTo(Math.min(k - 3, 9 - k), -1, 1));
	});
};
const readColor = (t) => {
	if (t.t === 'id') return colorNames.has(t.l) ? t.l : null;
	if (t.t === '#') {
		if (!/^([\da-f]{3,4}|[\da-f]{6}|[\da-f]{8})$/i.test(t.v)) return null;
		const s = t.v.length < 6 ? t.v.replace(/./g, '$&$&') : t.v;
		const n = s.match(/../g).map((x) => parseInt(x, 16));
		return writeRGB(n.slice(0, 3), (n[3] ?? 255) / 255);
	}
	if (t.t !== 'f') return null;
	if (/^(rgba?|hsla?|hwb)$/.test(t.v)) return readPlainColor(t);
	/* These are kept, the engine reads what it can */
	return /^(lab|lch|oklab|oklch|color|color-mix|light-dark)$/.test(t.v) &&
		t.a.length ? writeToken(t) : null;
};
const readPlainColor = (t) => {
	const parts = splitList(t.a), old = parts.length > 1;
	let args, alpha = null;
	if (old) {
		if (parts.some((p) => p.length !== 1)) return null;
		args = parts.map((p) => p[0]);
		if (args.length === 4) alpha = args.pop();
		if (t.v === 'hwb') return null;
	} else {
		args = t.a.slice();
		const i = args.findIndex((x) => x.t === 'd' && x.v === '/');
		if (i >= 0) {
			if (i !== args.length - 2) return null;
			alpha = args[i + 1];
			args.length = i;
		}
	}
	if (args.length !== 3) return null;
	const read = (x) => {
		if (x.t === 'id' && x.l === 'none') return old ? null :
			{ n: 0, kind: 'none' };
		if (x.t === 'n') return unitKinds[x.u] === undefined ? null :
			{ n: x.n * (unitSizes[x.u]?.[1] ?? 1),
			kind: unitKinds[x.u] };
		if (x.t !== 'f' || !isMath(x)) return null;
		const s = readMath(x), u = plain(s);
		return u === undefined ? null : { n: s.of[u], kind: unitKinds[u] };
	};
	const v = args.map(read);
	const a = alpha === null ? { n: 1, kind: 'number' } : read(alpha);
	const is = (x, ...kinds) => x !== null && (kinds.includes(x.kind) ||
		x.kind === 'none');
	if (!is(a, 'number', 'percent')) return null;
	const opacity = clampTo(a.kind === 'percent' ? a.n / 100 : a.n, 0, 1);
	if (t.v.startsWith('rgb')) {
		if (!v.every((x) => is(x, 'number', 'percent'))) return null;
		if (old && v.some((x) => x.kind !== v[0].kind)) return null;
		return writeRGB(v.map((x) => x.kind === 'percent' ? x.n * 2.55 :
			x.n), opacity);
	}
	if (!is(v[0], 'number', 'angle')) return null;
	if (!v.slice(1).every((x) => old ? is(x, 'percent') :
		is(x, 'percent', 'number'))) return null;
	const [h, s, l] = v.map((x, i) => i ? clampTo(x.n / 100, 0, 1) : x.n);
	if (t.v !== 'hwb') return writeRGB(fromHSL(h, s, l), opacity);
	if (s + l >= 1) return writeRGB([1, 1, 1].map(() => 255 * s / (s + l)),
		opacity);
	return writeRGB(fromHSL(h, 1, 0.5).map((c) => c * (1 - s - l) + 255 * s),
		opacity);
};

/* Grammars are written as in the specifications, but with short names: n number,
 * i integer, l length, p percentage, lp both, a angle, t time. Those with +
 * cannot be negative, 1 is for what is at least one. */
const numberTypes = { n: 'number', i: 'number', l: 'length', p: 'percent',
	lp: 'length percent mixed', a: 'angle', t: 'time', np: 'number percent',
	fr: 'fr' };
const readNumber = (t, name) => {
	const [, type, limit] = /^([a-z]+)(.?)$/.exec(name);
	const kinds = numberTypes[type].split(' ');
	if (t.t === 'f' && isMath(t)) {
		const s = readMath(t), kind = sumKind(s);
		return kinds.includes(kind) ? writeMath(s) : null;
	}
	if (t.t !== 'n') return null;
	let { n, u } = t;
	if (u === '' && n === 0 && !kinds.includes('number')) {
		if (kinds.includes('length')) u = 'px';
		else return null;
	}
	if (!kinds.includes(unitKinds[u]) || (limit && n < (limit === '+' ? 0 :
		1)) || (type === 'i' && !t.whole)) return null;
	if (type === 'np' && u === '%') return writeNumber(n / 100);
	return writeNumber(n) + (u === 'q' ? 'Q' : u);
};
const types = {
	color: readColor,
	string: (t) => t.t === 's' ? quoted(t.v) : null,
	url: (t) => t.t === 'url' ? `url("${t.v}")` : t.t === 'f' &&
		t.v === 'url' && t.a.length === 1 && t.a[0].t === 's' ?
		`url(${quoted(t.a[0].v)})` : null,
	name: (t) => t.t === 'id' && !/^(initial|inherit|unset|revert|default)$/
		.test(t.l) ? t.v : null,
	gradient: (t) => t.t === 'f' && /-gradient$|^image-set$/.test(t.v) &&
		t.a.length ? writeToken(t).replace(/,(?=\S)/g, ', ') : null,
	names: (t) => t.t === '[' && t.a.every((x) => x.t === 'id' &&
		!/^(span|auto)$/.test(x.l)) ? t.a.length ? writeToken(t) : '' :
		null,
	index: (t) => t.t === 'n' && t.u === '' && t.whole && t.n !== 0 ?
		writeNumber(t.n) : t.t === 'f' ? readNumber(t, 'i') : null,
	any: (t) => writeToken(t)
};
const grammarToken = new RegExp('\\s*(?:(<[^>]+>)|([-\\w]+)(\\()?|(\\|\\||' +
	'&&|\\{[\\d,]+\\}|[\\]\\[|*+?#),/]))', 'y');
/** Make a tree of a grammar. */
const readGrammar = (text) => {
	const words = [];
	grammarToken.lastIndex = 0;
	for (let m; (m = grammarToken.exec(text));) {
		words.push(m[1] ? { type: m[1].slice(1, -1) } : m[3] ?
			{ open: m[2] } : m[2] ? { word: m[2] } : { op: m[4] });
	}
	let i = 0;
	const op = (...list) => words[i] && list.includes(words[i].op);
	const one = () => {
		const w = words[i++];
		let node = w;
		if (w.op === '[') {
			node = choice(0);
			i++;
		} else if (w.open) {
			node = { f: w.open, of: choice(0) };
			i++;
		} else if (w.op) {
			node = { literal: w.op };
		}
		while (words[i] && words[i].op && /^([*+?#]|\{.*\})$/
				.test(words[i].op)) {
			const o = words[i++].op, comma = o === '#';
			const [a, b = a] = o === '*' ? [0, 99] : o === '?' ? [0, 1] :
				o === '{' ? [] : /\d/.test(o) ? o.slice(1, -1)
				.split(',').map((x) => x === '' ? 99 : +x) : [1, 99];
			node = { many: node, least: a, most: b, comma };
		}
		return node;
	};
	const levels = ['|', '||', '&&', ''];
	const choice = (level) => {
		if (level === 4) return one();
		const list = [choice(level + 1)];
		const sign = levels[level];
		while (i < words.length && (sign ? op(sign) : !op('|', '||', '&&',
				']', ')'))) {
			if (sign) i++;
			list.push(choice(level + 1));
		}
		return list.length === 1 ? list[0] : { kind: sign, list };
	};
	return choice(0);
};
/**
 * Try a grammar from a word on.
 *
 * Returns all ends which are possible, each with what was read.
 */
const tryGrammar = (g, words, i) => {
	const t = words[i];
	if (g.type !== undefined) {
		if (!t) return [];
		const named = namedGrammars[g.type];
		if (named) return tryGrammar(grammarOf(named), words, i);
		const text = types[g.type] ? types[g.type](t) :
			readNumber(t, g.type);
		return text === null ? [] : [[i + 1, [text]]];
	}
	if (g.word !== undefined) {
		return t && ((t.t === 'id' && t.l === g.word) || (t.t === 'n' &&
			t.u === '' && String(t.n) === g.word)) ?
			[[i + 1, [g.word]]] : [];
	}
	if (g.literal !== undefined) {
		return t && t.t === 'd' && t.v === g.literal ?
			[[i + 1, [g.literal]]] : [];
	}
	if (g.f !== undefined) {
		if (!t || t.t !== 'f' || t.v !== g.f) return [];
		const inner = matchGrammar(g.of, t.a);
		return inner === null ? [] : [[i + 1, [`${t.v}(${inner})`]]];
	}
	if (g.many) {
		let now = [[i, []]];
		const ends = g.least === 0 ? [[i, []]] : [];
		for (let n = 1; n <= g.most && now.length; n++) {
			const next = [];
			for (const [at, read] of now) {
				let from = at, before = read;
				if (g.comma && n > 1) {
					const c = words[at];
					if (!c || c.t !== 'd' || c.v !== ',') continue;
					from++;
					before = [...read, ','];
				}
				for (const [end, more] of tryGrammar(g.many, words,
						from)) {
					if (end > at) next.push([end,
						[...before, ...more]]);
				}
			}
			now = next;
			if (n >= g.least) ends.unshift(...now);
		}
		return ends;
	}
	switch (g.kind) {
	case '|':
		return g.list.flatMap((x) => tryGrammar(x, words, i));
	case '':
		return g.list.reduce((ends, x) => ends.flatMap(([at, read]) =>
			tryGrammar(x, words, at).map(([end, more]) =>
			[end, [...read, ...more]])), [[i, []]]);
	default: {
		/* Parts can have any order, they are written in this one */
		const results = [], all = g.kind === '&&';
		const go = (at, parts, count) => {
			let further = false;
			for (let k = 0; k < g.list.length; k++) {
				if (parts[k]) continue;
				for (const [end, read] of tryGrammar(g.list[k],
						words, at)) {
					if (end === at && !all) continue;
					const p = parts.slice();
					p[k] = read;
					further = true;
					go(end, p, count + 1);
				}
			}
			if (all ? count === g.list.length : count > 0) {
				results.push([at, parts.flat().filter((x) =>
					x !== undefined)]);
			}
		};
		go(i, new Array(g.list.length).fill(undefined), 0);
		return results;
	}
	}
};
const grammars = new Map();
const grammarOf = (text) => {
	let g = grammars.get(text);
	if (!g) grammars.set(text, g = readGrammar(text));
	return g;
};
/** Write all words if they match a grammar. */
const matchGrammar = (g, words) => {
	const end = tryGrammar(g, words, 0).find(([at]) => at === words.length);
	return end ? end[1].filter(Boolean).join(' ').replace(/ ,/g, ',') : null;
};
const sizes = 'min-content | max-content | fit-content | stretch | ' +
	'-webkit-fill-available | -moz-available | fit-content( <lp+> )';
const namedGrammars = {
	size: `<lp+> | auto | ${sizes}`, limit: `<lp+> | none | ${sizes}`,
	line: 'none | hidden | dotted | dashed | solid | double | groove | ' +
		'ridge | inset | outset', thickness: '<l+> | thin | medium | thick',
	image: 'none | <url> | <gradient>',
	baseline: 'baseline | first baseline | last baseline',
	content: 'space-between | space-around | space-evenly | stretch',
	place: 'center | start | end | self-start | self-end | flex-start | ' +
		'flex-end', repeat: 'repeat-x | repeat-y | [ repeat | space | ' +
		'round | no-repeat ]{1,2}',
	where: '[ left | center | right | <lp> ] [ top | center | bottom | <lp> ' +
		']? | [ center | [ left | right ] <lp>? ] && [ center | [ top | ' +
		'bottom ] <lp>? ] | top | bottom',
	breadth: '<lp+> | <fr+> | auto | min-content | max-content',
	track: '<breadth> | fit-content( <lp+> ) | minmax( [ <lp+> | auto | ' +
		'min-content | max-content ] , <breadth> )',
	tracks: '[ <names>? [ <track> | repeat( [ <i1> | auto-fill | auto-fit ' +
		'] , [ <names>? <track> ]+ <names>? ) ] ]+ <names>?',
	gridline: 'auto | span && [ <i1> || <name> ] | <index> && <name>? | ' +
		'<name>'
};
const propertyGrammars = {};
/* What a property has if nobody gives it a value, for shorthands */
const initials = {};
for (const line of `
width height inline-size block-size min-width min-height min-inline-size min-block-size: <size> = auto
max-width max-height max-inline-size max-block-size: <limit> = none
margin-top margin-right margin-bottom margin-left top right bottom left: <lp> | auto = 0px
padding-top padding-right padding-bottom padding-left: <lp+> = 0px
border-top-width border-right-width border-bottom-width border-left-width outline-width column-rule-width: <thickness> = medium
border-top-style border-right-style border-bottom-style border-left-style column-rule-style: <line> = none
outline-style: auto | <line> = none
border-top-color border-right-color border-bottom-color border-left-color column-rule-color: <color> = currentcolor
outline-color: <color> | auto | invert = auto
border-top-left-radius border-top-right-radius border-bottom-right-radius border-bottom-left-radius: <lp+>{1,2} = 0px
border-collapse: collapse | separate
border-spacing: <l+>{1,2}
color background-color: <color> = transparent
background-image: <image>#
background-attachment: [ scroll | fixed | local ]#
background-repeat: <repeat>#
background-position: <where>#
background-size: [ cover | contain | [ <lp+> | auto ]{1,2} ]#
opacity fill-opacity stroke-opacity: <np>
z-index: auto | <i>
order: <i>
orphans widows: <i1>
display: none | contents | inline-block | inline-table | inline-flex | inline-grid | [ block | inline | run-in ] || [ flow | flow-root | table | flex | grid ] | list-item && [ block | inline | run-in ]? && [ flow | flow-root ]? | table-row-group | table-header-group | table-footer-group | table-row | table-column-group | table-column | table-cell | table-caption
position: static | relative | absolute | fixed | sticky
float: none | left | right | inline-start | inline-end
clear: none | left | right | both | inline-start | inline-end
visibility: visible | hidden | collapse
overflow-x overflow-y: visible | hidden | clip | scroll | auto = visible
box-sizing: content-box | border-box
direction: ltr | rtl
unicode-bidi: normal | embed | isolate | bidi-override | isolate-override | plaintext
writing-mode: horizontal-tb | vertical-rl | vertical-lr | sideways-rl | sideways-lr
flex-direction: row | row-reverse | column | column-reverse = row
flex-wrap: nowrap | wrap | wrap-reverse = nowrap
flex-grow: <n+> = 0
flex-shrink: <n+> = 1
flex-basis: content | <size> = auto
align-content: normal | <baseline> | <content> | [ unsafe | safe ]? [ center | start | end | flex-start | flex-end ]
justify-content: normal | <content> | [ unsafe | safe ]? [ center | start | end | flex-start | flex-end | left | right ]
align-items: normal | stretch | <baseline> | [ unsafe | safe ]? <place>
align-self: auto | normal | stretch | <baseline> | [ unsafe | safe ]? <place>
justify-items: normal | stretch | <baseline> | [ unsafe | safe ]? [ <place> | left | right ] | legacy || [ left | right | center ]
justify-self: auto | normal | stretch | <baseline> | [ unsafe | safe ]? [ <place> | left | right ]
row-gap column-gap: normal | <lp+> = normal
column-count: auto | <i1>
column-width: auto | <l+>
column-fill: auto | balance | balance-all
column-span: none | all
font-size: <lp+> | xx-small | x-small | small | medium | large | x-large | xx-large | xxx-large | larger | smaller
font-style: normal | italic | oblique <a>?
font-weight: normal | bold | bolder | lighter | <n1>
font-variant: normal | none | <any>+
line-height: normal | <n+> | <lp+>
letter-spacing word-spacing: normal | <lp>
text-align: start | end | left | right | center | justify | match-parent | -webkit-left | -webkit-center | -webkit-right
text-indent: <lp>
text-transform: none | capitalize | uppercase | lowercase | full-width
white-space: normal | pre | nowrap | pre-wrap | pre-line | break-spaces
vertical-align: baseline | sub | super | text-top | text-bottom | middle | top | bottom | <lp>
list-style-position: inside | outside = outside
list-style-image: <image> = none
list-style-type: none | <string> | <name> = disc
caption-side: top | bottom
empty-cells: show | hide
table-layout: auto | fixed
object-fit: fill | contain | cover | none | scale-down
break-after break-before: auto | avoid | always | all | avoid-page | page | left | right | avoid-column | column
break-inside: auto | avoid | avoid-page | avoid-column
page-break-after page-break-before: auto | always | avoid | left | right
page-break-inside: auto | avoid
clip: auto | rect( [ <l> | auto ]#{4} )
grid-auto-flow: [ row | column ] || dense
grid-row grid-column: <gridline> [ / <gridline> ]?
grid-template-columns grid-template-rows: none | <tracks>
box-shadow: none | [ <color>? && <l>{2} [ <l+> <l>? ]? && inset? ]#
pointer-events: auto | none | visiblepainted | visiblefill | visiblestroke | visible | painted | fill | stroke | all | bounding-box
counter-increment counter-reset: none | [ <name> <i>? ]+
quotes: none | auto | [ <string> <string> ]+
`.trim().split('\n')) {
	const [, names, grammar, initial] = /^([^:]+): (.*?)(?: = (.*))?$/
		.exec(line);
	for (const name of names.split(' ')) {
		propertyGrammars[name] = grammar;
		if (initial !== undefined) initials[name] = initial;
	}
}
initials.top = initials.right = initials.bottom = initials.left = 'auto';
/* The engine reads these, but any value is taken here */
const freeProperties = `content cursor font-family transform background font columns text-decoration column-rule`.split(/\s+/);
/* These are always the same way, so a value of the document can be wrong */
const sidesOf = (a, b = '') => sideNames.map((s) => a + s + b);
const corners = ['top-left', 'top-right', 'bottom-right', 'bottom-left']
	.map((s) => `border-${s}-radius`);
/** Shorthands and their parts, the ones which have more are first */
const shorthands = {
	border: [...sidesOf('border-', '-width'), ...sidesOf('border-', '-style'),
		...sidesOf('border-', '-color')],
	...Object.fromEntries(sideNames.map((s) => [`border-${s}`,
		['width', 'style', 'color'].map((p) => `border-${s}-${p}`)])),
	'border-width': sidesOf('border-', '-width'),
	'border-style': sidesOf('border-', '-style'),
	'border-color': sidesOf('border-', '-color'),
	'border-radius': corners, margin: sidesOf('margin-'),
	padding: sidesOf('padding-'), inset: sideNames,
	flex: ['flex-grow', 'flex-shrink', 'flex-basis'],
	'flex-flow': ['flex-direction', 'flex-wrap'],
	outline: ['outline-color', 'outline-style', 'outline-width'],
	'list-style': ['list-style-position', 'list-style-image',
		'list-style-type'],
	overflow: ['overflow-x', 'overflow-y'], gap: ['row-gap', 'column-gap'],
	'place-content': ['align-content', 'justify-content'],
	'place-items': ['align-items', 'justify-items'],
	'place-self': ['align-self', 'justify-self']
};
const shorthandsOf = {};
for (const s in shorthands) {
	for (const p of shorthands[s]) (shorthandsOf[p] ||= []).push(s);
}
const wideWords = /^(initial|inherit|unset|revert|revert-layer)$/i;
/** Read one value, null if it is not valid. */
const checkOne = (name, words) => {
	const g = propertyGrammars[name];
	let text;
	try {
		text = matchGrammar(grammarOf(g), words);
	} catch (e) {
		return null;
	}
	if (text !== null && name === 'grid-auto-flow') {
		return text === 'row dense' ? 'dense' : text;
	}
	if (name === 'display' && text !== null) {
		text = text.replace(/^(\S+) flow\b(?!-)/, '$1')
			.replace(/^flow$/, 'block').replace(/^block (?=\S)/, '')
			.replace(/^inline (table|flex|grid)$/, 'inline-$1')
			.replace(/^inline flow-root$/, 'inline-block')
			.replace(/^list-item (block|flow)$/, 'list-item')
			.replace(/^list-item (.+)$/, '$1 list-item');
		return text;
	}
	if (/^grid-(row|column)$/.test(name) && text !== null) {
		const [a, b = 'auto'] = text.split(' / ');
		return b === 'auto' || (a === b && /^[^\d\s]+$/.test(a)) ? a : text;
	}
	if (/radius$|^border-spacing$/.test(name) && text !== null) {
		const [a, b] = text.split(' ');
		return a === b ? a : text;
	}
	return text;
};
/** Write parts which are equal only once. */
const writeSides = (v) => {
	v = v.slice();
	if (v.length === 4 && v[3] === v[1]) v.pop();
	if (v.length === 3 && v[2] === v[0]) v.pop();
	if (v.length === 2 && v[1] === v[0]) v.pop();
	return v.join(' ');
};
/** Read a shorthand as a list of values for its parts. */
const readShorthand = (name, words) => {
	const parts = shorthands[name];
	const all = (i, list) => checkOne(parts[i], list);
	if (/^(margin|padding|inset|border-(width|style|color))$/.test(name)) {
		if (!words.length || words.length > 4) return null;
		const v = words.map((t) => all(0, [t]));
		if (v.includes(null)) return null;
		return [v[0], v[1] ?? v[0], v[2] ?? v[0], v[3] ?? v[1] ?? v[0]];
	}
	if (name === 'border-radius') {
		const i = words.findIndex((t) => t.t === 'd' && t.v === '/');
		const groups = i < 0 ? [words] : [words.slice(0, i),
			words.slice(i + 1)];
		const v = groups.map((g) => {
			if (!g.length || g.length > 4) return [null];
			const r = g.map((t) => all(0, [t]));
			return [r[0], r[1] ?? r[0], r[2] ?? r[0], r[3] ?? r[1] ??
				r[0]];
		});
		if (v.flat().includes(null) || groups.flat().some((t) =>
			all(0, [t]) === null)) return null;
		return v[0].map((a, k) => v[1] && v[1][k] !== a ?
			`${a} ${v[1][k]}` : a);
	}
	if (name === 'overflow' || name === 'gap') {
		if (words.length < 1 || words.length > 2) return null;
		const v = [all(0, words.slice(0, 1)), all(1, words.slice(-1))];
		return v.includes(null) ? null : v;
	}
	if (name.startsWith('place-')) {
		for (let i = words.length; i > 0; i--) {
			const a = all(0, words.slice(0, i));
			const b = all(1, i === words.length ? words :
				words.slice(i));
			if (a !== null && b !== null) return [a, b];
		}
		return null;
	}
	if (name === 'flex') {
		if (words.length === 1 && words[0].l === 'none') return ['0', '0',
			'auto'];
		if (words.length === 1 && words[0].l === 'auto') return ['1', '1',
			'auto'];
		let grow = null, shrink = null, basis = null;
		for (let i = 0; i < words.length; i++) {
			const n = all(0, [words[i]]);
			if (n !== null && grow === null) {
				grow = n;
				const next = words[i + 1] && all(1, [words[i + 1]]);
				if (next) {
					shrink = next;
					i++;
				}
			} else if (basis === null && !(words[i].t === 'n' &&
					words[i].u === '' && grow === null)) {
				basis = all(2, [words[i]]);
				if (basis === null) return null;
			} else {
				return null;
			}
		}
		return grow === null && basis === null ? null : [grow ?? '1',
			shrink ?? '1', basis ?? '0%'];
	}
	/* All others can have their parts in any order */
	const first = name === 'border' ? [0, 4, 8] : parts.map((p, i) => i);
	const v = first.map(() => null);
	if (!words.length) return null;
	for (let i = 0; i < words.length; i++) {
		const t = words[i];
		/* This can be the picture or the type */
		if (name === 'list-style' && t.l === 'none') {
			const k = v[2] === null ? 2 : 1;
			if (v[k] !== null) return null;
			v[k] = 'none';
			continue;
		}
		const k = first.findIndex((p, j) => v[j] === null &&
			all(p, [t]) !== null);
		if (k < 0) return null;
		v[k] = all(first[k], [t]);
	}
	if (name === 'list-style' && v[2] === 'none') v[1] ??= 'none';
	const full = v.map((x, i) => x ?? initials[parts[first[i]]]);
	return name === 'border' ? parts.map((p, i) => full[i >> 2]) : full;
};
/** Write a shorthand with values of its parts, '' if it is not possible. */
const writeShorthand = (name, v) => {
	if (v.some((x) => wideWords.test(x))) {
		return v.every((x) => x === v[0]) ? v[0] : '';
	}
	const parts = shorthands[name];
	if (/^(margin|padding|inset|border-(width|style|color))$/.test(name)) {
		return writeSides(v);
	}
	switch (name) {
	case 'border-radius': {
		const a = writeSides(v.map((x) => x.split(' ')[0]));
		const b = writeSides(v.map((x) => x.split(' ').at(-1)));
		return a === b ? a : `${a} / ${b}`;
	}
	case 'border':
		for (let i = 0; i < 12; i += 4) {
			if (v.slice(i, i + 4).some((x) => x !== v[i])) return '';
		}
		v = [v[0], v[4], v[8]];
		return v.filter((x, i) => x !== initials[parts[i * 4]])
			.join(' ') || v[0];
	case 'overflow': case 'gap': case 'place-content': case 'place-items':
	case 'place-self':
		return v[0] === v[1] ? v[0] : v.join(' ');
	case 'flex':
		return v.join(' ');
	default:
		return v.filter((x, i) => x !== initials[parts[i]]).join(' ') ||
			v[name === 'outline' ? 1 : name === 'list-style' ? 0 : 0];
	}
};
const values = new Map();
/**
 * Read a declaration as a list of names and values.
 *
 * Returns null if it is not valid.
 */
const readDeclaration = (name, text) => {
	const key = `${name}:${text}`;
	let result = values.get(key);
	if (result !== undefined) return result;
	if (values.size > 3000) values.clear();
	result = readNew(name, text);
	values.set(key, result);
	return result;
};
const readNew = (name, text) => {
	if (name.startsWith('--')) return [[name, text]];
	const words = readValue(text);
	if (words === null || !words.length) return null;
	const parts = shorthands[name];
	if (words.length === 1 && words[0].t === 'id' &&
			wideWords.test(words[0].v)) {
		return (parts || [name]).map((p) => [p, words[0].l]);
	}
	if (!parts && !propertyGrammars[name]) return [[name, text]];
	/* These are known only when the style is used */
	if (/\b(var|env|attr|if)\(/i.test(text)) return [[name, text]];
	if (parts) {
		const v = readShorthand(name, words);
		return v && parts.map((p, i) => [p, v[i]]);
	}
	const v = checkOne(name, words);
	return v === null ? null : [[name, v]];
};
/** Get a value from declarations, also of a shorthand. */
const findValue = (map, name) => {
	const d = map.get(name), parts = shorthands[name];
	if (d) return d.value;
	if (!parts) {
		/* It can be in a shorthand which was not read */
		const b = name === 'background-color' && map.get('background');
		const v = b && readDeclaration(name, b.value);
		return v ? v[0][1] : '';
	}
	const all = parts.map((p) => map.get(p));
	if (all.includes(undefined) || all.some((x) => x.important !==
		all[0].important)) return '';
	return writeShorthand(name, all.map((x) => x.value));
};
const styleNames = [...new Set([...Object.keys(propertyGrammars),
	...Object.keys(shorthands), ...freeProperties])].filter((n) =>
	!/^(min-|max-)?(inline|block)-size$|^grid-(auto|row-|column-)/
	.test(n)).sort();
/** Would a declaration have an effect? */
const isSupported = (name, text) => name.startsWith('--') ||
	(styleNames.includes(name) && readDeclaration(name, text) !== null);


class DOMTokenList {
	#element; #name;
	constructor(element, name) {
		this.#element = element;
		this.#name = name;
	}
	#get() {
		const text = this.#element.getAttribute(this.#name);
		return text ? [...new Set(text.split(/[\t\n\f\r ]+/)
			.filter(Boolean))] : [];
	}
	#set(list) {
		this.#element.setAttribute(this.#name, list.join(' '));
	}
	#check(names) {
		return names.map((n) => {
			n = String(n);
			if (n === '') throw new DOMException(
				'The name is empty', 'SyntaxError');
			if (/\s/.test(n)) throw new DOMException(
				'The name has a space',
				'InvalidCharacterError');
			return n;
		});
	}
	get length() { return this.#get().length; }
	get value() { return this.#element.getAttribute(this.#name) || ''; }
	set value(v) { this.#element.setAttribute(this.#name, v); }
	item(i) { return this.#get()[i] || null; }
	contains(name) { return this.#get().includes(String(name)); }
	add(...names) {
		const list = this.#get(), size = list.length;
		for (const n of this.#check(names)) {
			if (!list.includes(n)) list.push(n);
		}
		if (list.length !== size) this.#set(list);
	}
	remove(...names) {
		const list = this.#get();
		names = this.#check(names);
		const left = list.filter((n) => !names.includes(n));
		if (left.length !== list.length) this.#set(left);
	}
	toggle(name, force) {
		const has = this.contains(name);
		if (force === undefined) force = !has;
		if (force && !has) this.add(name);
		if (!force && has) this.remove(name);
		return !!force;
	}
	replace(from, to) {
		const list = this.#get(), i = list.indexOf(String(from));
		if (i < 0) return false;
		list[i] = String(to);
		this.#set([...new Set(list)]);
		return true;
	}
	supports() { return true; }
	forEach(f, self) { this.#get().forEach(f, self); }
	keys() { return this.#get().keys(); }
	values() { return this.#get().values(); }
	entries() { return this.#get().entries(); }
	[Symbol.iterator]() { return this.#get().values(); }
	toString() { return this.value; }
}
tagged(DOMTokenList);
/* Few pages read names by numbers, so only the first ones can be read */
for (let i = 0; i < 16; i++) {
	Object.defineProperty(DOMTokenList.prototype, i, { configurable: true,
		get() {
			const v = this.item(i);
			return v === null ? undefined : v;
		} });
}

/** Read declarations of a style attribute. */
const parseStyle = (text) => {
	const map = new Map();
	for (const part of splitStyle(text || '')) {
		const i = part.indexOf(':');
		if (i < 0) continue;
		let name = part.slice(0, i).trim();
		let value = part.slice(i + 1).trim();
		if (!name.startsWith('--')) name = name.toLowerCase();
		const important = /\s*!\s*important$/i.test(value);
		if (important) value = value.replace(/\s*!\s*important$/i, '');
		if (!name || !value) continue;
		for (const [n, v] of readDeclaration(name, value) || []) {
			if (!important && map.get(n)?.important) continue;
			map.delete(n);
			map.set(n, { value: v, important });
		}
	}
	return map;
};
/** Split declarations, a semicolon can be in brackets or quotes too. */
const splitStyle = (text) => {
	const list = [];
	let part = '', depth = 0;
	for (const [s] of text.matchAll(
			/\/\*[^]*?(?:\*\/|$)|"(?:[^"\\]|\\[^])*"?|'(?:[^'\\]|\\[^])*'?|\\[^]|[^"'\\/;(){}[\]]+|[^]/g)) {
		if (s.startsWith('/*')) continue;
		if (/^[({[]$/.test(s)) depth++;
		else if (/^[)}\]]$/.test(s)) depth--;
		if (s === ';' && depth <= 0) {
			list.push(part);
			part = '';
		} else {
			part += s;
		}
	}
	list.push(part);
	return list;
};
/** Get declarations of a style, they are read again after a change. */
const styleMap = (style) => {
	const s = style[state];
	if (s.computed) return s.map ||= new Map(computedNames.map((n) =>
		[n, null]));
	const text = s.element.getAttribute('style');
	if (s.map === null || text !== s.text) {
		s.text = text;
		s.map = parseStyle(text);
	}
	return s.map;
};
const writeStyle = (map) => {
	const list = [], done = new Set();
	for (const [name, d] of map) {
		if (done.has(name)) continue;
		const end = d.important ? ' !important;' : ';';
		for (const s of shorthandsOf[name] || []) {
			const parts = shorthands[s];
			if (!parts.every((p) => !done.has(p) && map.has(p))) continue;
			const text = findValue(map, s);
			if (text === '') continue;
			list.push(`${s}: ${text}${end}`);
			for (const p of parts) done.add(p);
			break;
		}
		if (!done.has(name)) list.push(`${name}: ${d.value}${end}`);
	}
	return list.join(' ');
};
const styleName = (name) => {
	name = String(name);
	return name.startsWith('--') ? name : name.toLowerCase();
};
/** Get a value which an element has now. */
const computedValue = (element, name) => {
	const parts = shorthands[name];
	if (parts) {
		const v = parts.map((p) => nodeStyle(element, p));
		return v.includes(null) ? '' : writeShorthand(name, v);
	}
	return nodeStyle(element, name) ?? '';
};
const computedNames = styleNames.filter((n) => !shorthands[n] &&
	!/^(background|font|columns|column-rule)$/.test(n));
class CSSStyleDeclaration {
	constructor(key, element, computed) {
		if (key !== state) illegal();
		Object.defineProperty(this, state, { value: { element, computed,
			text: null, map: null } });
	}
	get cssText() {
		return this[state].computed ? '' : writeStyle(styleMap(this));
	}
	set cssText(v) {
		if (!this[state].computed) this[state].element.setAttribute(
			'style', String(v));
	}
	get length() { return styleMap(this).size; }
	get parentRule() { return null; }
	item(i) { return [...styleMap(this).keys()][i] || ''; }
	getPropertyValue(name) {
		const s = this[state];
		name = styleName(name);
		if (s.computed) return computedValue(s.element, name);
		return findValue(styleMap(this), name);
	}
	getPropertyPriority(name) {
		const map = styleMap(this);
		name = styleName(name);
		return (shorthands[name] || [name]).every((p) =>
			map.get(p)?.important) ? 'important' : '';
	}
	setProperty(name, value, priority = '') {
		const s = this[state];
		if (s.computed) throw new DOMException(
			'Computed styles are read only',
			'NoModificationAllowedError');
		name = styleName(name);
		value = value === null || value === undefined ? '' :
			String(value).trim();
		if (value === '') {
			this.removeProperty(name);
			return;
		}
		priority = String(priority ?? '').toLowerCase();
		if (priority !== '' && priority !== 'important') return;
		const important = priority === 'important';
		const list = readDeclaration(name, value);
		if (list === null) return;
		const map = styleMap(this);
		let changed = false;
		for (const [n, v] of list) {
			const old = map.get(n);
			if (old && old.value === v && old.important === important) {
				continue;
			}
			map.set(n, { value: v, important });
			changed = true;
		}
		if (changed) this.#write(map);
	}
	#write(map) {
		const s = this[state];
		s.text = writeStyle(map);
		s.element.setAttribute('style', s.text);
	}
	removeProperty(name) {
		if (this[state].computed) throw new DOMException(
			'Computed styles are read only',
			'NoModificationAllowedError');
		const map = styleMap(this);
		name = styleName(name);
		const old = findValue(map, name);
		let changed = false;
		for (const n of [name, ...shorthands[name] || []]) {
			changed = map.delete(n) || changed;
		}
		if (changed) this.#write(map);
		return old;
	}
	[Symbol.iterator]() { return styleMap(this).keys(); }
}
tagged(CSSStyleDeclaration);
/* Libraries look here to see what is supported */
for (const name of [...styleNames, 'css-float']) {
	const property = name === 'css-float' ? 'float' : name;
	const d = { configurable: true, enumerable: true,
		get() { return this.getPropertyValue(property); },
		set(v) { this.setProperty(property, v); } };
	Object.defineProperty(CSSStyleDeclaration.prototype, camel(name), d);
	if (name.includes('-')) {
		Object.defineProperty(CSSStyleDeclaration.prototype, name,
			{ ...d, enumerable: false });
	}
}
/* Everything else is kept in the attribute, but not said to be supported */
const styleProxy = {
	get(target, key) {
		if (typeof key === 'symbol' || key in target) {
			const v = Reflect.get(target, key, target);
			return typeof v === 'function' && key !== 'constructor' ?
				v.bind(target) : v;
		}
		if (/^\d+$/.test(key)) return target.item(key) || undefined;
		const text = target.getPropertyValue(dashed(key));
		return text === '' && !(dashed(key) in propertyGrammars) ?
			undefined : text;
	},
	set(target, key, value) {
		if (typeof key === 'symbol' || key in target) {
			return Reflect.set(target, key, value, target);
		}
		target.setProperty(dashed(key), value);
		return true;
	}
};
const makeStyle = (element, computed) => new Proxy(new CSSStyleDeclaration(
	state, element, computed), styleProxy);

/** Split a style sheet or a block at the end of every rule. */
const splitRules = (text) => {
	const list = [];
	let part = '', depth = 0;
	for (const [s] of text.matchAll(
			/\/\*[^]*?(?:\*\/|$)|<!--|-->|"(?:[^"\\]|\\[^])*"?|'(?:[^'\\]|\\[^])*'?|\\[^]|[^"'\\/<;(){}[\]-]+|[^]/g)) {
		if (/^(\/\*|<!--|-->)/.test(s)) continue;
		part += s;
		if (/^[({[]$/.test(s)) depth++;
		else if (/^[)}\]]$/.test(s)) depth = Math.max(0, depth - 1);
		if (depth === 0 && (s === '}' || s === ';')) {
			if (part.trim() !== ';') list.push(part.trim());
			part = '';
		}
	}
	if (part.trim()) list.push(part.trim() + ('}'.repeat(depth)));
	return list;
};
/** Write a selector in the usual way, an error if it is not valid. */
const readSelector = (text) => {
	const list = splitList2(text);
	for (const s of list) {
		const plain = s.replace(/::?(before|after|first-line|first-letter)$|::[-\w]+(\([^)]*\))?$/i,
			'') || '*';
		document.createDocumentFragment().querySelector(/[\s>+~]$/.test(plain) ?
			plain + '*' : plain);
	}
	return list.map((s) => s.replace(/\s*([>+~])\s*(?![^([]*[)\]])/g, ' $1 ')
		.trim().replace(/\s+/g, ' ')).join(', ');
};
const splitList2 = (text) => {
	const list = [];
	let part = '', depth = 0;
	for (const [s] of text.matchAll(/"[^"]*"|'[^']*'|\\[^]|[^]/g)) {
		if (/^[([]$/.test(s)) depth++;
		else if (/^[)\]]$/.test(s)) depth--;
		if (s === ',' && depth === 0) {
			list.push(part.trim());
			part = '';
		} else {
			part += s;
		}
	}
	list.push(part.trim());
	return list;
};
class CSSRuleList {
	constructor() { illegal(); }
	get length() { return ns.listLength(this); }
	item(i) { return this[i] ?? null; }
}
Object.defineProperty(CSSRuleList.prototype, Symbol.iterator, {
	value: Array.prototype.values, writable: true, configurable: true });
class MediaList {
	constructor(key, text) {
		if (key !== state) illegal();
		this.mediaText = text;
	}
	get length() { return this.mediaText ? this.mediaText.split(',').length : 0; }
	item(i) { return this.mediaText.split(',')[i]?.trim() ?? null; }
	toString() { return this.mediaText; }
}
class CSSRule {
	constructor(key, text, parent) {
		if (key !== state) illegal();
		Object.defineProperty(this, state, { value: { text, parent } });
	}
	get cssText() { return this[state].text; }
	set cssText(v) {}
	get type() { return 0; }
	get parentRule() {
		const { parent } = this[state];
		return parent instanceof CSSRule ? parent : null;
	}
	get parentStyleSheet() {
		const { parent } = this[state];
		return parent instanceof CSSRule ? parent.parentStyleSheet : parent;
	}
}
for (const [key, value] of Object.entries({ STYLE_RULE: 1, CHARSET_RULE: 2,
		IMPORT_RULE: 3, MEDIA_RULE: 4, FONT_FACE_RULE: 5, PAGE_RULE: 6,
		KEYFRAMES_RULE: 7, KEYFRAME_RULE: 8, SUPPORTS_RULE: 12 })) {
	CSSRule[key] = CSSRule.prototype[key] = value;
}
const styleChanged = (rule) => {
	let p = rule[state].parent;
	while (p instanceof CSSRule) p = p[state].parent;
	if (p) writeSheet(p);
};
class CSSStyleRule extends CSSRule {
	constructor(key, text, parent) {
		super(key, text, parent);
		const i = text.indexOf('{'), s = this[state];
		s.selector = readSelector(text.slice(0, i));
		s.block = text.slice(i + 1).replace(/\}\s*$/, '').trim();
	}
	get type() { return 1; }
	get selectorText() { return this[state].selector; }
	set selectorText(v) {
		try {
			this[state].selector = readSelector(String(v));
		} catch (e) {
			return;
		}
		styleChanged(this);
	}
	get style() {
		const s = this[state];
		return s.style ||= makeStyle({
			getAttribute: () => s.block,
			setAttribute: (name, text) => {
				s.block = text;
				styleChanged(this);
			} }, false);
	}
	get cssText() {
		const text = this.style.cssText;
		return `${this.selectorText} { ${text}${text ? ' ' : ''}}`;
	}
	get cssRules() { return ns.makeList(CSSRuleList.prototype, []); }
}
/** Rules which have others inside */
class CSSGroupingRule extends CSSRule {
	constructor(key, text, parent) {
		super(key, text, parent);
		const i = text.indexOf('{'), s = this[state];
		s.head = text.slice(0, i).trim().replace(/\s+/g, ' ');
		s.rules = readRules(text.slice(i + 1).replace(/\}\s*$/, ''), this);
	}
	get cssRules() {
		return ns.makeList(CSSRuleList.prototype, () => this[state].rules);
	}
	insertRule(rule, i = 0) {
		const r = insertInto(this, this[state].rules, rule, i);
		styleChanged(this);
		return r;
	}
	deleteRule(i) {
		removeFrom(this[state].rules, i);
		styleChanged(this);
	}
	get cssText() {
		return `${this[state].head} {\n${this[state].rules.map((r) =>
			'  ' + r.cssText + '\n').join('')}}`;
	}
}
class CSSConditionRule extends CSSGroupingRule {
	get conditionText() { return this[state].head.replace(/^@[-\w]+\s*/, ''); }
}
class CSSMediaRule extends CSSConditionRule {
	get type() { return 4; }
	get media() { return new MediaList(state, this.conditionText); }
}
class CSSSupportsRule extends CSSConditionRule {
	get type() { return 12; }
}
class CSSImportRule extends CSSRule {
	get type() { return 3; }
	get href() {
		return /^@import\s+(?:url\(\s*)?["']?([^"')\s;]+)/i.exec(
			this[state].text)?.[1] ?? '';
	}
	get styleSheet() { return null; }
}
class CSSFontFaceRule extends CSSRule {
	get type() { return 5; }
	get style() {
		return makeStyle({ getAttribute: () => this[state].text.replace(
			/^[^{]*\{|\}\s*$/g, ''), setAttribute() {} }, false);
	}
}
class CSSKeyframesRule extends CSSRule {
	get type() { return 7; }
	get name() {
		return /^@[-\w]+\s+("[^"]*"|[^\s{]+)/.exec(this[state].text)?.[1]
			.replace(/"/g, '') ?? '';
	}
	get cssRules() { return ns.makeList(CSSRuleList.prototype, []); }
}
for (const c of [CSSRuleList, MediaList, CSSRule, CSSStyleRule,
	CSSGroupingRule, CSSConditionRule, CSSMediaRule, CSSSupportsRule,
	CSSImportRule, CSSFontFaceRule, CSSKeyframesRule]) tagged(c);
const ruleClasses = { media: CSSMediaRule, supports: CSSSupportsRule,
	import: CSSImportRule, 'font-face': CSSFontFaceRule,
	keyframes: CSSKeyframesRule, '-webkit-keyframes': CSSKeyframesRule,
	layer: CSSGroupingRule, container: CSSConditionRule };
/** Make a rule of its text, an error if it is not valid. */
const readRule = (text, parent) => {
	const at = /^@([-\w]+)/.exec(text);
	if (at) return new (ruleClasses[at[1].toLowerCase()] || CSSRule)(state,
		text, parent);
	if (!/^[^{}]+\{/.test(text)) throw new DOMException(
		'The rule is not valid', 'SyntaxError');
	return new CSSStyleRule(state, text, parent);
};
const readRules = (text, parent) => {
	const list = [];
	for (const s of splitRules(text)) {
		try {
			list.push(readRule(s, parent));
		} catch (e) {
			/* Rules which are not valid are ignored */
		}
	}
	return list;
};
const insertInto = (parent, rules, text, i) => {
	const parts = splitRules(String(text));
	if (parts.length !== 1) throw new DOMException('This is not one rule',
		'SyntaxError');
	const rule = readRule(parts[0], parent);
	if (i > rules.length || i < 0) throw new DOMException(
		'There is no such place', 'IndexSizeError');
	rules.splice(i, 0, rule);
	return i;
};
const removeFrom = (rules, i) => {
	if (i >= rules.length || i < 0 || i === undefined) throw new DOMException(
		'There is no such rule', 'IndexSizeError');
	rules.splice(i, 1);
};
/** Put rules back into the element, so that the engine reads them. */
const writeSheet = (sheet) => {
	const s = sheet[state];
	s.text = s.rules.map((r) => r.cssText).join('\n');
	if (s.node) s.node.textContent = s.text;
};
class CSSStyleSheet {
	constructor(node) {
		node = node instanceof Node ? node : null;
		Object.defineProperty(this, state, { value: { node, text: null,
			rules: [] } });
		this.disabled = false;
	}
	get ownerNode() { return this[state].node; }
	get ownerRule() { return null; }
	get parentStyleSheet() { return null; }
	get href() { return null; }
	get type() { return 'text/css'; }
	get title() { return this[state].node?.title || null; }
	get media() {
		return new MediaList(state, this[state].node?.media || '');
	}
	get cssRules() {
		return ns.makeList(CSSRuleList.prototype, () => rulesOf(this));
	}
	get rules() { return this.cssRules; }
	insertRule(rule, i = 0) {
		const r = insertInto(this, rulesOf(this), rule, i);
		writeSheet(this);
		return r;
	}
	deleteRule(i) {
		removeFrom(rulesOf(this), i);
		writeSheet(this);
	}
	removeRule(i = 0) { this.deleteRule(i); }
	addRule(selector, text, i = this.cssRules.length) {
		this.insertRule(`${selector} { ${text} }`, i);
		return -1;
	}
	replaceSync(text) {
		this[state].rules = readRules(String(text), this);
		writeSheet(this);
	}
	replace(text) {
		this.replaceSync(text);
		return Promise.resolve(this);
	}
}
/** Get rules of a sheet, they are read again after the element has changed. */
const rulesOf = (sheet) => {
	const s = sheet[state], text = s.node ? s.node.textContent : s.text;
	if (s.node && text !== s.text) {
		s.text = text;
		s.rules = readRules(text, sheet);
	}
	return s.rules;
};
tagged(CSSStyleSheet);

/* Elements ----------------------------------------------------------------*/

class Attr {
	#element; #value;
	constructor(element, name, value) {
		this.#element = element;
		this.#value = value;
		this.name = this.nodeName = this.localName = name;
		this.nodeType = 2;
		this.specified = true;
		this.namespaceURI = null;
	}
	get ownerElement() { return this.#element; }
	get value() {
		const v = this.#element && this.#element.getAttribute(this.name);
		return typeof v === 'string' ? v : this.#value;
	}
	set value(v) {
		this.#value = String(v);
		if (this.#element) this.#element.setAttribute(this.name, v);
	}
	get nodeValue() { return this.value; }
	set nodeValue(v) { this.value = v; }
	get textContent() { return this.value; }
}
tagged(Attr);
class NamedNodeMap {
	constructor() { illegal(); }
	get length() { return ns.listLength(this); }
	item(i) { return this[i] ?? null; }
	getNamedItem(name) {
		name = String(name).toLowerCase();
		return ns.readList(this).find((a) => a.name.toLowerCase() === name) ??
			null;
	}
	setNamedItem(a) {
		const old = this.getNamedItem(a.name);
		const e = ns.readList(this)[0]?.ownerElement;
		if (e) e.setAttribute(a.name, a.value);
		return old;
	}
	removeNamedItem(name) {
		const a = this.getNamedItem(name);
		if (!a) throw new DOMException('There is no such attribute',
			'NotFoundError');
		a.ownerElement.removeAttribute(a.name);
		return a;
	}
}
Object.defineProperty(NamedNodeMap.prototype, Symbol.iterator, {
	value: Array.prototype.values, writable: true, configurable: true });
tagged(NamedNodeMap);

class DOMRectReadOnly {
	constructor(x = 0, y = 0, width = 0, height = 0) {
		Object.assign(this, { x, y, width, height, left: x, top: y,
			right: x + width, bottom: y + height });
	}
	toJSON() { return { ...this }; }
}
class DOMRect extends DOMRectReadOnly {}
tagged(DOMRect);
const noRect = [0, 0, 0, 0, 0, 0, 0, 0];
const rectOf = (node) => nodeRect(node) || noRect;
/** Get the box of an element in the window. */
const boxOf = (node) => {
	const r = node instanceof Element ? rectOf(node) : noRect, v = view();
	return new DOMRect(r[0] - v[2], r[1] - v[3], r[2], r[3]);
};
const isScroller = (e) => e === document.documentElement ||
	e === document.body;

/** Make nodes of a text with HTML. */
const parse = (html, context) => {
	const name = context && context.nodeType === 1 && context.localName !==
		'template' ? context.localName : 'div';
	const holder = document.createElement(name);
	const f = document.createDocumentFragment();
	innerHTML.set.call(holder, String(html));
	while (holder.firstChild) f.appendChild(holder.firstChild);
	return f;
};

class Element extends Node {
	get id() { return this.getAttribute('id') || ''; }
	set id(v) { this.setAttribute('id', v); }
	get className() { return this.getAttribute('class') || ''; }
	set className(v) { this.setAttribute('class', v); }
	get classList() {
		const s = stateOf(this);
		return s.classes || (s.classes = new DOMTokenList(this, 'class'));
	}
	set classList(v) { this.setAttribute('class', v); }
	get slot() { return this.getAttribute('slot') || ''; }
	set slot(v) { this.setAttribute('slot', v); }
	get prefix() { return null; }
	get shadowRoot() { return null; }
	get assignedSlot() { return null; }
	get attributes() {
		return ns.makeList(NamedNodeMap.prototype, () => {
			const list = listAttributes.call(this), map = [];
			for (let i = 0; i < list.length; i += 2) {
				map.push(new Attr(this, list[i], list[i + 1]));
			}
			return map;
		}, (name) => this.getAttributeNode(name) ?? undefined);
	}
	get outerHTML() { return getOuter.call(this); }
	set outerHTML(html) {
		const parent = this.parentNode;
		if (parent) parent.replaceChild(parse(html, parent), this);
	}
	getAttributeNames() {
		return listAttributes.call(this).filter((v, i) => i % 2 === 0);
	}
	hasAttributes() { return listAttributes.call(this).length > 0; }
	getAttributeNode(name) {
		const v = this.getAttribute(name);
		return v === null ? null : new Attr(this, String(name)
			.toLowerCase(), v);
	}
	setAttributeNode(a) {
		const old = this.getAttributeNode(a.name);
		this.setAttribute(a.name, a.value);
		return old;
	}
	removeAttributeNode(a) {
		this.removeAttribute(a.name);
		return a;
	}
	getAttributeNS(uri, name) {
		const v = this.getAttribute(name);
		return v !== null ? v : this.getAttribute(
			String(name).replace(/^.*:/, ''));
	}
	setAttributeNS(uri, name, value) { this.setAttribute(name, value); }
	hasAttributeNS(uri, name) { return this.hasAttribute(name); }
	removeAttributeNS(uri, name) { this.removeAttribute(name); }
	toggleAttribute(name, force) {
		const has = this.hasAttribute(name);
		if (force === undefined) force = !has;
		if (force && !has) this.setAttribute(name, '');
		if (!force && has) this.removeAttribute(name);
		return !!force;
	}
	webkitMatchesSelector(text) { return this.matches(text); }
	insertAdjacentElement(where, node) {
		const parent = this.parentNode;
		switch (String(where).toLowerCase()) {
		case 'beforebegin':
			return parent && parent.insertBefore(node, this);
		case 'afterbegin':
			return this.insertBefore(node, this.firstChild);
		case 'beforeend':
			return this.appendChild(node);
		case 'afterend':
			return parent && parent.insertBefore(node,
				this.nextSibling);
		}
		throw new DOMException('No such place', 'SyntaxError');
	}
	insertAdjacentText(where, text) {
		this.insertAdjacentElement(where, document.createTextNode(text));
	}
	insertAdjacentHTML(where, html) {
		const inside = /^(afterbegin|beforeend)$/i.test(where);
		this.insertAdjacentElement(where, parse(html, inside ? this :
			this.parentNode));
	}
	setHTMLUnsafe(html) { this.innerHTML = html; }
	getHTML() { return this.innerHTML; }
	getBoundingClientRect() { return boxOf(this); }
	getClientRects() {
		const list = nodeRect(this) === null ? [] : [boxOf(this)];
		list.item = (i) => list[i] || null;
		return list;
	}
	checkVisibility() { return nodeRect(this) !== null; }
	get clientWidth() {
		return this === document.documentElement ? view()[0] :
			rectOf(this)[4];
	}
	get clientHeight() {
		return this === document.documentElement ? view()[1] :
			rectOf(this)[5];
	}
	get clientLeft() {
		const r = rectOf(this);
		return Math.floor((r[2] - r[4]) / 2);
	}
	get clientTop() {
		const r = rectOf(this);
		return Math.floor((r[3] - r[5]) / 2);
	}
	get scrollWidth() { return rectOf(this)[6]; }
	get scrollHeight() { return rectOf(this)[7]; }
	get scrollLeft() { return isScroller(this) ? view()[2] : 0; }
	set scrollLeft(v) { if (isScroller(this)) ns.scroll(+v, view()[3]); }
	get scrollTop() { return isScroller(this) ? view()[3] : 0; }
	set scrollTop(v) { if (isScroller(this)) ns.scroll(view()[2], +v); }
	scrollTo(x, y) { if (isScroller(this)) window.scrollTo(x, y); }
	scroll(x, y) { this.scrollTo(x, y); }
	scrollBy(x, y) { if (isScroller(this)) window.scrollBy(x, y); }
	scrollIntoView(how) {
		const r = nodeRect(this), v = view();
		if (r === null) return;
		ns.scroll(v[2], Math.max(0, how === false ? r[1] + r[3] - v[1] :
			r[1]));
	}
	animate() {
		/* There are no animations, so they are over at once */
		const a = new EventTarget();
		const nothing = () => undefined;
		Object.assign(a, { playState: 'finished', onfinish: null,
			currentTime: 0, effect: null, play: nothing,
			pause: nothing, cancel: nothing, finish: nothing,
			reverse: nothing, finished: Promise.resolve() });
		window.setTimeout(() => {
			const e = new Event('finish');
			dispatch(a, e);
			if (typeof a.onfinish === 'function') a.onfinish(e);
		}, 0);
		return a;
	}
	getAnimations() { return []; }
	setPointerCapture() {}
	releasePointerCapture() {}
	hasPointerCapture() { return false; }
	requestFullscreen() {
		return Promise.reject(new TypeError('Not supported'));
	}
}
ns.defineElement(Element.prototype);
const [getOuter, listAttributes, getValue, setValue, getChecked, setChecked,
	getSelected, setSelected] = take(Element.prototype, ['outerText',
	'listAttributes', 'getValue', 'setValue', 'getChecked', 'setChecked',
	'getSelected', 'setSelected']);
const innerHTML = Object.getOwnPropertyDescriptor(Element.prototype,
	'innerHTML');
define(Element.prototype, childNode);
define(Element.prototype, parentNode);
tagged(Element);

const globalEvents = `abort animationcancel animationend animationiteration
animationstart auxclick beforeinput blur cancel canplay change click close
contextmenu copy cut dblclick drag dragend dragenter dragleave dragover
dragstart drop durationchange ended error focus formdata gotpointercapture
input invalid keydown keypress keyup load loadeddata loadedmetadata loadstart
lostpointercapture mousedown mouseenter mouseleave mousemove mouseout mouseover
mouseup paste pause play playing pointercancel pointerdown pointerenter
pointerleave pointermove pointerout pointerover pointerup progress reset
resize scroll scrollend securitypolicyviolation select selectionchange
selectstart submit toggle touchcancel touchend touchmove touchstart
transitioncancel transitionend transitionrun transitionstart wheel`
	.split(/\s+/);

/** Which element has the focus? */
let active = null;
const moveFocus = (node) => {
	const old = active;
	const tell = (target, type, relatedTarget, bubbles) => target &&
		fire(target, type, FocusEvent, { bubbles, composed: true,
			relatedTarget, view: window });
	if (old === node) return;
	active = node;
	ns.setFocus(node);
	tell(old, 'blur', node, false);
	tell(old, 'focusout', node, true);
	tell(node, 'focus', old, false);
	tell(node, 'focusin', old, true);
};
ns.focused = (node) => moveFocus(node);

/** Send a click which a script has made and do what it does. */
const activate = (element, event) => {
	const box = element.localName === 'input' && /^(checkbox|radio)$/
		.test(element.type) ? element : null;
	const old = box && box.checked;
	const other = box && box.type === 'radio' && !old && box.name ?
		controls(box.form || document).find((n) => n.type === 'radio' &&
		n.name === box.name && n.checked) : null;
	if (box) box.checked = box.type === 'radio' || !old;
	if (!dispatch(element, event)) {
		if (box) box.checked = old;
		if (other) other.checked = true;
		return false;
	}
	if (box) {
		if (box.checked !== old && box.isConnected) {
			fire(box, 'input', InputEvent);
			fire(box, 'change', Event);
		}
		return true;
	}
	for (let n = element; n && n.nodeType === 1; n = n.parentNode) {
		if (n.localName === 'a' && n.hasAttribute('href')) {
			go(n.href, false);
			break;
		}
		if (n.localName === 'label') {
			const c = n.control;
			if (c && c !== element && !c.contains(element)) c.click();
			break;
		}
		if ((n.localName === 'button' || n.localName === 'input') &&
				n.form && !n.disabled) {
			if (n.type === 'submit' || n.type === 'image') {
				n.form.requestSubmit(n);
			} else if (n.type === 'reset') {
				n.form.reset();
			}
			break;
		}
	}
	return true;
};

const dataProxy = (element) => ({
	get(t, key) {
		if (typeof key === 'symbol') return undefined;
		const v = element.getAttribute('data-' + dashed(key));
		return v === null ? undefined : v;
	},
	set(t, key, value) {
		element.setAttribute('data-' + dashed(key), value);
		return true;
	},
	has(t, key) {
		return typeof key === 'string' && element.hasAttribute(
			'data-' + dashed(key));
	},
	deleteProperty(t, key) {
		element.removeAttribute('data-' + dashed(key));
		return true;
	},
	ownKeys() {
		return element.getAttributeNames().filter((n) =>
			n.startsWith('data-')).map((n) => camel(n.slice(5)));
	},
	getOwnPropertyDescriptor(t, key) {
		const v = this.get(t, key);
		return v === undefined ? undefined : { value: v, writable: true,
			enumerable: true, configurable: true };
	}
});
/** What HTML and other elements have */
const styled = {
	get style() {
		const s = stateOf(this);
		return s.style || (s.style = makeStyle(this, false));
	},
	set style(v) { this.setAttribute('style', v); },
	get dataset() {
		const s = stateOf(this);
		return s.data || (s.data = new Proxy({}, dataProxy(this)));
	},
	get tabIndex() {
		const v = parseInt(this.getAttribute('tabindex'), 10);
		return isNaN(v) ? /^(a|button|input|select|textarea)$/
			.test(this.localName) ? 0 : -1 : v;
	},
	set tabIndex(v) { this.setAttribute('tabindex', v); },
	focus() {
		if (active === this || this.disabled) return;
		ns.focus(this);
		moveFocus(this);
	},
	blur() {
		if (active !== this) return;
		ns.focus(null);
		moveFocus(null);
	}
};

const definitions = [];
let upgrading = null;
class HTMLElement extends Element {
	constructor() {
		/* Only elements which pages have defined can be made this way */
		let node = upgrading;
		upgrading = null;
		if (!node) {
			const d = definitions.find((d) => d.c === new.target);
			if (!d) illegal();
			node = makeElement.call(document, d.name);
			stateOf(node).upgraded = true;
		}
		return Object.setPrototypeOf(node, new.target.prototype);
	}
	get innerText() { return this.textContent; }
	set innerText(v) {
		const lines = String(v).split(/\r\n|\r|\n/);
		this.textContent = lines[0];
		for (const line of lines.slice(1)) {
			this.append(document.createElement('br'), line);
		}
	}
	get outerText() { return this.textContent; }
	get isContentEditable() { return false; }
	get contentEditable() {
		return this.getAttribute('contenteditable') || 'inherit';
	}
	set contentEditable(v) { this.setAttribute('contenteditable', v); }
	get offsetWidth() { return rectOf(this)[2]; }
	get offsetHeight() { return rectOf(this)[3]; }
	get offsetParent() {
		if (this === document.body || nodeRect(this) === null) {
			return null;
		}
		for (let n = this.parentElement; n; n = n.parentElement) {
			if (n === document.body || /^(td|th|table)$/
				.test(n.localName) || (nodeStyle(n, 'position') ||
				'static') !== 'static') return n;
		}
		return null;
	}
	get offsetLeft() {
		const p = this.offsetParent;
		return rectOf(this)[0] - (p && p !== document.body ?
			rectOf(p)[0] : 0);
	}
	get offsetTop() {
		const p = this.offsetParent;
		return rectOf(this)[1] - (p && p !== document.body ?
			rectOf(p)[1] : 0);
	}
	click() {
		if (this.disabled) return;
		activate(this, new PointerEvent('click', { bubbles: true,
			cancelable: true, composed: true, view: window,
			detail: 1 }));
	}
	attachInternals() {
		throw new DOMException('Not supported', 'NotSupportedError');
	}
}
define(HTMLElement.prototype, styled);
handlers(HTMLElement.prototype, globalEvents);
tagged(HTMLElement);
class SVGElement extends Element {
	get className() {
		const v = this.getAttribute('class') || '';
		return { baseVal: v, animVal: v };
	}
	set className(v) { this.setAttribute('class', v); }
	get ownerSVGElement() {
		return this.parentElement ? this.parentElement.closest('svg') :
			null;
	}
	getBBox() { return boxOf(this); }
}
define(SVGElement.prototype, styled);
handlers(SVGElement.prototype, globalEvents);
tagged(SVGElement);
class SVGGraphicsElement extends SVGElement {}
class SVGSVGElement extends SVGGraphicsElement {}

/** Add properties which are the same as attributes. */
const reflect = (c, kind, names) => {
	for (let name of names.split(' ')) {
		let attribute = name.toLowerCase();
		if (name.includes('=')) [name, attribute] = name.split('=');
		let get, set = function (v) { this.setAttribute(attribute, v); };
		if (kind === 'text') {
			get = function () {
				return this.getAttribute(attribute) || '';
			};
		} else if (kind === 'url') {
			get = function () {
				const v = this.getAttribute(attribute);
				if (v === null) return '';
				const u = tryURL(v, ns.url(true));
				return u ? u.href : v;
			};
		} else if (kind === 'flag') {
			get = function () { return this.hasAttribute(attribute); };
			set = function (v) { this.toggleAttribute(attribute,
				!!v); };
		} else {
			get = function () {
				const v = parseInt(this.getAttribute(attribute),
					10);
				return isNaN(v) ? kind : v;
			};
		}
		Object.defineProperty(c.prototype, name, { get, set,
			enumerable: true, configurable: true });
	}
};
reflect(HTMLElement, 'text', 'title lang dir accessKey inputMode ' +
	'enterKeyHint autocapitalize nonce');
reflect(HTMLElement, 'flag', 'hidden draggable inert autofocus');
for (const name of `role ariaAtomic ariaAutoComplete ariaBusy ariaChecked
ariaColCount ariaColIndex ariaColSpan ariaCurrent ariaDescription ariaDisabled
ariaExpanded ariaHasPopup ariaHidden ariaInvalid ariaKeyShortcuts ariaLabel
ariaLevel ariaLive ariaModal ariaMultiLine ariaMultiSelectable ariaOrientation
ariaPlaceholder ariaPosInSet ariaPressed ariaReadOnly ariaRequired
ariaRoleDescription ariaRowCount ariaRowIndex ariaRowSpan ariaSelected
ariaSetSize ariaSort ariaValueMax ariaValueMin ariaValueNow ariaValueText`
		.split(/\s+/)) {
	const attribute = name.replace(/^aria/, 'aria-').toLowerCase();
	Object.defineProperty(Element.prototype, name, { enumerable: true,
		configurable: true,
		get() { return this.getAttribute(attribute); },
		set(v) {
			if (v === null || v === undefined) {
				this.removeAttribute(attribute);
			} else {
				this.setAttribute(attribute, v);
			}
		} });
}

const elements = { HTMLElement, SVGElement, SVGGraphicsElement,
	SVGSVGElement };
/** Make the class of elements with some tags. */
const element = (name, tags, members = {}, base = HTMLElement) => {
	const key = 'HTML' + name + 'Element';
	const c = { [key]: class extends base {} }[key];
	define(c.prototype, members);
	tagged(c, key);
	elements[key] = c;
	for (const tag of tags.split(' ')) if (tag) ns.tags[tag] = c.prototype;
	return c;
};
for (const [name, tags] of [['Html', 'html'], ['Head', 'head'],
		['Body', 'body'], ['Div', 'div'], ['Span', 'span'],
		['Paragraph', 'p'], ['Heading', 'h1 h2 h3 h4 h5 h6'],
		['BR', 'br'], ['HR', 'hr'], ['Pre', 'pre'], ['UList', 'ul'],
		['DList', 'dl'], ['Quote', 'blockquote q'], ['Mod', 'ins del'],
		['Picture', 'picture'], ['TableCaption', 'caption'],
		['Legend', 'legend'], ['Unknown', '']]) element(name, tags);
const hasText = {
	get text() { return this.textContent; },
	set text(v) { this.textContent = v; } };
element('Title', 'title', hasText);
reflect(element('OList', 'ol'), 0, 'start');
reflect(element('LI', 'li'), 0, 'value');
reflect(element('Base', 'base'), 'url', 'href');
reflect(element('Meta', 'meta'), 'text',
	'name content charset media httpEquiv=http-equiv');
reflect(element('Time', 'time'), 'text', 'dateTime');
reflect(element('Data', 'data'), 'text', 'value');
reflect(element('Param', 'param'), 'text', 'name value');
reflect(element('Map', 'map'), 'text', 'name');
reflect(element('Details', 'details'), 'flag', 'open');
reflect(element('Dialog', 'dialog', {
	show() { this.open = true; },
	showModal() { this.open = true; },
	get returnValue() { return stateOf(this).result || ''; },
	set returnValue(v) { stateOf(this).result = String(v); },
	close(v) {
		if (!this.open) return;
		this.open = false;
		if (v !== undefined) this.returnValue = v;
		fire(this, 'close', Event, { bubbles: false });
	} }), 'flag', 'open');

/** The parts of the address of a link */
const linkMembers = {
	get origin() { const u = tryURL(this.href); return u ? u.origin : ''; },
	get relList() {
		const s = stateOf(this);
		return s.rel || (s.rel = new DOMTokenList(this, 'rel'));
	},
	toString() { return this.href; } };
for (const part of ['protocol', 'host', 'hostname', 'port', 'pathname',
		'search', 'hash', 'username', 'password']) {
	Object.defineProperty(linkMembers, part, { enumerable: true,
		get() {
			const u = tryURL(this.href);
			return u ? u[part] : part === 'protocol' ? ':' : '';
		},
		set(v) {
			const u = tryURL(this.href);
			if (u) { u[part] = v; this.href = u.href; }
		} });
}
const Anchor = element('Anchor', 'a', linkMembers);
define(Anchor.prototype, hasText);
reflect(Anchor, 'url', 'href');
reflect(Anchor, 'text', 'target rel download hreflang type name ping ' +
	'referrerPolicy');
const Area = element('Area', 'area', linkMembers);
reflect(Area, 'url', 'href');
reflect(Area, 'text', 'target rel alt coords shape');
const Link = element('Link', 'link', { get sheet() { return null; } });
Object.defineProperty(Link.prototype, 'relList',
	Object.getOwnPropertyDescriptor(Anchor.prototype, 'relList'));
reflect(Link, 'url', 'href');
reflect(Link, 'text', 'rel media type as crossOrigin integrity hreflang ' +
	'referrerPolicy');
reflect(Link, 'flag', 'disabled');
const Style = element('Style', 'style', {
	get sheet() {
		const s = stateOf(this);
		return s.sheet || (s.sheet = new CSSStyleSheet(this));
	} });
reflect(Style, 'text', 'media type');
reflect(Style, 'flag', 'disabled');
const Script = element('Script', 'script', hasText);
Object.defineProperty(Script, 'supports', { value: (type) =>
	type === 'classic' || type === 'module' || type === 'importmap' });
reflect(Script, 'url', 'src');
reflect(Script, 'text', 'type charset crossOrigin integrity htmlFor=for ' +
	'event referrerPolicy');
reflect(Script, 'flag', 'defer async noModule');

const Picture = element('Image', 'img', {
	get complete() { return !this.src || !!stateOf(this).loaded; },
	get naturalWidth() { return rectOf(this)[2]; },
	get naturalHeight() { return rectOf(this)[3]; },
	get currentSrc() { return this.src; },
	get width() {
		return rectOf(this)[2] || parseInt(this.getAttribute('width'),
			10) || 0;
	},
	set width(v) { this.setAttribute('width', v); },
	get height() {
		return rectOf(this)[3] || parseInt(this.getAttribute('height'),
			10) || 0;
	},
	set height(v) { this.setAttribute('height', v); },
	decode() { return Promise.resolve(); } });
reflect(Picture, 'url', 'src');
reflect(Picture, 'text', 'alt srcset sizes useMap crossOrigin loading ' +
	'decoding name align referrerPolicy fetchPriority');
reflect(Picture, 'flag', 'isMap');
const Source = element('Source', 'source');
reflect(Source, 'text', 'media sizes srcset type');
reflect(Source, 'url', 'src');
const Frame = element('IFrame', 'iframe frame', {
	get contentWindow() { return null; },
	get contentDocument() { return null; } });
reflect(Frame, 'url', 'src');
reflect(Frame, 'text', 'name srcdoc width height allow sandbox ' +
	'frameBorder scrolling referrerPolicy loading');
reflect(Frame, 'flag', 'allowFullscreen');
reflect(element('Embed', 'embed'), 'url', 'src');
reflect(element('Object', 'object'), 'url', 'data');
const Canvas = element('Canvas', 'canvas', {
	/* Nothing can be drawn yet, null says so */
	getContext() { return null; },
	toDataURL() { return 'data:,'; } });
reflect(Canvas, 300, 'width');
reflect(Canvas, 150, 'height');
const Media = element('Media', '', {
	get paused() { return true; }, get ended() { return false; },
	get duration() { return NaN; }, get readyState() { return 0; },
	get networkState() { return 3; }, get error() { return null; },
	load() {}, pause() {}, canPlayType() { return ''; },
	play() { return Promise.reject(new DOMException('Not supported',
		'NotSupportedError')); } });
for (const [name, tags] of [['Video', 'video'], ['Audio', 'audio']]) {
	const c = element(name, tags, {}, Media);
	reflect(c, 'url', 'src poster');
	reflect(c, 'flag', 'autoplay loop controls playsInline muted');
	reflect(c, 'text', 'preload crossOrigin');
}

/* Tables */
const childrenOf = (node, names) => listChildren.call(node, true).filter((n) =>
	names.includes(n.localName));
const sections = ['tbody', 'thead', 'tfoot'];
element('TableSection', sections.join(' '), {
	get rows() { return collection(() => childrenOf(this, ['tr'])); },
	insertRow(i = -1) {
		return this.insertBefore(document.createElement('tr'),
			i < 0 ? null : this.rows[i] || null);
	},
	deleteRow(i) { const r = this.rows; r[i < 0 ? r.length + i : i]
		.remove(); } });
element('Table', 'table', {
	get tBodies() { return collection(() => childrenOf(this, ['tbody'])); },
	get tHead() { return childrenOf(this, ['thead'])[0] || null; },
	get tFoot() { return childrenOf(this, ['tfoot'])[0] || null; },
	get caption() { return childrenOf(this, ['caption'])[0] || null; },
	get rows() {
		return collection(() => childrenOf(this, ['tr', ...sections])
			.flatMap((n) => n.localName === 'tr' ? [n] :
			childrenOf(n, ['tr'])));
	},
	createTBody() {
		return this.appendChild(document.createElement('tbody'));
	},
	createTHead() {
		return this.tHead || this.insertBefore(
			document.createElement('thead'), this.firstChild);
	},
	insertRow(i = -1) {
		const all = this.rows, row = document.createElement('tr');
		if (i >= 0 && i < all.length) {
			return all[i].parentNode.insertBefore(row, all[i]);
		}
		return (this.tBodies[this.tBodies.length - 1] ||
			this.createTBody()).appendChild(row);
	},
	deleteRow(i) { const r = this.rows; r[i < 0 ? r.length + i : i]
		.remove(); } });
element('TableRow', 'tr', {
	get cells() { return collection(() => childrenOf(this, ['td', 'th'])); },
	get rowIndex() {
		const t = this.closest('table');
		return t ? [...t.rows].indexOf(this) : -1;
	},
	get sectionRowIndex() {
		return this.parentNode ? childrenOf(this.parentNode, ['tr'])
			.indexOf(this) : -1;
	},
	insertCell(i = -1) {
		return this.insertBefore(document.createElement('td'),
			i < 0 ? null : this.cells[i] || null);
	},
	deleteCell(i) { this.cells[i].remove(); } });
const Cell = element('TableCell', 'td th', {
	get cellIndex() {
		return this.parentNode ? childrenOf(this.parentNode,
			['td', 'th']).indexOf(this) : -1;
	} });
reflect(Cell, 1, 'colSpan rowSpan');
reflect(Cell, 'text', 'headers scope abbr');
reflect(element('TableCol', 'col colgroup'), 1, 'span');

const plainFirst = Object.getOwnPropertyDescriptor(Node.prototype,
	'firstChild').get;
element('Template', 'template', {
	/* The parser puts the content in the element, it is moved from there */
	get content() {
		const s = stateOf(this);
		if (!s.content) s.content = document.createDocumentFragment();
		for (let n; (n = plainFirst.call(this));) s.content.appendChild(n);
		return s.content;
	},
	get innerHTML() {
		const d = document.createElement('div');
		d.appendChild(this.content.cloneNode(true));
		return innerHTML.get.call(d);
	},
	set innerHTML(html) { this.content.replaceChildren(parse(html)); },
	cloneNode(deep = false) {
		const n = Node.prototype.cloneNode.call(this, false);
		if (deep) n.content.appendChild(this.content.cloneNode(true));
		return n;
	} });
const plainNode = (key) => Object.getOwnPropertyDescriptor(Node.prototype, key);
for (const key of ['childNodes', 'firstChild', 'lastChild']) {
	const { get } = plainNode(key);
	Object.defineProperty(elements.HTMLTemplateElement.prototype, key, {
		configurable: true, enumerable: true, get() {
			/* What the parser has put there goes to the content first */
			const s = stateOf(this);
			if (!s.moved && get !== undefined) {
				s.moved = true;
				if (plainNode('firstChild').get.call(this)) this.content;
			}
			return get.call(this);
		} });
}
define(elements.HTMLHtmlElement.prototype, {
	get innerHTML() { return innerHTML.get.call(this); },
	set innerHTML(html) {
		html = String(html ?? '');
		const d = makeDocument(html);
		const after = /<\/body>\s*((?:<!--[^]*?-->\s*)+)(?:<\/html>\s*)?$/i
			.exec(html);
		const root = d.documentElement;
		if (after) {
			for (const [, text] of after[1].matchAll(/<!--([^]*?)-->/g)) {
				if (d.body.lastChild?.nodeType === 8) {
					d.body.lastChild.remove();
				}
				root.append(document.createComment(text));
			}
		}
		this.replaceChildren(...root.childNodes);
	} });
element('Slot', 'slot', {
	assignedNodes() { return []; }, assignedElements() { return []; } });

/* Forms */
const validity = Object.freeze({ valid: true, valueMissing: false,
	typeMismatch: false, patternMismatch: false, tooLong: false,
	tooShort: false, rangeUnderflow: false, rangeOverflow: false,
	stepMismatch: false, badInput: false, customError: false });
const control = {
	get form() {
		const id = this.getAttribute('form');
		return id ? document.getElementById(id) : this.closest('form');
	},
	get labels() {
		const list = this.id ? queryAll.call(document,
			`label[for="${this.id.replace(/["\\]/g, '\\$&')}"]`) : [];
		const l = this.closest('label');
		if (l && !list.includes(l)) list.push(l);
		return asList(list);
	},
	get willValidate() { return !this.disabled; },
	get validity() {
		const message = stateOf(this).message;
		const missing = !!this.required && !this.disabled &&
			(this.type === 'checkbox' || this.type === 'radio' ?
			!this.checked : this.value === '');
		return missing || message ? { ...validity, valid: false,
			valueMissing: missing, customError: !!message } :
			validity;
	},
	get validationMessage() {
		return stateOf(this).message || (this.validity.valueMissing ?
			'Please fill out this field.' : '');
	},
	setCustomValidity(m) { stateOf(this).message = String(m); },
	checkValidity() {
		if (this.validity.valid) return true;
		fire(this, 'invalid', Event, { bubbles: false,
			cancelable: true });
		return false;
	},
	reportValidity() { return this.checkValidity(); }
};
/* Selections in controls are not known here */
const textual = {
	get selectionStart() { return this.value.length; },
	set selectionStart(v) {},
	get selectionEnd() { return this.value.length; },
	set selectionEnd(v) {},
	get selectionDirection() { return 'none'; },
	select() { this.focus(); },
	setSelectionRange() {},
	setRangeText(text) { this.value += text; }
};
const inputTypes = `hidden text search tel url email password date month week time
datetime-local number range color checkbox radio file submit image reset
button`.split(/\s+/);
/** Take out what a field cannot have. */
const cleanValue = (type, v) => {
	switch (type) {
	case 'text': case 'search': case 'tel': case 'password':
		return v.replace(/[\r\n]/g, '');
	case 'url': case 'email':
		return v.replace(/[\r\n]/g, '').trim();
	case 'number':
		return /^-?(\d+(\.\d+)?|\.\d+)(e[-+]?\d+)?$/i.test(v) ? v : '';
	default: return v;
	}
};
const Input = element('Input', 'input', control);
define(Input.prototype, textual);
define(Input.prototype, {
	get type() {
		const t = (this.getAttribute('type') || 'text').toLowerCase();
		return inputTypes.includes(t) ? t : 'text';
	},
	set type(v) { this.setAttribute('type', v); },
	get value() {
		if (/^(checkbox|radio)$/.test(this.type)) {
			return this.getAttribute('value') ?? 'on';
		}
		return cleanValue(this.type, getValue.call(this) ?? '');
	},
	set value(v) {
		v = cleanValue(this.type, v === null ? '' : String(v));
		if (/^(checkbox|radio|hidden|submit|button|reset)$/
				.test(this.type)) {
			this.setAttribute('value', v);
		}
		/* The library of the document writes it to the attribute */
		const s = stateOf(this);
		s.initial ??= this.getAttribute('value') ?? '';
		setValue.call(this, v);
	},
	get defaultValue() {
		return stateOf(this).initial ?? this.getAttribute('value') ?? '';
	},
	set defaultValue(v) {
		stateOf(this).initial = undefined;
		this.setAttribute('value', v);
	},
	get valueAsNumber() {
		return this.value === '' ? NaN : Number(this.value);
	},
	set valueAsNumber(v) { this.value = isNaN(v) ? '' : v; },
	get valueAsDate() {
		const d = new Date(this.value);
		return isNaN(d) ? null : d;
	},
	get checked() { return getChecked.call(this); },
	set checked(v) {
		if (v && this.type === 'radio' && this.name) {
			const root = this.form || this.getRootNode();
			for (const n of queryAll.call(root, 'input')) {
				if (n !== this && n.type === 'radio' &&
						n.name === this.name) {
					setChecked.call(n, false);
				}
			}
		}
		setChecked.call(this, !!v);
	},
	get indeterminate() { return !!stateOf(this).mixed; },
	set indeterminate(v) { stateOf(this).mixed = !!v; },
	/* Scripts can not get files yet */
	get files() { return this.type === 'file' ? [] : null; },
	get list() {
		return document.getElementById(this.getAttribute('list'));
	},
	stepUp(n = 1) {
		this.valueAsNumber = (+this.value || 0) + n * (+this.step || 1);
	},
	stepDown(n = 1) { this.stepUp(-n); },
	showPicker() {} });
reflect(Input, 'text', 'name placeholder min max step pattern accept alt ' +
	'autocomplete formAction formMethod dirName');
reflect(Input, 'url', 'src');
reflect(Input, 'flag', 'disabled readOnly required multiple ' +
	'defaultChecked=checked formNoValidate');
reflect(Input, -1, 'maxLength minLength');
reflect(Input, 20, 'size');
const TextArea = element('TextArea', 'textarea', control);
define(TextArea.prototype, textual);
define(TextArea.prototype, {
	get type() { return 'textarea'; },
	get value() { return getValue.call(this) ?? this.textContent; },
	set value(v) { setValue.call(this, v === null ? '' : String(v)); },
	get defaultValue() { return this.textContent; },
	set defaultValue(v) { this.textContent = v; },
	get textLength() { return this.value.length; } });
reflect(TextArea, 'text', 'name placeholder autocomplete wrap');
reflect(TextArea, 'flag', 'disabled readOnly required');
reflect(TextArea, -1, 'maxLength minLength');
reflect(TextArea, 20, 'cols');
reflect(TextArea, 2, 'rows');
const Button = element('Button', 'button', control);
define(Button.prototype, {
	get type() {
		const v = (this.getAttribute('type') || '').toLowerCase();
		return v === 'button' || v === 'reset' ? v : 'submit';
	},
	set type(v) { this.setAttribute('type', v); } });
reflect(Button, 'text', 'name value formAction formMethod');
reflect(Button, 'flag', 'disabled formNoValidate');
/** Get options which are selected, one always is without multiple. */
const chosen = (select) => {
	const all = queryAll.call(select, 'option');
	const list = all.filter((o) => getSelected.call(o));
	if (select.multiple) return list;
	if (list.length) return list.slice(-1);
	return stateOf(select).none ? [] : all.filter((o) => !o.disabled)
		.slice(0, 1);
};
const Option = element('Option', 'option', {
	get value() { return this.getAttribute('value') ?? this.text; },
	set value(v) { this.setAttribute('value', v); },
	get text() { return this.textContent.trim().replace(/\s+/g, ' '); },
	set text(v) { this.textContent = v; },
	get label() { return this.getAttribute('label') || this.text; },
	set label(v) { this.setAttribute('label', v); },
	get selected() {
		const s = this.closest('select');
		return s ? chosen(s).includes(this) : getSelected.call(this);
	},
	set selected(v) {
		const s = this.closest('select');
		if (v && s && !s.multiple) {
			for (const o of queryAll.call(s, 'option')) {
				if (o !== this) setSelected.call(o, false);
			}
		}
		setSelected.call(this, !!v);
	},
	get index() {
		const s = this.closest('select');
		return s ? queryAll.call(s, 'option').indexOf(this) : 0;
	},
	get form() {
		const s = this.closest('select');
		return s ? s.form : null;
	} });
reflect(Option, 'flag', 'disabled defaultSelected=selected');
const OptGroup = element('OptGroup', 'optgroup');
reflect(OptGroup, 'text', 'label');
reflect(OptGroup, 'flag', 'disabled');
const Select = element('Select', 'select', control);
define(Select.prototype, {
	get type() { return this.multiple ? 'select-multiple' : 'select-one'; },
	get options() {
		const select = this;
		const list = collection(() => queryAll.call(select, 'option'));
		Object.defineProperties(list, {
			add: { value: (o, before) => select.add(o, before) },
			remove: { value: (i) => select.remove(i) },
			selectedIndex: { get: () => select.selectedIndex,
				set: (v) => { select.selectedIndex = v; } } });
		return list;
	},
	get selectedOptions() { return collection(() => chosen(this)); },
	get length() { return queryAll.call(this, 'option').length; },
	set length(n) {
		for (const o of queryAll.call(this, 'option').slice(n)) {
			o.remove();
		}
	},
	get selectedIndex() {
		return queryAll.call(this, 'option').indexOf(chosen(this)[0]);
	},
	set selectedIndex(i) {
		stateOf(this).none = i < 0;
		queryAll.call(this, 'option').forEach((o, j) =>
			setSelected.call(o, i === j));
	},
	get value() {
		const o = chosen(this)[0];
		return o ? o.value : '';
	},
	set value(v) {
		this.selectedIndex = queryAll.call(this, 'option')
			.findIndex((o) => o.value === String(v));
	},
	item(i) { return queryAll.call(this, 'option')[i] || null; },
	add(o, before = null) {
		if (typeof before === 'number') before = this.item(before);
		if (before) before.parentNode.insertBefore(o, before);
		else this.appendChild(o);
	},
	remove(i) {
		if (i === undefined) childNode.remove.call(this);
		else if (this.item(i)) this.item(i).remove();
	} });
reflect(Select, 'text', 'name autocomplete');
reflect(Select, 'flag', 'disabled required multiple');
reflect(Select, 0, 'size');
const Label = element('Label', 'label', {
	get control() {
		return this.htmlFor ? document.getElementById(this.htmlFor) :
			this.querySelector('button,input:not([type=hidden]),' +
			'meter,output,progress,select,textarea');
	},
	get form() { return this.control ? this.control.form : null; } });
reflect(Label, 'text', 'htmlFor=for');
/** Get controls of a form, they can be found by name. */
const controls = (form) => {
	const list = queryAll.call(form,
		'button,fieldset,input,object,output,select,textarea');
	if (form.localName === 'form' && form.id) {
		for (const n of queryAll.call(document, '[form]')) {
			if (n.getAttribute('form') === form.id &&
				!list.includes(n)) list.push(n);
		}
	}
	return list;
};
/** What a form or a group of fields has. */
class HTMLFormControlsCollection extends HTMLCollection {
	namedItem(name) { return namedControl.call(this, String(name)) ?? null; }
}
tagged(HTMLFormControlsCollection);
const namedControl = function (name) {
	const get = () => ns.readList(this).filter((n) => name !== '' &&
		(n.getAttribute('id') === name || n.getAttribute('name') === name));
	const list = get();
	return list.length < 2 ? list[0] : ns.makeList(RadioNodeList.prototype,
		get);
};
const controlList = (form) => ns.makeList(HTMLFormControlsCollection.prototype,
	() => controls(form).filter((n) => n.type !== 'image'), namedControl);
const FieldSet = element('FieldSet', 'fieldset', control);
define(FieldSet.prototype, {
	get type() { return 'fieldset'; },
	get elements() { return controlList(this); } });
reflect(FieldSet, 'text', 'name');
reflect(FieldSet, 'flag', 'disabled');
element('DataList', 'datalist', {
	get options() {
		return collection(() => queryAll.call(this, 'option'));
	} });
const Output = element('Output', 'output', control);
define(Output.prototype, {
	get value() { return this.textContent; },
	set value(v) { this.textContent = v; } });
for (const [name, tag] of [['Progress', 'progress'], ['Meter', 'meter']]) {
	element(name, tag, {
		get value() { return +this.getAttribute('value') || 0; },
		set value(v) { this.setAttribute('value', v); },
		get max() { return +this.getAttribute('max') || 1; },
		set max(v) { this.setAttribute('max', v); },
		get position() {
			return this.hasAttribute('value') ? this.value /
				this.max : -1;
		} });
}
const Form = element('Form', 'form', {
	get elements() { return controlList(this); },
	get length() { return this.elements.length; },
	get action() {
		const v = this.getAttribute('action');
		const u = tryURL(v || ns.url(false), ns.url(true));
		return u ? u.href : v;
	},
	set action(v) { this.setAttribute('action', v); },
	get method() {
		return (this.getAttribute('method') || 'get').toLowerCase();
	},
	set method(v) { this.setAttribute('method', v); },
	submit() { ns.submit(this); },
	requestSubmit(button = null) {
		if (!this.noValidate && !this.checkValidity()) return;
		if (fire(this, 'submit', SubmitEvent, { cancelable: true,
			submitter: button })) ns.submit(button || this);
	},
	reset() {
		if (!fire(this, 'reset', Event, { cancelable: true })) return;
		for (const n of controls(this)) {
			if (n.localName === 'textarea') {
				n.value = n.defaultValue;
			} else if (n.localName === 'select') {
				for (const o of queryAll.call(n, 'option')) {
					setSelected.call(o, o.defaultSelected);
				}
			} else if (n.localName !== 'input') {
				continue;
			} else if (/^(checkbox|radio)$/.test(n.type)) {
				n.checked = n.defaultChecked;
			} else if (!/^(hidden|submit|button|reset)$/
					.test(n.type)) {
				n.value = n.defaultValue;
			}
		}
	},
	checkValidity() {
		let good = true;
		for (const n of controls(this)) {
			if (n.checkValidity && !n.checkValidity()) good = false;
		}
		return good;
	},
	reportValidity() { return this.checkValidity(); } });
reflect(Form, 'text', 'name target enctype encoding=enctype autocomplete ' +
	'acceptCharset=accept-charset');
reflect(Form, 'flag', 'noValidate');

/* Changes of the document -------------------------------------------------*/

/** Call a function of an element which a page has defined. */
const react = (node, name, ...args) => {
	if (typeof node[name] !== 'function') return;
	try {
		node[name](...args);
	} catch (e) {
		ns.report(e);
	}
};
const upgrade = (node) => {
	const d = definitions.find((d) => d.name === node.localName);
	if (!d || stateOf(node).upgraded) return;
	stateOf(node).upgraded = true;
	upgrading = node;
	try {
		new d.c();
	} catch (e) {
		upgrading = null;
		ns.report(e);
		return;
	}
	for (const name of d.observed) {
		const v = node.getAttribute(name);
		if (v !== null) react(node, 'attributeChangedCallback', name,
			null, v, null);
	}
};
const forCustom = (root, f) => {
	if (root.nodeType !== 1 && root.nodeType !== 11) return;
	const list = queryAll.call(root, '*');
	if (root.nodeType === 1) list.unshift(root);
	for (const n of list) if (n.localName.includes('-')) f(n);
};
const waiting = new Map();
class CustomElementRegistry {
	define(name, c) {
		if (definitions.some((d) => d.name === name || d.c === c)) {
			throw new DOMException(`${name} is already defined`,
				'NotSupportedError');
		}
		definitions.push({ name, c,
			observed: [...(c.observedAttributes || [])] });
		ns.watch(true);
		for (const n of queryAll.call(document, escapeName(name))) {
			upgrade(n);
			react(n, 'connectedCallback');
		}
		if (waiting.has(name)) waiting.get(name).resolve(c);
	}
	get(name) {
		const d = definitions.find((d) => d.name === name);
		return d && d.c;
	}
	getName(c) {
		const d = definitions.find((d) => d.c === c);
		return d ? d.name : null;
	}
	whenDefined(name) {
		if (this.get(name)) return Promise.resolve(this.get(name));
		if (!waiting.has(name)) {
			waiting.set(name, Promise.withResolvers());
		}
		return waiting.get(name).promise;
	}
	upgrade(root) { forCustom(root, upgrade); }
}
tagged(CustomElementRegistry);

let observers = [];
class MutationObserver {
	#callback; #records = []; #waiting = false;
	constructor(callback) {
		if (typeof callback !== 'function') {
			throw new TypeError('The callback is not a function');
		}
		this.#callback = callback;
	}
	observe(target, options = {}) {
		const o = { ...options };
		if ((o.attributeFilter || o.attributeOldValue) &&
			o.attributes === undefined) o.attributes = true;
		if (o.characterDataOldValue) o.characterData = true;
		if (!o.childList && !o.attributes && !o.characterData) {
			throw new TypeError('There is nothing to observe');
		}
		observers = observers.filter((x) => x.observer !== this ||
			x.target !== target);
		observers.push({ observer: this, target, o,
			add: (r) => this.#add(r) });
		ns.watch(true);
	}
	#add(record) {
		this.#records.push(record);
		if (this.#waiting) return;
		this.#waiting = true;
		window.queueMicrotask(() => {
			this.#waiting = false;
			const list = this.takeRecords();
			if (list.length) this.#callback.call(this, list, this);
		});
	}
	takeRecords() { return this.#records.splice(0); }
	disconnect() {
		this.#records = [];
		observers = observers.filter((x) => x.observer !== this);
		if (!observers.length && !definitions.length) ns.watch(false);
	}
}
tagged(MutationObserver);
const kinds = { c: 'childList', a: 'attributes', t: 'characterData' };
/** Something in a tree has changed: children, an attribute or a text. */
ns.changed = (what, target, added, removed, name, old) => {
	const type = kinds[what];
	added = added || [];
	removed = removed || [];
	for (const x of observers) {
		if (!x.o[type] || (x.target !== target && !(x.o.subtree &&
			x.target.contains(target))) || (what === 'a' &&
			x.o.attributeFilter && !x.o.attributeFilter
			.includes(name))) continue;
		x.add({ type, target, addedNodes: asList(added.slice()),
			removedNodes: asList(removed.slice()),
			previousSibling: added.length ?
				added[0].previousSibling : null,
			nextSibling: added.length ?
				added[added.length - 1].nextSibling : null,
			attributeName: name ?? null, attributeNamespace: null,
			oldValue: (what === 'a' ? x.o.attributeOldValue :
				x.o.characterDataOldValue) ? old ?? null :
				null });
	}
	if (!definitions.length) return;
	if (what === 'a') {
		const d = definitions.find((d) => d.name === target.localName);
		if (d && d.observed.includes(name)) react(target,
			'attributeChangedCallback', name, old ?? null,
			target.getAttribute(name), null);
	}
	for (const n of removed) {
		forCustom(n, (e) => react(e, 'disconnectedCallback'));
	}
	if (added.length && target.isConnected) {
		for (const n of added) {
			forCustom(n, (e) => {
				upgrade(e);
				react(e, 'connectedCallback');
			});
		}
	}
};

/* Everything is said to be visible, so that pages load all their parts */
class IntersectionObserver {
	#callback; #targets = new Set();
	constructor(callback, options = {}) {
		this.#callback = callback;
		this.root = options.root || null;
		this.rootMargin = options.rootMargin || '0px';
		this.thresholds = [].concat(options.threshold || 0);
	}
	observe(target) {
		this.#targets.add(target);
		window.setTimeout(() => {
			if (!this.#targets.has(target)) return;
			const r = boxOf(target), v = view();
			this.#callback([{ target, isIntersecting: true,
				intersectionRatio: 1, boundingClientRect: r,
				intersectionRect: r, time: now() - origin,
				rootBounds: new DOMRect(0, 0, v[0], v[1]) }],
				this);
		}, 0);
	}
	unobserve(target) { this.#targets.delete(target); }
	disconnect() { this.#targets.clear(); }
	takeRecords() { return []; }
}
tagged(IntersectionObserver);
const resizeObservers = new Map();
class ResizeObserver {
	#callback; #targets = new Map();
	constructor(callback) { this.#callback = callback; }
	observe(target) {
		this.#targets.set(target, '');
		resizeObservers.set(this, () => this.#check());
		window.setTimeout(() => this.#check(), 0);
	}
	unobserve(target) { this.#targets.delete(target); }
	disconnect() { this.#targets.clear(); resizeObservers.delete(this); }
	#check() {
		const list = [];
		for (const [target, old] of this.#targets) {
			const r = rectOf(target), size = `${r[4]} ${r[5]}`;
			if (size === old) continue;
			this.#targets.set(target, size);
			const box = [{ inlineSize: r[4], blockSize: r[5] }];
			list.push({ target, contentRect: new DOMRect(0, 0, r[4],
				r[5]), contentBoxSize: box, borderBoxSize:
				[{ inlineSize: r[2], blockSize: r[3] }],
				devicePixelContentBoxSize: box });
		}
		if (list.length) this.#callback(list, this);
	}
}
tagged(ResizeObserver);
class PerformanceObserver {
	observe() {}
	disconnect() {}
	takeRecords() { return []; }
	static supportedEntryTypes = [];
}

/* Addresses ---------------------------------------------------------------*/

const defaultPorts = { 'http:': '80', 'https:': '443', 'ws:': '80',
	'wss:': '443', 'ftp:': '21', 'file:': '' };
const utf8 = (s) => new Uint8Array(ns.encode(s));
const hex = (b) => (b < 16 ? '0' : '') + b.toString(16);
/** Encode characters which a part of an address can not have. */
const percent = (s, bad) => s.replace(bad, (c) => Array.from(utf8(c), (b) =>
	'%' + hex(b).toUpperCase()).join(''));
const badPath = /[^\x21\x24-\x3b\x3d\x40-\x5f\x61-\x7a\x7c\x7e]/gu;
const badQuery = /[^\x21\x24-\x26\x28-\x3b\x3d\x3f-\x7e]/gu;
const badHash = /[^\x21\x23-\x3b\x3d\x3f-\x5f\x61-\x7e]/gu;
const badUser = /[^\w\-.~!$&'()*+,%]/gu;

const cleanPath = (path) => {
	const out = [], parts = path.split('/').slice(1);
	parts.forEach((p, i) => {
		const last = i === parts.length - 1;
		const dots = p.replace(/%2e/gi, '.');
		if (dots === '..') out.pop();
		else if (dots !== '.') out.push(p);
		if (last && (dots === '..' || dots === '.')) out.push('');
	});
	return '/' + out.join('/');
};
/** Encode a name of a host with other characters than ASCII. */
const punycode = (label) => {
	const input = Array.from(label, (c) => c.codePointAt(0));
	let out = input.filter((c) => c < 128).map((c) =>
		String.fromCharCode(c)).join('');
	const basic = out.length;
	const digit = (d) => String.fromCharCode(d < 26 ? d + 97 : d + 22);
	let n = 128, delta = 0, bias = 72, h = basic;
	if (basic) out += '-';
	while (h < input.length) {
		const m = Math.min(...input.filter((c) => c >= n));
		delta += (m - n) * (h + 1);
		n = m;
		for (const c of input) {
			if (c < n) delta++;
			if (c !== n) continue;
			let q = delta;
			for (let k = 36; ; k += 36) {
				const t = k <= bias ? 1 : k >= bias + 26 ? 26 :
					k - bias;
				if (q < t) break;
				out += digit(t + (q - t) % (36 - t));
				q = Math.floor((q - t) / (36 - t));
			}
			out += digit(q);
			let d = h === basic ? Math.floor(delta / 700) :
				delta >> 1, k = 0;
			d += Math.floor(d / (h + 1));
			for (; d > 455; k += 36) d = Math.floor(d / 35);
			bias = k + Math.floor(36 * d / (d + 38));
			delta = 0;
			h++;
		}
		delta++;
		n++;
	}
	return 'xn--' + out;
};
const cleanHost = (host, special) => {
	if (/^\[[0-9a-f:.]+\]$/i.test(host)) return host.toLowerCase();
	if (!special) return host;
	try {
		host = decodeURIComponent(host).toLowerCase();
	} catch (e) {
		return null;
	}
	if (host === '' || /[\x00-\x20#%/:<>?@[\\\]^|]/.test(host)) return null;
	return host.normalize('NFC').split('.').map((l) =>
		/[^\x00-\x7f]/.test(l) ? punycode(l) : l).join('.');
};
/** Parse an address to its parts, null if it is not valid. */
const parseURL = (text, base) => {
	const u = { protocol: '', username: '', password: '', hostname: null,
		port: '', pathname: '', search: '', hash: '', opaque: false };
	text = text.replace(/^[\x00-\x20]+|[\x00-\x20]+$|[\t\n\r]/g, '');
	const h = text.indexOf('#');
	if (h >= 0) {
		u.hash = '#' + percent(text.slice(h + 1), badHash);
		text = text.slice(0, h);
	}
	const m = /^([a-z][a-z0-9+.-]*):/i.exec(text);
	let relative = !m;
	if (m) {
		u.protocol = m[1].toLowerCase() + ':';
		text = text.slice(m[0].length);
		/* https:page is relative to a page with https */
		relative = !!base && u.protocol === base.protocol &&
			u.protocol in defaultPorts && !/^[/\\]/.test(text);
	}
	if (relative) {
		if (!base) return null;
		u.protocol = base.protocol;
		if (base.opaque) return text === '' ? { ...base, hash: u.hash } :
			null;
	}
	const special = u.protocol in defaultPorts;
	const q = text.indexOf('?');
	const query = q >= 0 ? text.slice(q + 1) : null;
	if (q >= 0) text = text.slice(0, q);
	if (special) text = text.replace(/\\/g, '/');
	if (!relative && special && u.protocol !== 'file:') {
		text = '//' + text.replace(/^\/*/, '');
	}
	if (text.startsWith('//')) {
		const end = text.indexOf('/', 2);
		let auth = text.slice(2, end < 0 ? undefined : end);
		text = end < 0 ? '' : text.slice(end);
		const at = auth.lastIndexOf('@');
		if (at >= 0) {
			const user = auth.slice(0, at), c = user.indexOf(':');
			u.username = percent(c < 0 ? user : user.slice(0, c),
				badUser);
			if (c >= 0) u.password = percent(user.slice(c + 1),
				badUser);
			auth = auth.slice(at + 1);
		}
		const p = /:(\d*)$/.exec(auth);
		if (p) {
			auth = auth.slice(0, p.index);
			if (+p[1] > 65535) return null;
			if (p[1] !== '' && String(+p[1]) !==
				defaultPorts[u.protocol]) u.port = String(+p[1]);
		}
		u.hostname = u.protocol === 'file:' ? auth === 'localhost' ? '' :
			auth : cleanHost(auth, special);
		if (u.hostname === null) return null;
	} else if (relative) {
		const { username, password, hostname, port } = base;
		Object.assign(u, { username, password, hostname, port });
		if (text === '') {
			text = base.pathname;
			if (query === null) u.search = base.search;
		} else if (!text.startsWith('/')) {
			text = base.pathname.replace(/[^/]*$/, '') + text;
		}
	} else if (!special && !text.startsWith('/')) {
		u.opaque = true;
	} else if (u.protocol === 'file:') {
		u.hostname = '';
	}
	if (special && !text.startsWith('/')) text = '/' + text;
	u.pathname = u.opaque ? text : text === '' ? '' : cleanPath(percent(text,
		badPath));
	if (query) u.search = '?' + percent(query, badQuery);
	return u;
};
const joinURL = (u) => {
	let text = u.protocol;
	if (u.hostname !== null) {
		text += '//';
		if (u.username || u.password) {
			text += u.username + (u.password ? ':' + u.password :
				'') + '@';
		}
		text += u.hostname + (u.port ? ':' + u.port : '');
	}
	return text + u.pathname + u.search + u.hash;
};

const formEncode = (s) => encodeURIComponent(String(s).toWellFormed())
	.replace(/[!'()~]/g, (c) => '%' + hex(c.charCodeAt(0)).toUpperCase())
	.replace(/%20/g, '+');
const formDecode = (s) => {
	s = s.replace(/\+/g, ' ');
	try {
		return decodeURIComponent(s);
	} catch (e) {
		return s;
	}
};
/** Functions which lists of names and values have */
const pairs = {
	delete(k) { k = String(k); this[state].list = this[state].list
		.filter((p) => p[0] !== k); this[state].update(); },
	get(k) {
		const p = this[state].list.find((p) => p[0] === String(k));
		return p ? p[1] : null;
	},
	getAll(k) { return this[state].list.filter((p) => p[0] === String(k))
		.map((p) => p[1]); },
	has(k) { return this[state].list.some((p) => p[0] === String(k)); },
	forEach(f, self) {
		for (const [k, v] of this[state].list) f.call(self, v, k, this);
	},
	keys() { return this[state].list.map((p) => p[0]).values(); },
	values() { return this[state].list.map((p) => p[1]).values(); },
	entries() { return this[state].list.map((p) => p.slice()).values(); },
	[Symbol.iterator]() { return this.entries(); }
};
const readParams = (text) => text.replace(/^\?/, '').split('&')
	.filter(Boolean).map((p) => {
		const i = p.indexOf('=');
		return i < 0 ? [formDecode(p), ''] : [formDecode(p.slice(0, i)),
			formDecode(p.slice(i + 1))];
	});
class URLSearchParams {
	constructor(init = '') {
		const s = stateOf(this);
		s.update = () => undefined;
		if (init === null || typeof init !== 'object') {
			s.list = readParams(String(init));
		} else {
			s.list = (typeof init[Symbol.iterator] === 'function' ?
				[...init] : Object.entries(init)).map(([k, v]) =>
				[String(k), String(v)]);
		}
	}
	get size() { return this[state].list.length; }
	append(k, v) { this[state].list.push([String(k), String(v)]);
		this[state].update(); }
	set(k, v) {
		const s = this[state];
		const i = s.list.findIndex((p) => p[0] === String(k));
		if (i < 0) {
			this.append(k, v);
			return;
		}
		s.list[i][1] = String(v);
		s.list = s.list.filter((p, j) => j <= i || p[0] !== String(k));
		s.update();
	}
	sort() {
		this[state].list.sort((a, b) => a[0] < b[0] ? -1 :
			a[0] > b[0] ? 1 : 0);
		this[state].update();
	}
	toString() { return this[state].list.map((p) => formEncode(p[0]) + '=' +
		formEncode(p[1])).join('&'); }
}
define(URLSearchParams.prototype, pairs);
tagged(URLSearchParams);

const blobs = new Map();
class URL {
	#u; #params = null;
	constructor(url, base) {
		const b = base === undefined ? null : parseURL(String(base), null);
		this.#u = base !== undefined && !b ? null : parseURL(String(url),
			b);
		if (!this.#u) throw new TypeError('Invalid URL');
	}
	static canParse(url, base) { return tryURL(url, base) !== null; }
	static parse(url, base) { return tryURL(url, base); }
	static createObjectURL(blob) {
		const key = 'blob:' + new URL(ns.url(false)).origin + '/' +
			window.crypto.randomUUID();
		blobs.set(key, blob);
		return key;
	}
	static revokeObjectURL(key) { blobs.delete(key); }
	#sync() {
		if (this.#params) this.#params[state].list = readParams(
			this.#u.search);
	}
	get href() { return joinURL(this.#u); }
	set href(v) {
		const u = parseURL(String(v), null);
		if (!u) throw new TypeError('Invalid URL');
		this.#u = u;
		this.#sync();
	}
	get origin() {
		const u = this.#u;
		if (u.protocol === 'blob:') {
			const inner = tryURL(u.pathname);
			return inner ? inner.origin : 'null';
		}
		return u.protocol in defaultPorts && u.protocol !== 'file:' ?
			u.protocol + '//' + this.host : 'null';
	}
	get protocol() { return this.#u.protocol; }
	set protocol(v) {
		const u = this.#u;
		v = String(v).replace(/:.*$/, '').toLowerCase() + ':';
		if ((v in defaultPorts) !== (u.protocol in defaultPorts)) return;
		u.protocol = v;
		if (u.port === defaultPorts[v]) u.port = '';
	}
	get username() { return this.#u.username; }
	set username(v) { this.#u.username = percent(String(v), badUser); }
	get password() { return this.#u.password; }
	set password(v) { this.#u.password = percent(String(v), badUser); }
	get host() {
		return (this.#u.hostname || '') + (this.#u.port ? ':' +
			this.#u.port : '');
	}
	set host(v) {
		const m = /^(\[[^\]]*\]|[^:/?#]*)(?::(\d+))?/.exec(String(v));
		this.hostname = m[1];
		if (m[2]) this.port = m[2];
	}
	get hostname() { return this.#u.hostname || ''; }
	set hostname(v) {
		const h = cleanHost(String(v), this.#u.protocol in defaultPorts);
		if (h !== null && !this.#u.opaque) this.#u.hostname = h;
	}
	get port() { return this.#u.port; }
	set port(v) {
		const n = parseInt(v, 10);
		if (v === '') this.#u.port = '';
		else if (n >= 0 && n < 65536) this.#u.port = String(n) ===
			defaultPorts[this.#u.protocol] ? '' : String(n);
	}
	get pathname() { return this.#u.pathname; }
	set pathname(v) {
		if (this.#u.opaque) return;
		v = String(v);
		if (this.#u.protocol in defaultPorts) v = v.replace(/\\/g, '/');
		this.#u.pathname = cleanPath(percent((v.startsWith('/') ? '' :
			'/') + v, badPath));
	}
	get search() { return this.#u.search; }
	set search(v) {
		v = String(v).replace(/^\?/, '');
		this.#u.search = v ? '?' + percent(v, badQuery) : '';
		this.#sync();
	}
	get hash() { return this.#u.hash === '#' ? '' : this.#u.hash; }
	set hash(v) {
		v = String(v).replace(/^#/, '');
		this.#u.hash = v ? '#' + percent(v, badHash) : '';
	}
	get searchParams() {
		if (!this.#params) {
			const p = this.#params = new URLSearchParams(
				this.#u.search);
			p[state].update = () => {
				const text = p.toString();
				this.#u.search = text ? '?' + text : '';
			};
		}
		return this.#params;
	}
	toString() { return this.href; }
	toJSON() { return this.href; }
}
tagged(URL);
const tryURL = (url, base) => {
	try {
		return new URL(url, base);
	} catch (e) {
		return null;
	}
};

/* The address after pushState(), null if it is the one of the page */
let shown = null;
const states = [{ value: null, url: null }];
let position = 0;
const currentURL = () => new URL(shown || ns.url(false));
const withoutHash = (url) => url.replace(/#.*/s, '');
const setState = (value, url, replace) => {
	if (!replace) states.splice(++position);
	states[position] = { value, url };
	shown = url;
	ns.showURL(url);
};
/** Tell the page that its address has changed, but not the page. */
const tellState = (value, from) => {
	const to = currentURL();
	fire(window, 'popstate', PopStateEvent, { bubbles: false,
		state: value });
	if (from.hash !== to.hash) {
		fire(window, 'hashchange', HashChangeEvent, { bubbles: false,
			oldURL: from.href, newURL: to.href });
	}
};
const go = (url, replace) => {
	const from = currentURL(), to = tryURL(url, shown || ns.url(true));
	if (!to) throw new DOMException('Invalid URL', 'SyntaxError');
	if (to.protocol === 'javascript:') {
		window.setTimeout(formDecode(to.pathname), 0);
		return;
	}
	if (to.href.includes('#') && withoutHash(to.href) ===
		withoutHash(from.href)) {
		if (to.href !== from.href) {
			setState(null, to.href, replace);
			window.setTimeout(() => tellState(null, from), 0);
		}
		const n = document.getElementById(formDecode(to.hash.slice(1)));
		if (n) n.scrollIntoView();
		else if (/^(#top)?$/.test(to.hash)) window.scrollTo(0, 0);
		return;
	}
	ns.navigate(to.href, !!replace);
};
/** The user goes in the history, false if it is another page. */
ns.moveState = (n) => {
	const to = position + n;
	if (to < 0 || to >= states.length) return false;
	const from = currentURL();
	position = to;
	shown = states[to].url;
	ns.showURL(shown || ns.url(false));
	tellState(states[to].value, from);
	return true;
};
class Location {
	constructor(key) { if (key !== state) illegal(); }
	assign(url) { go(String(url), false); }
	replace(url) { go(String(url), true); }
	reload() { ns.navigate(currentURL().href, true); }
	toString() { return this.href; }
	get href() { return currentURL().href; }
	set href(v) { go(String(v), false); }
	get origin() { return currentURL().origin; }
	get ancestorOrigins() { return []; }
}
for (const part of ['protocol', 'host', 'hostname', 'port', 'pathname',
		'search', 'hash']) {
	Object.defineProperty(Location.prototype, part, { enumerable: true,
		configurable: true,
		get() { return currentURL()[part]; },
		set(v) {
			const u = currentURL();
			u[part] = v;
			go(u.href, false);
		} });
}
tagged(Location);
const changeState = (value, url, replace) => {
	let to = currentURL();
	value = value === undefined ? null : window.structuredClone(value);
	if (url !== undefined && url !== null) {
		const old = to.origin;
		to = tryURL(String(url), document.querySelector('base[href]') ?
			ns.url(true) : shown || ns.url(true));
		if (!to || to.origin !== old) throw new DOMException(
			'Another site can not be shown', 'SecurityError');
	}
	setState(value, to.href, replace);
};
class History {
	constructor(key) {
		if (key !== state) illegal();
		this.scrollRestoration = 'auto';
	}
	get length() { return states.length; }
	get state() { return states[position].value; }
	pushState(value, title, url) { changeState(value, url, false); }
	replaceState(value, title, url) { changeState(value, url, true); }
	back() { this.go(-1); }
	forward() { this.go(1); }
	go(n = 0) {
		n = Number(n) || 0;
		if (n === 0) {
			window.location.reload();
			return;
		}
		window.setTimeout(() => {
			if (!ns.moveState(n)) ns.history(n);
		}, 0);
	}
}
tagged(History);

/* Timers ------------------------------------------------------------------*/

const timers = new Map();
let nextTimer = 1, depth = 0;
const startTimer = (f, time, args, repeat) => {
	const id = nextTimer++, level = depth + 1;
	const run = typeof f === 'function' ? () => f.apply(window, args) :
		() => (0, eval)(String(f));
	time = Math.max(Number(time) || 0, 0);
	/* Pages which start a timer in a timer would never give others time */
	if (level > 5 || repeat) time = Math.max(time, 4);
	const start = () => timers.set(id, ns.timer(() => {
		if (repeat) start();
		else timers.delete(id);
		depth = level;
		try {
			run();
		} finally {
			depth = 0;
		}
	}, time));
	start();
	return id;
};
const stopTimer = (id) => {
	if (timers.has(id)) {
		ns.clearTimer(timers.get(id));
		timers.delete(id);
	}
};
let frames = new Map(), frameTimer = 0;
const runFrames = () => {
	const list = frames, time = now() - origin;
	frames = new Map();
	frameTimer = 0;
	currentFrames = list;
	for (const [id, f] of list) {
		try {
			f(time);
		} catch (e) {
			ns.report(e);
		}
	}
	for (const check of resizeObservers.values()) check();
};
let currentFrames = frames;

/* Data --------------------------------------------------------------------*/

const toBytes = (v) => ArrayBuffer.isView(v) ? new Uint8Array(v.buffer,
	v.byteOffset, v.byteLength) : new Uint8Array(v);
class TextEncoder {
	get encoding() { return 'utf-8'; }
	encode(s = '') { return utf8(String(s)); }
	encodeInto(s, to) {
		const b = utf8(String(s)), n = Math.min(b.length, to.length);
		to.set(b.subarray(0, n));
		return { read: s.length, written: n };
	}
}
class TextDecoder {
	#rest = new Uint8Array(0);
	constructor(encoding = 'utf-8', o = {}) {
		encoding = String(encoding).trim().toLowerCase();
		if (/^(utf-?8|unicode-1-1-utf-8)$/.test(encoding)) {
			this.encoding = 'utf-8';
		} else if (/^(latin1|iso-8859-1|(us-)?ascii|windows-1252)$/
				.test(encoding)) {
			this.encoding = 'windows-1252';
		} else {
			throw new RangeError('Unknown encoding ' + encoding);
		}
		this.fatal = !!o.fatal;
		this.ignoreBOM = !!o.ignoreBOM;
	}
	decode(data, o = {}) {
		let b = data === undefined ? new Uint8Array(0) : toBytes(data);
		if (this.encoding !== 'utf-8') {
			return Array.from(b, (c) => String.fromCharCode(c))
				.join('');
		}
		if (this.#rest.length) {
			const all = new Uint8Array(this.#rest.length + b.length);
			all.set(this.#rest);
			all.set(b, this.#rest.length);
			b = all;
			this.#rest = new Uint8Array(0);
		}
		let end = b.length;
		if (o.stream && end > 0) {
			/* The last character can be only partly there */
			let i = end - 1;
			while (i > 0 && i > end - 4 && (b[i] & 0xc0) === 0x80) {
				i--;
			}
			const need = b[i] >= 0xf0 ? 4 : b[i] >= 0xe0 ? 3 :
				b[i] >= 0xc0 ? 2 : 1;
			if (i + need > end) {
				end = i;
				this.#rest = b.slice(i);
			}
		}
		const s = end === 0 ? '' : ns.decode(b.buffer, b.byteOffset, end);
		if (this.fatal && s.includes('\ufffd')) {
			throw new TypeError('The text is not valid');
		}
		return !this.ignoreBOM && s.charCodeAt(0) === 0xfeff ?
			s.slice(1) : s;
	}
}
tagged(TextEncoder);
tagged(TextDecoder);

const base64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz' +
	'0123456789+/';
const toBase64 = (b) => {
	const out = [];
	for (let i = 0; i < b.length; i += 3) {
		const n = b[i] << 16 | (b[i + 1] || 0) << 8 | (b[i + 2] || 0);
		out.push(base64[n >> 18] + base64[n >> 12 & 63] +
			(i + 1 < b.length ? base64[n >> 6 & 63] : '=') +
			(i + 2 < b.length ? base64[n & 63] : '='));
	}
	return out.join('');
};
const btoa = (s) => {
	s = String(s);
	return toBase64(Uint8Array.from(s, (c) => {
		if (c.length > 1 || c.charCodeAt(0) > 255) {
			throw new DOMException('A character is not a byte',
				'InvalidCharacterError');
		}
		return c.charCodeAt(0);
	}));
};
const fromBase64 = (s) => {
	s = String(s).replace(/[\t\n\f\r ]/g, '');
	if (s.length % 4 === 0) s = s.replace(/==?$/, '');
	if (s.length % 4 === 1 || /[^A-Za-z0-9+/]/.test(s)) {
		throw new DOMException('The text is not valid',
			'InvalidCharacterError');
	}
	const out = new Uint8Array(Math.floor(s.length * 3 / 4));
	let bits = 0, n = 0, count = 0;
	for (const c of s) {
		bits = bits << 6 | base64.indexOf(c);
		n += 6;
		if (n >= 8) {
			n -= 8;
			out[count++] = bits >> n & 255;
			bits &= (1 << n) - 1;
		}
	}
	return out;
};
const toBinary = (b) => Array.from(b, (c) => String.fromCharCode(c)).join('');
const atob = (s) => toBinary(fromBase64(s));

const bytes = Symbol('bytes');
class Blob {
	constructor(parts = [], options = {}) {
		const list = Array.from(parts, (p) => p instanceof Blob ?
			p[bytes] : p instanceof ArrayBuffer ||
			ArrayBuffer.isView(p) ? toBytes(p) : utf8(String(p)));
		const all = new Uint8Array(list.reduce((n, p) => n + p.length,
			0));
		let i = 0;
		for (const p of list) {
			all.set(p, i);
			i += p.length;
		}
		Object.defineProperty(this, bytes, { value: all });
		this.type = String(options.type || '').toLowerCase();
	}
	get size() { return this[bytes].length; }
	slice(a = 0, b = this.size, type = '') {
		return new Blob([this[bytes].slice(a, b)], { type });
	}
	async arrayBuffer() { return this[bytes].slice().buffer; }
	async bytes() { return this[bytes].slice(); }
	async text() { return new TextDecoder().decode(this[bytes]); }
	stream() { return streamOf(this[bytes]); }
}
class File extends Blob {
	constructor(parts, name, options = {}) {
		super(parts, options);
		this.name = String(name);
		this.lastModified = options.lastModified || Date.now();
		this.webkitRelativePath = '';
	}
}
class FileReader extends EventTarget {
	constructor() {
		super();
		this.readyState = 0;
		this.result = this.error = null;
	}
	#read(blob, f) {
		this.readyState = 1;
		window.setTimeout(() => {
			const init = { loaded: blob.size, total: blob.size,
				lengthComputable: true, bubbles: false };
			this.result = f(blob[bytes]);
			this.readyState = 2;
			fire(this, 'load', ProgressEvent, init);
			fire(this, 'loadend', ProgressEvent, init);
		}, 0);
	}
	readAsText(b) { this.#read(b, (d) => new TextDecoder().decode(d)); }
	readAsArrayBuffer(b) { this.#read(b, (d) => d.slice().buffer); }
	readAsDataURL(b) {
		this.#read(b, (d) => 'data:' + (b.type ||
			'application/octet-stream') + ';base64,' + toBase64(d));
	}
	readAsBinaryString(b) { this.#read(b, toBinary); }
	abort() {}
}
handlers(FileReader.prototype, ['load', 'loadend', 'loadstart', 'error',
	'abort', 'progress']);
class FormData {
	constructor(form, button = null) {
		const s = stateOf(this);
		s.list = [];
		s.update = () => undefined;
		if (form === undefined) return;
		if (!(form instanceof elements.HTMLFormElement)) throw new TypeError(
			'This is not a form');
		if (button !== null) {
			if (!(button instanceof HTMLElement) || !/^(submit|image)$/
				.test(button.type)) throw new TypeError(
				'This is not a button which submits');
			if (button.form !== form) throw new DOMException(
				'The button belongs to another form', 'NotFoundError');
		}
		if (stateOf(form).collecting) throw new DOMException(
			'The form is being read', 'InvalidStateError');
		stateOf(form).collecting = true;
		try {
			for (const n of controls(form)) this.#read(n, button);
			fire(form, 'formdata', FormDataEvent, { formData: this });
		} finally {
			stateOf(form).collecting = false;
		}
	}
	#read(n, button) {
		const name = n.getAttribute('name') || '';
		if (n.disabled || n.closest('datalist') || n.closest(
			'fieldset[disabled]') || /^(fieldset|object|output)$/
			.test(n.localName)) return;
		if (n.type === 'image') {
			if (n !== button) return;
			const before = name ? name + '.' : '';
			this.append(before + 'x', 0);
			this.append(before + 'y', 0);
			return;
		}
		if (!name) return;
		if (n.localName === 'button' || /^(submit|button|reset)$/
				.test(n.type)) {
			if (n === button) this.append(name, n.value);
		} else if (n.localName === 'select') {
			for (const o of chosen(n)) {
				if (!o.disabled && !o.closest('optgroup[disabled]')) {
					this.append(name, o.value);
				}
			}
		} else if (n.type === 'file') {
			this.append(name, new File([], '', {
				type: 'application/octet-stream' }));
		} else if (n.type === 'hidden' && /^_charset_$/i.test(name)) {
			this.append(name, 'UTF-8');
		} else if (!/^(checkbox|radio)$/.test(n.type) || n.checked) {
			this.append(name, n.value);
			const dir = n.getAttribute('dirname');
			if (dir) this.append(dir, n.closest('[dir]')?.dir === 'rtl' ?
				'rtl' : 'ltr');
		}
	}
	append(k, v, name) {
		if (!(v instanceof Blob)) {
			if (name !== undefined) throw new TypeError(
				'This is not a file');
			v = String(v).toWellFormed();
		} else if (!(v instanceof File) || name !== undefined) {
			v = new File([v], name || 'blob', { type: v.type });
		}
		this[state].list.push([String(k).toWellFormed(), v]);
	}
	set(k, v, name) {
		/* It takes the place of the first one */
		const { list } = this[state];
		this.append(k, v, name);
		const entry = list.pop();
		const i = list.findIndex((x) => x[0] === entry[0]);
		if (i < 0) {
			list.push(entry);
			return;
		}
		list[i] = entry;
		this[state].list = list.filter((x, n) => n <= i ||
			x[0] !== entry[0]);
	}
}
define(FormData.prototype, pairs);
for (const c of [Blob, File, FileReader, FormData]) tagged(c);

/** Get bytes and the type of a body. */
const pack = (body) => {
	if (body === null || body === undefined) return [null, null];
	if (body instanceof Blob) return [body[bytes], body.type || null];
	if (body instanceof ArrayBuffer || ArrayBuffer.isView(body)) {
		return [toBytes(body), null];
	}
	if (body instanceof URLSearchParams) return [utf8(String(body)),
		'application/x-www-form-urlencoded;charset=UTF-8'];
	if (!(body instanceof FormData)) return [utf8(String(body)),
		'text/plain;charset=UTF-8'];
	const mark = '----' + window.crypto.randomUUID(), parts = [];
	const safe = (s) => String(s).replace(/\r\n|\r|\n/g, '%0D%0A')
		.replace(/"/g, '%22');
	for (const [k, v] of body) {
		parts.push(`--${mark}\r\nContent-Disposition: form-data; ` +
			`name="${safe(k)}"`);
		if (v instanceof File) parts.push(`; filename="${safe(v.name)}"` +
			`\r\nContent-Type: ${v.type ||
			'application/octet-stream'}`);
		parts.push('\r\n\r\n', v, '\r\n');
	}
	parts.push(`--${mark}--\r\n`);
	return [new Blob(parts)[bytes], 'multipart/form-data; boundary=' + mark];
};

/* The browser gives the data of answers at once, there is only one part */
class ReadableStream {
	#queue = []; #closed = false; #error = null; #waiting = []; #source;
	#controller;
	constructor(source = {}) {
		this.#source = source;
		this.#controller = {
			enqueue: (value) => {
				if (this.#waiting.length) this.#waiting.shift()
					.resolve({ value, done: false });
				else this.#queue.push(value);
			},
			close: () => {
				this.#closed = true;
				for (const w of this.#waiting.splice(0)) {
					w.resolve({ value: undefined,
						done: true });
				}
			},
			error: (e) => {
				this.#error = { e };
				for (const w of this.#waiting.splice(0)) {
					w.reject(e);
				}
			},
			desiredSize: 1
		};
		this.locked = false;
		if (source.start) source.start(this.#controller);
	}
	#read() {
		if (this.#queue.length) return Promise.resolve({
			value: this.#queue.shift(), done: false });
		if (this.#error) return Promise.reject(this.#error.e);
		if (this.#closed) return Promise.resolve({ value: undefined,
			done: true });
		const w = Promise.withResolvers();
		this.#waiting.push(w);
		if (this.#source.pull) this.#source.pull(this.#controller);
		return w.promise;
	}
	getReader() {
		if (this.locked) throw new TypeError('The stream is locked');
		this.locked = true;
		return { read: () => this.#read(), cancel: () => this.cancel(),
			releaseLock: () => { this.locked = false; },
			closed: Promise.resolve() };
	}
	async cancel() {
		this.#queue = [];
		this.#closed = true;
	}
	async *[Symbol.asyncIterator]() {
		for (;;) {
			const { value, done } = await this.#read();
			if (done) return;
			yield value;
		}
	}
}
tagged(ReadableStream);
const streamOf = (data) => new ReadableStream({ start(c) {
	if (data.length) c.enqueue(data);
	c.close();
} });

/* Network -----------------------------------------------------------------*/

const headerName = (k) => {
	k = String(k).toLowerCase();
	if (!/^[!#$%&'*+.^_`|~0-9a-z-]+$/.test(k)) {
		throw new TypeError('Invalid name of a header');
	}
	return k;
};
const headerValue = (v) => {
	v = String(v).trim();
	if (/[\0\r\n]/.test(v)) throw new TypeError('Invalid value of a header');
	return v;
};
class Headers {
	#map = new Map();
	constructor(init) {
		if (!init) return;
		for (const [k, v] of typeof init[Symbol.iterator] === 'function' ?
			init : Object.entries(init)) this.append(k, v);
	}
	append(k, v) {
		k = headerName(k);
		v = headerValue(v);
		this.#map.set(k, this.#map.has(k) ? this.#map.get(k) + ', ' + v :
			v);
	}
	set(k, v) { this.#map.set(headerName(k), headerValue(v)); }
	get(k) { return this.#map.get(headerName(k)) ?? null; }
	has(k) { return this.#map.has(headerName(k)); }
	delete(k) { this.#map.delete(headerName(k)); }
	getSetCookie() { return []; }
	entries() {
		return [...this.#map].sort((a, b) => a[0] < b[0] ? -1 : 1)
			.values();
	}
	forEach(f, self) {
		for (const [k, v] of this) f.call(self, v, k, this);
	}
	keys() { return [...this].map((p) => p[0]).values(); }
	values() { return [...this].map((p) => p[1]).values(); }
	[Symbol.iterator]() { return this.entries(); }
}
tagged(Headers);
const readHeaders = (text) => {
	const h = new Headers();
	for (const line of text.split(/\r?\n/)) {
		const i = line.indexOf(':');
		if (i <= 0) continue;
		try {
			h.append(line.slice(0, i).trim(), line.slice(i + 1));
		} catch (e) {
			/* A server has sent something strange, others are fine */
		}
	}
	return h;
};
/** Get what an address with its data in it has. */
const readLocal = (url) => {
	url = withoutHash(url);
	if (url.startsWith('blob:')) {
		const b = blobs.get(url);
		return b && [b.type, b[bytes]];
	}
	const m = /^data:([^,]*?)(;base64)?,(.*)$/s.exec(url);
	if (!m) return undefined;
	const text = unescape(m[3]);
	return [m[1] || 'text/plain;charset=US-ASCII', m[2] ? fromBase64(text) :
		Uint8Array.from(text, (c) => c.charCodeAt(0))];
};
const credentialModes = { omit: 0, 'same-origin': 1, include: 2 };
/**
 * Send a request. The function gets status, url, headers, data and error.
 * Which sites can be asked is decided by the browser and not here.
 */
const send = (method, url, headers, body, credentials, done) => {
	const fail = (error) => done({ status: 0, url, headers: '',
		data: new ArrayBuffer(0), error });
	if (/^(data|blob):/.test(url)) {
		const found = readLocal(url);
		window.setTimeout(() => found ? done({ status: 200, url,
			headers: `Content-Type: ${found[0]}\r\n`,
			data: found[1].slice().buffer, error: null }) :
			fail('Not found'), 0);
		return -1;
	}
	let lines = '';
	for (const [k, v] of headers) lines += `${k}: ${v}\r\n`;
	const id = request(method, url, lines, body && body.slice().buffer,
		(status, to, headers, data, error) => done({ status,
			url: to || url, headers, data, error }), credentials);
	if (id === 0) window.setTimeout(() => fail('Not allowed'), 0);
	return id;
};
const bodyMembers = {
	get body() {
		const s = this[state];
		if (s.data === null) return null;
		return s.stream || (s.stream = streamOf(s.data));
	},
	get bodyUsed() { return this[state].used; },
	async bytes() {
		const s = this[state];
		if (s.used) throw new TypeError('The body was already read');
		s.used = s.data !== null;
		return s.data || new Uint8Array(0);
	},
	async arrayBuffer() { return (await this.bytes()).slice().buffer; },
	async text() { return new TextDecoder().decode(await this.bytes()); },
	async json() { return JSON.parse(await this.text()); },
	async blob() {
		return new Blob([await this.bytes()],
			{ type: this.headers.get('content-type') || '' });
	},
	async formData() {
		const f = new FormData();
		for (const [k, v] of readParams(await this.text())) {
			f.append(k, v);
		}
		return f;
	}
};
class Request {
	constructor(input, init = {}) {
		const from = input instanceof Request ? input : {};
		const u = tryURL(from.url || String(input), ns.url(true));
		if (!u) throw new TypeError('Invalid URL');
		this.url = u.href;
		this.method = String(init.method || from.method || 'GET');
		if (/^(get|head|post|put|delete|options)$/i.test(this.method)) {
			this.method = this.method.toUpperCase();
		}
		if (!/^[!#$%&'*+.^_`|~\w-]+$/.test(this.method) ||
				/^(connect|trace|track)$/i.test(this.method)) {
			throw new TypeError('Invalid method');
		}
		this.headers = new Headers(init.headers || from.headers);
		for (const [key, value] of Object.entries({
				credentials: 'same-origin', mode: 'cors',
				cache: 'default', redirect: 'follow',
				referrerPolicy: '', integrity: '',
				keepalive: false })) {
			this[key] = init[key] ?? from[key] ?? value;
		}
		this.referrer = 'about:client';
		this.signal = init.signal || from.signal ||
			new AbortController().signal;
		let data = from[state] ? from[state].data : null, type = null;
		if (init.body !== undefined && init.body !== null) {
			if (/^(GET|HEAD)$/.test(this.method)) throw new TypeError(
				'This method has no body');
			[data, type] = pack(init.body);
		}
		if (type && !this.headers.has('content-type')) {
			this.headers.set('content-type', type);
		}
		Object.assign(stateOf(this), { data, used: false });
	}
	clone() { return new Request(this); }
}
define(Request.prototype, bodyMembers);
tagged(Request);
const statusTexts = { 200: 'OK', 201: 'Created', 202: 'Accepted',
	204: 'No Content', 206: 'Partial Content', 301: 'Moved Permanently',
	302: 'Found', 304: 'Not Modified', 400: 'Bad Request',
	401: 'Unauthorized', 403: 'Forbidden', 404: 'Not Found',
	405: 'Method Not Allowed', 409: 'Conflict',
	422: 'Unprocessable Entity', 429: 'Too Many Requests',
	500: 'Internal Server Error', 502: 'Bad Gateway',
	503: 'Service Unavailable', 504: 'Gateway Timeout' };
class Response {
	constructor(body = null, init = {}) {
		const [data, type] = pack(body);
		this.status = init.status ?? 200;
		if (this.status !== 0 && !(this.status >= 200 &&
				this.status <= 599)) {
			throw new RangeError('Invalid status');
		}
		this.statusText = init.statusText || '';
		this.headers = new Headers(init.headers);
		if (type && !this.headers.has('content-type')) {
			this.headers.set('content-type', type);
		}
		this.type = 'default';
		this.url = '';
		this.redirected = false;
		Object.assign(stateOf(this), { data, used: false });
	}
	get ok() { return this.status >= 200 && this.status < 300; }
	clone() {
		if (this.bodyUsed) throw new TypeError(
			'The body was already read');
		const r = new Response(this[state].data, this);
		return Object.assign(r, { url: this.url, type: this.type,
			redirected: this.redirected });
	}
	static error() {
		return Object.assign(new Response(null, { status: 0 }),
			{ type: 'error' });
	}
	static json(v, init = {}) {
		const r = new Response(JSON.stringify(v), init);
		r.headers.set('content-type', 'application/json');
		return r;
	}
	static redirect(url, status = 302) {
		return new Response(null, { status, headers: { location: url } });
	}
}
define(Response.prototype, bodyMembers);
tagged(Response);
const fetch = (input, init) => new Promise((resolve, reject) => {
	const r = new Request(input, init), { signal } = r;
	const abort = () => {
		ns.abort(id);
		reject(signal.reason);
	};
	if (signal.aborted) {
		reject(signal.reason);
		return;
	}
	const id = send(r.method, r.url, r.headers, r[state].data,
			credentialModes[r.credentials], (a) => {
		signal.removeEventListener('abort', abort);
		if (a.error !== null || a.status < 200) {
			reject(new TypeError('Failed to fetch: ' + a.error));
			return;
		}
		const answer = new Response(null, { status: a.status,
			statusText: statusTexts[a.status],
			headers: readHeaders(a.headers) });
		answer.url = a.url;
		answer.type = new URL(a.url).origin === currentURL().origin ?
			'basic' : 'cors';
		answer.redirected = a.url !== withoutHash(r.url);
		answer[state].data = /^(204|205|304)$/.test(a.status) ||
			r.method === 'HEAD' ? null : new Uint8Array(a.data);
		resolve(answer);
	});
	signal.addEventListener('abort', abort);
});

/** Connection for messages in both directions */
class WebSocket extends EventTarget {
	#id = 0; #state = 0; #url; #protocol = ''; #asked = false; #type = 'blob';
	constructor(url, protocols = []) {
		super();
		const u = tryURL(String(url), ns.url(true));
		const list = typeof protocols === 'string' ? [protocols] :
			[...protocols].map(String);
		if (!u) throw new DOMException('Invalid URL', 'SyntaxError');
		const http = u.href.replace(/^ws/, 'http');
		if (!/^https?:/.test(http) || u.href.includes('#')) {
			throw new DOMException('The address is not for a WebSocket',
				'SyntaxError');
		}
		if (list.some((p, i) => !/^[!#-'*+.0-9A-Z^_`a-z|~-]+$/.test(p) ||
				list.indexOf(p) !== i)) {
			throw new DOMException('Invalid protocol', 'SyntaxError');
		}
		if (ns.url(false).startsWith('https:') &&
				!http.startsWith('https:')) {
			throw new DOMException('A page with https needs wss',
				'SecurityError');
		}
		this.#url = http.replace(/^http/, 'ws');
		this.#id = ns.socket(http, list.join(', '), (type, code, data) =>
			this.#event(type, code, data));
		if (!this.#id) {
			window.setTimeout(() => this.#event(3, 1006,
				'It is not possible'), 0);
		}
	}
	#event(type, code, data) {
		if (type === 0) {
			this.#state = 1;
			this.#protocol = data;
			fire(this, 'open', Event, { bubbles: false });
		} else if (type === 3) {
			const failed = this.#state === 0 || (code === 1006 &&
				!this.#asked);
			if (this.#state === 0 && data) {
				console.error('WebSocket ' + this.#url + ': ' + data);
				data = '';
			}
			this.#state = 3;
			this.#id = 0;
			if (failed) fire(this, 'error', Event, { bubbles: false });
			fire(this, 'close', CloseEvent, { bubbles: false, code,
				reason: data, wasClean: code !== 1006 });
		} else if (this.#state === 1) {
			fire(this, 'message', MessageEvent, { bubbles: false,
				origin: new URL(this.#url).origin,
				data: type === 1 || this.#type === 'arraybuffer' ? data :
					new Blob([data]) });
		}
	}
	get url() { return this.#url; }
	get readyState() { return this.#state; }
	get protocol() { return this.#protocol; }
	get extensions() { return ''; }
	get bufferedAmount() { return 0; }
	get binaryType() { return this.#type; }
	set binaryType(v) {
		if (v === 'blob' || v === 'arraybuffer') this.#type = v;
	}
	send(data) {
		if (this.#state === 0) {
			throw new DOMException('It is not connected yet',
				'InvalidStateError');
		}
		if (this.#state !== 1) return;
		if (data instanceof Blob) {
			data.arrayBuffer().then((b) => this.send(b));
		} else if (ArrayBuffer.isView(data)) {
			ns.socketSend(this.#id, data.buffer.slice(data.byteOffset,
				data.byteOffset + data.byteLength));
		} else {
			ns.socketSend(this.#id, data instanceof ArrayBuffer ? data :
				String(data));
		}
	}
	close(code, reason = '') {
		if (code !== undefined && code !== 1000 &&
				!(code >= 3000 && code < 5000)) {
			throw new DOMException('Invalid code', 'InvalidAccessError');
		}
		if (this.#state >= 2) return;
		this.#state = 2;
		this.#asked = true;
		ns.socketClose(this.#id, code === undefined ? 1005 : code,
			String(reason));
	}
}
for (const [i, name] of ['CONNECTING', 'OPEN', 'CLOSING',
		'CLOSED'].entries()) {
	for (const to of [WebSocket, WebSocket.prototype]) {
		Object.defineProperty(to, name, { value: i, enumerable: true });
	}
}
handlers(WebSocket.prototype, ['open', 'message', 'error', 'close']);

class XMLHttpRequestEventTarget extends EventTarget {}
handlers(XMLHttpRequestEventTarget.prototype, ['loadstart', 'progress',
	'abort', 'error', 'load', 'timeout', 'loadend']);
class XMLHttpRequestUpload extends XMLHttpRequestEventTarget {}
class XMLHttpRequest extends XMLHttpRequestEventTarget {
	#state = 0; #method; #url; #headers; #answer = null; #id = 0; #type = '';
	#mime = null; #timer = 0; #run = 0; #cache;
	constructor() {
		super();
		this.timeout = 0;
		this.withCredentials = false;
		this.upload = new XMLHttpRequestUpload();
	}
	#set(n) {
		this.#state = n;
		fire(this, 'readystatechange', Event, { bubbles: false });
	}
	#tell(type) {
		const n = this.#answer ? this.#answer.data.byteLength : 0;
		fire(this, type, ProgressEvent, { bubbles: false, loaded: n,
			total: n, lengthComputable: n > 0 });
	}
	#text() {
		return this.#answer ? new TextDecoder().decode(this.#answer.data) :
			'';
	}
	#stop(type) {
		const busy = this.#id !== 0;
		if (busy) ns.abort(this.#id);
		window.clearTimeout(this.#timer);
		this.#id = 0;
		this.#run++;
		this.#answer = null;
		if (busy) {
			this.#set(4);
			this.#tell(type);
			this.#tell('loadend');
		}
	}
	get readyState() { return this.#state; }
	get status() { return this.#answer ? this.#answer.status : 0; }
	get statusText() { return statusTexts[this.status] || ''; }
	get responseURL() { return this.#answer ? this.#answer.url : ''; }
	get responseType() { return this.#type; }
	set responseType(v) {
		if (/^(|text|json|blob|arraybuffer|document)$/.test(v)) {
			this.#type = v;
		}
	}
	get responseText() {
		if (!/^(|text)$/.test(this.#type)) throw new DOMException(
			'The answer is not a text', 'InvalidStateError');
		return this.#state < 3 ? '' : this.#text();
	}
	get responseXML() { return null; }
	get response() {
		if (/^(|text)$/.test(this.#type)) return this.responseText;
		if (this.#state !== 4 || !this.#answer) return null;
		if (this.#cache !== undefined) return this.#cache;
		this.#cache = null;
		if (this.#type === 'json') {
			try {
				this.#cache = JSON.parse(this.#text());
			} catch (e) {
				/* It is null then */
			}
		} else if (this.#type === 'arraybuffer') {
			this.#cache = this.#answer.data;
		} else if (this.#type === 'blob') {
			this.#cache = new Blob([this.#answer.data], { type:
				this.#mime || this.getResponseHeader(
				'content-type') || '' });
		} else {
			this.#cache = makeDocument(this.#text());
		}
		return this.#cache;
	}
	open(method, url, async = true) {
		if (async === false) throw new DOMException(
			'Only requests in the background are supported',
			'InvalidAccessError');
		const r = new Request(url, { method });
		if (this.#id) ns.abort(this.#id);
		this.#method = r.method;
		this.#url = r.url;
		this.#headers = new Headers();
		this.#answer = null;
		this.#cache = undefined;
		this.#id = 0;
		this.#run++;
		this.#set(1);
	}
	setRequestHeader(k, v) {
		if (this.#state !== 1) throw new DOMException(
			'The request is not open', 'InvalidStateError');
		this.#headers.append(k, v);
	}
	overrideMimeType(type) { this.#mime = String(type); }
	getResponseHeader(name) {
		return this.#answer ? readHeaders(this.#answer.headers).get(
			name) : null;
	}
	getAllResponseHeaders() {
		return this.#answer ? [...readHeaders(this.#answer.headers)]
			.map(([k, v]) => `${k}: ${v}\r\n`).join('') : '';
	}
	send(body = null) {
		if (this.#state !== 1 || this.#id) throw new DOMException(
			'The request is not open', 'InvalidStateError');
		const [data, type] = /^(GET|HEAD)$/.test(this.#method) ?
			[null, null] : pack(body);
		if (type && !this.#headers.has('content-type')) {
			this.#headers.set('content-type', type);
		}
		const run = this.#run;
		this.#id = send(this.#method, this.#url, this.#headers, data,
				this.withCredentials ? 2 : 1, (a) => {
			if (run !== this.#run) return;
			window.clearTimeout(this.#timer);
			this.#id = 0;
			if (a.error !== null || a.status < 200) {
				this.#set(4);
				this.#tell('error');
				this.#tell('loadend');
				return;
			}
			this.#answer = a;
			this.#set(2);
			this.#set(3);
			this.#tell('progress');
			this.#set(4);
			this.#tell('load');
			this.#tell('loadend');
		});
		if (this.timeout > 0) {
			this.#timer = window.setTimeout(() =>
				this.#stop('timeout'), this.timeout);
		}
		this.#tell('loadstart');
	}
	abort() {
		this.#stop('abort');
		if (this.#state === 4) this.#state = 0;
	}
}
handlers(XMLHttpRequest.prototype, ['readystatechange']);
for (const [i, name] of ['UNSENT', 'OPENED', 'HEADERS_RECEIVED', 'LOADING',
		'DONE'].entries()) {
	XMLHttpRequest[name] = XMLHttpRequest.prototype[name] = i;
}
tagged(XMLHttpRequest);

/* Messages */
const sendMessage = (target, data) => window.setTimeout(() => fire(target,
	'message', MessageEvent, { bubbles: false, data }), 0);
const link = Symbol('link');
class MessagePort extends EventTarget {
	postMessage(data) {
		const other = this[link].other;
		if (!other) return;
		data = window.structuredClone(data);
		if (other[link].open) sendMessage(other, data);
		else other[link].queue.push(data);
	}
	start() {
		this[link].open = true;
		for (const d of this[link].queue.splice(0)) sendMessage(this, d);
	}
	close() { this[link].other = null; }
	get onmessage() { return stateOf(this).onmessage || null; }
	set onmessage(f) {
		stateOf(this).onmessage = f;
		this.start();
	}
}
tagged(MessagePort);
class MessageChannel {
	constructor() {
		const a = this.port1 = new MessagePort();
		const b = this.port2 = new MessagePort();
		for (const [port, other] of [[a, b], [b, a]]) {
			Object.defineProperty(port, link, { value: { other,
				open: false, queue: [] } });
		}
	}
}
const channels = new Set();
class BroadcastChannel extends EventTarget {
	constructor(name) {
		super();
		this.name = String(name);
		channels.add(this);
	}
	/* Only the same page gets it */
	postMessage(data) {
		for (const c of channels) {
			if (c !== this && c.name === this.name) sendMessage(c,
				window.structuredClone(data));
		}
	}
	close() { channels.delete(this); }
}
handlers(BroadcastChannel.prototype, ['message']);

const copy = (v, seen) => {
	if (typeof v === 'function' || typeof v === 'symbol' ||
			v instanceof Node || v === window) {
		throw new DOMException('It can not be copied', 'DataCloneError');
	}
	if (v === null || typeof v !== 'object') return v;
	if (seen.has(v)) return seen.get(v);
	const keep = (c) => {
		seen.set(v, c);
		return c;
	};
	if (v instanceof Date) return keep(new Date(v));
	if (v instanceof RegExp) return keep(new RegExp(v));
	if (v instanceof Blob) return keep(v);
	if (v instanceof ArrayBuffer) return keep(v.slice());
	if (v instanceof DataView) return keep(new DataView(v.buffer.slice()));
	if (ArrayBuffer.isView(v)) return keep(v.slice());
	if (v instanceof Map) {
		const m = keep(new Map());
		for (const [k, x] of v) m.set(copy(k, seen), copy(x, seen));
		return m;
	}
	if (v instanceof Set) {
		const s = keep(new Set());
		for (const x of v) s.add(copy(x, seen));
		return s;
	}
	const o = keep(Array.isArray(v) ? new Array(v.length) :
		v instanceof Error ? new Error(v.message) : {});
	for (const k of Object.keys(v)) o[k] = copy(v[k], seen);
	return o;
};

/* It is kept until the service of the browser ends */
class Storage {
	constructor(key, kind) {
		if (key !== state) illegal();
		Object.defineProperty(this, state, { value: kind });
	}
	get length() { return ns.storage(this[state], 'keys').length; }
	key(i) { return ns.storage(this[state], 'keys')[i] ?? null; }
	getItem(k) { return ns.storage(this[state], 'get', String(k)); }
	setItem(k, v) {
		if (!ns.storage(this[state], 'set', String(k), String(v))) {
			throw new DOMException('There is no more space',
				'QuotaExceededError');
		}
	}
	removeItem(k) { ns.storage(this[state], 'remove', String(k)); }
	clear() { ns.storage(this[state], 'clear'); }
}
tagged(Storage);
const storage = (kind) => new Proxy(new Storage(state, kind), {
	get(t, k) {
		if (typeof k === 'symbol' || k in t) {
			const v = Reflect.get(t, k, t);
			return typeof v === 'function' && k !== 'constructor' ?
				v.bind(t) : v;
		}
		return t.getItem(k) ?? undefined;
	},
	set(t, k, v) { t.setItem(k, v); return true; },
	has(t, k) { return k in t || t.getItem(k) !== null; },
	deleteProperty(t, k) { t.removeItem(k); return true; },
	/* The private property of the target has to be in the list */
	ownKeys(t) { return [...ns.storage(kind, 'keys'), state]; },
	getOwnPropertyDescriptor(t, k) {
		if (typeof k === 'symbol') return Reflect
			.getOwnPropertyDescriptor(t, k);
		const v = t.getItem(k);
		return v === null ? undefined : { value: v, writable: true,
			enumerable: true, configurable: true };
	}
});

/* Document ----------------------------------------------------------------*/

let ready = 'loading';
const part = (doc, name) => {
	const root = doc.documentElement;
	return root ? childrenOf(root, [name])[0] || null : null;
};
const eventKinds = { event: Event, events: Event, htmlevents: Event,
	mouseevent: MouseEvent, mouseevents: MouseEvent, uievent: UIEvent,
	uievents: UIEvent, customevent: CustomEvent,
	keyboardevent: KeyboardEvent, messageevent: MessageEvent };
class Document extends Node {
	constructor() { return newDocument(); }
	get head() { return part(this, 'head'); }
	get body() { return part(this, 'body'); }
	set body(node) {
		if (this.body) this.body.replaceWith(node);
		else this.documentElement.appendChild(node);
	}
	get title() {
		const t = this.querySelector('title');
		return t ? t.textContent.trim().replace(/\s+/g, ' ') : '';
	}
	set title(v) {
		let t = this.querySelector('title');
		if (!t && this.head) {
			t = this.head.appendChild(this.createElement('title'));
		}
		if (t) t.textContent = v;
		ns.setTitle(String(v));
	}
	get doctype() {
		return listChildren.call(this, false).find((n) =>
			n.nodeType === 10) || null;
	}
	get URL() { return currentURL().href; }
	get documentURI() { return currentURL().href; }
	get location() { return window.location; }
	set location(v) { window.location.href = v; }
	get domain() { return currentURL().hostname; }
	set domain(v) {}
	get referrer() { return ''; }
	get cookie() { return ns.getCookie(); }
	set cookie(v) { ns.setCookie(String(v)); }
	get readyState() { return ready; }
	get compatMode() { return this.doctype ? 'CSS1Compat' : 'BackCompat'; }
	get characterSet() { return 'UTF-8'; }
	get charset() { return 'UTF-8'; }
	get inputEncoding() { return 'UTF-8'; }
	get contentType() { return 'text/html'; }
	get defaultView() { return window; }
	get hidden() { return false; }
	get visibilityState() { return 'visible'; }
	get activeElement() {
		return active && active.isConnected ? active : this.body;
	}
	get scrollingElement() { return this.documentElement; }
	get fullscreenElement() { return null; }
	get fullscreenEnabled() { return false; }
	get designMode() { return 'off'; }
	get lastModified() { return new Date().toLocaleString(); }
	get styleSheets() {
		return queryAll.call(this, 'style').map((s) => s.sheet);
	}
	get forms() { return collection(() => queryAll.call(this, 'form')); }
	get images() { return collection(() => queryAll.call(this, 'img')); }
	get links() { return collection(() => queryAll.call(this,
		'a[href],area[href]')); }
	get anchors() { return collection(() => queryAll.call(this, 'a[name]')); }
	get scripts() { return collection(() => queryAll.call(this, 'script')); }
	get embeds() { return collection(() => queryAll.call(this, 'embed')); }
	get currentScript() {
		const name = ns.script();
		if (name === null) return null;
		return queryAll.call(this, 'script').findLast((s) => s.src ?
			s.src === name : !/^\w+:/.test(name)) || null;
	}
	get fonts() {
		return Object.assign(new EventTarget(), { status: 'loaded',
			ready: Promise.resolve(), size: 0,
			load: () => Promise.resolve([]), check: () => true,
			add() {}, delete() {}, forEach() {} });
	}
	getElementsByName(name) {
		return asList(queryAll.call(this,
			`[name="${String(name).replace(/["\\]/g, '\\$&')}"]`));
	}
	createEvent(name) {
		const c = eventKinds[String(name).toLowerCase()];
		if (!c) throw new DOMException('Unknown kind of events',
			'NotSupportedError');
		return new c('');
	}
	createAttribute(name) {
		return new Attr(null, String(name).toLowerCase(), '');
	}
	createRange() {
		const r = new Range();
		Object.assign(r[state], { start: this, end: this });
		return r;
	}
	createTreeWalker(...args) { return new TreeWalker(...args); }
	createNodeIterator(...args) { return new NodeIterator(...args); }
	importNode(node, deep = false) {
		if (node.nodeType === 9) throw new DOMException(
			'A document cannot be taken', 'NotSupportedError');
		return kept(this, node.cloneNode(deep));
	}
	adoptNode(node) {
		if (node.nodeType === 9) throw new DOMException(
			'A document cannot be taken', 'NotSupportedError');
		if (node.parentNode) node.parentNode.removeChild(node);
		owners.set(node, this);
		return node;
	}
	hasFocus() { return true; }
	getSelection() { return selection; }
	elementFromPoint(x, y) {
		const v = view();
		return queryAll.call(this, 'body, body *').findLast((n) => {
			const r = nodeRect(n);
			return r && x + v[2] >= r[0] && y + v[3] >= r[1] &&
				x + v[2] < r[0] + r[2] && y + v[3] < r[1] + r[3];
		}) || null;
	}
	elementsFromPoint(x, y) {
		const list = [];
		for (let n = this.elementFromPoint(x, y); n;
			n = n.parentElement) list.push(n);
		return list;
	}
	execCommand() { return false; }
	queryCommandSupported() { return false; }
	exitFullscreen() { return Promise.resolve(); }
	open() { return this; }
	close() {}
	write(...text) {
		text = text.join('');
		/* After the page was loaded there is nothing to add to */
		if (!ns.write(text) && this.body) {
			this.body.insertAdjacentHTML('beforeend', text);
		}
	}
	writeln(...text) { this.write(...text, '\n'); }
	get implementation() { return implementation; }
	getAnimations() { return []; }
}
ns.defineDocument(Document.prototype);
define(Document.prototype, parentNode);
handlers(Document.prototype, [...globalEvents, 'readystatechange',
	'visibilitychange', 'DOMContentLoaded']);
tagged(Document);
class HTMLDocument extends Document {}
tagged(HTMLDocument);
const { createElement: makeElement, createElementNS: makeElementNS,
	createTextNode: makeText, createComment: makeComment,
	createDocumentFragment: makeFragment, makeCDATA, makePI, makeDoctype,
	publicOf, systemOf } = Document.prototype;
for (const name of ['makeCDATA', 'makePI', 'makeDoctype', 'publicOf',
	'systemOf']) delete Document.prototype[name];
/* Elements which pages have defined are made at once */
define(Document.prototype, {
	createElement(name) {
		name = checkName(name);
		if (this !== document && !/html/.test(this.contentType)) {
			return this.createElementNS(null, name);
		}
		const node = makeElement.call(document, name);
		if (this !== document) return kept(this, node);
		if (definitions.length && node.localName.includes('-')) {
			upgrade(node);
		}
		return node;
	},
	createElementNS(uri, name) {
		name = checkName(name);
		uri = uri === null || uri === undefined || uri === '' ?
			NO_NAMESPACE : String(uri);
		const parts = name.split(':');
		if (parts.length > 2 || parts.includes('') || (parts.length === 2 &&
			uri === NO_NAMESPACE)) throw new DOMException(
			`"${name}" cannot be in this namespace`,
			parts.length > 2 || parts.includes('') ?
			'InvalidCharacterError' : 'NamespaceError');
		return kept(this, makeElementNS.call(document, uri, name));
	},
	createTextNode(s) { return kept(this, makeText.call(document, s)); },
	createComment(s) { return kept(this, makeComment.call(document, s)); },
	createDocumentFragment() {
		return kept(this, makeFragment.call(document));
	},
	createCDATASection(s) {
		if (this.contentType === 'text/html') throw new DOMException(
			'HTML has no such sections', 'NotSupportedError');
		if (String(s).includes(']]>')) throw new DOMException(
			'The text has the end of a section', 'InvalidCharacterError');
		return kept(this, makeCDATA.call(document, s));
	},
	createProcessingInstruction(target, data) {
		target = checkName(target);
		if (String(data).includes('?>')) throw new DOMException(
			'The text has the end of it', 'InvalidCharacterError');
		return kept(this, makePI.call(document, target, data));
	}
});

/** Documents which are not shown: fragments which look like documents */
const docs = new Set();
/** Documents of nodes which are in no tree of them */
const owners = new WeakMap();
const rootOf = (n) => {
	for (let p; (p = n.parentNode); n = p);
	return n;
};
const ownerOf = (node) => {
	if (docs.size === 0) return document;
	const root = rootOf(node);
	if (root === document || docs.has(root)) return root;
	for (let n = node; n; n = n.parentNode) {
		const o = owners.get(n);
		if (o) return o;
	}
	return document;
};
const kept = (doc, node) => {
	if (doc !== document) owners.set(node, doc);
	return node;
};
const validName = /^[:A-Z_a-z\u0080-\uffff][-:.\w\u0080-\uffff]*$/;
const checkName = (name) => {
	name = String(name);
	if (!validName.test(name)) throw new DOMException(
		`"${name}" is not a valid name`, 'InvalidCharacterError');
	return name;
};
/** Can a node be put into a document at a place? */
const checkInsert = (doc, node, before, replaced) => {
	const fail = (text) => { throw new DOMException(text,
		'HierarchyRequestError'); };
	if (!(node instanceof Node)) throw new TypeError('This is not a node');
	if (docs.has(node)) fail('A document cannot be in another one');
	const list = node.nodeType === 11 ? [...node.childNodes] : [node];
	const now = [...doc.childNodes].filter((n) => n !== replaced);
	const elements = now.filter((n) => n.nodeType === 1 && n !== node);
	for (const n of list) {
		if (n.nodeType === 3) fail('A document cannot have a text');
		if (n.nodeType === 1) {
			if (elements.length) fail('There is an element already');
			elements.push(n);
		}
		if (n.nodeType === 10 && now.some((x) => x.nodeType === 10 &&
			x !== n)) fail('There is a type of the document already');
	}
};
const plainAppend = Node.prototype.appendChild;
const plainInsert = Node.prototype.insertBefore;
const plainReplace = Node.prototype.replaceChild;
const otherDocument = {
	nodeType: 9, nodeName: '#document', nodeValue: null, textContent: null,
	ownerDocument: null, defaultView: null, location: null, cookie: '',
	readyState: 'complete', activeElement: null, currentScript: null,
	get documentElement() { return listChildren.call(this, true)[0] || null; },
	get doctype() {
		return listChildren.call(this, false).find((n) =>
			n.nodeType === 10) || null;
	},
	getElementById(id) { return this.querySelector(
		`[id="${String(id).replace(/["\\]/g, '\\$&')}"]`); },
	appendChild(node) {
		checkInsert(this, node);
		return plainAppend.call(this, node);
	},
	insertBefore(node, before) {
		checkInsert(this, node, before);
		return plainInsert.call(this, node, before);
	},
	replaceChild(node, old) {
		checkInsert(this, node, old, old);
		return plainReplace.call(this, node, old);
	},
	cloneNode(deep = false) {
		const d = newDocument(this.contentType);
		if (deep) for (const n of this.childNodes) plainAppend.call(d,
			n.cloneNode(true));
		return d;
	}
};
/** Make an empty document. */
const newDocument = (type = 'application/xml') => {
	const d = makeFragment.call(document);
	Object.setPrototypeOf(d, type === 'text/html' ? HTMLDocument.prototype :
		XMLDocument.prototype);
	define(d, otherDocument);
	define(d, { contentType: type, URL: 'about:blank',
		documentURI: 'about:blank' });
	docs.add(d);
	/* Sanitizers make a new one for every text */
	if (docs.size > 200) docs.delete(docs.values().next().value);
	return d;
};
/** Make another document from a text, which is only a tree. */
const makeDocument = (html) => {
	const d = newDocument('text/html');
	const type = /^\s*(?:<!--[^]*?-->\s*)*<!doctype\s+([^\s>]+)([^>]*)>/i
		.exec(html);
	if (type) {
		const ids = [...type[2].matchAll(/"([^"]*)"|'([^']*)'/g)].map(
			(m) => m[1] ?? m[2]);
		const isPublic = /^\s*public/i.test(type[2]);
		plainAppend.call(d, makeDoctype.call(document,
			type[1].toLowerCase(), isPublic ? ids[0] ?? '' : '',
			(isPublic ? ids[1] : ids[0]) ?? ''));
		html = html.slice(type[0].length);
	}
	const root = plainAppend.call(d, makeElement.call(document, 'html'));
	const copyAttributes = (tag, node) => {
		const m = new RegExp(`<${tag}((?:\\s+[^<>"']*(?:"[^"]*"|'[^']*')?)*)` +
			'\\s*>', 'i').exec(html);
		if (!m || !m[1].trim()) return;
		const t = makeElement.call(document, 'div');
		innerHTML.set.call(t, `<i ${m[1]}></i>`);
		for (const a of t.firstChild.attributes) node.setAttribute(a.name,
			a.value);
	};
	const head = root.appendChild(makeElement.call(document, 'head'));
	const body = root.appendChild(makeElement.call(document, 'body'));
	copyAttributes('html', root);
	copyAttributes('body', body);
	const h = /<head(?:\s[^>]*)?>([^]*?)<\/head>/i.exec(html);
	if (h) {
		innerHTML.set.call(head, h[1]);
		html = html.replace(h[0], '');
	} else if (!/<body/i.test(html)) {
		/* These are in the head until something else comes */
		const start = new RegExp('^\\s*(?:<html[^>]*>\\s*)?((?:<(title|' +
			'style|script)\\b[^]*?<\\/\\2>\\s*|<(?:meta|link|base)\\b' +
			'[^>]*>\\s*|<!--[^]*?-->\\s*)+)', 'i').exec(html);
		if (start) {
			innerHTML.set.call(head, start[1]);
			html = html.slice(start[0].length);
		}
	}
	innerHTML.set.call(body, html.replace(
		/<!doctype[^>]*>|<\/?(html|body|head)(\s[^>]*)?>/gi, '')
		.replace(/^\s+/, ''));
	return d;
};
const entities = { lt: '<', gt: '>', amp: '&', quot: '"', apos: '\'' };
const NO_NAMESPACE = 'none';
/** Read a text of XML, an error makes a document which tells about it. */
const makeXML = (text, type) => {
	const d = newDocument(type);
	const fail = (message) => { throw new SyntaxError(message); };
	const decode = (s) => s.replace(/&([^;\s]*);?/g, (m, name) => {
		if (!m.endsWith(';')) fail('Entity without an end');
		if (/^#x[\da-f]+$/i.test(name)) return String.fromCodePoint(
			parseInt(name.slice(2), 16));
		if (/^#\d+$/.test(name)) return String.fromCodePoint(
			+name.slice(1));
		return entities[name] ?? fail(`Unknown entity ${name}`);
	}).replace(/\r\n?/g, '\n');
	const re = new RegExp(['<\\?xml\\s[^]*?\\?>', '<!--([^]*?)-->',
		'<!\\[CDATA\\[([^]*?)\\]\\]>', '<\\?([^\\s?]+)\\s*([^]*?)\\?>',
		'<!DOCTYPE\\s+([^\\s>[]+)([^>[]*)(?:\\[[^]*?\\])?\\s*>',
		'<\\/([^\\s>]+)\\s*>',
		'<([^\\s<>/!?]+)((?:\\s+[^\\s=<>/]+\\s*=\\s*(?:"[^"<]*"|' +
		'\'[^\'<]*\'))*)\\s*(\\/?)>', '([^<]+)', '([^])'].join('|'), 'y');
	let at = d;
	const spaces = [{ xml: 'http://www.w3.org/XML/1998/namespace', '': null }];
	try {
		for (let m; re.lastIndex < text.length && (m = re.exec(text));) {
			const [, comment, cdata, target, data, doctype, ids, end, tag,
				attributes, closed, chars, other] = m;
			if (other !== undefined) fail('Wrong tag');
			if (comment !== undefined) {
				plainAppend.call(at, makeComment.call(document, comment));
			} else if (cdata !== undefined) {
				if (at === d) fail('Text out of the root');
				at.appendChild(makeCDATA.call(document, cdata));
			} else if (target !== undefined) {
				plainAppend.call(at, makePI.call(document, target, data));
			} else if (doctype !== undefined) {
				const l = [...ids.matchAll(/"([^"]*)"|'([^']*)'/g)].map(
					(x) => x[1] ?? x[2]);
				const p = /^\s*PUBLIC/.test(ids);
				plainAppend.call(d, makeDoctype.call(document, doctype,
					p ? l[0] ?? '' : '', (p ? l[1] : l[0]) ?? ''));
			} else if (end !== undefined) {
				if (at === d || at[state].tag !== end) {
					fail(`Wrong end of ${end}`);
				}
				at = at.parentNode;
				spaces.pop();
			} else if (tag !== undefined) {
				if (at === d && d.documentElement) fail('Two roots');
				const known = { ...spaces.at(-1) }, list = [];
				for (const a of attributes.matchAll(
					/([^\s=]+)\s*=\s*(?:"([^"]*)"|'([^']*)')/g)) {
					const v = decode(a[2] ?? a[3]);
					if (list.some((x) => x[0] === a[1])) {
						fail(`Two attributes ${a[1]}`);
					}
					list.push([a[1], v]);
					if (a[1] === 'xmlns') known[''] = v || null;
					const p = /^xmlns:(.+)$/.exec(a[1]);
					if (p) known[p[1]] = v;
				}
				const prefix = tag.includes(':') ? tag.split(':')[0] : '';
				if (known[prefix] === undefined) fail(
					`Unknown prefix ${prefix}`);
				const e = makeElementNS.call(document, known[prefix] ??
					NO_NAMESPACE, tag);
				stateOf(e).tag = tag;
				for (const [n, v] of list) e.setAttribute(n, v);
				plainAppend.call(at, e);
				if (!closed) {
					at = e;
					spaces.push(known);
				}
			} else if (chars !== undefined) {
				if (at !== d) at.appendChild(document.createTextNode(
					decode(chars)));
				else if (chars.trim()) fail('Text out of the root');
			}
		}
		if (at !== d) fail(`There is no end of ${at[state].tag}`);
		if (!d.documentElement) fail('There is no element');
	} catch (e) {
		if (!(e instanceof SyntaxError)) throw e;
		while (d.firstChild) d.removeChild(d.firstChild);
		const root = plainAppend.call(d, makeElementNS.call(document,
			'http://www.mozilla.org/newlayout/xml/parsererror.xml',
			'parsererror'));
		root.textContent = 'XML Parsing Error: ' + e.message;
	}
	return d;
};
class DOMImplementation {
	constructor(key) { if (key !== state) illegal(); }
	createHTMLDocument(title) {
		const d = makeDocument('<!doctype html>');
		if (title !== undefined) d.head.appendChild(
			document.createElement('title')).textContent = title;
		return d;
	}
	createDocument(uri, name, type = null) {
		const d = newDocument(uri === HTML ? 'application/xhtml+xml' :
			uri === 'http://www.w3.org/2000/svg' ? 'image/svg+xml' :
			'application/xml');
		if (type) plainAppend.call(d, type);
		if (name !== null && name !== undefined && name !== '') {
			plainAppend.call(d, d.createElementNS(uri, name));
		}
		return d;
	}
	createDocumentType(name, publicId, systemId) {
		return makeDoctype.call(document, String(name), String(publicId),
			String(systemId));
	}
	hasFeature() { return true; }
}
const implementation = new DOMImplementation(state);
class XMLDocument extends Document {}
class ProcessingInstruction extends CharacterData {
	get target() { return this.nodeName; }
}
class DOMParser {
	parseFromString(text, type) {
		text = String(text);
		if (type === 'text/html') return makeDocument(text);
		if (!/^(text\/xml|application\/(xml|xhtml\+xml)|image\/svg\+xml)$/
			.test(type)) throw new TypeError('Unknown type of a document');
		return makeXML(text, type);
	}
}
const escapeXML = (s) => s.replace(/&/g, '&amp;').replace(/</g, '&lt;')
	.replace(/>/g, '&gt;');
const writeXML = (n, space) => {
	const inside = (s) => [...n.childNodes].map((c) => writeXML(c, s)).join('');
	switch (n.nodeType) {
	case 1: {
		const ns = n.namespaceURI, name = ns === HTML ? n.localName :
			n.nodeName;
		let s = '<' + name;
		const list = [...n.attributes].filter((a) => a.name !== 'xmlns');
		if (ns !== space && !name.includes(':')) {
			s += ` xmlns="${escapeXML(ns || '')}"`;
		}
		for (const a of list) s += ` ${a.name}="${escapeXML(a.value)
			.replace(/"/g, '&quot;')}"`;
		const text = inside(name.includes(':') ? space : ns);
		return text === '' && (ns !== HTML || voidNames.test(name)) ? s +
			(ns === HTML ? ' />' : '/>') : `${s}>${text}</${name}>`;
	}
	case 3: return escapeXML(n.data);
	case 4: return `<![CDATA[${n.data}]]>`;
	case 7: return `<?${n.target} ${n.data}?>`;
	case 8: return `<!--${n.data}-->`;
	case 10: return `<!DOCTYPE ${n.name}${n.publicId ?
		` PUBLIC "${n.publicId}"` : n.systemId ? ' SYSTEM' : ''}${
		n.systemId ? ` "${n.systemId}"` : ''}>`;
	default: return inside(space);
	}
};
const voidNames = new RegExp('^(area|base|br|col|embed|hr|img|input|link|meta|' +
	'param|source|track|wbr)$');
class XMLSerializer {
	serializeToString(node) { return writeXML(node, null); }
}
const NodeFilter = { FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3,
	SHOW_ALL: 0xffffffff, SHOW_ELEMENT: 1, SHOW_TEXT: 4, SHOW_COMMENT: 128,
	SHOW_DOCUMENT: 256, SHOW_DOCUMENT_FRAGMENT: 1024 };
class TreeWalker {
	constructor(root, what = 0xffffffff, filter = null) {
		this.root = root;
		this.whatToShow = what === null ? 0xffffffff : what;
		this.filter = filter;
		this.currentNode = root;
	}
	#test(n) {
		const { filter } = this;
		if (!(this.whatToShow >>> n.nodeType - 1 & 1)) return 3;
		return !filter ? 1 : typeof filter === 'function' ? filter(n) :
			filter.acceptNode(n);
	}
	nextNode() {
		let n = this.currentNode, result = 1;
		for (;;) {
			if (result !== 2 && n.firstChild) {
				n = n.firstChild;
			} else {
				while (n && n !== this.root && !n.nextSibling) {
					n = n.parentNode;
				}
				if (!n || n === this.root) return null;
				n = n.nextSibling;
			}
			result = this.#test(n);
			if (result === 1) return this.currentNode = n;
		}
	}
	previousNode() {
		let n = this.currentNode;
		while (n && n !== this.root) {
			if (n.previousSibling) {
				n = n.previousSibling;
				while (n.lastChild && this.#test(n) !== 2) {
					n = n.lastChild;
				}
			} else {
				n = n.parentNode;
			}
			if (n && this.#test(n) === 1) {
				return this.currentNode = n;
			}
		}
		return null;
	}
	parentNode() {
		let n = this.currentNode;
		while (n && n !== this.root) {
			n = n.parentNode;
			if (n && this.#test(n) === 1) {
				return this.currentNode = n;
			}
		}
		return null;
	}
	#find(n, next) {
		while (n && this.#test(n) !== 1) n = n[next];
		return n ? this.currentNode = n : null;
	}
	firstChild() { return this.#find(this.currentNode.firstChild,
		'nextSibling'); }
	lastChild() { return this.#find(this.currentNode.lastChild,
		'previousSibling'); }
	nextSibling() { return this.#find(this.currentNode.nextSibling,
		'nextSibling'); }
	previousSibling() { return this.#find(this.currentNode.previousSibling,
		'previousSibling'); }
}
class NodeIterator {
	#walker; #first = true;
	constructor(root, what, filter) {
		this.root = root;
		this.#walker = new TreeWalker(root, what, filter);
	}
	nextNode() {
		if (this.#first) {
			this.#first = false;
			if (this.#walker.whatToShow >>> this.root.nodeType - 1 &
				1 && !this.#walker.filter) return this.root;
		}
		return this.#walker.nextNode();
	}
	previousNode() { return this.#walker.previousNode(); }
	detach() {}
}
const indexOf = (n) => {
	let i = 0;
	for (let p = n.previousSibling; p; p = p.previousSibling) i++;
	return i;
};
const isText = (n) => n.nodeType === 3 || n.nodeType === 4 ||
	n.nodeType === 7 || n.nodeType === 8;
const lengthOf = (n) => n.nodeType === 10 ? 0 : isText(n) ? n.data.length :
	listChildren.call(n, false).length;
/** Is a place before (-1), at (0) or after (1) another one? */
const comparePlaces = (a, i, b, k) => {
	if (a === b) return Math.sign(i - k);
	const order = a.compareDocumentPosition(b);
	if (order & 2) {
		return -comparePlaces(b, k, a, i);
	}
	if (order & 16) {
		let child = b;
		while (child.parentNode !== a) child = child.parentNode;
		if (indexOf(child) < i) return 1;
	}
	return -1;
};
/** Ranges which change with the document */
const ranges = new Set();
const eachRange = (f) => {
	for (const ref of ranges) {
		const r = ref.deref();
		if (r) f(r[state]);
		else ranges.delete(ref);
	}
};
const removedNode = (node) => {
	const parent = node.parentNode, i = indexOf(node);
	eachRange((s) => {
		for (const [n, o] of [['start', 'from'], ['end', 'to']]) {
			if (node.contains(s[n])) {
				s[n] = parent;
				s[o] = i;
			} else if (s[n] === parent && s[o] > i) {
				s[o]--;
			}
		}
	});
};
const addedNodes = (parent, i, count) => eachRange((s) => {
	if (s.start === parent && s.from > i) s.from += count;
	if (s.end === parent && s.to > i) s.to += count;
});
/** All functions which change the tree have to move ranges from now on. */
const watchTree = () => {
	const proto = Node.prototype;
	const { removeChild, insertBefore, replaceChild } = proto;
	const text = Object.getOwnPropertyDescriptor(proto, 'textContent');
	const html = Object.getOwnPropertyDescriptor(Element.prototype,
		'innerHTML');
	const insert = (parent, node, before, run) => {
		if (!ranges.size || !(node instanceof Node)) return run();
		const count = node.nodeType === 11 ? lengthOf(node) : 1;
		const from = node.parentNode;
		if (from && node.nodeType !== 11 && !node.contains(parent)) {
			removedNode(node);
			removeChild.call(from, node);
		}
		if (node.nodeType === 11) {
			for (const n of node.childNodes) removedNode(n);
		}
		const i = before ? indexOf(before) : Infinity;
		const result = run();
		if (before) addedNodes(parent, i, count);
		return result;
	};
	define(proto, {
		removeChild(node) {
			if (ranges.size && node && node.parentNode === this) {
				removedNode(node);
			}
			return removeChild.call(this, node);
		},
		appendChild(node) {
			return insert(this, node, null, () => plainAppend.call(this,
				node));
		},
		insertBefore(node, before) {
			if (node === before) return node;
			return insert(this, node, before, () => insertBefore.call(this,
				node, before));
		},
		replaceChild(node, old) {
			if (ranges.size && old && old.parentNode === this &&
					node !== old && !node.contains(this)) {
				const next = old.nextSibling === node ? node.nextSibling :
					old.nextSibling;
				if (this.nodeType !== 9) {
					this.removeChild(old);
					this.insertBefore(node, next);
					return old;
				}
			}
			return replaceChild.call(this, node, old);
		}
	});
	for (const [p, key, d] of [[proto, 'textContent', text],
		[Element.prototype, 'innerHTML', html]]) {
		Object.defineProperty(p, key, { ...d, set(v) {
			if (ranges.size && !isText(this)) {
				for (let n; (n = this.lastChild);) this.removeChild(n);
			}
			d.set.call(this, v);
		} });
	}
};
class AbstractRange {
	constructor(key) { if (key !== state) illegal(); }
	get startContainer() { return this[state].start; }
	get startOffset() { return this[state].from; }
	get endContainer() { return this[state].end; }
	get endOffset() { return this[state].to; }
	get collapsed() {
		const s = this[state];
		return s.start === s.end && s.from === s.to;
	}
}
class StaticRange extends AbstractRange {
	constructor(o) {
		super(state);
		for (const n of [o.startContainer, o.endContainer]) {
			if (n.nodeType === 10 || n.nodeType === 2) throw new DOMException(
				'A range cannot be there', 'InvalidNodeTypeError');
		}
		Object.defineProperty(this, state, { value: {
			start: o.startContainer, from: o.startOffset,
			end: o.endContainer, to: o.endOffset } });
	}
}
class Range extends AbstractRange {
	constructor() {
		super(state);
		if (!watching) {
			watching = true;
			watchTree();
		}
		Object.defineProperty(this, state, { value: { start: document,
			from: 0, end: document, to: 0 } });
		ranges.add(new WeakRef(this));
	}
	static #place(n, i) {
		if (!(n instanceof Node)) throw new TypeError('This is not a node');
		if (n.nodeType === 10) throw new DOMException(
			'A range cannot be there', 'InvalidNodeTypeError');
		i = Number(i) >>> 0;
		if (i > lengthOf(n)) throw new DOMException(
			'The place is after the end', 'IndexSizeError');
		return i;
	}
	static #parent(n) {
		if (!(n instanceof Node)) throw new TypeError('This is not a node');
		if (!n.parentNode) throw new DOMException('The node has no parent',
			'InvalidNodeTypeError');
		return n.parentNode;
	}
	setStart(n, i) {
		i = Range.#place(n, i);
		const s = this[state];
		if (rootOf(n) !== rootOf(s.end) || comparePlaces(n, i, s.end, s.to) >
				0) {
			s.end = n;
			s.to = i;
		}
		s.start = n;
		s.from = i;
	}
	setEnd(n, i) {
		i = Range.#place(n, i);
		const s = this[state];
		if (rootOf(n) !== rootOf(s.start) || comparePlaces(n, i, s.start,
				s.from) < 0) {
			s.start = n;
			s.from = i;
		}
		s.end = n;
		s.to = i;
	}
	setStartBefore(n) { this.setStart(Range.#parent(n), indexOf(n)); }
	setStartAfter(n) { this.setStart(Range.#parent(n), indexOf(n) + 1); }
	setEndBefore(n) { this.setEnd(Range.#parent(n), indexOf(n)); }
	setEndAfter(n) { this.setEnd(Range.#parent(n), indexOf(n) + 1); }
	selectNode(n) {
		const parent = Range.#parent(n), i = indexOf(n);
		Object.assign(this[state], { start: parent, from: i, end: parent,
			to: i + 1 });
	}
	selectNodeContents(n) {
		Range.#place(n, 0);
		Object.assign(this[state], { start: n, from: 0, end: n,
			to: lengthOf(n) });
	}
	collapse(start = false) {
		const s = this[state];
		if (start) {
			s.end = s.start;
			s.to = s.from;
		} else {
			s.start = s.end;
			s.from = s.to;
		}
	}
	get commonAncestorContainer() {
		let n = this.startContainer;
		while (!n.contains(this.endContainer)) n = n.parentNode;
		return n;
	}
	compareBoundaryPoints(how, other) {
		how = Number(how) & 0xffff;
		if (how > 3) throw new DOMException('Unknown comparison',
			'NotSupportedError');
		if (!(other instanceof Range)) throw new TypeError(
			'This is not a range');
		if (rootOf(this.startContainer) !== rootOf(other.startContainer)) {
			throw new DOMException('The ranges are in different documents',
				'WrongDocumentError');
		}
		const a = how === 0 || how === 3 ? [this.startContainer,
			this.startOffset] : [this.endContainer, this.endOffset];
		const b = how < 2 ? [other.startContainer, other.startOffset] :
			[other.endContainer, other.endOffset];
		return comparePlaces(...a, ...b);
	}
	comparePoint(n, i) {
		if (!(n instanceof Node)) throw new TypeError('This is not a node');
		if (rootOf(n) !== rootOf(this.startContainer)) throw new DOMException(
			'The node is in another document', 'WrongDocumentError');
		i = Range.#place(n, i);
		if (comparePlaces(n, i, this.startContainer, this.startOffset) < 0) {
			return -1;
		}
		return comparePlaces(n, i, this.endContainer, this.endOffset) > 0 ?
			1 : 0;
	}
	isPointInRange(n, i) {
		if (!(n instanceof Node)) throw new TypeError('This is not a node');
		return rootOf(n) === rootOf(this.startContainer) &&
			this.comparePoint(n, i) === 0;
	}
	intersectsNode(n) {
		if (!(n instanceof Node)) throw new TypeError('This is not a node');
		if (rootOf(n) !== rootOf(this.startContainer)) return false;
		const parent = n.parentNode;
		if (!parent) return true;
		const i = indexOf(n);
		return comparePlaces(parent, i, this.endContainer, this.endOffset) <
			0 && comparePlaces(parent, i + 1, this.startContainer,
			this.startOffset) > 0;
	}
	#holds(n) {
		return comparePlaces(n, 0, this.startContainer, this.startOffset) >
			0 && comparePlaces(n, lengthOf(n), this.endContainer,
			this.endOffset) < 0;
	}
	/** Take (1), copy (0) or only remove (2) what is in the range. */
	#contents(how) {
		const { start, from, end, to } = this[state];
		const doc = ownerOf(start);
		const f = how === 2 ? null : kept(doc, document
			.createDocumentFragment());
		if (this.collapsed) return f;
		const part = (n, a, b) => {
			if (f) {
				const c = n.cloneNode(false);
				c.data = n.data.slice(a, b);
				f.appendChild(c);
			}
			if (how) n.replaceData(a, b - a, '');
		};
		if (start === end && isText(start)) {
			part(start, from, to);
			return f;
		}
		const common = this.commonAncestorContainer;
		const child = (n) => {
			while (n.parentNode !== common) n = n.parentNode;
			return n;
		};
		const first = start.contains(end) ? null : child(start);
		const last = end.contains(start) ? null : child(end);
		const inside = [...common.childNodes].filter((n) => this.#holds(n));
		if (how !== 2 && inside.some((n) => n.nodeType === 10)) {
			throw new DOMException('The type of a document cannot be moved',
				'HierarchyRequestError');
		}
		let place = [start, from];
		if (how && !start.contains(end)) {
			let n = start;
			while (n.parentNode && !n.parentNode.contains(end)) {
				n = n.parentNode;
			}
			place = [n.parentNode, indexOf(n) + 1];
		}
		const edge = (n, a, i, b, k) => {
			if (isText(n)) {
				part(n, a === n ? i : 0, b === n ? k : lengthOf(n));
				return;
			}
			const r = new Range();
			Object.assign(r[state], { start: a, from: i, end: b, to: k });
			const c = f && f.appendChild(n.cloneNode(false));
			const more = r.#contents(how);
			if (c) c.appendChild(more);
		};
		if (first) edge(first, start, from, first, lengthOf(first));
		for (const n of inside) {
			if (how === 0) f.appendChild(n.cloneNode(true));
			else if (how === 1) f.appendChild(n);
			else n.parentNode.removeChild(n);
		}
		if (last) edge(last, last, 0, end, to);
		if (how) Object.assign(this[state], { start: place[0],
			from: place[1], end: place[0], to: place[1] });
		return f;
	}
	deleteContents() {
		if (this.collapsed) return;
		/* Nothing is copied, so what is in the range can go at once */
		const { start, from, end, to } = this[state];
		if (start === end && isText(start)) {
			start.replaceData(from, to - from, '');
			return;
		}
		const list = [];
		const walk = (n) => {
			if (this.#holds(n)) {
				list.push(n);
				return;
			}
			for (const c of n.childNodes) walk(c);
		};
		walk(this.commonAncestorContainer);
		let place = [start, from];
		if (!start.contains(end)) {
			let n = start;
			while (n.parentNode && !n.parentNode.contains(end)) {
				n = n.parentNode;
			}
			place = [n.parentNode, indexOf(n) + 1];
		}
		if (isText(start)) start.replaceData(from, lengthOf(start) - from, '');
		for (const n of list) if (n.parentNode) n.parentNode.removeChild(n);
		if (isText(end)) end.replaceData(0, to, '');
		Object.assign(this[state], { start: place[0], from: place[1],
			end: place[0], to: place[1] });
	}
	extractContents() { return this.#contents(1); }
	cloneContents() { return this.#contents(0); }
	insertNode(node) {
		const fail = () => { throw new DOMException(
			'The node cannot be put there', 'HierarchyRequestError'); };
		let { start, from } = this[state];
		if (!(node instanceof Node)) throw new TypeError(
			'This is not a node');
		if (start.nodeType === 7 || start.nodeType === 8 || (isText(start) &&
			!start.parentNode) || start === node) fail();
		const text = isText(start);
		let before = text ? start : start.childNodes[from] || null;
		const parent = before === null ? start : before.parentNode;
		if (node.contains(parent)) fail();
		if (parent.nodeType === 9) checkInsert(parent, node, before);
		if (text) before = start.splitText(from);
		if (node === before) before = before.nextSibling;
		if (node.parentNode) node.parentNode.removeChild(node);
		const i = before === null ? lengthOf(parent) : indexOf(before);
		const count = node.nodeType === 11 ? lengthOf(node) : 1;
		parent.insertBefore(node, before);
		if (this.collapsed) {
			this[state].end = parent;
			this[state].to = i + count;
		}
	}
	surroundContents(node) {
		for (const [a, b] of [[this.startContainer, this.endContainer],
			[this.endContainer, this.startContainer]]) {
			for (let n = a; n && !n.contains(b); n = n.parentNode) {
				if (!isText(n) || n.nodeType === 8) throw new DOMException(
					'The range has a part of a node',
					'InvalidStateError');
			}
		}
		if (/^(9|10|11)$/.test(node.nodeType)) throw new DOMException(
			'This node cannot have others', 'InvalidNodeTypeError');
		const f = this.extractContents();
		while (node.firstChild) node.removeChild(node.firstChild);
		this.insertNode(node);
		node.appendChild(f);
		this.selectNode(node);
	}
	createContextualFragment(html) {
		const n = this.startContainer;
		const e = n.nodeType === 1 ? n : n.parentElement;
		return parse(String(html), !e || e.localName === 'html' ?
			document.createElement('body') : e);
	}
	cloneRange() {
		const r = new Range();
		Object.assign(r[state], this[state]);
		return r;
	}
	getBoundingClientRect() {
		const n = this.startContainer;
		const e = n.nodeType === 1 ? n : n.parentElement;
		return e ? boxOf(e) : new DOMRect();
	}
	getClientRects() { return [this.getBoundingClientRect()]; }
	toString() {
		const { start, from, end, to } = this[state];
		if (start === end && (start.nodeType === 3 || start.nodeType === 4)) {
			return start.data.slice(from, to);
		}
		let text = '';
		const walk = (n) => {
			if (n.nodeType === 3 || n.nodeType === 4) {
				if (n === start) text += n.data.slice(from);
				else if (n === end) text += n.data.slice(0, to);
				else if (this.#holds(n)) text += n.data;
				return;
			}
			for (const c of n.childNodes) walk(c);
		};
		walk(this.commonAncestorContainer);
		return text;
	}
	detach() {}
}
let watching = false;
for (const [key, value] of Object.entries({ START_TO_START: 0, START_TO_END: 1,
		END_TO_END: 2, END_TO_START: 3 })) {
	Range[key] = value;
	Object.defineProperty(Range.prototype, key, { value });
}
/* What the user has selected is not known to scripts */
class Selection {
	#range = null; #back = false;
	constructor(key) { if (key !== state) illegal(); }
	get rangeCount() { return this.#range ? 1 : 0; }
	get isCollapsed() { return !this.#range || this.#range.collapsed; }
	get type() {
		return !this.#range ? 'None' : this.#range.collapsed ? 'Caret' :
			'Range';
	}
	#end(start) {
		const r = this.#range;
		return !r ? [null, 0] : start ? [r.startContainer, r.startOffset] :
			[r.endContainer, r.endOffset];
	}
	get anchorNode() { return this.#end(!this.#back)[0]; }
	get anchorOffset() { return this.#end(!this.#back)[1]; }
	get focusNode() { return this.#end(this.#back)[0]; }
	get focusOffset() { return this.#end(this.#back)[1]; }
	get direction() {
		return this.isCollapsed ? 'none' : this.#back ? 'backward' :
			'forward';
	}
	addRange(r) {
		if (this.#range || rootOf(r.startContainer) !== document) return;
		this.#range = r;
		this.#back = false;
	}
	getRangeAt(i) {
		if (i !== 0 || !this.#range) throw new DOMException(
			'There is no such range', 'IndexSizeError');
		return this.#range;
	}
	removeRange(r) {
		if (r !== this.#range) throw new DOMException(
			'The range is not selected', 'NotFoundError');
		this.#range = null;
	}
	removeAllRanges() { this.#range = null; }
	empty() { this.#range = null; }
	collapse(n, i = 0) {
		if (n === null) {
			this.#range = null;
			return;
		}
		const r = new Range();
		r.setStart(n, i);
		r.collapse(true);
		if (rootOf(n) !== document) return;
		this.#range = r;
		this.#back = false;
	}
	setPosition(n, i) { this.collapse(n, i); }
	collapseToStart() { this.#side(true); }
	collapseToEnd() { this.#side(false); }
	#side(start) {
		if (!this.#range) throw new DOMException('Nothing is selected',
			'InvalidStateError');
		this.collapse(...this.#end(start));
	}
	extend(n, i = 0) {
		if (!this.#range) throw new DOMException('Nothing is selected',
			'InvalidStateError');
		this.setBaseAndExtent(this.anchorNode, this.anchorOffset, n, i);
	}
	setBaseAndExtent(a, i, b, k) {
		const r = new Range();
		r.setStart(a, i);
		r.setEnd(b, k);
		this.#back = comparePlaces(a, i, b, k) > 0;
		if (this.#back) {
			r.setStart(b, k);
			r.setEnd(a, i);
		}
		if (rootOf(a) === document) this.#range = r;
	}
	selectAllChildren(n) {
		const r = new Range();
		r.selectNodeContents(n);
		if (rootOf(n) !== document) return;
		this.#range = r;
		this.#back = false;
	}
	containsNode(n, partly = false) {
		const r = this.#range;
		if (!r || rootOf(n) !== document || !n.parentNode) return false;
		const i = indexOf(n), p = n.parentNode;
		const inside = r.comparePoint(p, i) === 0 &&
			r.comparePoint(p, i + 1) === 0;
		return inside || (partly && r.intersectsNode(n));
	}
	deleteFromDocument() { if (this.#range) this.#range.deleteContents(); }
	toString() { return this.#range ? this.#range.toString() : ''; }
}
for (const c of [DOMParser, XMLSerializer, TreeWalker, NodeIterator,
	AbstractRange, StaticRange, Range, Selection, DOMImplementation,
	XMLDocument, ProcessingInstruction]) tagged(c);
const selection = new Selection(state);

/* Console -----------------------------------------------------------------*/

/** Make a text of a value. */
const show = (v, level = 0) => {
	if (typeof v === 'string') return level ? JSON.stringify(v) : v;
	if (typeof v === 'function') return `function ${v.name}()`;
	if (typeof v === 'bigint') return v + 'n';
	if (v === null || typeof v !== 'object') return String(v);
	try {
		if (v instanceof Error) return `${v.name}: ${v.message}` +
			(v.stack ? '\n' + String(v.stack).trimEnd() : '');
		if (v instanceof Element) {
			const id = v.getAttribute('id');
			const names = v.getAttribute('class');
			return `<${v.localName}${id ? '#' + id : ''}${names ?
				'.' + names.trim().replace(/\s+/g, '.') : ''}>`;
		}
		if (v instanceof Node) return v.nodeName;
		if (v === window) return 'Window';
		if (level > 2) return Array.isArray(v) ? '[…]' : '{…}';
		const list = (a) => a.slice(0, 100).map((x) => show(x,
			level + 1)).join(', ') + (a.length > 100 ? ', …' : '');
		if (Array.isArray(v)) return `[${list(v)}]`;
		if (v instanceof Map) return `Map {${list([...v])}}`;
		if (v instanceof Set) return `Set {${list([...v])}}`;
		if (v instanceof Date || v instanceof RegExp) return String(v);
		const c = v.constructor && v.constructor.name;
		const keys = Object.keys(v);
		return (c && c !== 'Object' ? c + ' ' : '') + '{' + keys
			.slice(0, 50).map((k) => k + ': ' + show(v[k],
			level + 1)).join(', ') + (keys.length > 50 ? ', …' : '') +
			'}';
	} catch (e) {
		return '[object]';
	}
};
const format = (args) => {
	if (typeof args[0] === 'string' && args[0].includes('%') &&
			args.length > 1) {
		const rest = args.slice(1);
		const text = args[0].replace(/%([sdifoOc%])/g, (m, c) => {
			if (c === '%') return '%';
			if (!rest.length) return m;
			const v = rest.shift();
			switch (c) {
			case 'c': return '';
			case 's': return show(v);
			case 'd': case 'i': return String(parseInt(v, 10));
			case 'f': return String(parseFloat(v));
			default: return show(v, 1);
			}
		});
		args = [text, ...rest];
	}
	return args.map((v) => show(v)).join(' ');
};
let indent = '';
const print = (level) => (...args) => log(level, indent + format(args));
const counts = {}, times = {};
const console = {
	log: print('l'), info: print('i'), debug: print('l'), warn: print('w'),
	error: print('e'), dir: (v) => log('l', show(v)), dirxml: print('l'),
	table: print('l'),
	trace: (...a) => log('l', format(a) + '\n' + new Error().stack),
	assert: (ok, ...a) => {
		if (!ok) log('e', 'Assertion failed: ' + format(a));
	},
	group: (...a) => {
		if (a.length) log('l', indent + format(a));
		indent += '  ';
	},
	groupCollapsed: (...a) => console.group(...a),
	groupEnd: () => { indent = indent.slice(2); },
	count: (k = 'default') => {
		counts[k] = (counts[k] || 0) + 1;
		log('l', `${k}: ${counts[k]}`);
	},
	countReset: (k = 'default') => { counts[k] = 0; },
	time: (k = 'default') => { times[k] = now(); },
	timeLog: (k = 'default') => log('l', `${k}: ${now() - times[k]} ms`),
	timeEnd: (k = 'default') => {
		console.timeLog(k);
		delete times[k];
	},
	timeStamp() {}, clear() {}, profile() {}, profileEnd() {}
};

/** Show an error which was not caught. */
let reporting = false;
ns.report = (error) => {
	let handled = false;
	if (!reporting) {
		const at = error instanceof Error &&
			/\(?([^\s()]+):(\d+):(\d+)\)?/.exec(error.stack || '') ||
			['', '', 0, 0];
		reporting = true;
		try {
			handled = !fire(window, 'error', ErrorEvent, {
				bubbles: false, cancelable: true, error,
				message: 'Uncaught ' + (error instanceof Error ?
					`${error.name}: ${error.message}` :
					String(error)), filename: at[1],
				lineno: +at[2], colno: +at[3] });
		} catch (e) {
			/* The error above is more important */
		}
		reporting = false;
	}
	if (!handled) log('e', 'Uncaught ' + show(error));
};
let rejections = [];
ns.rejected = (promise, reason, handled) => {
	if (handled) {
		rejections = rejections.filter((r) => r.promise !== promise);
		return;
	}
	if (!rejections.length) {
		window.setTimeout(() => {
			for (const r of rejections.splice(0)) {
				if (fire(window, 'unhandledrejection',
					PromiseRejectionEvent, { bubbles: false,
					cancelable: true, ...r })) log('e',
					'Uncaught (in promise) ' +
					show(r.reason));
			}
		}, 0);
	}
	rejections.push({ promise, reason });
};

/* Window ------------------------------------------------------------------*/

class Window extends EventTarget {
	constructor() { illegal(); super(); }
}
tagged(Window);
handlers(Window.prototype, [...globalEvents, 'afterprint', 'beforeprint',
	'beforeunload', 'hashchange', 'languagechange', 'message',
	'messageerror', 'offline', 'online', 'pagehide', 'pageshow',
	'popstate', 'rejectionhandled', 'storage', 'unhandledrejection',
	'unload']);
Object.setPrototypeOf(window, Window.prototype);
/* Elements with names are found as global variables, if there are no others */
Object.setPrototypeOf(Window.prototype, ns.namedObject(EventTarget.prototype));
const findId = Document.prototype.getElementById;
ns.named = (name) => {
	if (!document || name === '' || !/^[^\s"\\]+$/.test(name)) return undefined;
	return findId.call(document, name) || (/^\w+$/.test(name) &&
		document.querySelector(`embed[name="${name}"],form[name="${name}"],` +
		`img[name="${name}"],object[name="${name}"]`)) || undefined;
};

class Performance extends EventTarget {
	#marks = [];
	now() { return now() - origin; }
	get timeOrigin() { return Date.now() - this.now(); }
	get timing() {
		const t = Math.round(this.timeOrigin), all = {};
		for (const key of ['navigationStart', 'fetchStart',
				'requestStart', 'responseStart', 'responseEnd',
				'domLoading', 'domInteractive',
				'domContentLoadedEventStart',
				'domContentLoadedEventEnd', 'domComplete',
				'loadEventStart', 'loadEventEnd']) all[key] = t;
		return all;
	}
	get navigation() { return { type: 0, redirectCount: 0 }; }
	#add(entry) {
		this.#marks.push(entry);
		if (this.#marks.length > 1000) this.#marks.shift();
		return entry;
	}
	mark(name, o) {
		return this.#add({ name, entryType: 'mark', duration: 0,
			startTime: o?.startTime ?? this.now(),
			detail: o?.detail ?? null });
	}
	measure(name, from, to) {
		const at = (n, other) => typeof n === 'number' ? n : this.#marks
			.findLast((m) => m.name === n)?.startTime ?? other;
		if (from !== null && typeof from === 'object') {
			to = from.end;
			from = from.start;
		}
		const startTime = at(from, 0);
		return this.#add({ name, entryType: 'measure', startTime,
			duration: at(to, this.now()) - startTime, detail: null });
	}
	getEntries() { return this.#marks.slice(); }
	getEntriesByName(n) { return this.#marks.filter((m) => m.name === n); }
	getEntriesByType(t) { return this.#marks.filter((m) =>
		m.entryType === t); }
	#clear(type, n) {
		this.#marks = this.#marks.filter((m) => m.entryType !== type ||
			(n !== undefined && m.name !== n));
	}
	clearMarks(n) { this.#clear('mark', n); }
	clearMeasures(n) { this.#clear('measure', n); }
	clearResourceTimings() {}
	setResourceTimingBufferSize() {}
	toJSON() { return {}; }
}
tagged(Performance);
class Navigator {
	constructor(key) { if (key !== state) illegal(); }
	get userAgent() { return ns.agent(); }
	get appVersion() { return this.userAgent.replace(/^Mozilla\//, ''); }
	get appName() { return 'Netscape'; }
	get appCodeName() { return 'Mozilla'; }
	get product() { return 'Gecko'; }
	get productSub() { return '20030107'; }
	get platform() { return 'HelenOS'; }
	get vendor() { return ''; }
	get language() { return 'en-US'; }
	get languages() { return ['en-US', 'en']; }
	get onLine() { return true; }
	get cookieEnabled() { return true; }
	get doNotTrack() { return null; }
	get hardwareConcurrency() { return 1; }
	get maxTouchPoints() { return 0; }
	get webdriver() { return false; }
	get plugins() { return []; }
	get mimeTypes() { return []; }
	get pdfViewerEnabled() { return false; }
	javaEnabled() { return false; }
	sendBeacon(url, body) {
		fetch(url, { method: 'POST', body, credentials: 'include' })
			.catch(() => undefined);
		return true;
	}
	vibrate() { return false; }
}
tagged(Navigator);
class Crypto {
	constructor(key) { if (key !== state) illegal(); }
	getRandomValues(a) {
		const b = toBytes(a);
		b.set(new Uint8Array(ns.random(b.length)));
		return a;
	}
	randomUUID() {
		const b = new Uint8Array(ns.random(16));
		b[6] = b[6] & 15 | 64;
		b[8] = b[8] & 63 | 128;
		return Array.from(b, hex).join('').replace(
			/^(.{8})(.{4})(.{4})(.{4})/, '$1-$2-$3-$4-');
	}
}
tagged(Crypto);

/** Does a media query match the window? */
const matchQuery = (text) => String(text).split(',').some((q) => {
	const v = view();
	const size = (s) => parseFloat(s) * (/r?em$/.test(s) ? 16 : 1);
	q = q.trim().toLowerCase();
	const not = /^not /.test(q);
	q = q.replace(/^(not|only) /, '');
	const type = /^[a-z]+/.exec(q);
	let ok = !type || type[0] === 'all' || type[0] === 'screen';
	for (const [, name, x = ''] of q.matchAll(
			/\(\s*([a-z-]+)\s*(?::\s*([^)]+?)\s*)?\)/g)) {
		switch (name) {
		case 'min-width': ok &&= v[0] >= size(x); break;
		case 'max-width': ok &&= v[0] <= size(x); break;
		case 'min-height': ok &&= v[1] >= size(x); break;
		case 'max-height': ok &&= v[1] <= size(x); break;
		case 'orientation':
			ok &&= x === (v[0] > v[1] ? 'landscape' : 'portrait');
			break;
		case 'prefers-color-scheme': ok &&= x === 'light'; break;
		case 'prefers-reduced-motion':
			ok &&= x === '' || x === 'reduce'; break;
		case 'hover': case 'any-hover':
			ok &&= x === '' || x === 'hover'; break;
		case 'pointer': case 'any-pointer':
			ok &&= x === '' || x === 'fine'; break;
		default: ok = false;
		}
	}
	for (const [, name, op, x] of q.matchAll(
			/\(\s*(width|height)\s*([<>]=?)\s*([^)]+)\)/g)) {
		const a = v[name === 'width' ? 0 : 1], b = size(x);
		ok &&= op === '<' ? a < b : op === '>' ? a > b : op === '<=' ?
			a <= b : a >= b;
	}
	return ok !== not;
});
const queries = [];
class MediaQueryList extends EventTarget {
	constructor(key, text) {
		if (key !== state) illegal();
		super();
		this.media = String(text);
		stateOf(this).last = this.matches;
		queries.push(this);
	}
	get matches() { return matchQuery(this.media); }
	addListener(f) { this.addEventListener('change', f); }
	removeListener(f) { this.removeEventListener('change', f); }
}
handlers(MediaQueryList.prototype, ['change']);
tagged(MediaQueryList);

const nothing = () => undefined;
/* Code for it can not run. Libraries only look for its name when they start. */
const noModule = () => new WebAssembly.CompileError(
	'WebAssembly is not supported');
const WebAssembly = {
	CompileError: class CompileError extends Error {},
	LinkError: class LinkError extends Error {},
	RuntimeError: class RuntimeError extends Error {},
	Module: class Module { constructor() { throw noModule(); } },
	Instance: class Instance { constructor() { throw noModule(); } },
	Memory: class Memory { constructor() { throw noModule(); } },
	Table: class Table { constructor() { throw noModule(); } },
	validate: () => false,
	compile: async () => { throw noModule(); },
	instantiate: async () => { throw noModule(); } };
expose({ WebAssembly, EventTarget, Event, UIEvent, MouseEvent, PointerEvent, WheelEvent,
	DragEvent, KeyboardEvent, FocusEvent, InputEvent, CompositionEvent,
	CustomEvent, MessageEvent, CloseEvent, WebSocket, ErrorEvent, PromiseRejectionEvent,
	PopStateEvent, HashChangeEvent, ProgressEvent, SubmitEvent, FormDataEvent,
	RadioNodeList, HTMLFormControlsCollection, CSSRuleList, CSSRule,
	CSSStyleRule, CSSMediaRule, CSSSupportsRule, CSSImportRule,
	CSSFontFaceRule, CSSKeyframesRule, MediaList,
	StorageEvent, TransitionEvent, AnimationEvent, PageTransitionEvent,
	MediaQueryListEvent, DOMException, AbortController, AbortSignal, Node,
	NodeList, HTMLCollection, CharacterData, Text, Comment, CDATASection,
	DocumentType, DocumentFragment, ShadowRoot, Element, Attr, NamedNodeMap,
	DOMTokenList, CSSStyleDeclaration, CSSStyleSheet, DOMRect,
	DOMRectReadOnly, ...elements, CustomElementRegistry, MutationObserver,
	IntersectionObserver, ResizeObserver, PerformanceObserver, URL,
	webkitURL: URL, URLSearchParams, Location, History, TextEncoder,
	TextDecoder, Blob, File, FileReader, FormData, ReadableStream, Headers,
	Request, Response, fetch, XMLHttpRequest, XMLHttpRequestEventTarget,
	XMLHttpRequestUpload, MessagePort, MessageChannel, BroadcastChannel,
	Storage, Document, HTMLDocument, DOMParser, XMLSerializer, TreeWalker,
	NodeIterator, NodeFilter, AbstractRange, StaticRange, Range, Selection,
	DOMImplementation, XMLDocument, ProcessingInstruction, Window, Performance,
	Navigator, Crypto, MediaQueryList, console, atob, btoa,
	Audio: function Audio(src) {
		const n = document.createElement('audio');
		if (src !== undefined) n.src = src;
		return n;
	},
	Image: function Image(width, height) {
		const n = document.createElement('img');
		if (width !== undefined) n.width = width;
		if (height !== undefined) n.height = height;
		return n;
	},
	Option: function Option(text = '', value, defaultSelected, selected) {
		const n = document.createElement('option');
		n.textContent = text;
		if (value !== undefined) n.value = value;
		if (defaultSelected) n.defaultSelected = true;
		if (selected) n.selected = true;
		return n;
	},
	setTimeout: (f, time, ...args) => startTimer(f, time, args, false),
	setInterval: (f, time, ...args) => startTimer(f, time, args, true),
	clearTimeout: stopTimer, clearInterval: stopTimer,
	cancelIdleCallback: stopTimer,
	requestAnimationFrame(f) {
		const id = nextTimer++;
		frames.set(id, f);
		if (!frameTimer) frameTimer = ns.timer(runFrames, 33);
		return id;
	},
	cancelAnimationFrame(id) {
		frames.delete(id);
		currentFrames.delete(id);
	},
	requestIdleCallback(f) {
		return window.setTimeout(() => {
			const end = now() + 20;
			f({ didTimeout: false, timeRemaining: () =>
				Math.max(0, end - now()) });
		}, 1);
	},
	queueMicrotask(f) {
		Promise.resolve().then(() => {
			try {
				f();
			} catch (e) {
				ns.report(e);
			}
		});
	},
	reportError: (e) => ns.report(e),
	structuredClone: (v) => copy(v, new Map()),
	getComputedStyle: (e) => makeStyle(e, true),
	matchMedia: (text) => new MediaQueryList(state, text),
	getSelection: () => selection,
	postMessage(data) {
		data = window.structuredClone(data);
		window.setTimeout(() => fire(window, 'message', MessageEvent, {
			bubbles: false, data, source: window,
			origin: currentURL().origin }), 0);
	},
	scrollTo(x, y) {
		const v = view();
		if (x !== null && typeof x === 'object') {
			y = x.top ?? v[3];
			x = x.left ?? v[2];
		}
		ns.scroll(Math.max(0, +x || 0), Math.max(0, +y || 0));
	},
	scroll(x, y) { window.scrollTo(x, y); },
	scrollBy(x, y) {
		const v = view();
		if (x !== null && typeof x === 'object') {
			y = x.top;
			x = x.left;
		}
		window.scrollTo(v[2] + (+x || 0), v[3] + (+y || 0));
	},
	/* Dialogs would stop the browser, so their texts go to the console */
	alert(text = '') { log('i', 'alert: ' + text); },
	confirm(text = '') { log('i', 'confirm: ' + text); return false; },
	prompt(text = '') { log('i', 'prompt: ' + text); return null; },
	/* There is only one window for a page */
	open(url) {
		if (url) go(String(url), false);
		return null;
	},
	close: nothing, print: nothing, stop: nothing, focus: nothing,
	blur: nothing, moveTo: nothing, resizeTo: nothing,
	CSS: { supports(name, value) {
		if (value !== undefined) return isSupported(styleName(name),
			String(value));
		const s = /^\s*selector\(([^]+)\)\s*$/.exec(name);
		if (s) {
			try {
				document.createDocumentFragment().querySelector(s[1]);
				return true;
			} catch (e) {
				return false;
			}
		}
		const m = /^\s*\(?\s*([-\w]+)\s*:([^]+?)\)?\s*$/.exec(name);
		return !!m && isSupported(styleName(m[1]), m[2].trim());
	}, escape: escapeName }
});
window.Image.prototype = elements.HTMLImageElement.prototype;
window.Option.prototype = elements.HTMLOptionElement.prototype;
/** Add a property which has a value until a page writes another one. */
const property = (key, get) => Object.defineProperty(window, key, {
	configurable: true, enumerable: true, get,
	set(value) {
		Object.defineProperty(window, key, { value, writable: true,
			configurable: true, enumerable: true });
	} });
const location = new Location(state);
const screen = { colorDepth: 24, pixelDepth: 24, orientation: Object.assign(
	new EventTarget(), { angle: 0, type: 'landscape-primary' }) };
const visualViewport = Object.assign(new EventTarget(), { scale: 1,
	offsetLeft: 0, offsetTop: 0 });
for (const [object, keys] of [
	[screen, { width: 0, height: 1, availWidth: 0, availHeight: 1 }],
	[visualViewport, { width: 0, height: 1, pageLeft: 2, pageTop: 3 }]]) {
	for (const key in keys) {
		Object.defineProperty(object, key, { enumerable: true,
			get: () => view()[keys[key]] });
	}
}
for (const [key, value] of Object.entries({ performance: new Performance(),
		navigator: new Navigator(state), crypto: new Crypto(state),
		history: new History(state), screen, visualViewport,
		customElements: new CustomElementRegistry(),
		localStorage: storage(0), sessionStorage: storage(1),
		self: window, frames: window, top: window, parent: window })) {
	property(key, () => value);
}
for (const [key, i] of Object.entries({ innerWidth: 0, innerHeight: 1,
		outerWidth: 0, outerHeight: 1, scrollX: 2, scrollY: 3,
		pageXOffset: 2, pageYOffset: 3 })) {
	property(key, () => view()[i]);
}
Object.defineProperty(window, 'window', { value: window, enumerable: true });
Object.defineProperty(window, 'location', { enumerable: true,
	get: () => location, set(v) { location.href = v; } });
Object.assign(window, { devicePixelRatio: 1, screenX: 0, screenY: 0,
	screenLeft: 0, screenTop: 0, closed: false, opener: null,
	frameElement: null, length: 0, name: '', status: '',
	isSecureContext: ns.url(false).startsWith('https:'),
	origin: location.origin, crossOriginIsolated: false });

/* A small part of Intl, only for English and without time zones */
if (typeof window.Intl === 'undefined') {
	const group = (s) => s.replace(/\B(?=(\d{3})+(?!\d))/g, ',');
	const two = (n) => String(n).padStart(2, '0');
	const months = ['January', 'February', 'March', 'April', 'May', 'June',
		'July', 'August', 'September', 'October', 'November',
		'December'];
	const days = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday',
		'Friday', 'Saturday'];
	const signs = { USD: '$', EUR: '€', GBP: '£' };
	class Base {
		constructor(locale, options) { this.options = options || {}; }
		resolvedOptions() {
			return { locale: 'en-US', numberingSystem: 'latn',
				calendar: 'gregory', timeZone: 'UTC',
				...this.options };
		}
		formatToParts(v) {
			return [{ type: 'literal', value: this.format(v) }];
		}
		static supportedLocalesOf() { return ['en-US']; }
	}
	const formatNumber = (v, o) => {
		const money = o.style === 'currency';
		const rate = o.style === 'percent';
		const least = o.minimumFractionDigits ?? (money ? 2 : 0);
		const most = Math.max(least, o.maximumFractionDigits ??
			(money ? 2 : rate ? 0 : 3));
		const n = Number(v) * (rate ? 100 : 1);
		if (!isFinite(n)) return isNaN(n) ? 'NaN' : n < 0 ? '-∞' : '∞';
		let [a, b = ''] = Math.abs(n).toFixed(most).split('.');
		while (b.length > least && b.endsWith('0')) b = b.slice(0, -1);
		a = a.padStart(o.minimumIntegerDigits || 1, '0');
		if (o.useGrouping !== false) a = group(a);
		return (n < 0 ? '-' : '') + (money ? signs[o.currency] ||
			o.currency + ' ' : '') + a + (b ? '.' + b : '') +
			(rate ? '%' : '');
	};
	const formatDate = (v, o) => {
		const d = v === undefined ? new Date() : new Date(v);
		if (isNaN(d)) throw new RangeError('Invalid time');
		const out = [], h = d.getHours(), day = days[d.getDay()];
		const time = o.hour || o.minute || o.second || o.timeStyle;
		const date = o.year || o.month || o.day || o.weekday ||
			o.dateStyle || !time;
		if (o.weekday || o.dateStyle === 'full') out.push(
			o.weekday === 'short' ? day.slice(0, 3) : day);
		if (/^(long|short)$/.test(o.month) || /^(full|long|medium)$/
				.test(o.dateStyle)) {
			const m = months[d.getMonth()];
			out.push((o.month === 'short' || o.dateStyle === 'medium' ?
				m.slice(0, 3) : m) + (o.day || o.dateStyle ?
				' ' + d.getDate() : ''));
			if (o.year || o.dateStyle) out.push(d.getFullYear());
		} else if (date) {
			const f = (n, k) => k === '2-digit' ? two(n) : n;
			out.push([f(d.getMonth() + 1, o.month), f(d.getDate(),
				o.day), d.getFullYear()].join('/'));
		}
		if (time) {
			const full = o.hour12 === false;
			out.push((full ? two(h) : h % 12 || 12) + ':' +
				two(d.getMinutes()) + (o.second ? ':' +
				two(d.getSeconds()) : '') + (full ? '' : h < 12 ?
				' AM' : ' PM'));
		}
		return out.join(', ');
	};
	expose({ Intl: {
		NumberFormat: class NumberFormat extends Base {
			format = (v) => formatNumber(v, this.options);
		},
		DateTimeFormat: class DateTimeFormat extends Base {
			format = (v) => formatDate(v, this.options);
		},
		Collator: class Collator extends Base {
			compare = (a, b) => String(a).localeCompare(String(b));
		},
		PluralRules: class PluralRules extends Base {
			select(n) { return Number(n) === 1 ? 'one' : 'other'; }
		},
		ListFormat: class ListFormat extends Base {
			format(list) {
				const l = [...list];
				return l.length < 2 ? l.join('') : l.slice(0,
					-1).join(', ') + ' and ' + l.at(-1);
			}
		},
		RelativeTimeFormat: class RelativeTimeFormat extends Base {
			format(n, unit) {
				const a = Math.abs(n), s = `${a} ${unit}` +
					(a === 1 ? '' : 's');
				return n < 0 ? s + ' ago' : 'in ' + s;
			}
		},
		getCanonicalLocales: (l) => [].concat(l || []) } });
}

/* Modules -----------------------------------------------------------------*/

let importMap = { imports: {}, scopes: {} };
/** Get the address of a module from its name in an import. */
ns.resolve = (name, base) => {
	const lookUp = (map) => {
		if (name in map) return map[name];
		const best = Object.keys(map).filter((k) => k.endsWith('/') &&
			name.startsWith(k)).sort((a, b) => b.length -
			a.length)[0];
		return best && map[best] + name.slice(best.length);
	};
	let mapped;
	for (const scope of Object.keys(importMap.scopes)) {
		if (base.startsWith(new URL(scope, ns.url(true)).href)) {
			mapped ||= lookUp(importMap.scopes[scope]);
		}
	}
	mapped ||= lookUp(importMap.imports);
	if (mapped) return new URL(mapped, ns.url(true)).href;
	const u = /^\.{0,2}\//.test(name) ? tryURL(name, /^\w+:/.test(base) ?
		base : ns.url(true)) : tryURL(name);
	if (!u) throw new TypeError(`Unknown module "${name}"`);
	return u.href;
};
/** Modules by their address: promise of the text, and of its imports */
const loads = new Map();
/** Load everything which a module imports, before it can be compiled. */
const loadParts = (names, base) => {
	/* A text which only looks like an import is loaded for nothing */
	for (const name of new Set(names)) {
		try {
			loadModule(ns.resolve(name, base));
		} catch (e) {
			/* It is an error when the module is compiled */
		}
	}
};
const loadModule = (url) => {
	if (loads.has(url)) return loads.get(url);
	const promise = new Promise((resolve, reject) => {
		send('GET', url, [], null, 1, (a) => {
			if (a.error !== null || a.status < 200 ||
					a.status > 299) {
				reject(new TypeError(
					`Module ${url} was not loaded`));
				return;
			}
			loadParts(ns.addModule(url, a.data), url);
			resolve();
		});
	});
	loads.set(url, promise);
	promise.catch(nothing);
	return promise;
};
/** Wait for a module and everything below it. */
const loadAll = async (url) => {
	await loadModule(url);
	/* Modules can import each other, so all which are loaded now count */
	for (let count = -1; count !== loads.size;) {
		count = loads.size;
		await Promise.allSettled(loads.values());
	}
};
/* Modules run when the document was read */
const parsed = Promise.withResolvers();
let inlineCount = 0, lastModule = Promise.resolve();
ns.startModule = (url, text, node) => {
	const inline = !/^\w+:/.test(url), before = lastModule;
	const tell = (type) => {
		if (node && !inline) fire(node, type, Event, { bubbles: false });
	};
	if (inline) url = withoutHash(ns.url(false)) + '#module' + ++inlineCount;
	if (inline) {
		loads.set(url, Promise.resolve());
		loadParts(ns.addModule(url, text), url);
	}
	const loaded = loadAll(url);
	loaded.catch(nothing);
	lastModule = (async () => {
		try {
			await before;
			await parsed.promise;
			await loaded;
			await ns.runModule(url);
			tell('load');
		} catch (e) {
			ns.report(e);
			tell('error');
		}
	})();
};
ns.importModule = (name, base, done) => {
	let url;
	try {
		url = ns.resolve(name, base);
	} catch (e) {
		done(e);
		return;
	}
	loadAll(url).then(() => done(url), done);
};
ns.setImportMap = (node) => {
	try {
		importMap = { imports: {}, scopes: {},
			...JSON.parse(node.textContent) };
	} catch (e) {
		ns.report(e);
	}
};

/* What the browser tells --------------------------------------------------*/

Object.assign(ns.protos, { 0: SVGElement.prototype, 5: Element.prototype,
	7: ProcessingInstruction.prototype,
	1: elements.HTMLUnknownElement.prototype, 3: Text.prototype,
	4: CDATASection.prototype, 8: Comment.prototype,
	9: HTMLDocument.prototype, 10: DocumentType.prototype,
	11: DocumentFragment.prototype });
for (const tag of `abbr address article aside b bdi bdo cite code dd dfn dt em
figcaption figure footer header hgroup i kbd main mark nav noscript rp rt ruby s
samp section small strong sub summary sup u var wbr center big strike tt nobr
acronym search menu font`.split(/\s+/)) {
	ns.tags[tag] = HTMLElement.prototype;
}

ns.start = (doc) => {
	document = doc;
	Object.defineProperty(window, 'document', { value: doc,
		enumerable: true });
	/* These have effects even if nobody waits for them */
	for (const type of ['click', 'load', 'DOMContentLoaded', 'submit',
		'input', 'change', 'error', 'resize']) ns.listen(type);
};

const eventClasses = { click: PointerEvent, auxclick: PointerEvent,
	dblclick: MouseEvent, contextmenu: PointerEvent, submit: SubmitEvent,
	input: InputEvent, wheel: WheelEvent };
const keyCodes = { Enter: 13, Escape: 27, Backspace: 8, Tab: 9, Delete: 46,
	ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Home: 36,
	End: 35, PageUp: 33, PageDown: 34, ' ': 32, Insert: 45 };
const setReady = (value) => {
	ready = value;
	fire(document, 'readystatechange', Event, { bubbles: false });
};
let hovered = null;
/** Tell elements that the mouse has come or gone. */
const hover = (target, props) => {
	const old = hovered && hovered.isConnected ? hovered : null;
	const up = (n) => {
		const list = [];
		for (; n && n.nodeType === 1; n = n.parentNode) list.push(n);
		return list;
	};
	if (old === target) return;
	hovered = target;
	const from = up(old), to = up(target);
	const tell = (node, name, relatedTarget, bubbles) => {
		for (const [kind, Class] of [['pointer', PointerEvent],
			['mouse', MouseEvent]]) fire(node, kind + name, Class,
			{ ...props, bubbles, cancelable: bubbles,
			relatedTarget });
	};
	if (old) tell(old, 'out', target, true);
	for (const n of from) if (!to.includes(n)) tell(n, 'leave', target,
		false);
	tell(target, 'over', old, true);
	for (const n of to.reverse()) if (!from.includes(n)) tell(n, 'enter', old,
		false);
};
/** Click on a label is a click on its control too. */
const clickLabel = (target) => {
	const label = target.closest && target.closest('label');
	const c = label && label.control;
	if (!c || c === target || c.contains(target) || c.disabled) return;
	if (/^(checkbox|radio|submit|button|reset)$/.test(c.type)) c.click();
	else c.focus();
};
/** Send an event of the browser, false prevents what it does. */
ns.fire = (target, type, init) => {
	const pointer = { mousedown: 'pointerdown', mouseup: 'pointerup',
		mousemove: 'pointermove' }[type];
	const props = { bubbles: true, cancelable: true, composed: true,
		view: window, ...init };
	const Class = /^key/.test(type) ? KeyboardEvent : /^pointer/.test(type) ?
		PointerEvent : /^mouse/.test(type) ? MouseEvent :
		eventClasses[type] || Event;

	if (target === document && /^(load|resize|scroll|unload)$/.test(type)) {
		target = window;
	}
	if (Class === KeyboardEvent) {
		const k = props.key || '';
		props.which = props.keyCode = keyCodes[k] || (k.length === 1 ?
			k.toUpperCase().charCodeAt(0) : 0);
		props.code = /^[a-z]$/i.test(k) ? 'Key' + k.toUpperCase() :
			/^\d$/.test(k) ? 'Digit' + k : k === ' ' ? 'Space' : k;
	}
	if (/^(load|error|resize|mouseenter|mouseleave|scroll)$/.test(type)) {
		props.bubbles = props.cancelable = false;
	}
	if (type === 'DOMContentLoaded') {
		setReady('interactive');
		parsed.resolve();
	}
	if (type === 'load' && target === window) setReady('complete');
	if (type === 'load' && target.localName === 'img') {
		stateOf(target).loaded = true;
	}
	if (type === 'resize') {
		for (const q of queries) {
			const matches = q.matches;
			if (matches === stateOf(q).last) continue;
			stateOf(q).last = matches;
			fire(q, 'change', MediaQueryListEvent, { matches,
				media: q.media, bubbles: false });
		}
		for (const check of resizeObservers.values()) check();
	}
	if (type === 'mousemove') hover(target, props);
	if (pointer) fire(target, pointer, PointerEvent, props);
	if (type === 'mousedown') focusFor(target);
	const result = fire(target, type, Class, props);
	if (type === 'click') {
		if (props.detail === 2) fire(target, 'dblclick', MouseEvent,
			props);
		if (result) clickLabel(target);
	}
	if (type === 'keydown') {
		if (result && props.key.length === 1) fire(target, 'keypress',
			KeyboardEvent, { ...props, charCode: props.key
			.charCodeAt(0) });
		window.setTimeout(() => fire(target, 'keyup', KeyboardEvent,
			props), 0);
	}
	return result;
};
const textTypes = /^(text|email|password|search|tel|url|number|textarea)$/;
/** The mouse gives the focus to what is under it. */
const focusFor = (target) => {
	const n = target.closest ? target.closest('a[href],button,input,' +
		'select,textarea,[tabindex]') : null;
	if (!n || n.disabled) moveFocus(null);
	else if (!/^(input|textarea)$/.test(n.localName) || !textTypes.test(n.type)) {
		moveFocus(n);
	}
};
/** Which element gets keys? */
ns.keyTarget = () => document.activeElement;
/** A button was pressed, or the key Enter in a field. */
ns.submitForm = (node) => {
	const form = node.form;
	if (!form) return;
	if (node.localName === 'button' || /^(submit|image)$/.test(node.type)) {
		form.requestSubmit(node);
		return;
	}
	const button = [...controls(form)].find((n) => (n.type === 'submit' ||
		n.type === 'image') && !n.disabled);
	if (button) button.click();
	else form.requestSubmit();
};
ns.pressBox = (node) => node.click();
ns.unfocused = () => {
	if (active && textTypes.test(active.type)) moveFocus(null);
};
/** A link was pressed, true if it leads to the same page. */
ns.follow = (url) => {
	const to = tryURL(url, ns.url(true));
	if (!to || !to.href.includes('#') || withoutHash(to.href) !==
		withoutHash(currentURL().href)) return false;
	go(url, false);
	return true;
};
ns.resetForm = (node) => { if (node.form) node.form.reset(); };
ns.canMove = (n) => position + n >= 0 && position + n < states.length;
})
