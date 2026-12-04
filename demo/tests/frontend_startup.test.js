const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');

const appSource = fs.readFileSync(path.join(__dirname, '../frontend/app.js'), 'utf8');
const presets = [{ label: 'Altitude', command: 'CLIMB TO 100 METERS AGL' }];

class Element {
  constructor(dataset = {}) {
    this.dataset = dataset;
    this.children = [];
    this.listeners = new Map();
    this.attributes = {};
    this.style = {};
    this.className = '';
    this.classList = {
      add: (value) => { this.className = `${this.className} ${value}`.trim(); },
      remove: (value) => { this.className = this.className.split(/\s+/).filter(Boolean).join(' '); },
    };
  }
  set innerHTML(value) {
    this._innerHTML = value;
    if (value === '') this.children = [];
  }
  get innerHTML() { return this._innerHTML || ''; }
  addEventListener(type, listener) {
    const listeners = this.listeners.get(type) || [];
    listeners.push(listener);
    this.listeners.set(type, listeners);
  }
  async dispatch(type, event = {}) {
    for (const listener of this.listeners.get(type) || []) await listener(event);
  }
  append(...children) { this.children.push(...children); }
  replaceChildren(...children) { this.children = children; }
  setAttribute(name, value) { this.attributes[name] = value; }
  appendChild(child) { this.children.push(...[child]); return child; }
  focus() {}
  querySelector() { return new Element(); }
}

function successResult(status = 'SUCCESS') {
  const stages = Object.fromEntries(
    ['generated', 'submitted', 'acknowledged', 'executing', 'completed', 'failed', 'unknown']
      .map((key) => [key, { status: 'NOT_REACHED' }]),
  );
  if (status === 'SUCCESS') stages.completed = { status: 'COMPLETED' };
  if (status === 'ACKNOWLEDGED') stages.acknowledged = { status: 'ACKNOWLEDGED' };
  if (status === 'UNKNOWN') stages.unknown = { status: 'UNKNOWN', reason: 'Outcome unresolved' };
  return {
    status,
    execution_id: 'exec-startup',
    command: 'CLIMB TO 100 METERS AGL',
    presets,
    layer1: { status: 'SUCCESS', cfr: { command_id: 'command-1', intent: 'ALTITUDE_CHANGE' } },
    layer2: { status: 'SUCCESS', vmp: { command_id: 'command-1', constraint_results: [] } },
    layer3: { status: 'SUCCESS', mission: { command_id: 'command-1' }, tcs: { command_id: 'command-1', points: [] } },
    flight_execution: { status, stages, rejection_reason: status === 'UNKNOWN' ? 'Outcome unresolved' : '' },
    latency: { execution_id: 'exec-startup', end_to_end: { duration_ms: 1 } },
  };
}

