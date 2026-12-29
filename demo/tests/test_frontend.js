const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const test = require('node:test');
const vm = require('node:vm');

const appSource = fs.readFileSync(path.join(__dirname, '../frontend/app.js'), 'utf8');
const htmlSource = fs.readFileSync(path.join(__dirname, '../frontend/index.html'), 'utf8');
const stylesSource = fs.readFileSync(path.join(__dirname, '../frontend/styles.css'), 'utf8');
const dashboardStylesSource = fs.readFileSync(path.join(__dirname, '../frontend/dashboard.css'), 'utf8');
const presets = [
  { label: 'Altitude', command: 'CLIMB TO 100 METERS AGL' },
  { label: 'Waypoint', command: 'GO TO WAYPOINT ALPHA' },
];

class Element {
  constructor(dataset = {}) {
    this.dataset = dataset;
    this.children = [];
    this.listeners = new Map();
    this.attributes = {};
    this.style = {};
    this.className = '';
    this.clicked = false;
    this.classList = {
      add: (value) => { this.className = `${this.className} ${value}`.trim(); },
      remove: (value) => { this.className = this.className.split(/\s+/).filter((item) => item !== value).join(' '); },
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
    for (const listener of this.listeners.get(type) || []) listener(event);
  }
  appendChild(child) { this.children.push(child); return child; }
  append(...children) { this.children.push(...children); }
  replaceChildren(...children) { this.children = children; }
  setAttribute(name, value) { this.attributes[name] = value; }
  click() { this.clicked = true; }
  focus() {}
  querySelector(selector) {
    if (!this.childSelectors) this.childSelectors = new Map();
    if (!this.childSelectors.has(selector)) this.childSelectors.set(selector, new Element());
    return this.childSelectors.get(selector);
  }
}

function commandResult() {
  return {
    status: 'SUCCESS',
    execution_id: 'exec-test',
    command: 'GO TO WAYPOINT ALPHA',
    adapter_mode: 'webots_simple',
    mode_label: 'kinematic simulation, no flight dynamics',
    presets,
    layer1: { status: 'SUCCESS', cfr: { command_id: 'command-1', intent: 'WAYPOINT_NAVIGATION' } },
    layer2: { status: 'SUCCESS', vmp: { command_id: 'command-1', constraint_results: [] } },
    layer3: {
      status: 'SUCCESS',
      mission: { command_id: 'command-1', mission_parameters: {}, resolved_targets: [] },
      tcs: {
        command_id: 'command-1',
        contract_version: '2.0',
        valid_until_ms: 1000,
        points: [
          { position: { latitude: 1, longitude: 2 }, altitude: 10, time_from_start_s: 0 },
          { position: { latitude: 2, longitude: 3 }, altitude: 20, time_from_start_s: 5 },
        ],
      },
    },
    layer4: {
      status: 'COMPLETED',
      adapter: { mode: 'webots_simple', implementation: 'WebotsAdapter', mode_label: 'Offline adapter fixture' },
      transport: { kind: 'simulation adapter', status: 'NOT_EXPOSED_BY_ADAPTER', configuration: 'No sensitive configuration exposed' },
      telemetry: {
        status: 'AVAILABLE',
        fields: {
          latitude_deg: {
            value: 37,
            status: 'AVAILABLE',
            validity: 'VALID',
            age_ms: 0,
            freshness_limit_ms: 3000,
            source_id: '1:1',
            provenance: { field: 'latitude_deg' },
          },
        },
      },
      canonical_state: {
        status: 'AVAILABLE',
        contract: 'canonical_aircraft_state.v2',
        document: { contract: 'canonical_aircraft_state.v2', fields: {} },
      },
      adapter_lifecycle: {
        connection: { status: 'SUCCEEDED', duration_ms: 1 },
        preparation: { status: 'SUCCEEDED', duration_ms: 2 },
        submission: { status: 'SUCCEEDED', duration_ms: 1 },
        mission_execution: { status: 'COMPLETED', execution_id: 'adapter-1', stages: { completed: { status: 'COMPLETED', timestamp_ms: 1000 } } },
        transitions: [],
        readback: { status: 'UNKNOWN', reason: 'No read-back output' },
        verification: { status: 'UNKNOWN', reason: 'No verification output' },
      },
    },
    layer5_advisory: {
      schema: 'layer5_advisory_assessment.v1',
      status: 'ASSESSED',
      assessment: {
        state: 'CRITICAL',
        recovery_established: false,
        evidence_complete: false,
        evidence_classified: true,
        recovery_decision: 'Critical evidence missing',
        unresolved_conditions: ['latitude_deg is missing'],
        signals: [{
          signal_id: 'latitude_deg',
          status: 'MISSING',
          availability: 'UNAVAILABLE',
          validity: 'UNKNOWN',
          criticality: 'CRITICAL',
          required: true,
          value: null,
          observed_at_ms: 0,
          freshness_limit_ms: 3000,
          provenance: 'fixture',
          reason: 'Required signal is missing',
        }],
        faults: [{
          fault_id: 'fault-1',
          category: 'SENSOR_MISSING',
          severity: 'CRITICAL',
          component: 'latitude_deg',
          detected_at_ms: 1000,
          status: 'ACTIVE',
          description: 'Required signal is missing',
        }],
      },
      allocation_recommendation: { status: 'UNAVAILABLE', reason: 'No measured actuator feedback.' },
      monitor_history: {
        retained_records: 1,
        dropped_records: 0,
        truncated: false,
        events: [{ type: 'ASSESSMENT', timestamp_ms: 1000, detail: 'Assessment recorded' }],
      },
      history: { storage: 'bounded_in_process', durable_persistence: false, history_available: true, retained_records: 1, dropped_records: 0, truncated: false },
    },
    flight_execution: {
      mode_label: 'kinematic simulation, no flight dynamics',
      stages: Object.fromEntries(
        ['generated', 'submitted', 'acknowledged', 'executing', 'completed', 'failed', 'unknown']
          .map((key) => [key, { status: key === 'generated' ? 'GENERATED' : 'NOT_REACHED' }]),
      ),
    },
    latency: { execution_id: 'exec-test', end_to_end: { duration_ms: 2 } },
  };
}

function makeDashboard(resultOverride, dashboardOptions = {}) {
  const elements = new Map();
  const createdElements = [];
  const get = (selector) => {
    if (!elements.has(selector)) elements.set(selector, new Element());
    return elements.get(selector);
  };
  const stageElements = new Map(
    ['layer1', 'layer2', 'layer3'].map((key) => [`[data-stage="${key}"]`, new Element()]),
  );
  const flightElements = new Map(
    ['generated', 'submitted', 'acknowledged', 'executing', 'outcome']
      .map((key) => [`[data-flight-stage="${key}"]`, new Element()]),
  );
  const form = get('#command-form');
  const input = get('#command-input');
  input.value = 'CLIMB TO 100 METERS AGL';
  const adapter = get('#adapter-mode');
  adapter.value = 'webots_simple';
  const tabs = ['cfr', 'vmp', 'mission', 'tcs'].map((artifact) => new Element({ artifact }));
  const requests = [];

  const result = resultOverride || commandResult();
  let actualCommandResult = null;
  const fetch = async (url, requestOptions = {}) => {
    requests.push({ url, options: requestOptions });
    if (
      dashboardOptions.useRealBackend
      && url.startsWith('/status/')
      && actualCommandResult
    ) {
      return {
        ok: true,
        status: 200,
        json: async () => ({
          finished: true,
          flight_execution: actualCommandResult.flight_execution,
          ...actualCommandResult,
        }),
      };
    }
    if (dashboardOptions.useRealBackend) {
      const request = {
        method: requestOptions.method || 'GET',
        path: url,
        body: requestOptions.body ? JSON.parse(requestOptions.body) : {},
      };
      const bridged = spawnSync(
        process.env.FYP_DEMO_PYTHON || (fs.existsSync(path.join(__dirname, '../../.venv/bin/python')) ? path.join(__dirname, '../../.venv/bin/python') : 'python3'),
        [path.join(__dirname, 'interactive_memory_bridge.py')],
        {
          input: JSON.stringify(request),
          encoding: 'utf8',
          env: {
            ...process.env,
            PYTHONDONTWRITEBYTECODE: '1',
            MISSION_CONSOLE_FIVE_LAYER_HARNESS:
              process.env.MISSION_CONSOLE_FIVE_LAYER_HARNESS
              || path.resolve(__dirname, '../../CFR-Validator-main/build/harness_offline/tests/unit/five_layer_functional_harness'),
          },
          timeout: 20000,
        },
      );
      if (bridged.error) throw bridged.error;
      if (bridged.status !== 0) throw new Error(bridged.stderr || 'In-memory backend bridge failed');
      const envelope = JSON.parse(bridged.stdout);
      if (url === '/command') actualCommandResult = envelope.payload;
      return {
        ok: envelope.status >= 200 && envelope.status < 300,
        status: envelope.status,
        json: async () => envelope.payload,
      };
    }
    if (url === '/api/health') return { ok: true, status: 200, json: async () => ({ status: 'ok' }) };
    if (url === '/api/presets') return { ok: true, status: 200, json: async () => ({ presets }) };
    if (url === '/api/telemetry') return {
      ok: true,
      status: 200,
      json: async () => ({ provider_status: 'AVAILABLE_TELEMETRY', available: true, planning_ready: false, execution_authorized: false, bridge_run_id: 'run-test', provider_session_id: 'session-test', provider_receive_epoch_s: Date.now() / 1000 }),
    };
    if (url === '/api/planning-state') return {
      ok: true,
      status: 200,
      json: async () => ({ planning_ready: false, reason_code: 'AIRSPEED_UNAVAILABLE', detail: 'AIRSPEED_UNAVAILABLE', planning_state: null }),
    };
    if (url === '/command') return { ok: true, status: 200, json: async () => result };
    if (url.startsWith('/status/')) {
      return {
        ok: true,
        status: 200,
        json: async () => ({
          finished: true,
          flight_execution: result.flight_execution,
          ...result,
          execution_id: 'exec-test',
        }),
      };
    }
    throw new Error(`Unexpected request: ${url}`);
  };
  const document = {
    querySelector(selector) {
      return stageElements.get(selector) || flightElements.get(selector) || get(selector);
    },
    querySelectorAll(selector) {
      return selector === '#artifact-tabs button' ? tabs : [];
    },
    createElement() {
      const element = new Element();
      createdElements.push(element);
      return element;
    },
    createElementNS() { return new Element(); },
  };
  vm.runInNewContext(appSource, {
    document,
    fetch,
    crypto: { randomUUID: () => 'test' },
    AbortController,
    setTimeout,
    clearTimeout,
    Date,
    Number,
    Math,
    JSON,
    Object,
    Array,
    encodeURIComponent,
    setInterval: () => 1,
    window: {
      setInterval: () => 1,
      ...(dashboardOptions.testOnly
        ? { MISSION_CONSOLE_TEST_REQUEST_OPTIONS: dashboardOptions.testOnly }
        : {}),
    },
  });
  return {
    elements,
    createdElements,
    form,
    input,
    presetsElement: get('#presets'),
    requests,
    tabs,
    stageElements,
    adapter,
    actualBackend: dashboardOptions.useRealBackend === true,
    get actualCommandResult() { return actualCommandResult; },
  };
}

const waitForStartup = () => new Promise((resolve) => setTimeout(resolve, 0));
const waitForSubmission = () => new Promise((resolve) => setTimeout(resolve, 120));

test('initial load and refresh perform health and preset reads without posting commands', async () => {
  for (let reload = 0; reload < 2; reload += 1) {
    const dashboard = makeDashboard();
    await waitForStartup();
    assert.deepEqual(
      dashboard.requests.map(({ url }) => url).sort(),
      ['/api/health', '/api/planning-state', '/api/presets', '/api/telemetry'],
    );
    assert.equal(dashboard.requests.filter(({ url, options }) => url === '/command' && options.method === 'POST').length, 0);
    assert.equal(dashboard.presetsElement.children.length, presets.length);
    assert.equal(dashboard.elements.get('#telemetry-readiness').dataset.state, 'ready');
    assert.equal(dashboard.elements.get('#planning-readiness').dataset.state, 'blocked');
    assert.equal(dashboard.elements.get('#execution-readiness').textContent, 'DISABLED');
  }
});

test('selecting a preset populates the input without executing it', async () => {
  const dashboard = makeDashboard();
  await waitForStartup();
  const presetButton = dashboard.presetsElement.children[0];
  await presetButton.dispatch('click');
  assert.equal(dashboard.input.value, presets[0].command);
  assert.equal(dashboard.requests.some(({ url }) => url === '/command'), false);
});

test('synthetic demo mode is explicit and uses the selected mode in its command payload', async () => {
  assert.match(htmlSource, /<option value="demo_synthetic">Synthetic demo \(no live telemetry\)<\/option>/);
  const dashboard = makeDashboard();
  await waitForStartup();
  dashboard.adapter.value = 'demo_synthetic';
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await waitForSubmission();

  const command = dashboard.requests.find(({ url }) => url === '/command');
  assert.equal(JSON.parse(command.options.body).adapter_mode, 'demo_synthetic');
});

test('one form submission posts one existing command payload and renders results', async () => {
  const dashboard = makeDashboard();
  await waitForStartup();
  dashboard.input.value = 'GO TO WAYPOINT ALPHA';
  const submitEvent = { preventDefault() {} };
  await dashboard.form.dispatch('submit', submitEvent);
  await dashboard.form.dispatch('submit', submitEvent);
  await waitForSubmission();

  const commandRequests = dashboard.requests.filter(({ url }) => url === '/command');
  assert.equal(commandRequests.length, 1);
  assert.equal(commandRequests[0].options.method, 'POST');
  assert.deepEqual(JSON.parse(commandRequests[0].options.body), {
    command: 'GO TO WAYPOINT ALPHA',
    adapter_mode: 'webots_simple',
    execution_id: 'exec-test',
  });
  assert.match(dashboard.elements.get('#artifact-view').textContent, /command-1/);
  assert.equal(dashboard.elements.get('#point-count').textContent, '2 points');
  assert.equal(dashboard.elements.get('#execution-label').textContent, 'exec-test / GO TO WAYPOINT ALPHA');
  assert.equal(dashboard.stageElements.get('[data-stage="layer1"]').querySelector('.stage-status').textContent, 'SUCCESS');
  for (const [index, artifactField, expected] of [
    [1, 'vmp', /command-1/],
    [2, 'mission', /command-1/],
    [3, 'tcs', /"contract_version": "2\.0"/],
  ]) {
    await dashboard.tabs[index].dispatch('click');
    assert.match(dashboard.elements.get('#artifact-view').textContent, expected, `${artifactField} artifact renders`);
  }
});

test('interactive result renders actual Layer 4 telemetry and Layer 5 advisory evidence', async () => {
  const dashboard = makeDashboard();
  await waitForStartup();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await waitForSubmission();

  assert.equal(dashboard.elements.get('[data-stage="layer4"]').querySelector('.stage-status').textContent, 'COMPLETED');
  assert.equal(dashboard.elements.get('[data-stage="layer5"]').querySelector('.stage-status').textContent, 'ASSESSED');
  assert.match(dashboard.elements.get('#layer4-adapter').textContent, /WebotsAdapter/);
  assert.equal(dashboard.elements.get('#canonical-state-contract').textContent, 'canonical_aircraft_state.v2');
  assert.equal(dashboard.elements.get('#layer4-telemetry-rows').children.length, 1);
  assert.equal(dashboard.elements.get('#layer4-lifecycle-rows').children.length, 10);
  assert.equal(dashboard.elements.get('#layer5-status').textContent, 'ASSESSED');
  assert.equal(dashboard.elements.get('#layer5-state').textContent, 'CRITICAL');
  assert.equal(dashboard.elements.get('#layer5-signal-rows').children.length, 1);
  assert.equal(dashboard.elements.get('#layer5-fault-rows').children.length, 1);
  assert.equal(dashboard.elements.get('#layer5-history-rows').children.length, 1);
  assert.equal(dashboard.elements.get('#layer5-recovery-eligibility').textContent.startsWith('UNKNOWN'), true);
  assert.match(dashboard.elements.get('#layer5-allocation').textContent, /UNAVAILABLE/);
});

test('interactive frontend uses the real backend handler and production in-memory pipeline', async () => {
  const scenarios = [
    { scenario: 'healthy', signal_id: '', expectedLayer5: 'ASSESSED' },
    { scenario: 'critical_missing', signal_id: 'latitude_deg', expectedLayer5: 'ASSESSED' },
    { scenario: 'critical_stale', signal_id: 'latitude_deg', expectedLayer5: 'ASSESSED' },
    { scenario: 'critical_invalid', signal_id: 'latitude_deg', expectedLayer5: 'INVALID_INPUT' },
  ];

  for (const scenario of scenarios) {
    const scenarioId = `ui-acceptance-${scenario.scenario}`;
    const dashboard = makeDashboard(null, {
      useRealBackend: true,
      testOnly: {
        scenario: scenario.scenario,
        signal_id: scenario.signal_id,
        scenario_id: scenarioId,
      },
    });
    await waitForStartup();
    assert.equal(dashboard.adapter.children.some(
      (option) => option.value === 'in_memory_acceptance',
    ), true);
    dashboard.adapter.value = 'in_memory_acceptance';
    await dashboard.adapter.dispatch('change');
    dashboard.input.value = 'GO TO WAYPOINT ALPHA';
    await dashboard.form.dispatch('submit', { preventDefault() {} });
    await waitForSubmission();

    const posted = dashboard.requests.find(({ url }) => url === '/command');
    const postedBody = JSON.parse(posted.options.body);
    const result = dashboard.actualCommandResult;
    assert.equal(posted.options.method, 'POST');
    assert.equal(postedBody.adapter_mode, 'in_memory_acceptance');
    assert.equal(result.run_id, 'exec-test', JSON.stringify(result));
    assert.equal(result.scenario_id, scenarioId);
    assert.equal(result.layer1.status, 'SUCCESS');
    assert.equal(result.layer2.status, 'SUCCESS');
    assert.equal(result.layer3.tcs.contract_version, '2.0');
    assert.equal(result.layer4.status, 'COMPLETED');
    assert.equal(result.layer4.canonical_state.contract, 'canonical_aircraft_state.v2');
    assert.equal(
      result.layer4.canonical_state.document.planning_state.contract,
      'planning_aircraft_state.v2',
    );
    assert.equal(result.acceptance_evidence.transport, 'in-memory fake; no sockets');
    assert.equal(
      result.acceptance_evidence.layer5_observed_fields_match_canonical,
      scenario.scenario === 'healthy' ? true : null,
    );
    if (scenario.scenario === 'healthy') {
      assert.equal(
        result.layer5_advisory.observed_source.canonical_contract,
        result.layer4.canonical_state.contract,
      );
      assert.deepEqual(
        result.layer5_advisory.observed_source.fields,
        result.layer4.canonical_state.document.fields,
      );
      for (const signal of [
        'latitude_deg',
        'longitude_deg',
        'altitude_amsl_m',
        'velocity_north_mps',
        'velocity_east_mps',
        'velocity_down_mps',
        'heading_deg_true_north',
      ]) {
        const evidence = result.layer4.canonical_state.document.fields[signal];
        assert.equal(evidence.status, 'AVAILABLE');
        assert.ok(evidence.observed_at_epoch_ms > 0);
        assert.ok(evidence.freshness_limit_ms > 0);
        assert.ok(evidence.provenance.message);
      }
    }
    assert.equal(result.acceptance_evidence.non_interference.all_signatures_equal, true);
    assert.equal(result.acceptance_evidence.layer5_disabled_status, 'NOT_ASSESSED');
    assert.equal(result.acceptance_evidence.layer5_forced_error_status, 'ERROR');
    assert.equal(result.acceptance_evidence.no_actuator_commands_or_flight_control_outputs, true);
    assert.equal(dashboard.elements.get('#layer4-status').textContent, 'COMPLETED');
    assert.equal(dashboard.elements.get('#layer5-status').textContent, scenario.expectedLayer5);
    assert.equal(
      dashboard.elements.get('#layer5-correlation').textContent,
      `exec-test / ${scenarioId} / ${result.correlation_id}`,
    );
    assert.equal(
      dashboard.elements.get('[data-stage="layer4"]').querySelector('.stage-status').textContent,
      'COMPLETED',
    );
    assert.equal(
      dashboard.elements.get('[data-stage="layer5"]').querySelector('.stage-status').textContent,
      scenario.expectedLayer5,
    );
    if (scenario.scenario === 'critical_missing' || scenario.scenario === 'critical_stale') {
      const signalRows = dashboard.elements.get('#layer5-signal-rows').children;
      const signal = signalRows.find((row) => row.children[0].textContent === scenario.signal_id);
      assert.ok(signal, `${scenario.signal_id} is shown in Layer 5`);
      assert.equal(
        signal.children[2].textContent,
        scenario.scenario === 'critical_missing' ? 'MISSING' : 'STALE',
      );
      assert.match(
        dashboard.elements.get('#layer4-source-note').textContent,
        /Layer 5 canonical-evidence assessment copy/,
      );
    }
    if (scenario.scenario === 'critical_invalid') {
      assert.match(dashboard.elements.get('#layer5-reason').textContent, /latitude_deg/);
      assert.equal(dashboard.elements.get('#layer5-recovery').textContent, 'false');
    }
  }
});

test('ordinary offline mode sends actual backend results to the console and labels post-canonical fault scenarios', async () => {
  for (const scenario of ['healthy', 'critical_missing']) {
    const dashboard = makeDashboard(null, { useRealBackend: true });
    await waitForStartup();
    assert.equal(dashboard.adapter.children.some(
      (option) => option.value === 'offline_in_memory',
    ), true);
    dashboard.adapter.value = 'offline_in_memory';
    await dashboard.adapter.dispatch('change');
    dashboard.input.value = 'GO TO WAYPOINT ALPHA';
    const signal = dashboard.elements.get('#scenario-signal');
    signal.value = 'latitude_deg';
    const scenarioSelect = dashboard.elements.get('#offline-scenario');
    scenarioSelect.value = scenario;
    await dashboard.elements.get('#run-offline-scenario').dispatch('click');
    await waitForSubmission();

    const posted = dashboard.requests.find(({ url }) => url === '/command');
    const postedBody = JSON.parse(posted.options.body);
    const result = dashboard.actualCommandResult;
    assert.equal(postedBody.adapter_mode, 'offline_in_memory');
    assert.equal(postedBody.scenario_config.scenario, scenario);
    assert.equal(result.run_id, 'exec-test');
    assert.equal(result.scenario_id, `console-${scenario}-test`);
    assert.equal(result.layer1.status, 'SUCCESS');
    assert.equal(result.layer2.status, 'SUCCESS');
    assert.equal(result.layer3.tcs.contract_version, '2.0');
    assert.equal(result.layer4.status, 'COMPLETED');
    assert.equal(result.layer4.canonical_state.contract, 'canonical_aircraft_state.v2');
    assert.equal(result.layer5_advisory.status, 'ASSESSED');
    assert.equal(dashboard.elements.get('#canonical-state-contract').textContent, 'canonical_aircraft_state.v2');
    assert.equal(dashboard.elements.get('#layer5-status').textContent, 'ASSESSED');
    assert.equal(dashboard.elements.get('#layer5-correlation').textContent.includes(result.scenario_id), true);

    if (scenario === 'healthy') {
      assert.equal(result.acceptance_evidence.layer5_observed_fields_match_canonical, true);
      assert.deepEqual(
        result.layer5_advisory.observed_source.fields,
        result.layer4.canonical_state.document.fields,
      );
    } else {
      assert.equal(
        result.acceptance_evidence.fault_injection_boundary,
        'Layer 5 canonical-evidence assessment copy; Layer 4 output remains unmodified',
      );
      assert.equal(
        result.layer4.canonical_state.document.fields.latitude_deg.status,
        'AVAILABLE',
      );
      assert.match(
        dashboard.elements.get('#layer4-source-note').textContent,
        /Layer 5 canonical-evidence assessment copy/,
      );
    }
  }
});

test('scenario lab runs a real Layer 2 constraint rejection and Layer 3 trajectory adaptation', async () => {
  for (const [scenario, expectedStatus] of [
    ['constraint_violation', 'REJECTED'],
    ['trajectory_adaptation', 'SUCCESS'],
  ]) {
    const dashboard = makeDashboard(null, { useRealBackend: true });
    await waitForStartup();
    dashboard.adapter.value = 'offline_in_memory';
    await dashboard.adapter.dispatch('change');
    dashboard.input.value = 'GO TO WAYPOINT ALPHA';
    dashboard.elements.get('#offline-scenario').value = scenario;
    await dashboard.elements.get('#offline-scenario').dispatch('change');
    await dashboard.elements.get('#run-offline-scenario').dispatch('click');
    await waitForSubmission();

    const result = dashboard.actualCommandResult;
    assert.equal(result.status, expectedStatus, JSON.stringify(result));
    assert.equal(result.acceptance_evidence.scenario, scenario);
    assert.ok(result.run_id);
    assert.ok(result.scenario_id);
    if (scenario === 'constraint_violation') {
      assert.equal(result.layer2.status, 'REJECTED');
      assert.equal(result.layer3.status, 'NOT_EXECUTED');
      assert.equal(result.layer4.status, 'CANONICAL_READY_EXECUTION_NOT_SUBMITTED');
      assert.equal(result.layer5_advisory.status, 'NOT_ASSESSED');
      assert.match(dashboard.elements.get('#pipeline-diagnostics').textContent, /offline-demo-impossible-min-speed/);
    } else {
      assert.equal(result.layer2.status, 'SUCCESS');
      assert.equal(result.layer3.status, 'SUCCESS');
      assert.equal(result.layer3.tcs.contract_version, '2.0');
      assert.ok(result.layer3.tcs.points.length > 0);
      assert.equal(result.layer4.status, 'COMPLETED');
      assert.equal(result.layer5_advisory.status, 'ASSESSED');
      assert.equal(result.acceptance_evidence.layer5_observed_fields_match_canonical, true);
      assert.equal(dashboard.elements.get('#point-count').textContent, `${result.layer3.tcs.points.length} points`);
    }
  }
});

test('execution history preserves run identity and exports JSON and Markdown with in-memory limits', async () => {
  const dashboard = makeDashboard(null, { useRealBackend: true });
  await waitForStartup();
  dashboard.adapter.value = 'offline_in_memory';
  await dashboard.adapter.dispatch('change');
  dashboard.input.value = 'GO TO WAYPOINT ALPHA';
  for (const scenario of ['healthy', 'recovery']) {
    dashboard.elements.get('#offline-scenario').value = scenario;
    await dashboard.elements.get('#run-offline-scenario').dispatch('click');
    await waitForSubmission();
    if (scenario === 'recovery') {
      assert.equal(dashboard.elements.get('#layer5-status').textContent, 'ASSESSED · RESTORED');
      assert.equal(dashboard.elements.get('#layer5-state').textContent, 'DEGRADED');
      assert.equal(dashboard.elements.get('#layer5-recovery').textContent, 'true');
      assert.equal(dashboard.elements.get('#layer5-signal-rows').children.length, 14);
      assert.match(
        dashboard.elements.get('#layer5-assessment-sequence').textContent,
        /healthy.*degraded.*continued degraded.*restored/,
      );
    }
  }

  const historyText = dashboard.elements.get('#history').children
    .map((row) => [
      ...row.children[1].children.map((child) => child.textContent),
      row.children[2].textContent,
    ].join(' '))
    .join(' ');
  assert.match(historyText, /console-recovery-test/);
  assert.match(historyText, /console-healthy-test/);
  assert.match(historyText, /offline_in_memory/);
  assert.match(htmlSource, /Run history is held in this page only \(last 8 runs\); it is not persisted and clears on refresh/);

  await dashboard.elements.get('#export-console-history-json').dispatch('click');
  const jsonDownload = dashboard.createdElements.findLast((element) => element.clicked);
  assert.match(jsonDownload.download, /\.json$/);
  const jsonContent = decodeURIComponent(jsonDownload.href.split(',', 2)[1]);
  const jsonReport = JSON.parse(jsonContent);
  assert.equal(jsonReport.schema, 'mission_console_execution_history.v1');
  assert.equal(jsonReport.storage, 'in_memory_current_page_only');
  assert.equal(jsonReport.persistent, false);
  assert.equal(jsonReport.run_count, 2);
  assert.equal(jsonReport.runs[0].scenario, 'recovery');
  assert.equal(jsonReport.runs[0].result.layer5_advisory.restored.status, 'ASSESSED');
  assert.match(jsonReport.runs[0].result.layer5_advisory.restored.status, /ASSESSED/);
  assert.ok(Number.isFinite(Date.parse(jsonReport.runs[0].timestamp_utc)));
  assert.ok(jsonReport.runs[0].run_id);
  assert.ok(jsonReport.runs[0].scenario_id);

  await dashboard.elements.get('#export-console-history-markdown').dispatch('click');
  const markdownDownload = dashboard.createdElements.findLast((element) => element.clicked);
  assert.match(markdownDownload.download, /\.md$/);
  const markdown = decodeURIComponent(markdownDownload.href.split(',', 2)[1]);
  assert.match(markdown, /# Mission Console Run History/);
  assert.match(markdown, /in-memory for this page only; not persistent/);
  assert.match(markdown, /console-recovery-test/);
  assert.match(markdown, /advisory only/);
});

test('required telemetry faults enter the production Layer 4 input and fail closed before Layer 5', async () => {
  const criticalSignals = [
    'latitude_deg',
    'longitude_deg',
    'altitude_amsl_m',
    'velocity_north_mps',
    'velocity_east_mps',
    'velocity_down_mps',
    'heading_deg_true_north',
  ];
  const scenarios = ['layer4_critical_missing', 'layer4_critical_stale', 'layer4_critical_invalid_value'];
  for (const scenario of scenarios) {
    for (const signalId of criticalSignals) {
      const dashboard = makeDashboard(null, { useRealBackend: true });
      await waitForStartup();
      dashboard.adapter.value = 'offline_in_memory';
      await dashboard.adapter.dispatch('change');
      dashboard.input.value = 'GO TO WAYPOINT ALPHA';
      dashboard.elements.get('#offline-scenario').value = scenario;
      dashboard.elements.get('#scenario-signal').value = signalId;
      await dashboard.elements.get('#offline-scenario').dispatch('change');
      await dashboard.elements.get('#run-offline-scenario').dispatch('click');
      await waitForSubmission();

      const posted = dashboard.requests.find(({ url }) => url === '/command');
      const body = JSON.parse(posted.options.body);
      const result = dashboard.actualCommandResult;
      assert.equal(body.scenario_config.scenario, scenario);
      assert.equal(body.scenario_config.signal_id, signalId);
      assert.equal(result.status, 'REJECTED');
      assert.equal(result.layer2.status, 'NOT_EXECUTED');
      assert.equal(result.layer3.status, 'NOT_EXECUTED');
      assert.equal(
        result.layer4.status,
        scenario === 'layer4_critical_stale'
          && signalId !== 'heading_deg_true_north'
          ? 'TELEMETRY_REJECTED' : 'CANONICAL_REJECTED',
      );
      assert.equal(result.layer4.canonical_state.status, 'UNAVAILABLE');
      assert.equal(result.layer4.canonical_state.document, null);
      assert.equal(result.layer4.telemetry.status, 'UNAVAILABLE');
      assert.equal(result.layer4.adapter_lifecycle.submission.status, 'NOT_REACHED');
      assert.equal(result.layer5_advisory.status, 'NOT_ASSESSED');
      assert.equal(result.acceptance_evidence.layer5_received_canonical_state, false);
      assert.equal(result.acceptance_evidence.layer4_input_quality.signal_id, signalId);
      assert.equal(
        result.acceptance_evidence.layer4_input_quality.quality,
        scenario === 'layer4_critical_missing'
          ? 'MISSING'
          : scenario === 'layer4_critical_stale' ? 'STALE' : 'INVALID',
      );
      assert.equal(
        result.acceptance_evidence.layer4_input_quality.canonical_state_produced,
        false,
      );
      assert.equal(
        result.acceptance_evidence.layer4_input_quality.rejection_stage,
        scenario === 'layer4_critical_stale'
          && ['latitude_deg', 'longitude_deg', 'altitude_amsl_m',
            'velocity_north_mps', 'velocity_east_mps', 'velocity_down_mps']
            .includes(signalId)
          ? 'ArduPilotAdapter::get_vehicle_state'
          : 'canonical_state_from_telemetry',
      );
      assert.equal(result.acceptance_evidence.no_actuator_commands_or_flight_control_outputs, true);
      assert.match(dashboard.elements.get('#layer4-source-note').textContent, new RegExp(signalId));
      assert.equal(dashboard.elements.get('#canonical-state-status').textContent, 'UNAVAILABLE');
      assert.equal(dashboard.elements.get('#layer5-status').textContent, 'NOT_ASSESSED');
    }
  }
});

test('optional warning faults enter Layer 4 and preserve canonical evidence through Layer 5 and the UI', async () => {
  const warningSignals = [
    'heading_deg',
    'pitch_deg',
    'roll_deg',
    'altitude_agl_m',
    'airspeed_mps',
    'fuel_remaining_percent',
    'energy_state',
  ];
  const scenarios = [
    ['layer4_warning_missing', 'SOURCE_FIELD_NOT_PUBLISHED', 'SUCCESS'],
    ['layer4_warning_stale', 'STALE_AT_SNAPSHOT', 'SUCCESS'],
    ['layer4_warning_invalid_value', null, 'REJECTED'],
  ];

  for (const [scenario, expectedReason, expectedResult] of scenarios) {
    const scenarioSignals = ['layer4_warning_missing', 'layer4_warning_stale'].includes(scenario)
      ? warningSignals.filter((signalId) => signalId !== 'altitude_agl_m')
      : warningSignals;
    for (const signalId of scenarioSignals) {
      const dashboard = makeDashboard(null, { useRealBackend: true });
      await waitForStartup();
      dashboard.adapter.value = 'offline_in_memory';
      await dashboard.adapter.dispatch('change');
      dashboard.input.value = 'GO TO WAYPOINT ALPHA';
      dashboard.elements.get('#offline-scenario').value = scenario;
      dashboard.elements.get('#scenario-signal').value = signalId;
      await dashboard.elements.get('#offline-scenario').dispatch('change');
      await dashboard.elements.get('#run-offline-scenario').dispatch('click');
      await waitForSubmission();

      const result = dashboard.actualCommandResult;
      const headingIsNotInCanonicalSchema = signalId === 'heading_deg';
      const expectedForSignal = expectedResult === 'REJECTED' && headingIsNotInCanonicalSchema
        ? 'SUCCESS' : expectedResult;
      assert.equal(
        result.status,
        expectedForSignal,
        `${scenario} / ${signalId}: ${JSON.stringify(result)}`,
      );
      assert.equal(result.acceptance_evidence.scenario, scenario);
      assert.equal(result.acceptance_evidence.scenario_id, result.scenario_id);
      assert.equal(result.acceptance_evidence.transport, 'in-memory fake; no sockets');
      assert.equal(result.acceptance_evidence.no_actuator_commands_or_flight_control_outputs, true);
      const inputQuality = result.acceptance_evidence.layer4_input_quality;
      assert.equal(inputQuality.signal_id, signalId);

      if (expectedForSignal === 'SUCCESS') {
        const canonicalFields = result.layer4.canonical_state.document.fields;
        const canonicalField = canonicalFields[signalId];
        assert.equal(result.layer4.status, 'COMPLETED');
        assert.equal(inputQuality.quality, scenario.endsWith('missing') ? 'MISSING' :
          scenario.endsWith('stale') ? 'STALE' : 'INVALID');
        assert.equal(inputQuality.canonical_state_produced, true);
        assert.equal(inputQuality.canonical_field_emitted, !headingIsNotInCanonicalSchema);
        if (headingIsNotInCanonicalSchema) {
          assert.equal(canonicalField, undefined);
        } else {
          assert.equal(canonicalField.status, 'UNAVAILABLE');
          assert.equal(canonicalField.reason, expectedReason);
        }
        assert.deepEqual(
          result.layer5_advisory.observed_source.fields,
          canonicalFields,
        );
        assert.equal(result.acceptance_evidence.layer5_observed_fields_match_canonical, true);
        assert.match(
          result.acceptance_evidence.fault_injection_boundary,
          /Layer 4 in-memory transport input/,
        );
        if (headingIsNotInCanonicalSchema) {
          const advisoryRow = dashboard.elements.get('#layer5-signal-rows').children.find(
            (row) => row.children[0].textContent === signalId,
          );
          assert.ok(advisoryRow, `${signalId} missing evidence is shown by Layer 5`);
          assert.equal(advisoryRow.children[2].textContent, 'MISSING');
          assert.match(
            dashboard.elements.get('#layer4-source-note').textContent,
            /field emitted=false/,
          );
        } else {
          const layer4Row = dashboard.elements.get('#layer4-telemetry-rows').children.find(
            (row) => row.children[0].textContent === signalId,
          );
          assert.ok(layer4Row, `${signalId} is rendered from Layer 4`);
          assert.equal(layer4Row.children[3].textContent, 'UNAVAILABLE');
          assert.match(dashboard.elements.get('#layer4-telemetry-note').textContent, /canonical evidence/);
        }
        assert.equal(dashboard.elements.get('#layer5-status').textContent, 'ASSESSED');
      } else {
        assert.equal(result.layer4.status, 'CANONICAL_REJECTED');
        assert.equal(inputQuality.quality, 'INVALID');
        assert.equal(result.layer4.canonical_state.status, 'UNAVAILABLE');
        assert.equal(result.layer5_advisory.status, 'NOT_ASSESSED');
        assert.equal(result.acceptance_evidence.layer5_received_canonical_state, false);
        assert.equal(
          result.acceptance_evidence.layer4_input_quality.signal_id,
          signalId,
        );
        assert.equal(result.acceptance_evidence.layer4_input_quality.quality, 'INVALID');
        assert.equal(dashboard.elements.get('#layer5-status').textContent, 'NOT_ASSESSED');
        assert.match(dashboard.elements.get('#layer4-source-note').textContent, new RegExp(signalId));
      }
    }
  }

  for (const scenario of ['layer4_warning_missing', 'layer4_warning_stale']) {
    const dashboard = makeDashboard(null, { useRealBackend: true });
    await waitForStartup();
    dashboard.adapter.value = 'offline_in_memory';
    await dashboard.adapter.dispatch('change');
    dashboard.input.value = 'GO TO WAYPOINT ALPHA';
    dashboard.elements.get('#offline-scenario').value = scenario;
    dashboard.elements.get('#scenario-signal').value = 'altitude_agl_m';
    await dashboard.elements.get('#offline-scenario').dispatch('change');
    await dashboard.elements.get('#run-offline-scenario').dispatch('click');
    await waitForSubmission();
    const result = dashboard.actualCommandResult;
    assert.equal(result.status, 'ERROR');
    assert.match(result.acceptance_error, /AGL altitude is required by this waypoint/);
    assert.equal(dashboard.elements.get('#layer5-status').textContent, 'NOT_ASSESSED');
  }
});

test('Layer 5 renders missing, stale, and invalid evidence without upgrading quality', async () => {
  const result = commandResult();
  const firstSignal = result.layer5_advisory.assessment.signals[0];
  result.layer5_advisory.assessment.signals = [
    firstSignal,
    {
      ...firstSignal,
      signal_id: 'longitude_deg',
      status: 'STALE',
      value: -122,
      reason: 'Observation exceeded freshness limit',
    },
    {
      ...firstSignal,
      signal_id: 'altitude_amsl_m',
      status: 'INVALID',
      validity: 'INVALID',
      value: null,
      reason: 'Invalid evidence metadata',
    },
  ];
  const dashboard = makeDashboard(result);
  await waitForStartup();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await waitForSubmission();

  const rendered = dashboard.elements.get('#layer5-signal-rows').children.map(
    (row) => row.children.map((cell) => cell.textContent),
  );
  assert.deepEqual(rendered.map((row) => row[2]), ['MISSING', 'STALE', 'INVALID']);
  assert.deepEqual(rendered.map((row) => row[6]), ['CRITICAL', 'CRITICAL', 'CRITICAL']);
  assert.equal(dashboard.elements.get('#layer5-state').textContent, 'CRITICAL');
});

test('malformed Layer 4 and Layer 5 details render as unknown without crashing', async () => {
  const result = commandResult();
  result.layer4 = [];
  result.layer5_advisory = {
    status: 'ERROR',
    assessment: { unresolved_conditions: 'malformed', signals: [null], faults: [null] },
    monitor_history: { events: [null] },
  };
  const dashboard = makeDashboard(result);
  await waitForStartup();
  await dashboard.form.dispatch('submit', { preventDefault() {} });
  await waitForSubmission();

  assert.equal(dashboard.elements.get('#layer4-status').textContent, 'UNKNOWN');
  assert.equal(dashboard.elements.get('#layer4-telemetry-rows').children.length, 0);
  assert.equal(dashboard.elements.get('#layer5-status').textContent, 'ERROR');
  assert.equal(dashboard.elements.get('#layer5-state').textContent, 'UNKNOWN');
  assert.equal(dashboard.elements.get('#layer5-signal-rows').children.length, 0);
  assert.equal(dashboard.elements.get('#layer5-history-rows').children.length, 0);
});

test('the command input remains a native form submission path for Enter', () => {
  assert.match(htmlSource, /<form id="command-form">[\s\S]*<input id="command-input"[\s\S]*<button type="submit"/);
  assert.match(appSource, /form\.addEventListener\('submit'/);
});

test('initial page visibly states synthetic-state and non-live-telemetry boundaries', () => {
  assert.match(htmlSource, /Layer 2 and Layer 3 use deterministic synthetic aircraft state/);
  assert.match(htmlSource, /generated TCS trajectories, not live telemetry/);
  assert.match(htmlSource, /Adapter lifecycle status alone does not prove physical flight or real-controller execution/);
  assert.doesNotMatch(htmlSource, /class="[^"]*\bhidden\b[^"]*"[^>]*>Demo boundary/);
});

test('offline console styles do not load remote assets', () => {
  assert.doesNotMatch(stylesSource, /@import\s+url\(\s*['"]https?:/i);
  assert.doesNotMatch(dashboardStylesSource, /@import\s+url\(\s*['"]https?:/i);
});