function makeDashboard({ telemetry, planning, commandResponse = successResult(), statusResponses, pollOptions = {} } = {}) {
  const elements = new Map();
  const get = (selector) => {
    if (!elements.has(selector)) elements.set(selector, new Element());
    return elements.get(selector);
  };
  const stages = new Map(['layer1', 'layer2', 'layer3'].map((key) => [`[data-stage="${key}"]`, new Element()]));
  const flightStages = new Map(['generated', 'submitted', 'acknowledged', 'executing', 'outcome'].map((key) => [`[data-flight-stage="${key}"]`, new Element()]));
  const form = get('#command-form');
  const input = get('#command-input');
  input.value = 'CLIMB TO 100 METERS AGL';
  const adapter = get('#adapter-mode');
  adapter.value = 'webots_simple';
  const tabs = ['cfr', 'vmp', 'mission', 'tcs'].map((artifact) => new Element({ artifact }));
  const requests = [];
  let refreshTimer = null;
  const telemetryPayload = telemetry || {
    available: true,
    provider_status: 'AVAILABLE_TELEMETRY',
    bridge_run_id: 'run-startup',
    provider_session_id: 'session-startup',
    provider_receive_epoch_s: Date.now() / 1000,
  };
  const planningPayload = planning || { planning_ready: false, reason_code: 'AIRSPEED_UNAVAILABLE', detail: 'AIRSPEED unavailable' };

  const fetch = async (url, options = {}) => {
    requests.push({ url, options });
    if (url === '/api/health') return { ok: true, status: 200, json: async () => ({ status: 'ok' }) };
    if (url === '/api/presets') return { ok: true, status: 200, json: async () => ({ presets }) };
    if (url === '/api/telemetry') return { ok: true, status: 200, json: async () => telemetryPayload };
    if (url === '/api/planning-state') return { ok: true, status: 200, json: async () => planningPayload };
    if (url === '/command') {
      return commandResponse instanceof Error
        ? { ok: false, status: 500, json: async () => ({ error: commandResponse.name, message: commandResponse.message }) }
        : { ok: true, status: 200, json: async () => commandResponse };
    }
    if (url.startsWith('/status/')) {
      const configured = statusResponses?.shift();
      if (configured instanceof Error) throw configured;
      if (typeof configured === 'function') return configured(url, options);
      if (configured) return configured;
      return {
        ok: true,
        status: 200,
        json: async () => ({
          finished: true,
          flight_execution: commandResponse.flight_execution || null,
          ...commandResponse,
          execution_id: 'exec-startup',
        }),
      };
    }
    throw new Error(`Unexpected request: ${url}`);
  };
  const document = {
    querySelector: (selector) => stages.get(selector) || flightStages.get(selector) || get(selector),
    querySelectorAll: (selector) => selector === '#artifact-tabs button' ? tabs : [],
    createElement: () => new Element(),
    createElementNS: () => new Element(),
  };
  const context = {
    document, fetch, crypto: { randomUUID: () => 'startup' }, AbortController, setTimeout, clearTimeout,
    Date, Number, Math, JSON, Object, Array, encodeURIComponent,
    setInterval: () => 1,
    window: {
      MISSION_CONSOLE_STATUS_POLL_OPTIONS: { initial_delay_ms: 0, ...pollOptions },
      setInterval: (callback) => { refreshTimer = callback; return 1; } },
  };
  vm.runInNewContext(appSource, context);
  return {
    elements, form, input, adapter, requests,
    refresh: async () => refreshTimer?.(),
    presetsElement: get('#presets'),
    advanceExecutionRequest: () => vm.runInNewContext('activeExecutionRequest += 1', context),
  };
}

const settle = (ms = 130) => new Promise((resolve) => setTimeout(resolve, ms));

test('startup and refresh are inert until explicit form submission', async () => {
  const dashboard = makeDashboard();
  await settle();
  await dashboard.refresh();

  assert.deepEqual(dashboard.requests.map(({ url }) => url), [
    '/api/health', '/api/presets', '/api/telemetry', '/api/planning-state',
    '/api/telemetry', '/api/planning-state',
  ]);
  assert.equal(dashboard.requests.filter(({ url }) => url === '/command').length, 0);

  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle();
  assert.equal(dashboard.requests.filter(({ url }) => url === '/command').length, 1);
  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 1);
});

test('unavailable or stale telemetry is never reported fresh and blocks execution', async () => {
  for (const telemetry of [
    { available: false, provider_status: 'DISCONNECTED', reason_code: 'PROVIDER_DISCONNECTED', detail: 'No provider connection' },
    { available: false, provider_status: 'STALE', reason_code: 'STALE', detail: 'Receipt is stale', provider_receive_epoch_s: Date.now() / 1000 - 600 },
  ]) {
    const dashboard = makeDashboard({ telemetry, planning: { planning_ready: true, detail: 'independent planning fixture' } });
    await settle();
    assert.equal(dashboard.elements.get('#telemetry-readiness').dataset.state, 'blocked');
    assert.notEqual(dashboard.elements.get('#telemetry-readiness').textContent, 'AVAILABLE');
    assert.equal(dashboard.elements.get('#planning-readiness').dataset.state, 'ready');
    assert.equal(dashboard.elements.get('.execute-button').disabled, true);
  }
});

test('readiness indicators remain independent', async () => {
  const dashboard = makeDashboard();
  await settle();
  assert.equal(dashboard.elements.get('#telemetry-readiness').dataset.state, 'ready');
  assert.equal(dashboard.elements.get('#planning-readiness').dataset.state, 'blocked');
  assert.equal(dashboard.elements.get('#execution-readiness').textContent, 'DISABLED');
  assert.equal(dashboard.elements.get('.execute-button').disabled, false);
});

test('unknown outcomes are not rendered or summarized as success', async () => {
  const result = successResult('UNKNOWN');
  const dashboard = makeDashboard({ commandResponse: result });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle();

  assert.equal(dashboard.elements.get('#execution-reason').hidden, false);
  assert.match(dashboard.elements.get('#execution-reason').textContent, /UNKNOWN.*Outcome unresolved/);
  assert.equal(dashboard.elements.get('#history').children.length, 1);
  assert.equal(dashboard.elements.get('#history').children[0].children[2].textContent, 'UNKNOWN');
});

test('unavailable execution status terminates polling without success', async () => {
  const dashboard = makeDashboard({
    statusResponses: [{
      ok: false,
      status: 404,
      json: async () => ({ reason: 'Execution record unavailable after backend restart' }),
    }],
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 1);
  assert.match(dashboard.elements.get('#execution-label').textContent, /Execution record unavailable after backend restart/);
  assert.notEqual(dashboard.elements.get('#execution-label').textContent, 'exec-startup / CLIMB TO 100 METERS AGL');
});

test('polling retries an unknown execution ID while the command request is registering', async () => {
  const dashboard = makeDashboard({
    statusResponses: [
      {
        ok: false,
        status: 404,
        json: async () => ({ reason: 'Unknown execution identifier; no success is implied' }),
      },
      {
        ok: true,
        status: 200,
        json: async () => ({ execution_id: 'exec-startup', finished: true }),
      },
    ],
    pollOptions: { interval_ms: 0 },
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 2);
  assert.doesNotMatch(dashboard.elements.get('#execution-label').textContent, /Transport error/);
});

test('a non-JSON 404 still reports the unavailable execution record', async () => {
  let bodyRead = false;
  const dashboard = makeDashboard({
    statusResponses: [{
      ok: false,
      status: 404,
      json: async () => { bodyRead = true; throw new Error('not JSON'); },
    }],
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.equal(bodyRead, true);
  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 1);
  assert.match(dashboard.elements.get('#execution-label').textContent, /unavailable or expired/);
});

test('a non-JSON 500 response becomes a visible terminal polling error', async () => {
  const dashboard = makeDashboard({
    statusResponses: [{
      ok: false,
      status: 500,
      json: async () => { throw new Error('not JSON'); },
    }],
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 1);
  assert.match(dashboard.elements.get('#execution-label').textContent, /STATUS_REQUEST_FAILED \(500\)/);
});

test('status server errors and network failures stop at an operator-visible terminal error', async () => {
  for (const statusResponses of [
    [{ ok: false, status: 500, json: async () => ({ error: 'STATUS_INTERNAL', reason: 'status backend failed' }) }],
    [new Error('connection reset')],
  ]) {
    const dashboard = makeDashboard({ statusResponses });
    await settle();
    await dashboard.form.dispatch('submit', { preventDefault() {} });
    await settle(20);

    assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 1);
    assert.match(dashboard.elements.get('#execution-label').textContent, /Transport error:|Status polling failed:/);
  }
});

test('a status response for another execution ID is rejected', async () => {
  const dashboard = makeDashboard({
    statusResponses: [{
      ok: true,
      status: 200,
      json: async () => ({ execution_id: 'exec-other', finished: true }),
    }],
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.match(dashboard.elements.get('#execution-label').textContent, /identity mismatch.*exec-startup.*exec-other/);
  assert.equal(dashboard.elements.has('#history'), false);
});

test('a status response with no execution ID is rejected', async () => {
  const dashboard = makeDashboard({
    statusResponses: [{
      ok: true,
      status: 200,
      json: async () => ({ finished: true }),
    }],
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.match(dashboard.elements.get('#execution-label').textContent, /identity mismatch.*no execution ID/);
  assert.equal(dashboard.elements.has('#history'), false);
});

test('a delayed response from an older submission cannot overwrite active status', async () => {
  let resolveStatus;
  const dashboard = makeDashboard({
    statusResponses: [() => new Promise((resolve) => { resolveStatus = resolve; })],
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(0);
  const statusLabel = new Element();
  dashboard.elements.set('#execution-label', statusLabel);
  statusLabel.textContent = 'newer execution status';
  dashboard.advanceExecutionRequest();
  resolveStatus({
    ok: true,
    status: 200,
    json: async () => ({ execution_id: 'exec-startup', finished: true }),
  });
  await settle(20);

  assert.equal(statusLabel.textContent, 'newer execution status');
});

test('an older submission error cannot overwrite a newer execution error display', async () => {
  let resolveStatus;
  const dashboard = makeDashboard({
    statusResponses: [() => new Promise((resolve) => { resolveStatus = resolve; })],
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(0);
  const statusLabel = new Element();
  dashboard.elements.set('#execution-label', statusLabel);
  statusLabel.textContent = 'newer execution error';
  dashboard.advanceExecutionRequest();
  resolveStatus({
    ok: false,
    status: 500,
    json: async () => ({ error: 'OLD_STATUS_ERROR', message: 'stale failure' }),
  });
  await settle(20);

  assert.equal(statusLabel.textContent, 'newer execution error');
});

test('a stalled status request is aborted at its request timeout', async () => {
  let aborted = false;
  const dashboard = makeDashboard({
    statusResponses: [(_url, options) => new Promise((_resolve, reject) => {
      options.signal.addEventListener('abort', () => {
        aborted = true;
        reject(new Error('aborted'));
      });
    })],
    pollOptions: { request_timeout_ms: 10, timeout_ms: 100 },
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(30);

  assert.equal(aborted, true);
  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 1);
  assert.match(dashboard.elements.get('#execution-label').textContent, /Status request timed out after 10 ms/);
});

test('a stalled status body is covered by the same request timeout', async () => {
  let aborted = false;
  const dashboard = makeDashboard({
    statusResponses: [(_url, options) => ({
      ok: true,
      status: 200,
      json: () => new Promise((_resolve, reject) => {
        options.signal.addEventListener('abort', () => {
          aborted = true;
          reject(new Error('aborted'));
        });
      }),
    })],
    pollOptions: { request_timeout_ms: 10, timeout_ms: 100 },
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(30);

  assert.equal(aborted, true);
  assert.match(dashboard.elements.get('#execution-label').textContent, /Status request timed out after 10 ms/);
});

test('the overall status polling deadline bounds stalled requests', async () => {
  const dashboard = makeDashboard({
    statusResponses: [() => new Promise(() => {})],
    pollOptions: { request_timeout_ms: 100, timeout_ms: 10 },
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(30);

  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 1);
  assert.match(dashboard.elements.get('#execution-label').textContent, /Status polling timed out after 10 ms/);
});

test('acknowledgment is not presented as completion or success', async () => {
  const result = successResult('ACKNOWLEDGED');
  const dashboard = makeDashboard({ commandResponse: result });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.equal(dashboard.elements.get('#history').children[0].children[2].textContent, 'ACKNOWLEDGED');
  assert.notEqual(dashboard.elements.get('#history').children[0].children[2].textContent, 'SUCCESS');
});

test('status polling reaches its configured attempt bound', async () => {
  const pendingStatus = {
    ok: true,
    status: 200,
    json: async () => ({ execution_id: 'exec-startup', finished: false, flight_execution: null }),
  };
  const statusResponses = Array.from({ length: 3 }, () => pendingStatus);
  const dashboard = makeDashboard({
    statusResponses,
    pollOptions: { interval_ms: 0, max_attempts: 3 },
  });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle(20);

  assert.equal(dashboard.requests.filter(({ url }) => url.startsWith('/status/')).length, 3);
  assert.match(dashboard.elements.get('#execution-label').textContent, /timed out after 3 attempts/);
});

test('backend command errors remain visible to the operator', async () => {
  const error = new Error('pipeline failed while generating a mission');
  error.name = 'PIPELINE_RUNTIME_ERROR';
  const dashboard = makeDashboard({ commandResponse: error });
  await settle();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await settle();

  assert.match(dashboard.elements.get('#execution-label').textContent, /PIPELINE_RUNTIME_ERROR: pipeline failed while generating a mission/);
});
